// LP1 s223 (Mission 0, the prologue): cScr223's update and the stand-ins for LP1-only units (Script, 2026-11-02).
// Notes: notes\lp1-missions.md "Mission scripting (Script, 2026-11-02)". API: lp1_events.h. Switch: [LP1Test] S223=1.
//
// cScr223 update 0x009C6190 (LP1), in our flag terms ([5] = KIND 13, [6] = KIND 14, [3] = KIND 11, global[0] = KIND 0;
// bit = 0x80000000 >> NO). Timers from the load 0x009C5FD0: +0x14C = 150, +0x150 = 300, +0x154 = 90 (1/30 s units).
//   1. 13/16 clear and 13/20 set: while your character's LP1 unit flag +0xD90 bit 29 is set (an action state; set by
//      LP1 0x00824330 / 0x00826E50 / 0x00834040 / 0x008408E0), set global 0/7, then after 150 set 0/8 and clear 0/7;
//      bit clear -> clear both. 13/16 set and 13/15 clear -> clear both. (global 0/7, 0/8 = tutorial hint bits.)
//      Our stand-in for the bit: door "mission tut act 1" (no LP2 equivalent known). Door "mission tut look 1" stands
//      in for turning the camera in test 3 below.
//   2. 14/16 set when 13/1 is set, or when 14/10..15 are all set (each squad member sets its own one, NPC script
//      0x00C73080, after 14/1).
//   3. 13/17 set, 13/18 and 13/22 clear: set 13/18 when (camera target - camera position).z < 0 (LP1 tests the z
//      component of the normalised view vector, 0x009C6382..0x009C63EF; earlier notes called it "look down").
//   4. 13/6 set, 13/21 clear: after 90 set 13/21.   5. 13/19 set, 11/5 clear: after 300 set 11/5.
//   6. Once, on 13/16: start the scheduler tool\mission00\s223scr00 (not ported: logged) and hide scenery slot 4
//      (LP1 clears flag 0x800 of DAT_00CD3A64 slot 4 = s223-04; 0x800 = Draw, as src\lp1_scenery.cpp).
// Stand-ins (units LP2 doesn't run):
//   * 13/15 = "you shot the Akrid": LP1's cThinkEmAk09 / Ak89 slot 15 (0x006E5C20) sets it in mission 0 whenever the
//     Akrid reacts to damage. We watch group 20's unit (s223's uAk09): its life drops or it dies -> 13/15.
//   * 13/13 = uAk10's scripted attack done: LP1's cThinkEmAk10 command 0xE (0x006E83B0). uAk10 is LP1-only (skipped
//     by lp1_osf.py), so [LP1Test] S223Ak10Seconds (default 8) after its group 10 wakes (13/1, 13/10 clear) we set it.
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "mission.h"
#include "lp1_events.h"
#include "lp1_s223_extra.h"   // Script3 2026-11-03: Lp1PlayerOnWire (the real input for the hint bits)
#include "lp1_ak10.h"         // Ak10 2026-11-03: the real uAk10 sets 13/13 itself (Lp1Ak10Active)
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
using GetLife_t = float(__thiscall*)(u8*);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;   // LP2 uCharacterBase mLife getter

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeLife(u8* u, float* out) { __try { *out = GetLife(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

std::recursive_mutex g_lock;
bool g_on = true;
float g_ak10Seconds = 8.f;
// cScr223 state (load 0x009C5FD0)
float g_t14c, g_t150, g_t154;
bool g_once158;
// stand-ins
bool g_actInput;               // LP1 unit +0xD90 bit 29 (door "mission tut act")
bool g_wireSeen;               // Script3 2026-11-03: last Lp1PlayerOnWire() (for the log)
bool g_lookInput;              // door "mission tut look 1": you turned the camera to -Z (the view test passes)
float g_akLife0 = -1.f;        // group 20 Akrid: life when first seen
float g_akLifeLast = -1.f;     // Squad3 2026-11-24: its last life (first-hit log)
bool g_akHitRule = false;      // Squad3 2026-11-24: [LP1Test] S223AkridHitFlag (13/15 on the first hit instead of the death)
bool g_akSeen;
double g_ak10Since;
std::string g_last = "not loaded";

bool T(int kind, int no) { return Lp1MissionTest(kind, no); }
void S(int kind, int no, const char* who) { if (!T(kind, no)) Lp1MissionFlag(kind, no, 1, who); }
void C(int kind, int no, const char* who) { if (T(kind, no)) Lp1MissionFlag(kind, no, 0, who); }

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

// camera view vector z (target - position, normalised); false when there is no gameplay camera
bool ViewZ(float* z) {
    u8* cc = (u8*)rb::CameraIfFresh();
    u8* cam = nullptr;
    float p[3], t[3];
    if (!cc || !Rd(cc + 0x50, &cam) || !cam) return false;
    for (int i = 0; i < 3; i++) if (!Rd(cam + 0x40 + 4 * i, &p[i]) || !Rd(cam + 0x60 + 4 * i, &t[i])) return false;
    float d[3] = {t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    *z = len >= 0.001f ? d[2] / len : d[2];
    return true;
}

// uScr units (sPlanetUnit move line 35) drawing `model`: Draw flag 0x800 (src\lp1_scenery.cpp)
int SetDraw(const char* model, bool draw) {
    int n = 0;
    __try {
        u8* su = *(u8**)kPlanetUnit;
        for (u8* u = su ? *(u8**)(su + 0x20 + 35 * 0x18 + 0xC) : nullptr; u; u = *(u8**)(u + 0xC)) {
            u8* m = *(u8**)(u + 0xE0);
            if (!m || _stricmp((const char*)(m + 4), model)) continue;
            unsigned& fl = *(unsigned*)(u + 4);
            unsigned want = draw ? (fl | 0x800u) : (fl & ~0x800u);
            if (want != fl) { fl = want; n++; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// live units of an ObjSet group: count, lowest life
int GroupUnits(int group, float* minLife) {
    int n = 0;
    *minLife = 1e30f;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return 0;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int k = 0; u && k < 8192; k++) {
            DWORD fl = 0;
            u8 g = 0xFF;
            u8 cat = 0;   // Squad3 2026-11-24: Akrid only (category 3): group 20 also holds units whose life reads 0 at the
                          // wake, which set 13/15 2 s after the wake with nobody shooting (LP2w 2026-11-24 16:47)
            if (Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2) && Rd(u + 0xCD1, &g) && g == group && Rd(u + 0x1F, &cat) && cat == 3) {
                float life = 0;
                if (SafeLife(u, &life)) { n++; if (life < *minLife) *minLife = life; }
            }
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
    return n;
}

void OnLoad(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_t14c = 150.f; g_t150 = 300.f; g_t154 = 90.f; g_once158 = false;   // cScr223 load 0x009C5FD0
    g_akLife0 = -1.f; g_akSeen = false; g_ak10Since = 0; g_akLifeLast = 1e30f;
    g_last = "loaded";
    Lp1MissionLog("s223: cScr223 port on (timers 150 / 300 / 90; door 'mission tut act 1' = LP1 unit bit 29)");
}

void OnFrame(const char*, double now, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on) return;
    float d30 = dt * 30.f;
    const char* who = "s223 cScr223";
    // 1. hint bits (global 0/7, 0/8)
    // Script3 2026-11-03: LP1 unit +0xD90 bit 29 = "hanging on the anchor wire" (set by the hang acts 0x00824330 /
    // 0x00834040 ...); LP2 keeps the same bit in uHuman +0xD7C (with mStatus 0x800000). The door input still adds to it.
    bool onWire = Lp1PlayerOnWire();
    if (onWire != g_wireSeen) { g_wireSeen = onWire; Lp1MissionLog("s223: you are %s the anchor wire (LP2 +0xD7C bit 29)", onWire ? "on" : "off"); }
    bool act = g_actInput || onWire;
    if (!T(13, 16)) {
        if (T(13, 20)) {
            if (!act) { C(0, 8, who); C(0, 7, who); }
            else if (!T(0, 8)) {
                if (!T(0, 7)) { S(0, 7, who); g_t14c = 150.f; }
                else if (g_t14c <= 0.f) { S(0, 8, who); C(0, 7, who); }
                else g_t14c -= d30;
            }
        }
    } else if (!T(13, 15)) { C(0, 8, who); C(0, 7, who); }
    // 2. 14/16: all squad steps done (or 13/1)
    if (!T(14, 16)) {
        bool all = true;
        for (int no = 10; no <= 15; no++) if (!T(14, no)) all = false;
        if (T(13, 1) || all) S(14, 16, who);
    }
    // 3. the view test
    if (!T(13, 18) && !T(13, 22) && T(13, 17)) {
        float z;
        bool have = ViewZ(&z);
        if ((have && z < 0.f) || g_lookInput) {
            Lp1MissionLog("s223: camera faces -Z (view z %.2f%s): 13/18", have ? z : 0.f, g_lookInput ? ", door 'tut look'" : "");
            S(13, 18, who);
            g_lookInput = false;
        }
    }
    // 4. / 5. timers
    if (T(13, 6) && !T(13, 21)) { if (g_t154 > 0.f) g_t154 -= d30; else S(13, 21, who); }
    if (T(13, 19) && !T(11, 5)) { if (g_t150 > 0.f) g_t150 -= d30; else S(11, 5, who); }
    // 6. once on 13/16
    if (!g_once158 && T(13, 16)) {
        g_once158 = true;
        int n = SetDraw("lpc\\scr\\stage2\\s223\\s223-04", false);
        // Script3 2026-11-03: s223scr00 holds two "Mirror" render-to-texture cameras (scr\stage2\s223\mirror512c_AM,
        // mirror512s224a_AM; rendering, Lumen2's side), no flags or units: nothing for the script to run.
        Lp1MissionLog("s223: 13/16: scheduler tool\\mission00\\s223scr00 start (2 Mirror RTT cameras: rendering, not ported); scenery slot 4 s223-04 hidden (%d unit%s)", n, n == 1 ? "" : "s");
    }
    // stand-in: 13/15 when the tutorial Akrid (group 20) is hit
    if (!T(13, 15) && T(13, 16)) {
        float life;
        int n = GroupUnits(20, &life);
        if (n) {
            if (!g_akSeen) { g_akSeen = true; g_akLife0 = life; Lp1MissionLog("s223: tutorial Akrid (group 20) up, life %.0f", life); }
            // Squad3 2026-11-24: LP1 sets 13/15 when it dies (real LP1 game\LP1i: life 7500 -> 409 under the squad's fire with
            // 13/15 clear, then 13/15 in the frame of its death; Mirror's and Gait's runs the same). [LP1Test] S223AkridHitFlag=1 =
            // the old rule (first hit)
            else if (life <= 0.f || (g_akHitRule && life < g_akLife0)) { Lp1MissionLog("s223: tutorial Akrid %s (life %.0f -> %.0f): 13/15 (LP1 cThinkEmAk09 0x006E5C20)", life <= 0.f ? "down" : "hit", g_akLife0, life); S(13, 15, "s223 Akrid hit"); }
            else if (life < g_akLifeLast) { if (g_akLifeLast >= g_akLife0) Lp1MissionLog("s223: tutorial Akrid first hit (life %.0f -> %.0f)", g_akLife0, life); }
            g_akLifeLast = life;
        } else if (g_akSeen) { Lp1MissionLog("s223: tutorial Akrid gone: 13/15"); S(13, 15, "s223 Akrid down"); }
    }
    // stand-in: 13/13 after uAk10's attack (LP1-only class)
    if (T(13, 1) && !T(13, 10) && !T(13, 13) && !Lp1Ak10Active()) {   // Ak10 2026-11-03: stand-in only without the real uAk10
        if (!g_ak10Since) { g_ak10Since = now; Lp1MissionLog("s223: uAk10 (group 10, LP1-only) would attack now: 13/13 in %.0f s (stand-in)", g_ak10Seconds); }
        else if (now - g_ak10Since >= g_ak10Seconds) S(13, 13, "s223 uAk10 stand-in (LP1 cThinkEmAk10 cmd 0xE)");
    }
    char b[200];
    _snprintf_s(b, _TRUNCATE, "act %d, timers 14c %.0f 150 %.0f 154 %.0f, once %d, akrid %s life0 %.0f, ak10 %s",
                g_actInput, g_t14c, g_t150, g_t154, g_once158, g_akSeen ? "seen" : "-", g_akLife0, g_ak10Since ? "counting" : "-");
    g_last = b;
}

void OnUnload(const char*) {}

const Lp1StageHook kHook = {"s223 tutorial (cScr223)", "s223", OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1S223Install() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"S223", 1, ini.c_str()) != 0;
    g_akHitRule = GetPrivateProfileIntW(L"LP1Test", L"S223AkridHitFlag", 0, ini.c_str()) != 0;   // Squad3 2026-11-24
    wchar_t w[32] = {};
    GetPrivateProfileStringW(L"LP1Test", L"S223Ak10Seconds", L"8", w, 32, ini.c_str());
    g_ak10Seconds = (float)_wtof(w);
    Lp1MissionAddHook(&kHook);
    Log("lp1 s223: cScr223 hook %s ([LP1Test] S223; uAk10 stand-in %.0f s)", g_on ? "on" : "off", g_ak10Seconds);
}

bool Lp1S223Input(const std::string& name, int value, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (name == "act") { g_actInput = value != 0; Lp1MissionLog("s223: tutorial input act = %d (LP1 unit +0xD90 bit 29)", value); return true; }
    if (name == "look") { g_lookInput = value != 0; Lp1MissionLog("s223: tutorial input look = %d (view test: camera to -Z)", value); return true; }
    if (name == "camreset") {   // Script3 2026-11-03: test of event op 0x1E (camera behind you)
        float z0 = 0, z1 = 0;
        bool h0 = ViewZ(&z0), ok = Lp1ExtraCameraBehind(), h1 = ViewZ(&z1);
        Lp1MissionLog("s223: camera reset behind you (op 0x1E test): %s; view z %.2f -> %.2f (same frame; the camera moves on its update)", ok ? "done" : "no camera", h0 ? z0 : 0.f, h1 ? z1 : 0.f);
        return ok;
    }
    if (name == "viewz") {      // Script3 2026-11-03: log the view test's value
        float z = 0;
        bool h = ViewZ(&z);
        Lp1MissionLog("s223: view z %s %.3f (13/18 when < 0 while 13/17 set, 13/18 / 13/22 clear)", h ? "=" : "(no camera)", z);
        return h;
    }
    *why = "inputs: act (LP1 unit +0xD90 bit 29, cScr223 hint bits), look (the view test: camera to -Z)";
    return false;
}

std::string Lp1S223Status() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_last; }
