// The current objective (Brief, 2026-11-07). Header and LP2 / LP1 sources: ui_objective.h.
// Drawn by ui_tab.cpp (hold-Tab scoreboard) and ui_ingame.cpp (Start menu OBJECTIVES page), both marked "Brief".
#include "ui_internal.h"
#include "ui_objective.h"
#include "../lp1/mission.h"
#include "../lp1/lp1_objectives.h"
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace ui {
namespace {

typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

constexpr uintptr_t kLocalRecord = 0x01852078;   // *: the local player record (+0x6C0 = its uIdPdaGFx)
constexpr int kPdaObjective = 0x1BE4;            // int: current objective number, -1 none (uIdPdaGFx::vfunc_05)
constexpr int kMsgGjObjective = 0x684;           // MsgGJ id of objective 0 (0x00F2BD40: number < 0x46)

u8* LocalPda() {
    u8* rec = nullptr, *pda = nullptr;
    return Rd((void*)kLocalRecord, &rec) && rec && Rd(rec + 0x6C0, &pda) ? pda : nullptr;
}
int Lp2ObjectiveNo() {
    u8* pda = LocalPda();
    int no = -1;
    return pda && Rd(pda + kPdaObjective, &no) ? no : -1;
}

using MsgGet_t = const char*(__thiscall*)(void*, const char*, int, int);
bool MsgRaw(const char* table, int id, char* out, size_t cap) {   // LP2's own lookup 0x0077B280 (g_sPlanetFlash, table, id, 0x16 = current language)
    out[0] = 0;
    __try {
        void* fl = *(void**)0x018E0860;
        if (!fl) return false;
        const char* s = ((MsgGet_t)0x0077B280)(fl, table, id, 0x16);
        size_t n = 0;
        if (s) for (; s[n] && n < cap - 1; n++) out[n] = s[n];
        out[n] = 0;
        return n > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; return false; }
}
std::string Msg(const char* table, int id) {
    char out[512];
    MsgRaw(table, id, out, sizeof(out));
    std::string r = out;
    for (auto& c : r) if (c == '\n' || c == '\r') c = ' ';
    if (r.rfind("DUMMY", 0) == 0) r.clear();
    return r;
}

void GmEpArea(int* ep, int* area) {
    u8* gm = nullptr;
    u8 e = 0, a = 0;
    if (Rd((void*)0x018520C0, &gm) && gm) { Rd(gm + 0x257, &e); Rd(gm + 0x25A, &a); }
    *ep = e; *area = a;
}
int PartOf(int ep, int area) {   // area table 0x017465F8 (16 bytes: flags, episode, part, area ...)
    for (unsigned i = 0; i < 0xC2; i++) {
        const u8* b = (const u8*)(0x017465F8 + i * 16);
        if (b[1] == ep && b[3] == area) return b[2];
    }
    return -1;
}
std::string Upper(std::string s) { for (auto& c : s) c = (char)toupper((unsigned char)c); return s; }

std::mutex g_lock;
ObjectiveView g_view;           // guarded
// game thread
std::string g_ctx, g_cur;
ULONGLONG g_changed;
ULONGLONG g_next;
std::string g_prev;
std::atomic<int> g_setReq{-2};  // door ui.objective (LP2 test write), applied in the tick

}  // namespace

void ObjectiveTick() {
    int req = g_setReq.exchange(-2);
    if (req != -2) {
        u8* pda = LocalPda();
        bool ok = pda && Wr(pda + kPdaObjective, req);
        Log("objective: door test: PDA +0x1BE4 = %d (what LP2's radio window writes) %s", req, ok ? "done" : "FAILED (no PDA)");
        g_next = 0;
    }
    ULONGLONG now = GetTickCount64();
    Lp1ObjectivesTick();
    if (now < g_next) return;
    g_next = now + 250;
    ObjectiveView v;
    int ep, area;
    GmEpArea(&ep, &area);
    Lp1ObjState ls;
    bool lp1 = Lp1TablesLoaded() && Lp1ObjectivesNow(&ls);
    if (lp1) {
        v.valid = true;
        v.lp1 = true;
        v.ours = true;
        v.context = "lp1 " + ls.stage;
        v.title = "LOST PLANET  -  " + (ls.title.empty() ? "STAGE " + ls.stage.substr(1) : Upper(ls.title));
        for (int i = 0; i < (int)ls.rows.size(); i++) {
            const Lp1ObjRow& r = ls.rows[i];
            v.rows.push_back({r.text + (r.optional ? "  (optional)" : ""), r.done ? 2 : i == ls.current ? 1 : 0, r.optional});
        }
        if (ls.current >= 0) v.current = ls.rows[ls.current].text;
        else if (!ls.rows.empty()) v.current = "Mission complete";
        v.brief = ls.objective;
        v.destination = ls.destination;
    } else if (ep >= 1 && ep <= 6 && !Lp1TablesLoaded()) {
        int part = PartOf(ep, area);
        char t[96], c[32];
        if (part == 0) sprintf_s(t, "LOST PLANET 2  -  EPISODE %d  -  PROLOGUE", ep);
        else sprintf_s(t, "LOST PLANET 2  -  EPISODE %d  -  CHAPTER %d", ep, part);
        sprintf_s(c, "lp2 %d-%d", ep, part);
        v.valid = true;
        v.title = t;
        v.context = c;
        v.lp2No = Lp2ObjectiveNo();
        if (v.lp2No >= 0 && v.lp2No < 0x46) v.current = Msg("MsgGJ", kMsgGjObjective + v.lp2No);
        // a new area of the same chapter starts with -1 until its first radio call: keep the last one meanwhile
        if (v.current.empty() && v.context == g_ctx) v.current = g_cur;
    }
    if (v.context != g_ctx) {
        if (!g_ctx.empty() || !v.context.empty()) Log("objective: %s -> %s", g_ctx.empty() ? "(none)" : g_ctx.c_str(), v.context.empty() ? "(none)" : v.context.c_str());
        g_ctx = v.context;
        g_prev.clear();
        g_cur = v.current;
        g_changed = v.current.empty() ? 0 : now;
        if (!v.current.empty()) Log("objective: %s: \"%s\"%s", g_ctx.c_str(), v.current.c_str(), v.lp2No >= 0 ? " (LP2 no. set)" : "");
    } else if (v.current != g_cur) {
        if (!g_cur.empty()) g_prev = g_cur;
        Log("objective: %s: \"%s\" -> \"%s\" (LP2 no. %d)", g_ctx.c_str(), g_cur.c_str(), v.current.c_str(), v.lp2No);
        g_cur = v.current;
        g_changed = now;
    }
    v.previous = g_prev;
    v.sinceChange = g_changed ? (now - g_changed) / 1000.0 : 1e9;
    std::lock_guard<std::mutex> l(g_lock);
    g_view = v;
}

ObjectiveView ObjectiveNow() {
    std::lock_guard<std::mutex> l(g_lock);
    ObjectiveView v = g_view;
    return v;
}

bool ObjectiveDoorGet(const char* what, double* v) {
    ObjectiveView o = ObjectiveNow();
    if (!strcmp(what, "objective")) {
        if (o.lp1) { int k = -1; for (int i = 0; i < (int)o.rows.size(); i++) if (o.rows[i].state == 1) k = i; *v = k; }
        else *v = o.lp2No;
        return true;
    }
    if (!strcmp(what, "objectiveSince")) { *v = o.sinceChange > 1e8 ? -1 : o.sinceChange; return true; }
    return false;
}
bool ObjectiveDoorSet(const char* what, double v) {
    if (strcmp(what, "objective") || v < -1 || v >= 0x46) return false;
    if (Lp1TablesLoaded()) return false;
    g_setReq = (int)v;
    return true;
}

// ---------------------------------------------------------------- drawing
namespace {
std::string FitText(Font f, std::string s, float maxW) {
    if (maxW <= 0.f || TextWidth(f, s.c_str()) <= maxW) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > maxW) s.pop_back();
    return s + "...";
}
float WrapText(ImDrawList* dl, Font f, ImVec2 p, ImU32 c, const char* s, float wrap) {
    dl->AddText(GetFont(f), FontSize(f), p, c, s, nullptr, wrap);
    return GetFont(f)->CalcTextSizeA(FontSize(f), FLT_MAX, wrap, s).y;
}
}  // namespace

float ObjectiveBlock(ImDrawList* dl, float x, float y, float w, float H, float a, bool full) {
    ObjectiveView o = ObjectiveNow();
    if (!o.valid) return 0.f;
    float y0 = y;
    const char* head = full ? "CURRENT OBJECTIVE" : "OBJECTIVE";
    Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), head, FontSize(Font::Small) * 0.06f);
    // "UPDATED" / "NEW": a pulsing orange tag for 8 s after the objective changed
    bool pulse = !o.current.empty() && o.sinceChange < 8.0;
    if (pulse) {
        float t = (float)o.sinceChange;
        float k = 0.55f + 0.45f * cosf(t * 6.2832f * 0.9f);
        float fade = t > 7.f ? 8.f - t : 1.f;
        const char* tag = o.previous.empty() ? "NEW" : "UPDATED";
        float tw = TextWidth(Font::Small, tag, FontSize(Font::Small) * 0.08f);
        float px = x + w - tw - H * 0.012f, py = y - H * 0.002f;
        dl->AddRectFilled(ImVec2(px - H * 0.008f, py), ImVec2(x + w, py + FontSize(Font::Small) * 1.15f),
                          Alpha(col::Orange, a * fade * (0.25f + 0.55f * k)), H * 0.003f);
        Text(dl, Font::Small, ImVec2(px, py + FontSize(Font::Small) * 0.06f), Alpha(col::Ice, a * fade), tag, FontSize(Font::Small) * 0.08f);
    }
    y += FontSize(Font::Small) * 1.35f;
    // the current objective, with an orange bar on its left (brighter while it pulses)
    std::string cur = o.current.empty() ? (o.lp1 ? "Make your way through the stage" : "No objective yet") : o.current;
    ImU32 cc = o.current.empty() ? col::IceDim : col::Ice;
    Font cf = full ? Font::Item : Font::Body;
    float bar = H * 0.004f, tx = x + bar + H * 0.012f, tw = w - (tx - x);
    float hgt;
    if (full) hgt = WrapText(dl, cf, ImVec2(tx, y), Alpha(cc, a), cur.c_str(), tw);
    else { std::string s = FitText(cf, cur, tw * 2.f); hgt = WrapText(dl, cf, ImVec2(tx, y), Alpha(cc, a), s.c_str(), tw); }
    float glow = pulse ? 0.6f + 0.4f * cosf((float)o.sinceChange * 6.2832f * 0.9f) : 0.7f;
    dl->AddRectFilled(ImVec2(x, y + H * 0.002f), ImVec2(x + bar, y + hgt - H * 0.002f), Alpha(col::Orange, a * glow));
    y += hgt + H * 0.006f;
    // the previous one, struck through
    if (!o.previous.empty()) {
        std::string p = FitText(Font::Small, o.previous, tw);
        float pw = TextWidth(Font::Small, p.c_str());
        Text(dl, Font::Small, ImVec2(tx, y), Alpha(col::Muted, a), p.c_str());
        float my = y + FontSize(Font::Small) * 0.55f;
        dl->AddLine(ImVec2(tx - H * 0.002f, my), ImVec2(tx + pw + H * 0.002f, my), Alpha(col::Muted, a), fmaxf(1.f, H * 0.0016f));
        y += FontSize(Font::Small) * 1.3f;
    }
    if (full && o.ours && o.lp1)
        y += WrapText(dl, Font::Small, ImVec2(tx, y), Alpha(col::Muted, a * 0.9f),
                      "LP1 gives one objective per mission; these steps are Lost Planet Combined's, from LP1's radio calls.", tw)
             + H * 0.004f;
    return y - y0;
}

}  // namespace ui
