// LP1 scripted entrances that LP2's ported unit code only half runs (Audit, 2026-11-06).
//
// s104, the warehouse skylight (Chris 2026-11-06 19:12: "Is there supposed to be scripting on this roof? An Akrid comes
// out from the top here"). LP1: zone s10 (the warehouse, same zone as radio 60) wakes group 42 = uAk00 variant 5 on the
// roof (-13821 -15140 -11610) + 4 uOm8601 roof pieces (userData[2] = 1). The Akrid's think script (variant 5,
// LP1 0x00C758E4 = LP2 0x01778500: ACT 0xF02, ACT 0x1002, ...) runs act 0x10 = the roof entrance, LP1 uAk00::state10
// 0x00734C90, LP2 FUN_00A03B00 (called from uAk00::vfunc_94):
//   step 0: SE EF_AK00_TOJO 0, mission [5] 0x10000000;           26 frames
//   step 1: SE 2, effect 0x5000112 (s10425 roof dust), shake;   20
//   step 2: effect s10425, shake;                               60
//   step 3: SE 4, effect s10425, bigger shake;                  20
//   step 4: effects 0x5000110 / 0x5000111 (s10415 / s10422 glass bursting), SE 6;   30
//   step 5: the Akrid is drawn, falls (motion 0xC); mission [5] 0x80000000 (cScr104: the roof turns into tenzyou_koware)
//           and 0x40000000 (the 4 uOm8601 pieces appear and drop);  23
//   step 6: SE 8; step 7: lands (shell, motion 0xE, BGM00005); step 9: SE 10.
// LP2 kept the steps, timers, shakes, motions and the flags but dropped every SE and effect call, and its flags go into
// LP2's own sPlanetMain words (+0x14638 + 4n), which our mission runtime (src\lp1\mission.cpp) doesn't read. So in our
// build the Akrid just dropped through an intact glass roof, silently.
// Fix:
//   1. LP2 mission word [5] rising edges of the bits LP1's unit code sets (s104: 0xF0000000) are copied into our flag
//      bank (mission [5] = KIND 13), so lp1_scenery.cpp's cScr104 rule swaps the roof and the checkpoint snapshot has it.
//   2. A hook on 0x00A03B00 sees the step changes and plays LP1's missing calls: the SE requests (lpc\voice\
//      EF_AK00_TOJO, lp1_audit.py) through Lp1AudioCue("se ...") and the three effect sets (lpc\fx\event\s104\*.efl)
//      at their LP1 world positions.
// [LP1Test] Entrances=1 (default; 0 = off), EntranceFx (default = [LP1Test] Effects, 1) for the effects only.
#include "../lpc.h"
#include "mission.h"
#include "lp1_voice.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../liveunit.h"   // Fix2 2026-12-02: the roof Akrid lists hold LiveUnits
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)
void Lp1FxDepthOffsetUnit(void* unit);   // lp1_fx.cpp (Crumble7 2026-12-02): LP1's sprite depth offset for our event units

extern "C" void* Lp1FxTwinSpawnAt(const char* set, void* around, const float* pos);   // lp1_fxtwin.cpp (Break4)
void Lp1FxWindUnit(void* unit);   // lp1_fx.cpp (Break4)

namespace {

using u8 = uint8_t;
using Entrance_t = void(__fastcall*)(u8* self);   // LP2 FUN_00A03B00 (ECX = the uAk00; plain RET)
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using Kill_t = void(__thiscall*)(void* unit);

constexpr uintptr_t kEntrance = 0x00A03B00;
constexpr uintptr_t kPlanetMain = 0x018D08AC;      // g_sMain: LP1 mission word [n] (LP2 copy) at +0x14638 + 4n
constexpr uintptr_t kGetResource = 0x0049FE10, kResMgr = 0x018D0CCC;
constexpr uintptr_t kEflGetDTI = 0x0067FA10, kTexGetDTI = 0x00544790, kEanGetDTI = 0x00756080;
constexpr uintptr_t kModGetDTI = 0x00545A60;   // rModel::getDTI (Puff 2026-11-24: s10422's glass shard models)
constexpr uintptr_t kSpawn = 0x008424A0, kEffectMgr = 0x018DE7F0;
constexpr int kEffectLine = 0x30;
constexpr int kOffStep = 0x1B, kOffTimer = 0xB80;  // LP2 unit: act step byte, the state's frame timer (param_1[0x2e0])

Entrance_t oEntrance;
int g_on = -1, g_fxOn = 1, g_hideRoof = 1;   // Crumble 2026-11-24: g_hideRoof ([LP1Test] RoofAkridHidden)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- unit side (any thread) -> game thread
struct Step { u8* unit; int from, to; float pos[3]; };
SRWLOCK g_qLock = SRWLOCK_INIT;
std::vector<Step> g_q;
volatile LONG g_calls, g_steps;

// Crumble 2026-11-24: the roof Akrid's draw mask while it is hidden (LP1: not drawn until step 5)
// Fix2 2026-12-02: LiveUnits, not raw pointers: these were cleared only in OnUnload, which runs ~2 s into the next stage,
// so crash_warploop's sweep found g_mask holding the freed s104 roof uAk00 at the stage change. A LiveUnit from another
// area instance never matches a new unit at the same address (the retry reuse Crumble7 guarded against) and counts as a
// free slot. Writes still go only through `self` (the live unit LP2 hands the hook).
struct SavedMask { LiveUnit unit; DWORD m[2]; };
SavedMask g_mask[4];
LiveUnit g_through[4];                // Crumble7 2026-12-02: roof Akrids past step 5 (drawn from then on)
SRWLOCK g_maskLock = SRWLOCK_INIT;    // hkEntrance (unit update) and OnFrame both use g_mask
void HideRoofAkrid(u8* self, bool hide) {
    AcquireSRWLockExclusive(&g_maskLock);
    SavedMask* e = nullptr;
    for (auto& x : g_mask) if (x.unit.is(self)) e = &x;
    if (hide) {
        DWORD m0 = 0, m1 = 0;
        // Crumble7: save only a real mask (a unit still setting up has 0: hiding it would give back 0 at step 5)
        if (!e && Rd(self + 0x158, &m0) && Rd(self + 0x15C, &m1) && (m0 | m1))
            for (auto& x : g_mask) if (!x.unit.sameArea()) { e = &x; e->unit.set(self); e->m[0] = m0; e->m[1] = m1; break; }
        if (e) { __try { *(DWORD*)(self + 0x158) = 0; *(DWORD*)(self + 0x15C) = 0; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    } else {
        if (e) {
            __try { *(DWORD*)(self + 0x158) = e->m[0]; *(DWORD*)(self + 0x15C) = e->m[1]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
            e->unit.clear();
        }
        bool known = false;
        for (auto& t : g_through) if (t.is(self)) known = true;
        if (!known) for (auto& t : g_through) if (!t.sameArea()) { t.set(self); break; }
    }
    ReleaseSRWLockExclusive(&g_maskLock);
}
bool RoofAkridThrough(u8* u) {
    AcquireSRWLockShared(&g_maskLock);
    bool r = false;
    for (auto& t : g_through) if (t.is(u)) r = true;
    ReleaseSRWLockShared(&g_maskLock);
    return r;
}
// Crumble7 2026-12-02 (crumble_s104_roof flake "not drawn on the glass before it breaks through"): the hook above runs
// only in state 10, so between the wake and LP2's switch to act 0x10 the Akrid was drawn on the glass (crumble6
// scen6_2: drawn 0.1 / 0.4 s after the wake). LP1 never draws it before step 5 (game\LP1o rec_roof: uAk00 from its
// first frame at 0.34 s flags 0x002, draw bit 0x800 only at 4.63 s = step 5). So from the frame it exists: every
// uAk00 variant 5 (type 0x03000005, the s104 roof Akrid) still on the roof and not yet through step 5 is hidden here.
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;
constexpr int kAkrLine = 23;   // the Akrid move line (door `units` line 23)
void HideRoofAkridsOnFrame() {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkrLine * 0x18 + 0xC, &u);
    for (int guard = 0; u && guard < 4096; guard++) {
        DWORD type = 0, f = 0;
        float y = 0;
        if (Rd(u + 0x1C, &type) && type == 0x03000005u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) &&
            Rd(u + 0x34, &y) && y > -15600.f && !RoofAkridThrough(u))
            HideRoofAkrid(u, true);
        if (!Rd(u + 0xC, &u)) break;
    }
}

// Map104 2026-12-02 (MissionDiff s104 step 14 / end, flag 13/2 early): after the landing LP1's roof Akrid stays in the
// warehouse for the whole tour in all 6 LP1 references (x -14034..-12982, z -12905..-11532, it never passes the doors);
// ours followed you out (s11 at -11609 -16763), roamed the slope and in one run fell out of the map at (-15276, -21348,
// -15714), which ran its dtor (13/2, the s104 -> s111 flag) 80 s early. Not its walk mask (LP1t: 0x8F400 all along,
// as LP1's Sepias that do pass the hall's 0x80080000 walls); LP1's way of keeping it in is not pinned (its think /
// waypoints). Here: a landed variant-5 uAk00 is held inside the hall's box (LP1 ataris104 rays: inner walls x -15252 ..
// -12634, z -13675 .. -9493, less 300 cm: every LP1 position seen is inside). [LP1Test] RoofAkridStay=1.
// Map223b 2026-12-04 (cause still open, box kept): measured in LP1t (work\scratch\map223b\lp1roof.py, same plan as ours:
// landed, you 15 s at the south door s1, then s11 and down the route, 150 s): LP1's roof Akrid walks toward you
// (mode 0 acts 1 / 2) and stops at (-13061, -12821), 14.3 m from its home (-13821, -17160, -11610) = its spawn x / z on
// the hall floor, then stays within ~15 m of home (mode 2 acts 0x12 / 7 / 0xD + idle: the idle loop of LP1's uAk00
// targeted think 0x00C76E18, "WHILE home within 1500 cm" = cond 0x60, 0x006C4B30). Its cCharParam = ours (view 6000,
// detection 3000, territory 12000), so LP1's territory rule (cond 0x4000000A: home < 60 m, else cmd 0x12 + act 0x73
// walk home; LP2's rewrite 0x01778220 dropped it) is not what holds it. Ours, box off: LP2's tables: wandered out north
// (z -6627) without a target; LP1's tables (Foes2's lp1_akai): stays like LP1 while it doesn't see you, chases you out
// the south door to (-9949, -17290) when it does, running LP2 act modes 1 / 3 (+0xB78 mode, +0xB79 act: (1, 2),
// (1, 0x10), (3, 1)) that LP1 never entered. Next: who requests them (watch uCharacter::vfunc_58_setActionRequest
// 0x009A9D70 on the split build; the single build hooks it).
int g_roofStay = 1;
long g_roofHeld;
constexpr float kHallX0 = -15252.f + 300.f, kHallX1 = -12634.f - 300.f, kHallZ0 = -13675.f + 300.f, kHallZ1 = -9493.f - 300.f;
void HoldRoofAkridsOnFrame() {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkrLine * 0x18 + 0xC, &u);
    for (int guard = 0; u && guard < 4096; guard++) {
        DWORD type = 0, f = 0;
        float p[3];
        if (Rd(u + 0x1C, &type) && type == 0x03000005u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) &&
            Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]) && p[1] < -16500.f && RoofAkridThrough(u)) {
            float x = p[0] < kHallX0 ? kHallX0 : p[0] > kHallX1 ? kHallX1 : p[0];
            float z = p[2] < kHallZ0 ? kHallZ0 : p[2] > kHallZ1 ? kHallZ1 : p[2];
            if (x != p[0] || z != p[2]) {
                __try { *(float*)(u + 0x30) = x; *(float*)(u + 0x38) = z; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                g_roofHeld++;
            }
        }
        if (!Rd(u + 0xC, &u)) break;
    }
}

// Roof104 2026-12-04 (Chris: "let the roof akrid wander"): the hold above is off by default now ([LP1Test]
// RoofAkridStay defaults to 0 in Lp1AuditInstall; 1 = the hall box again), so the roof Akrid roams freely.
// The safety net (always on, also with RoofAkridStay=0). Why it fell (work\scratch\roof104\
// column.py / grid.py / walls.py on lpc\s104\mission\ataris104.sbc): south-west of the hall the plateau ends at z ~-15300
// (x < -13000) over the sea (LP1's OceanWater at y -21000; no floor under it, only the overhang at -11760). The edge is
// closed only by LP1 0x80004000 walls (ours 0x40004000; (-17465,-15600) -> (-16468,-15590) -> (-15639,-15411) ->
// (-15198,-14676) -> (-15100,-14162), y -21752..-11924), a probe-only wall in LP1 that the Akrid's mask passes; the
// 2026-12-02 fall at (-15276, -21348, -15714) is just past it, in the sea. So: while a landed roof Akrid (uAk00 v5, below
// the roof) stands on the ground inside s104's walkable box, its position is kept; when it drops under the stage's
// lowest walkable floor (nav mesh / walk triangles: -18470), leaves the walkable box, or is airborne for 4 s, it is put
// back on the ground it stood on ~0.5-1 s earlier, its fall stopped. It never reaches the sea, so it never dies there
// and its dtor can't set 13/2 early. [LP1Test] RoofAkridNet=1 (default; 0 = off, for tests only). Each rescue is a
// mission log line (LPC.log, door events lp1_log): "audit: roof Akrid ... rescued to ...".
int g_roofNet = 1;
long g_roofRescues;
constexpr float kS104FloorY = -18800.f;   // below every walkable floor of s104 (lowest -18470) and above the sea (-21000)
constexpr float kS104X0 = -21695.f - 500.f, kS104X1 = 5632.f + 500.f;    // nav mesh x / z box + 5 m
constexpr float kS104Z0 = -30460.f - 500.f, kS104Z1 = 12178.f + 500.f;
constexpr float kRoofLanded = -16500.f;   // below the roof (-15140): it is down in the hall
constexpr double kAirMax = 4.0;            // a jump / knock-back is < 2 s; LP2's own fall insurance waits 10 s
constexpr int kJump = 0x17BC;              // uCharacterBase::mJump (cJump): Rno +4 (0/1 ground, 2 up, 3 down), mSpd +8,
                                           // mFallTimer +0x20, mFallContinueTimer +0x24, mKeepFallNoMoveTimer +0x28, mPosYOld +0x2C
struct RoofTrack {
    LiveUnit unit;
    float good[3], back[3], older[3];      // latest grounded position; the ones 0.5 / 1 s before it
    bool have = false, haveBack = false;
    double sampled = 0, airSince = -1;
};
RoofTrack g_track[4];
bool InS104(const float* p) {
    return p[1] >= kS104FloorY && p[0] >= kS104X0 && p[0] <= kS104X1 && p[2] >= kS104Z0 && p[2] <= kS104Z1;
}
void RoofNetOnFrame(double now) {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkrLine * 0x18 + 0xC, &u);
    for (int guard = 0; u && guard < 4096; guard++) {
        DWORD type = 0, f = 0;
        float p[3];
        if (Rd(u + 0x1C, &type) && type == 0x03000005u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) &&
            Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2])) {
            RoofTrack* t = nullptr;
            for (auto& x : g_track) if (x.unit.is(u)) t = &x;
            int rno = -1;
            Rd(u + kJump + 4, &rno);
            bool ground = rno == 0 || rno == 1;
            if (!t && ground && p[1] < kRoofLanded && InS104(p))   // landed: from now on it is watched
                for (auto& x : g_track) if (!x.unit.sameArea()) { x = RoofTrack(); x.unit.set(u); t = &x; break; }
            if (t) {
                if (ground) t->airSince = -1; else if (t->airSince < 0) t->airSince = now;
                bool air = t->airSince >= 0 && now - t->airSince > kAirMax;
                if (InS104(p) && !air) {
                    if (ground) {
                        memcpy(t->good, p, sizeof t->good);
                        if (!t->have || now - t->sampled >= 0.5) {   // a short history: the edge it walked off is not the spot to come back to
                            if (t->have) { memcpy(t->older, t->back, sizeof t->older); t->haveBack = true; }
                            memcpy(t->back, p, sizeof t->back);
                            if (!t->have) memcpy(t->older, p, sizeof t->older);
                            t->sampled = now;
                        }
                        t->have = true;
                    }
                } else if (t->have && g_roofNet) {
                    const float* to = t->haveBack ? t->older : t->good;
                    float np[3] = {to[0], to[1] + 30.f, to[2]};
                    __try {
                        *(float*)(u + 0x30) = np[0]; *(float*)(u + 0x34) = np[1]; *(float*)(u + 0x38) = np[2];
                        *(float*)(u + kJump + 0x08) = 0.f;    // mSpd: the fall stops
                        *(float*)(u + kJump + 0x20) = 0.f; *(float*)(u + kJump + 0x24) = 0.f; *(float*)(u + kJump + 0x28) = 0.f;
                        *(float*)(u + kJump + 0x2C) = np[1];  // mPosYOld
                    } __except (EXCEPTION_EXECUTE_HANDLER) {}
                    long n = InterlockedIncrement(&g_roofRescues);
                    const char* why = p[1] < kS104FloorY ? "under the stage floor" : !InS104(p) ? "outside the walkable box" : "in the air 4 s";
                    if (n <= 50 || n % 50 == 0)
                        Lp1MissionLog("audit: roof Akrid %p %s at %.0f %.0f %.0f: rescued to %.0f %.0f %.0f (rescue %ld; RoofAkridNet)",
                                      u, why, p[0], p[1], p[2], np[0], np[1], np[2], n);
                    memcpy(t->good, to, sizeof t->good);
                    memcpy(t->back, to, sizeof t->back);
                    t->sampled = now;
                    t->airSince = -1;
                }
            }
        }
        if (!Rd(u + 0xC, &u)) break;
    }
}

void __fastcall hkEntrance(u8* self) {
    if (g_on <= 0 || !Lp1BossStageUp()) { oEntrance(self); return; }
    u8 s0 = 0; float t0 = 0;
    Rd(self + kOffStep, &s0); Rd(self + kOffTimer, &t0);
    oEntrance(self);
    u8 s1 = 0; float t1 = 0;
    Rd(self + kOffStep, &s1); Rd(self + kOffTimer, &t1);
    // Crumble 2026-11-24 (s104-WC02): LP1 creates the roof Akrid hidden at its wake and draws it only at step 5, when it
    // breaks through (game\LP1o: draw bit off 0.34 -> 4.63 s); ours sat visible on the glass. Hidden until step 5.
    // LP2 sets the Draw bit (+4 0x800) again every frame, so the model's mesh-group draw mask (uModel +0x158 / +0x15C,
    // one bit per group; lp1_ak10.cpp) is emptied instead and given back at step 5.
    if (g_hideRoof) HideRoofAkrid(self, s1 < 5);
    InterlockedIncrement(&g_calls);
    int to = -1;
    if (s1 != s0) to = s1;
    else if (s0 == 9 && t0 > 0.f && t1 <= 0.f) to = 109;   // step 9's timer ran out (LP1: SE 10 + a small shake)
    if (to < 0) return;
    Step st{self, s0, to, {0, 0, 0}};
    const float* p = (const float*)(self + 0x30);
    Rd(p, &st.pos[0]); Rd(p + 1, &st.pos[1]); Rd(p + 2, &st.pos[2]);
    AcquireSRWLockExclusive(&g_qLock);
    if (g_q.size() < 64) g_q.push_back(st);
    ReleaseSRWLockExclusive(&g_qLock);
    InterlockedIncrement(&g_steps);
}

// ---------------------------------------------------------------- effects (lpc\fx\event\<stage>\fx.txt)
// Lumen9 2026-11-29 (s104-VI, Retour2 item 1: no snow under the broken skylight): LP1 keeps the uPlanetEffectEdit units
// that FUN_0067C1C0 makes at the entrance alive (s10415's elements loop forever, LP1 +0x84 = 0: its GPU flakes keep
// falling through the hole; real LP1 at z_roof_in: hiding the Edit units alone removes the snow column, core weather 0
// there). s10422 / s10425 have finite loops and end by themselves. fx.txt
// "set <efl> keep" = not killed after 12 s (lp1_audit.py EVENT_KEEP); [LP1Test] EntranceFxKeep=0 = the old 12 s rule.
// LP2 ends such a unit by itself after a while (seen: the column gone ~60 s after the entrance; lp1_fx respawns its own
// scenery sets the same way, "died" in fx status), so a kept set is spawned again (with LP1's 30-tick pre-warm) when its
// unit is gone.
struct Fx { std::string name, path; void* res = nullptr; bool keep = false; };
int g_keep = 1;
std::vector<Fx> g_fx;
struct Live {
    u8* unit; double until; unsigned exits = AreaExitCount();   // Crash 2026-11-28: its area instance
    void* res = nullptr;      // Lumen9 2026-11-29: kept set (respawned when its unit ends); nullptr = one-shot
    bool listCheck = false;   // the unit's effect list (+0xF0) read back as res at the spawn: also checked while alive
    double retry = 0; int respawns = 0;
};
std::vector<Live> g_live;
std::vector<void*> g_held;   // textures / anims the lists use (LP2 asks for them cache-only), kept while the stage is up

void* DtiFrom(uintptr_t getDti) {
    __try { const u8* p = (const u8*)getDti; return p[0] == 0xB8 ? *(void**)(p + 1) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool FileThere(const std::string& rel, const wchar_t* ext) {
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()) + ext;
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
void* LoadRes(uintptr_t getDti, const std::string& path) {
    const wchar_t* ext = getDti == kTexGetDTI ? L".tex" : getDti == kEanGetDTI ? L".ean" : getDti == kModGetDTI ? L".mod" : L".efl";   // Puff 2026-11-24: .mod
    if (!FileThere(path, ext)) { Log("lp1 audit: missing %s%ls (not loaded)", path.c_str(), ext); return nullptr; }
    void* dti = DtiFrom(getDti);
    void* mgr = nullptr;
    Rd((void*)kResMgr, &mgr);
    if (!dti || !mgr) return nullptr;
    Lp2LockSnap lp2snap129;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 1); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap129, "lp1_audit.cpp:129")) { return nullptr; }
}
u8* SpawnAtOrigin(void* efl, float prewarm = 0.f) {   // Lumen9 2026-11-29: + prewarm ticks (lp1_fx's Spawn loop arg)
    void* mgr = nullptr;
    Rd((void*)kEffectMgr, &mgr);
    if (!mgr || !efl) return nullptr;
    float p[4] = {0, 0, 0, 0}, r[4] = {0, 0, 0, 0};
    Lp2LockSnap lp2snap137;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, prewarm); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap137, "lp1_audit.cpp:137")) { return nullptr; }
}
bool UnitAlive(u8* unit) {
    if (!unit) return false;
    __try {
        u8* su = *(u8**)0x018D0CD0;
        if (!su) return false;
        for (u8* u = *(u8**)(su + 0x20 + kEffectLine * 0x18 + 0xC); u; u = *(u8**)(u + 0xC))
            if (u == unit) return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}
void Kill(u8* unit) {
    if (!UnitAlive(unit)) return;
    Lp2LockSnap lp2snap152;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)unit)[12])(unit); } __except (Lp2LockFault(GetExceptionCode(), lp2snap152, "lp1_audit.cpp:152")) {}
}

void LoadFx(const char* stage) {
    g_fx.clear();
    if (!g_fxOn) return;
    std::wstring w = g_gameDir + L"\\nativePC\\lpc\\fx\\event\\";
    std::string st(stage);
    w += std::wstring(st.begin(), st.end()) + L"\\fx.txt";
    FILE* f = _wfopen(w.c_str(), L"rb");
    if (!f) return;
    char line[512];
    int res = 0, ok = 0;
    while (fgets(line, sizeof line, f)) {
        char a[64] = {}, b[400] = {};
        if (sscanf_s(line, "res %63s %399s", a, (unsigned)sizeof a, b, (unsigned)sizeof b) == 2) {
            res++;
            void* r = LoadRes(!strcmp(a, "rTexture") ? kTexGetDTI : !strcmp(a, "rModel") ? kModGetDTI : kEanGetDTI, b);   // Puff 2026-11-24: + rModel
            if (r) { g_held.push_back(r); ok++; }
        } else if (sscanf_s(line, "set %399s", b, (unsigned)sizeof b) == 1) {
            Fx x; x.path = b;
            const char* s = strrchr(b, '\\');
            x.name = s ? s + 1 : b;
            x.keep = strstr(line + 4 + strlen(b), "keep") != nullptr;   // Lumen9 2026-11-29
            x.res = LoadRes(kEflGetDTI, x.path);
            g_fx.push_back(x);
        }
    }
    fclose(f);
    int sets = 0;
    for (auto& x : g_fx) if (x.res) sets++;
    Lp1MissionLog("audit: %s: %d / %zu LP1 event effect sets, %d / %d textures + anims loaded", stage, sets, g_fx.size(), ok, res);
}
int g_landFx = 1;                    // Break4 2026-12-10: [LP1Test] RoofLandFx (ak0018 at the roof Akrid's landing)
volatile LONG g_landFxMade = 0;
void PlayFx(const char* name, double now) {
    {   // Crumble7 2026-12-02: A/B test key, read at every event (edit LPC.ini while the game runs): sets not spawned
        wchar_t skip[256] = L"";
        GetPrivateProfileStringW(L"LP1Test", L"EntranceFxSkip", L"", skip, 256, (g_gameDir + L"\\LPC.ini").c_str());
        std::wstring w(name, name + strlen(name));
        if (skip[0] && wcsstr(skip, w.c_str())) { Lp1MissionLog("audit: LP1 effect %s skipped ([LP1Test] EntranceFxSkip, test)", name); return; }
        // EntranceFxSwap=<set>=<efl path without .efl>: spawn that file instead (no pre-warm, as the event does)
        char swap[256] = "";
        GetPrivateProfileStringA("LP1Test", "EntranceFxSwap", "", swap, 256, std::string(g_gameDir.begin(), g_gameDir.end()).append("\\LPC.ini").c_str());
        size_t nl = strlen(name);
        if (!strncmp(swap, name, nl) && swap[nl] == '=') {
            void* r = LoadRes(kEflGetDTI, swap + nl + 1);
            u8* u = r ? SpawnAtOrigin(r) : nullptr;
            if (u) { g_live.push_back(Live{u, now + 12.0}); Lp1FxDepthOffsetUnit(u); }
            Lp1MissionLog("audit: LP1 effect %s swapped for %s: %s ([LP1Test] EntranceFxSwap, test)", name, swap + nl + 1, u ? "spawned" : "FAILED");
            return;
        }
    }
    for (auto& x : g_fx) {
        if (x.name != name) continue;
        u8* u = x.res ? SpawnAtOrigin(x.res) : nullptr;
        if (u) Lp1FxDepthOffsetUnit(u);   // Crumble7 2026-12-02: LP1's depth offset (else s10422's puffs come 10 m forward: the haze)
        bool keep = x.keep && g_keep;   // Lumen9 2026-11-29: LP1's persistent sets stay until the stage unloads
        if (u) {
            Live l{u, keep ? 1e300 : now + 12.0};
            if (keep) { l.res = x.res; void* lst = nullptr; l.listCheck = Rd(u + 0xF0, &lst) && lst == x.res; }
            g_live.push_back(l);
        }
        Lp1MissionLog("audit: LP1 effect %s %s%s", name, u ? "spawned" : "FAILED", keep ? " (kept, as LP1)" : "");
        return;
    }
    Lp1MissionLog("audit: LP1 effect %s not converted / off", name);
}
// Lumen9 2026-11-29: a kept set's unit still ours (on the effect line and, when that read back at the spawn, still
// running our list: a freed slot can be reused by another effect)
bool KeptAlive(const Live& l) {
    if (!UnitAlive(l.unit)) return false;
    if (!l.listCheck) return true;
    void* lst = nullptr;
    return Rd(l.unit + 0xF0, &lst) && lst == l.res;
}
void KeepFrame(double now) {
    for (auto& l : g_live) {
        if (!l.res || l.exits != AreaExitCount() || now < l.retry || l.respawns >= 200 || KeptAlive(l)) continue;   // (cap: no runaway)
        l.retry = now + 0.5;   // at most twice a second
        u8* u = SpawnAtOrigin(l.res, 30.f);   // LP1's scenery pre-warm (ScrList mPara2 30 on s104)
        if (!u) continue;
        Lp1FxDepthOffsetUnit(u);   // Crumble7 2026-12-02
        l.unit = u;
        void* lst = nullptr;
        l.listCheck = Rd(u + 0xF0, &lst) && lst == l.res;
        if (++l.respawns <= 3 || l.respawns % 20 == 0)
            Lp1MissionLog("audit: kept LP1 effect ended by itself: spawned again (%d)", l.respawns);
    }
}
void Se(int req) {
    char c[64];
    _snprintf_s(c, _TRUNCATE, "se EF_AK00_TOJO %d", req);
    bool ok = Lp1AudioCue(c);
    Lp1MissionLog("audit: SE EF_AK00_TOJO request %d %s", req, ok ? "played" : "FAILED (voices off or bank missing)");
}

// ---------------------------------------------------------------- s111 (and every LP1 stage): uAk01 spawns
// Chris 2026-11-06 ("we're missing enemies in the hive"): LP1's Akrid generators uAk0D (s111: 11 in group 5, 2 in group
// 7; 9 of them hidden variant-1 generators on the cave ceiling that drop their first batch and remove themselves)
// spawn uAk01 (template LP2 0x017BC3E0, LP1 0x00CA65C0). LP2's cObjSetControl::spawnAk 0x00F82730 refuses uAk01
// (+0x19 == 3, +0x1A == 1) in area 1-08 when the local member slot is 0 or 2 (FUN_007E27E0) and FUN_007CE7D0 is
// false: LP2's own 1-08 rule. Our LP1 stages borrow 1-08, so no generator child was ever made: the v1 generators
// vanished at the wake and the nests stayed empty. Fix: while an LP1 stage is up the area test's JNZ (0x00F82795,
// 75 45) becomes JMP (EB 45), so the gate isn't applied; it goes back at the stage unload (LP2's real 1-08 keeps it).
// [LP1Test] LP1Uak01Spawns=1 (default; 0 = LP2's gate stays).
constexpr uintptr_t kUak01Gate = 0x00F82795;
int g_uak01 = 1;
bool g_gateOpen;
void SetUak01Gate(bool open) {
    if (!g_uak01 || open == g_gateOpen) return;
    u8* p = (u8*)kUak01Gate;
    u8 cur = 0;
    if (!Rd(p, &cur) || (cur != 0x75 && cur != 0xEB)) { Log("lp1 audit: uAk01 gate at %p is %02X, not JNZ/JMP: left alone", p, cur); g_uak01 = 0; return; }
    DWORD old = 0;
    if (!VirtualProtect(p, 1, PAGE_EXECUTE_READWRITE, &old)) return;
    *p = open ? 0xEB : 0x75;   // one byte: atomic for threads running past it
    VirtualProtect(p, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 1);
    g_gateOpen = open;
    Lp1MissionLog("audit: LP2's 1-08 uAk01 spawn gate (spawnAk 0x00F82795) %s", open ? "lifted for the LP1 stage (generators uAk0D make their uAk01)" : "back (LP2 area)");
}

// ---------------------------------------------------------------- LP2 word -> our flags
struct WordMirror { const char* stage; int kind; unsigned mask; const char* why; };
const WordMirror kMirrors[] = {
    // s104: uAk00 v5's roof entrance (LP2 0x00A03B00 = LP1 0x00734C90) sets [5] 0x10000000 / 0x80000000 / 0x40000000,
    // its dtor (LP1 0x00728F90) 0x20000000. cScr104 (roof swap) reads 0x80000000.
    {"s104", 13, 0xF0000000u, "LP2's uAk00 roof entrance (LP1 uAk00::state10 0x00734C90)"},
};
unsigned g_last[4];
bool g_haveLast[4];

unsigned* Lp2Word(int kind) {
    u8* sm = nullptr;
    Rd((void*)kPlanetMain, &sm);
    if (!sm || kind < 8 || kind >= 24) return nullptr;
    return (unsigned*)(sm + 0x14638 + 4 * (kind - 8));
}

void OnLoad(const char* stage) {
    SetUak01Gate(true);
    AcquireSRWLockExclusive(&g_maskLock);   // Crumble7 2026-12-02: a retry's new roof Akrid may reuse a past pointer
    for (auto& x : g_mask) x.unit.clear();
    for (auto& t : g_through) t.clear();
    ReleaseSRWLockExclusive(&g_maskLock);
    if (g_on <= 0) return;
    for (auto& l : g_live) if (l.exits == AreaExitCount()) Kill(l.unit);   // Crash 2026-11-28: after a stage change the slot may hold a new effect
    g_live.clear();
    g_held.clear();   // references from the old stage: the area unload freed them with the rest
    AcquireSRWLockExclusive(&g_qLock); g_q.clear(); ReleaseSRWLockExclusive(&g_qLock);
    for (int i = 0; i < (int)(sizeof kMirrors / sizeof kMirrors[0]); i++) {
        g_haveLast[i] = false;
        if (strcmp(kMirrors[i].stage, stage)) continue;
        // LP2 keeps its sPlanetMain words across area loads (seen: 0xF0000000 still set on a second s104 visit, so the
        // roof Akrid's bits never rose again and its roof pieces would drop at the load). At the load our bank is the
        // truth (reset at a mission start, carried by a jump, restored at a checkpoint): the mirrored bits of LP2's
        // word are set from it, then rising edges are copied back.
        unsigned v = 0, ours = Lp1MissionWord(kMirrors[i].kind) & kMirrors[i].mask;
        if (unsigned* w = Lp2Word(kMirrors[i].kind)) if (Rd(w, &v)) {
            unsigned nv = (v & ~kMirrors[i].mask) | ours;
            if (nv != v) { __try { *w = nv; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
            g_last[i] = nv; g_haveLast[i] = true;
        }
        Lp1MissionLog("audit: %s: LP2 mission word kind %d = 0x%08X at load, bits 0x%08X set to ours (0x%08X); they are copied into ours when they come on",
                      stage, kMirrors[i].kind, v, kMirrors[i].mask, ours);
    }
    if (!strcmp(stage, "s104")) LoadFx(stage); else g_fx.clear();
}

void OnFrame(const char* stage, double now, float) {
    SetUak01Gate(true);
    if (!strcmp(stage, "s104")) RoofNetOnFrame(now);   // Roof104 2026-12-04: always on (also with Entrances=0)
    if (g_on <= 0) return;
    if (g_hideRoof && !strcmp(stage, "s104")) HideRoofAkridsOnFrame();   // Crumble7 2026-12-02
    if (g_roofStay && !strcmp(stage, "s104")) HoldRoofAkridsOnFrame();   // Map104 2026-12-02
    // 1. LP2 word rising edges -> our flags
    for (int i = 0; i < (int)(sizeof kMirrors / sizeof kMirrors[0]); i++) {
        const WordMirror& m = kMirrors[i];
        if (strcmp(m.stage, stage)) continue;
        unsigned v = 0;
        unsigned* w = Lp2Word(m.kind);
        if (!w || !Rd(w, &v)) continue;
        if (!g_haveLast[i]) { g_last[i] = v; g_haveLast[i] = true; continue; }
        unsigned rise = v & ~g_last[i] & m.mask;
        g_last[i] = v;
        for (int no = 0; no < 32 && rise; no++) {
            unsigned bit = 0x80000000u >> no;
            if (!(rise & bit)) continue;
            rise &= ~bit;
            if (!Lp1MissionTest(m.kind, no)) Lp1MissionFlag(m.kind, no, 1, m.why);
        }
    }
    // 2. the entrance's missing SE / effects
    std::vector<Step> q;
    AcquireSRWLockExclusive(&g_qLock); q.swap(g_q); ReleaseSRWLockExclusive(&g_qLock);
    for (const Step& s : q) {
        Lp1MissionLog("audit: uAk00 %p roof entrance step %d -> %d at %.0f %.0f %.0f", s.unit, s.from, s.to, s.pos[0], s.pos[1], s.pos[2]);
        switch (s.to) {
        case 1: Se(0); break;                                         // LP1 step 0
        case 2: Se(2); PlayFx("s10425", now); break;                  // step 1: first thump
        case 3: PlayFx("s10425", now); break;                         // step 2
        case 4: Se(4); PlayFx("s10425", now); break;                  // step 3
        case 5: PlayFx("s10415", now); PlayFx("s10422", now); Se(6); break;   // step 4: the glass bursts
        case 7: Se(8); break;                                         // step 6: the fall
        case 8:                                                       // step 7: the Akrid lands
            Lp1MusicLayer(5, s.unit);                                 // Sound 2026-11-24: playBgm(2, 5) (WP-H)
            // Break4 2026-12-10: LP1 0x00734C90 step 7 spawns vfunc_467 = 0x4000042 ak0018 (the landing burst: snow /
            // dust puffs + dark grit) at the unit with the ground material (every ak0018 instance is material -1)
            if (g_fxOn > 0 && g_landFx) {
                void* fx = Lp1FxTwinSpawnAt("ak0018", s.unit, s.pos);
                Lp1MissionLog("audit: roof Akrid landing ak0018 %s at %.0f %.0f %.0f", fx ? "spawned" : "NOT spawned", s.pos[0], s.pos[1], s.pos[2]);
                if (fx) InterlockedIncrement(&g_landFxMade);
            }
            break;
        case 109: Se(10); break;                                      // step 9's timer
        default: break;
        }
    }
    // 3. our effect units end after 12 s (LP1's one-shot sets; a looping element would otherwise stay); kept sets
    //    (LP1's persistent ones, "keep") are spawned again when LP2 ends their unit (Lumen9 2026-11-29)
    KeepFrame(now);
    for (size_t i = 0; i < g_live.size();) {
        if (now >= g_live[i].until) { if (g_live[i].exits == AreaExitCount()) Kill(g_live[i].unit); g_live.erase(g_live.begin() + i); }
        else {   // Break4 2026-12-22: LP1's zone wind, not the borrowed area's (lp1_fx.cpp Lp1FxWindUnit)
            if (g_live[i].exits == AreaExitCount() && UnitAlive(g_live[i].unit)) Lp1FxWindUnit(g_live[i].unit);
            i++;
        }
    }
}

void OnUnload(const char*) {
    AcquireSRWLockExclusive(&g_maskLock);
    for (auto& x : g_mask) x.unit.clear();   // Crumble 2026-11-24
    for (auto& t : g_through) t.clear();     // Crumble7 2026-12-02
    ReleaseSRWLockExclusive(&g_maskLock);
    SetUak01Gate(false);
    for (auto& l : g_live) if (l.exits == AreaExitCount()) Kill(l.unit);   // Crash 2026-11-28: after a stage change the slot may hold a new effect
    g_live.clear();
    g_fx.clear();
    g_held.clear();
}

const Lp1StageHook kHook = {"audit: LP1 entrances (s104 roof Akrid), uAk01 spawns", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1AuditInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Entrances", 1, ini.c_str());
    int fx = GetPrivateProfileIntW(L"LP1Test", L"Effects", 1, ini.c_str());
    g_fxOn = GetPrivateProfileIntW(L"LP1Test", L"EntranceFx", fx, ini.c_str());
    g_hideRoof = GetPrivateProfileIntW(L"LP1Test", L"RoofAkridHidden", 1, ini.c_str());   // Crumble 2026-11-24
    g_roofStay = GetPrivateProfileIntW(L"LP1Test", L"RoofAkridStay", 0, ini.c_str());   // Map104 2026-12-02; Roof104 2026-12-04: default 0
    g_roofNet = GetPrivateProfileIntW(L"LP1Test", L"RoofAkridNet", 1, ini.c_str());     // Roof104 2026-12-04
    g_uak01 = GetPrivateProfileIntW(L"LP1Test", L"LP1Uak01Spawns", 1, ini.c_str());
    g_keep = GetPrivateProfileIntW(L"LP1Test", L"EntranceFxKeep", 1, ini.c_str());   // Lumen9 2026-11-29
    g_landFx = GetPrivateProfileIntW(L"LP1Test", L"RoofLandFx", 1, ini.c_str());     // Break4 2026-12-10
    if (g_on > 0) HookCode((void*)kEntrance, (void*)hkEntrance, (void**)&oEntrance, "uAk00 roof entrance 0x00A03B00 (LP1 s104, Audit)");
    if (g_on > 0 || g_uak01 || g_roofNet) Lp1MissionAddHook(&kHook);
    Log("lp1 audit: [LP1Test] Entrances=%d, EntranceFx=%d, EntranceFxKeep=%d, LP1Uak01Spawns=%d, RoofAkridStay=%d, RoofAkridNet=%d",
        g_on, g_fxOn, g_keep, g_uak01, g_roofStay, g_roofNet);
}
