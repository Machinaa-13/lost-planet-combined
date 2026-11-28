// AI grapple on LP1 stages: Squad2 2026-11-08. Overview: lp1_grapple.h.
//
// LP2 facts this file relies on (LP2 addresses, found 2026-11-08; notes\engine\ai-and-think.md "Partners grapple"):
//   * rNavigationMesh::nodeData (0x50 bytes, loader 0x00763230): +8 mpAttribute (u32 list), +0xC mNumberOfAttribute.
//     Attribute 0x800 = anchor link (two triangles from the floor at a wall's foot up to the ledge's rim).
//   * cAIPlanMoveTrace::vfunc_07 0x009988A0 (the partners' "follow the path" plan step) calls
//     FUN_00FB6F80 (__thiscall(trace ctx; float* aimOut), RET 4; ctx +4 = cAINavPathTrace, +8 = the unit, +0x60 = the
//     point after the link, +0x54 / +0x70 = "link ahead" bytes): within the next 5 path points and 2 m (1.5 m when
//     carrying), a point on a 0x800 / 0x2000000 polygon whose next point is higher -> aimOut = the first point after the
//     link - 10 cm (0x2000000: - 70, 0x8000: - 20) and it returns non-zero; the caller turns the virtual cursor to it
//     (cAIPlanMoveSetCursorMode mode 3) and, aimed >= 0.9, presses the anchor (think +0x1C8 |= 4).
//     FUN_00FB51F0 (same ctx) handles the other link kinds (0x400 jump, 0x1000, 0x8000, 0x40000 drop).
//   * Path portals are the current polygon's own edge (FUN_0073A9C0), so a link must sit on real mesh edges at both
//     ends (the converter splits triangles for that).
//   * Hanging on the wire: uCharacter mStatus (+0xCC0) 0x800000 (0x400000 while it swings, before the reel).
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_grapple.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;

bool g_nav = true;                 // [LP1Test] GrappleNav: the stage's nav mesh with LP2 anchor links
std::recursive_mutex g_lock;
std::string g_stage;               // the stage whose spots are loaded
std::vector<Lp1GrappleSpot> g_spots;
std::deque<std::string> g_events;
long g_aims, g_finds, g_partnerUps;

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / double(f.QuadPart);
}
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Pos(const u8* u, float p[3]) { return u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
float Dist3(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
const char* ClassName(const u8* u) {   // getDTI = vtable slot 4; MtDTI name at +4
    using GetDTI_t = u8*(__fastcall*)(const void*, void*);
    Lp2LockSnap lp2snap59;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* dti = ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap59, "lp1_grapple.cpp:59")) { return "?"; }
}

void Note(const char* fmt, ...) {
    char b[400];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        g_events.push_back(b);
        while (g_events.size() > 40) g_events.pop_front();
    }
    Lp1MissionLog("grapple: %s", b);
}

bool LoadSpots(const std::string& stage) {
    std::wstring f = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\grapple\\grapple.txt";
    FILE* fp = _wfopen(f.c_str(), L"rb");
    std::vector<Lp1GrappleSpot> v;
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp)) {
            if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
            Lp1GrappleSpot s = {};
            if (sscanf_s(line, "%d %f %f %f %f %f %f %f %f %f %d %d %d", &s.n, &s.foot[0], &s.foot[1], &s.foot[2],
                         &s.aim[0], &s.aim[1], &s.aim[2], &s.land[0], &s.land[1], &s.land[2], &s.height, &s.top,
                         &s.bottom) == 13)
                v.push_back(s);
        }
        fclose(fp);
    }
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_spots.swap(v);
    g_stage = stage;
    return fp != nullptr;
}

// ---------------------------------------------------------------- LP2's own decision: log it
using AimLink_t = unsigned(__fastcall*)(u8* ctx, void* edx, float* aim);   // FUN_00FB6F80, RET 4
AimLink_t oAimLink;
struct Seen { const u8* unit; double t; };
Seen g_seen[16];
unsigned __fastcall hkAimLink(u8* ctx, void* edx, float* aim) {
    unsigned r = oAimLink(ctx, edx, aim);
    if (r & 0xFF) {
        InterlockedIncrement(&g_aims);
        u8* unit = nullptr;
        Rd(ctx + 8, &unit);
        double now = Now();
        int slot = -1;
        for (int i = 0; i < 16; i++) if (g_seen[i].unit == unit) { slot = i; break; }
        if (slot < 0) for (int i = 0; i < 16; i++) if (!g_seen[i].unit || now - g_seen[i].t > 30.0) { slot = i; break; }
        if (slot >= 0 && (g_seen[slot].unit != unit || now - g_seen[slot].t > 3.0)) {
            g_seen[slot].unit = unit;
            g_seen[slot].t = now;
            float p[3] = {};
            Pos(unit, p);
            float a[3] = {};
            Rd(aim, &a[0]); Rd(aim + 1, &a[1]); Rd(aim + 2, &a[2]);
            Note("%s at %.0f %.0f %.0f: LP2's AI aims the anchor at the link's rim %.0f %.0f %.0f", ClassName(unit), p[0],
                 p[1], p[2], a[0], a[1], a[2]);
        }
    }
    return r;
}

// ---------------------------------------------------------------- partners: watch their grapples
// sPlanetUnit move line 13 "PL_CHAR" = the party's characters (party.cpp); you are Lp1MissionPlayer().
u8* LineFirst(int line) {
    u8* su = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) return nullptr;
    u8* u = nullptr;
    Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    return u;
}
struct Watch { const u8* unit; bool wire; double since; float from[3]; float maxY; };
Watch g_watch[8];

// Squad8 2026-11-28 (Chris, Mission 0: "not all of them are grappling up to the ledge at the beginning"): one of the three
// partners often fell back from the start's walkway (LP2w: "off the wire after 1.1 s at 16345 677 -48754: +6.1 m",
// up to 4 tries). Its anchor had flown OVER the walkway's rim and stuck on the wall behind it (16193 1763 -48825), so
// LP2 pulled it into the slab's underside and it let go. LP2's anchor (0x00C89AB0) tests only its head each update
// (~60 cm a step) and skips the rim's thin face (y 870..941 at x 16418); LP1's anchor flight (uWp00 act 2, 0x0084BEE0)
// tests the wire, the line from the hand to the head, and sticks on the rim (lp1_ledge.cpp has the same LP1 rule for
// your own ledge rappel). So while a partner's anchor flies (mStatus 0x400000 without 0x800000) the line from its hand
// (+130 cm) to the head is tested like LP1's wire (lineTest 0x0083F980, bullet list 2, mask 0x40800); once it meets
// geometry more than 30 cm short of the head, the head is put on that point (3 cm in along its flight), where LP2's own
// head test sticks it the next update. [LP1Test] PartnerWireRim=1 (0 = LP2's flight).
int g_wireRim = 1;
long g_rimFixes;
using LineTest_t = int(__fastcall*)(void* col, void* edx, const float* line, float* hit, float* plane, int p4, int list,
                                    unsigned mask, int p7, int p8, unsigned* p9, int p10, int p11);
bool WireLine(const float a[3], const float b[3], float hit[3]) {
    void* col = nullptr;
    if (!Rd((const void*)0x018DE7E4, &col) || !col) return false;
    float line[8] = {a[0], a[1], a[2], 0, b[0], b[1], b[2], 0}, h[4] = {0, 0, 0, 0}, pl[8] = {0};
    int r = 0;
    Lp2LockSnap lp2snap;
    __try { r = ((LineTest_t)0x0083F980)(col, nullptr, line, h, pl, 0, 2, 0x40800, -1, -1, nullptr, 1, 0); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_grapple.cpp:WireLine")) { return false; }
    if (!r) return false;
    hit[0] = h[0]; hit[1] = h[1]; hit[2] = h[2];
    return true;
}
u8* AnchorOf(const u8* h) {   // LP2 FUN_009B6060: the live hand weapon whose data starts with 0x10 (uWp00)
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr; DWORD fl = 0; u8* data = nullptr; u8 kind = 0;
        if (!Rd(h + 0x1688 + i * 4, &w) || !w || !Rd(w + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2)) continue;
        if (Rd(w + 0x2184, &data) && data && Rd(data, &kind) && kind == 0x10) return w;
    }
    return nullptr;
}
void PartnerWireRim(const u8* u, DWORD st) {
    if (!g_wireRim || !(st & 0x400000) || (st & 0x800000)) return;
    u8* a = AnchorOf(u);
    float p[3], head[3], hit[3];
    if (!a || !Pos(u, p) || !Pos(a, head)) return;
    float hand[3] = {p[0], p[1] + 130.f, p[2]};
    float d = Dist3(hand, head);
    if (d < 50.f || !WireLine(hand, head, hit) || Dist3(hit, head) < 30.f) return;
    float to[3];
    for (int i = 0; i < 3; i++) to[i] = hit[i] + (head[i] - hand[i]) / d * 3.f;
    bool ok = true;
    for (int i = 0; i < 3; i++) { __try { *(float*)(a + 0x30 + i * 4) = to[i]; } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; } }
    if (!ok) return;
    InterlockedIncrement(&g_rimFixes);
    Note("partner %s: its anchor flew past a rim (head %.0f %.0f %.0f): put on it at %.0f %.0f %.0f (LP1's wire test)",
         ClassName(u), head[0], head[1], head[2], to[0], to[1], to[2]);
}

void WatchPartners(double now) {
    const u8* me = (const u8*)Lp1MissionPlayer();
    int n = 0;
    for (u8* u = LineFirst(13); u && n < 32; n++) {
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        if (u != me) {
            Watch* w = nullptr;
            for (auto& x : g_watch) if (x.unit == u) { w = &x; break; }
            if (!w) for (auto& x : g_watch) if (!x.unit) { w = &x; x = Watch{u}; break; }
            if (w) {
                DWORD st = 0;
                Rd(u + 0xCC0, &st);
                PartnerWireRim(u, st);   // Squad8 2026-11-28
                float p[3] = {};
                Pos(u, p);
                bool wire = (st & 0xC00000) != 0;
                if (wire && !w->wire) {
                    w->wire = true; w->since = now; memcpy(w->from, p, sizeof(p)); w->maxY = p[1];
                    Note("partner %s fires the anchor at %.0f %.0f %.0f", ClassName(u), p[0], p[1], p[2]);
                } else if (wire) {
                    if (p[1] > w->maxY) w->maxY = p[1];
                } else if (w->wire) {
                    w->wire = false;
                    float up = p[1] - w->from[1];
                    if (up > 150.f) InterlockedIncrement(&g_partnerUps);
                    Note("partner %s off the wire after %.1f s at %.0f %.0f %.0f: %+.1f m (%s)", ClassName(u), now - w->since,
                         p[0], p[1], p[2], up / 100.f, up > 150.f ? "up" : "not up");
                }
            }
        }
        u = next;
    }
}

void OnLoad(const char* stage) {
    for (auto& w : g_watch) w = Watch{};
    bool ok = LoadSpots(stage ? stage : "");
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (ok) Log("lp1 grapple: %s: %zu grapple spots (lpc\\%s\\grapple\\grapple.txt)", stage, g_spots.size(), stage);
}
void OnFrame(const char*, double now, float) { WatchPartners(now); }
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_spots.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"grapple", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

std::string Lp1GrapplePrefix(const std::string& stage) {
    if (!g_nav || stage.empty()) return "";
    std::string rel = "lpc\\redirect_grapple_" + stage + ".txt";
    if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end())).c_str()) == INVALID_FILE_ATTRIBUTES)
        return "";
    Log("lp1 grapple: %s goes in front of the %s tables (nav mesh with LP2 anchor links)", rel.c_str(), stage.c_str());
    return rel;
}

int Lp1GrappleCount() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    return (int)g_spots.size();
}
bool Lp1GrappleGet(int i, Lp1GrappleSpot* out) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (i < 0 || i >= (int)g_spots.size()) return false;
    *out = g_spots[i];
    return true;
}
bool Lp1GrappleFind(const float from[3], const float goal[3], Lp1GrappleSpot* out) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (goal[1] - from[1] < 250.f) return false;
    float best = 1e30f;
    const Lp1GrappleSpot* pick = nullptr;
    for (auto& s : g_spots) {
        if (fabsf(s.foot[1] - from[1]) > 150.f) continue;     // its foot on our level
        if (fabsf(s.land[1] - goal[1]) > 250.f) continue;     // it lands on the goal's level
        float run = Dist3(from, s.foot), walk = Dist3(s.land, goal);
        if (run > 4000.f || walk > 3000.f) continue;
        float cost = run + walk + (float)s.height;
        if (cost < best) { best = cost; pick = &s; }
    }
    if (!pick) return false;
    *out = *pick;
    InterlockedIncrement(&g_finds);
    return true;
}

void Lp1GrappleInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_nav = GetPrivateProfileIntW(L"LP1Test", L"GrappleNav", 1, ini.c_str()) != 0;
    g_wireRim = GetPrivateProfileIntW(L"LP1Test", L"PartnerWireRim", 1, ini.c_str());   // Squad8 2026-11-28
    Lp1MissionAddHook(&kHook);
    if (GetPrivateProfileIntW(L"LP1Test", L"GrappleLog", 1, ini.c_str()))
        HookCode((void*)0x00FB6F80, (void*)hkAimLink, (void**)&oAimLink, "partner anchor-link aim 0x00FB6F80 (log only)");
    Log("lp1 grapple: nav-mesh anchor links %s ([LP1Test] GrappleNav)", g_nav ? "on" : "off");
}

Json Lp1GrappleJson() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json o = Json::Object();
    o["ok"] = true;
    o["nav"] = g_nav;
    o["stage"] = g_stage;
    o["aims"] = (int)g_aims;          // LP2's AI chose a link and aimed (FUN_00FB6F80 true)
    o["finds"] = (int)g_finds;        // squad routes through a spot
    o["partnerUps"] = (int)g_partnerUps;
    o["partnerRimFixes"] = (int)g_rimFixes;   // Squad8 2026-11-28
    Json arr = Json::Array();
    for (auto& s : g_spots) {
        Json r = Json::Object();
        r["n"] = s.n;
        auto v3 = [](const float* p) { Json a = Json::Array(); for (int k = 0; k < 3; k++) a.a.push_back(Json((double)(int)p[k])); return a; };
        r["foot"] = v3(s.foot); r["aim"] = v3(s.aim); r["land"] = v3(s.land);
        r["height"] = s.height;
        arr.a.push_back(r);
    }
    o["spots"] = arr;
    Json ev = Json::Array();
    for (auto& e : g_events) ev.a.push_back(Json(e));
    o["events"] = ev;
    return o;
}
