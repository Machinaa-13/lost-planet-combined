// LP1's classic HUD, the drawing half (HudArt 2026-12-24). The seam and the units: ui_hud_lp1.h.
// Pictures and places: nativePC\lpc\ui\hud1 (work\lp1-port\lp1_hud.py, made from the player's own LP1). Times count
// LP1's ticks (30 a second) by the clock, never by the frame.
#include "ui_hud_lp1.h"
#include "../lpc.h"
#include "../liveunit.h"
#include "../door/json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <d3d11.h>

namespace ui {
namespace {

// ---------------------------------------------------------------- the converted files
struct Part { float u, v, w, h, dx, dy, sx, sy; };
struct Elem { int spr = -1; float x = 0, y = 0, sx = 1, sy = 1; ImU32 col = IM_COL32_WHITE; };
struct Set {
    ID3D11ShaderResourceView* tex = nullptr;
    float w = 1, h = 1;
    std::vector<std::vector<Part>> spr;
    std::unordered_map<std::string, Elem> el;
};
struct Look { const Set* set = nullptr; int pic = -1, nameSpr = -1; std::string name; };
Set g_ck, g_sc, g_wp;                          // cockpit, scope, LP2's own weapons in LP1's style
std::map<int, Look> g_iconR, g_iconL;          // by LP2's HUD icon number
std::map<std::string, Look> g_byClass;         // "30/0", "41"
int g_state;                                   // 0 not tried, 1 ready, -1 missing

bool ReadSet(const door::Json& sets, const char* name, Set* out) {
    const door::Json* j = sets.get(name);
    if (!j) return false;
    out->tex = UiPicture("hud1\\" + j->str("picture"));
    const door::Json* sz = j->get("size");
    const door::Json* sp = j->get("sprites");
    if (!out->tex || !sz || sz->a.size() < 2 || sz->a[0].n < 1 || sz->a[1].n < 1 || !sp) return false;
    out->w = (float)sz->a[0].n; out->h = (float)sz->a[1].n;
    for (auto& s : sp->a) {
        std::vector<Part> ps;
        for (auto& p : s.a) {
            if (p.a.size() < 8) return false;
            float f[8];
            for (int i = 0; i < 8; i++) f[i] = (float)p.a[i].n;
            ps.push_back({f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]});
        }
        out->spr.push_back(ps);
    }
    if (const door::Json* es = j->get("elements"))
        for (auto& kv : es->o) {
            Elem e;
            const door::Json& v = kv.second;
            e.spr = (int)v.num("spr"); e.x = (float)v.num("x"); e.y = (float)v.num("y");
            e.sx = (float)v.num("sx", 1); e.sy = (float)v.num("sy", 1);
            const door::Json* c = v.get("rgba");
            if (c && c->a.size() >= 4) e.col = IM_COL32((int)c->a[0].n, (int)c->a[1].n, (int)c->a[2].n, (int)c->a[3].n);
            out->el[kv.first] = e;
        }
    return true;
}

Look OldLook(const door::Json& v) {            // [picture, name picture] of LP1's own weapons
    Look l;
    if (v.a.size() >= 2) { l.set = &g_ck; l.pic = (int)v.a[0].n; l.nameSpr = (int)v.a[1].n; }
    return l;
}
Look NewLook(const door::Json& v) {            // an LP2 weapon: our picture, its name as text
    Look l;
    l.set = v.str("set") == "lp2wp" ? &g_wp : &g_ck;
    l.pic = (int)v.num("spr", -1); l.name = v.str("name");
    return l;
}

bool Load(std::string* why) {
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\ui\\hud1\\hud1.json").c_str(), L"rb");
    if (!f) { *why = "hud1.json is not there"; return false; }
    std::string text;
    std::vector<char> buf(65536);
    size_t n;
    while ((n = fread(buf.data(), 1, buf.size(), f)) > 0) text.append(buf.data(), n);
    fclose(f);
    door::Json j;
    if (!door::Json::parse(text, j)) { *why = "hud1.json can't be read"; return false; }
    const door::Json* sets = j.get("sets");
    if (!sets || !ReadSet(*sets, "cockpit", &g_ck) || g_ck.spr.size() < 228) { *why = "the cockpit picture is missing"; return false; }
    if (!ReadSet(*sets, "scope", &g_sc)) g_sc = Set();   // without it: no scope drawing, the rest stands
    if (!ReadSet(*sets, "lp2wp", &g_wp)) g_wp = Set();   // files from before 2026-12-24: names without pictures
    auto old = [&](const char* k, auto put) { if (const door::Json* t = j.get(k)) for (auto& kv : t->o) put(kv.first, OldLook(kv.second)); };
    auto neu = [&](const char* k, auto put) { if (const door::Json* t = j.get(k)) for (auto& kv : t->o) put(kv.first, NewLook(kv.second)); };
    auto R = [](const std::string& k, const Look& l) { g_iconR[atoi(k.c_str())] = l; };
    auto L = [](const std::string& k, const Look& l) { g_iconL[atoi(k.c_str())] = l; };
    auto C = [](const std::string& k, const Look& l) { g_byClass[k] = l; };
    old("lp2_icon_right", R); neu("lp2_new_icon_right", R);
    old("lp2_icon_left", L);  neu("lp2_new_icon_left", L);
    old("lp2", C);            neu("lp2_new", C);
    return true;
}

const Look* FindLook(const Lp1Gun& g, bool left) {
    auto& m = left ? g_iconL : g_iconR;
    if (auto it = m.find(g.icon); it != m.end()) return &it->second;
    char k[16];
    sprintf_s(k, "%02X", g.cls & 0xFF);
    if (auto it = g_byClass.find(k); it != g_byClass.end()) return &it->second;
    strcat_s(k, "/0");
    if (auto it = g_byClass.find(k); it != g_byClass.end()) return &it->second;
    return nullptr;
}

// ---------------------------------------------------------------- drawing in LP1's units
struct Ctx { ImDrawList* dl = nullptr; Lp1HudPlace p; int v0 = 0; } G;
float X(float u) { return G.p.ox + u * G.p.k; }
float Y(float u) { return G.p.oy + u * G.p.k; }
float Rnd(float v) { return floorf(v + 0.5f); }

ID3D11BlendState* g_add;
ID3D11DeviceContext* g_ctx;
void CbAdd(const ImDrawList*, const ImDrawCmd*) {
    float f[4] = {0, 0, 0, 0};
    if (g_ctx && g_add) g_ctx->OMSetBlendState(g_add, f, 0xFFFFFFFF);
}
void MakeAdd() {   // source alpha, one: LP1's "added light"
    ID3D11Device* dev = nullptr;
    g_ck.tex->GetDevice(&dev);
    if (!dev) return;
    dev->GetImmediateContext(&g_ctx);
    D3D11_BLEND_DESC d = {};
    auto& t = d.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_SRC_ALPHA; t.DestBlend = D3D11_BLEND_ONE; t.BlendOp = D3D11_BLEND_OP_ADD;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO; t.DestBlendAlpha = D3D11_BLEND_ONE; t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&d, &g_add);
    dev->Release();
}
struct Additive {
    Additive() { G.dl->AddCallback(CbAdd, nullptr); }
    ~Additive() { G.dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr); }
};

bool g_contrast, g_edge;                       // Lp1HudValues::contrast; what is drawn now gets an outline
struct Edged { Edged() { g_edge = g_contrast; } ~Edged() { g_edge = false; } };   // never around Additive: black adds nothing
float EdgeW() { return fmaxf(2.f, floorf(G.p.k * 1.2f + 0.5f)); }   // 2 pixels as in our normal HUD, more at 4K

// one sprite with its origin at (x, y); turn = degrees clockwise on the screen
void Spr(const Set& s, int n, float x, float y, ImU32 col, float sx = 1, float sy = 1, float turn = 0) {
    if (!s.tex || n < 0 || n >= (int)s.spr.size() || !(col & IM_COL32_A_MASK)) return;
    if (g_edge) {                              // its own shape in black, one step to every side
        g_edge = false;
        const Lp1HudPlace keep = G.p;
        ImU32 black = IM_COL32(0, 0, 0, (int)(150 * (col >> IM_COL32_A_SHIFT) / 255));
        for (int i = -1; i <= 1; i++)
            for (int j = -1; j <= 1; j++) {
                if (!i && !j) continue;
                G.p.ox = keep.ox + i * EdgeW(); G.p.oy = keep.oy + j * EdgeW();
                Spr(s, n, x, y, black, sx, sy, turn);
            }
        G.p = keep;
        g_edge = true;
    }
    float in = G.p.k > 1.01f ? 0.5f : 0.f;     // half a texel in when enlarged: the neighbour on the sheet never shows
    float a = turn * 0.01745329f, c = cosf(a), si = sinf(a);
    ImTextureID tex = (ImTextureID)(uintptr_t)s.tex;
    for (const Part& p : s.spr[n]) {
        float u0 = (p.u + in) / s.w, u1 = (p.u + p.w - in) / s.w, v0 = (p.v + in) / s.h, v1 = (p.v + p.h - in) / s.h;
        if (p.sx < 0) std::swap(u0, u1);
        if (p.sy < 0) std::swap(v0, v1);
        float x0 = p.dx * sx, y0 = p.dy * sy, x1 = x0 + p.w * fabsf(p.sx) * sx, y1 = y0 + p.h * fabsf(p.sy) * sy;
        if (turn == 0.f) {                     // whole pixels: halves meet without a seam
            ImVec2 q0(Rnd(X(x + x0)), Rnd(Y(y + y0))), q1(Rnd(X(x + x1)), Rnd(Y(y + y1)));
            if (q1.x > q0.x && q1.y > q0.y) G.dl->AddImage(tex, q0, q1, ImVec2(u0, v0), ImVec2(u1, v1), col);
            continue;
        }
        auto at = [&](float px, float py) { return ImVec2(X(x + px * c - py * si), Y(y + px * si + py * c)); };
        G.dl->AddImageQuad(tex, at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1), ImVec2(u0, v0), ImVec2(u1, v0),
                           ImVec2(u1, v1), ImVec2(u0, v1), col);
    }
}
const Elem& El(const char* name) {
    static const Elem none;
    auto it = g_ck.el.find(name);
    return it == g_ck.el.end() ? none : it->second;
}
struct Opt { float dx = 0, dy = 0; int spr = -1; ImU32 col = 0; float sx = 1, sy = 1; const Set* set = nullptr; };
// a layout element at its own place, with changes; the caller picks the blending (Additive scope)
void Put(const char* name, const Opt& o = Opt()) {
    const Elem& e = El(name);
    if (e.spr < 0) return;
    Spr(o.set ? *o.set : g_ck, o.spr >= 0 ? o.spr : e.spr, e.x + o.dx, e.y + o.dy, o.col ? o.col : e.col, e.sx * o.sx, e.sy * o.sy);
}
float g_plate = 1;                             // Lp1HudValues::plate
void Plate(const char* name, Opt o = Opt()) {  // a panel's dark plate
    ImU32 c = o.col ? o.col : El(name).col;
    int a = (int)((c >> IM_COL32_A_SHIFT) * g_plate + 0.5f);
    o.col = WithA(c, a > 255 ? 255 : a);
    Put(name, o);
}
void Under(float x0, float y0, float w, float h) {   // high contrast: black behind a whole bar
    float e = EdgeW();
    if (g_contrast) G.dl->AddRectFilled(ImVec2(Rnd(X(x0)) - e, Rnd(Y(y0)) - e), ImVec2(Rnd(X(x0 + w)) + e, Rnd(Y(y0 + h)) + e), IM_COL32(0, 0, 0, 200));
}
void Bar(float x0, float y0, float w, float h, ImU32 top, ImU32 bot) {
    if (w <= 0.f) return;
    ImVec2 a(Rnd(X(x0)), Rnd(Y(y0))), b(Rnd(X(x0 + w)), Rnd(Y(y0 + h)));
    if (b.x <= a.x) b.x = a.x + 1.f;           // any life left shows at least one pixel
    G.dl->AddRectFilledMultiColor(a, b, top, top, bot, bot);
}
ImFont* FontFor(float px) {                    // the built font nearest above that size, so big text stays sharp
    float old = TextScale();
    SetTextScale(1.f);
    float base = FontSize(Font::Body);
    SetTextScale(base > 0 ? px / base : 1.f);
    ImFont* f = GetFont(Font::Body);
    SetTextScale(old);
    return f;
}
// align 0 left, 0.5 middle, 1 right; y = the middle of the line; size in units; maxW > 0 shrinks a long text
void Txt(float x, float y, float size, float align, ImU32 col, const char* s, float maxW = 0) {
    if (!s || !*s) return;
    float px = size * G.p.k;
    ImFont* f = FontFor(px);
    ImVec2 t = f->CalcTextSizeA(px, FLT_MAX, 0.f, s);
    if (maxW > 0 && t.x > maxW * G.p.k) { px *= maxW * G.p.k / t.x; t = f->CalcTextSizeA(px, FLT_MAX, 0.f, s); }
    ImVec2 q(Rnd(X(x) - t.x * align), Rnd(Y(y) - t.y * 0.5f));
    ImU32 shade = Alpha(IM_COL32(0, 0, 0, 200), (col >> IM_COL32_A_SHIFT) / 255.f);
    if (g_contrast)
        for (int i = 0; i < 4; i++) G.dl->AddText(f, px, ImVec2(q.x + (i < 2 ? i * 4 - 2 : 0), q.y + (i < 2 ? 0 : i * 4 - 10)), shade, s);
    G.dl->AddText(f, px, ImVec2(q.x + 1, q.y + 1), shade, s);
    G.dl->AddText(f, px, q, col, s);
}

// ---------------------------------------------------------------- colours and clocks
constexpr ImU32 kYellow = IM_COL32(255, 255, 0, 255), kWhite = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kReload = IM_COL32(252, 212, 6, 255), kText = IM_COL32(235, 235, 235, 255);
struct Colours {
    ImU32 warn;                                // digits: nothing left, T-ENG low; an overheated arm
    ImU32 flow, aimEnemy, aimFriend, aimUse, aimTeng;
    ImU32 lifeTop, lifeBot, lowTop, lowBot;    // the life bar, and what it blinks to when low
    ImU32 trailTop, trailBot;                  // the part just lost
    ImU32 low, team;                           // the team gauge
    ImU32 mate, mateLow, mateMark, help;       // partner rows
    ImU32 enemy, squad, squadHelp, hit;        // the radar
    ImU32 postOurs, postTheirs, danger;
};
const Colours kLp1 = {
    IM_COL32(255, 0, 0, 255), IM_COL32(250, 190, 18, 255), IM_COL32(249, 46, 37, 255), IM_COL32(60, 120, 255, 255), IM_COL32(45, 255, 36, 255), IM_COL32(250, 190, 18, 255),
    IM_COL32(213, 255, 22, 255), IM_COL32(121, 155, 10, 255), IM_COL32(255, 229, 21, 255), IM_COL32(214, 140, 10, 255),
    IM_COL32(224, 40, 50, 230), IM_COL32(150, 0, 10, 230),
    IM_COL32(230, 30, 30, 255), IM_COL32(255, 150, 30, 255),
    IM_COL32(120, 200, 20, 255), IM_COL32(230, 30, 30, 255), IM_COL32(120, 200, 255, 255), IM_COL32(255, 40, 30, 255),
    IM_COL32(254, 47, 16, 255), IM_COL32(70, 255, 70, 255), IM_COL32(255, 40, 30, 255), IM_COL32(224, 24, 0, 255),
    IM_COL32(255, 150, 30, 255), IM_COL32(224, 64, 64, 255), IM_COL32(233, 30, 44, 240)};
// Colour-blind mode: the colours of our normal HUD (ui_hud.cpp: the colour-blind row of kAimCol for enemy / friend /
// use, colHud, kRed; keep them the same). Life is white and turns red, what was lost is orange: no red against green.
constexpr ImU32 kCbEnemy = IM_COL32(230, 159, 0, 255), kCbFriend = IM_COL32(86, 180, 233, 255), kCbRed = IM_COL32(255, 74, 58, 255);
const Colours kBlind = {
    kCbRed, colHud::Orange, kCbEnemy, kCbFriend, IM_COL32(240, 228, 66, 255), colHud::Orange,
    colHud::Ice, IM_COL32(158, 170, 182, 255), kCbRed, IM_COL32(190, 40, 28, 255),
    colHud::Orange, IM_COL32(176, 78, 10, 255),
    kCbRed, colHud::Orange,
    colHud::Muted, kCbRed, kCbFriend, colHud::Orange,   // the name stands on the bar in white: the normal HUD's darker ice
    kCbEnemy, kCbFriend, colHud::Orange, kCbRed,
    kCbFriend, kCbEnemy, kCbRed};
const Colours* C = &kLp1;

// Which unit was here last frame: only compared, and null once its stage ended (LiveRef), so a new stage's unit at the
// old one's address counts as new. A place without a unit is known by a small number (its icon + 1), kept as it is.
class Was {
public:
    Was& operator=(const void* p) {
        num_ = (size_t)p < 0x10000 ? (size_t)p : 0;
        unit_ = num_ ? nullptr : p;
        return *this;
    }
    operator const void*() const { return num_ ? (const void*)num_ : (const void*)(unsigned char*)unit_; }
private:
    LiveRef unit_;
    size_t num_ = 0;
};
struct Side {                                  // one weapon place that slides
    Was id, stow, offer;
    float dx = 0, dy = 0;                      // the new panel's way still to go
    float close = 0;                           // the old plate, 8 ticks to nothing
    float smallDx = 0, smallWait = 0;          // the put-away gun from the screen's edge
    float open = 0;                            // the offer's plate, 4 ticks to full
};
struct Memory {
    Was unit;
    float t = 0;                               // ticks
    float trail = 0, lastLife = 1, danger = -1;
    float bossTrail[8] = {};
    ImVec2 moved[LgCount];                     // how far each place was really moved
    Side side[2];                              // 0 left, 1 right
};
Memory g_mem[2];                               // [1] = the preview
Memory* M = g_mem;
bool g_still;                                  // calm or preview: no blinking

float Clamp1(float v) { return v < 0 ? 0.f : v > 1 ? 1.f : v; }
float Tri(float period) {                      // LP1's triangle wave 0..1..0
    float p = fmodf(M->t, period) / period;
    return p < 0.5f ? p * 2 : 2 - p * 2;
}

// ---------------------------------------------------------------- the pieces
void Vitals(const Lp1HudValues& v, float ticks) {
    float full = v.vs ? 399.f : 168.f, life = Clamp1(v.life), w = full * life;
    M->trail = v.sample ? w : fmaxf(w, M->trail - ticks);
    Plate(v.vs ? "life_waku_vs" : "life_waku_hm");
    Under(114, 52, full, 16);
    if (M->trail > w) Bar(114 + w, 52, M->trail - w, 16, C->trailTop, C->trailBot);
    bool low = life < (v.vs ? 0.2f : 0.3f), hot = low && (g_still || fmodf(M->t, 10) >= 6);
    if (life > 0) Bar(114, 52, w, 16, hot ? C->lowTop : C->lifeTop, hot ? C->lowBot : C->lifeBot);
    Put(v.vs ? "129_life_waku_vs_1" : "130_life_waku_hm_1");
    int e = v.energy < 0 ? 0 : v.energy > 9999 ? 9999 : (int)v.energy;
    Opt plate;
    if (e == 0) plate.col = IM_COL32((int)(240 * (g_still ? 0.5f : Tri(32))), 0, 0, 128);
    Plate("t-eng_waku", plate);
    Put("126_t-eng_waku2");
    ImU32 c = v.energyState == 2 ? C->flow : e <= (v.vs ? 500 : 100) ? C->warn : kWhite;
    const char* const place[4] = {"t-eng_suuji_4", "t-eng_suuji_3", "t-eng_suuji_2", "t-eng_suuji_1"};
    {
        Edged edge;
        for (int i = 0, d = 1000; i < 4; i++, d /= 10) { Opt o; o.spr = 50 + e / d % 10; o.col = c; Put(place[i], o); }
    }

    float y = 0;
    if (v.teamShown) {                         // respawns left: LP1's team gauge
        float f = Clamp1(v.team);
        Plate("139_waku_team_0"); Put("157_gage_team_1");
        Opt o; o.sx = f; o.col = f <= 0.25f ? C->low : C->team;
        if (f > 0) Put("142_gage_team", o);
        Put("140_waku_team_1"); Put("141_mark_team");
        char t[16];
        sprintf_s(t, "%d", v.teamValue);
        Txt(278, 149, 13, 1, kWhite, t);
    } else y = -32;                            // no gauge: the partners move up into its row
    for (int i = 0; i < v.partnerCount; i++, y += 22) {
        const Lp1Partner& p = v.partners[i];
        float f = Clamp1(p.life);
        if (i >= 6 && f >= 0.99f && !p.help) { y -= 22; continue; }   // a big squad: after six rows only who is hurt
        Opt a; a.dy = y + 4;                   // rows from 172, 22 apart
        Plate("144_waku_tanin_0", a);
        Opt b = a; b.sx = f; b.col = f < 0.3f ? C->mateLow : C->mate;
        if (f > 0) Put("147_gage_tanin", b);
        Put("145_waku_tanin_1", a);
        Opt m = a; m.col = p.help ? C->help : p.vs ? C->squad : C->mateMark;
        { Edged edge; Put("146_mark_tanin", m); }
        Txt(94, 180 + y, 13, 0, kWhite, p.name, p.help ? 145.f : 185.f);
        if (p.help) Txt(284, 180 + y, 12, 1, IM_COL32(255, 220, 60, 255), "HELP");
    }
}

struct PanelNames { const char *plate, *pic, *name, *d3, *d2, *d1, *inf; float nameW; };
const PanelNames kMain[2] = {
    {"weapon_waku_left", "weaponill_left", "weaponname_left", "tamakazu_left_3", "tamakazu_left_2", "tamakazu_left_1", "102_mugen_left", 160},
    {"weapon_waku_right", "weaponill_right", "weaponname_right", "tamakazu_right_3", "tamakazu_right_2", "tamakazu_right_1", "105_mugen_right", 160}};
const PanelNames kOffer[2] = {
    {"get_waku_left", "weaponill_get_left", "weaponname_get_left", "tamaget_left_3", "tamaget_left_2", "tamaget_left_1", "103_mugen_leftget", 160},
    {"get_waku_right", "weaponill_get_right", "weaponname_get_right", "tamaget_right_3", "tamaget_right_2", "tamaget_right_1", "106_mugen_rightget", 160}};
const PanelNames kSmall[2] = {
    {"087_wpwaku80_left_0", "091_weaponill80_left", "093_weaponnm80_left", "097_tamakazu80L_3", "096_tamakazu80L_2", "095_tamakazu80L_1", "104_mugen_left80", 128},
    {"089_wpwaku_right0", "092_weaponill80_right", "094_weaponnm80_right", "100_tamakazu80R_3", "099_tamakazu80R_2", "098_tamakazu80R_1", "107_mugen_right80", 128}};

void PanelOf(const PanelNames& n, const Lp1Gun& g, bool left, float dx, float dy, float open = 1) {
    Opt pl; pl.dx = dx; pl.dy = dy; pl.sy = open;
    Plate(n.plate, pl);
    if (!g.has || open < 1) return;            // an empty place keeps its empty plate
    const Look* l = FindLook(g, left);
    Opt o; o.dx = dx; o.dy = dy;
    bool namePic = l && l->nameSpr >= 0 && l->set == &g_ck;
    if (l && l->set) {
        Additive add;
        Opt p = o; p.set = l->set; p.spr = l->pic;
        if (l->pic >= 0) Put(n.pic, p);
        if (namePic) { Opt q = o; q.spr = l->nameSpr; Put(n.name, q); }
    }
    if (!namePic) {
        const Elem& e = El(n.name);
        Txt(e.x + dx, e.y + dy, 14 * e.sx, 0.5f, kText, l && !l->name.empty() ? l->name.c_str() : g.name, n.nameW);
    }
    if (g.noCount) return;
    if (g.inf) { Edged edge; Put(n.inf, o); return; }
    int c = g.count < 0 ? 0 : g.count > 999 ? 999 : g.count;
    Edged edge;
    o.col = c == 0 ? C->warn : g.full ? kYellow : kWhite;
    o.spr = 40 + c / 100; Put(n.d3, o);
    o.spr = 40 + c / 10 % 10; Put(n.d2, o);
    o.spr = 40 + c % 10; Put(n.d1, o);
}

void Weapons(const Lp1HudValues& v, int right, float ticks) {
    Side& s = M->side[right];
    bool left = !right;
    const Lp1Gun &g = right ? v.right : v.left, &sm = right ? v.stowed : v.left2, &of = right ? v.offerRight : v.offerLeft;
    const Elem &main = El(kMain[right].plate), &small_ = El(kSmall[right].plate), &offer = El(kOffer[right].plate);
    const void* id = g.has ? g.id : nullptr;
    const void* smallId = sm.has ? sm.id : nullptr;
    if (v.sample) s = Side();
    else if (id != s.id) {
        s.dx = s.dy = 0;
        if (id && (id == s.offer || id == s.stow)) {   // it comes from the pickup panel / from the small one
            const Elem& a = id == s.offer ? offer : small_;
            s.dx = a.x - main.x; s.dy = a.y - main.y;
            s.close = 8;
        }
        if (smallId && smallId != s.stow && s.id) { s.smallDx = right ? 242.f : -242.f; s.smallWait = 4; }
    }
    s.id = id; s.stow = smallId;
    float keep = powf(0.8f, ticks);            // 1/5 of the way still to go, per tick
    s.dx *= keep; s.dy *= keep;
    if (fabsf(s.dx) + fabsf(s.dy) < 0.5f) s.dx = s.dy = 0;
    s.close = fmaxf(0, s.close - ticks);
    if (s.smallWait > 0) s.smallWait -= ticks;
    else { s.smallDx *= keep; if (fabsf(s.smallDx) < 0.5f) s.smallDx = 0; }
    s.open = !of.has ? 0 : v.sample ? 4 : of.id != s.offer ? 0 : fminf(4, s.open + ticks);
    s.offer = of.has ? of.id : nullptr;

    if (sm.has) PanelOf(kSmall[right], sm, left, s.smallDx, 0);
    if (s.close > 0) { Opt o; o.sy = s.close / 8; Plate(right ? "116_weapon_right_anim" : "115_weapon_left_anim", o); }
    PanelOf(kMain[right], g, left, s.dx, s.dy);
    if (of.has && s.open > 0) PanelOf(kOffer[right], of, left, 0, 0, s.open / 4);
    if (right && v.vs && v.boost >= 0) {
        Put("135_boostgage_0");
        Additive add;
        Opt o; o.sy = fminf(v.boost, 1);
        if (v.boost > 0) Put("136_boostgage_1", o);
    }
}

void Ticks(const Lp1Arm& a, float cx, float cy, const char* first) {   // the arc: 10 ticks, the last ones stay longest
    int n = a.mag <= 0 ? 0 : (int)(a.mag * 10 + 0.001f);
    if (n == 0 && a.mag > 0) n = 1;            // at least one while a round is left
    if (n > 10) n = 10;
    const Elem& e = El(first);
    ImU32 col = a.hot ? C->warn : a.reloading ? kReload : e.col;
    Edged edge;
    for (int i = 10 - n; i < 10; i++) Spr(g_ck, e.spr + i, cx, cy, col);
}

// Colour-blind mode: what the sight is on, as a shape too, the same ones as at our normal reticle: enemy = four corners,
// friend = a bar under the sight, something to use or hook onto = a hook to the lower right. r = just outside the ring, below = the bar's place.
void AimMark(int aim, float x, float y, ImU32 col, float r, float below) {
    if (aim != LaEnemy && aim != LaFriend && aim != LaUse) return;
    float t = fmaxf(1.f, Rnd(1.8f * G.p.k)), e = g_contrast ? EdgeW() : 1.f;
    for (int pass = 0; pass < 2; pass++) {
        float g = pass ? 0.f : e;
        ImU32 c = pass ? col : IM_COL32(0, 0, 0, 200);
        auto box = [&](float ax, float ay, float w, float h) {   // from (ax, ay) in units, w x h in pixels (- = the other way)
            float px = Rnd(X(ax)), py = Rnd(Y(ay));
            ImVec2 a(fminf(px, px + w), fminf(py, py + h)), b(fmaxf(px, px + w), fmaxf(py, py + h));
            G.dl->AddRectFilled(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), c);
        };
        float n = Rnd(9 * G.p.k);
        if (aim == LaEnemy)
            for (int i = -1; i <= 1; i += 2)
                for (int j = -1; j <= 1; j += 2) { box(x + i * r, y + j * r, -i * n, -j * t); box(x + i * r, y + j * r, -i * t, -j * n); }
        else if (aim == LaFriend) box(x - 14, y + below, 28 * G.p.k, t);
        else { box(x + r * 0.8f, y + r * 0.8f, t, 14 * G.p.k); box(x + r * 0.8f, y + r * 0.8f + 14, -n, t); box(x + r * 0.8f - 9, y + r * 0.8f + 14, t, -n * 0.7f); }
    }
}

void Reticle(const Lp1HudValues& v) {
    float x = v.aimX, y = v.aimY;
    const Lp1Arm &r = v.arm[1], &l = v.arm[0];
    ImU32 aim = v.aim == LaEnemy ? C->aimEnemy : v.aim == LaFriend ? C->aimFriend : v.aim == LaUse && !v.vs ? C->aimUse : v.aim == LaTeng ? C->aimTeng : 0;
    auto at = [&](const char* n, float dx, ImU32 col = 0) { const Elem& e = El(n); Spr(g_ck, e.spr, x + dx, y, col ? col : e.col); };
    // the thin rings are added light in LP1; high contrast: solid with a dark edge (light over solid would shift the
    // colours: orange came out yellow)
    auto light = [&](const char* n, float dx, ImU32 col = 0) {
        if (g_contrast) { { Edged edge; at(n, dx, col); } at(n, dx, col); return; }
        Additive add;
        at(n, dx, col);
    };
    if (v.colorBlind && v.ownSight) AimMark(v.aim, x, y, aim, v.vs ? 68.f : 24.f, v.vs ? 45.f : 24.f);
    if (!v.vs) {
        if (r.shown && (v.ownSight || r.energy)) at(r.energy ? "137_hm_laser_0" : "074_target_hm_1", 0);
        if (v.ownSight) light("target_hm", 0, aim);
        if (r.shown) light(r.energy ? "138_hm_laser_1" : "108_hm_reloadguide", 0);
        if (r.shown && !r.energy) Ticks(r, x, y + 26, "075_hm_reload_0");
    } else {
        const char* const shade[2] = {"target_left", "target_right"}; const char* const ring[2] = {"target_left_1", "target_right_1"};
        const char* const ls[2] = {"131_lasertarget_l_0", "133_lasertarget_r_0"}; const char* const lr[2] = {"132_lasertarget_l_1", "134_lasertarget_r_1"};
        const char* const mark[2] = {"153_centmark_left", "154_centmark_right"};
        for (int s = 0; s < 2; s++) {
            const Lp1Arm& a = v.arm[s];
            float dx = s ? 16.f : -16.f;       // the halves stand 16 apart from the middle
            if (v.ownSight || a.energy) {
                at(a.energy ? ls[s] : shade[s], dx);
                light(a.energy ? lr[s] : ring[s], dx);
            }
            if (v.ownSight) { Edged edge; at(mark[s], dx, aim); }
            if (a.shown && !a.energy) Ticks(a, x + (s ? 56 : -56), y, s ? "064_r_reload_0" : "054_l_reload_0");
        }
    }
    if (((r.shown && r.empty) || (v.vs && l.shown && l.empty)) && (g_still || fmodf(M->t, 30) >= 15)) {
        Spr(g_ck, El("085_tamagire_0").spr, x, y - 8, El("085_tamagire_0").col);   // the crossed-out cartridge
        Spr(g_ck, El("086_tamagire_1").spr, x, y - 8, kWhite);
    }
}

void Danger(const Lp1HudValues& v, float ticks) {
    if (v.vs && !v.sample && v.life < 0.2f && M->lastLife >= 0.2f && v.life > 0) M->danger = 0;
    if (!v.vs || v.life <= 0) M->danger = -1;
    M->lastLife = v.life;
    if (M->danger < 0) return;
    float p = v.calm ? M->danger : fmodf(M->danger, 35);   // fade in 8, hold 19, out 8; three times (calm: one long one)
    float end = v.calm ? 105.f : 35.f;
    float a = p < 8 ? p / 8 : p < end - 8 ? 1.f : (end - p) / 8;
    Edged edge;
    Spr(g_ck, El("121_danger").spr, 640, 360, Alpha(C->danger, a));
    M->danger += ticks;
    if (M->danger >= 105) M->danger = -1;
}

constexpr float kRx = 1112, kRy = 136, kRange = 65, kUnit = 75.f / 65.f;   // LP1: 65 m = 75 units
void Radar(const Lp1HudValues& v) {
    const float deg = 57.29578f;
    // the disc's 50 % black is in LP1's picture; a darker plate (HUD OPACITY) is put under it: together 50 % x plate
    float under = 1 - (1 - fminf(0.5f * g_plate, 0.95f)) / 0.5f;
    if (under > 0) G.dl->AddCircleFilled(ImVec2(X(kRx), Y(kRy)), 79 * G.p.k, IM_COL32(0, 0, 0, (int)(under * 255 + 0.5f)), 64);
    Spr(g_ck, El("lader").spr, kRx, kRy, El("lader").col);
    Spr(g_ck, El("hougaku").spr, kRx, kRy, El("hougaku").col, 1, 1, v.north * deg + 0.001f);
    for (int i = 0; i < v.markCount; i++) {
        const Lp1Mark& m = v.marks[i];
        float d = sqrtf(m.right * m.right + m.ahead * m.ahead), h = fabsf(m.up), h0 = v.vs ? 16.f : 8.f, h1 = v.vs ? 40.f : 30.f;
        bool squad = m.kind == Lp1Mark::Friend || m.kind == Lp1Mark::FriendVs || m.kind == Lp1Mark::FriendHelp;
        if (d >= kRange && !squad) continue;
        float a = d > 55 ? (kRange - d) / 10 : 1.f, in = squad && d > kRange ? kRange / d : 1.f;   // the squad stays at the ring's edge
        if (squad) a = 1;
        else a *= h <= h0 ? 1.f : h >= h1 ? 0.f : (h1 - h) / (h1 - h0);
        int spr = 16;
        float z = 1;
        ImU32 c = C->enemy;
        switch (m.kind) {
            case Lp1Mark::BigEnemy: z = 1.8f; break;
            case Lp1Mark::Friend: spr = 225; c = C->squad; break;
            case Lp1Mark::FriendVs: spr = 226; z = 1.3f; c = C->squad; break;
            case Lp1Mark::FriendHelp: spr = 225; c = g_still || fmodf(M->t, 16) < 8 ? C->squadHelp : kWhite; break;
            case Lp1Mark::Post: spr = 227; c = kYellow; break;
            default: break;
        }
        Edged edge;
        Spr(g_ck, spr, kRx + m.right * kUnit * in, kRy - m.ahead * kUnit * in, Alpha(c, a), z, z);
    }
    if (v.arrowAlpha > 0)
        Spr(g_ck, El("109_mokutekichi").spr, kRx, kRy, Alpha(El("109_mokutekichi").col, v.arrowAlpha), 1, 1, v.arrowAngle * deg + 0.001f);
    if (g_contrast)                            // the added light needs something dark behind it
        for (int i = 0; i < v.hitCount; i++) {
            float a = 1 - v.hits[i].age / 1.5f;
            if (a > 0) Spr(g_ck, El("125_hitmark").spr, kRx, kRy, IM_COL32(0, 0, 0, (int)(230 * a)), 1.2f, 1.05f, v.hits[i].angle * deg + 0.001f);
        }
    if (v.hitCount > 0) {
        Additive add;
        for (int i = 0; i < v.hitCount; i++) {
            float a = 1 - v.hits[i].age / 1.5f;    // LP1: 180 of 255, 1 less per frame at its 120 fps
            if (a > 0) Spr(g_ck, El("125_hitmark").spr, kRx, kRy, WithA(C->hit, (int)(180 * a)), 1, 1, v.hits[i].angle * deg + 0.001f);
        }
    }
}

void Posts(const Lp1HudValues& v, const Lp1HudPlace& vit) {
    // the long life bar of a suit reaches the row at big sizes: the row goes below it
    if (v.vs && v.showVitals && vit.ox + 536 * vit.k > X(640 - v.postCount * 14.f) && vit.oy + 80 * vit.k > Y(48)) G.p.oy += vit.oy + 80 * vit.k - Y(48);
    for (int i = 0; i < v.postCount; i++) {
        float x = 640 - v.postCount * 14.f + i * 28.f;
        int st = v.posts[i].state;
        Spr(g_ck, El("148_datapost_0").spr, x, 48, El("148_datapost_0").col);
        Spr(g_ck, El("149_datapost_1").spr, x, 48, st == 1 ? C->postOurs : st == 2 ? C->postTheirs : El("149_datapost_1").col);
        char t[8];
        sprintf_s(t, "%d", v.posts[i].no);
        Txt(x + 12, 86, 11, 0.5f, kText, t);
    }
}

// LP1's dark pill. LP1's own pictures say "E / B : Enter" in one piece; ours names the key the player really has.
void Prompt(const Lp1Prompt& p, float y, bool band) {
    float k = G.p.k, px = 21 * k, kpx = px * 0.86f;
    ImFont* f = FontFor(px);
    ImVec2 lt = f->CalcTextSizeA(px, FLT_MAX, 0, p.label), kt = f->CalcTextSizeA(kpx, FLT_MAX, 0, p.key);
    float cap = p.key[0] ? fmaxf((p.pad ? 28 : 26) * k, kt.x + 12 * k) : 0, gap = p.key[0] ? 16 * k : 0;
    float w = cap + gap + lt.x + 24 * k, cx = X(640), cy = Rnd(Y(y));
    ImVec2 a(Rnd(cx - w / 2), Rnd(cy - 19 * k)), b(Rnd(cx + w / 2), Rnd(cy + 19 * k));
    G.dl->AddRectFilled(a, b, IM_COL32(38, 45, 54, 235), 5 * k);
    float x = a.x + 12 * k;
    if (band) {                                // T-ENG 0: a slanted red band pulses behind the word
        float t = g_still ? 0.6f : Tri(32), x0 = x + cap + gap - 6 * k, x1 = b.x - 4 * k, s = 10 * k;
        G.dl->AddQuadFilled(ImVec2(x0 + s, a.y + 3 * k), ImVec2(x1, a.y + 3 * k), ImVec2(x1 - s, b.y - 3 * k), ImVec2(x0, b.y - 3 * k), IM_COL32(200, 0, 20, (int)(200 * t)));
    }
    if (p.key[0]) {
        ImVec2 m(x + cap / 2, cy);
        char c = p.pad && !p.key[1] ? p.key[0] : 0;
        ImU32 fill = c == 'B' ? IM_COL32(214, 72, 44, 255) : c == 'X' ? IM_COL32(70, 146, 206, 255) : c == 'A' ? IM_COL32(92, 176, 72, 255) :
                     c == 'Y' ? IM_COL32(226, 178, 40, 255) : IM_COL32(200, 200, 196, 255);
        if (c) G.dl->AddCircleFilled(m, 14 * k, fill);
        else G.dl->AddRectFilled(ImVec2(x, cy - 13 * k), ImVec2(x + cap, cy + 13 * k), fill, 3 * k);
        G.dl->AddText(f, kpx, ImVec2(Rnd(m.x - kt.x / 2), Rnd(m.y - kt.y / 2)), IM_COL32(25, 28, 32, 255), p.key);
        x += cap;
        G.dl->AddText(f, px, ImVec2(Rnd(x + 5 * k), Rnd(cy - lt.y / 2)), kWhite, ":");
        x += gap;
    }
    G.dl->AddText(f, px, ImVec2(Rnd(x), Rnd(cy - lt.y / 2)), kWhite, p.label);
}

void Centre(const Lp1HudValues& v, const Lp1HudPlace* place, float ticks) {
    // the free width between the bottom panels: a big boss bar gets shorter instead of lying over them
    const Lp1HudPlace &l = place[LgLeft], &r = place[LgRight];
    float half = fminf(X(640) - (l.ox + 292 * l.k), (r.ox + 988 * r.k) - X(640)) / G.p.k;
    const Lp1HudPlace keep = G.p;
    if (half < 200) {                          // a very narrow gap: the whole bar gets smaller, about its bottom middle
        float z = fmaxf(half, 60.f) / 200, x = X(640), y = Y(688);
        G.p.k *= z; G.p.ox = x - 640 * G.p.k; G.p.oy = y - 688 * G.p.k;
        half = 200;
    }
    for (int i = 0; i < 8; i++) {
        if (i >= v.bossCount) { M->bossTrail[i] = 0; continue; }
        float wide = fminf(v.bosses[i].wide ? 880.f / 640 : 1.f, half / 320), x0 = 640 - 297 * wide;
        float full = 594 * wide, y = -36.f * i, w = full * Clamp1(v.bosses[i].life);   // more than one: stacked upward
        // the trail is kept as a share of the bar, so another HUD size in the middle of a fight doesn't stretch it
        M->bossTrail[i] = v.sample ? w / full : fmaxf(w / full, M->bossTrail[i] - ticks / full);
        Opt o; o.dy = y; o.sx = wide;
        Put("122_bosslife_waku", o);
        Under(x0, 656 + y, full, 16);
        Bar(x0 + w, 656 + y, M->bossTrail[i] * full - w, 16, C->trailTop, C->trailBot);
        Bar(x0, 656 + y, w, 16, C->lifeTop, C->lifeBot);
        Txt(x0, 640 + y, 15, 0, kWhite, v.bosses[i].name);   // LP1 shows none; Chris wants to keep it
    }
    G.p = keep;
    if (!v.showPrompts) return;
    float base = 560 - v.promptLift;
    for (int i = 0; i < v.promptCount; i++) Prompt(v.prompts[i], base - 44.f * i, i == 0 && v.enterNoTeng);
    if (v.mash) {
        float y = base - 64 - 44.f * (v.promptCount > 1 ? v.promptCount - 1 : 0) - 10;
        Spr(g_ck, 159 + (g_still ? 0 : (int)M->t % 3), 640, y, El("101_renda").col);
        Lp1Arm a; a.mag = v.hold;
        Ticks(a, 640, y + 10, "075_hm_reload_0");
    }
}

void Scope(const Lp1HudValues& v, float W, float H) {
    if (!g_sc.tex) return;
    constexpr ImU32 kBlack = IM_COL32(0, 0, 0, 255);
    float x = v.aimX, y = v.aimY;
    ImVec2 a(Rnd(X(x - 504)), Rnd(Y(y - 504))), b(Rnd(X(x + 504)), Rnd(Y(y + 504)));
    Spr(g_sc, 0, x, y, kBlack);
    auto black = [&](float x0, float y0, float x1, float y1) { if (x1 > x0 && y1 > y0) G.dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), kBlack); };
    black(0, 0, a.x, H); black(b.x, 0, W, H); black(a.x, 0, b.x, a.y); black(a.x, b.y, b.x, H);   // to the screen's edges, 32:9 too
    Spr(g_sc, 5, x, y, IM_COL32(240, 0, 16, 255));
}

}  // namespace

// ---------------------------------------------------------------- the seam
int g_lp1Solid[2];

bool Lp1HudReady() {
    if (!g_state) {
        std::string why;
        g_state = Load(&why) ? 1 : -1;
        if (g_state > 0) MakeAdd();
        else Log("LP1 HUD: lpc\\ui\\hud1: %s (made by work\\lp1-port\\lp1_hud.py): the normal HUD is drawn", why.c_str());
    }
    return g_state > 0;
}

float g_reached[HgCount];                      // the size each group really got (HUD SCALE x its own size), 1 = 100 %
float Lp1HudSizeReached(int g) { return g >= 0 && g < HgCount ? g_reached[g] : 0.f; }

void Lp1HudDefaultPlaces(float W, float H, const float* gs, float margin, bool edge, Lp1HudPlace out[LgCount]) {
    // the corner each group hangs from, in LP1's units (its outermost point)
    static const struct { float x, y; int group; } at[LgCount] = {
        {64, 34, HgVitals}, {1216, 34, HgRadar}, {640, 48, HgNames}, {64, 688, HgWeapon}, {1216, 688, HgWeapon}, {640, 688, HgNames}, {640, 360, HgReticle}};
    float k0 = H / 720 * margin, mid = H * 16 / 9;
    float x0 = edge || W <= mid ? 0 : (W - mid) / 2, x1 = W - x0;
    // Big sizes: each side holds two groups above each other (life with three partners / radar, and the weapon panels
    // with the pickup). Where they would meet, the bigger one stops growing. The same whatever is shown, so nothing jumps.
    float ks[HgCount];
    for (int g = 0; g < HgCount; g++) ks[g] = gs ? gs[g] : 1.f;
    auto fit = [&](float& top, float topH, float& low, float lowH) {
        float room = 720 - 72 * margin - 8;    // between the margins (34 at the top, 32 at the bottom), in LP1's units
        if (top * topH + low * lowH <= room) return;
        float both = room / (topH + lowH);
        if (top <= both) low = (room - top * topH) / lowH;
        else if (low <= both) top = (room - low * lowH) / topH;
        else top = low = both;
    };
    float leftLow = ks[HgWeapon], rightLow = ks[HgWeapon];
    fit(ks[HgVitals], 210, leftLow, 240);
    fit(ks[HgRadar], 206, rightLow, 240);
    ks[HgWeapon] = fminf(leftLow, rightLow);   // both sides alike
    for (int g = 0; g < HgCount; g++) g_reached[g] = ks[g];
    for (int g = 0; g < LgCount; g++) {
        Lp1HudPlace& p = out[g];
        p.group = at[g].group;
        p.k = H / 720 * ks[p.group];
        float px = at[g].x < 600 ? x0 + at[g].x * k0 : at[g].x > 700 ? x1 - (1280 - at[g].x) * k0 : W / 2;
        float py = g == LgMiddle ? H / 2 : at[g].y > 360 ? H - (720 - at[g].y) * k0 : at[g].y * k0;
        p.ox = px - at[g].x * p.k;
        p.oy = py - at[g].y * p.k;
    }
}

void Lp1HudReset() { if (g_state < 0) g_state = 0; g_mem[0] = Memory(); }

void Lp1HudDraw(ImDrawList* dl, float W, float H, float dt, const Lp1HudValues& v, const Lp1HudPlace place[LgCount], Lp1HudBox box[LgCount]) {
    if (box) for (int i = 0; i < LgCount; i++) box[i] = Lp1HudBox();
    if (!dl || !Lp1HudReady()) return;
    M = &g_mem[v.sample ? 1 : 0];
    g_still = v.calm || v.sample;
    g_contrast = v.contrast; g_edge = false;
    g_plate = v.contrast ? fmaxf(v.plate, 1.6f) : v.plate;   // high contrast: 80 % black behind every panel
    C = v.colorBlind ? &kBlind : &kLp1;
    float ticks = v.sample ? 0.f : fminf(dt, 0.25f) * 30;
    M->t = fmodf(M->t + ticks, 4800);
    if (M->unit != v.unit) {                   // into or out of a suit: nothing slides or trails over
        float t = M->t;
        *M = Memory();
        M->t = t; M->unit = v.unit; M->lastLife = v.life;
        M->side[0].id = v.left.has ? v.left.id : nullptr; M->side[0].stow = v.left2.has ? v.left2.id : nullptr;
        M->side[1].id = v.right.has ? v.right.id : nullptr; M->side[1].stow = v.stowed.has ? v.stowed.id : nullptr;
    }
    auto begin = [&](int g) { G.dl = dl; G.p = place[g]; G.v0 = dl->VtxBuffer.Size; };
    auto end = [&](int g) {
        Lp1HudBox b;
        for (int i = G.v0; i < dl->VtxBuffer.Size; i++) {
            const ImDrawVert& q = dl->VtxBuffer[i];
            if (!(q.col & IM_COL32_A_MASK)) continue;
            if (!b.has) { b.lo = b.hi = q.pos; b.has = true; continue; }
            b.lo.x = fminf(b.lo.x, q.pos.x); b.lo.y = fminf(b.lo.y, q.pos.y);
            b.hi.x = fmaxf(b.hi.x, q.pos.x); b.hi.y = fmaxf(b.hi.y, q.pos.y);
        }
        float dx = Rnd(place[g].dx), dy = Rnd(place[g].dy);
        if (b.has && (dx != 0.f || dy != 0.f)) {   // the player's own position: moved as one, never off the screen
            ImVec2 lo = b.lo, hi = b.hi, &m = M->moved[g];
            if (g == LgRadar) { lo = ImVec2(X(kRx - 86), Y(kRy - 86)); hi = ImVec2(X(kRx + 86), Y(kRy + 86)); }   // the ring, not its marks
            const Side* s = g == LgLeft ? &M->side[0] : g == LgRight ? &M->side[1] : nullptr;
            if (!s || (s->dx == 0.f && s->dy == 0.f && s->smallDx == 0.f)) {   // a panel sliding in from the edge: as before
                float e = H * 0.004f;
                m.x = fmaxf(fminf(0.f, e - lo.x), fminf(fmaxf(0.f, W - e - hi.x), dx));
                m.y = fmaxf(fminf(0.f, e - lo.y), fminf(fmaxf(0.f, H - e - hi.y), dy));
            }
            for (int i = G.v0; i < dl->VtxBuffer.Size; i++) { dl->VtxBuffer[i].pos.x += m.x; dl->VtxBuffer[i].pos.y += m.y; }
            b.lo.x += m.x; b.hi.x += m.x; b.lo.y += m.y; b.hi.y += m.y;
        }
        if (box) box[g] = b;
    };
    begin(LgMiddle);                           // first: the scope's black lies under everything else
    if (v.scope) { g_lp1Solid[0] = dl->VtxBuffer.Size; Scope(v, W, H); G.v0 = g_lp1Solid[1] = dl->VtxBuffer.Size; }   // a full-screen scope is no box to keep clear of
    else if (v.showReticle) Reticle(v);
    if (v.showVitals) Danger(v, ticks);
    end(LgMiddle);
    begin(LgVitals); if (v.showVitals) Vitals(v, ticks); end(LgVitals);
    begin(LgLeft); if (v.showWeapons) Weapons(v, 0, ticks); end(LgLeft);
    begin(LgRight); if (v.showWeapons) Weapons(v, 1, ticks); end(LgRight);
    begin(LgRadar); if (v.showRadar) Radar(v); end(LgRadar);
    begin(LgPosts); if (v.showPrompts) Posts(v, place[LgVitals]); end(LgPosts);
    begin(LgCentre); Centre(v, place, ticks); end(LgCentre);
}

}  // namespace ui
