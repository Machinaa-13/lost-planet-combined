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
#include "../dev/construct_rot.h"
#include "../dev/freecam.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
using namespace ui;

constexpr float kPi = 3.14159265f, kDeg = kPi / 180.f;
const float kCentreUp[] = {90.f, 25.f, 220.f, 100.f, 90.f, 40.f, 0.f, 60.f, 60.f, 60.f, 60.f, 60.f};   // Forge4: + zones, teleporters; Forge6: + prefabs; Forge8: + lights, effects, sounds

ImU32 KindCol(int t, bool locked) {
    if (locked) return col::ConLocked;
    switch (t) {
    case kConSpawn: return col::ConSpawn;
    case kConWeapon: return col::ConWeapon;
    case kConVs: return col::ConVs;
    case kConObject: return col::ConObject;
    case kConPiece: return col::ConPiece;
    case kConZone: return col::ConZone;
    case kConTeleport: return col::ConTeleport;
    case kConPrefab: return col::ConPiece;   // Forge6
    case kConLight: return col::ConHeat;      // Forge8
    case kConEffect: return col::ConObject;
    case kConSound: return col::ConCold;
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
// Forge10: a dark edge under the world marks (outlines, rings, arrows, labels) so yellow and orange read on snow too
ImU32 EdgeOf(ImU32 c) { return IM_COL32(6, 8, 12, (int)(((c >> IM_COL32_A_SHIFT) & 0xFF) * 0.75f)); }
float g_edgePx = 1.f;   // set per frame from the screen height (ConstructUiDraw)
void Line3(ImDrawList* dl, const View& v, const float a[3], const float b[3], ImU32 c, float th) {
    ImVec2 pa, pb;
    if (Project(v, a, &pa) && Project(v, b, &pb)) {
        dl->AddLine(pa, pb, EdgeOf(c), th + 2.f * g_edgePx);
        dl->AddLine(pa, pb, c, th);
    }
}
float EdgeText(ImDrawList* dl, Font f, ImVec2 p, ImU32 c, const char* s) {
    ImU32 e = EdgeOf(c);
    float o = g_edgePx;
    static const float k[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (auto& d : k) Text(dl, f, ImVec2(p.x + d[0] * o, p.y + d[1] * o), e, s);
    return Text(dl, f, p, c, s);
}

void Marker(ImDrawList* dl, const View& v, float H, int t, const std::string& label, unsigned id, const float pos[3], float yaw,
            bool hover, bool ghost, bool live, bool failed, bool locked, bool occluded = false) {
    ImU32 c = KindCol(t, locked);
    if (ghost) c = Alpha(c, 0.5f);
    bool faint = occluded && !hover && !ghost;   // Forge3: behind a wall or a piece: faint, no name
    if (faint) c = Alpha(c, 0.28f);
    ImU32 edge = hover ? col::Orange : c;
    float th = fmaxf(1.f, H * 0.0016f);
    float rad = t == kConVs ? 250.f : t == kConObject ? 120.f : t == kConTeleport ? 100.f : 60.f;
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
    if (t == kConSpawn) dl->AddTriangle(ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y - s), ImVec2(sp.x + s, sp.y - s), EdgeOf(c), 2.f * g_edgePx);   // Forge10
    else if (t == kConSpawner) dl->AddQuad(ImVec2(sp.x, sp.y - s), ImVec2(sp.x + s, sp.y), ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y), EdgeOf(c), 2.f * g_edgePx);
    else dl->AddCircle(sp, s * 0.6f + g_edgePx, EdgeOf(c), 0, 1.5f * g_edgePx);
    if (t == kConSpawn) dl->AddTriangleFilled(ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y - s), ImVec2(sp.x + s, sp.y - s), c);
    else if (t == kConSpawner) dl->AddQuadFilled(ImVec2(sp.x, sp.y - s), ImVec2(sp.x + s, sp.y), ImVec2(sp.x, sp.y + s), ImVec2(sp.x - s, sp.y), c);
    else dl->AddCircleFilled(sp, s * 0.6f, live || ghost ? c : (faint ? Alpha(col::Danger, 0.28f) : col::Danger));
    if (hover) dl->AddCircle(sp, s * 1.9f, col::Orange, 0, th * 1.5f);
    if ((depth < 9000.f && !faint) || hover) {
        char b[96];
        if (id) _snprintf_s(b, _TRUNCATE, "%s  #%u%s%s", label.c_str(), id, locked ? "  LOCKED" : "", failed ? "  NOT SPAWNED" : "");
        else _snprintf_s(b, _TRUNCATE, "%s", label.c_str());
        float fs = FontSize(Font::Small);
        EdgeText(dl, Font::Small, ImVec2(sp.x + s + fs * 0.3f, sp.y - fs * 0.55f), hover ? col::OrangeText : (failed ? col::DangerText : c), b);   // Forge10: dark edge
    }
}

// a building block's outline: its box turned by yaw, pitch, roll (size: x width, y height, z depth; origin at the
// bottom centre; Forge5: construct_rot.h, the same turn as the kit's model and collision)
void PieceBox(ImDrawList* dl, const View& v, float H, const float pos[3], float yaw, const float size[3], ImU32 c, float pitch = 0.f, float roll = 0.f) {
    ConRot R(yaw, pitch, roll);
    float th = fmaxf(1.f, H * 0.0012f);
    float q[8][3];
    for (int k = 0; k < 8; k++) {
        float l[3] = {(k & 1 ? 0.5f : -0.5f) * size[0], k & 2 ? size[1] : 0.f, (k & 4 ? 0.5f : -0.5f) * size[2]}, w[3];
        R.apply(l, w);
        for (int j = 0; j < 3; j++) q[k][j] = pos[j] + w[j];
    }
    static const int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (auto& p : e) Line3(dl, v, q[p[0]], q[p[1]], c, th);
}
// pieces: the box, then the usual marker standing on its top
void PieceMarker(ImDrawList* dl, const View& v, float H, const std::string& label, unsigned id, const float pos[3], float yaw, const float size[3],
                 bool hover, bool ghost, bool live, bool failed, bool locked, bool occluded = false, int kind = kConPiece,   // Forge4: kind (kill zones too)
                 float pitch = 0.f, float roll = 0.f, ImU32 own = 0) {   // Forge5: tilt; Forge6: own = a colour of its own (heat / cold zones)
    ImU32 c = hover ? col::Orange : own && !locked ? own : KindCol(kind, locked);
    PieceBox(dl, v, H, pos, yaw, size, ghost ? Alpha(c, 0.5f) : Alpha(c, occluded && !hover ? 0.18f : live ? 0.55f : 1.f), pitch, roll);
    float up[3] = {0.f, size[1], 0.f}, top[3];
    ConRot(yaw, pitch, roll).apply(up, top);
    for (int j = 0; j < 3; j++) top[j] += pos[j];
    Marker(dl, v, H, kind, label, id, top, yaw, hover, ghost, live, failed, locked, occluded);
}

// Forge6: kill / heat / cold zones by class
ImU32 ZoneCol(const std::string& cls) { return cls == "heatzone" ? col::ConHeat : cls == "coldzone" ? col::ConCold : 0; }
std::string ZoneLabel(const ConstructItemView& i) {
    char b[64];
    if (i.cls == "heatzone") _snprintf_s(b, _TRUNCATE, "Heat zone  T-ENG +%.0f / s", i.rate);
    else if (i.cls == "coldzone") _snprintf_s(b, _TRUNCATE, "Cold zone  T-ENG -%.0f / s", i.rate);
    else return i.soft ? "Soft kill zone" : "Kill zone";
    return b;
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
std::string g_libConfirm;   // Forge7: the prefab asking "delete?" (Enter / A yes, Esc / B keep)

void Library(ImDrawList* dl, const ConstructView& v, float W, float H, float cx0, float dt) {
    ConstructLibInput in;
    ConstructLibraryTake(&in);
    if (!ConstructLibraryOpen()) { g_libAppear = 0.f; g_search.clear(); g_libSel = -1; g_libConfirm.clear(); return; }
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
    // Forge7: prefab rows: Delete / pad Y asks, then Enter / A deletes (Ctrl+Z brings it back); F2 / pad Start renames
    const ConstructPalView* selPal = g_libSel >= 0 && g_libSel < (int)rows.size() && !rows[g_libSel].head ? &v.palette[rows[g_libSel].pal] : nullptr;
    bool selPrefab = selPal && selPal->type == kConPrefab;
    if (!g_libConfirm.empty() && (in.up || in.down || in.click || !selPrefab || selPal->cls != g_libConfirm)) g_libConfirm.clear();
    if (selPrefab && in.del) g_libConfirm = selPal->cls;
    if (selPrefab && in.rename) { g_libConfirm.clear(); ConstructPrefabRename(selPal->cls); }
    if (!g_libConfirm.empty()) {
        if (in.enter) { ConstructPrefabDelete(g_libConfirm); g_libConfirm.clear(); }
        in.enter = false;
        if (in.back) { g_libConfirm.clear(); in.back = false; }
    }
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
        if (i == g_libSel && !g_libConfirm.empty()) {   // Forge7: the delete question, on the row itself
            const char* ask = "DELETE?";
            Text(dl, Font::Small, ImVec2(p1.x - TextWidth(Font::Small, ask) - sm * 0.4f, ry + (rowH - sm) * 0.5f), Alpha(col::DangerText, a), ask, sm * 0.08f);
        } else if (r.pal == v.pal) {
            const char* cur = "PLACING";
            Text(dl, Font::Small, ImVec2(p1.x - TextWidth(Font::Small, cur) - sm * 0.4f, ry + (rowH - sm) * 0.5f), Alpha(col::OrangeText, a), cur);
        }
    }
    if (picks.empty()) Text(dl, Font::Body, ImVec2(x0 + pad, listTop), Alpha(col::Muted, a), "nothing matches");
    float hy = y1 - pad - sm * 1.2f, hx = x0 + pad;
    if (!g_libConfirm.empty()) {   // Forge7
        hx += Hint(dl, hx, hy, H, v.pad ? "A" : "ENTER", "delete it");
        hx += Hint(dl, hx, hy, H, v.pad ? "B" : "ESC", "keep it");
    } else {
        hx += Hint(dl, hx, hy, H, v.pad ? "A" : "ENTER", "place this");
        if (selPrefab) {
            hx += Hint(dl, hx, hy, H, v.pad ? "MENU" : "F2", "rename");
            hx += Hint(dl, hx, hy, H, v.pad ? "Y" : "DEL", "delete");
        }
        hx += Hint(dl, hx, hy, H, v.pad ? "B" : "ESC", "close");
    }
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

// ---------------------------------------------------------------- name field (Forge7; centred, over everything)
// Ctrl+G / LB+Y: save the selection as a prefab under a name; F2 / Start on a library prefab: rename it. Opens with
// the suggested name marked: the first key typed replaces it, Backspace clears it. Pad: D-pad up / down change the
// last letter, right adds one, left removes one; A saves, B cancels
const char kSpell[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_";
int g_nameMode;
std::string g_nameText;
bool g_nameFresh;
float g_nameAppear, g_nameBlink;

void NameField(ImDrawList* dl, const ConstructView& v, float W, float H, float dt) {
    int mode = ConstructNameOpen();
    if (!mode) { g_nameMode = 0; g_nameAppear = 0.f; return; }
    ConstructLibInput in;
    ConstructNameTake(&in);
    if (mode != g_nameMode) { g_nameMode = mode; g_nameText = ConstructNameInitial(); g_nameFresh = true; g_nameBlink = 0.f; }
    g_nameAppear = ReduceMotion() ? 1.f : Approach(g_nameAppear, 1.f, 16.f, dt);
    g_nameBlink += dt;
    float a = g_nameAppear;
    if (!in.typed.empty()) { if (g_nameFresh) g_nameText.clear(); g_nameText += in.typed; g_nameFresh = false; }
    if (in.backspace) { if (g_nameFresh) g_nameText.clear(); else if (!g_nameText.empty()) g_nameText.pop_back(); g_nameFresh = false; }
    if (in.right) { g_nameText += g_nameText.empty() ? 'A' : 'a'; g_nameFresh = false; }
    if (in.left && !g_nameText.empty()) { g_nameText.pop_back(); g_nameFresh = false; }
    if ((in.up || in.down) && !g_nameText.empty()) {
        const char* at = strchr(kSpell, g_nameText.back());
        int n = (int)sizeof(kSpell) - 1, k = at ? (int)(at - kSpell) : 0;
        g_nameText.back() = kSpell[(k + (in.down ? 1 : n - 1)) % n];
        g_nameFresh = false;
    }
    if (g_nameText.size() > 40) g_nameText.resize(40);
    // what the name would do: the same as another prefab (save: replaces it; rename: refused)
    std::string trimmed = g_nameText;
    while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
    std::string old = mode == 2 ? ConstructNameOld() : std::string(), clash;
    for (auto& p : v.palette)
        if (p.type == kConPrefab && LowerS(p.cls) == LowerS(trimmed) && LowerS(p.cls) != LowerS(old)) clash = p.cls;
    bool canSave = !trimmed.empty() && !(mode == 2 && !clash.empty());
    if (in.enter && canSave) { ConstructNameDone(trimmed); g_nameMode = 0; return; }
    if (in.back) { ConstructNameCancel(); g_nameMode = 0; return; }
    // the panel
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small), pad = H * 0.022f;
    float pw = H * 0.62f, ph = fs * 1.6f + sm * 6.2f + pad * 2.f;
    float x0 = (W - pw) * 0.5f, y0 = H * 0.36f, x1 = x0 + pw, y1 = y0 + ph;
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y1), a, true);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::Heading, a), mode == 2 ? "RENAME PREFAB" : "SAVE AS PREFAB", sm * 0.12f);
    if (mode == 1) {
        char b[48];
        _snprintf_s(b, _TRUNCATE, "%d ITEMS", v.selCount);
        Text(dl, Font::Small, ImVec2(x1 - pad - TextWidth(Font::Small, b), y), Alpha(col::HeadingDim, a), b);
    }
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x0 + pad, y), pw - pad * 2.f, a);
    y += sm * 0.8f;
    ImVec2 fa(x0 + pad, y), fb(x1 - pad, y + fs * 1.6f);
    ValueBox(dl, fa, fb, a, true, H);
    ImVec2 tp(fa.x + fs * 0.45f, fa.y + fs * 0.3f);
    float tw = TextWidth(Font::Body, g_nameText.c_str());
    if (g_nameFresh && !g_nameText.empty())   // the suggestion, marked: typing replaces it
        dl->AddRectFilled(ImVec2(tp.x - fs * 0.1f, tp.y - fs * 0.05f), ImVec2(tp.x + tw + fs * 0.1f, tp.y + fs * 1.05f), Alpha(WithA(col::Orange, 90), a));
    if (g_nameText.empty()) Text(dl, Font::Body, tp, Alpha(col::Muted, a), "type a name");
    else Text(dl, Font::Body, tp, Alpha(g_nameFresh ? col::SelText : col::Ice, a), g_nameText.c_str());
    if (!g_nameFresh && (ReduceMotion() || fmodf(g_nameBlink, 1.f) < 0.6f)) {
        float cx = tp.x + tw + fs * 0.08f;
        dl->AddRectFilled(ImVec2(cx, tp.y), ImVec2(cx + fs * 0.08f, tp.y + fs), Alpha(col::Orange, a));
    }
    y = fb.y + sm * 0.7f;
    std::string note;
    ImU32 nc = col::IceDim;
    if (mode == 2 && !clash.empty()) { note = "there is a prefab called " + clash + " already"; nc = col::DangerText; }
    else if (!clash.empty()) { note = "replaces the prefab " + clash + " (Ctrl+Z brings it back)"; nc = col::OrangeText; }
    else if (mode == 2) note = "was " + old;
    else note = "letters, digits, space, - and _ (in the library on every map)";
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(nc, a), note.c_str());
    float hy = y1 - pad - sm * 1.1f, hx = x0 + pad;
    if (v.pad) {
        hx += Hint(dl, hx, hy, H, "D-PAD", "spell");
        if (canSave) hx += Hint(dl, hx, hy, H, "A", mode == 2 ? "rename" : "save");
        hx += Hint(dl, hx, hy, H, "B", "cancel");
    } else {
        if (canSave) hx += Hint(dl, hx, hy, H, "ENTER", mode == 2 ? "rename" : "save");
        hx += Hint(dl, hx, hy, H, "ESC", "cancel");
    }
}

// ---------------------------------------------------------------- a question (Forge8: load / save would replace something)
float g_askAppear;
void AskPanel(ImDrawList* dl, const ConstructView& v, float W, float H, float dt) {
    if (v.ask.empty()) { g_askAppear = 0.f; return; }
    g_askAppear = ReduceMotion() ? 1.f : Approach(g_askAppear, 1.f, 16.f, dt);
    float a = g_askAppear;
    std::vector<std::string> lines;
    for (size_t s = 0, e; s <= v.ask.size(); s = e + 1) { e = v.ask.find('\n', s); if (e == std::string::npos) e = v.ask.size(); lines.push_back(v.ask.substr(s, e - s)); }
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small), pad = H * 0.022f;
    float pw = H * 0.62f;
    for (auto& l : lines) pw = (std::max)(pw, TextWidth(Font::Body, l.c_str()) + pad * 2.f);
    float ph = sm * 2.2f + fs * 1.35f * lines.size() + sm * 2.6f + pad * 2.f;
    float x0 = (W - pw) * 0.5f, y0 = H * 0.34f, x1 = x0 + pw, y1 = y0 + ph;
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y1), a, true);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::Heading, a), v.askTitle.empty() ? "SAVED LAYOUT" : v.askTitle.c_str(), sm * 0.12f);
    Text(dl, Font::Small, ImVec2(x1 - pad - TextWidth(Font::Small, v.map.c_str()), y), Alpha(col::OrangeText, a), v.map.c_str());
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x0 + pad, y), pw - pad * 2.f, a);
    y += sm * 0.8f;
    for (auto& l : lines) { Text(dl, Font::Body, ImVec2(x0 + pad, y), Alpha(col::Ice, a), l.c_str()); y += fs * 1.35f; }
    float hy = y1 - pad - sm * 1.1f, hx = x0 + pad;
    hx += Hint(dl, hx, hy, H, v.pad ? "A" : "ENTER", v.askYes.c_str());
    Hint(dl, hx, hy, H, v.pad ? "B" : "ESC", v.askNo.c_str());
}

// ---------------------------------------------------------------- help (Forge8: H / F1 / pad Back): every key in one place
struct HelpLine { const char* key; const char* what; };
const HelpLine kHelpKeys[] = {
    {"MOUSE", "look"}, {"W A S D", "fly"}, {"SPACE / C", "up / down"}, {"SHIFT / ALT", "fast / slow (Alt: no snap)"},
    {"LEFT CLICK", "place, pick up, put down"}, {"RIGHT CLICK", "cancel / clear the selection"},
    {"WHEEL", "next item (carrying: nearer / farther)"}, {"TAB  O  1", "library (search by typing)"},
    {"E", "settings of what you aim at"}, {"M", "map settings: load, auto-save, leave"},
    {"R / SHIFT+R", "turn"}, {"T / F", "tilt (blocks, kill zones)"}, {"CTRL+R", "level"},
    {"ARROWS  PGUP PGDN", "nudge one grid step"}, {"N", "nudge on world axes"}, {"[ ]  SHIFT+[ ]", "grid / turn step"},
    {"G", "carry: on surfaces / free"}, {"L", "lock"}, {"DEL / X", "delete"},
    {"SHIFT+CLICK", "select"}, {"CTRL+SHIFT+CLICK x2", "box select"}, {"CTRL+A", "select all"},
    {"CTRL+D", "duplicate (right click takes it back)"}, {"CTRL+G", "save the selection as a prefab"}, {"CTRL+F", "drop to the floor"},
    {"CTRL+Z / CTRL+Y", "undo / redo"}, {"CTRL+S / CTRL+O", "save / load this map"}, {"CONSTRUCT KEY", "play-test / edit"},
};
const HelpLine kHelpPad[] = {
    {"LEFT STICK / RIGHT STICK", "fly / look"}, {"LB / RB", "down / up"}, {"LT", "fast (holding: precise)"},
    {"A", "place, pick up, put down"}, {"B", "cancel / clear"}, {"X", "settings (aimed at) / library"},
    {"LB+X", "map settings: load, auto-save, leave"}, {"Y", "delete"}, {"LB+A", "select"}, {"LB+Y", "save as prefab"},
    {"D-PAD DOWN", "duplicate"}, {"D-PAD LEFT / RIGHT", "lock / level"}, {"D-PAD UP", "snap on / off"},
    {"RT + RIGHT STICK", "turn / nearer, farther"}, {"RT + D-PAD", "tilt"},
    {"LB+RB + LEFT / RIGHT", "undo / redo"}, {"LB+RB + UP / DOWN", "save / carry mode"}, {"LB+RB + X", "nudge on world axes"},
    {"L3+R3", "play-test / edit"}, {"BACK", "this help"},
};
float g_helpAppear;
void HelpPanel(ImDrawList* dl, const ConstructView& v, float W, float H, float dt) {
    if (!ConstructHelpOpen()) { g_helpAppear = 0.f; return; }
    g_helpAppear = ReduceMotion() ? 1.f : Approach(g_helpAppear, 1.f, 16.f, dt);
    float a = g_helpAppear, sm = FontSize(Font::Small), pad = H * 0.022f, rowH = sm * 1.42f;
    const int nk = (int)(sizeof(kHelpKeys) / sizeof(kHelpKeys[0])), np = (int)(sizeof(kHelpPad) / sizeof(kHelpPad[0]));
    int rows = (std::max)((nk + 1) / 2, np);
    float pw = (std::min)(W * 0.94f, H * 1.74f), inner = pw - pad * 2.f;
    float ph = pad * 2.f + sm * 2.4f + sm * 1.6f + rows * rowH + sm * 1.8f;
    float x0 = (W - pw) * 0.5f, y0 = (std::max)(H * 0.04f, (H - ph) * 0.5f), x1 = x0 + pw, y1 = y0 + ph;
    dl->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(W, H), Alpha(WithA(col::Shade, 170), a));   // the scene dims behind (readable over anything)
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y1), a, true);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::Heading, a), "CONSTRUCT  -  KEYS", sm * 0.12f);
    const char* note = "notes\\construct-guide.md has the plain guide";
    Text(dl, Font::Small, ImVec2(x1 - pad - TextWidth(Font::Small, note), y), Alpha(col::IceDim, a), note);
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x0 + pad, y), pw - pad * 2.f, a);
    y += sm * 1.0f;
    float cw[3] = {inner * 0.30f, inner * 0.31f, inner * 0.39f};   // keyboard, keyboard, controller
    float cx[3] = {x0 + pad, x0 + pad + cw[0], x0 + pad + cw[0] + cw[1]};
    Text(dl, Font::Small, ImVec2(cx[0], y), Alpha(col::OrangeText, a), "KEYBOARD AND MOUSE", sm * 0.08f);
    Text(dl, Font::Small, ImVec2(cx[2], y), Alpha(col::OrangeText, a), "CONTROLLER", sm * 0.08f);
    y += sm * 1.6f;
    auto line = [&](float x, float yy, const HelpLine& l, float kw) {
        Text(dl, Font::Small, ImVec2(x, yy), Alpha(col::Ice, a), l.key);
        Text(dl, Font::Small, ImVec2(x + kw, yy), Alpha(col::IceDim, a), l.what);
    };
    for (int k = 0; k < nk; k++) { int c = k < (nk + 1) / 2 ? 0 : 1; line(cx[c], y + (k % ((nk + 1) / 2)) * rowH, kHelpKeys[k], cw[c] * 0.40f); }
    for (int k = 0; k < np; k++) line(cx[2], y + k * rowH, kHelpPad[k], cw[2] * 0.45f);
    float hy = y1 - pad - sm * 1.1f, hx = x0 + pad;
    Hint(dl, hx, hy, H, v.pad ? "B / BACK" : "H / ESC", "close");
}

// ---------------------------------------------------------------- item settings (Forge3; left band, E on an item)
// One row per setting of the item's kind; Up / Down pick a row, Left / Right (or the wheel, or a click on the value's
// left / right half) change it. Each change is one undoable edit on the game thread (ConstructSetProp).
const float kRespawnSteps[] = {0, 5, 10, 15, 20, 30, 45, 60, 90, 120, 180};
const int kAmmoSteps[] = {0, 25, 50, 100, 150, 200, 300, 500, 999};
int g_propSel;
unsigned g_propItem;
float g_propAppear;
std::string g_propEdit;   // Forge5: a number being typed into the selected row (empty = none)
int g_propEditField;

template <class V, size_t N> int StepIndex(const V (&steps)[N], V cur) {
    int best = 0;
    for (int k = 0; k < (int)N; k++) if (fabsf((float)steps[k] - (float)cur) < fabsf((float)steps[best] - (float)cur)) best = k;
    return best;
}

void Props(ImDrawList* dl, const ConstructView& v, float W, float H, float cx0, float dt) {
    ConstructLibInput in;
    unsigned id = ConstructPropsItem();
    if (!id) { g_propAppear = 0.f; g_propItem = 0; return; }
    ConstructPropsTake(&in);
    const ConstructItemView* it = nullptr;
    for (auto& i : v.items) if (i.id == id) it = &i;
    bool isMap = id == kConstructMapId;   // Forge7: the map's settings (M, E on nothing, LB + X)
    ConstructItemView mapIt{kConstructMapId, -1, "", {0, 0, 0}, 0.f, false, false, false, "This map"};
    if (isMap) it = &mapIt;
    if (!it) { ConstructPropsClose(); return; }
    if (g_propItem != id) { g_propItem = id; g_propSel = 0; g_propEdit.clear(); }
    g_propAppear = ReduceMotion() ? 1.f : Approach(g_propAppear, 1.f, 14.f, dt);
    float a = g_propAppear;
    // the rows of this kind: field, name, value text, and what Left / Right set
    struct Row { int field; const char* name; std::string val; float dec, inc; bool can; };
    std::vector<Row> rows;
    char b[64];
    auto respawnRow = [&]() {
        int k = StepIndex(kRespawnSteps, it->respawn);
        if (it->respawn <= 0) _snprintf_s(b, _TRUNCATE, "never"); else _snprintf_s(b, _TRUNCATE, "%.0f s", it->respawn);
        rows.push_back({kPropRespawn, it->type == kConSpawner ? "RESPAWN (EACH)" : "RESPAWN", b, kRespawnSteps[(std::max)(0, k - 1)],
                        kRespawnSteps[(std::min)((int)(sizeof(kRespawnSteps) / sizeof(float)) - 1, k + 1)], true});
    };
    static const int kSpeeds[] = {25, 50, 75, 100, 125, 150, 200};
    static const int kGravities[] = {0, 17, 38, 50, 100, 150, 200, 300};
    static const int kModePresets[] = {0, 1 << kModeElim, 1 << kModeTeam, 1 << kModePost, 1 << kModeEgg, 1 << kModeFugitive,
                                       (1 << kModeTeam) | (1 << kModePost) | (1 << kModeEgg), (1 << kModeElim) | (1 << kModeFugitive)};
    auto stepOf = [](const int* s, int n, int cur, int d) {   // the next step up / down from cur
        int at = 0;
        for (int k = 0; k < n; k++) if (abs(s[k] - cur) < abs(s[at] - cur)) at = k;
        return s[(std::max)(0, (std::min)(n - 1, at + d))];
    };
    if (isMap) {   // Forge7: map-wide settings (saved with the layout; one undo step each)
        const int ns = (int)(sizeof(kSpeeds) / sizeof(int)), ng = (int)(sizeof(kGravities) / sizeof(int));
        _snprintf_s(b, _TRUNCATE, v.mapSpeed == 100 ? "normal" : "%d %%", v.mapSpeed);
        rows.push_back({kPropMapSpeed, "GAME SPEED (PLAY)", b, (float)stepOf(kSpeeds, ns, v.mapSpeed, -1), (float)stepOf(kSpeeds, ns, v.mapSpeed, 1), true});
        if (v.mapGravity == 100) _snprintf_s(b, _TRUNCATE, "normal");
        else if (v.mapGravity == 0) _snprintf_s(b, _TRUNCATE, "none (floats)");
        else if (v.mapGravity == 17) _snprintf_s(b, _TRUNCATE, "moon (17 %%)");
        else if (v.mapGravity == 38) _snprintf_s(b, _TRUNCATE, "mars (38 %%)");
        else _snprintf_s(b, _TRUNCATE, "%d %%", v.mapGravity);
        rows.push_back({kPropMapGravity, "PHYSICS GRAVITY", b, (float)stepOf(kGravities, ng, v.mapGravity, -1), (float)stepOf(kGravities, ng, v.mapGravity, 1), true});
        rows.push_back({kPropMapWeather, "WEATHER", v.mapWeather ? "on" : "off", v.mapWeather ? 0.f : 1.f, v.mapWeather ? 0.f : 1.f, true});
        rows.push_back({kPropMapFog, "FOG", v.mapFog ? "on" : "off", v.mapFog ? 0.f : 1.f, v.mapFog ? 0.f : 1.f, true});
        rows.push_back({kPropMapPreview, "PLAY-TEST AS", ConstructModeLabel(v.mapPreview), (float)(v.mapPreview <= -1 ? kModeCount - 1 : v.mapPreview - 1),
                        (float)(v.mapPreview >= kModeCount - 1 ? -1 : v.mapPreview + 1), true});
        // Forge9: the level's own mission under the layout in play-tests; the level's pickups / Vital Suits (reloads)
        rows.push_back({kPropMapMission, "MISSION", v.mapMission ? "on (in play-tests)" : "off (empty map)", v.mapMission ? 0.f : 1.f, v.mapMission ? 0.f : 1.f, true});
        if (v.inMode) rows.push_back({kPropMapLevelItems, "LEVEL PICKUPS", v.mapLevelItems ? "on" : "off", v.mapLevelItems ? 0.f : 1.f, v.mapLevelItems ? 0.f : 1.f, true});
        // Forge8: the saved layout (Ctrl+O on the keyboard; this row for the pad) and the auto-save interval
        rows.push_back({kPropMapLoad, "SAVED LAYOUT", "press to load", 0.f, 0.f, true});
        static const int kAuto[] = {0, 1, 2, 3, 5, 10, 15, 30};
        const int na = (int)(sizeof(kAuto) / sizeof(int));
        if (v.autoSaveMin <= 0) _snprintf_s(b, _TRUNCATE, "off"); else _snprintf_s(b, _TRUNCATE, "every %d min", v.autoSaveMin);
        rows.push_back({kPropMapAutoSave, "AUTO-SAVE", b, (float)stepOf(kAuto, na, v.autoSaveMin, -1), (float)stepOf(kAuto, na, v.autoSaveMin, 1), true});
        rows.push_back({kPropMapLeave, "LEAVE CONSTRUCT", v.inMode ? "to the main menu" : "back to normal play", 0.f, 0.f, true});   // Forge8 (ForgeCheck 27)
    }
    switch (it->type) {
    case kConSpawn:
        rows.push_back({kPropTeam, "TEAM", it->team ? std::to_string(it->team) : "any", (float)(std::max)(0, it->team - 1), (float)(std::min)(4, it->team + 1), true});
        rows.push_back({kPropOrder, "START ORDER", it->order ? std::to_string(it->order) : "-", (float)(std::max)(0, it->order - 1), (float)(std::min)(16, it->order + 1), true});
        break;
    case kConWeapon: {
        int k = StepIndex(kAmmoSteps, it->ammo);
        rows.push_back({kPropAmmo, "AMMO", it->ammo ? std::to_string(it->ammo) + " rounds" : "the weapon's own", (float)kAmmoSteps[(std::max)(0, k - 1)],
                        (float)kAmmoSteps[(std::min)((int)(sizeof(kAmmoSteps) / sizeof(int)) - 1, k + 1)], true});
        respawnRow();
        break;
    }
    case kConVs: case kConObject: respawnRow(); break;
    case kConZone: {   // Forge4: the box (50 cm steps) and hard / soft
        static const char* dims[3] = {"WIDTH", "HEIGHT", "DEPTH"};
        static const int fields[3] = {kPropWidth, kPropHeight, kPropDepth};
        {   // Forge6: kill / heat / cold (the zone's class)
            std::vector<int> kinds;
            int at = 0;
            for (int k = 0; k < (int)v.palette.size(); k++) if (v.palette[k].type == kConZone) { if (v.palette[k].cls == it->cls) at = (int)kinds.size(); kinds.push_back(k); }
            int n = (int)kinds.size();
            static const char* names[] = {"kill", "heat: T-ENG in", "cold: T-ENG out"};
            const char* nm = it->cls == "heatzone" ? names[1] : it->cls == "coldzone" ? names[2] : names[0];
            if (n > 1) rows.push_back({kPropType, "KIND", nm, (float)kinds[(at - 1 + n) % n], (float)kinds[(at + 1) % n], true});
        }
        if (it->cls == "killzone") rows.push_back({kPropSoft, "KILLS", it->soft ? "after 10 s inside" : "at once", 0.f, 1.f, true});
        else {
            _snprintf_s(b, _TRUNCATE, "%.0f T-ENG / s", it->rate);
            rows.push_back({kPropRate, "RATE", b, (std::max)(10.f, it->rate - 10.f), (std::min)(1000.f, it->rate + 10.f), true});
        }
        for (int k : {0, 2, 1}) {
            _snprintf_s(b, _TRUNCATE, "%.1f m", it->size[k] / 100.f);
            rows.push_back({fields[k], dims[k], b, (std::max)(50.f, it->size[k] - 50.f), (std::min)(20000.f, it->size[k] + 50.f), true});
        }
        break;
    }
    case kConTeleport:
        rows.push_back({kPropChannel, "CHANNEL", std::to_string(it->channel), (float)(std::max)(1, it->channel - 1), (float)(std::min)(9, it->channel + 1), true});
        break;
    case kConLight: {   // Forge8: colour preset, brightness, reach
        static const float kBright[] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f};
        const int nb = (int)(sizeof(kBright) / sizeof(float));
        int at = 0;
        for (int k = 0; k < nb; k++) if (fabsf(kBright[k] - it->bright) < fabsf(kBright[at] - it->bright)) at = k;
        rows.push_back({kPropColour, "COLOUR", ConstructFxColourName(it->colour), (float)(it->colour - 1), (float)(it->colour + 1), true});
        _snprintf_s(b, _TRUNCATE, "x %.2g", it->bright);
        rows.push_back({kPropBright, "BRIGHTNESS", b, kBright[(std::max)(0, at - 1)], kBright[(std::min)(nb - 1, at + 1)], true});
        _snprintf_s(b, _TRUNCATE, "%.0f m", it->range / 100.f);
        rows.push_back({kPropRange, "REACH", b, (std::max)(100.f, it->range - 100.f), (std::min)(5000.f, it->range + 100.f), true});
        break;
    }
    case kConEffect: case kConSound: {   // Forge8: the request (sounds), then how soon it fires again
        if (it->type == kConSound) {
            int n = (int)v.reqNums.size(), at = 0;
            for (int k = 0; k < n; k++) if (v.reqNums[k] == it->request) at = k;
            std::string t = "#" + std::to_string(it->request);
            if (n) t += v.req3d[at] ? "  (at the spot)" : "  (heard everywhere)";
            rows.push_back({kPropRequest, "REQUEST", t, n ? (float)v.reqNums[(at - 1 + n) % n] : 0.f, n ? (float)v.reqNums[(at + 1) % n] : 0.f, n > 1});
        }
        int k = StepIndex(kRespawnSteps, it->respawn);
        if (it->respawn <= 0) _snprintf_s(b, _TRUNCATE, it->type == kConEffect ? "never (once)" : "never (once)");
        else _snprintf_s(b, _TRUNCATE, "%.0f s", it->respawn);
        rows.push_back({kPropRespawn, it->type == kConEffect ? "AGAIN AFTER IT ENDS" : "PLAY AGAIN EVERY", b, kRespawnSteps[(std::max)(0, k - 1)],
                        kRespawnSteps[(std::min)((int)(sizeof(kRespawnSteps) / sizeof(float)) - 1, k + 1)], true});
        break;
    }
    case kConSpawner: {
        std::vector<int> types;
        int at = -1;
        for (int k = 0; k < (int)v.palette.size(); k++)
            if (v.palette[k].type == kConSpawner) { if (v.palette[k].cls == it->cls) at = (int)types.size(); types.push_back(k); }
        if (!types.empty()) {
            int n = (int)types.size(), c = at < 0 ? 0 : at;
            rows.push_back({kPropType, "TYPE", it->label, (float)types[(c - 1 + n) % n], (float)types[(c + 1) % n], n > 1});
        }
        rows.push_back({kPropCount, "ALIVE AT ONCE", std::to_string(it->count), (float)(std::max)(1, it->count - 1), (float)(std::min)(8, it->count + 1), true});
        respawnRow();
        break;
    }
    case kConPiece:   // Forge10: the surface (concrete, metal, wood, snow-covered); the next pieces you place get it too
        if (it->style >= 0) rows.push_back({kPropStyle, "SURFACE", it->styleLabel, (float)(it->style - 1), (float)(it->style + 1), true});
        break;
    default: break;
    }
    if (!isMap) {   // Forge7: gametype labels (later Versus): which modes the item is in
        const int np = (int)(sizeof(kModePresets) / sizeof(int));
        int at = 0;
        for (int k = 0; k < np; k++) if (kModePresets[k] == it->modes) at = k;
        std::string t = ConstructModesText(it->modes);
        rows.push_back({kPropModes, "GAMETYPES", t, (float)kModePresets[(at - 1 + np) % np], (float)kModePresets[(at + 1) % np], true});
    }
    // Forge5: exact coordinates: position in metres (one grid step, 1 cm with Alt; typed: metres), angles in degrees
    // (one rotation step, 1 degree with Alt; typed: degrees), then reset rotation and snap to grid now
    int firstCoord = isMap ? -1 : (int)rows.size();
    if (!isMap) {
    float gs = v.noSnap ? 1.f : (v.grid > 0 ? v.grid : 10.f), rs = v.noSnap ? 1.f : (v.rot > 0 ? v.rot : 15.f);
    static const char* axn[3] = {"POSITION X", "POSITION Y (UP)", "POSITION Z"};
    static const int axf[3] = {kPropX, kPropY, kPropZ};
    for (int k = 0; k < 3; k++) {
        _snprintf_s(b, _TRUNCATE, "%.2f m", it->pos[k] / 100.f);
        rows.push_back({axf[k], axn[k], b, it->pos[k] - gs, it->pos[k] + gs, true});
    }
    _snprintf_s(b, _TRUNCATE, "%.1f deg", it->yaw);
    rows.push_back({kPropYaw, it->type == kConPiece ? "YAW (FACING)" : "FACING", b, it->yaw - rs, it->yaw + rs, true});
    bool tilts = it->type == kConPiece || it->type == kConZone;   // Forge6: kill zones tilt too
    if (tilts) {
        _snprintf_s(b, _TRUNCATE, "%.1f deg", it->pitch);
        rows.push_back({kPropPitch, "PITCH (FRONT UP)", b, it->pitch - rs, it->pitch + rs, true});
        _snprintf_s(b, _TRUNCATE, "%.1f deg", it->roll);
        rows.push_back({kPropRoll, "ROLL (SIDE UP)", b, it->roll - rs, it->roll + rs, true});
    }
    rows.push_back({kPropResetRot, "RESET ROTATION", it->yaw == 0.f && it->pitch == 0.f && it->roll == 0.f ? "level" : "press to level", 0.f, 0.f, true});
    _snprintf_s(b, _TRUNCATE, "to %.0f cm / %.0f deg", v.grid > 0 ? v.grid : 10.f, v.rot > 0 ? v.rot : 15.f);
    rows.push_back({kPropSnapNow, "SNAP TO GRID NOW", b, 0.f, 0.f, true});
    rows.push_back({kPropFloor, "DROP TO FLOOR", "press to drop", 0.f, 0.f, true});   // Forge6
    }
    int lastCoord = isMap ? -1 : (int)rows.size();
    if (!isMap) rows.push_back({kPropLock, "LOCKED", it->locked ? "yes" : "no", 0.f, 1.f, true});
    int n = (int)rows.size();
    if (in.field) for (int r = 0; r < n; r++) if (rows[r].field == in.field) { g_propSel = r; g_propEdit.clear(); }
    if (in.up || in.down) g_propEdit.clear();
    if (in.up) g_propSel = (g_propSel + n - 1) % n;
    if (in.down) g_propSel = (g_propSel + 1) % n;
    g_propSel = (std::max)(0, (std::min)(n - 1, g_propSel));
    // typing a number into a coordinate row: Enter sets it, Backspace edits, Esc drops the typing (a second Esc closes)
    int selField = rows[g_propSel].field;
    bool typable = selField == kPropX || selField == kPropY || selField == kPropZ || selField == kPropYaw || selField == kPropPitch || selField == kPropRoll;
    if (g_propEditField != selField) g_propEdit.clear();
    if (typable && !in.typed.empty()) { g_propEdit += in.typed; g_propEditField = selField; if (g_propEdit.size() > 10) g_propEdit.resize(10); }
    if (in.backspace && !g_propEdit.empty()) g_propEdit.pop_back();
    bool editing = typable && !g_propEdit.empty();
    if (editing && in.back) { g_propEdit.clear(); in.back = false; }
    if (in.enter) {
        if (editing) {
            char* end = nullptr;
            float val = strtof(g_propEdit.c_str(), &end);
            if (end && end != g_propEdit.c_str()) ConstructSetProp(it->id, selField, (selField == kPropX || selField == kPropY || selField == kPropZ) ? val * 100.f : val);
            g_propEdit.clear();
        } else if (selField == kPropResetRot || selField == kPropSnapNow || selField == kPropFloor || selField == kPropMapLoad || selField == kPropMapLeave) ConstructSetProp(it->id, selField, 0.f);
    }
    // geometry: the left side band at 32:9, else over the view (as the library)
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small), pad = H * 0.02f;
    float pw = H * 0.40f, rowH = fs * 1.6f;
    float x0 = cx0 >= pw + H * 0.06f ? cx0 - pw - H * 0.03f : H * 0.03f, x1 = x0 + pw;
    float y0 = H * 0.10f, y1 = y0 + pad * 2.f + sm * 2.2f + fs * 1.6f + rowH * n + sm * 2.4f;
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x1, y1), a, true);
    float y = y0 + pad;
    Text(dl, Font::Small, ImVec2(x0 + pad, y), Alpha(col::Heading, a), isMap ? "MAP SETTINGS" : "SETTINGS", sm * 0.12f);
    if (isMap) _snprintf_s(b, _TRUNCATE, "%s", v.map.c_str()); else _snprintf_s(b, _TRUNCATE, "#%u", it->id);
    Text(dl, Font::Small, ImVec2(x1 - pad - TextWidth(Font::Small, b), y), Alpha(col::OrangeText, a), b);
    y += sm * 1.4f;
    AccentLine(dl, ImVec2(x0 + pad, y), pw - pad * 2.f, a);
    y += sm * 0.8f;
    Text(dl, Font::Body, ImVec2(x0 + pad, y), Alpha(col::Ice, a), it->type == kConSpawn ? "Player spawn" : it->label.c_str());
    y += fs * 1.6f;
    float vx = x0 + pw * 0.48f;
    for (int r = 0; r < n; r++) {
        ImVec2 p0(x0 + pad, y + r * rowH), p1(x1 - pad, y + (r + 1) * rowH - H * 0.003f);
        bool hov = in.mx >= p0.x && in.mx < p1.x && in.my >= p0.y && in.my < p1.y;
        int dir = 0;
        if (hov && in.click) { g_propSel = r; if (in.mx >= vx) dir = in.mx >= (vx + p1.x) * 0.5f ? 1 : -1; }
        if (r == g_propSel) {
            SkinRowSel(dl, p0, p1, 0.f, 0.f, WithA(col::Orange, 60), a, true);
            if (in.left) dir = -1;
            if (in.right) dir = 1;
            if (in.wheel) dir = in.wheel > 0 ? 1 : -1;
        } else if (hov) SkinRowHover(dl, p0, p1, a);
        const Row& row = rows[r];
        bool sel = r == g_propSel;
        if (r == firstCoord || r == lastCoord) dl->AddLine(ImVec2(p0.x, p0.y - H * 0.0015f), ImVec2(p1.x, p0.y - H * 0.0015f), Alpha(col::HeadingDim, a * 0.5f), 1.f);
        float ty = p0.y + (rowH - sm) * 0.5f;
        Text(dl, Font::Small, ImVec2(p0.x + sm * 0.4f, ty), Alpha(sel ? col::SelText : col::IceDim, a), row.name, sm * 0.06f);
        ImU32 vc = !row.can ? col::Muted : sel ? col::SelText : col::Ice;
        std::string shown = sel && editing ? g_propEdit + "_" : row.val;   // Forge5: the number being typed
        if (sel && editing) { ImVec2 e0(vx + sm * 1.6f, p0.y + rowH * 0.12f), e1(p1.x - sm * 1.6f, p1.y - rowH * 0.12f); ValueBox(dl, e0, e1, a, true, H); }
        float vw = TextWidth(Font::Small, shown.c_str()), mid = (vx + p1.x) * 0.5f;
        Text(dl, Font::Small, ImVec2(mid - vw * 0.5f, ty), Alpha(sel && editing ? col::Ice : vc, a), shown.c_str());
        if (sel && row.can) {   // chevrons
            float cy = p0.y + rowH * 0.5f, cs = sm * 0.32f;
            dl->AddTriangleFilled(ImVec2(vx + cs * 0.4f, cy), ImVec2(vx + cs * 1.4f, cy - cs), ImVec2(vx + cs * 1.4f, cy + cs), Alpha(col::Orange, a));
            dl->AddTriangleFilled(ImVec2(p1.x - cs * 0.4f, cy), ImVec2(p1.x - cs * 1.4f, cy - cs), ImVec2(p1.x - cs * 1.4f, cy + cs), Alpha(col::Orange, a));
        }
        if (dir && row.can && (row.field == kPropResetRot || row.field == kPropSnapNow || row.field == kPropFloor || row.field == kPropMapLoad || row.field == kPropMapLeave)) { ConstructSetProp(it->id, row.field, 0.f); dir = 0; }
        if (dir && row.can) {
            float nv = dir < 0 ? row.dec : row.inc;
            g_propEdit.clear();
            if (row.field == kPropLock) nv = it->locked ? 0.f : 1.f;
            if (row.field == kPropSoft) nv = it->soft ? 0.f : 1.f;
            ConstructSetProp(it->id, row.field, nv);
        }
    }
    float hy = y1 - pad - sm * 1.2f, hx = x0 + pad;
    hx += Hint(dl, hx, hy, H, "< >", "change");
    if (typable && !v.pad) hx += Hint(dl, hx, hy, H, "0-9", editing ? "ENTER sets" : "type a value");
    else if (selField == kPropResetRot || selField == kPropSnapNow || selField == kPropFloor) hx += Hint(dl, hx, hy, H, v.pad ? "A" : "ENTER", "do it");
    hx += Hint(dl, hx, hy, H, v.pad ? "B" : "ESC", "close");
    if (in.back) ConstructPropsClose();
    ImVec2 m(in.mx, in.my);   // our cursor
    float cs = H * 0.016f;
    dl->AddTriangleFilled(m, ImVec2(m.x, m.y + cs * 1.4f), ImVec2(m.x + cs, m.y + cs), col::Ice);
    dl->AddTriangle(m, ImVec2(m.x, m.y + cs * 1.4f), ImVec2(m.x + cs, m.y + cs), col::Steel, 1.f);
    (void)W;
}

// ---------------------------------------------------------------- the play-test bake's note (Forge3)
// while the nav is built (seconds) and the area reloads with it: a small panel, top centre. ReduceMotion: no sweep.
float g_bakeSweep;
void BakeNote(ImDrawList* dl, const ConstructView& v, float W, float H, float dt) {
    if (!v.bake) { g_bakeSweep = 0.f; return; }
    float fs = FontSize(Font::Body), sm = FontSize(Font::Small);
    const char* head = v.bake == 1 ? "BUILDING NAV" : "LOADING THE AREA";
    char line[96];
    if (v.bake == 1) _snprintf_s(line, _TRUNCATE, "AI paths over and around %d block%s   %.0f s", v.bakePieces, v.bakePieces == 1 ? "" : "s", v.bakeSeconds);
    else _snprintf_s(line, _TRUNCATE, "with the new paths");
    float w = fmaxf(TextWidth(Font::Body, line), TextWidth(Font::Small, head, sm * 0.12f)) + fs * 2.f;
    float x0 = W * 0.5f - w * 0.5f, y0 = H * 0.16f, x1 = x0 + w, y1 = y0 + sm * 1.4f + fs * 1.5f + sm * 1.6f;
    Panel(dl, ImVec2(x0, y0), ImVec2(x1, y1), 1.f);
    Text(dl, Font::Small, ImVec2(x0 + fs, y0 + sm * 0.5f), col::Heading, head, sm * 0.12f);
    Text(dl, Font::Body, ImVec2(x0 + fs, y0 + sm * 1.6f), col::Ice, line);
    float by = y1 - sm * 0.8f, bx0 = x0 + fs, bx1 = x1 - fs, th = fmaxf(2.f, H * 0.003f);
    dl->AddLine(ImVec2(bx0, by), ImVec2(bx1, by), WithA(col::Orange, 50), th);
    if (!ReduceMotion()) {   // an even sweep: the bake gives no progress
        g_bakeSweep = fmodf(g_bakeSweep + dt * 0.6f, 1.f);
        float sw = (bx1 - bx0) * 0.25f, sx = bx0 + (bx1 - bx0 + sw) * g_bakeSweep - sw;
        dl->AddLine(ImVec2(fmaxf(bx0, sx), by), ImVec2(fminf(bx1, sx + sw), by), col::Orange, th);
    }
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
    g_edgePx = fmaxf(1.f, H * 0.0011f);   // Forge10: the marks' dark edge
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
    if (IngameCapturing()) return;   // Forge9: our pause menu is up (the mode's own pause menu): the editor's marks wait under it
    BakeNote(dl, v, W, H, dt);
    if (v.mode != 1) {   // play / off: only the messages
        if (toast && !v.bake) banner(v.toast.c_str(), H * 0.12f, fminf(1.f, (float)(3.0 - v.toastAge) * 2.f));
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
        if (i.type == kConPiece || i.type == kConZone) {
            std::string lb = i.type == kConZone ? ZoneLabel(i) : i.label;
            ImU32 own = i.type == kConZone ? ZoneCol(i.cls) : 0;
            if (i.id == v.grab) {
                PieceMarker(dl, view, H, lb, i.id, i.pos, i.yaw, i.size, false, true, i.live, i.failed, i.locked, false, i.type, i.pitch, i.roll, own);
                PieceMarker(dl, view, H, lb, i.id, v.ghost, v.ghostYaw, i.size, true, false, true, false, false, false, i.type, v.ghostPitch, v.ghostRoll, own);
            } else {
                PieceMarker(dl, view, H, lb, i.id, i.pos, i.yaw, i.size, i.id == v.hover || i.selected, false, i.live, i.failed, i.locked, (i.occluded || i.outMode) && !i.selected, i.type, i.pitch, i.roll, own);
            }
        } else if (i.id == v.grab) {
            Marker(dl, view, H, i.type, i.label, i.id, i.pos, i.yaw, false, true, i.live, i.failed, i.locked);
            Marker(dl, view, H, i.type, i.label, i.id, v.ghost, v.ghostYaw, true, false, true, false, false);
            float a[3] = {i.pos[0], i.pos[1] + 30.f, i.pos[2]}, b[3] = {v.ghost[0], v.ghost[1] + 30.f, v.ghost[2]};
            Line3(dl, view, a, b, Alpha(col::Orange, 0.6f), 1.5f);
        } else {
            std::string lb = i.type == kConTeleport ? "Teleporter " + std::to_string(i.channel) : i.label;
            Marker(dl, view, H, i.type, lb, i.id, i.pos, i.yaw, i.id == v.hover || i.selected, false, i.live, i.failed, i.locked, (i.occluded || i.outMode) && !i.selected);
        }
    }
    const ConstructPalView* placing = v.palette.empty() ? nullptr : &v.palette[(std::min)(v.pal, (int)v.palette.size() - 1)];
    for (auto& g : v.ghosts) {   // Forge6: where the carried group / the prefab lands
        if (g.type == kConPiece || g.type == kConZone) PieceMarker(dl, view, H, g.label, 0, g.pos, g.yaw, g.size, true, true, true, false, false, false, g.type, g.pitch, g.roll);
        else Marker(dl, view, H, g.type, g.label, 0, g.pos, g.yaw, true, true, true, false, false);
    }
    if (v.boxing) {   // Forge6: box select: the ground rectangle from the first corner to the cursor
        float y = v.boxA[1] + 3.f;
        float q[4][3] = {{v.boxA[0], y, v.boxA[2]}, {v.place[0], y, v.boxA[2]}, {v.place[0], y, v.place[2]}, {v.boxA[0], y, v.place[2]}};
        for (int k = 0; k < 4; k++) Line3(dl, view, q[k], q[(k + 1) % 4], col::Orange, fmaxf(1.5f, H * 0.002f));
    }
    if (!v.grab && !v.hover && placing && placing->type == kConPrefab) {   // Forge6: a prefab: its ghosts above, a label here
        Marker(dl, view, H, kConPrefab, "Prefab: " + placing->label, 0, v.place, v.placeYaw, false, true, true, false, false);
    } else if (!v.grab && !v.hover && placing) {   // what a click would place, where
        float yaw = v.placeYaw;   // the game thread's: facing + magnets
        if (placing->type == kConPiece || placing->type == kConZone)
            PieceMarker(dl, view, H, placing->label, 0, v.place, yaw, placing->size, false, true, true, false, false, false, placing->type, 0.f, 0.f,
                        placing->type == kConZone ? ZoneCol(placing->cls) : 0);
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
    else if (v.grab && !v.ghosts.empty()) _snprintf_s(top, _TRUNCATE, "Moving %u items", (unsigned)v.ghosts.size() + 1);   // Forge6
    else if (v.grab) _snprintf_s(top, _TRUNCATE, "Moving %u", v.grab);
    else if (hov) _snprintf_s(top, _TRUNCATE, "%s  #%u%s", hov->label.c_str(), hov->id, hov->locked ? "  (locked)" : "");
    if (top[0]) banner(top, H * 0.09f, 1.f);

    // status panel: right side band at 32:9, top right of the view otherwise
    float pw = H * 0.34f, pad = H * 0.018f;
    float px0 = W - cx1 >= pw + H * 0.06f ? cx1 + H * 0.03f : W - pw - H * 0.03f;
    float py0 = H * 0.10f;
    float lineH = sm * 1.45f;
    float py1 = py0 + pad * 2.f + sm * 2.2f + lineH * (v.inMode ? 16.f : 15.f);   // Forge4: + BUDGET, LIVE UNITS; Forge6: + SELECTED; Forge9: + LAYOUT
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
        std::string s = val;   // Forge9 12-23: long map / layout names end in ".." inside the panel
        float room = pw * 0.60f - pad;
        if (TextWidth(Font::Small, s.c_str()) > room) {
            while (!s.empty() && TextWidth(Font::Small, (s + "..").c_str()) > room) {
                while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();   // one whole UTF-8 character
                if (!s.empty()) s.pop_back();
            }
            s += "..";
        }
        Text(dl, Font::Small, ImVec2(x + pw * 0.40f, y), vc, s.c_str());
        y += lineH;
    };
    auto count = [&](int n, int max) { char b[32]; if (max > 0) _snprintf_s(b, _TRUNCATE, "%d / %d", n, max); else _snprintf_s(b, _TRUNCATE, "%d", n); return std::string(b); };
    if (v.inMode) {   // Forge9: the mode's layout by name, the map by its readable name
        row("LAYOUT", v.layout + (v.dirty ? "  (unsaved)" : ""), v.dirty ? col::OrangeText : col::Ice);
        row("MAP", v.mapLabel, col::Ice);
    } else row("MAP", v.map + (v.dirty ? "  (unsaved)" : ""), v.dirty ? col::OrangeText : col::Ice);
    row("PLACING", placing ? (placing->type == kConSpawn ? std::string("Player spawn") : placing->label) : "-", col::SelText);
    char sn[96];
    if (v.noSnap) _snprintf_s(sn, _TRUNCATE, v.pad ? "off" : "off (Alt)");
    else _snprintf_s(sn, _TRUNCATE, "%s  /  %.0f deg%s", v.grid > 0 ? (std::to_string((int)v.grid) + " cm").c_str() : "no grid", v.rot, v.magnet ? "  MAGNET" : "");
    row("SNAP", sn, col::Ice);
    row("PLACE ON", v.free ? "carry, " + std::to_string((int)(v.hold / 100.f)) + " m ahead" : "surfaces", col::Ice);
    int total = (int)v.items.size();
    {   // Forge4: the budget meter: the fullest of the caps (items, VS, spawners, blocks), red from 90 %
        float f = 0.f;
        auto use = [&](int n, int max) { if (max > 0) f = (std::max)(f, (float)n / (float)max); };
        use(total, v.maxItems); use(counts[kConVs], v.maxVs); use(counts[kConSpawner], v.maxSpawners); use(counts[kConPiece], v.maxPieces);
        f = (std::min)(f, 1.f);
        Text(dl, Font::Small, ImVec2(x, y), col::IceDim, "BUDGET");
        float bx = x + pw * 0.40f, bw = pw * 0.60f - pad * 2.f - sm * 3.2f, bh = sm * 0.45f, by = y + sm * 0.35f;
        ImU32 fc = f >= 0.9f ? col::Danger : col::Orange;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), WithA(col::Ice, 40));
        if (f > 0.f) dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * f, by + bh), fc);
        char pc[16];
        _snprintf_s(pc, _TRUNCATE, "%d %%", (int)(f * 100.f + 0.5f));
        Text(dl, Font::Small, ImVec2(bx + bw + sm * 0.5f, y), f >= 0.9f ? col::DangerText : col::Ice, pc);
        y += lineH;
    }
    row("ITEMS", count(total, v.maxItems), total >= v.maxItems ? col::DangerText : col::Ice);
    row("VITAL SUITS", count(counts[kConVs], v.maxVs), counts[kConVs] >= v.maxVs ? col::DangerText : col::Ice);
    row("SPAWNERS", count(counts[kConSpawner], v.maxSpawners), counts[kConSpawner] >= v.maxSpawners ? col::DangerText : col::Ice);
    row("SPAWNS", count(counts[kConSpawn], 0) + (counts[kConSpawn] ? "" : "  (play: at the cursor)"), counts[kConSpawn] ? col::Ice : col::Muted);
    row("WEAPONS", count(counts[kConWeapon], 0), col::Ice);
    row("OBJECTS", count(counts[kConObject], 0), col::Ice);
    row("BLOCKS", count(counts[kConPiece], v.maxPieces), counts[kConPiece] >= v.maxPieces ? col::DangerText : col::Ice);
    row("LIVE UNITS", count(v.liveUnits, 0), col::Ice);
    row("SELECTED", v.selCount ? count(v.selCount, 0) + (v.boxing ? "  (box: second corner)" : "") : std::string(v.boxing ? "box: second corner" : "none"), v.selCount || v.boxing ? col::OrangeText : col::Muted);   // Forge6
    row("AI PATHS", v.bake ? std::string("building...") : v.nav, v.nav == "rebuilt when you play" ? col::OrangeText : v.nav == "up to date" ? col::Ice : col::Muted);

    // key hints along the bottom of the centre 16:9
    float hy = H - H * 0.05f, hx = cx0 + H * 0.04f;
    // Forge8 (new-user pass): a soft dark band under the hints, so they read over bright sand / snow too
    // Forge9 12-23: solid under the text itself (the fade alone left white labels on bright snow), a fade above it
    dl->AddRectFilledMultiColor(ImVec2(cx0, hy - H * 0.045f), ImVec2(W - cx0, hy - H * 0.012f), WithA(col::Shade, 0), WithA(col::Shade, 0),
                                WithA(col::Shade, 190), WithA(col::Shade, 190));
    dl->AddRectFilled(ImVec2(cx0, hy - H * 0.012f), ImVec2(W - cx0, H), WithA(col::Shade, 190));
    char play[16];
    _snprintf_s(play, _TRUNCATE, "%s", v.keyVk == 0xC0 ? "`" : (v.keyVk >= 'A' && v.keyVk <= 'Z') ? std::string(1, (char)v.keyVk).c_str() : "KEY");
    if (v.keyVk != 0xC0 && !(v.keyVk >= 'A' && v.keyVk <= 'Z')) {   // Forge8 (ForgeCheck minor): Windows' name of the key, not "KEY"
        char kn[16] = {};
        UINT sc = MapVirtualKeyA((UINT)v.keyVk, MAPVK_VK_TO_VSC);
        if (sc && GetKeyNameTextA((LONG)(sc << 16), kn, sizeof(kn)) > 0) { for (char* c = kn; *c; c++) *c = (char)toupper((unsigned char)*c); _snprintf_s(play, _TRUNCATE, "%s", kn); }
    }
    if (v.pad) {   // Forge4: controller hints (notes\construct.md "Pad")
        if (v.grab) {
            hx += Hint(dl, hx, hy, H, "A", "drop");
            hx += Hint(dl, hx, hy, H, "B", "cancel");
            hx += Hint(dl, hx, hy, H, "RT+RS", "turn / distance");
            hx += Hint(dl, hx, hy, H, "LT", "precise");
            hx += Hint(dl, hx, hy, H, "X", "settings");
        } else if (v.selCount && (!hov || hov->selected)) {   // Forge6
            hx += Hint(dl, hx, hy, H, "A", hov ? "move all" : "place");
            hx += Hint(dl, hx, hy, H, "LB+A", "add / remove");
            hx += Hint(dl, hx, hy, H, "Y", "delete all");
            hx += Hint(dl, hx, hy, H, "LB+Y", "save prefab");
            hx += Hint(dl, hx, hy, H, "B", "clear");
        } else if (hov) {
            hx += Hint(dl, hx, hy, H, "A", "move");
            hx += Hint(dl, hx, hy, H, "Y", "delete");
            hx += Hint(dl, hx, hy, H, "DOWN", "duplicate");
            hx += Hint(dl, hx, hy, H, "LEFT", hov->locked ? "unlock" : "lock");
            hx += Hint(dl, hx, hy, H, "X", "settings");
        } else {
            hx += Hint(dl, hx, hy, H, "A", "place");
            hx += Hint(dl, hx, hy, H, "X", "library");
            hx += Hint(dl, hx, hy, H, "LB+X", "map settings");   // Forge7
            hx += Hint(dl, hx, hy, H, "LB / RB", "down / up");
            hx += Hint(dl, hx, hy, H, "LT", "fast");
            hx += Hint(dl, hx, hy, H, "UP", v.noSnap ? "snap on" : "snap off");
        }
        hx += Hint(dl, hx, hy, H, "LB+RB+LEFT", "undo");
        hx += Hint(dl, hx, hy, H, "LB+RB+UP", "save");
        hx += Hint(dl, hx, hy, H, "L3+R3", "play");
        Hint(dl, hx, hy, H, "BACK", "all buttons");   // Forge8: the help panel
    } else {
        if (v.grab) {
            hx += Hint(dl, hx, hy, H, "LMB", "drop");
            hx += Hint(dl, hx, hy, H, "RMB", "cancel");
            hx += Hint(dl, hx, hy, H, "R", "rotate");
            hx += Hint(dl, hx, hy, H, "ARROWS", "nudge");
            hx += Hint(dl, hx, hy, H, "G", v.free ? "surface" : "carry");
            hx += Hint(dl, hx, hy, H, "ALT", "no snap");
        } else if (v.selCount && (!hov || hov->selected)) {   // Forge6: the keys act on the whole selection
            hx += Hint(dl, hx, hy, H, "LMB", hov ? "move all" : "place");
            hx += Hint(dl, hx, hy, H, "SHIFT+LMB", "add / remove");
            hx += Hint(dl, hx, hy, H, "R T F", "turn / tilt all");
            hx += Hint(dl, hx, hy, H, "CTRL+D", "duplicate all");
            hx += Hint(dl, hx, hy, H, "CTRL+G", "save prefab");
            hx += Hint(dl, hx, hy, H, "RMB", "clear");
        } else if (hov) {
            hx += Hint(dl, hx, hy, H, "LMB", "move");
            hx += Hint(dl, hx, hy, H, "R", "rotate");
            hx += Hint(dl, hx, hy, H, "CTRL+D", "duplicate");
            hx += Hint(dl, hx, hy, H, "DEL", "delete");
            hx += Hint(dl, hx, hy, H, "L", hov->locked ? "unlock" : "lock");
            hx += Hint(dl, hx, hy, H, "SHIFT+LMB", "select");
            hx += Hint(dl, hx, hy, H, "E", "settings");
        } else {
            hx += Hint(dl, hx, hy, H, "LMB", "place");
            hx += Hint(dl, hx, hy, H, "TAB", "library");
            hx += Hint(dl, hx, hy, H, "M", "map settings");   // Forge7
            hx += Hint(dl, hx, hy, H, "WHEEL", "next item");
            hx += Hint(dl, hx, hy, H, "SPACE / C", "up / down");   // Forge8 (ForgeCheck 26): C is down now (Ctrl only for shortcuts)
            hx += Hint(dl, hx, hy, H, "G", v.free ? "surface" : "carry");
        }
        hx += Hint(dl, hx, hy, H, "CTRL+Z", "undo");
        hx += Hint(dl, hx, hy, H, "CTRL+S", "save");
        hx += Hint(dl, hx, hy, H, play, "play");
        Hint(dl, hx, hy, H, "H", "all keys");   // Forge8: the help panel
    }
    (void)fs;
    Props(dl, v, W, H, cx0, dt);
    Library(dl, v, W, H, cx0, dt);
    NameField(dl, v, W, H, dt);
    AskPanel(dl, v, W, H, dt);   // Forge8
    HelpPanel(dl, v, W, H, dt);  // Forge8
}
