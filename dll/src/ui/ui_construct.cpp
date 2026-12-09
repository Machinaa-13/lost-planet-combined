// Construct's screen (Forge1, 2026-12-08): what edit mode draws over the live game, in our UI's theme (Halo or Lost
// Planet: colours only through ui::col tokens, panels / rows / keycaps through the skin). The logic is in
// dev\construct.cpp; this file only draws its view and runs the library panel.
//   * in the world: a ring + facing arrow per item (colour per kind: ConSpawn / ConWeapon / ConVs / ConObject /
//     ConSpawner tokens; ConLocked when locked), the hovered item in the accent, the carried item's ghost, the grid
//     around the cursor, the centre reticle;
//   * the status panel (map, what you place, snap, counts against the budget) docks to the right side band at 32:9
//     (over the view at 16:9); the library docks to the left band; key hints along the bottom of the centre 16:9.
// Notes: notes\construct.md.
#include "ui_internal.h"
#include "../dev/construct.h"
#include "../dev/freecam.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
using namespace ui;

constexpr float kPi = 3.14159265f, kDeg = kPi / 180.f;
const float kCentreUp[] = {90.f, 25.f, 220.f, 100.f, 90.f, 40.f};

ImU32 KindCol(int t, bool locked) {
    if (locked) return col::ConLocked;
    switch (t) {
    case kConSpawn: return col::ConSpawn;
    case kConWeapon: return col::ConWeapon;
    case kConVs: return col::ConVs;
    case kConObject: return col::ConObject;
    case kConPiece: return col::ConPiece;
    default: return col::ConSpawner;
    }
}

struct View { float eye[3], f[3], r[3], u[3], th, aspect, w, h; };
bool MakeView(View* v, float W, float H) {
    FreeCamPose p = FreeCamGetPose();
    float f[3] = {p.target[0] - p.pos[0], p.target[1] - p.pos[1], p.target[2] - p.pos[2]};
    float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-3f || H < 1) return false;
    for (int i = 0; i < 3; i++) { v->f[i] = f[i] / l; v->eye[i] = p.pos[i]; }
    float r[3] = {-v->f[2], 0.f, v->f[0]};   // LP2 is right-handed: facing +z, +x is on the left
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-4f) { r[0] = -1; r[2] = 0; rl = 1; }
    for (int i = 0; i < 3; i++) v->r[i] = r[i] / rl;
    v->u[0] = v->r[1] * v->f[2] - v->r[2] * v->f[1];
    v->u[1] = v->r[2] * v->f[0] - v->r[0] * v->f[2];
    v->u[2] = v->r[0] * v->f[1] - v->r[1] * v->f[0];
    float fov = p.fov > 0 ? p.fov : 45.f;   // uCamera::mFov: vertical (Hor+)
    v->th = tanf(fov * kDeg * 0.5f);
    v->w = W;
    v->h = H;
    v->aspect = W / H;
    return true;
}
bool Project(const View& v, const float p[3], ImVec2* out, float* depth = nullptr) {
    float d[3] = {p[0] - v.eye[0], p[1] - v.eye[1], p[2] - v.eye[2]};
    float z = d[0] * v.f[0] + d[1] * v.f[1] + d[2] * v.f[2];
    if (z < 10.f) return false;
    float x = d[0] * v.r[0] + d[1] * v.r[1] + d[2] * v.r[2];
    float y = d[0] * v.u[0] + d[1] * v.u[1] + d[2] * v.u[2];
    float sx = x / (z * v.th * v.aspect), sy = y / (z * v.th);
    *out = ImVec2((sx * 0.5f + 0.5f) * v.w, (0.5f - sy * 0.5f) * v.h);
    if (depth) *depth = z;
    return fabsf(sx) < 3.f && fabsf(sy) < 3.f;
}
void Line3(ImDrawList* dl, const View& v, const float a[3], const float b[3], ImU32 c, float th) {
    ImVec2 pa, pb;
    if (Project(v, a, &pa) && Project(v, b, &pb)) dl->AddLine(pa, pb, c, th);
}

void Marker(ImDrawList* dl, const View& v, float H, int t, const std::string& label, unsigned id, const float pos[3], float yaw,
            bool hover, bool ghost, bool live, bool failed, bool locked) {
    ImU32 c = KindCol(t, locked);
    if (ghost) c = Alpha(c, 0.5f);
    ImU32 edge = hover ? col::Orange : c;
    float th = fmaxf(1.f, H * 0.0016f);
    float rad = t == kConVs ? 250.f : t == kConObject ? 120.f : 60.f;
    float prev[3] = {};
    for (int k = 0; k <= 20; k++) {   // footprint ring on the ground
        float a = k * 2.f * kPi / 20.f;
        float q[3] = {pos[0] + sinf(a) * rad, pos[1] + 5.f, pos[2] + cosf(a) * rad};
        if (k) Line3(dl, v, prev, q, edge, th);
        memcpy(prev, q, 12);
    }
    float fy = yaw * kDeg;   // facing arrow
    float c0[3] = {pos[0], pos[1] + 5.f, pos[2]};
    float tip[3] = {pos[0] + sinf(fy) * rad * 1.7f, pos[1] + 5.f, pos[2] + cosf(fy) * rad * 1.7f};
    float wl[3] = {pos[0] + sinf(fy + 2.6f) * rad * 0.5f + sinf(fy) * rad * 1.7f, pos[1] + 5.f, pos[2] + cosf(fy + 2.6f) * rad * 0.5f + cosf(fy) * rad * 1.7f};
    float wr[3] = {pos[0] + sinf(fy - 2.6f) * rad * 0.5f + sinf(fy) * rad * 1.7f, pos[1] + 5.f, pos[2] + cosf(fy - 2.6f) * rad * 0.5f + cosf(fy) * rad * 1.7f};
    Line3(dl, v, c0, tip, edge, th * 1.6f);
    Line3(dl, v, tip, wl, edge, th * 1.6f);
    Line3(dl, v, tip, wr, edge, th * 1.6f);
    float top[3] = {pos[0], pos[1] + kCentreUp[t] * 2.f, pos[2]};
    float mid[3] = {pos[0], pos[1] + kCentreUp[t], pos[2]};
    bool pole = t == kConSpawn || t == kConSpawner;
    if (pole) Line3(dl, v, c0, top, c, th);
    ImVec2 sp;
    float depth = 0;
    if (!Project(v, pole ? top : mid, &sp, &depth)) return;
    float s = fmaxf(H * 0.005f, fminf(H * 0.013f, H * 8.f / fmaxf(depth, 1.f)));
    if (t == kConSpawn) dl->AddTriangleFilled(ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y - s), ImVec2(sp.x + s, sp.y - s), c);
    else if (t == kConSpawner) dl->AddQuadFilled(ImVec2(sp.x, sp.y - s), ImVec2(sp.x + s, sp.y), ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y), c);
    else dl->AddCircleFilled(sp, s * 0.6f, live || ghost ? c : col::Danger);
    if (hover) dl->AddCircle(sp, s * 1.9f, col::Orange, 0, th * 1.5f);
    if (depth < 9000.f || hover) {
        char b[96];
        if (id) _snprintf_s(b, _TRUNCATE, "%s  #%u%s%s", label.c_str(), id, locked ? "  LOCKED" : "", failed ? "  NOT SPAWNED" : "");
        else _snprintf_s(b, _TRUNCATE, "%s", label.c_str());
        float fs = FontSize(Font::Small);
        Text(dl, Font::Small, ImVec2(sp.x + s + fs * 0.3f, sp.y - fs * 0.55f), hover ? col::OrangeText : (failed ? col::DangerText : c), b);
    }
}

// a building block's outline: its box turned by yaw (size: x width, y height, z depth; origin at the bottom centre)
void PieceBox(ImDrawList* dl, const View& v, float H, const float pos[3], float yaw, const float size[3], ImU32 c) {
    float cs = cosf(yaw * kDeg), sn = sinf(yaw * kDeg), th = fmaxf(1.f, H * 0.0012f);
    float q[8][3];
    for (int k = 0; k < 8; k++) {
        float lx = (k & 1 ? 0.5f : -0.5f) * size[0], ly = k & 2 ? size[1] : 0.f, lz = (k & 4 ? 0.5f : -0.5f) * size[2];
        q[k][0] = pos[0] + lx * cs + lz * sn;
        q[k][1] = pos[1] + ly;
        q[k][2] = pos[2] - lx * sn + lz * cs;
    }
    static const int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (auto& p : e) Line3(dl, v, q[p[0]], q[p[1]], c, th);
}
// pieces: the box, then the usual marker standing on its top
void PieceMarker(ImDrawList* dl, const View& v, float H, const std::string& label, unsigned id, const float pos[3], float yaw, const float size[3],
                 bool hover, bool ghost, bool live, bool failed, bool locked) {
    ImU32 c = hover ? col::Orange : KindCol(kConPiece, locked);
    PieceBox(dl, v, H, pos, yaw, size, ghost ? Alpha(c, 0.5f) : Alpha(c, live ? 0.55f : 1.f));
    float top[3] = {pos[0], pos[1] + size[1], pos[2]};
    Marker(dl, v, H, kConPiece, label, id, top, yaw, hover, ghost, live, failed, locked);
}

// key hint: a keycap with its key, then what it does; returns the advance
float Hint(ImDrawList* dl, float x, float y, float H, const char* key, const char* what) {
    float fs = FontSize(Font::Small), pad = fs * 0.35f;
    float kw = TextWidth(Font::Small, key) + pad * 2.f;
    SkinKeycap(dl, ImVec2(x, y - fs * 0.12f), ImVec2(x + kw, y + fs * 1.12f), false, 1.f, H);
    Text(dl, Font::Small, ImVec2(x + pad, y), col::Ice, key);
    float w = Text(dl, Font::Small, ImVec2(x + kw + fs * 0.35f, y), col::IceDim, what);
    return kw + fs * 0.35f + w + fs * 1.1f;
}

std::string LowerS(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// ---------------------------------------------------------------- library (left band)
std::string g_search;
int g_libSel = -1, g_libScroll;
float g_libAppear;

void Library(ImDrawList* dl, const ConstructView& v, float W, float H, float cx0, float dt) {
    ConstructLibInput in;
    ConstructLibraryTake(&in);
    if (!ConstructLibraryOpen()) { g_libAppear = 0.f; g_search.clear(); g_libSel = -1; return; }
    g_libAppear = ReduceMotion() ? 1.f : Approach(g_libAppear, 1.f, 14.f, dt);
    float a = g_libAppear;
    if (in.backspace && !g_search.empty()) g_search.pop_back();
    g_search += in.typed;
    if (g_search.size() > 24) g_search.resize(24);
    // the rows: section headings + entries that match the search
    struct Row { bool head; int pal; std::string text; };
    std::vector<Row> rows;
    std::string q = LowerS(g_search);
    int lastType = -1;
    for (int k = 0; k < (int)v.palette.size(); k++) {
        const auto& p = v.palette[k];
        if (!q.empty() && LowerS(p.label).find(q) == std::string::npos && LowerS(ConstructTypeLabel(p.type)).find(q) == std::string::npos) continue;
        if (p.type != lastType) { rows.push_back({true, -1, ConstructTypeLabel(p.type)}); lastType = p.type; }
        rows.push_back({false, k, p.type == kConSpawn ? "Player spawn" : p.label});
    }
    std::vector<int> picks;
    for (int i = 0; i < (int)rows.size(); i++) if (!rows[i].head) picks.push_back(i);
    if (g_libSel < 0 || g_libSel >= (int)rows.size() || rows[g_libSel].head) {
        g_libSel = picks.empty() ? -1 : picks[0];
        for (int i : picks) if (rows[i].pal == v.pal && q.empty()) g_libSel = i;
    }
    auto step = [&](int d) {
        if (picks.empty()) return;
        int at = 0;
        for (int i = 0; i < (int)picks.size(); i++) if (picks[i] == g_libSel) at = i;
        at = (at + d + (int)picks.size()) % (int)picks.size();
        g_libSel = picks[at];
    };
    if (in.up) step(-1);
    if (in.down) step(1);
    // geometry: docked to the left side band when there is one (32:9), else over the view
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small), pad = H * 0.02f;
    float pw = H * 0.40f;
    float x0 = cx0 >= pw + H * 0.06f ? cx0 - pw - H * 0.03f : H * 0.03f;
    float y0 = H * 0.10f, y1 = H * 0.86f, x1 = x0 + pw;
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y1), a, true);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::Heading, a), "LIBRARY", sm * 0.12f);
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x0 + pad, y), pw - pad * 2.f, a);
    y += sm * 0.8f;
    // search field
    ImVec2 fa(x0 + pad, y), fb(x1 - pad, y + fs * 1.5f);
    ValueBox(dl, fa, fb, a, true, H);
    if (g_search.empty()) Text(dl, Font::Body, ImVec2(fa.x + fs * 0.4f, fa.y + fs * 0.25f), Alpha(col::Muted, a), "type to search");
    else Text(dl, Font::Body, ImVec2(fa.x + fs * 0.4f, fa.y + fs * 0.25f), Alpha(col::Ice, a), g_search.c_str());
    y = fb.y + sm;
    float rowH = fs * 1.45f, listTop = y, listBottom = y1 - pad - sm * 1.8f;
    int vis = (std::max)(1, (int)((listBottom - listTop) / rowH));
    if (in.wheel) g_libScroll -= in.wheel * 3;
    if (in.up || in.down) {   // keep the highlight in view
        if (g_libSel < g_libScroll) g_libScroll = g_libSel;
        if (g_libSel >= g_libScroll + vis) g_libScroll = g_libSel - vis + 1;
    }
    g_libScroll = (std::max)(0, (std::min)(g_libScroll, (int)rows.size() - vis));
    for (int i = g_libScroll; i < (int)rows.size() && i < g_libScroll + vis; i++) {
        float ry = listTop + (i - g_libScroll) * rowH;
        ImVec2 p0(x0 + pad, ry), p1(x1 - pad, ry + rowH - H * 0.003f);
        const Row& r = rows[i];
        if (r.head) {
            Text(dl, Font::Small, ImVec2(p0.x, ry + (rowH - sm) * 0.7f), Alpha(col::HeadingDim, a), r.text.c_str(), sm * 0.08f);
            continue;
        }
        bool hov = in.mx >= p0.x && in.mx < p1.x && in.my >= p0.y && in.my < p1.y;
        if (hov && in.click) { g_libSel = i; in.enter = true; }
        if (i == g_libSel) SkinRowSel(dl, p0, p1, 0.f, 0.f, WithA(col::Orange, 60), a, true);
        else if (hov) SkinRowHover(dl, p0, p1, a);
        const auto& p = v.palette[r.pal];
        ImU32 tc = i == g_libSel ? col::SelText : col::Ice;
        dl->AddCircleFilled(ImVec2(p0.x + fs * 0.45f, ry + rowH * 0.5f), fs * 0.18f, Alpha(KindCol(p.type, false), a));
        Text(dl, Font::Body, ImVec2(p0.x + fs * 1.0f, ry + (rowH - fs) * 0.5f), Alpha(tc, a), r.text.c_str());
        if (r.pal == v.pal) {
            const char* cur = "PLACING";
            Text(dl, Font::Small, ImVec2(p1.x - TextWidth(Font::Small, cur) - sm * 0.4f, ry + (rowH - sm) * 0.5f), Alpha(col::OrangeText, a), cur);
        }
    }
    if (picks.empty()) Text(dl, Font::Body, ImVec2(x0 + pad, listTop), Alpha(col::Muted, a), "nothing matches");
    float hy = y1 - pad - sm * 1.2f, hx = x0 + pad;
    hx += Hint(dl, hx, hy, H, "ENTER", "place this");
    hx += Hint(dl, hx, hy, H, "ESC", "close");
    if (in.enter && g_libSel >= 0 && g_libSel < (int)rows.size() && !rows[g_libSel].head) {
        ConstructPick(rows[g_libSel].pal);
        ConstructLibraryClose();
    } else if (in.back) ConstructLibraryClose();
    // our cursor
    ImVec2 m(in.mx, in.my);
    float cs = H * 0.016f;
    dl->AddTriangleFilled(m, ImVec2(m.x, m.y + cs * 1.4f), ImVec2(m.x + cs, m.y + cs), col::Ice);
    dl->AddTriangle(m, ImVec2(m.x, m.y + cs * 1.4f), ImVec2(m.x + cs, m.y + cs), col::Steel, 1.f);
}

LARGE_INTEGER g_qf, g_qlast;

}  // namespace

void ConstructUiDraw() {
    if (!ConstructEnabled()) return;
    ConstructView v;
    ConstructGetView(&v);
    ImGuiIO& io = ImGui::GetIO();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (W <= 0 || H <= 0) return;
    if (!g_qf.QuadPart) QueryPerformanceFrequency(&g_qf);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g_qlast.QuadPart ? (float)(now.QuadPart - g_qlast.QuadPart) / (float)g_qf.QuadPart : 1.f / 60.f;
    g_qlast = now;
    if (dt <= 0.f || dt > 0.25f) dt = 1.f / 60.f;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float cw = fminf(W, H * 16.f / 9.f), cx0 = (W - cw) * 0.5f, cx1 = cx0 + cw;
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small);
    bool toast = !v.toast.empty() && v.toastAge < 3.0;
    auto banner = [&](const char* s, float y, float a) {
        float w = TextWidth(Font::Body, s);
        ImVec2 p(W * 0.5f - w * 0.5f, y);
        Panel(dl, ImVec2(p.x - fs * 0.9f, p.y - fs * 0.45f), ImVec2(p.x + w + fs * 0.9f, p.y + fs * 1.45f), a);
        Text(dl, Font::Body, p, Alpha(col::Ice, a), s);
    };
    if (v.mode != 1) {   // play / off: only the messages
        if (toast) banner(v.toast.c_str(), H * 0.12f, fminf(1.f, (float)(3.0 - v.toastAge) * 2.f));
        return;
    }
    View view;
    if (!MakeView(&view, W, H)) return;
    // grid around the cursor
    if (v.grid > 0 && !v.free && v.hit && !v.noSnap) {
        int n = 6;
        float g = v.grid, cx = v.place[0], cz = v.place[2], y = v.place[1] + 3.f;
        for (int k = -n; k <= n; k++) {
            float a1[3] = {cx + k * g, y, cz - n * g}, b1[3] = {cx + k * g, y, cz + n * g};
            float a2[3] = {cx - n * g, y, cz + k * g}, b2[3] = {cx + n * g, y, cz + k * g};
            ImU32 c = WithA(col::Orange, k == 0 ? 150 : 55);
            Line3(dl, view, a1, b1, c, 1.f);
            Line3(dl, view, a2, b2, c, 1.f);
        }
    }
    const ConstructItemView* hov = nullptr;
    int counts[kConTypes] = {};
    for (auto& i : v.items) {
        counts[i.type]++;
        if (i.id == v.hover) hov = &i;
        if (i.type == kConPiece) {
            if (i.id == v.grab) {
                PieceMarker(dl, view, H, i.label, i.id, i.pos, i.yaw, i.size, false, true, i.live, i.failed, i.locked);
                PieceMarker(dl, view, H, i.label, i.id, v.ghost, v.ghostYaw, i.size, true, false, true, false, false);
            } else {
                PieceMarker(dl, view, H, i.label, i.id, i.pos, i.yaw, i.size, i.id == v.hover, false, i.live, i.failed, i.locked);
            }
        } else if (i.id == v.grab) {
            Marker(dl, view, H, i.type, i.label, i.id, i.pos, i.yaw, false, true, i.live, i.failed, i.locked);
            Marker(dl, view, H, i.type, i.label, i.id, v.ghost, v.ghostYaw, true, false, true, false, false);
            float a[3] = {i.pos[0], i.pos[1] + 30.f, i.pos[2]}, b[3] = {v.ghost[0], v.ghost[1] + 30.f, v.ghost[2]};
            Line3(dl, view, a, b, Alpha(col::Orange, 0.6f), 1.5f);
        } else {
            Marker(dl, view, H, i.type, i.label, i.id, i.pos, i.yaw, i.id == v.hover, false, i.live, i.failed, i.locked);
        }
    }
    const ConstructPalView* placing = v.palette.empty() ? nullptr : &v.palette[(std::min)(v.pal, (int)v.palette.size() - 1)];
    if (!v.grab && !v.hover && placing) {   // what a click would place, where
        float yaw = atan2f(v.fwd[0], v.fwd[2]) / kDeg + (placing->type == kConSpawn || placing->type == kConPiece ? 0.f : 180.f);
        if (v.rot > 0 && !v.noSnap) yaw = floorf(yaw / v.rot + 0.5f) * v.rot;
        if (placing->type == kConPiece) PieceMarker(dl, view, H, placing->label, 0, v.place, yaw, placing->size, false, true, true, false, false);
        else Marker(dl, view, H, placing->type, placing->type == kConSpawn ? std::string("Player spawn") : placing->label, 0, v.place, yaw, false, true, true, false, false);
    }
    ImVec2 c(W * 0.5f, H * 0.5f);   // reticle
    float cl = H * 0.010f, ct = fmaxf(1.f, H * 0.0018f);
    dl->AddLine(ImVec2(c.x - cl, c.y), ImVec2(c.x - cl * 0.35f, c.y), col::Orange, ct);
    dl->AddLine(ImVec2(c.x + cl * 0.35f, c.y), ImVec2(c.x + cl, c.y), col::Orange, ct);
    dl->AddLine(ImVec2(c.x, c.y - cl), ImVec2(c.x, c.y - cl * 0.35f), col::Orange, ct);
    dl->AddLine(ImVec2(c.x, c.y + cl * 0.35f), ImVec2(c.x, c.y + cl), col::Orange, ct);
    // top: the last message, else what you aim at
    char top[200] = {};
    if (toast) strncpy_s(top, v.toast.c_str(), _TRUNCATE);
    else if (v.grab) _snprintf_s(top, _TRUNCATE, "Moving %u", v.grab);
    else if (hov) _snprintf_s(top, _TRUNCATE, "%s  #%u%s", hov->label.c_str(), hov->id, hov->locked ? "  (locked)" : "");
    if (top[0]) banner(top, H * 0.09f, 1.f);

    // status panel: right side band at 32:9, top right of the view otherwise
    float pw = H * 0.34f, pad = H * 0.018f;
    float px0 = W - cx1 >= pw + H * 0.06f ? cx1 + H * 0.03f : W - pw - H * 0.03f;
    float py0 = H * 0.10f;
    float lineH = sm * 1.45f;
    float py1 = py0 + pad * 2.f + sm * 2.2f + lineH * 11.f;
    Panel(dl, ImVec2(px0, py0), ImVec2(px0 + pw, py1), 1.f);
    float y = py0 + pad, x = px0 + pad;
    Text(dl, Font::Small, ImVec2(x, y), col::Heading, "CONSTRUCT", sm * 0.12f);
    const char* mode = "EDIT";
    Text(dl, Font::Small, ImVec2(px0 + pw - pad - TextWidth(Font::Small, mode, sm * 0.12f), y), col::OrangeText, mode, sm * 0.12f);
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x, y), pw - pad * 2.f, 1.f);
    y += sm * 0.8f;
    auto row = [&](const char* k, const std::string& val, ImU32 vc) {
        Text(dl, Font::Small, ImVec2(x, y), col::IceDim, k);
        Text(dl, Font::Small, ImVec2(x + pw * 0.40f, y), vc, val.c_str());
        y += lineH;
    };
    auto count = [&](int n, int max) { char b[32]; if (max > 0) _snprintf_s(b, _TRUNCATE, "%d / %d", n, max); else _snprintf_s(b, _TRUNCATE, "%d", n); return std::string(b); };
    row("MAP", v.map + (v.dirty ? "  (unsaved)" : ""), v.dirty ? col::OrangeText : col::Ice);
    row("PLACING", placing ? (placing->type == kConSpawn ? std::string("Player spawn") : placing->label) : "-", col::SelText);
    char sn[96];
    if (v.noSnap) _snprintf_s(sn, _TRUNCATE, "off (Alt)");
    else _snprintf_s(sn, _TRUNCATE, "%s  /  %.0f deg", v.grid > 0 ? (std::to_string((int)v.grid) + " cm").c_str() : "no grid", v.rot);
    row("SNAP", sn, col::Ice);
    row("PLACE ON", v.free ? "carry, " + std::to_string((int)(v.hold / 100.f)) + " m ahead" : "surfaces", col::Ice);
    int total = (int)v.items.size();
    row("ITEMS", count(total, v.maxItems), total >= v.maxItems ? col::DangerText : col::Ice);
    row("VITAL SUITS", count(counts[kConVs], v.maxVs), counts[kConVs] >= v.maxVs ? col::DangerText : col::Ice);
    row("SPAWNERS", count(counts[kConSpawner], v.maxSpawners), counts[kConSpawner] >= v.maxSpawners ? col::DangerText : col::Ice);
    row("SPAWNS", count(counts[kConSpawn], 0) + (counts[kConSpawn] ? "" : "  (play: at the cursor)"), counts[kConSpawn] ? col::Ice : col::Muted);
    row("WEAPONS", count(counts[kConWeapon], 0), col::Ice);
    row("OBJECTS", count(counts[kConObject], 0), col::Ice);
    row("BLOCKS", count(counts[kConPiece], v.maxPieces), counts[kConPiece] >= v.maxPieces ? col::DangerText : col::Ice);

    // key hints along the bottom of the centre 16:9
    float hy = H - H * 0.05f, hx = cx0 + H * 0.04f;
    char play[16];
    _snprintf_s(play, _TRUNCATE, "%s", v.keyVk == 0xC0 ? "`" : (v.keyVk >= 'A' && v.keyVk <= 'Z') ? std::string(1, (char)v.keyVk).c_str() : "KEY");
    if (v.grab) {
        hx += Hint(dl, hx, hy, H, "LMB", "drop");
        hx += Hint(dl, hx, hy, H, "RMB", "cancel");
        hx += Hint(dl, hx, hy, H, "R", "rotate");
        hx += Hint(dl, hx, hy, H, "ARROWS", "nudge");
        hx += Hint(dl, hx, hy, H, "G", v.free ? "surface" : "carry");
        hx += Hint(dl, hx, hy, H, "ALT", "no snap");
    } else if (hov) {
        hx += Hint(dl, hx, hy, H, "LMB", "move");
        hx += Hint(dl, hx, hy, H, "R", "rotate");
        hx += Hint(dl, hx, hy, H, "CTRL+D", "duplicate");
        hx += Hint(dl, hx, hy, H, "DEL", "delete");
        hx += Hint(dl, hx, hy, H, "L", hov->locked ? "unlock" : "lock");
    } else {
        hx += Hint(dl, hx, hy, H, "LMB", "place");
        hx += Hint(dl, hx, hy, H, "TAB", "library");
        hx += Hint(dl, hx, hy, H, "WHEEL", "next item");
        hx += Hint(dl, hx, hy, H, "[ ]", "grid");
        hx += Hint(dl, hx, hy, H, "G", v.free ? "surface" : "carry");
    }
    hx += Hint(dl, hx, hy, H, "CTRL+Z", "undo");
    hx += Hint(dl, hx, hy, H, "CTRL+S", "save");
    Hint(dl, hx, hy, H, play, "play");
    (void)fs;
    Library(dl, v, W, H, cx0, dt);
}
