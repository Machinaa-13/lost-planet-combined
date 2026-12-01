// Pace 2026-11-25: VS walk speed on LP1 stages (parity m01-PF21 / m01-PF11). Notes: notes\engine\units-and-characters.md
// "VS walk speed on LP1 stages, wire pull timing (Pace)".
//
// Real LP1 (game\LP1t, s104's uVs05, W held from a standstill): act 0x0200, 159 cm at 0.5 s, 478 at 1 s, 1121 at 2 s,
// then a steady ~635 cm/s. LP1's VS walk step (uVitalSuit vfunc_332 0x007BD020) plays the forward / back motions 0x14 /
// 0x15 (and 0x16 / 0x17 sideways) at mBaseMotSpd; vs05's 0x14 moves 808.9 cm in 38 frames = 639 cm/s.
// Ours walked ~300 cm/s (478 cm at 2 s). LP2's walk step (uVitalSuit::vfunc_336 0x00B196E0, mode 0 step 2) plays the
// SAME motions 0x14 / 0x15 (getters at vtable +0x7F8 / +0x7FC) from the same vs05 motion data, but it starts with two
// special cases for LP2's own scenes: in area 6-01 the uVs00 family (VS types 0 / 0x25 / 0x50 / 0x75 / 0x95 / 0xA5) and
// in area 1-08 (LP2's prologue) the uVs05 family (types 5 / 0x22 / 0x55 / 0x72 / 0x92 / 0xA2: uVsA2 is 1-08's own VS)
// use the slow step-1 walk instead (vfunc_335 0x00B290A0: motions 0x10 / 0x12, and in 1-08 the root motion scaled by
// uVitalSuit mNullTransScaleRatio108 +0x25D0). LP1 stages run inside the borrowed area aArea_1_08 (episode 1, area 8),
// so every LP1 uVs05 got LP2's prologue walk.
// Here, only while an LP1 stage is loaded ([LP1Test] VsMoveLp1=1): the two "area == 0x108" compares (step 2 at
// 0x00B19742 `mov ecx, 0x108`, step 1 at 0x00B29928 `mov eax, 0x108`) compare against 0xFFFF instead (no such area),
// so the walk is LP2's normal one, which is LP1's. Restored when the LP1 stage goes away: LP2's own 1-08 keeps its
// prologue walk, every other LP2 chapter never had the special case.
//
// VsMove2 2026-11-26 (Chris: "for the VS, if LP2 movement is better keep it, and camera"): every LP1 VS rule here
// follows the host rule [Rules] VsMovement (Movement = the MOVEMENT preset, the default; or Hybrid / LP2 / LP1):
//   rule                        LP1   LP2   Hybrid (the lead's picks)
//   turn cap 256 (VsTurnLp1)    LP1   LP2   LP1 (LP2's 127 deg/s leaves the body behind the mouse)
//   stick curve (VsStickLp1)    LP1   LP2   LP1
//   walk start (VsStartLp1)     LP1   LP2   LP2 (snappier)
//   uVs04 stop (VsStopLp1)      LP1   LP2   LP1 (no 1-2 m slide)
//   jump-from-walk (VsCarryLp1) LP1   LP2   LP2 (keeps the momentum)
//   door boxes (VsDoorLp1)      LP1   LP2   LP1 (LP1's door collision holds a VS as an upright cylinder: s111 east dip)
//   landing (VsLandLp1)         LP1   LP2   LP1 (faster)
//   capsule (VsShapeLp1)        LP1   LP2   LP1 (LP1's maps were built for it)
//   walk speed (VsMoveLp1)      on in all three: LP2's walk is LP1's; only the borrowed area 1-08's prologue walk goes
//   VS camera                   LP2's in all three (the personal [Camera] Lp1CameraStyle is the LP1 one)
// An [LP1Test] / [Feel] key present in LPC.ini still wins (dev override). Read at every stage load and once a second.
#include "../lpc.h"
#include "mission.h"
#include "lp1_teng.h"      // HostRule
#include "../feel/feel.h"  // feel::g_set.vsStickLp1 (mouse.cpp reads it)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
typedef unsigned char u8;

struct Site {
    u8* at;            // the imm32 of the mov
    const char* what;
    bool patched;
};
Site g_sites[] = {
    {(u8*)0x00B19743, "uVitalSuit::vfunc_336 (walk step 2) area 1-08 check", false},
    {(u8*)0x00B29929, "uVitalSuit::vfunc_335 (walk step 1) area 1-08 root-motion scale", false},
};
constexpr unsigned kArea108 = 0x108, kNoArea = 0xFFFF;
int g_on = 1;
bool g_checked = false, g_ok = false;

bool Imm(u8* at, unsigned* out) {
    __try { *out = *(unsigned*)at; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetImm(u8* at, unsigned v) {
    DWORD old = 0;
    if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(unsigned*)at = v;
    VirtualProtect(at, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    return true;
}
bool Check() {   // the exe's bytes are what we expect (b9 / b8 08 01 00 00 66 3b c1 / c8)
    if (g_checked) return g_ok;
    g_checked = true;
    g_ok = true;
    for (auto& s : g_sites) {
        unsigned v = 0;
        u8 op = 0;
        __try { op = s.at[-1]; } __except (EXCEPTION_EXECUTE_HANDLER) { op = 0; }
        if (!Imm(s.at, &v) || v != kArea108 || (op != 0xB8 && op != 0xB9)) {
            Log("lp1 vs move: %s at %p is not 'mov r32, 0x108' (op %02X imm %08X): left alone", s.what, s.at, op, v);
            g_ok = false;
        }
    }
    return g_ok;
}
// VsMove 2026-11-26 (parity m01-PF11): LP2's uVs04 has its own walk-motion picker (vtable slot 598, uVs04::vfunc_598
// 0x00B68260, called by the walk step through +0x958) which starts every walk with LP2's start motions 0x04 / 0x02
// (clamped) before 0x16 / 0x14; LP1's uVs04 walks straight into 0x16 / 0x14 (real LP1, s111, frame by frame). With the
// start motions ours ran 257 cm in the first 0.5 s, LP1 181 (uVs05, whose picker is the base one, matched already). While
// an LP1 stage is loaded uVs04's slot 598 is the base picker uVitalSuit::vfunc_598 0x00B2A290 (same signature, RET 0x10;
// it also plays the weak-hit walks), restored on unload. [LP1Test] VsStartLp1=1.
int g_startOn = 1;
constexpr DWORD kVs04Slot598 = 0x0145A2D8, kVs04Pick = 0x00B68260, kBasePick = 0x00B2A290;
bool g_startPatched = false;
void ApplyStart(bool on) {
    if (on && !g_startOn) on = false;
    if (g_startPatched == on) return;
    DWORD cur = 0;
    if (!Imm((u8*)kVs04Slot598, (unsigned*)&cur) || cur != (on ? kVs04Pick : kBasePick)) {
        static bool logged;
        if (!logged) { logged = true; Log("lp1 vs move: uVs04 slot 598 at %08X holds %08X, not the expected one: left alone", kVs04Slot598, cur); }
        return;
    }
    if (SetImm((u8*)kVs04Slot598, on ? kBasePick : kVs04Pick)) g_startPatched = on;
}

void Apply(bool on, const char* why) {
    ApplyStart(on);
    if (!Check()) return;
    for (auto& s : g_sites) {
        if (s.patched == on) continue;
        if (SetImm(s.at, on ? kNoArea : kArea108)) s.patched = on;
    }
    Lp1MissionLog("vs move: LP2's prologue (area 1-08) VS walk %s (%s)", on ? "off: LP1 stages walk at LP1's speed" : "back on", why);
}

void ReadIni();
void OnLoad(const char* stage) {
    ReadIni();   // VsMove 2026-11-26: the switches are read again at every LP1 stage load (A/B in one session)
    if (g_on) Apply(true, stage ? stage : "LP1 stage");
}
void OnUnload(const char* stage) { Apply(false, stage ? stage : "stage unloaded"); }
// The landing after a VS jump (act 0x0300, last part: motion 0x1F on layer 0). LP2's vs04 / vs05 motion lists are
// LP1's except 0x1F..0x23: LP2's landing 0x1F has 28 frames, LP1's 21 (LP1 m00_s220 / m10_s100 vs04 / vs05_mot), so
// ours stood up 0.22 s later (s104 uVs05: act back to 0 at 3.14 s, LP1 2.92). On LP1 stages the player's uVs04 /
// uVs05 plays that landing at 28 / 21 speed (layer 0: motion id +0x2A4, frame count +0x2C0, speed +0x2C8).
int g_landOn = 1;
unsigned g_landFrames = 0;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Landing() {
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0, type = 0;
    unsigned short act = 0;
    if (!me || !Rd(me + 0x1F, &cat) || cat != 2 || !Rd(me + 0x1E, &type) || (type != 4 && type != 5)) return;
    if (!Rd(me + 0xB78, &act) || act != 0x0300) return;
    unsigned id = 0;
    float frames = 0, spd = 0;
    if (!Rd(me + 0x2A4, &id)) return;
    if ((id & 0xFFFF) != 0x1F || !Rd(me + 0x2C0, &frames) || !Rd(me + 0x2C8, &spd)) return;
    if (frames < 22.f || frames > 40.f) return;   // LP1's own 21-frame landing (or something else): leave it
    float want = frames / 21.f;
    if (spd > 0.5f && spd < want - 0.01f) { Wr(me + 0x2C8, want); if (g_landFrames++ == 0) Lp1MissionLog("vs move: VS landing at LP1's 21 frames (%.0f-frame motion at %.2f)", frames, want); }
}
// VsMove 2026-11-26 (parity m01-PF11): the VS turn speed. Both games turn a VS towards its target (the camera's
// direction for your VS) by at most a turn speed per 1/30 s (4096 = 360 deg) x the frame step: LP1 uVitalSuit +0xB90
// (walk / idle steps 0x007BD020 / 0x007BC9A0 -> 0x00700690), LP2 uCharacterBase::mTurnSpeed +0x13C6 (vfunc_116
// 0x008CD2A0; walk step 0x00B196E0 / idle 0x00B288F0 -> 0x009B5A00). Real LP1 (game\LP1t): your uVs04 (s111) and uVs05
// (s104) have 256 (675 deg/s; measured 665 with the camera spun at 1087 deg/s) in idle, walk and jump. LP2 gives them 48
// (127 deg/s): with a fast mouse the VS lagged the camera by up to 180 deg. While you sit in a VS on an LP1 stage its
// turn speed is LP1's ([LP1Test] VsTurnLp1=256, 0 = LP2's own); the old value goes back the frame you leave it.
int g_turnLp1 = 256;
u8* g_turnUnit = nullptr;
short g_turnOld = 0;
unsigned g_turnWrites = 0;
// VsMove 2026-11-26 (parity m01-PF11, the s111 ramp): the collision capsule. LP1's uVs04 / uVs05 cScrAdj (LP1 uCharacter
// +0xF50, mRadius +0xA0 / mHeight +0xA4, cScrAdj::createProperty 0x009C0AA0) is 150 / 180 cm; LP2's (mScrAdj +0xE00,
// mRadius +0xB0 / mHeight +0xB4) 180 / 120. LP1's uVsE3 150 / 100 in both. The 30 cm fatter capsule kept ours ~20 cm
// further off the s111 rock face by the bay (teleports to the same spot landed 18 cm apart) and changed where it rode
// up and slid off. While you sit in a uVs04 / uVs05 on an LP1 stage it has LP1's capsule ([LP1Test] VsShapeLp1=1).
int g_shapeOn = 1;
float g_shapeOld[2] = {0, 0};
bool Lp1Shape(u8 type, float* r, float* h) {
    if (type == 4 || type == 5) { *r = 150.f; *h = 180.f; return true; }
    return false;
}
bool g_turnWritten = false, g_shapeWritten = false;   // VsMove2: what we changed in the unit you sat in
unsigned g_turnExits = 0;   // Crash 2026-11-28: AreaExitCount() when g_turnUnit was taken
unsigned g_turnDropped = 0;
const char* PresetName();
// Crash 2026-11-28: g_turnUnit is a raw pointer to the VS you sat in. A stage change while you sit in it (warp, a
// death -> Retry in the VS, a mission end) frees the VS with its area, and this file only hears of it in the NEW stage
// (onUnload runs from the first mission frame after the load). Writing the old turn speed / capsule back then put
// LP2's own turn speed (short at +0x13C6: 48 / 72) and 180.0 / 120.0 (+0xEB0 / +0xEB4) into freed memory, i.e. into whatever the new stage
// had put there: the uOm860e dtor / releaseResource crashes (0x00480000 = short 0x48 at +2), the cHitTree node with
// 180.0 / 120.0 in its count / array words (FUN_004b19d0), units drawn with smashed model data. Write back only into
// the same area instance's unit, still on a move line and still a VS; otherwise just forget it (it is gone).
bool TurnUnitLive(u8* u) {
    if (!u || AreaExitCount() != g_turnExits) return false;
    u8* su = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) return false;   // g_sPlanetUnit: lines +0x20, 0x18 each, head / next +0xC
    for (int line = 0; line < 64; line++) {
        u8* x = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &x);
        for (int n = 0; x && n < 8192; n++) {
            if (x == u) { u8 cat = 0; DWORD fl = 0; return Rd(u + 0x1F, &cat) && cat == 2 && Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }
            if (!Rd(x + 0xC, &x)) break;
        }
    }
    return false;
}
void TurnLeave() {
    if (g_turnUnit && (g_turnWritten || g_shapeWritten)) {   // the frame you leave it: still the unit you sat in?
        if (TurnUnitLive(g_turnUnit)) {
            if (g_turnWritten) Wr(g_turnUnit + 0x13C6, g_turnOld);
            if (g_shapeWritten && g_shapeOld[0] > 0.f) { Wr(g_turnUnit + 0xEB0, g_shapeOld[0]); Wr(g_turnUnit + 0xEB4, g_shapeOld[1]); }
        } else {
            g_turnDropped++;
            Lp1MissionLog("vs move: your VS %p went with its area (stage change while in it): its turn speed / capsule not written back", g_turnUnit);
        }
    }
    g_turnWritten = g_shapeWritten = false;
    g_turnUnit = nullptr;
    g_shapeOld[0] = g_shapeOld[1] = 0.f;
}
void Turn(u8* me, bool vs) {
    if (!vs) { TurnLeave(); return; }   // VsMove2: stays in the unit with both off, so a rule change gives LP2's values back
    u8 type = 0;
    Rd(me + 0x1E, &type);
    float lr = 0, lh = 0;
    bool lp1Shape = Lp1Shape(type, &lr, &lh);
    bool shape = g_shapeOn && lp1Shape;
    if (me != g_turnUnit) {
        TurnLeave();
        if (!Rd(me + 0x13C6, &g_turnOld)) return;
        g_turnUnit = me;
        g_turnExits = AreaExitCount();
        g_turnWritten = g_shapeWritten = false;
        if (lp1Shape) { Rd(me + 0xEB0, &g_shapeOld[0]); Rd(me + 0xEB4, &g_shapeOld[1]); }
        Lp1MissionLog("vs move: your VS (type %02X) turns at %d (LP2 %d: %.0f -> %.0f deg/s), capsule %s (LP2 %.0f / %.0f); VS rules %s", type,
                      g_turnLp1 ? g_turnLp1 : g_turnOld, g_turnOld, g_turnOld * 360.0 / 4096 * 30,
                      (g_turnLp1 ? g_turnLp1 : g_turnOld) * 360.0 / 4096 * 30, shape ? "LP1's 150 / 180" : "LP2's",
                      g_shapeOld[0], g_shapeOld[1], PresetName());
    }
    short v = 0;
    if (g_turnLp1 && Rd(me + 0x13C6, &v) && v != (short)g_turnLp1) { Wr(me + 0x13C6, (short)g_turnLp1); g_turnWrites++; g_turnWritten = true; }
    else if (!g_turnLp1 && g_turnWritten) { Wr(me + 0x13C6, g_turnOld); g_turnWritten = false; }   // VsMove2: the rule went to LP2's
    float r = 0, h = 0;
    if (shape && g_shapeOld[0] > 0.f && Rd(me + 0xEB0, &r) && Rd(me + 0xEB4, &h) && (r != lr || h != lh)) {
        Wr(me + 0xEB0, lr);
        Wr(me + 0xEB4, lh);
        g_shapeWritten = true;
    } else if (!shape && g_shapeWritten && g_shapeOld[0] > 0.f) {
        Wr(me + 0xEB0, g_shapeOld[0]);
        Wr(me + 0xEB4, g_shapeOld[1]);
        g_shapeWritten = false;
    }
}

// VsMove 2026-11-26 (parity m01-PF11, Pace's "take-off carry"): when a walk ends, LP2 clears the walk layer (motion
// layer 1, 0x14 / 0x15) to 0xFFFF with a 10-frame blend-out (counter +0x3B0) and its root motion keeps pushing the VS on
// for 1/4..1/3 s. Real LP1 (s104 uVs05, W + Space): the VS stands still from the jump request until the take-off motion
// 0x1C moves it (0 cm in 0.35 s; ours 100 cm, then the same flight). LP1's uVs04 also stops dead when W is let go
// (16 cm; ours 84..177) while LP1's uVs05 slides on 155 cm (ours 151: already the same). So on LP1 stages, while that
// blend-out runs after walk -> jump (any VS) or walk -> stand (uVs04), the part of each frame's move along the last walk
// direction is taken back (sideways and vertical moves, e.g. sliding down a rock face, stay); in a jump only up to the
// fading walk's share (last walk speed x the layer's remaining blend weight), so the take-off motion's own creep stays
// (LP1 uVs00, s223 bay: 34 cm in 0.3 s; ours was 214). [LP1Test] VsCarryLp1=1.
int g_carryOn = 1;   // walk -> jump take-back (VsCarryLp1)
int g_stopOn = 1;    // VsMove2: walk -> stand take-back for uVs04 (VsStopLp1; was part of VsCarryLp1)
int g_doorOn = 1;    // VsMove2: LP1 door boxes hold a VS as an upright cylinder (VsDoorLp1; lp1_doors.cpp PushVsCylinder)
struct Carry {
    u8* unit = nullptr;
    unsigned short act = 0xFFFF, winAct = 0;
    float prev[3] = {0, 0, 0};
    float dir[2] = {0, 0};
    float speed = 0;     // cm/s along dir on the last walk frames
    bool win = false;
    double t0 = 0, prevT = 0;
};
Carry g_c;
unsigned g_carryWins = 0, g_carryFrames = 0;
float g_carryCm = 0, g_carryLastCm = 0;
void CarryFrame(u8* me, bool vs, double now) {
    if ((!g_carryOn && !g_stopOn) || !vs) { g_c = Carry(); return; }
    unsigned short act = 0;
    float p[3];
    u8 type = 0;
    if (!Rd(me + 0xB78, &act) || !Rd(me + 0x1E, &type)) return;
    for (int i = 0; i < 3; i++) if (!Rd(me + 0x30 + i * 4, &p[i])) return;
    if (me != g_c.unit) {
        g_c = Carry();
        g_c.unit = me; g_c.act = act;
        for (int i = 0; i < 3; i++) g_c.prev[i] = p[i];
        return;
    }
    float dx = p[0] - g_c.prev[0], dz = p[2] - g_c.prev[2];
    double dt = now - g_c.prevT;
    g_c.prevT = now;
    if (act == 0x0200 && !g_c.win) {   // the walk's direction and speed (root motion: the VS faces / steps that way)
        float l = sqrtf(dx * dx + dz * dz);
        if (l > 0.2f && l < 60.f) {
            g_c.dir[0] = dx / l; g_c.dir[1] = dz / l;
            if (dt > 0.001 && dt < 0.1) g_c.speed = g_c.speed > 0.f ? 0.7f * g_c.speed + 0.3f * (float)(l / dt) : (float)(l / dt);
        }
    }
    if (g_c.act == 0x0200 && act != 0x0200 && ((act == 0x0300 && g_carryOn) || (act == 0x0000 && type == 4 && g_stopOn)) &&
        (g_c.dir[0] != 0.f || g_c.dir[1] != 0.f)) {
        g_c.win = true; g_c.winAct = act; g_c.t0 = now; g_carryWins++; g_carryLastCm = 0;
    }
    if (g_c.win) {
        unsigned short id1 = 0;
        float cnt = 0;
        Rd(me + 0x3A4, &id1);
        Rd(me + 0x3B0, &cnt);
        if (act != g_c.winAct || now - g_c.t0 > 0.5 || (now - g_c.t0 > 0.02 && (cnt <= 0.f || id1 != 0xFFFF))) {
            g_c.win = false;
        } else {
            float f = dx * g_c.dir[0] + dz * g_c.dir[1];
            if (act == 0x0300) {   // a jump: only the fading walk's share (speed x the layer's blend weight), the take-off
                float blend = 0;   // motion's own move stays (LP1's uVs00 creeps 34 cm in 0.3 s, uVs04 / uVs05 ~0)
                Rd(me + 0x3AC, &blend);
                float w = blend > 0.f ? cnt / blend : 0.f;
                float lim = g_c.speed * (float)(dt > 0 && dt < 0.1 ? dt : 0) * (w > 1.f ? 1.f : w);
                if (f > lim) f = lim;
            }
            if (f > 0.f && f < 60.f) {
                p[0] -= g_c.dir[0] * f;
                p[2] -= g_c.dir[1] * f;
                Wr(me + 0x30, p[0]);
                Wr(me + 0x38, p[2]);
                g_carryFrames++; g_carryCm += f; g_carryLastCm += f;
            }
        }
    }
    g_c.act = act;
    for (int i = 0; i < 3; i++) g_c.prev[i] = p[i];
}

double g_rulesAt = 0;
void OnFrame(const char*, double now, float) {
    if (now - g_rulesAt > 1.0 || now < g_rulesAt) { g_rulesAt = now; ReadIni(); ApplyStart(true); }   // VsMove2: a host rule change mid-stage
    if (g_on && !g_sites[0].patched && g_ok) Apply(true, "LP1 stage frame");
    if (g_landOn) Landing();
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    bool vs = me && Rd(me + 0x1F, &cat) && cat == 2;
    Turn(me, vs);
    CarryFrame(me, vs, now);
}
void OnUnload2(const char* stage) {
    TurnLeave();
    g_c = Carry();
    OnUnload(stage);
}
// LiveUnit 2026-11-30: the area exit comes before LP2 frees the old area's units; onUnload only in the next stage's first
// mission frame. Forget the VS here (TurnLeave: the exit count already moved, so nothing is written back into it, as
// before; g_c.unit was only ever compared with this frame's player, never written through).
void AreaExit() {
    TurnLeave();
    g_c = Carry();
}
const Lp1StageHook kHook = {"vs move: LP1 VS walk / turn / take-off (Pace, VsMove)", nullptr, OnLoad, OnFrame, nullptr, OnUnload2};
}  // namespace

bool Lp1VsMoveActive() { return g_sites[0].patched; }
bool Lp1VsDoorCylinder() { return g_doorOn != 0; }   // VsMove2: lp1_doors.cpp
unsigned Lp1VsLandFrames() { return g_landFrames; }
std::string Lp1VsMoveStatus() {   // VsMove 2026-11-26: door `read lp1.vsMove`
    char b[480];
    _snprintf_s(b, _TRUNCATE, "VS rules %s; walk %s, uVs04 start %s, capsule %s; turn %d (%s, %u writes); jump carry %s, uVs04 stop %s: %u windows, %u frames, %.0f cm taken back (last %.0f); door cylinder %s; landing %s (%u); stick %s",
                PresetName(), g_sites[0].patched ? "LP1" : "LP2", g_startPatched ? "LP1" : "LP2", g_shapeWritten ? "LP1" : (g_shapeOn ? "LP1 (not written)" : "LP2"), g_turnLp1, g_turnUnit ? "in your VS" : "not in a VS", g_turnWrites,
                g_carryOn ? "LP1" : "LP2", g_stopOn ? "LP1" : "LP2", g_carryWins, g_carryFrames, g_carryCm, g_carryLastCm, g_doorOn ? "LP1" : "LP2",
                g_landOn ? "LP1" : "LP2", g_landFrames, feel::g_set.vsStickLp1 ? "LP1" : "LP2");
    return b;
}

namespace {
// VsMove2 2026-11-26: the VS movement preset (table at the top). [Rules] VsMovement = Movement (follow [Rules] Movement,
// the default) / Hybrid / LP1 / LP2; a co-op guest gets the host's through HostRule().
enum Preset { kHybrid = 0, kLp1 = 1, kLp2 = 2 };
Preset g_preset = kHybrid;
Preset ParsePreset(const std::string& v, Preset def) {
    if (_stricmp(v.c_str(), "LP1") == 0) return kLp1;
    if (_stricmp(v.c_str(), "LP2") == 0) return kLp2;
    if (_stricmp(v.c_str(), "Hybrid") == 0) return kHybrid;
    return def;
}
// an [LP1Test] / [Feel] key written in LPC.ini wins over the preset (dev override)
int IniOr(const wchar_t* sec, const wchar_t* key, int presetValue) {
    int v = GetPrivateProfileIntW(sec, key, -12345, (g_gameDir + L"\\LPC.ini").c_str());
    return v == -12345 ? presetValue : v;
}
void ReadIni() {
    std::string vm = HostRule("VsMovement");
    Preset p = ParsePreset(HostRule("Movement"), kHybrid);
    if (!vm.empty() && _stricmp(vm.c_str(), "Movement") != 0) p = ParsePreset(vm, p);
    if (p != g_preset) Lp1MissionLog("vs move: VS rules %s -> %s", PresetName(), p == kLp1 ? "LP1" : p == kLp2 ? "LP2" : "Hybrid");
    g_preset = p;
    bool lp1 = p == kLp1, hyb = p == kHybrid;
    g_turnLp1 = IniOr(L"LP1Test", L"VsTurnLp1", lp1 || hyb ? 256 : 0);
    g_shapeOn = IniOr(L"LP1Test", L"VsShapeLp1", lp1 || hyb);
    g_startOn = IniOr(L"LP1Test", L"VsStartLp1", lp1);
    g_stopOn = IniOr(L"LP1Test", L"VsStopLp1", lp1 || hyb);
    g_carryOn = IniOr(L"LP1Test", L"VsCarryLp1", lp1);
    g_doorOn = IniOr(L"LP1Test", L"VsDoorLp1", lp1 || hyb);
    g_landOn = IniOr(L"LP1Test", L"VsLandLp1", lp1 || hyb);
    feel::g_set.vsStickLp1 = IniOr(L"Feel", L"VsStickLp1", lp1 || hyb) != 0;
    if (g_turnLp1 < 0 || g_turnLp1 > 4096) g_turnLp1 = 256;
}
const char* PresetName() { return g_preset == kLp1 ? "LP1" : g_preset == kLp2 ? "LP2" : "Hybrid"; }
}  // namespace

void Lp1VsMoveInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"VsMoveLp1", 1, (g_gameDir + L"\\LPC.ini").c_str());
    ReadIni();   // VsMove2: the VS movement preset + the dev overrides (VsTurnLp1 ... VsLandLp1, [Feel] VsStickLp1)
    Lp1MissionAddHook(&kHook);
    AreaExitAddHook(&AreaExit, "lp1_vsmove");   // LiveUnit 2026-11-30
    Log("lp1 vs move: %s ([LP1Test] VsMoveLp1=%d): on LP1 stages the VS walks without LP2's area 1-08 prologue walk; VS rules %s", g_on ? "on" : "off", g_on, PresetName());
}
