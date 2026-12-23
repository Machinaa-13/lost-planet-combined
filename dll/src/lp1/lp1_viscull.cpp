// LP1's 200 m draw rule for objects (Flicker2, 2026-11-24; WP-J, parity row s104-FL06).
//
// Eye's s104 review (#7 a_warehouse_in / a_door): in ours the warehouse's barrels, pipe bundles, hanging pipes and the
// green doors are there from the stage start; LP1's shots showed an empty hall. Not a group wake: Mirror's unit
// snapshots have all of them in LP1 from the start (group 0). Measured in game\LP1q: with the player at the stage start
// and LP1's free camera inside the hall they are not drawn; teleport the player into the hall and they are; walk
// away and they go again (bisected with the uOm8653 doors: hidden from ~200 m on).
//
// LP1's rule (LostPlanetDX10.exe): uCharacter::vfunc_37 0x007144C0 runs every frame for every character unit (uOm,
// uWp, uAk, uHm, uVs). It sets +0xD90 bit 0 ("not drawn") unless FUN_00709930 says the unit is within 20000 cm (3D,
// unit position +0x30) of the unit the local player controls (your character, or the VS you ride); units of team 1 and
// units carried by another (+0x18) follow their own rules. uCharacter's draw (0x007164A0) does nothing while bit 0 is
// set. Akrid of kind 3 use a larger range from their target (not needed here).
//
// Ours: LP1 objects (LP2 units of explicit type category 6 = Om, made from the LP1 ObjSet) and the LP1 props / doors
// lp1_doors.cpp places as uScr stand-ins are drawn (LP2 draw bit +4 0x800) only within that range of the unit the
// camera follows. Characters (Akrid, humans, VS) and weapons are left to LP2 for now (LP2's targeting tests the same
// draw bit). Ownership: we only clear 0x800 on units that are drawn, remember them, and give a unit up when something else
// sets its draw bit meanwhile (LP2's own classes keep their say); door stand-ins also
// stay hidden while lp1_doors wants them hidden (open / broken). Starts 2 s after a stage load (lp1_final.cpp hides
// s104's roof pieces at 1 s and owns them). [LP1Test] Lp1DrawRange=20000 (cm; 0 = off).
//
// LP2's occluder walls (Cine9 2026-12-22; Chris, d22x06: "the bridge in the cutscene has black"). LP1 stages borrow LP2's
// chapter 1-08, whose rOccluder (tool\Occluder\aArea_1_08_occ, 5 quads up to 1970 m long) stays loaded in sOccluder:
// everything behind one of those invisible walls was skipped although LP1's map has nothing there (the building under the
// arch and the third VS in d22x06). sOccluder::mUseOccluder (+0x20) is off while an LP1 stage is loaded and gets its old
// value back when it goes. [LP1Test] LP2Occluders=1 = keep LP2's.
#include "../lpc.h"
#include "mission.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

int Lp1DoorsUnits(void** units, bool* hidden, float* pos, int max);   // lp1_doors.cpp

namespace {

typedef unsigned char u8;
constexpr DWORD kOccluder = 0x018DE844;     // LP2 g_sOccluder; +0x20 mUseOccluder (bool)
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // LP2 sPlanetUnit (move lines at +0x20, 0x18 each, first unit +0xC)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrU(void* p, unsigned v) { __try { *(unsigned*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

float g_range = 20000.f;
std::string g_stage;
double g_loadAt = 0;
unsigned g_frames = 0;
std::map<u8*, unsigned> g_hid;   // units whose draw bit we cleared (value: the flags we left)
int g_hidTotal, g_shownTotal;

// Flicker2 2026-11-24 (lead / Hint: a 4th s223 data post): LP1 creates a group's units at its wake; LP2 makes every ObjSet
// record at the load. LP1's s223 ObjSet itself has two uOm7100 records at (13200, 72, -55138): group 60 (first run) and
// group 70 (the restart variant), never both; ours drew both. Characters of unwoken groups are dormant (LP2 hides them),
// objects were not: an object of a group > 0 that hasn't woken stays hidden (as if out of range) until
// the wake. Group 42 (s104's roof pieces) belongs to lp1_final.cpp. [LP1Test] Lp1ObjWakeGate=1.
constexpr DWORD kPlanetMain = 0x018D08AC;      // LP2 g_sMain (sPlanetMain); mEnemySetFlag[4] at +0x14680 = group woken
int g_wakeGate = 1;
bool GroupWoken(int g) {
    u8* pm = nullptr; unsigned w = 0;
    return Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + 0x14680 + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}
bool Asleep(u8* u) {
    if (!g_wakeGate) return false;
    u8 g = 0; if (!Rd(u + 0xCD1, &g)) return false;
    return g != 0 && g != 0xFF && g != 42 && g < 128 && !GroupWoken(g);
}
bool Alive(u8* u) { DWORD fl = 0; return Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }
bool IsObject(u8* u) { DWORD t = 0; return Rd(u + 0x1C, &t) && (t >> 24) == 0x06; }   // explicit type: category 6 = Om

// want: true = should be drawn by LP1's range rule
void Apply(u8* u, bool isNear, bool ownerHides) {
    DWORD fl = 0;
    if (!Rd(u + 4, &fl)) return;
    auto it = g_hid.find(u);
    if (it != g_hid.end()) {
        if (fl & 0x800) { g_hid.erase(it); return; }             // someone else drew it again: theirs now
        if (isNear && !ownerHides) { if (WrU(u + 4, fl | 0x800u)) g_shownTotal++; g_hid.erase(it); }
        return;
    }
    if (!isNear && (fl & 0x800) && !ownerHides) {
        unsigned w = fl & ~0x800u;
        if (WrU(u + 4, w)) { g_hid[u] = w; g_hidTotal++; }
    }
}

int g_keepOcc = 0;       // [LP1Test] LP2Occluders
bool g_occOff = false;   // we cleared mUseOccluder
void Occluders(bool lp1) {
    u8* o = nullptr; u8 v = 0;
    if (!Rd((void*)kOccluder, &o) || !o || !Rd(o + 0x20, &v)) return;
    if (lp1 && !g_keepOcc && v) {
        __try { o[0x20] = 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
        if (!g_occOff) Lp1MissionLog("viscull: LP2's occluder walls off (they belong to the borrowed LP2 level)");
        g_occOff = true;
    } else if (!lp1 && g_occOff) {
        __try { o[0x20] = 1; } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
        g_occOff = false;
    }
}

void OnLoad(const char* stage) {
    g_keepOcc = GetPrivateProfileIntW(L"LP1Test", L"LP2Occluders", 0, (g_gameDir + L"\\LPC.ini").c_str());
    Occluders(true);
    g_stage = stage ? stage : "";
    g_loadAt = 0;
    g_hid.clear();
    g_range = (float)GetPrivateProfileIntW(L"LP1Test", L"Lp1DrawRange", 20000, (g_gameDir + L"\\LPC.ini").c_str());
    g_wakeGate = GetPrivateProfileIntW(L"LP1Test", L"Lp1ObjWakeGate", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Flicker2 2026-11-24
}

void OnFrame(const char* stage, double now, float) {
    Occluders(true);   // the new area may have set it again
    if (g_range <= 0.f || g_stage != (stage ? stage : "")) return;
    if (!g_loadAt) g_loadAt = now;
    if (now - g_loadAt < 2.0 || (++g_frames & 3)) return;
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3];
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return;
    const float r2 = g_range * g_range;
    auto nearAt = [&](const float* q) { float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2]; return dx * dx + dy * dy + dz * dz < r2; };
    auto nearTo = [&](u8* u) {
        float q[3];
        if (!Rd(u + 0x30, &q[0]) || !Rd(u + 0x34, &q[1]) || !Rd(u + 0x38, &q[2])) return true;
        return nearAt(q);
    };
    int before = g_hidTotal, shownBefore = g_shownTotal;
    // forget units that went away
    for (auto it = g_hid.begin(); it != g_hid.end();) { if (!Alive(it->first)) it = g_hid.erase(it); else ++it; }
    // LP2 objects made from the LP1 ObjSet
    u8* su = nullptr;
    if (Rd((void*)kPlanetUnit, &su) && su)
        for (int line = 0; line < 48; line++) {
            u8* u = nullptr;
            Rd(su + 0x20 + line * 0x18 + 0xC, &u);
            for (int n = 0; u && n < 8192; n++) {
                if (line != 35 && Alive(u) && IsObject(u) && u != me)   // 35 = scenery uScr (doors below)
                    Apply(u, nearTo(u) && !Asleep(u), false);   // Flicker2 2026-11-24: an object of a group not woken yet: LP1 hasn't made it
                u8* next = nullptr;
                if (!Rd(u + 0xC, &next)) break;
                u = next;
            }
        }
    // LP1 props / doors (uScr stand-ins)
    void* du[64]; bool dh[64]; float dp[64 * 3];
    int nd = Lp1DoorsUnits(du, dh, dp, 64);   // baked in world space: the uScr sits at the origin, use the LP1 record position
    for (int i = 0; i < nd; i++) if (Alive((u8*)du[i])) Apply((u8*)du[i], nearAt(dp + i * 3), dh[i]);
    if (g_hidTotal != before || g_shownTotal != shownBefore)
        Lp1MissionLog("viscull: LP1 200 m draw rule: %d object(s) hidden, %d drawn again (player at %.0f %.0f %.0f; %zu hidden now)",
                      g_hidTotal - before, g_shownTotal - shownBefore, p[0], p[1], p[2], g_hid.size());
}

void OnUnload(const char*) { Occluders(false); g_hid.clear(); g_stage.clear(); }

const Lp1StageHook kHook = {"viscull: LP1 200 m object draw range", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

int Lp1ViscullHidden() { return (int)g_hid.size(); }   // door / scenario (via mission log)

void Lp1ViscullInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_range = (float)GetPrivateProfileIntW(L"LP1Test", L"Lp1DrawRange", 20000, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 viscull: LP1's object draw range %.0f cm from the player ([LP1Test] Lp1DrawRange; 0 = off)", g_range);
}
