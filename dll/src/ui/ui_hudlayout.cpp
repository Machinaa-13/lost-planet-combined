// HUD layout screen (HudScale2, End13, 2026-12-24). Chris: "for HUD we can show them how it would look if you change
// position of this or that". Settings > HUD > EDIT LAYOUT (main menu and pause menu): the menu goes away and the HUD
// with the sample values stands over the paused game (main menu: over a dark picture) at its real size, every piece
// framed. Pick a piece (click it, or Tab / LB / RB), move it (drag with the mouse, arrows, D-pad or stick), size it
// (wheel, triggers), R / X resets the piece, Delete / Y resets all, Enter / A saves, Esc / B / right click leaves
// without saving. The mouse snaps to the screen's edges and centre lines; nothing leaves the screen (ui_hud.cpp
// MovePiece); a piece that overlaps another is framed red.
// Saved as [UI] HudPos<Piece>=dx,dy (1/1000 of the screen height, from the piece's own spot) and HudSize<Group>.
// Notes: notes\hud.md "Positions and the layout screen".
#include "ui_internal.h"
#include "ui_setpages.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ui {
namespace {
bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) { return in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y; }
bool g_open;
int g_pick = 0;
bool g_drag;
ImVec2 g_dragAt;                   // the mouse where the drag started
float g_dragFrom[2];               // the piece's offset then
int g_doorCmd = -1;                // door keys.layout writes, done on the next frame (UI thread)
float g_doorMove[2];               // door keys.lmove: queued move (1/1000 of the height)
int g_doorPick = -1;
bool g_doorResetPiece, g_doorResetAll;
int g_doorSize;                    // door keys.lsize: queued size steps

bool Overlaps(int p) {
    ImVec2 lo, hi, olo, ohi;
    if (!HudPieceBox(p, true, &lo, &hi)) return false;
    for (int q = 0; q < HudPieceCount(); q++) {
        if (q == p || !HudPieceBox(q, true, &olo, &ohi)) continue;
        if ((p == 2 && q == 3) || (p == 3 && q == 2)) continue;   // battle gauge and squad list: stacked on purpose
        if (hi.x > olo.x + 1.f && ohi.x > lo.x + 1.f && hi.y > olo.y + 1.f && ohi.y > lo.y + 1.f) return true;
    }
    return false;
}
void Save() {
    for (int p = 0; p < HudPieceCount(); p++) {
        float dx, dy;
        HudPiecePos(p, &dx, &dy);
        char b[32];
        sprintf_s(b, "%.0f,%.0f", dx, dy);
        IniWrite(L"UI", HudPieceKey(p), b);
    }
    for (int g = 0; g < HgCount; g++) {
        char b[8];
        sprintf_s(b, "%d", (int)floorf(HudGroupSize(g) * 100.f + 0.5f));
        IniWrite(L"UI", HudGroupKey(g), b);
    }
    HudReloadSettings();
    Log("hud layout: saved");
}
void Close(bool save) {
    if (save) Save();
    else { HudReloadSettings(); Log("hud layout: left without saving"); }   // back to what LPC.ini has
    g_open = false;
    g_drag = false;
    InputReset();
}
float g_W = 1920.f, g_H = 1080.f;   // the screen, this frame
// a new offset for piece p, cut where its box would leave the screen (as ui_hud.cpp MovePiece draws it), so the stored
// value is what you see and a move back starts at once
void SetClamped(int p, float nx, float ny) {
    float cx, cy;
    HudPiecePos(p, &cx, &cy);
    ImVec2 lo, hi;
    if (HudPieceBox(p, true, &lo, &hi)) {
        float k = 1000.f / g_H, m = g_H * 0.004f;
        float dx = (nx - cx) / k, dy = (ny - cy) / k;   // pixels from where it is now
        dx = fmaxf(fminf(0.f, m - lo.x), fminf(fmaxf(0.f, g_W - m - hi.x), dx));
        dy = fmaxf(fminf(0.f, m - lo.y), fminf(fmaxf(0.f, g_H - m - hi.y), dy));
        nx = roundf(cx + dx * k); ny = roundf(cy + dy * k);
    }
    HudSetPiecePos(p, nx, ny);
}
void Move(int p, float dx, float dy) {
    float x, y;
    HudPiecePos(p, &x, &y);
    SetClamped(p, x + dx, y + dy);
}
void Size(int p, int steps) {
    int g = HudPieceGroup(p);
    if (g < 0 || !steps) return;
    float k = roundf((HudGroupSize(g) + steps * 0.05f) * 20.f) / 20.f;
    HudSetGroupSize(g, k);
}
void ResetPiece(int p) {
    HudSetPiecePos(p, 0.f, 0.f);
    HudSetGroupSize(HudPieceGroup(p), 1.f);
}

// snap the dragged piece: its left / right / top / bottom edge to the screen's edge (with the HUD's margin), its
// centre to the centre lines, when within 1 % of the height
float SnapAxis(float lo, float hi, float size, float margin, float th) {
    float c = (lo + hi) * 0.5f, best = 0.f, bestD = th;
    float cand[3][2] = {{lo, margin}, {hi, size - margin}, {c, size * 0.5f}};
    for (auto& k : cand) {
        float d = k[1] - k[0];
        if (fabsf(d) < bestD) { bestD = fabsf(d); best = d; }
    }
    return best;
}

// the key hints, two short rows under the title card; returns {width, height}; draws only with dl
ImVec2 Bar(ImDrawList* dl, const InputFrame& in, float W, float H, float y) {
    struct K { const char* k; const char* l; };
    K kb[] = {{"CLICK", "Pick / drag"}, {"TAB", "Next piece"}, {"ARROWS", "Move"}, {"WHEEL", "Size"}, {"R", "Reset piece"},
              {"DEL", "Reset all"}, {"ENTER", "Save"}, {"ESC", "Cancel"}};
    K pd[] = {{"LB / RB", "Pick"}, {"D-PAD", "Move"}, {"LT / RT", "Size"}, {"X", "Reset piece"}, {"Y", "Reset all"},
              {"A", "Save"}, {"B", "Cancel"}};
    K* h = in.pad ? pd : kb;
    int n = in.pad ? 7 : 8;
    float pad = H * 0.006f, fs = FontSize(Font::Small), gap = H * 0.03f;
    auto width = [&](int i0, int i1) {
        float t = 0.f;
        for (int i = i0; i < i1; i++) t += TextWidth(Font::Small, h[i].k) + pad * 3.5f + TextWidth(Font::Small, h[i].l) + gap;
        return t - gap;
    };
    int split = (n + 1) / 2;   // two short rows
    float y0 = y, maxW = fmaxf(width(0, split), width(split, n));
    for (int row = 0; row < 2; row++) {
        int i0 = row ? split : 0, i1 = row ? n : split;
        if (i0 >= i1) break;
        float total = width(i0, i1), x = floorf((W - total) * 0.5f);
        if (!dl) { y += fs + pad * 5.f; continue; }
        dl->AddRectFilled(ImVec2(x - pad * 3.f, y - pad * 2.f), ImVec2(x + total + pad * 3.f, y + fs + pad * 2.f), WithA(col::RowFillDark, 200), H * 0.004f);
        for (int i = i0; i < i1; i++) {
            float kw = TextWidth(Font::Small, h[i].k) + pad * 2.f;
            ImVec2 k0(x, y - pad * 0.5f), k1(x + kw, y + fs + pad * 0.5f);
            SkinKeycap(dl, k0, k1, false, 1.f, H);
            Text(dl, Font::Small, ImVec2(x + pad, y), col::Ice, h[i].k);
            float lw = Text(dl, Font::Small, ImVec2(k1.x + pad * 1.5f, y), col::IceDim, h[i].l);
            x = k1.x + pad * 1.5f + lw + gap;
        }
        y += fs + pad * 5.f;
    }
    return ImVec2(maxW + pad * 6.f, y - y0);
}
}  // namespace

void HudLayoutOpen() {
    g_open = true;
    g_drag = false;
    if (g_pick < 0 || g_pick >= HudPieceCount()) g_pick = 0;
    InputReset();
    Log("hud layout: open");
}
bool HudLayoutIsOpen() { return g_open; }

// one frame of the layout screen; false once it closed
bool HudLayoutFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in, bool backdrop) {
    if (!g_open) return false;
    g_W = W; g_H = H;
    int n = HudPieceCount();
    // door test commands (keys.layout / lpick / lmove / lsize / lreset)
    if (g_doorPick >= 0) { g_pick = g_doorPick % n; g_doorPick = -1; }
    if (g_doorMove[0] || g_doorMove[1]) { Move(g_pick, g_doorMove[0], g_doorMove[1]); g_doorMove[0] = g_doorMove[1] = 0.f; }
    if (g_doorSize) { Size(g_pick, g_doorSize); g_doorSize = 0; }
    if (g_doorResetPiece) { ResetPiece(g_pick); g_doorResetPiece = false; }
    if (g_doorResetAll) { for (int p = 0; p < n; p++) ResetPiece(p); g_doorResetAll = false; }
    if (g_doorCmd >= 0) { int c = g_doorCmd; g_doorCmd = -1; Close(c == 2); return false; }

    unsigned nav = in.nav;
    if (in.rclick) nav |= NavBack;
    if (nav & NavAccept) { UiSound(SndDecide); Close(true); return false; }
    if (nav & NavBack) { UiSound(SndBack); Close(false); return false; }
    if (nav & (NavTab | NavNext)) { g_pick = (g_pick + 1) % n; UiSound(SndMove); }
    if (nav & NavPrev) { g_pick = (g_pick + n - 1) % n; UiSound(SndMove); }
    const float step = 4.f;   // 1/1000 of the height per press (key repeat keeps it going)
    if (nav & NavLeft) Move(g_pick, -step, 0.f);
    if (nav & NavRight) Move(g_pick, step, 0.f);
    if (nav & NavUp) Move(g_pick, 0.f, -step);
    if (nav & NavDown) Move(g_pick, 0.f, step);
    int ws = WheelSteps(in.wheel);
    if (nav & NavTrigR) ws++;
    if (nav & NavTrigL) ws--;
    if (ws) { Size(g_pick, ws); UiSound(SndChange); }
    if (nav & NavX) { ResetPiece(g_pick); UiSound(SndChange); }
    if (nav & NavY) { for (int p = 0; p < n; p++) ResetPiece(p); UiSound(SndChange); }

    // the mouse: a click on a piece picks it and starts a drag (the smallest box under the cursor wins)
    if (in.click) {
        int best = -1;
        float bestA = 1e12f;
        for (int p = 0; p < n; p++) {
            ImVec2 lo, hi;
            if (!HudPieceBox(p, true, &lo, &hi)) continue;
            float m = H * 0.008f;
            if (!Inside(in, ImVec2(lo.x - m, lo.y - m), ImVec2(hi.x + m, hi.y + m))) continue;
            float ar = (hi.x - lo.x) * (hi.y - lo.y);
            if (ar < bestA) { bestA = ar; best = p; }
        }
        if (best >= 0) {
            if (best != g_pick) UiSound(SndMove);
            g_pick = best;
            g_drag = true;
            g_dragAt = ImVec2(in.mouseX, in.mouseY);
            HudPiecePos(g_pick, &g_dragFrom[0], &g_dragFrom[1]);
        }
    }
    if (g_drag && !in.mouseDown) g_drag = false;
    if (g_drag) {
        float k = 1000.f / H;
        float nx = g_dragFrom[0] + (in.mouseX - g_dragAt.x) * k, ny = g_dragFrom[1] + (in.mouseY - g_dragAt.y) * k;
        float cx, cy;
        HudPiecePos(g_pick, &cx, &cy);
        ImVec2 lo, hi;
        if (HudPieceBox(g_pick, true, &lo, &hi)) {   // where the box would be at the new offset, then snap it
            float ox = (nx - cx) * H / 1000.f, oy = (ny - cy) * H / 1000.f;
            float th = H * 0.01f, mg = H * 0.04f;
            nx += SnapAxis(lo.x + ox, hi.x + ox, W, mg, th) * k;
            ny += SnapAxis(lo.y + oy, hi.y + oy, H, mg, th) * k;
        }
        SetClamped(g_pick, nx, ny);
    }

    if (backdrop)   // the main menu: a calm dark picture (no game picture in the DLL)
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H), IM_COL32(30, 38, 46, 255), IM_COL32(30, 38, 46, 255),
                                    IM_COL32(9, 12, 16, 255), IM_COL32(9, 12, 16, 255));
    HudPreview(dl, ImVec2(0, 0), ImVec2(W, H), W, H, dt, -1);
    // centre lines while dragging (where the snap pulls)
    if (g_drag) {
        dl->AddLine(ImVec2(floorf(W * 0.5f) + 0.5f, 0), ImVec2(floorf(W * 0.5f) + 0.5f, H), WithA(col::IceDim, 60));
        dl->AddLine(ImVec2(0, floorf(H * 0.5f) + 0.5f), ImVec2(W, floorf(H * 0.5f) + 0.5f), WithA(col::IceDim, 60));
    }
    // every piece framed: the picked one orange, others thin ice, red where a piece overlaps another
    for (int p = 0; p < n; p++) {
        ImVec2 lo, hi;
        if (!HudPieceBox(p, true, &lo, &hi)) continue;
        float pad = H * 0.006f;
        ImVec2 p0(floorf(lo.x - pad) + 0.5f, floorf(lo.y - pad) + 0.5f), p1(ceilf(hi.x + pad) - 0.5f, ceilf(hi.y + pad) - 0.5f);
        bool over = Overlaps(p), pick = p == g_pick;
        ImU32 c = over ? col::Danger : pick ? col::Orange : WithA(col::IceDim, 110);
        dl->AddRect(p0, p1, c, H * 0.003f, 0, pick ? fmaxf(2.f, H * 0.0025f) : 1.f);
        if (pick || over) {
            const char* name = HudPieceName(p);
            float fs = FontSize(Font::Small);
            float ty = p0.y - fs - H * 0.006f < H * 0.01f ? p1.y + H * 0.004f : p0.y - fs - H * 0.006f;
            float tx = fminf(fmaxf(p0.x, H * 0.01f), W - TextWidth(Font::Small, name) - H * 0.01f);
            Text(dl, Font::Small, ImVec2(tx, ty), over ? col::DangerText : col::OrangeText, name);
        }
    }
    // the title card and the key hints, upper middle; they move to another height when a piece is under them, and the
    // hints hide while dragging (nothing covers a piece)
    {
        float dx, dy;
        HudPiecePos(g_pick, &dx, &dy);
        int g = HudPieceGroup(g_pick);
        char line[128];
        sprintf_s(line, "%s   %d%%   %+.0f, %+.0f", HudPieceName(g_pick), (int)floorf(HudGroupSize(g) * 100.f + 0.5f), dx, dy);
        const char* title = "HUD LAYOUT";
        float fs = FontSize(Font::Small), pad = H * 0.01f;
        float w = fmaxf(TextWidth(Font::Small, line), TextWidth(Font::Small, title)) + pad * 4.f;
        float cardH = fs * 2.4f + pad * 2.f;
        ImVec2 bar = Bar(nullptr, in, W, H, 0.f);
        float blockW = fmaxf(w, bar.x), blockH = cardH + (g_drag ? 0.f : H * 0.025f + bar.y);
        static const float ys[] = {0.16f, 0.30f, 0.08f, 0.58f};   // (the reticle at 0.5 stays clear)
        float by = H * ys[0];
        int bestHits = 1 << 30;
        for (float yk : ys) {   // the first height where no piece's box meets the block
            float y0 = floorf(H * yk), x0 = (W - blockW) * 0.5f, m = H * 0.01f;
            int hits = 0;
            for (int p = 0; p < n; p++) {
                ImVec2 lo, hi;
                if (!HudPieceBox(p, true, &lo, &hi)) continue;
                if (hi.x + m > x0 && lo.x - m < x0 + blockW && hi.y + m > y0 && lo.y - m < y0 + blockH) hits += 1 + (p == g_pick);
            }
            if (hits < bestHits) { bestHits = hits; by = y0; }
            if (!hits) break;
        }
        ImVec2 c0(floorf((W - w) * 0.5f), by), c1(floorf((W + w) * 0.5f), floorf(by + cardH));
        dl->AddRectFilled(c0, c1, WithA(col::RowFillDark, 210), H * 0.004f);
        dl->AddRectFilled(ImVec2(c0.x, c0.y), ImVec2(c1.x, c0.y + H * 0.003f), col::Orange);
        Text(dl, Font::Small, ImVec2(c0.x + pad * 2.f, c0.y + pad), col::Heading, title, fs * 0.12f);
        Text(dl, Font::Small, ImVec2(c0.x + pad * 2.f, c0.y + pad + fs * 1.3f), Overlaps(g_pick) ? col::DangerText : col::Ice, line);
        if (!g_drag) Bar(dl, in, W, H, floorf(c1.y + H * 0.025f + FontSize(Font::Small) * 0.3f));
    }
    (void)dt;
    return true;
}

// door (keys.layout / keys.lpick / keys.lmove / keys.lsize / keys.lreset): tests drive the screen like a player
bool HudLayoutDoorGet(const char* w, double* v) {
    if (!strcmp(w, "layout")) { *v = g_open ? 1 : 0; return true; }
    if (!strcmp(w, "lpick")) { *v = g_pick; return true; }
    if (!strcmp(w, "lmove") || !strcmp(w, "lsize") || !strcmp(w, "lreset")) { *v = 0; return true; }
    return false;
}
bool HudLayoutDoorSet(const char* w, double v) {
    if (!strcmp(w, "layout")) {   // 1 open, 0 leave without saving, 2 save and leave
        if (v == 1) { HudLayoutOpen(); return true; }
        if (!g_open) return false;
        g_doorCmd = v == 2 ? 2 : 0;
        return true;
    }
    if (!g_open) return false;
    if (!strcmp(w, "lpick")) { g_doorPick = (int)v; return true; }
    if (!strcmp(w, "lmove")) {   // dx * 10000 + dy, each -999..999 offset by 1000 (e.g. 1050 * 10000 + 1000 = right 50)
        int iv = (int)v;
        if (iv <= 0) return true;   // 0 = nothing (a door undo writes the read value back)
        g_doorMove[0] += (float)(iv / 10000 - 1000);
        g_doorMove[1] += (float)(iv % 10000 - 1000);
        return true;
    }
    if (!strcmp(w, "lsize")) { g_doorSize += (int)v; return true; }
    if (!strcmp(w, "lreset")) { if (v == 2) g_doorResetAll = true; else if (v == 1) g_doorResetPiece = true; return true; }
    return false;
}

}  // namespace ui
