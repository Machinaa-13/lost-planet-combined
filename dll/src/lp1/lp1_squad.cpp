// LP1 friendly NPCs (Wayne's squad) in LP1 stages: Squad1, 2026-11-02. API and overview: lp1_squad.h.
// Notes: notes\lp1-missions.md "Wayne's squad (Squad1, 2026-11-02)", notes\engine\ai-and-think.md "NPC brains".
//
// LP2 facts this file relies on (LP2 addresses):
//   * Hm spawner 0x00F825C0 -> controller 0x008D8150(record +0x0D ctrl kind; 4 = uCtrlNpc), human 0x00F81550:
//     unit +0xCD0 = record +8 (controlStatus), +0xCE2/+0xCE3 from it (1 -> 1, 3 -> 2/3, else 0) unless userData[12]
//     (record +0xA4) is set, +0xB88 = userData[16] (so +0xBA0 = userData[6]), +0xCD1 = group, +0x1170 = (record kind
//     << 16) | (record id + 1000). Then 0x00836310 puts the controller into a uTeamAI team when unit +0xBA0 != 0.
//   * uControl::vfunc_14 0x008DAEF0 (re)creates the brain: think id = (0x18 player / 0x19 Npc / 0x1A enemy / 0x1B Om)
//     << 24 | unit class (3 bytes), via the think factory 0x00908900 (cdecl (id) -> cThink*, plain RET; null when the
//     class doesn't exist), and sets unit +0xCD0 = 1 / 2 / 3 / 5. controller +0x34 think id, +0x38 mpThink, +0x40 unit.
//   * uTeamAI::vfunc_15 0x0099D0F0 reads member->mpThink's character without a null check: a team of brainless NPCs
//     is the LP1-squad crash (null read at 0x40).
//   * Target searches compare unit +0xCD0 / +0xCE2 (cThink::vfunc_34 0x009098A0 -> players 0x009AF120, other side
//     0x009A8D60, Akrid 0x009B2CA0, humans 0x009B2930 / 0x009B3BF0): +0xCE2 equal = same team; +0xCD0 1 = players'
//     side (you and the partners: 1 / 1 / 1).
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_squad.h"
#include "lp1_ak10.h"   // Squad12 2026-12-02: Lp1Ak10LastStomp
#include "lp1_squadnav.h"  // Squad3 2026-11-24: walk paths for scripted moves
#include "lp1_grapple.h"   // Squad2 2026-11-08: grapple spots (a goal up a ledge: run to the spot's foot, wire to its rim)
#include "../ui/enemy_names.h"   // Squad4 2026-11-24: the target's class (LP1 life) for the squad's LP1 rounds
#include "lp1_sqgrapple.h"  // Board 2026-11-25: LP1's full grapple motion (fire, pull, hang, climb over)
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "lp1_leadermot.h"  // Leader 2026-11-26: the leader's LP1 gestures (door "squad gesture")
#include "lp1_demo.h"       // Squad7 2026-11-28: the squad driver waits while an LP1 cut-scene plays
#include "../liveunit.h"     // Foes3 2026-12-04: the think target (LP1 think +0x38)
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr DWORD kNpcThink = 0x19014100;         // uCtrlNpc + uHm41: what LP2 asks for (LP1's id; LP2 has no such class)
constexpr DWORD kClassHm41 = 0x01410000;
constexpr int kLineControl = 22, kLineChar = 23;
constexpr float kPi = 3.14159265f;

using ThinkFactory_t = void*(__cdecl*)(DWORD id);
using ReqAct_t = void(__fastcall*)(u8* chr, void* edx, int mode, int step);   // uCharacter vtable +0xE8, RET 8
using GetLife_t = float(__thiscall*)(u8*);                                     // 0x009B6F80
using SetEuler_t = void(__fastcall*)(u8* coord, void* edx, const float* euler);// 0x00677B00, RET 4 (radians)
using Kill_t = void(__fastcall*)(u8* self, void* edx);                         // vtable slot 12
ThinkFactory_t oThinkFactory;
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
const SetEuler_t SetEuler = (SetEuler_t)0x00677B00;

// ---------------------------------------------------------------- settings ([LP1Test])
bool g_on = true;          // Squad
DWORD g_think = 0x1A014000;  // SquadThink (cThinkEmHm40 = LP2's soldier brain); 0 = leave LP2's null
int g_side = 0;            // SquadSide: 0 = LP2's uCtrlNpc side (+0xCD0 = 2) with the players' team bytes (+0xCE2/+0xCE3 = 1,
                           // from userData[12]); 1 = +0xCD0 = 1 too, like you (then each squad death costs 500 Battle Gauge)
int g_defaultMode = kLp1SquadHold;   // SquadMode: hold (at LP1's spot; the default) / free / follow
int g_drive = 1;           // SquadDrive: 1 = moves run on the body with the brain paused; 0 = slide (position only)
float g_followFar = 900.f, g_followNear = 400.f, g_holdSlack = 400.f, g_arrive = 90.f, g_catchUp = 3000.f;
int g_anchor = 1;          // SquadGrapple: blocked below a higher goal -> LP2's anchor shot (then the teleport if it fails)
float g_aimCap = 40.f;     // Squad3 2026-11-24: SquadAimCap (cm): LP1's aim height (NPC cmd 3 n) capped for LP2's hit boxes
int g_stuckTp = 1;         // SquadStuckTeleport: 1 = last resort (stuck > SquadFallbackSeconds, out of your view: put at
                           // the goal; lead 2026-11-24: no member frozen on screen while the mesh misses walls), 2 = the
                           // old teleport after 2.5 s, 0 = never
float g_fallbackSec = 4.f;  // SquadFallbackSeconds
unsigned g_fallbacks;       // fallback teleports this stage (door: mission squad "fallbacks"; each one logged)
                           // (Squad3 2026-11-24: default 0: LP1 never does that; moves follow walk paths, a blocked one plans
                           // again twice, then the member holds where it is)
unsigned g_tpFallback, g_jumps, g_paths, g_turnActs;   // Squad3 2026-11-24: our fallback teleports (stuck / failed grapple / catch-up), jumps, paths
int g_jumpAct = 4;         // Squad3 2026-11-24: SquadJumpAct: LP2's jump act (0, 4) for LP1's act 0x0400
int g_nav = 1;             // Squad3 2026-11-24: SquadNav: scripted moves follow walk paths (lpc\<stage>\squad\nav.txt)
volatile LONG g_subs;      // brains handed out

// ---------------------------------------------------------------- safe access
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
bool SafeLife(u8* u, float* out) { __try { *out = GetLife(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool SafeReq(u8* u, int mode, int step) {
    Lp2LockSnap lp2snap85;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, nullptr, mode, step); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap85, "lp1_squad.cpp:85")) { return false; }
}
bool SafeEuler(u8* u, float yawRad) {
    __declspec(align(16)) float e[4] = {0.f, yawRad, 0.f, 0.f};
    __try { SetEuler(u, nullptr, e); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeKill(u8* u) {
    Lp2LockSnap lp2snap92;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)u)[12])(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap92, "lp1_squad.cpp:92")) { return false; }
}
// LP2's scripted grapple: uHuman::vfunc_502 (vtable +0x7D8, thiscall, no args; the FSM command "Event Anchor Shoot"
// 0x01029410) fires the anchor weapon in hand slot 6 (uWp00, every human has one) at uCharacterBase::mShootTargetPos
// (+0x1600) and sets mStatus 0x400000; uHuman 0x00C5F790 ("Event Anchor Return", 0x01029460) takes it back.
using Anchor_t = void(__fastcall*)(u8* self, void* edx);
using ClearStatus_t = void(__fastcall*)(u8* self, void* edx, DWORD lo, DWORD hi);   // uCharacter::vfunc_69 0x008CD260, RET 8
bool SafeAnchorShoot(u8* u, const float tgt[3]) {
    Lp2LockSnap lp2snap100;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        float* st = (float*)(u + 0x1600);
        st[0] = tgt[0]; st[1] = tgt[1]; st[2] = tgt[2]; st[3] = 0.f;
        ((Anchor_t)(*(void***)u)[0x7D8 / 4])(u, nullptr);
        // vfunc_502 also sets mStatus 0x400000: with it the wire only swings (the FSM's scripted swing); without it
        // LP2 reels the human up to the anchor like the player's grapple. Clear it (vtable +0x114 = clear status bits)
        ((ClearStatus_t)(*(void***)u)[0x114 / 4])(u, nullptr, 0x400000, 0);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap100, "lp1_squad.cpp:100")) { return false; }
}
bool SafeAnchorReturn(u8* u) {
    Lp2LockSnap lp2snap111;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Anchor_t)0x00C5F790)(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap111, "lp1_squad.cpp:111")) { return false; }
}
const char* Sym(DWORD a) { DWORD off = 0; const char* s = SymbolNear(a, &off); return s && off == 0 ? s : nullptr; }

u8* LineFirst(int line) {
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (su) Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    return u;
}
template <class F> void EachOnLine(int line, F f) {
    u8* u = LineFirst(line);
    for (int n = 0; u && n < 8192; n++) {
        if (!f(u)) return;
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}
bool Alive(u8* u) { DWORD fl = 0; return Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }

u8* Me() {
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* m = nullptr;
    if (cam) Rd(cam + 0x200, &m);
    return m;
}
bool Pos(u8* u, float p[3]) { return u && Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }
float YawOf(u8* u) {   // degrees, from the quaternion at +0x40 (forward = +z)
    float q[4] = {};
    for (int i = 0; i < 4; i++) Rd(u + 0x40 + i * 4, &q[i]);
    float fx = 2.f * (q[0] * q[2] + q[3] * q[1]), fz = 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]);
    return atan2f(fx, fz) * 180.f / kPi;
}
float Dist2(const float a[3], const float b[3]) { float dx = a[0] - b[0], dz = a[2] - b[2]; return sqrtf(dx * dx + dz * dz); }
float Dist3(const float a[3], const float b[3]);

// ---------------------------------------------------------------- state
struct Member {
    // from squad.json
    int recordId = -1, recordIndex = -1, group = -1, member = -1;
    bool leader = false;
    bool vs = false;           // the squad's VS (its pilot is a squad template); brain-driven, no moves
    int pilotId = -1;
    float home[3] = {}, homeYaw = 0.f;
    // live
    u8* unit = nullptr;
    u8* ctrl = nullptr;
    u8* pilot = nullptr;       // VS: the pilot (controller +0x4C mpSubChar)
    int mode = kLp1SquadFree;
    float goal[3] = {};
    bool run = true;
    bool driving = false;      // brain paused, we request the steps
    void* pausedThink = nullptr;
    float faceYaw = 0.f;
    bool facing = false;
    float faceRate = 360.f;    // Squad9 2026-11-29: deg/s of the facing turn (Lp1SquadTurn: LP1's act 0x1100 time)
    bool sided = false, logged = false;
    double lastProgress = 0, busyUntil = 0, lastCatchUp = 0;
    int stuckCount = 0, slot = 0;
    bool anchoring = false;    // our grapple in progress (AnchorStep)
    double anchorAt = 0;
    float anchorTgt[3] = {}, anchorFrom[3] = {}, anchorLand[3] = {};
    double lastAnchor = 0, anchorRiseAt = 0, upGoalUntil = 0;
    float upGoal[3] = {};
    float anchorMaxY = 0.f;
    int anchorMode = 0;        // the mode to go on with afterwards
    unsigned anchorSeen = 0;   // steps seen (bits: 1 fire 0x25, 2 pull 0x26-28, 4 hang 0x41-44, 8 climb 0x38-3B)
    float lastDist = 0.f;
    float progPos[3] = {};
    bool hasSpot = false, viaSpot = false;   // Squad2 2026-11-08: heading for / grappling at a grapple spot (lp1_grapple)
    Lp1GrappleSpot spot = {};                // Squad2 2026-11-08
    double spotFailAt = 0;                   // Squad2 2026-11-08: no spot routing for 8 s after a failed spot grapple
    // Squad3 2026-11-24: an LP1 script fight (Lp1SquadSelectTarget / AimAt / Fire / Advance)
    u8* fightTgt = nullptr;
    double fightUntil = 0;
    float aimUp = 100.f;
    int advance = 0;                         // 0 stand, 1 walk, 2 run on the target
    double advanceUntil = 0;
    int fireSlot = -1;                       // a fire request for this frame
    unsigned shots = 0, fires = 0;           // fire calls / LP2 fire requests that went out (evidence)
    bool fightLogged = false;
    float fightY = 0.f;
    // Squad3 2026-11-24: the walk path to the current drive target (lp1_squadnav.cpp)
    std::vector<Lp1NavPoint> path;
    size_t pathI = 0;
    float pathGoal[3] = {};
    bool pathTried = false;
    int replans = 0;
    double lastShotAt = 0;                   // Squad3 2026-11-24: its last shot that went out (damage scale)
    double knockUntil = 0;                   // Foes3 2026-12-04: a VS hit reaction (Lp1SquadVsKnock) runs until then
    float knockDir[2] = {};                  // its push direction (x, z) and speed (cm/s, decays)
    float knockSpeed = 0.f;
    LiveUnit thinkTgt;                       // Foes3 2026-12-04: LP1 think +0x38 (cmd 0x60000025 sets it; it lasts until it dies)
    u8* velTgt = nullptr;                    // Foes3: the fight target's last position / time (its velocity, shot log, lead)
    float velPos[3] = {}, tgtVel[3] = {};
    double velAt = 0;
    double jumpUntil = 0;                    // Squad3 2026-11-24: an LP1 ACT 0x0400 jump under way: the driver only steers
    int vsLeg = 0;                           // Squad3 2026-11-24: the squad VS's LP1 route (VsFrame)
    bool vsMoving = false;
    double vsLegAt = 0;
    bool vsVia = false;                      // End9 2026-12-08: uVs04's 13/8 leg on its way to the point past the gate
    float slide = 0.f;                      // Squad5 2026-11-25: walk speed (cm/s) we move it at ourselves (0 = its acts move it)
    // Squad12 2026-12-02: the squad VS's LP1 fight after 13/26 (VsFightFrame)
    bool vf = false;                         // started
    int vfStep = 0, vfPhase = 0, vfRounds = 0; // program step, phase in it, uVs04's strafe rounds left
    double vfUntil = 0, vfLog = 0;
    unsigned vfShots = 0;
    double stuckSince = 0;                   // Squad3 2026-11-24: blocked since (the fallback)
    bool holdAfterJump = false;              // Squad9 2026-11-29: a script jump from Hold: hold where it lands
    double settleUntil = 0;                  // Squad3 2026-11-24: stopping after a move, brain back after
    float stuckPos[3] = {};
    float startY = 0.f, lastY = 0.f;         // Squad3 2026-11-24: a drop move (goal far below): where it started / last frame
    bool gesture = false;                    // Leader 2026-11-26: an LP1 gesture (lp1_leadermot.cpp) owns the body
    bool lp1Shot = false;                    // Squad8 2026-11-28: LP1's ACT 0x2500 from where it stands (Lp1SquadGrappleTo)
    // Squad7 2026-11-28: the squad VS before LP1's 200 m set-up (VsHoldFrame), a leg's own arrival radius and walk
    bool vsHeld = false, vsReleased = false; // held: move + draw bits off; released once you came within 200 m
    unsigned vsHeldBits = 0, vsPilotBits = 0;// the bits we took (given back at the release)
    u8* vsHeldPilot = nullptr;
    float arriveR = 0.f;                     // 0 = g_arrive
    bool straight = false;                   // no walk path (LP1's uVs04 walks straight off the bay drop)
    bool kinematic = false;                  // slide from our own last position (the body's acts don't add to it)
    float kinPos[2] = {};
    bool kinSet = false;
    unsigned fireSkips = 0;                  // fire calls held back by LP1's gun cycle (SquadFireCycle)
    bool bracing = false, braceFaced = false; // Squad12 2026-12-02: the brace from the Green Eye's stomp (StompBrace)
    double braceAt = 0;
    double braceInAt = -1;                   // Squad7 2026-12-22: when the act (3, 0x13) began (< 0: not yet)
    unsigned braceReqs = 0;
    float braceYaw = 0.f;
    // Squad7 2026-12-08 (parity s223-SQ24): time / ground / LP2 foot contacts per body act (GaitFrame; door "gait")
    struct Gait { double s = 0; double cm = 0; unsigned steps = 0; };
    std::map<unsigned short, Gait> gait;
    float gaitPos[3] = {};
    bool gaitSet = false;
    float footT[2] = {};                     // LP2 uHuman foot timers last frame (+0x2528, GaitFrame)
    unsigned feet[2] = {};                   // contacts per foot
    // Squad7 round 3 (2026-12-08): LP1's patrol gaits (2, 5) / (2, 6) at their own speed: mBaseMotSpd (+0xD4C) while
    // this move lasts (Lp1SquadMotionScale; StartMove resets it, MotFrame writes it)
    float motSpd = 1.f, motNow = 1.f;
    std::vector<std::pair<double, int>> footQ;   // Squad7 2026-12-09: act-table plants due (time, foot 0 / 1)
    int footAlt = 0;
    bool wasAir = false;
    double actPlantAt = -9.0;
    float arriveOnce = 0.f;   // Squad7 2026-12-09: this move's arrival radius (Lp1SquadArriveWithin; 0 = g_arrive)
    // Squad7 2026-12-09: horizontal speed for the squad's IK foot rule (SqIkFrame: plants only while standing)
    float ikPos[3] = {}; double ikT = 0; float ikSpeed = 0.f;
};
std::recursive_mutex g_lock;
std::vector<Member> g_m;
std::string g_stage, g_prefixStage;
bool g_active;                 // the squad ObjSet was loaded for this stage
double g_lastScan;
std::vector<std::string> g_events;  // last few, for the door
// Foes3 2026-12-04: every squad round that left a gun (door "mission squad shots [since N]"): who, at what, from where,
// the aim point and the target's velocity, to pair with lp1_tough's dmglog (s223 Trilid kills, parity s223-EN16)
struct ShotRec { unsigned seq; double t; int id; DWORD cls; float from[3], tgt[3], vel[3], aim[3]; char unit[12]; };
std::vector<ShotRec> g_shotLog;
unsigned g_shotSeq;

void Event(const char* fmt, ...) {
    char b[400];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    Log("lp1 squad: %s", b);
    g_events.push_back(b);
    if (g_events.size() > 30) g_events.erase(g_events.begin());
}

double WallNow() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
// Squad6 2026-11-26: the squad's clock is game time, advanced only in OnFrame (mission.cpp skips the stage hooks while a
// hint page holds the game, LP1's SYS_EXPOSITION_NOW). On wall time a page read for 4 s+ came back with every moving
// member "stuck" since before the page (2.5 s without progress) and the out-of-view fallback could put them at their
// goals at once; fight / advance windows ran out under the page too. [LP1Test] SquadGameClock=1 (0 = wall time).
double g_sqClock = 1000.0;   // never 0: several fields use 0 = unset
bool g_sqGameClock = true;
int g_turnMotion = 1;        // Squad7 2026-12-09: [LP1Test] SquadTurnMotion (Lp1SquadTurn plays LP1's turn act, lp1_leadermot.cpp)
unsigned g_turnMotions = 0, g_turnSmall = 0;   // turns at most 4 deg: no act (LP1 cond 9)
int g_footWait = 16;         // Squad7 2026-12-08: [LP1Test] SquadFootWait (GaitFrame; round 3: default 16, was 0)
unsigned g_footCaps = 0;
bool g_sqIkOn = false;    // Squad7 2026-12-09: [LP1Test] SquadIkFeet (SqIkFrame); off since the act table (SquadActPlants)
bool g_sqActOn = true;    // Squad7 2026-12-09: [LP1Test] SquadActPlants (Lp1SquadActPlants: LP1's act-entry plants)
unsigned g_sqActPlants = 0, g_sqActFail = 0, g_sqIkWould = 0, g_sqIkDup = 0;
unsigned g_sqActKind[16] = {};
float g_sqIkStand = 30.f; // Squad7 2026-12-09: [LP1Test] SquadIkStand (cm/s)
unsigned g_sqIkCalls = 0, g_sqIkEdges = 0, g_sqIkPlants = 0, g_sqIkMoving = 0, g_sqIkAir = 0, g_sqIkFail = 0;
double Now() { return g_sqGameClock ? g_sqClock : WallNow(); }

// ---------------------------------------------------------------- the brain
void* __cdecl hkThinkFactory(DWORD id) {
    void* t = oThinkFactory(id);
    if (!t && g_on && (id >> 24) == 0x19) {   // an LP1 NPC brain LP2 lacks (uCtrlNpc + class)
        // humans: [LP1Test] SquadThink; a VS (the squad's, with a squad pilot): LP2's enemy brain of that class
        DWORD sub = ((id >> 16) & 0xFF) == 1 ? g_think : (0x1A000000 | (id & 0x00FFFFFF));
        if (sub) t = oThinkFactory(sub);
        LONG n = InterlockedIncrement(&g_subs);
        if (n <= 40) Log("lp1 squad: brain 0x%08X missing in LP2 -> 0x%08X (%s) %p", id, sub, t ? "ok" : "FAILED", t);
    }
    return t;
}

// ---------------------------------------------------------------- squad.json
bool LoadSquad(const std::string& stage, std::string* why) {
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\squad\\squad.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { *why = "no lpc\\" + stage + "\\squad\\squad.json (work\\lp1-port\\lp1_squad.py " + stage + ")"; return false; }
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { *why = "squad.json: bad JSON"; return false; }
    const Json* ms = j.get("members");
    if (!ms || ms->type != Json::Arr) { *why = "squad.json: no members"; return false; }
    g_m.clear();
    for (auto& r : ms->a) {
        Member m;
        auto num = [&](const char* k, double d) { const Json* x = r.get(k); return x && x->type == Json::Num ? x->n : d; };
        m.recordId = (int)num("id", -1);
        m.recordIndex = (int)num("index", -1);
        m.group = (int)num("group", -1);
        m.member = (int)num("member", -1);
        const Json* l = r.get("leader");
        m.leader = l && l->type == Json::Bool && l->b;
        const Json* p = r.get("pos");
        if (p && p->type == Json::Arr && p->a.size() >= 3) for (int i = 0; i < 3; i++) m.home[i] = (float)p->a[i].n;
        m.homeYaw = (float)num("angle", 0);
        m.slot = (int)g_m.size();
        m.mode = g_defaultMode;
        memcpy(m.goal, m.home, sizeof(m.goal));
        g_m.push_back(m);
    }
    const Json* vs = j.get("vs");
    if (vs && vs->type == Json::Arr)
        for (auto& r : vs->a) {
            Member m;
            auto num = [&](const char* k, double d) { const Json* x = r.get(k); return x && x->type == Json::Num ? x->n : d; };
            m.vs = true;
            m.recordId = (int)num("id", -1);
            m.recordIndex = (int)num("index", -1);
            m.group = (int)num("group", -1);
            m.member = (int)num("member", -1);
            m.pilotId = (int)num("pilot_id", -1);
            const Json* p = r.get("pos");
            if (p && p->type == Json::Arr && p->a.size() >= 3) for (int i = 0; i < 3; i++) m.home[i] = (float)p->a[i].n;
            m.homeYaw = (float)num("angle", 0);
            m.slot = (int)g_m.size();
            m.mode = kLp1SquadFree;
            memcpy(m.goal, m.home, sizeof(m.goal));
            g_m.push_back(m);
        }
    return true;
}

// ---------------------------------------------------------------- finding the units
void Scan() {
    bool anyVs = false;
    for (auto& m : g_m) { m.unit = nullptr; m.ctrl = nullptr; m.pilot = nullptr; anyVs |= m.vs; }
    EachOnLine(kLineChar, [&](u8* u) {
        DWORD t = 0, link = 0;
        if (!Rd(u + 0x1C, &t) || ((t & 0xFFFF0000) != kClassHm41 && (t & 0xFFFF0000) != 0x01040000) || !Rd(u + 0x1170, &link) || (link >> 16) != 0) return true;   // Props2 2026-11-08: + uHm04 (LP1's leader class, lp1_squad.py LP1_LEADER)
        int id = (int)(link & 0xFFFF) - 1000;
        for (auto& m : g_m) if (!m.vs && m.recordId == id && !m.unit) { m.unit = u; break; }
        return true;
    });
    for (int line = 0; anyVs && line < 48; line++)
        EachOnLine(line, [&](u8* u) {
            u8 cat = 0;
            DWORD link = 0;
            if (!Rd(u + 0x1F, &cat) || cat != 2 || !Rd(u + 0x1170, &link) || (link >> 16) != 1) return true;
            int id = (int)(link & 0xFFFF) - 1000;
            for (auto& m : g_m) if (m.vs && m.recordId == id && !m.unit) { m.unit = u; break; }
            return true;
        });
    EachOnLine(kLineControl, [&](u8* c) {
        u8* chr = nullptr;
        if (!Rd(c + 0x40, &chr) || !chr) return true;
        for (auto& m : g_m) if (m.unit == chr) { m.ctrl = c; if (m.vs) Rd(c + 0x4C, &m.pilot); }
        return true;
    });
}
bool Present(const Member& m) { return m.unit && Alive(m.unit); }
bool Dormant(u8* u) { DWORD d = 0; return !Rd(u + 0xD80, &d) || ((d >> 21) & 1); }
bool Awake(const Member& m) { u8 r = 0; return Present(m) && !Dormant(m.unit) && Rd(m.unit + 0x18, &r) && r != 0; }
bool LifeOf(const Member& m, float* life) { return Present(m) && SafeLife(m.unit, life); }

void* ThinkOf(const Member& m) { void* t = nullptr; if (m.ctrl) Rd(m.ctrl + 0x38, &t); return t; }

// ---------------------------------------------------------------- driving
void PauseBrain(Member& m) {
    if (m.driving || !m.ctrl || !g_drive) return;
    void* t = ThinkOf(m);
    if (!t) return;
    m.pausedThink = t;
    Wr<void*>(m.ctrl + 0x38, nullptr);
    m.driving = true;
}
void ResumeBrain(Member& m) {
    if (!m.driving) return;
    if (m.ctrl && Present(m)) {
        void* now = nullptr;
        Rd(m.ctrl + 0x38, &now);
        if (!now) Wr<void*>(m.ctrl + 0x38, m.pausedThink);
        SafeReq(m.unit, 0, 0);   // stand
        // Squad3 2026-11-24: the brain takes over with the gun pointing ahead, not at the point it held before we drove
        // (squad_facing: at the arrival the aim snapped 180 deg behind while the body still slid on)
        float p[3];
        if (Pos(m.unit, p)) {
            float y = YawOf(m.unit) * kPi / 180.f;
            float aim[4] = {p[0] + 1000.f * sinf(y), p[1] + 150.f, p[2] + 1000.f * cosf(y), 0.f};
            for (int i = 0; i < 4; i++) Wr(m.unit + 0x1600 + i * 4, aim[i]);
        }
    }
    m.pausedThink = nullptr;
    m.driving = false;
}
void TurnToward(Member& m, float targetDeg, float dt, float degPerSec) {
    float cur = YawOf(m.unit);
    float d = targetDeg - cur;
    while (d > 180.f) d -= 360.f;
    while (d < -180.f) d += 360.f;
    float step = degPerSec * dt;
    if (d > step) d = step;
    if (d < -step) d = -step;
    SafeEuler(m.unit, (cur + d) * kPi / 180.f);
}
// one frame of "go to m.goal": 0 on the way, 1 arrived, 2 stuck (no progress for 2.5 s)
// is a unit out of your view? camera (rb::CameraIfFresh +0x50: position +0x40, target +0x60) more than 75 deg off the
// line to it (wide enough for 32:9), or more than 60 m away; no camera = in view (no fallback)
bool OutOfView(u8* u) {
    u8* cc = (u8*)rb::CameraIfFresh();
    u8* cam = nullptr;
    float c[3], t[3], p[3];
    if (!cc || !Rd(cc + 0x50, &cam) || !cam || !Pos(u, p)) return false;
    for (int i = 0; i < 3; i++) if (!Rd(cam + 0x40 + 4 * i, &c[i]) || !Rd(cam + 0x60 + 4 * i, &t[i])) return false;
    float f[3] = {t[0] - c[0], t[1] - c[1], t[2] - c[2]}, v[3] = {p[0] - c[0], p[1] + 90.f - c[1], p[2] - c[2]};
    float lf = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), lv = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (lf < 1.f || lv < 1.f) return false;
    if (lv > 6000.f) return true;
    return (f[0] * v[0] + f[1] * v[1] + f[2] * v[2]) / (lf * lv) < 0.26f;
}
bool Teleport(Member& m, const float to[3], float yawDeg);
// the last resort: stuck for SquadFallbackSeconds and out of your view -> put at `to`. true = done
// Map223 2026-12-02 (Squad12 SQ23): a shut uOm8317 door between a member and its goal. LP1's group-100 route runners
// stop at x 8216 in front of the mode-1 door (8125, 1857, -60641) once it has shut behind you and stay there (act
// 0x1400); ours were blocked by it too, then the out-of-view fallback put them past it onto the top catwalks. A door is
// shut when its base (unit y) is below the member's head height (raised doors hang 5 m up); s223's mode-1 doors only
// (the scripted lock / street doors open on the squad's own script); "between" = the xz segment
// member -> goal passes within 2.5 m of it. Our members also walked straight through a shut door (LP2's door collision
// doesn't stop them; no "blocked"): a member that comes within 1.1 m of a shut door on its way stops there and holds
// (LP1: x 8216, 0.9 m short of the door's centre). [LP1Test] SquadDoorHold=1 (0 = through it, as before).
int g_doorHold = 1;
bool ShutDoorBetween(const float p[3], const float to[3], float door[3], float within = 1e9f) {
    bool hit = false;
    for (int line = 0; line < 48 && !hit; line++)
        EachOnLine(line, [&](u8* u) {
            DWORD vt = 0;
            float d[3];
            if (!Rd(u, &vt) || vt != 0x0156C2A8 || !Alive(u) || !Rd(u + 0x30, &d[0]) || !Rd(u + 0x34, &d[1]) || !Rd(u + 0x38, &d[2]))
                return true;
            if (d[1] > p[1] + 200.f || d[1] < p[1] - 300.f) return true;   // raised (open) or on another floor
            // only s223's four mode-1 doors (LP1 records: they hang 5 m up from the load and slam shut behind you; LP1's
            // route runners wait at 8125's). The scripted doors (the walkway lock 14/0, the street door 14/1) open on the
            // squad's own script: our members' scripted routes there are left as they were.
            static const float kMode1[4][2] = {{6365, -55432}, {8125, -60641}, {6512, -60479}, {1085, -55435}};
            bool mode1 = false;
            for (auto& k : kMode1) if (fabsf(d[0] - k[0]) < 60.f && fabsf(d[2] - k[1]) < 60.f) mode1 = true;
            if (!mode1) return true;
            float sx = to[0] - p[0], sz = to[2] - p[2], L2 = sx * sx + sz * sz;
            float t = L2 > 1.f ? ((d[0] - p[0]) * sx + (d[2] - p[2]) * sz) / L2 : 0.f;
            t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
            float qx = p[0] + sx * t - d[0], qz = p[2] + sz * t - d[2];
            float mx = d[0] - p[0], mz = d[2] - p[2];
            if (qx * qx + qz * qz < 250.f * 250.f && t > 0.f && mx * mx + mz * mz < within * within) {
                memcpy(door, d, sizeof(d)); hit = true; return false;
            }
            return true;
        });
    return hit;
}
bool Fallback(Member& m, const float to[3], double now, const char* why) {
    if (g_stuckTp != 1 || !m.stuckSince || now - m.stuckSince < g_fallbackSec || !OutOfView(m.unit)) return false;
    float p[3] = {};
    Pos(m.unit, p);
    float door[3];
    if (g_doorHold && !m.vs && ShutDoorBetween(p, to, door)) {   // Map223 2026-12-02: LP1 waits in front of a shut door
        Event("member #%d stuck %.0f cm short (%s): a shut door at %.0f %.0f %.0f is in the way: no teleport (LP1 waits)",
              m.recordId, Dist3(p, to), why, door[0], door[1], door[2]);
        m.stuckSince = 0;   // no teleport through it; the goal stays (the door may open: it goes on then)
        return false;
    }
    g_fallbacks++;
    Event("FALLBACK %u: %s #%d stuck %.1f s %.0f cm short (%s), out of view: put at %.0f %.0f %.0f", g_fallbacks,
          m.vs ? "VS" : "member", m.recordId, now - m.stuckSince, Dist3(p, to), why, to[0], to[1], to[2]);
    Teleport(m, to, YawOf(m.unit));
    m.stuckSince = 0;
    return true;
}
int DriveStep(Member& m, float dt, double now) {
    float p[3];
    if (!Pos(m.unit, p)) return 0;
    // Squad3 2026-11-24: a drop (LP1 act 0x4500 off h22's ledge: the goal lies 30 m below): once it falls, no more drive,
    // so it drops about straight down as LP1's do (LP1 lands 1.5 m from the edge; running on, ours landed 7 m out on a
    // strip it couldn't leave); landed = arrived
    // (not a VS: LP1's squad VS run on while they fall off the gate platform, 18 m out in 2 s, game\LP1i / End0 runs)
    if (!m.vs && m.goal[1] < m.startY - 1000.f && p[1] < m.startY - 60.f) {   // Squad5 2026-11-25: !m.vs
        unsigned short a0 = 0;
        Rd(m.unit + 0xB78, &a0);
        if ((a0 & 0xFF) == 0 && ((a0 >> 8) == 1 || (a0 >> 8) == 2)) SafeReq(m.unit, 0, 0);
        bool still = fabsf(p[1] - m.lastY) < 1.f;
        m.lastY = p[1];
        if (still) { memcpy(m.goal, p, sizeof(p)); return 1; }
        return 0;
    }
    m.lastY = p[1];
    // Squad2 2026-11-08: a goal on a higher floor: run to the foot of the grapple spot that leads up there (3 = at it)
    const float* g = m.goal;
    m.hasSpot = false;
    if (g_anchor && !m.vs && m.goal[1] - p[1] > 250.f && now - m.spotFailAt > 8.0 && Lp1GrappleFind(p, m.goal, &m.spot)) {
        m.hasSpot = true;
        if (Dist2(p, m.spot.foot) <= 110.f) return 3;
        g = m.spot.foot;
    }
    // Squad3 2026-11-24: along a walk path on the nav mesh (LP1 walks its squad on its floors; a straight line ran into
    // walls and ended in a teleport). The path's last point is g itself: the checks below then work as before.
    bool corner = false;
    if (g_nav && !m.straight && Lp1SquadNavReady() && g[1] - p[1] <= 250.f) {   // a goal up a grapple: the grapple logic below (Squad7: !straight)
        // Squad5 2026-11-25: not while a jump is under way: a script jump (LP1 ACT 0x0400 out of the split-up pit) that
        // falls back short was planned from mid-air on the floor above (no jump step), walked into the pit wall for 6 s
        if ((!m.pathTried || Dist3(m.pathGoal, g) > 50.f) && now >= m.jumpUntil) {
            bool up = false;
            m.pathTried = true;
            memcpy(m.pathGoal, g, sizeof(m.pathGoal));
            m.pathI = 0;
            if (!Lp1SquadNavPath(p, g, &m.path, &up)) m.path.clear();
            else { g_paths++; if (m.path.size() > 1) Event("member #%d path to %.0f %.0f %.0f: %u corners", m.recordId, g[0], g[1], g[2], (unsigned)m.path.size() - 1); }
        }
        while (m.pathI + 1 < m.path.size() && Dist2(p, m.path[m.pathI].p) <= 120.f) {
            if (m.path[m.pathI].jump && now >= m.jumpUntil) {   // a take-off point: face the landing and jump (LP1 act 0x0400)
                const float* land = m.path[m.pathI + 1].p;
                SafeEuler(m.unit, atan2f(land[0] - p[0], land[2] - p[2]));
                PauseBrain(m);
                SafeReq(m.unit, 0, g_jumpAct);
                m.jumpUntil = now + 1.2;
                m.lastProgress = 0;
                Event("member #%d jumps the step at %.0f %.0f %.0f (path)", m.recordId, p[0], p[1], p[2]);
                g_jumps++;
            }
            m.pathI++;
        }
        if (m.pathI + 1 < m.path.size()) { g = m.path[m.pathI].p; corner = true; }   // a corner on the way: plain walking
    }
    float d = Dist2(p, g);
    if (corner) {}
    else if (g[1] - p[1] > 250.f) { if (d <= 300.f) return 2; }   // within 3 m of a goal on a higher floor: blocked (grapple)
    else if (d <= (m.arriveR > 0.f ? m.arriveR : m.arriveOnce > 0.f ? m.arriveOnce : g_arrive)) return m.hasSpot ? 3 : 1;   // Squad2 2026-11-08: at a spot's foot = 3 (Squad7: leg radius)
    float yaw = atan2f(g[0] - p[0], g[2] - p[2]) * 180.f / kPi;
    if (!g_drive) {   // slide: move the position, keep the brain
        float sp = (m.run ? 376.f : 150.f) * dt, f = sp < d ? sp / d : 1.f;
        float np[3] = {p[0] + (g[0] - p[0]) * f, p[1], p[2] + (g[2] - p[2]) * f};
        Wr(m.unit + 0x30, np[0]); Wr(m.unit + 0x38, np[2]);
        SafeEuler(m.unit, yaw * kPi / 180.f);
        return 0;
    }
    PauseBrain(m);
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    {   // Squad5 2026-11-25: facing away (> 100 deg): turn on the spot first. Running while turning at 540 deg/s ran a
        // 2 m loop the wrong way (the leader after his climb over the rail went 2 m north before heading south; Board)
        float e = yaw - YawOf(m.unit);
        while (e > 180.f) e -= 360.f;
        while (e < -180.f) e += 360.f;
        // (scripted moves only, 2 m or more out: following you off a ledge the goal swings behind it at the edge and it
        // turned there for good; s223_ai_grapple's walk back down)
        if (!m.vs && m.mode != kLp1SquadFollow && d > 200.f && fabsf(e) > 100.f && now >= m.jumpUntil) {
            TurnToward(m, yaw, dt, 720.f);
            if ((act & 0xFF) != 0 || (act >> 8) != 0) SafeReq(m.unit, 0, 0);
            if (m.lastProgress) m.lastProgress = now;   // turning is progress
            return 0;
        }
    }
    TurnToward(m, yaw, dt, 540.f);
    int want = m.run ? 2 : 1;
    if (now >= m.jumpUntil && ((act & 0xFF) != 0 || (act >> 8) != want)) SafeReq(m.unit, 0, want);   // Squad3: not mid-jump
    if (m.slide > 0.f && dt > 0.f && d > 1.f) {   // Squad5 2026-11-25: a VS its acts don't move (see kVsRoutes): LP1's speed
        float sp = m.slide * (m.run ? 1.8f : 1.f) * dt;
        // Squad7 2026-11-28: kinematic = from where we put it last frame, so the body's own walk act doesn't add to LP1's
        // speed and LP2's edge push-back can't hold it on the bay's rim (uVs04's 13/21 leg)
        float from[2] = {p[0], p[2]};
        if (m.kinematic && m.kinSet) { from[0] = m.kinPos[0]; from[1] = m.kinPos[1]; }
        float dx = g[0] - from[0], dz = g[2] - from[1], dd = sqrtf(dx * dx + dz * dz);
        float f = dd > 1.f ? (sp < dd ? sp / dd : 1.f) : 0.f;
        float nx = from[0] + dx * f, nz = from[1] + dz * f;
        Wr(m.unit + 0x30, nx); Wr(m.unit + 0x38, nz);
        m.kinPos[0] = nx; m.kinPos[1] = nz; m.kinSet = true;
    }
    // stuck = the unit itself hasn't moved 50 cm in 2.5 s (the goal may change every frame while following)
    if (!m.lastProgress || Dist2(p, m.progPos) > 50.f) {
        memcpy(m.progPos, p, sizeof(p));
        if (m.lastProgress && Dist2(p, m.stuckPos) > 150.f) m.stuckSince = 0;   // real progress: not stuck any more
        m.lastProgress = now;
    } else if (now - m.lastProgress > 2.5) {
        if (!m.stuckSince) { m.stuckSince = m.lastProgress; memcpy(m.stuckPos, p, sizeof(p)); }
        return 2;
    }
    return 0;
}
bool Teleport(Member& m, const float to[3], float yawDeg) {
    if (!Present(m)) return false;
    g_tpFallback++;
    bool ok = Wr(m.unit + 0x30, to[0]) && Wr(m.unit + 0x34, to[1]) && Wr(m.unit + 0x38, to[2]);
    SafeEuler(m.unit, yawDeg * kPi / 180.f);
    m.lastProgress = 0;
    return ok;
}

// ---------------------------------------------------------------- fights (Squad3 2026-11-24)
// LP2's "fire weapon slot" think command (cThink::vfunc_31 case 0x6000003E -> 0x0090F8A0, __thiscall(think; unit, slot)
// RET 8): with unit +0xD84 bit 20 (weapon ready) and the slot's weapon off its timers (+0x2104 / +0x210C <= 0) it sets
// the fire request bit (unit +0x1643 |= 1 << slot, +0x1656 = slot >> 8), or the reload request on an empty magazine,
// then runs the weapon's vtable +0x5C0. The same code as LP1's cmd 0x60000021 (0x006C54B0: unit +0xD72 / +0xD85).
// The shot goes to uCharacterBase::mShootTargetPos (+0x1600), which LP1's NPC cmd 3 n sets (target + n cm up).
float Dist3(const float a[3], const float b[3]);
using FireSlot_t = void(__fastcall*)(void* think, void* edx, u8* unit, DWORD slot);
const FireSlot_t FireSlotFn = (FireSlot_t)0x0090F8A0;
bool SafeFire(void* think, u8* u, int slot) {
    __try { FireSlotFn(think, nullptr, u, (DWORD)slot); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// cThink::vfunc_07 (0x00916A40) ticks every weapon of its unit each frame: the timer 0x00C7A790 (weapon +0x2104 -= dt)
// and the weapon's vtable +0x5C4 (both thiscall, no args). With the brain paused (our moves, our fights) nobody did:
// a member's gun stayed on its 4 s timer after the first shot (LP2w 2026-11-24: 238 fire calls, 1 shot).
using WpTick_t = void(__fastcall*)(u8* wp, void* edx);
void WeaponTick(u8* u) {
    for (int s = 0; s < 2; s++) {   // the guns only: ticking the anchor (slot 6) while we drive kept a member pinned
                                    // (squad_facing: #2 stood at z -50076 running into nothing)
        u8* wp = nullptr;
        if (!Rd(u + 0x1688 + s * 4, &wp) || !wp) continue;
        Lp2LockSnap lp2snap506;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try { ((WpTick_t)0x00C7A790)(wp, nullptr); ((WpTick_t)(*(void***)wp)[0x5C4 / 4])(wp, nullptr); } __except (Lp2LockFault(GetExceptionCode(), lp2snap506, "lp1_squad.cpp:506")) {}
    }
}
bool AliveChar(u8* u) { float l = 0.f; return u && Alive(u) && SafeLife(u, &l) && l > 0.f; }
// LP1's target list slot 3 = Akrid: the nearest awake live Akrid (category 3) within 60 m
u8* FindAkrid(const float p[3], float within) {
    u8* best = nullptr;
    float bd = within;
    for (int line = 0; line < 48; line++)
        EachOnLine(line, [&](u8* u) {
            u8 cat = 0;
            float q[3];
            if (Rd(u + 0x1F, &cat) && cat == 3 && AliveChar(u) && !Dormant(u) && Pos(u, q)) {
                float d = Dist3(p, q);
                if (d < bd) { bd = d; best = u; }
            }
            return true;
        });
    return best;
}
// Foes2 2026-12-03: LP1's own Akrid search for a trooper (cThink cmd 0x60000027 kind 3 = LP1 0x007110A0): the nearest
// live Akrid with no distance cap that is drawn and in the camera's view (cUnit +4 bits 0x800 and 0x4000, LP2's same
// 0x4800) and that the trooper can see (LP1 0x0070EA60 = LP2 uCharacterBase::canSee 0x009C4790, thiscall searcher,
// (target, searcher +0xD7C bit 1, 0), RET 0xC). FindAkrid's nearest-within-60-m made every member pick the same Akrid,
// seen or not (s223 group 30: ours 6 hits per Trilid kill, LP1 1.5; LP1 hitlog: all Trilid kills are squad rounds).
// Default OFF: with it on, ours' s223 tours broke the tutorial flow in 3 of 5 runs (troopers saw no Akrid on screen:
// 13/5 or the 14/x flags never set, group 30 never woke); LP1's tour camera / view bit need checking first (Foes2).
float g_knockSpeed = 1900.f, g_knockDecay = 1.4f, g_knockSeconds = 2.0f;   // Foes3: [LP1Test] SquadVsKnockSpeed / Decay / Seconds
int g_akridSight = 0;   // [LP1Test] SquadAkridSight (0 = FindAkrid's nearest within 60 m)
using CanSee_t = uint8_t(__fastcall*)(u8* me, void* edx, u8* tgt, DWORD flag, DWORD mode);
bool CanSee(u8* me, u8* tgt) {
    DWORD f = 0;
    Rd(me + 0xD7C, &f);
    Lp2LockSnap snap;
    __try { return ((CanSee_t)0x009C4790)(me, nullptr, tgt, (f >> 1) & 1, 0) != 0; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squad.cpp CanSee")) { return false; }
}
u8* FindAkridLp1(u8* me, const float p[3]) {
    u8* best = nullptr;
    float bd = 3.0e38f;
    for (int line = 0; line < 48; line++)
        EachOnLine(line, [&](u8* u) {
            u8 cat = 0;
            DWORD fl = 0;
            float q[3];
            if (u != me && Rd(u + 0x1F, &cat) && cat == 3 && Rd(u + 4, &fl) && (fl & 7) == 2 && (fl & 0x4800) == 0x4800 &&
                AliveChar(u) && !Dormant(u) && Pos(u, q)) {
                float d = Dist3(p, q);
                if (d < bd && CanSee(me, u)) { bd = d; best = u; }
            }
            return true;
        });
    return best;
}
u8* SquadAkrid(u8* me, const float p[3]) { return g_akridSight ? FindAkridLp1(me, p) : FindAkrid(p, 6000.f); }
bool FightActive(const Member& m, double now) { return m.fightTgt && now < m.fightUntil && AliveChar(m.fightTgt); }
float g_fireCycle = 0.109f;   // Squad7 2026-11-28: [LP1Test] SquadFireCycle (s, game time; 0 = every fire call)
// one frame of a member's fight; false = not fighting (the mode logic runs)
bool FightFrame(Member& m, float dt, double now) {
    if (!FightActive(m, now)) {
        if (m.fightTgt) {
            Event("member #%d fight over (%s): %u fire calls, %u shots requested", m.recordId,
                  AliveChar(m.fightTgt) ? "no LP1 fight command for 1 s" : "target down", m.fires, m.shots);
            m.fightTgt = nullptr;
            m.advance = 0;
            m.fightLogged = false;
            if (m.driving) ResumeBrain(m);
            if (m.mode == kLp1SquadHold) Pos(m.unit, m.goal);   // LP1: they stay where the fight left them
        }
        return false;
    }
    float p[3], t[3];
    if (!Pos(m.unit, p) || !Pos(m.fightTgt, t)) return false;
    PauseBrain(m);   // LP2's brain held the target and never fired; it would also rewrite the aim every frame
    if (m.velTgt != m.fightTgt || now - m.velAt > 0.5) {
        m.velTgt = m.fightTgt; memcpy(m.velPos, t, 12); m.velAt = now; memset(m.tgtVel, 0, 12);
    } else if (now - m.velAt >= 0.03) {
        float k = (float)(1.0 / (now - m.velAt));
        for (int i = 0; i < 3; i++) m.tgtVel[i] = (t[i] - m.velPos[i]) * k;
        memcpy(m.velPos, t, 12); m.velAt = now;
    }
    if (!m.fightLogged) {
        m.fightLogged = true;
        DWORD cls = 0;
        Rd(m.fightTgt + 0x1C, &cls);
        Event("member #%d fights 0x%08X at %.0f %.0f %.0f (%.0f m)", m.recordId, cls, t[0], t[1], t[2], Dist3(p, t) / 100.f);
    }
    float aim[4] = {t[0], t[1] + (m.aimUp < g_aimCap ? m.aimUp : g_aimCap), t[2], 0.f};   // LP2's uAk09 (scale 0.5) is lower than LP1's hit box
    for (int i = 0; i < 4; i++) Wr(m.unit + 0x1600 + i * 4, aim[i]);   // uCharacterBase::mShootTargetPos
    // the shot itself goes to mTargetPos[slot] (+0x1480 + slot * 0x10; LP2 0x009007F0 writes it, uHuman::vfunc_463 copies
    // mShootTargetPos there before it fires): the paused brain's last point was still in it, so most shots went there
    for (int s = 0; s < 2; s++) for (int i = 0; i < 4; i++) Wr(m.unit + 0x1480 + s * 0x10 + i * 4, aim[i]);
    float yaw = atan2f(t[0] - p[0], t[2] - p[2]) * 180.f / kPi;
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    // stand / walk / run, or a fall (0x0A) / landing (0x12) act that ended on the floor: with the brain paused nothing
    // takes the body out of those (LP2w: landed members stood in act 0x0A00 for the whole fight)
    bool still = fabsf(p[1] - m.fightY) < 1.5f;
    m.fightY = p[1];
    unsigned step = act >> 8;
    bool ours = (act & 0xFF) == 0 && (step <= 2 || ((step == 0x0A || step == 0x12) && still));
    if (m.advance && now < m.advanceUntil && Dist2(p, t) > 500.f) {
        TurnToward(m, yaw, dt, 540.f);
        if (ours && (act >> 8) != m.advance) SafeReq(m.unit, 0, m.advance);
    } else {
        TurnToward(m, yaw, dt, 360.f);
        if (ours && (act >> 8) != 0) SafeReq(m.unit, 0, 0);
    }
    if (m.fireSlot >= 0) {
        m.fires++;
        unsigned char before = 0, after = 0;
        Rd(m.unit + 0x1643, &before);
        // Squad7 2026-11-28: LP1's cmd 0x60000021 (0x006C54B0) only fires when the gun is off its cycle, LP1 MG 0.109 s
        // (Tough3). LP1's fight loop asks every frame of its fire window; ours fired on nearly every one of them (59 rounds
        // in ~2.2 s once the Akrid stood still, LP1 ~13 hits/s): at most one round per SquadFireCycle per member.
        if (g_fireCycle > 0.f && m.lastShotAt && now - m.lastShotAt < g_fireCycle - 0.004) { m.fireSkips++; m.fireSlot = -1; return true; }
        if (m.pausedThink && SafeFire(m.pausedThink, m.unit, m.fireSlot)) {
            Rd(m.unit + 0x1643, &after);
            if (after & (1 << (m.fireSlot & 7))) {
                m.shots++; m.lastShotAt = now;
                ShotRec r = {};
                r.seq = ++g_shotSeq; r.t = now; r.id = m.recordId;
                Rd(m.fightTgt + 0x1C, &r.cls);
                memcpy(r.from, p, 12); memcpy(r.tgt, t, 12); memcpy(r.vel, m.tgtVel, 12); memcpy(r.aim, aim, 12);
                _snprintf_s(r.unit, _TRUNCATE, "%p", m.fightTgt);
                g_shotLog.push_back(r);
                if (g_shotLog.size() > 4000) g_shotLog.erase(g_shotLog.begin(), g_shotLog.begin() + 1000);
            }
        }
        m.fireSlot = -1;
    }
    return true;
}

// ---------------------------------------------------------------- the squad VS's LP1 route (Squad3 2026-11-24)
// LP1's two squad VS run cThinkNpcVs08 (script 0x00C7517C) / cThinkNpcVs04 (0x00C74BB0); their move points are the
// constants in cThinkNpcVs08::vfunc_22 0x006E2930 / cThinkNpcVs04::vfunc_22 0x006E1B70 (cmd 1 n). VS conditions
// (cThinkNpcVs::vfunc_21 0x006E2810): 0 near the move target, 1 = flag 11/b, 2 = flag 13/b. Both scripts:
//   wait 13/21 (cScr223: 13/6 + 3 s) -> walk to point 0 (above the gate; real LP1 game\LP1u: uVs08 at 297 1722 -53096,
//   uVs04 at 688 1722 -53413 when you board yours);
//   wait 13/8 (the gate rises after you board) -> run to point 1, then point 2 (uVs08 runs, uVs04 walks): the "Moving
//   to intercept!" run out of the gate (LP1: both start ~1 s after 13/8, uVs08 stops at 2505 72 -49425, uVs04 at
//   3132 77 -51476);
//   then wait 11/5 and 13/26 and fight Green Eye (their fight dashes are not ported: LP2's VS brain fights).
// We drive the VS like a member (brain paused, LP2 walk / run acts, the walk path) and give the brain back after.
struct VsLeg { float p[3]; bool run; };
// slide: the uVs08 stand-in is LP2's uVs00, whose walk / run acts barely move it without a pilot's stick (Squad5
// 2026-11-25, LP2w: 0.5 m/s, in the bay not at all), so we move it at LP1's speeds (game\LP1i: uVs08 walks 4.7 m/s,
// runs ~8.5 m/s) with its walk / run motion playing; it walks off the bay's 4.76 m drop and falls as LP1's does.
// Squad7 2026-11-28: uVs04's 13/21 leg. Real LP1 (Squad5's LP1i trace, work\scratch\squad5\lp1_vsdrop.jsonl): from its
// park (694, 2198, -54210) it walks (act 0x1300) straight north at ~150 cm/s (x within 678..712), walks off the bay's
// 4.76 m drop at z ~-53660 (4.1 s), lands on the 1722 platform and stops at (689, 1722, -53411) 5.3 s after 13/21.
// Ours walked its nav path, which knows no way down the drop: west along the bay edge to the ramp at x ~236. Now that leg
// is straight (no path), slid from our own last position at LP1's 150 cm/s (pt0Slide; its walk act plays, the act's
// own step doesn't add) and ends within 10 cm of LP1's stop. The other legs are unchanged.
// End9 2026-12-08 (parity s223-EN08): uVs04's 13/8 legs. Real LP1 (Squad12's ending tour, lp1ref views s223_end):
// it runs from its stop (689, -53411) north through the risen gate (uOm8318 at 476, 1745, -52660), drops off the 1722
// floor and is down at (555, 56, -51430) (snap e1), then walks straight east to its stand (3137, 77, -51476, snap e2),
// where it is at 13/26 (LP1n end_b 3179, -51217) right in the Green Eye's lunge path (foot shape 0.33 s later). Ours took
// the walk mesh's path: west along the gate wall to x 235, where the VS body (moved by its own acts) stuck against the
// wall at z -52865 (13/8 + 60 s, LP2g) or, out of view, was put at point 1 by the fallback; the next leg's path then went
// round north-east to x 5890 and the uVs04 stood 26 m east of LP1's stand at 13/26: no foot shape reached it, no hit, no
// push. Now its 13/8 legs are straight (no path, as LP1's), the first one through a point just past the gate's middle.
// [LP1Test] SquadVs04Straight=1 (0 = the walk mesh's paths, before).
struct VsRoute { int recordId; VsLeg pt0; VsLeg out[2]; float slide; float pt0Slide; float pt0Arrive; bool outStraight; float via[3]; };
const VsRoute kVsRoutes[] = {
    {5, {{254.f, 1721.f, -53100.f}, false}, {{{1500.f, 69.f, -49606.f}, true}, {{2510.f, 63.f, -49235.f}, true}}, 470.f, 0.f, 0.f, false, {0.f, 0.f, 0.f}},    // uVs08
    {7, {{689.f, 1722.f, -53411.f}, false}, {{{670.f, 67.f, -50647.f}, true}, {{3184.f, 56.f, -51500.f}, false}}, 0.f, 150.f, 10.f, true, {476.f, 56.f, -52000.f}},  // uVs04 (via: past the gate, below the drop: a goal up on 1722 read as 'up a grapple')
};
int g_vs04Straight = -1;   // [LP1Test] SquadVs04Straight (End9)
int g_vs04Hold = -1;       // [LP1Test] SquadVs04Hold (End9 2026-12-10)
bool Vs04Hold() {
    if (g_vs04Hold < 0) g_vs04Hold = GetPrivateProfileIntW(L"LP1Test", L"SquadVs04Hold", 1, (g_gameDir + L"\\LPC.ini").c_str());
    return g_vs04Hold != 0;
}
bool OutStraight(const VsRoute* r) {
    if (g_vs04Straight < 0) g_vs04Straight = GetPrivateProfileIntW(L"LP1Test", L"SquadVs04Straight", 1, (g_gameDir + L"\\LPC.ini").c_str());
    return r && r->outStraight && g_vs04Straight;
}
int g_vsRoute = 1;   // [LP1Test] SquadVsRoute
// Squad12 2026-12-02 (parity s223-SQ13): the squad VS's own fight after 13/26 (LP1 work\scratch\squad3\vs_scripts.txt;
// points: cThinkNpcVs08::vfunc_22 0x006E2930 constants; same teleport tour LP1x / ours, work\scratch\squad12\end_tour1\).
// LP1 uVs08 (0x00C74F60): search + pick the Akrid in target slot 3, then per step: move target = point[reg1] (cmd 0xB),
// ACTW 0x1B00 (dash there), hold reg2 frames (C74C90: firing slots 0 + 1 aimed +500 cm unless cond 3; C74C30: not),
// ACT 0x8400, then stand reg2' frames (C74DB0 firing / C74DEC not). Intro 4, 8, 6, 7, 4, then 5, 6, 5, 4 forever. LP1x:
// dashes across the hall x 539..4611 every 3-6 s. LP1 uVs04 (0x00C74A30): pick, fire, 30 frames walking back from the
// target (cThink cmd 0x60000002 0x800 = 180 deg off the line to it), then 2-4 rounds of (fire, 10 frames back, fire,
// 10 frames to the side 90 / 270 deg at random), ACT 0xB00; forever. LP1x: walks in an ~8 m patch facing Green Eye.
// Ours handed both back to LP2's VS brain: uVs04 stood, uVs08 stood 15 s then went off west.
int g_vsFight = -1;   // [LP1Test] SquadVsFight
void StartMove(Member& m, const float goal[3], bool run);
struct VfStep { int pt; int hold; bool holdFire; int stand; bool standFire; };
const float kVs08Pts[9][3] = {{254, 1721, -53100}, {1500, 69, -49606}, {2510, 63, -49235}, {2600, 63, -52000},
                              {100, 90, -48800}, {3000, 90, -48800}, {5500, 90, -48800}, {1800, 56, -50000}, {4000, 56, -50000}};
const VfStep kVs08Intro[] = {{4, 40, false, 10, false}, {8, 40, false, 5, true}, {6, 50, false, 120, true}, {7, 60, true, 50, false},
                             {4, 40, false, 10, true}};
const VfStep kVs08Loop[] = {{5, 40, true, 90, true}, {6, 50, true, 90, true}, {5, 40, true, 60, true}, {4, 60, true, 90, true}};
void VsFire(Member& m, u8* tgt) {   // LP1 C74BE0: aim +500 cm, fire slot 0, aim +500 cm, fire slot 1 (the gun's own cycle gates it)
    float t[3];
    if (!tgt || !Pos(tgt, t) || !m.pausedThink) return;
    float aim[4] = {t[0], t[1] + 500.f, t[2], 0.f};
    for (int i = 0; i < 4; i++) Wr(m.unit + 0x1600 + i * 4, aim[i]);
    for (int s = 0; s < 2; s++) for (int i = 0; i < 4; i++) Wr(m.unit + 0x1480 + s * 0x10 + i * 4, aim[i]);
    for (int s = 0; s < 2; s++) {
        unsigned char before = 0, after = 0;
        Rd(m.unit + 0x1643, &before);
        if (SafeFire(m.pausedThink, m.unit, s)) { Rd(m.unit + 0x1643, &after); if ((after & ~before) & (1 << s)) m.vfShots++; }
    }
}
// one frame of the fight; true = it owns the VS this frame
bool VsFightFrame(Member& m, float dt, double now) {
    if (g_vsFight < 0) g_vsFight = GetPrivateProfileIntW(L"LP1Test", L"SquadVsFight", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_vsFight || (m.recordId != 5 && m.recordId != 7)) return false;
    float p[3];
    if (!Pos(m.unit, p)) return false;
    if (now < m.knockUntil) {   // Foes3: LP1's (3, 3) push after a heavy hit; the fight program waits for it
        float sp = m.knockSpeed * dt;
        m.knockSpeed *= expf(-dt * g_knockDecay);
        if (sp > 0.f) { Wr(m.unit + 0x30, p[0] + m.knockDir[0] * sp); Wr(m.unit + 0x38, p[2] + m.knockDir[1] * sp); }
        m.vsMoving = false;
        return true;
    }
    u8* tgt = FindAkrid(p, 10000.f);
    if (!m.vf) {
        m.vf = true; m.vfStep = 0; m.vfPhase = 0; m.vfUntil = 0; m.vsMoving = false;
        PauseBrain(m);
        WeaponTick(m.unit);
        Event("VS #%d (LP1 %s): 13/26: LP1's fight program starts (target %p)", m.recordId, m.recordId == 5 ? "uVs08" : "uVs04", tgt);
    }
    if (!m.driving) PauseBrain(m);
    WeaponTick(m.unit);
    float t[3] = {};
    bool hasT = tgt && Pos(tgt, t);
    float toT = hasT ? atan2f(t[0] - p[0], t[2] - p[2]) * 180.f / kPi : YawOf(m.unit);
    if (m.recordId == 5) {   // uVs08: dash / hold / stand over its points
        const int nIntro = (int)(sizeof(kVs08Intro) / sizeof(kVs08Intro[0])), nLoop = (int)(sizeof(kVs08Loop) / sizeof(kVs08Loop[0]));
        const VfStep& st = m.vfStep < nIntro ? kVs08Intro[m.vfStep] : kVs08Loop[(m.vfStep - nIntro) % nLoop];
        if (m.vfPhase == 0) {   // ACTW 0x1B00: the dash
            if (!m.vsMoving) {
                m.slide = 900.f; m.straight = m.kinematic = true; m.kinSet = false; m.arriveR = 150.f;
                StartMove(m, kVs08Pts[st.pt], true);
                m.pathTried = false; m.vsMoving = true; m.vfUntil = now + 6.0;
            }
            int r = DriveStep(m, dt, now);
            if (r == 1 || r == 2 || now > m.vfUntil) {
                m.vsMoving = false; m.straight = m.kinematic = false; m.arriveR = 0.f; m.slide = 0.f;
                SafeReq(m.unit, 0, 0);
                m.vfPhase = 1; m.vfUntil = now + st.hold / 30.0;
            }
        } else {
            TurnToward(m, toT, dt, 180.f);
            bool fire = m.vfPhase == 1 ? st.holdFire : st.standFire;
            if (fire && hasT) VsFire(m, tgt);
            if (now >= m.vfUntil) {
                if (m.vfPhase == 1) { m.vfPhase = 2; m.vfUntil = now + st.stand / 30.0; }   // ACT 0x8400, then stand
                else { m.vfPhase = 0; m.vfStep++; }
            }
        }
    } else {   // uVs04: strafe segments facing the target
        // phase 0 = 30 frames back; then rounds: 1 = 10 back, 2 = 10 to the side; 3 = end (ACT 0xB00) -> 0
        if (now >= m.vfUntil) {
            if (m.vfPhase == 0 && m.vfUntil > 0) { m.vfPhase = 1; m.vfRounds = 2 + rand() % 3; }
            else if (m.vfPhase == 1) m.vfPhase = 2;
            else if (m.vfPhase == 2) { m.vfPhase = --m.vfRounds > 0 ? 1 : 3; }
            else if (m.vfPhase == 3) m.vfPhase = 0;
            float seg = m.vfPhase == 0 ? 1.0f : m.vfPhase == 3 ? 0.5f : 0.333f;
            m.vfUntil = now + seg;
            float dir = toT + 180.f;   // 0x800: away from the target
            if (m.vfPhase == 2) dir = toT + ((rand() & 1) ? 90.f : 270.f);
            if (m.vfPhase == 3) { m.vsMoving = false; SafeReq(m.unit, 0, 0); }
            else {
                float r = dir * kPi / 180.f, d = 150.f * seg;
                float g[3] = {p[0] + sinf(r) * d, p[1], p[2] + cosf(r) * d};
                m.slide = 150.f; m.straight = m.kinematic = true; m.kinSet = false; m.arriveR = 20.f;
                StartMove(m, g, false);
                m.pathTried = false; m.vsMoving = true;
            }
            if (hasT) VsFire(m, tgt);   // C74990 at each segment's start
        }
        if (m.vsMoving) { int r = DriveStep(m, dt, now); if (r == 1 || r == 2) m.vsMoving = false; }
        TurnToward(m, toT, dt, 180.f);
    }
    if (now - m.vfLog > 10.0) {
        m.vfLog = now;
        Event("VS #%d fight: step %d phase %d at %.0f %.0f %.0f, %u shots", m.recordId, m.vfStep, m.vfPhase, p[0], p[1], p[2], m.vfShots);
    }
    return true;
}
void StartMove(Member& m, const float goal[3], bool run);
void VsFrame(Member& m, float dt, double now) {
    if (!g_vsRoute || g_stage != "s223") return;
    const VsRoute* r = nullptr;
    for (auto& x : kVsRoutes) if (x.recordId == m.recordId) r = &x;
    if (!r) return;
    // the leg the flags ask for: 0 none, 1 point 0, 2 out point 1, 3 out point 2, 4 done
    int want = Lp1MissionTest(13, 8) ? 2 : Lp1MissionTest(13, 21) ? 1 : 0;
    if ((want == 1 && m.vsLeg == 0) || (want == 2 && m.vsLeg < 2)) {
        m.vsLeg = want;
        m.slide = r->slide;
        const VsLeg& l = m.vsLeg == 1 ? r->pt0 : r->out[m.vsLeg - 2];
        bool own = m.vsLeg == 1 && r->pt0Slide > 0.f;   // Squad7 2026-11-28: uVs04's straight walk off the bay drop
        if (own) m.slide = r->pt0Slide;
        m.straight = m.kinematic = own;
        m.kinSet = false;
        m.arriveR = own ? r->pt0Arrive : 0.f;
        // End9 2026-12-08: uVs04's 13/8 legs straight, the first through the gate's middle (see kVsRoutes)
        m.vsVia = m.vsLeg == 2 && OutStraight(r) && (r->via[0] != 0.f || r->via[2] != 0.f);
        // (kinematic at LP1's walk speed, x 1.8 running, as its 13/21 leg: LP2's uVs04 body runs wide loops round a goal
        // under our steering (LP2g: orbits 10-15 m round point 1 for 40 s) and the gate wall held it 9 m short)
        if (m.vsLeg >= 2 && OutStraight(r)) { m.straight = m.kinematic = true; m.kinSet = false; m.slide = r->pt0Slide; }
        if (m.vsVia) m.arriveR = 250.f;
        StartMove(m, m.vsVia ? r->via : l.p, l.run);
        m.pathTried = false;
        m.vsMoving = true;
        m.vsLegAt = now;
        Event("VS #%d (LP1 %s) %s to %.0f %.0f %.0f (LP1 cThinkNpcVs script, %s)%s", m.recordId, m.recordId == 5 ? "uVs08" : "uVs04",
              l.run ? "runs" : "walks", l.p[0], l.p[1], l.p[2], m.vsLeg == 1 ? "13/21" : "13/8: moving to intercept",
              m.vsVia ? ", straight, through the gate first" : m.straight && m.vsLeg >= 2 ? ", straight" : "");
    }
    if (m.vsLeg >= 2 && Lp1MissionTest(13, 26) && VsFightFrame(m, dt, now)) return;   // Squad12 2026-12-02: LP1's fight after 13/26
    if (!m.vsMoving) return;
    int s = DriveStep(m, dt, now);
    // blocked (often by the other VS on the same way): keep at it for up to 25 s per leg, planning again each time
    if (s == 2 && Fallback(m, m.goal, now, "VS route")) s = 1;   // Squad3 2026-11-24: the last resort (out of view)
    else if (s == 2 && (now - m.vsLegAt < 25.0 || g_stuckTp == 1)) { m.replans++; m.pathTried = false; m.lastProgress = 0; return; }
    if (s == 1 || s == 2) {
        float p[3] = {};
        Pos(m.unit, p);
        Event("VS #%d %s at %.0f %.0f %.0f", m.recordId, s == 1 ? "arrived" : "blocked, stops", p[0], p[1], p[2]);
        m.replans = 0;
        m.straight = m.kinematic = false;   // Squad7 2026-11-28: only the 13/21 leg of uVs04
        m.arriveR = 0.f;
        if (m.vsLeg >= 2 && OutStraight(r)) { m.straight = m.kinematic = true; m.kinSet = false; m.slide = r->pt0Slide; }   // End9 2026-12-08: its 13/8 legs (kVsRoutes)
        if (m.vsVia) {   // End9: past the gate: on to point 1
            m.vsVia = false;
            StartMove(m, r->out[0].p, r->out[0].run);
            m.pathTried = false;
            m.vsLegAt = now;
            Event("VS #%d through the gate, %s on to %.0f %.0f %.0f", m.recordId, r->out[0].run ? "runs" : "walks", r->out[0].p[0],
                  r->out[0].p[1], r->out[0].p[2]);
            return;
        }
        if (m.vsLeg == 2) {   // on to point 2
            m.vsLeg = 3;
            StartMove(m, r->out[1].p, r->out[1].run);
            m.pathTried = false;
            m.vsLegAt = now;
            Event("VS #%d %s on to %.0f %.0f %.0f", m.recordId, r->out[1].run ? "runs" : "walks", r->out[1].p[0], r->out[1].p[1], r->out[1].p[2]);
            return;
        }
        if (m.vsLeg == 3) m.vsLeg = 4;
        m.vsMoving = false;
        if (m.vsLeg == 1) { SafeReq(m.unit, 0, 0); return; }   // Squad5 2026-11-25: LP1 waits at point 0 for 13/8 (LP2's brain walked it 4.6 m on)
        // End9 2026-12-10 (s223-EN08): LP1's uVs04 stands still at its stand from arrival to 13/26 (End0's LP1 run 4: there
        // at +28 s, act 0 / 0x01000001 until 13/26 at +55 s, the player in the hall the whole time). LP2's brain, resumed
        // here, walked it on toward the player (8 m by 13/26, out of the Green Eye's lunge path). Held as at point 0;
        // VsFightFrame takes it at 13/26. [LP1Test] SquadVs04Hold=1 (0 = resume the brain, before).
        if (m.vsLeg == 4 && m.recordId == 7 && OutStraight(r) && Vs04Hold()) { SafeReq(m.unit, 0, 0); return; }
        ResumeBrain(m);
    }
}

// LP1's squad kills the tutorial Akrid in 5.8 s of fire (real LP1 game\LP1i: life 7500 -> 0, ~59 rounds, 127 per round,
// 1.7 % of its life a round). LP2's uWp30 rounds take ~0.4 % of LP2's uAk09 (life 2000) each, so the same LP1 fight
// lasted 18 s here. [LP1Test] SquadDamageScale (default 4.5) multiplies the life a squad target loses while the squad
// is shooting at it (a member's round went out in the last 0.4 s); 1 = LP2's damage. Only targets of LP1 script fights.
// Squad10 2026-11-29: both off by default now (SquadDamageScale 1, SquadDamage 0). Since Tough / Tough5 (lp1_tough.cpp,
// lp1_toughness.ini) every hit on an LP1-stage enemy is already LP1's / 10 on LP1's life / 10: uAk09 750, MG body 10
// with LP1's distance falloff (5.3-7.1 at 18-30 m = LP1 58-75), the back weak spot x5 (29-35 = LP1 356-467). This
// layer then turned every squad hit into 127 / 7500 of the life (a body hit 12.7 = LP1 127, twice LP1's 58-75 at
// that range; weak spot rounds 3 x 12.7): the tutorial Akrid died 1.5-2x faster than in LP1 (LP1 hitlog, LP1x:
// 53 hits, 12 weak = 5035 + 41 body = 2495, 5.5 s of fire). Kept as switches for old comparisons.
float g_dmgScale = 1.f;
std::map<u8*, float> g_tgtLife;
// Squad4 2026-11-24: [LP1Test] SquadDamage=1 (default): a squad round that hits takes LP1's share of the target's life,
// SquadRoundLp1 (127, LP1's round on its uAk09) / the class's LP1 life, of the unit's CURRENT max life (+0x18D4). So
// hits-to-kill are LP1's (7500 / 127 = 59 rounds) whatever LP2's round does and whatever life Akfix's / Tough's
// toughness table (lp1_tough.cpp) gives the unit: nothing stacks. A life drop while the squad fired counts as
// round(drop / the smallest drop seen on that target) rounds (1..3: rounds landing in the same frame). Classes without
// an LP1 life here keep SquadDamageScale. SquadDamage=0 = SquadDamageScale for all (Squad3's way).
int g_dmgLp1 = 0;   // Squad10 2026-11-29: default 0 (see g_dmgScale)
float g_roundLp1 = 127.f;
std::map<u8*, float> g_tgtMinDrop;
unsigned g_lp1Rounds;
float Lp1LifeOf(u8* t) {   // LP1 class lives (Parity's LP1 snapshots, Akfix's lp1_toughness.py)
    const char* c = "";
    __try { c = EnemyClassName(t); } __except (EXCEPTION_EXECUTE_HANDLER) { c = ""; }
    static const struct { const char* c; float life; } k[] = {{"uAk09", 7500.f}, {"uAk00", 18000.f}, {"uAk0D", 1500.f}, {"uAk0E", 1500.f}, {"uAk0B", 180.f}};
    for (auto& x : k) if (c && strcmp(c, x.c) == 0) return x.life;
    return 0.f;
}
using SetLife_t = void(__fastcall*)(u8* self, void* edx, float life);   // uCharacterBase::setLife 0x009B6FA0, RET 4
bool SafeSetLife(u8* u, float v) {
    Lp2LockSnap lp2snap669;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetLife_t)0x009B6FA0)(u, nullptr, v); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap669, "lp1_squad.cpp:669")) { return false; }
}
void FightDamage(double now) {
    if (g_dmgScale == 1.f && !g_dmgLp1) return;
    for (auto& m : g_m) {
        if (!m.fightTgt || !FightActive(m, now)) continue;
        u8* t = m.fightTgt;
        float life = 0.f;
        if (!SafeLife(t, &life)) continue;
        auto it = g_tgtLife.find(t);
        if (it == g_tgtLife.end()) { g_tgtLife[t] = life; continue; }
        float last = it->second;
        if (life < last && last > 0.f) {
            bool squadShot = false;
            for (auto& o : g_m) if (o.fightTgt == t && now - o.lastShotAt < 0.4) squadShot = true;
            float lp1Life = squadShot && g_dmgLp1 ? Lp1LifeOf(t) : 0.f, maxL = 0.f;
            if (lp1Life > 0.f && Rd(t + 0x18D4, &maxL) && maxL > 0.f) {   // Squad4: LP1's rounds
                float drop = last - life, &mn = g_tgtMinDrop[t];
                if (mn <= 0.f || drop < mn) mn = drop;
                int rounds = (int)floorf(drop / mn + 0.5f);
                if (rounds < 1) rounds = 1;
                if (rounds > 3) rounds = 3;
                float nl = last - rounds * maxL * g_roundLp1 / lp1Life;
                if (nl < 0.f) nl = 0.f;
                if (SafeSetLife(t, nl)) life = nl;
                g_lp1Rounds += rounds;
            } else if (squadShot && g_dmgScale != 1.f) {
                float nl = life - (g_dmgScale - 1.f) * (last - life);
                if (nl < 0.f) nl = 0.f;
                if (SafeSetLife(t, nl)) life = nl;
            }
        }
        it->second = life;
    }
}

// ---------------------------------------------------------------- grapple (LP2's scripted anchor shot)
// A goal on a higher level than the member can walk to: LP2's own anchor (grapple). The wire is fired at the goal
// (a little above it: the shot sticks on the ledge / wall it meets first), LP2 reels the human up to where it stuck, and
// once it hangs there (mStatus 0x800000 without 0x400000, within 3.5 m of the hit) we put it on the ledge at `land`
// (LP2's own climb-over step 0x49 needs the player brain's ledge data and left it stuck in LP1 geometry), take the wire
// back and give the brain back. If the shot doesn't stick within reach, AnchorStep says so and the caller teleports.
bool StartAnchor(Member& m, const float aim[3], const float land[3], double now) {
    if (!g_anchor || !Present(m) || m.vs) return false;
    PauseBrain(m);
    if (Lp1SqGrapAnim()) Lp1SqGrapAim(m.unit, m.recordId, aim, now);   // Board 2026-11-25: LP1 aims 0.4 s, then fires
    else if (!SafeAnchorShoot(m.unit, aim)) { ResumeBrain(m); return false; }
    m.anchoring = true;
    m.anchorAt = now;
    m.anchorSeen = 0;
    memcpy(m.anchorTgt, aim, sizeof(m.anchorTgt));
    memcpy(m.anchorLand, land, sizeof(m.anchorLand));
    Pos(m.unit, m.anchorFrom);
    m.anchorMaxY = m.anchorFrom[1];
    m.anchorRiseAt = now;
    Event("member #%d grapples: anchor at %.0f %.0f %.0f from %.0f %.0f %.0f", m.recordId, aim[0], aim[1], aim[2],
          m.anchorFrom[0], m.anchorFrom[1], m.anchorFrom[2]);
    return true;
}
bool AnchorHit(Member& m, float hit[3]) {
    u8* w = nullptr;
    return Rd(m.unit + 0x1688 + 6 * 4, &w) && w && Rd(w + 0x2210, &hit[0]) && Rd(w + 0x2214, &hit[1]) && Rd(w + 0x2218, &hit[2]);
}
float Dist3(const float a[3], const float b[3]) { float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2]; return sqrtf(dx * dx + dy * dy + dz * dz); }
// 0 still going, 1 on the ledge, 2 failed (the caller falls back to a teleport to anchorLand)
int AnchorStep(Member& m, double now) {
    Lp1SqGrapTrace(m.unit, m.recordId, now);   // Board 2026-11-25
    if (Lp1SqGrapFinishing(m.unit)) {         // Board 2026-11-25: hang + climb over (LP1 0x2600 / 0x2800), then on
        if (!Lp1SqGrapFinishStep(m.unit, now)) return 0;
        Lp1SqGrapForget(m.unit);
        m.anchoring = false;
        SafeReq(m.unit, 0, 0);
        ResumeBrain(m);
        m.lastProgress = 0;
        return 1;
    }
    int pre = Lp1SqGrapPreStep(m.unit, now);   // Board 2026-11-25: 1 aiming, 2 fired now, 3 shot faulted, 4 at the rim
    if (pre == 1) return 0;
    if (pre == 2 || pre == 3) {
        m.anchorAt = pre == 2 ? now : now - 10.0;
        Pos(m.unit, m.anchorFrom);
        m.anchorMaxY = m.anchorFrom[1];
        m.anchorRiseAt = now;
    }
    DWORD st = 0;
    Rd(m.unit + 0xCC0, &st);
    float p[3] = {}, hit[3] = {};
    Pos(m.unit, p);
    bool stuck = (st & 0x800000) != 0, reeling = (st & 0x400000) != 0;
    if (stuck) m.anchorSeen |= 1;
    double age = now - m.anchorAt;
    int result = 0;
    const char* why = "";
    if (p[1] > m.anchorMaxY + 5.f) { m.anchorMaxY = p[1]; m.anchorRiseAt = now; }
    float need = m.anchorLand[1] - m.anchorFrom[1], rose = m.anchorMaxY - m.anchorFrom[1];
    AnchorHit(m, hit);
    if ((stuck && age > 0.3 && now - m.anchorRiseAt > 0.25 && rose > 120.f) || pre == 4) {   // reeled up as far as it goes (Board: || at the rim)
        if (rose >= 0.5f * need) result = 1;
        else { result = 2; why = "the wire stuck too low"; }
    } else if (age > 4.0) { result = 2; why = stuck ? "still not up after 4 s" : "the wire didn't stick"; }
    else if (age > 1.5 && !stuck) { result = 2; why = "the wire didn't stick"; }
    if (!result) return 0;
    if ((st & 0xC00000) && !(result == 1 && Lp1SqGrapAnim())) SafeAnchorReturn(m.unit);   // Board: LP1 hangs on the wire
    // Squad8 2026-11-28: LP1's own shot (ACT 0x2500 from where it stood): it climbs over where the wire hit, 1.4 m on in the
    // shot's direction (LP1 s223 leader: hang 16468 882 -48450 -> on the walkway 16331 940 -48457), at the goal's floor, on
    // the line to its move target and never past it (a wire over the rim hit the wall behind the walkway, and 1.4 m past
    // that he climbed into the wall and fell: LP2w 12:2x, NpcShotUp 150)
    if (result == 1 && m.lp1Shot && (hit[0] != 0.f || hit[2] != 0.f)) {
        float dx = m.goal[0] - m.anchorFrom[0], dz = m.goal[2] - m.anchorFrom[2], l = sqrtf(dx * dx + dz * dz);
        if (l > 1.f) {
            float hx = hit[0] - m.anchorFrom[0], hz = hit[2] - m.anchorFrom[2];
            float along = (hx * dx + hz * dz) / l + 140.f;   // the hit's distance along the line, + 1.4 m
            if (hit[1] > m.goal[1] - 20.f || along > l) along = l;   // over the rim, or past the target: the target
            m.anchorLand[0] = m.anchorFrom[0] + dx / l * along;
            m.anchorLand[2] = m.anchorFrom[2] + dz / l * along;
            m.anchorLand[1] = m.goal[1];
        }
        Event("member #%d: LP1's wire hit %.0f %.0f %.0f: climbs over onto %.0f %.0f %.0f", m.recordId, hit[0], hit[1], hit[2],
              m.anchorLand[0], m.anchorLand[1], m.anchorLand[2]);
    }
    if (result == 1 && Lp1SqGrapAnim()) {   // Board 2026-11-25: LP1 hangs and climbs over the rim instead of a placement
        float to[3] = {m.anchorLand[0], m.anchorLand[1] + 20.f, m.anchorLand[2]};
        Event("member #%d grappled up in %.1f s (wire at %.0f %.0f %.0f) -> climbs onto %.0f %.0f %.0f", m.recordId, age,
              hit[0], hit[1], hit[2], to[0], to[1], to[2]);
        Lp1SqGrapFinishBegin(m.unit, m.recordId, to, now);
        return 0;
    }
    Lp1SqGrapForget(m.unit);
    m.anchoring = false;
    if (result == 1) {
        float yaw = atan2f(m.anchorLand[0] - p[0], m.anchorLand[2] - p[2]) * 180.f / kPi;
        float to[3] = {m.anchorLand[0], m.anchorLand[1] + 20.f, m.anchorLand[2]};
        Teleport(m, to, yaw);
        g_tpFallback--;   // Squad3 2026-11-24: the climb-over placement after a real grapple, not a fallback
        SafeReq(m.unit, 0, 0);
        Event("member #%d grappled up in %.1f s (wire at %.0f %.0f %.0f) -> on the ledge at %.0f %.0f %.0f", m.recordId, age,
              hit[0], hit[1], hit[2], to[0], to[1], to[2]);
    } else {
        Event("member #%d grapple failed after %.1f s (%s) at %.0f %.0f %.0f", m.recordId, age, why, p[0], p[1], p[2]);
    }
    ResumeBrain(m);
    m.lastProgress = 0;
    return result;
}
// should a blocked member grapple to `goal` instead of giving up? (goal higher than it can walk, within the wire's reach)
bool WantsAnchor(Member& m, const float p[3], const float goal[3], double now) {
    return g_anchor && !m.vs && goal[1] - p[1] > 250.f && (Dist3(p, goal) < 2200.f || m.hasSpot) && now - m.lastAnchor > 3.0;   // Squad2 2026-11-08: || hasSpot
}
bool TryAnchor(Member& m, const float goal[3], double now) {
    // aim above the ledge, a little ahead of us towards the goal (we're blocked by its wall): the wire sticks on the wall
    // near its top, or at the aim point in the air above the ledge, and LP2 reels us up to it
    float p[3];
    if (!Pos(m.unit, p)) return false;
    if (m.hasSpot && Dist2(p, m.spot.foot) <= 160.f) {   // Squad2 2026-11-08: at a grapple spot's foot: wire to its rim
        m.lastAnchor = now;
        Event("member #%d at grapple spot %d (%d cm up): wire to its rim", m.recordId, m.spot.n, m.spot.height);
        m.viaSpot = StartAnchor(m, m.spot.aim, m.spot.land, now);
        if (!m.viaSpot) m.spotFailAt = now;
        return m.viaSpot;
    }
    float dx = goal[0] - p[0], dz = goal[2] - p[2], l = sqrtf(dx * dx + dz * dz);
    if (l < 50.f) { float y = YawOf(m.unit) * kPi / 180.f; dx = sinf(y); dz = cosf(y); l = 1.f; }
    float ahead = l < 250.f ? (l < 120.f ? 120.f : l) : 250.f;
    float aim[3] = {p[0] + dx / l * ahead, goal[1] + 60.f, p[2] + dz / l * ahead};
    m.lastAnchor = now;
    return StartAnchor(m, aim, goal, now);
}

// ---------------------------------------------------------------- your trail (walkable, connected): following
struct Crumb { float p[3]; double t; };
Crumb g_trail[96];
int g_trailHead, g_trailCount, g_steady;
double g_lastSample;
float g_lastSampleY;
void SampleTrail(u8* me, double now) {
    float p[3];
    if (!Pos(me, p) || now - g_lastSample < 0.25) return;
    g_steady = fabsf(p[1] - g_lastSampleY) < 10.f ? g_steady + 1 : 0;   // not jumping or falling
    g_lastSample = now;
    g_lastSampleY = p[1];
    if (g_steady < 2) return;
    if (g_trailCount) {
        const Crumb& last = g_trail[(g_trailHead + 95) % 96];
        if (Dist2(last.p, p) < 120.f) return;
    }
    Crumb& c = g_trail[g_trailHead];
    memcpy(c.p, p, sizeof(p));
    c.t = now;
    g_trailHead = (g_trailHead + 1) % 96;
    if (g_trailCount < 96) g_trailCount++;
}
const Crumb* CrumbAt(int k) { return k >= 0 && k < g_trailCount ? &g_trail[(g_trailHead + 95 - k) % 96] : nullptr; }  // 0 = newest
int NearestCrumb(const float p[3], float maxDist) {
    int best = -1;
    float bd = maxDist;
    for (int k = 0; k < g_trailCount; k++) {
        const Crumb* c = CrumbAt(k);
        float d = Dist2(c->p, p);
        if (d < bd && fabsf(c->p[1] - p[1]) < 250.f) { bd = d; best = k; }
    }
    return best;
}
int NewestCrumbNear(const float p[3], float radius) {
    for (int k = 0; k < g_trailCount; k++) {
        const Crumb* c = CrumbAt(k);
        if (Dist2(c->p, p) < radius && fabsf(c->p[1] - p[1]) < 250.f) return k;
    }
    return -1;
}
// a spot you walked over 1+ s ago, 5..25 m behind you; skip spreads several members over different spots
bool CatchUpSpot(const float mp[3], double now, int skip, float out[3]) {
    for (int k = 0; k < g_trailCount; k++) {
        const Crumb* c = CrumbAt(k);
        float d = Dist2(c->p, mp);
        if (now - c->t < 1.0 || d < 500.f || d > 2500.f || fabsf(c->p[1] - mp[1]) > 250.f) continue;   // on your level
        if (skip-- > 0) continue;
        out[0] = c->p[0]; out[1] = c->p[1] + 20.f; out[2] = c->p[2];
        return true;
    }
    return false;
}
void StartMove(Member& m, const float goal[3], bool run) {
    m.arriveOnce = 0.f;   // Squad7 2026-12-09
    m.motSpd = 1.f;   // Squad7 round 3: a new move plays at LP2's speed unless Lp1SquadMotionScale says otherwise
    m.fightTgt = nullptr;   // Squad3 2026-11-24: a scripted move ends a fight (LP1's fight loops end before their moves)
    m.lp1Shot = false;      // Squad8 2026-11-28
    m.holdAfterJump = false;   // Squad9 2026-11-29
    m.stuckSince = 0;
    { float p[3]; if (Pos(m.unit, p)) { m.startY = p[1]; m.lastY = p[1]; } }
    m.advance = 0;
    m.fightLogged = false;
    memcpy(m.goal, goal, sizeof(m.goal));
    m.run = run;
    m.lastProgress = 0;
    m.lastDist = 0;
}

bool SideFixUnit(u8* u, unsigned* was) {
    u8 a = 0, b = 0, c = 0;
    if (!u || !Rd(u + 0xCD0, &a) || !Rd(u + 0xCE2, &b) || !Rd(u + 0xCE3, &c)) return false;
    if (a == 1 && b == 1 && c == 1) return false;
    Wr<u8>(u + 0xCD0, 1); Wr<u8>(u + 0xCE2, 1); Wr<u8>(u + 0xCE3, 1);
    *was = a << 16 | b << 8 | c;
    return true;
}
void SideFix(Member& m) {
    if (!g_side || !Present(m)) return;
    unsigned was = 0;
    if (SideFixUnit(m.unit, &was) && !m.sided)
        Event("%s #%d (group %d): side %u/%u/%u -> 1/1/1 (your side)", m.vs ? "VS" : "member", m.recordId, m.group,
              was >> 16, (was >> 8) & 0xFF, was & 0xFF);
    if (m.vs && m.pilot && Alive(m.pilot) && SideFixUnit(m.pilot, &was) && !m.sided)
        Event("VS #%d pilot (record #%d): side %u/%u/%u -> 1/1/1", m.recordId, m.pilotId, was >> 16, (was >> 8) & 0xFF, was & 0xFF);
    m.sided = true;
}

// Squad7 2026-11-28 (parity s223-SQ02): the squad VS before LP1's 200 m rule lets it set up. Real LP1 (Squad6's LP1x tour,
// work\scratch\squad6\lp1_tour1.json): s223's uVs08 sits at its record (228, 2184, -54715), unit state 0 (rno
// 0x00000001, act 0xFFFF, never set up) and undrawn until you stand at h1, 196 m from it (13.6 s into the tour); it is
// 201 m from the stage start. uVs04 (195 m from the start) is set up from the first frame. LP1's uCharacter::vfunc_37
// 0x007144C0 range rule (20000 cm, 3D, from the unit the local player controls) gates both its drawing and its
// set-up. LP2 sets a VS's draw bit (+4 0x800) again every frame from its own update (Squad6: lp1_viscull's draw-bit rule
// didn't hold), so we hold the whole unit: move (0x400) and draw (0x800) off, as lp1_demo.cpp freezes units under a
// cut-scene. A unit without the move bit never runs its update, so never its set-up (vfunc_44 -> vfunc_52 while +0x18 = 0)
// and never re-draws itself. Its pilot is held with it. Released once (both bits back) when you come within 200 m; not
// while a cut-scene plays (lp1_demo gives back only the bits it took). [LP1Test] SquadVsRange=20000 (cm; 0 = off).
float g_vsRange = 20000.f;
unsigned g_vsHolds, g_vsReleases;
int g_demoWait = 1;   // [LP1Test] SquadDemoWait (OnFrame)
bool VsHoldFrame(Member& m) {
    if (g_vsRange <= 0.f || m.vsReleased) return false;
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3], q[3];
    if (!me || !Pos(me, p) || !Pos(m.unit, q)) return m.vsHeld;
    float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
    bool nearNow = dx * dx + dy * dy + dz * dz < g_vsRange * g_vsRange;
    DWORD f = 0;
    if (!Rd(m.unit + 4, &f)) return m.vsHeld;
    if (nearNow && !Lp1DemoPlaying()) {
        m.vsReleased = true;
        if (m.vsHeld) {
            Wr<DWORD>(m.unit + 4, f | m.vsHeldBits);
            DWORD pf = 0;
            if (m.vsHeldPilot && Alive(m.vsHeldPilot) && Rd(m.vsHeldPilot + 4, &pf)) Wr<DWORD>(m.vsHeldPilot + 4, pf | m.vsPilotBits);
            g_vsReleases++;
            Event("VS #%d released at %.0f m (LP1's 200 m set-up rule): move + draw back, you at %.0f %.0f %.0f", m.recordId,
                  sqrtf(dx * dx + dy * dy + dz * dz) / 100.f, p[0], p[1], p[2]);
        }
        m.vsHeld = false;
        return false;
    }
    if (nearNow) return m.vsHeld;   // a cut-scene plays: release after it
    if (!m.vsHeld) {
        if (Lp1DemoPlaying()) return false;   // lp1_demo holds it now and gives its bits back at the end: hold after that
        u8 state = 0xFF;
        Rd(m.unit + 0x18, &state);
        m.vsHeld = true;
        m.vsHeldBits = 0;
        m.vsHeldPilot = m.pilot;
        m.vsPilotBits = 0;
        g_vsHolds++;
        Event("VS #%d held: %.0f m from you (> %.0f m, LP1's range rule): not set up, not drawn (state %u at the hold)", m.recordId,
              sqrtf(dx * dx + dy * dy + dz * dz) / 100.f, g_vsRange / 100.f, state);
    }
    if (f & 0xC00u) { m.vsHeldBits |= f & 0xC00u; Wr<DWORD>(m.unit + 4, f & ~0xC00u); }
    if (!m.vsHeldPilot) m.vsHeldPilot = m.pilot;   // found by the next Scan
    DWORD pf = 0;
    if (m.vsHeldPilot && Alive(m.vsHeldPilot) && Rd(m.vsHeldPilot + 4, &pf) && (pf & 0xC00u)) {
        m.vsPilotBits |= pf & 0xC00u;
        Wr<DWORD>(m.vsHeldPilot + 4, pf & ~0xC00u);
    }
    return true;
}

bool BraceFrame(Member& m, double now);   // Squad12 2026-12-02 (below)
bool VsBraceFrame(Member& m, double now);   // End9 2026-12-08 (below)
void MemberFrame(Member& m, u8* me, float dt, double now) {
    if (!Present(m)) { m.driving = false; m.pausedThink = nullptr; return; }
    if (m.vs && VsHoldFrame(m)) return;   // Squad7 2026-11-28: LP1's 200 m set-up rule
    SideFix(m);
    if (!m.logged && Awake(m)) {
        m.logged = true;
        void* t = ThinkOf(m);
        DWORD vt = 0;
        if (t) Rd(t, &vt);
        float p[3] = {};
        Pos(m.unit, p);
        const char* s = Sym(vt);
        Event("member #%d (LP1 member %d, group %d) awake at %.0f %.0f %.0f, brain %p vtable %08X %s", m.recordId, m.member,
              m.group, p[0], p[1], p[2], t, vt, s ? s : "");
    }
    float life = 1.f;
    if (LifeOf(m, &life) && life <= 0.f) { ResumeBrain(m); return; }
    if (m.vs && VsBraceFrame(m, now)) return;   // End9 2026-12-08: the stomp's brace plays (LP1 3.0 s)
    if (m.vs) { if (Awake(m)) VsFrame(m, dt, now); return; }   // Squad3 2026-11-24: the squad VS's LP1 route, else its brain
    if (!Awake(m)) return;
    if (m.driving) WeaponTick(m.unit);   // Squad3 2026-11-24: the paused brain's weapon tick
    if (BraceFrame(m, now)) return;      // Squad12 2026-12-02: the stomp's brace plays
    if (m.gesture) return;               // Leader 2026-11-26: LP1's act (2, n) plays; no drive, no hold-return
    if (m.anchoring) {
        int r = AnchorStep(m, now);
        if (r == 2 && (m.mode == kLp1SquadMove || m.mode == kLp1SquadHold) && g_stuckTp == 2) {   // fallback: put it there (Squad3: old mode 2)
            Teleport(m, m.anchorLand, YawOf(m.unit));
            Event("member #%d moved to %.0f %.0f %.0f instead", m.recordId, m.anchorLand[0], m.anchorLand[1], m.anchorLand[2]);
        }
        bool onward = m.viaSpot && r == 1 && Dist2(m.anchorLand, m.goal) > 2.f * g_arrive;   // Squad2 2026-11-08: up a spot, the goal further on
        // Squad5 2026-11-25: up on the goal's floor within 5 m of it = there. LP1's leader climbs over AT his move target
        // (16240 963 -48377) and walks south from it; our spot's rim is 3.7 m south of it, so he walked 2-4 m north to
        // the target and turned back south for his walkway legs (Board's test).
        if (onward && fabsf(m.anchorLand[1] - m.goal[1]) < 100.f && Dist2(m.anchorLand, m.goal) < 500.f) onward = false;
        if (m.viaSpot && r == 2) m.spotFailAt = now;                                         // Squad2 2026-11-08
        if (r) m.viaSpot = false;                                                            // Squad2 2026-11-08
        if (r && m.mode == kLp1SquadMove && !onward) {                                       // Squad2 2026-11-08: && !onward
            m.mode = kLp1SquadHold;
            Event("member #%d arrived at %.0f %.0f %.0f (hold)", m.recordId, m.goal[0], m.goal[1], m.goal[2]);
        }
        if (r == 2 && m.mode == kLp1SquadFollow) m.stuckCount = 2;   // -> catch-up next frame
        m.upGoalUntil = 0;
        return;
    }
    if (m.mode != kLp1SquadMove && FightFrame(m, dt, now)) return;   // Squad3 2026-11-24: an LP1 script fight
    float p[3];
    Pos(m.unit, p);
    switch (m.mode) {
    case kLp1SquadMove: {
        float shut[3];
        const float* nextPt = m.pathI < m.path.size() ? m.path[m.pathI].p : m.goal;
        if (g_doorHold && !m.vs && (ShutDoorBetween(p, nextPt, shut, 110.f) || ShutDoorBetween(p, m.goal, shut, 110.f))) {   // Map223 2026-12-02: LP1 stops at a shut door
            // waits there, its goal kept: when the door opens (the street door at 14/1) it walks on
            static std::map<int, double> s_doorLog;   // one line per member per 10 s
            double& last = s_doorLog[m.recordId];
            if (now - last > 10.0) {
                bool first = last == 0 || now - last > 60.0;
                last = now;
                Event("member #%d at a shut door (%.0f %.0f %.0f) %.0f cm short of its goal: waits (LP1)", m.recordId,
                      shut[0], shut[1], shut[2], Dist3(p, m.goal));
                // LP1's runners stand side by side in front of the door (z -60571 / -60634 / -60698: 64 cm apart);
                // ours all reached the same funnel point. The 2nd / 3rd ... to arrive steps aside along the door,
                // alternating sides, only out of your view (no visible jump).
                static std::map<long long, int> s_atDoor;   // door (area instance, x, z) -> members that arrived
                long long key = ((long long)AreaExitCount() << 40) ^ ((long long)(int)shut[0] << 20) ^ (long long)(int)shut[2];
                int k = first ? s_atDoor[key]++ : -1;
                float dx = shut[0] - p[0], dz = shut[2] - p[2], L = sqrtf(dx * dx + dz * dz);
                if (k > 0 && L > 1.f && OutOfView(m.unit)) {
                    float side = (k % 2 ? 1.f : -1.f) * 64.f * (float)((k + 1) / 2);
                    float to[3] = {p[0] - dz / L * side, p[1], p[2] + dx / L * side};
                    Teleport(m, to, YawOf(m.unit));
                    Event("member #%d steps %.0f cm aside at the door (LP1's line-up)", m.recordId, side);
                }
            }
            if (m.driving) SafeReq(m.unit, 0, 0);
            m.lastProgress = 0;
            m.stuckSince = 0;
            break;
        }
        int r = DriveStep(m, dt, now);
        if ((r == 2 || r == 3) && WantsAnchor(m, p, m.goal, now) && TryAnchor(m, m.goal, now)) break;   // Squad2 2026-11-08: r 3 = at a spot
        if (r == 2 && Fallback(m, m.goal, now, "scripted move")) r = 1;   // Squad3 2026-11-24: the last resort
        else if (r == 2 && g_nav && m.replans < 6 && Lp1SquadNavReady()) {   // Squad3 2026-11-24: blocked: plan again from here
            const float* ahead = m.pathI < m.path.size() ? m.path[m.pathI].p : m.goal;
            Lp1SquadNavBlocked(p, ahead);   // around the wall it ran into
            m.replans++;
            m.pathTried = false;
            m.lastProgress = 0;
            Event("member #%d blocked %.0f cm short of its goal: new path (%d)", m.recordId, Dist2(p, m.goal), m.replans);
            break;
        }
        if (r == 2 && g_stuckTp == 1) {   // Squad3 2026-11-24: in view: keep at it (no frozen member) until the fallback can go
            m.lastProgress = 0;
            break;
        }
        if (r == 2 && g_stuckTp == 2) {
            Event("member #%d stuck %.0f cm short of its goal: moved there", m.recordId, Dist2(p, m.goal));
            Teleport(m, m.goal, YawOf(m.unit));
            r = 1;
        } else if (r == 2) {
            Event("member #%d stuck %.0f cm short of its goal: holding there", m.recordId, Dist2(p, m.goal));
            memcpy(m.goal, p, sizeof(p));
            r = 1;
        }
        if (r == 1) {
            // Squad3 2026-11-24: stop first, brain back 0.6 s later (it snapped the gun 180 deg back while the body still
            // slid on: squad_facing); the Hold case below gives it back
            if (m.driving) { SafeReq(m.unit, 0, 0); m.settleUntil = now + 0.6; }
            m.mode = kLp1SquadHold;
            Event("member #%d arrived at %.0f %.0f %.0f (hold)", m.recordId, m.goal[0], m.goal[1], m.goal[2]);
        }
        break;
    }
    case kLp1SquadHold: {
        if (m.driving && now < m.settleUntil) break;   // Squad3 2026-11-24: settling after a move
        if (m.holdAfterJump) {   // Squad9 2026-11-29: a script jump (LP1 ACTW 0x400) from here: no drive back to the
            if (now < m.jumpUntil) break;   // take-off while in the air; then this is the hold point
            m.holdAfterJump = false;
            Pos(m.unit, m.goal);
        }
        u8* tgt = nullptr;
        Rd(m.unit + 0x1194, &tgt);
        if (tgt) m.busyUntil = now + 2.0;   // fighting: let the brain place itself
        if (m.driving) {
            int r = DriveStep(m, dt, now);
            if ((r == 2 || r == 3) && WantsAnchor(m, p, m.goal, now) && TryAnchor(m, m.goal, now)) break;   // Squad2 2026-11-08: r 3 = at a spot
            // Squad5 2026-11-25: blocked within the hold slack of its hold point (a 50 cm step, a crate, a mate): it is
            // there; it ran in place for 3-9 s before (s223 second half, LP2w tour)
            if (r == 2 && Dist2(p, m.goal) < g_holdSlack) r = 1;
            if (r == 2 && (g_stuckTp == 2 || Fallback(m, m.goal, now, "back to its hold point"))) { if (g_stuckTp == 2) Teleport(m, m.goal, YawOf(m.unit)); r = 1; }
            else if (r == 2 && g_stuckTp == 1) { m.lastProgress = 0; break; }   // Squad3 2026-11-24: keep at it
            if (r == 1 || r == 2) ResumeBrain(m);   // Squad2 2026-11-08: not on r 3 (waiting for the wire)
        } else if (now > m.busyUntil && Dist2(p, m.goal) > g_holdSlack) {
            m.run = true; m.lastProgress = 0; m.lastDist = 0;
            DriveStep(m, dt, now);
        }
        break;
    }
    case kLp1SquadFollow: {
        float mp[3];
        if (!Pos(me, mp)) break;
        float d = Dist2(p, mp);
        if (fabsf(mp[1] - p[1]) > 250.f) d = Dist3(p, mp);   // Squad3 2026-11-24: you on another floor right above: not "near"
        float nearD = g_followNear + 80.f * (float)(m.slot % 4);
        if ((d > g_catchUp || m.stuckCount >= 1) && now - m.lastCatchUp > 3.0) {   // too far or stuck twice: catch up
            float to[3];
            bool spot = CatchUpSpot(mp, now, m.slot % 6, to);
            if (!spot) {   // no trail (you were teleported, or stood still): right next to you
                float a = (float)(m.slot % 8) * kPi / 4.f;
                to[0] = mp[0] + 150.f * sinf(a); to[1] = mp[1] + 20.f; to[2] = mp[2] + 150.f * cosf(a);
                spot = true;
            }
            if (spot) {
                Event("member #%d catch-up %.0f m away -> %.0f %.0f %.0f", m.recordId, d / 100.f, to[0], to[1], to[2]);
                ResumeBrain(m);
                Teleport(m, to, atan2f(mp[0] - to[0], mp[2] - to[2]) * 180.f / kPi);
                m.lastCatchUp = now;
                m.stuckCount = 0;
                break;
            }
        }
        if (m.driving) {
            // along your trail: the crumb nearest to us, or the next newer one once we're on it; else straight at you
            if (now < m.upGoalUntil) memcpy(m.goal, m.upGoal, sizeof(m.goal));   // heading for a higher floor: keep it
            else {
                int k = NewestCrumbNear(p, 800.f);   // a trail that doubles back: the newer pass leads to you
                if (k < 0) k = NearestCrumb(p, 1500.f);
                const Crumb* c = CrumbAt(k);
                if (c && Dist2(c->p, p) < 250.f) c = k > 0 ? CrumbAt(k - 1) : nullptr;
                if (c && Dist2(c->p, mp) > nearD * 0.5f) memcpy(m.goal, c->p, sizeof(m.goal));
                else memcpy(m.goal, mp, sizeof(m.goal));
                if (mp[1] - p[1] > 250.f && Dist3(p, mp) < 2200.f) {   // you're up there: go for (next to) you
                    float ang = (float)(m.slot % 8) * kPi / 4.f;
                    m.goal[0] = mp[0] + 120.f * sinf(ang); m.goal[1] = mp[1]; m.goal[2] = mp[2] + 120.f * cosf(ang);
                }
                if (m.goal[1] - p[1] > 250.f) { memcpy(m.upGoal, m.goal, sizeof(m.upGoal)); m.upGoalUntil = now + 8.0; }
            }
            if (d < nearD) { ResumeBrain(m); m.stuckCount = 0; }   // close enough: the brain again
            else if (int dr = DriveStep(m, dt, now); dr == 3) { if (WantsAnchor(m, p, m.goal, now)) TryAnchor(m, m.goal, now); }   // Squad2 2026-11-08: at a spot's foot
            else if (dr == 2) {   // (a reached crumb: the next one next frame)
                if (WantsAnchor(m, p, m.goal, now) && TryAnchor(m, m.goal, now)) {}   // the spot is above us: grapple up
                else if (d < g_followFar) { ResumeBrain(m); m.stuckCount = 0; }   // near enough and can't get closer: stay
                else { m.stuckCount++; m.lastProgress = 0; }
            }
        } else if (d > g_followFar + 60.f * (float)(m.slot % 4) || fabsf(mp[1] - p[1]) > 250.f) {   // Squad3: or you're up / down a floor
            m.run = true; m.lastProgress = 0; m.lastDist = 0;
            memcpy(m.goal, mp, sizeof(m.goal));
            // Squad3 2026-11-24: already at a grapple spot's foot (3): wire up now (it stood there for good before)
            if (DriveStep(m, dt, now) == 3 && WantsAnchor(m, p, m.goal, now)) TryAnchor(m, m.goal, now);
        }
        break;
    }
    default:
        if (m.driving) ResumeBrain(m);
    }
    // Squad9 2026-11-29: also while still driving in Hold (the 0.6 s settle after an arrival): LP1's turn before the
    // next leg starts right at the arrival (Lp1SquadTurn)
    if (m.facing && (!m.driving || m.mode == kLp1SquadHold)) {
        TurnToward(m, m.faceYaw, dt, m.faceRate);
        float d = m.faceYaw - YawOf(m.unit);
        while (d > 180.f) d -= 360.f;
        while (d < -180.f) d += 360.f;
        if (fabsf(d) < 2.f) m.facing = false;
    }
}

// ---------------------------------------------------------------- mission hook
void ReadLiveSettings() {   // the brain / side / drive keys apply from the next stage load (door: write ini + warp)
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t b[32];
    GetPrivateProfileStringW(L"LP1Test", L"SquadThink", L"", b, 32, ini.c_str());
    if (b[0]) g_think = wcstoul(b, nullptr, 16);
    g_side = GetPrivateProfileIntW(L"LP1Test", L"SquadSide", g_side, ini.c_str());
    g_drive = GetPrivateProfileIntW(L"LP1Test", L"SquadDrive", g_drive, ini.c_str());
    g_stuckTp = GetPrivateProfileIntW(L"LP1Test", L"SquadStuckTeleport", g_stuckTp, ini.c_str());
    g_doorHold = GetPrivateProfileIntW(L"LP1Test", L"SquadDoorHold", 1, ini.c_str());   // Map223 2026-12-02
    g_sqGameClock = GetPrivateProfileIntW(L"LP1Test", L"SquadGameClock", 1, ini.c_str()) != 0;   // Squad6 2026-11-26
    g_footWait = GetPrivateProfileIntW(L"LP1Test", L"SquadFootWait", 16, ini.c_str());   // Squad7 2026-12-08 (GaitFrame)
    g_turnMotion = GetPrivateProfileIntW(L"LP1Test", L"SquadTurnMotion", 1, ini.c_str());   // Squad7 2026-12-09
    g_sqIkOn = GetPrivateProfileIntW(L"LP1Test", L"SquadIkFeet", 0, ini.c_str()) != 0;   // Squad7 2026-12-09 (SqIkFrame)
    g_sqActOn = GetPrivateProfileIntW(L"LP1Test", L"SquadActPlants", 1, ini.c_str()) != 0;   // Squad7 2026-12-09 (Lp1SquadActPlants)
    { wchar_t b[32] = {}; GetPrivateProfileStringW(L"LP1Test", L"SquadIkStand", L"30", b, 32, ini.c_str()); g_sqIkStand = (float)_wtof(b); }
    g_nav = GetPrivateProfileIntW(L"LP1Test", L"SquadNav", g_nav, ini.c_str());   // Squad3 2026-11-24
    g_vsRoute = GetPrivateProfileIntW(L"LP1Test", L"SquadVsRoute", g_vsRoute, ini.c_str());   // Squad3 2026-11-24
    g_anchor = GetPrivateProfileIntW(L"LP1Test", L"SquadGrapple", g_anchor, ini.c_str());
    g_vsRange = (float)GetPrivateProfileIntW(L"LP1Test", L"SquadVsRange", 20000, ini.c_str());   // Squad7 2026-11-28
    g_demoWait = GetPrivateProfileIntW(L"LP1Test", L"SquadDemoWait", 1, ini.c_str());          // Squad7 2026-11-28
    { wchar_t fb[32]; GetPrivateProfileStringW(L"LP1Test", L"SquadFireCycle", L"0.109", fb, 32, ini.c_str()); g_fireCycle = (float)_wtof(fb); }   // Squad7
    Lp1SqGrapLoad(ini.c_str());   // Board 2026-11-25
    GetPrivateProfileStringW(L"LP1Test", L"SquadMode", L"hold", b, 32, ini.c_str());
    g_defaultMode = !_wcsicmp(b, L"free") ? kLp1SquadFree : !_wcsicmp(b, L"follow") ? kLp1SquadFollow : kLp1SquadHold;
}
// Squad12 2026-12-02 (parity s223-SQ22): the squad braces from the Green Eye's stomp. Real LP1 (LP1x, Frida
// work-Squad12\tools\frida\lp1_acttrace.py on s223's group-100 wake): the landing stomp's volume (data 0x00CA4188:
// kind 0x01000131, damage 3, radius +0x2C = 30000 cm) gives every thinking human its hit record (+0x10EC); each
// troop's cThinkNpc::vfunc_11 0x006DFE70 sees it and cThink::vfunc_12 0x006C6C00 requests the reaction act (3, 0x0D)
// (uHuman::vfunc_528 0x0083B0E0: turn along the push, from the Green Eye to the unit, play 0x20 / 0x81). All six
// group-100 uHm41 at 28-38 m (and you) in one frame ~4 s after the wake; member 2's "come here" stops ~3.4 s. Ours: the
// same stomp (lp1_ak10.cpp Stomp) braces you (LP2's twin uHuman::vfunc_621 0x00C515A0 = LP2 act (3, 0x13), motion 0x31C)
// but not the squad: our driver holds their brains paused. So here: every awake squad human within the volume's
// 300 m gets LP2's (3, 0x13), faces along the push, and the driver / its gestures wait until the act is over.
// [LP1Test] SquadStompBrace=1 (0 = off).
int g_stompBrace = -1;
unsigned g_stompSeen = 0, g_braces = 0;
// End9 2026-12-08 (parity s223-EN08): the same stomp reaches LP1's squad VSs. LP1 refs (missiondiff lp1ref s223, 4 of 4):
// the group-100 landing's volume (uShellEffectA3, data 0x00CA4188, 0 damage) hits uVs04 and uVs08 140 m away on the
// upper bay in the same frame as the troops; both go into act (3, 0x0D) for 3.0 s (LP1 uVitalSuit::vfunc_488
// 0x007C0160: flags 0x8100, 90 LP1 frames, then idle). LP2's twin is uVitalSuit::vfunc_636 0x00B1DDE0 = VS act
// (3, 0x13) (uVitalSuit::vfunc_95 0x00B1C3D0 case 0x13). Ours skipped VS members (the troop brace only), so neither VS
// ever entered mode 3. Here: every awake, set-up (not held by LP1's 200 m rule) squad VS within the volume's 300 m gets
// LP2's (3, 0x13); its route / fight waits; ended at LP1's 3.0 s if LP2's own timer runs longer.
// [LP1Test] SquadStompBraceVs=1 (0 = troops only), SquadStompBraceVsSeconds=3.0.
int g_stompBraceVs = -1;
unsigned g_vsBraces = 0;
float IniF(const wchar_t* key, float def);   // below
bool VsBrace(Member& m, const float sp[3], double now) {
    if (g_stompBraceVs < 0) g_stompBraceVs = GetPrivateProfileIntW(L"LP1Test", L"SquadStompBraceVs", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_stompBraceVs || !Present(m) || !Awake(m) || m.vsHeld || m.bracing || now < m.knockUntil) return false;
    float life = 1.f, p[3] = {};
    if ((LifeOf(m, &life) && life <= 0.f) || !Pos(m.unit, p)) return false;
    float dx = p[0] - sp[0], dy = p[1] - sp[1], dz = p[2] - sp[2];
    if (dx * dx + dy * dy + dz * dz > 30000.f * 30000.f) return false;   // LP1 data +0x2C
    if (!SafeReq(m.unit, 3, 0x13)) return false;
    m.bracing = true;
    m.braceAt = now;   // a route leg under way is not driven meanwhile and goes on after it (VsFrame)
    m.braceInAt = -1;
    m.braceReqs = 1;
    g_vsBraces++;
    Event("VS #%d (LP1 %s) braces from the Green Eye's stomp %.0f m away (LP1 act (3, 0x0D) = LP2 (3, 0x13))", m.recordId,
          m.recordId == 5 ? "uVs08" : "uVs04", sqrtf(dx * dx + dy * dy + dz * dz) / 100.f);
    return true;
}
// Squad7 2026-12-22 (end9_s223_vs_stomp_brace flaky in loaded trains: both VS braces requested, one VS never in
// (3, 0x13)): LP2 starts a requested act at the unit's next update, but the brace was dropped when the act had not
// begun 0.3 s (game clock) after the request; on a loaded PC (frames of 0.2-2 s) that is one or two frames, and then
// the route / fight program asked for its own act and replaced the brace. Now the request is repeated each frame until
// the act begins (at most 1.5 s), and the brace's time counts from when it began. true = still waiting
bool BraceWaitStart(Member& m, bool in, double now, const char* who) {
    if (m.braceInAt >= 0) return false;
    if (in) {
        m.braceInAt = now;
        if (m.braceReqs > 1 || now - m.braceAt > 0.1)
            Event("%s #%d in its brace %.2f s after the stomp (%u requests)", who, m.recordId, now - m.braceAt, m.braceReqs);
        return false;
    }
    if (now - m.braceAt > 1.5) return false;   // never began: the brace is over
    if (SafeReq(m.unit, 3, 0x13)) m.braceReqs++;
    return true;
}
// true while a squad VS's stomp brace runs: no route, no fight program
bool VsBraceFrame(Member& m, double now) {
    if (!m.bracing) return false;
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    bool in = act == 0x1303;
    static float sec = IniF(L"SquadStompBraceVsSeconds", 3.0f);
    if (BraceWaitStart(m, in, now, "VS")) return true;
    if (in && now - m.braceInAt >= sec) { SafeReq(m.unit, 0, 0); in = false; }
    if (!in || now - m.braceAt > 8.0) {
        m.bracing = false;
        Event("VS #%d brace over after %.2f s (in the act %.2f s)", m.recordId, now - m.braceAt, m.braceInAt < 0 ? 0.0 : now - m.braceInAt);
        return false;
    }
    return true;
}
void StompBrace(double now) {
    if (g_stompBrace < 0) g_stompBrace = GetPrivateProfileIntW(L"LP1Test", L"SquadStompBrace", 1, (g_gameDir + L"\\LPC.ini").c_str());
    unsigned seq = 0;
    float sp[3] = {};
    if (!Lp1Ak10LastStomp(&seq, sp) || seq == g_stompSeen) return;
    g_stompSeen = seq;
    if (!g_stompBrace) return;
    for (auto& m : g_m) {
        if (m.vs) { VsBrace(m, sp, now); continue; }   // End9 2026-12-08
        if (!Present(m) || !Awake(m) || m.anchoring || m.bracing) continue;
        float life = 1.f, p[3] = {};
        if ((LifeOf(m, &life) && life <= 0.f) || !Pos(m.unit, p)) continue;
        float dx = p[0] - sp[0], dy = p[1] - sp[1], dz = p[2] - sp[2];
        if (dx * dx + dy * dy + dz * dz > 30000.f * 30000.f) continue;   // LP1 data +0x2C
        if (!SafeReq(m.unit, 3, 0x13)) continue;
        m.bracing = true;
        m.braceFaced = false;
        m.braceAt = now;
        m.braceInAt = -1;
        m.braceReqs = 1;
        m.braceYaw = atan2f(dx, dz) * 180.f / kPi;   // along the push (LP1: the unit turns to its pos + the hit's direction)
        g_braces++;
        Event("member #%d braces from the Green Eye's stomp %.0f m away (LP1 act (3, 0x0D) = LP2 (3, 0x13))", m.recordId,
              sqrtf(dx * dx + dy * dy + dz * dz) / 100.f);
    }
}
// true while the brace runs: no drive, no hold-return, no gesture (MemberFrame returns)
float IniF(const wchar_t* key, float def);   // below
bool BraceFrame(Member& m, double now) {
    if (!m.bracing) return false;
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    bool in = act == 0x1303;
    if (in && !m.braceFaced) { m.braceFaced = SafeEuler(m.unit, m.braceYaw * kPi / 180.f); }
    // LP2 ends its brace when the brain sees motion 0x31C end (a member with a running brain: 1.89 s); ours are paused,
    // so the act is ended here after that time (LP1: member 2's wave stops ~3.4 s = one 1.33 s cycle + ~2 s of brace)
    static float braceSec = IniF(L"SquadStompBraceSeconds", 1.9f);
    if (BraceWaitStart(m, in, now, "member")) return true;
    if (in && now - m.braceInAt >= braceSec) { SafeReq(m.unit, 0, 0); in = false; }
    if (!in || now - m.braceAt > 6.0) {
        m.bracing = false;
        Event("member #%d brace over after %.2f s", m.recordId, now - m.braceAt);
        return false;
    }
    return true;
}
// Squad7 2026-12-08 (parity s223-SQ24 / s104-VI19): the squad's foot contacts. LP2's human foot test (uHuman::vfunc_236
// 0x00C76760) runs a per-foot state (human +0x2530 / +0x2531: 0 wait, 1 lifted, 2 contact) with a timer per foot
// (+0x2528 / +0x252C, LP2 ticks, 30 / s): after a contact the foot waits 24 ticks (action category +0x13C8 = 2) or 15
// (else) before it can land again. GaitFrame counts the contacts (the timer jumps back up) and the time / ground covered
// per body act for the door ("mission squad" members[].gait). [LP1Test] SquadFootWait (ticks, 0 = LP2's) caps that wait
// for the squad (below).
void GaitFrame(Member& m, float dt) {
    if (m.vs || !Awake(m) || dt <= 0.f || dt > 0.5f) { m.gaitSet = false; return; }
    float p[3];
    if (!Pos(m.unit, p)) return;
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    Member::Gait& g = m.gait[act];
    g.s += dt;
    if (m.gaitSet) {
        float d = Dist2(p, m.gaitPos);
        if (d < 200.f) g.cm += d;   // not a teleport
    }
    memcpy(m.gaitPos, p, sizeof(p));
    m.gaitSet = true;
    for (int i = 0; i < 2; i++) {
        float t = 0.f;
        u8 st = 0;
        if (!Rd(m.unit + 0x2528 + 4 * i, &t) || !Rd(m.unit + 0x2530 + i, &st)) continue;
        if (st == 0 && t > m.footT[i] + 4.f) { g.steps++; m.feet[i]++; }   // a contact this frame: the wait starts again (15 / 24)
        if (g_footWait > 0 && st == 0 && t > (float)g_footWait) { Wr(m.unit + 0x2528 + 4 * i, (float)g_footWait); t = (float)g_footWait; g_footCaps++; }
        m.footT[i] = t;
    }
}

// Squad7 2026-12-09 (parity s223-SQ24): LP1's IK foot rule for the squad while it stands. LP1 plants a foot on every
// IK down-bit edge (uCharacter::footContacts 0x00715A80; no movement needed), so its squad kicks up snow in stops,
// hand signals, turns and jumps too: ~126 of ~713 squad plants per s223 tour (Fx5's live trace, acts (0, 0), (2, x),
// (0, 0x11), (0, 4), (0, 0x0A)). LP2's human contact (uHuman::vfunc_236 0x00C76760) is a timer that needs >= 1 cm a
// frame: ours made ~5 there. Steps3 put your steps on the IK rule (lp1_snowfeel.cpp hkYou236 / IkConfirm, the same
// event list: count +0x19EC, joint IDs +0x19F0, joint flags +4 bit 1 = down, world position +0x80). Here the squad's
// classes (uHm41, the s223 leader's uHm04) get slot 236 chained the same way; a confirmed down edge (held SnowIkSettle's
// 0.03 s) while the member stands (horizontal speed under [LP1Test] SquadIkStand cm/s, default 30 = LP2's 1 cm a
// frame) calls the unit's slot 332 (the foot contact: snowfeel's hkFoot -> LP1's snow, the LP1 footstep sound) at the
// foot, as LP2's own contact would. Moving, LP2's contacts stay (no double plants). [LP1Test] SquadIkFeet=1.
constexpr DWORD kSqVtHm41 = 0x01514690, kSqVtHm04 = 0x014DDE88;   // uHm41 / uHm04 vftables (lp1_snowfeel.cpp)
using SqV236_t = void(__fastcall*)(u8* self, void* edx);
using SqFoot_t = void(__fastcall*)(u8* self, void* edx, const float* pos, int joint, int material);
SqV236_t g_sqOrig236[2] = {nullptr, nullptr};   // [0] uHm41, [1] uHm04: set before the slot is patched
struct SqIkFoot { bool S = false, raw = false, air = false; double rawT = 0; float pos[3] = {}; };
std::map<uint64_t, SqIkFoot> g_sqIk;   // (unit << 8) | joint
// the members' bodies (main thread writes, slot 236 reads). Squad7 2026-12-24: LiveRefs (null once their area exited): LP2
// runs the old area for a few frames after the exit, so this frame's list held freed units (crash_warploop's sweep)
LiveRef g_sqIkUnits[16];
SRWLOCK g_sqIkLock = SRWLOCK_INIT;
// (g_sqIkOn / g_sqIkStand / the counters are declared with g_footWait)
void __fastcall hkSq236(u8* self, void* edx) {
    DWORD vt = 0;
    Rd(self, &vt);
    SqV236_t orig = vt == kSqVtHm41 ? g_sqOrig236[0] : vt == kSqVtHm04 ? g_sqOrig236[1] : nullptr;
    bool ours = false;
    if (g_sqIkOn || g_sqActOn) {
        AcquireSRWLockShared(&g_sqIkLock);
        for (const LiveRef& r : g_sqIkUnits) { u8* u = r; if (u && u == self) { ours = true; break; } }
        ReleaseSRWLockShared(&g_sqIkLock);
    }
    if (ours) {
        int jump = 0;
        bool air = Rd(self + 0x17C0, &jump) && (jump == 2 || jump == 4);   // LP1 0x00715A80: not while airborne
        uint32_t c = 0; u8* remap = nullptr; u8* J = nullptr;
        if (Rd(self + 0x19EC, &c) && c > 0 && c <= 6 && Rd(self + 0x258, &remap) && Rd(self + 0x254, &J) && remap && J) {
            double t = WallNow();
            AcquireSRWLockExclusive(&g_sqIkLock);
            g_sqIkCalls++;
            for (uint32_t i = 0; i < c; i++) {
                uint32_t j = 0; u8 idx = 0xFF, f = 0;
                float p[3];
                if (!Rd(self + 0x19F0 + 4 * i, &j) || !Rd(remap + (j & 0xFF), &idx) || idx == 0xFF || !Rd(J + idx * 0x90 + 4, &f)) continue;
                if (!Rd(J + idx * 0x90 + 0x80, &p[0]) || !Rd(J + idx * 0x90 + 0x84, &p[1]) || !Rd(J + idx * 0x90 + 0x88, &p[2])) continue;
                auto ins = g_sqIk.try_emplace(((uint64_t)(uintptr_t)self << 8) | (j & 0xFF));
                SqIkFoot& r = ins.first->second;
                bool now = (f & 2) != 0;
                if (ins.second) { r.S = r.raw = now; r.rawT = t; }
                if (now != r.raw) { r.raw = now; r.rawT = t; r.air = air; }
                memcpy(r.pos, p, sizeof(p));
            }
            ReleaseSRWLockExclusive(&g_sqIkLock);
        }
    }
    if (orig) orig(self, edx);
}
bool SqFootCall(u8* self, const float pos[3], int joint) {   // the unit's slot 332 (hkFoot when snowfeel chained it)
    DWORD vt = 0;
    SqFoot_t f = nullptr;
    if (!Rd(self, &vt) || !Rd((const void*)(vt + 0x530), &f) || !f) return false;
    Lp2LockSnap snap;
    __try { f(self, nullptr, pos, joint, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_squad.cpp:SqFootCall")) { return false; }
    return true;
}
void SqIkPatch(u8* u) {
    DWORD vt = 0;
    if (!Rd(u, &vt) || (vt != kSqVtHm41 && vt != kSqVtHm04)) return;
    int k = vt == kSqVtHm41 ? 0 : 1;
    SqV236_t* slot = (SqV236_t*)(vt + 0x3B0);
    SqV236_t cur = nullptr;
    if (!Rd(slot, &cur) || !cur || cur == hkSq236) return;
    DWORD old = 0;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    g_sqOrig236[k] = cur;
    *slot = hkSq236;
    VirtualProtect(slot, 4, old, &old);
    Event("IK foot rule: vtable %08X slot 236 chained (was %p)", vt, (void*)cur);
}
// Squad7 2026-12-09 (parity s223-SQ24): LP1's squad plants in acts that don't travel, from LP1's own frames. LP1's turn
// and hand-signal motions keep both ankles on the ground (IK goals 8-12 cm up through 0xC..0xF and 0x310..0x31D,
// lp1_leadermot.py / work\scratch\squad7\footfall.py): LP1 makes these plants when the act STARTS (the feet of the
// move before come down under the blend), not inside the motion. Fx5's live s223 trace (every IK event of every frame,
// work\scratch\squad7\lp1_actplants.py) per act entry, by the act before, at LP1 frames (1/30 s) from the act's start:
// (0, 0) after the patrol run (2, 6) 8 of 8 at 0, after the patrol walk (2, 5) 6 of 6 at 0 (right foot), after a walk
// (0, 0x72) 3 of 8; (0, 0x11) after a run leg (0, 0x14) 5 of 18 at 0, after a jump (0, 4) 3 of 4 at 6 (right), after
// a walk 2 of 3; (2, 0x10) after a run leg 3 of 7 at 0, (2, 0x13) 2 (both feet); the leader's (2, 1) at 4 (right),
// (2, 3) left at 0 + right at 4; (0, 0x0A) the fall off h22's ledge: both feet at 0, right at 18 (7 of 7). Rates under
// 1 go by a running sum per kind (deterministic: 5 of 18 = every 3.6th). The plant is the unit's slot 332 at that
// ankle (snowfeel's hkFoot: LP1 snow + step sound), positions from the IK event list (hkSq236).
struct SqActRule { float rate; int n; int frame[3]; int foot[3]; };   // foot 0 left, 1 right, -1 the other one each time
const SqActRule kSqActRules[kSqActKinds] = {
    {1.f, 1, {0}, {-1}},            // kSqActStopRun
    {1.f, 1, {0}, {1}},             // kSqActStopWalk
    {3.f / 8.f, 1, {0}, {-1}},      // kSqActStopWalkTo
    {5.f / 18.f, 1, {0}, {-1}},     // kSqActTurnFromRun
    {2.f / 3.f, 1, {0}, {0}},       // kSqActTurnFromWalk
    {3.f / 4.f, 1, {6}, {1}},       // kSqActTurnFromJump
    {3.f / 7.f, 1, {0}, {-1}},      // kSqActSignalFromRun
    {1.f, 2, {0, 0}, {0, 1}},       // kSqActSignal13FromRun
    {1.f, 1, {4}, {1}},             // kSqActKneel
    {1.f, 2, {0, 4}, {0, 1}},       // kSqActStandUp
    {1.f, 3, {0, 0, 18}, {0, 1, 1}},// kSqActFall
};
float g_sqActAcc[kSqActKinds] = {};
bool SqActStart(Member* m, int kind);
bool SqActStart(Member* m, int kind) {
    if (!g_sqActOn || kind < 0 || kind >= kSqActKinds || !m || !Present(*m) || m->vs || !Awake(*m)) return false;
    const SqActRule& r = kSqActRules[kind];
    g_sqActAcc[kind] += r.rate;
    if (g_sqActAcc[kind] < 1.f) return false;
    g_sqActAcc[kind] -= 1.f;
    g_sqActKind[kind]++;
    double t = Now();
    for (int i = 0; i < r.n; i++) {
        int foot = r.foot[i] >= 0 ? r.foot[i] : (m->footAlt++ & 1);
        m->footQ.push_back({t + r.frame[i] / 30.0, foot});
    }
    return true;
}
void SqActFrame() {
    double t = Now();
    for (auto& m : g_m) {
        if (m.footQ.empty()) continue;
        if (!m.unit || m.vs || !Awake(m)) { m.footQ.clear(); continue; }
        for (size_t i = 0; i < m.footQ.size();) {
            if (m.footQ[i].first > t) { i++; continue; }
            int foot = m.footQ[i].second;
            m.footQ.erase(m.footQ.begin() + i);
            // the ankles from the IK event list (lower joint id = left)
            float pos[2][3] = {};
            int joint[2] = {-1, -1}, n = 0;
            AcquireSRWLockExclusive(&g_sqIkLock);
            for (auto& kv : g_sqIk) {
                if ((u8*)(uintptr_t)(kv.first >> 8) != m.unit || n >= 2) continue;
                joint[n] = (int)(kv.first & 0xFF);
                memcpy(pos[n], kv.second.pos, sizeof(pos[n]));
                n++;
            }
            ReleaseSRWLockExclusive(&g_sqIkLock);
            if (n == 2 && joint[0] > joint[1]) { std::swap(joint[0], joint[1]); float tmp[3]; memcpy(tmp, pos[0], 12); memcpy(pos[0], pos[1], 12); memcpy(pos[1], tmp, 12); }
            int k = n == 2 ? foot : 0;
            if (n == 0) { g_sqActFail++; continue; }
            if (SqFootCall(m.unit, pos[k], joint[k])) { g_sqActPlants++; m.actPlantAt = t; } else g_sqActFail++;
        }
    }
}
void SqIkFrame() {
    double t = WallNow();
    u8* units[16] = {};
    int n = 0;
    for (auto& m : g_m) {
        if (n >= 16 || !m.unit || m.vs || !Awake(m)) continue;
        float p[3];
        if (Pos(m.unit, p)) {   // horizontal speed, smoothed over ~0.25 s
            double dt = t - m.ikT;
            if (m.ikT > 0 && dt > 0.0 && dt < 0.5) {
                float v = sqrtf((p[0] - m.ikPos[0]) * (p[0] - m.ikPos[0]) + (p[2] - m.ikPos[2]) * (p[2] - m.ikPos[2])) / (float)dt;
                float a = (float)(dt / 0.25); if (a > 1.f) a = 1.f;
                m.ikSpeed += (v - m.ikSpeed) * a;
            } else m.ikSpeed = 999.f;
            memcpy(m.ikPos, p, sizeof(p));
            m.ikT = t;
        }
        if (g_sqIkOn || g_sqActOn) SqIkPatch(m.unit);
        {   // Squad7 2026-12-09: a fall (airborne without our jump / grapple) = LP1's act (0, 0x0A): kSqActFall
            int js = 0;
            bool air = Rd(m.unit + 0x17C0, &js) && (js == 2 || js == 4);
            if (air && !m.wasAir && Now() >= m.jumpUntil && !m.anchoring && !m.gesture) SqActStart(&m, kSqActFall);
            m.wasAir = air;
        }
        units[n++] = m.unit;
    }
    struct Plant { u8* u; float pos[3]; int joint; };
    std::vector<Plant> todo;
    AcquireSRWLockExclusive(&g_sqIkLock);
    for (int i = 0; i < 16; i++) g_sqIkUnits[i] = units[i];
    for (auto it = g_sqIk.begin(); it != g_sqIk.end();) {
        u8* u = (u8*)(uintptr_t)(it->first >> 8);
        bool live = false;
        for (int i = 0; i < n; i++) if (units[i] == u) live = true;
        if (!live) { it = g_sqIk.erase(it); continue; }
        SqIkFoot& r = it->second;
        if (r.raw != r.S && t - r.rawT >= 0.03) {
            r.S = r.raw;
            if (r.S) {   // a down edge = LP1's plant
                g_sqIkEdges++;
                if (r.air) g_sqIkAir++;
                else todo.push_back({u, {r.pos[0], r.pos[1], r.pos[2]}, (int)(it->first & 0xFF)});
            }
        }
        ++it;
    }
    ReleaseSRWLockExclusive(&g_sqIkLock);
    for (auto& pl : todo) {
        float speed = 999.f;
        double lastAct = -9.0;
        for (auto& m : g_m) if (m.unit == pl.u) { speed = m.ikSpeed; lastAct = m.actPlantAt; }
        if (speed >= g_sqIkStand) { g_sqIkMoving++; continue; }   // moving: LP2's own contacts plant
        g_sqIkWould++;   // the rule would plant here; within 0.4 s of an act-table plant on the same body = a double
        if (fabs(Now() - lastAct) < 0.4) g_sqIkDup++;
        if (!g_sqIkOn) continue;
        if (SqFootCall(pl.u, pl.pos, pl.joint)) g_sqIkPlants++; else g_sqIkFail++;
    }
    SqActFrame();
}

// Squad7 round 3 (2026-12-08): the member's motion speed while a scaled move lasts (LP1's patrol run (2, 6) goes
// 5.19 m/s, its walk (2, 5) 1.34 m/s; ours ran / walked them at LP2's 3.7 / 1.7 m/s). uCharacterBase mBaseMotSpd
// +0xD4C plays the motions (and their root motion, steps) faster / slower; 1 again when the move ends. LP2 writes it
// back to 1 itself (read back 1 within 0.3 s of a single write), so it is written every frame of the move.
void MotFrame(Member& m) {
    float want = (m.mode == kLp1SquadMove && Awake(m) && !m.vs) ? m.motSpd : 1.f;
    if (want == 1.f && m.motNow == 1.f) return;   // LP2 sets it back to 1 on its own (each action): write it every frame
    if (Wr(m.unit + 0xD4C, want)) m.motNow = want;
}

void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto& m : g_m) m.driving = false;
    g_m.clear();
    g_stage = stage ? stage : "";
    g_active = false;
    if (!g_on || g_stage.empty() || g_stage != g_prefixStage) return;
    ReadLiveSettings();
    std::string why;
    if (!LoadSquad(g_stage, &why)) { Event("%s: %s", g_stage.c_str(), why.c_str()); return; }
    g_active = true;
    g_lastScan = 0;
    Lp1SquadNavLoad(g_nav ? g_stage.c_str() : "");   // Squad3 2026-11-24
    g_trailCount = g_trailHead = g_steady = 0;
    g_tgtLife.clear();   // Squad3 2026-11-24
    g_tpFallback = g_jumps = g_paths = g_fallbacks = g_turnActs = g_turnMotions = g_turnSmall = 0;
    g_sqIkCalls = g_sqIkEdges = g_sqIkPlants = g_sqIkMoving = g_sqIkAir = g_sqIkFail = 0;   // Squad7 2026-12-09
    g_sqActPlants = g_sqActFail = g_sqIkWould = g_sqIkDup = 0;
    for (auto& a : g_sqActAcc) a = 0.f;
    for (auto& a : g_sqActKind) a = 0;
    AcquireSRWLockExclusive(&g_sqIkLock); g_sqIk.clear(); for (LiveRef& r : g_sqIkUnits) r = nullptr; ReleaseSRWLockExclusive(&g_sqIkLock);
    Lp1Ak10LastStomp(&g_stompSeen, nullptr);   // Squad12 2026-12-02: only stomps of this load
    // Squad7 2026-11-28: the squad VS's 200 m hold starts at the load (before the opening cut-scenes freeze the world and
    // before its first frames could set it up); the first frame releases it if you are already near
    Scan();
    g_lastScan = 0;
    for (auto& m : g_m) if (m.vs && Present(m)) VsHoldFrame(m);
    Event("%s: %u squad members (lpc\\%s\\squad), brain 0x%08X, side %d, drive %d", g_stage.c_str(), (unsigned)g_m.size(),
          g_stage.c_str(), g_think, g_side, g_drive);
}
// Squad7 2026-11-28: while an LP1 cut-scene plays the squad driver waits. lp1_demo.cpp freezes the gameplay lines under
// a demo (LP1 stops the world under its demos too), so a member on a scripted run (s223's 13/1 run to npc_move[0x20]
// during d22x01) made no progress, counted as stuck, and the out-of-view fallback put it at its goal (Squad6 / Retour:
// 3-5 FALLBACK lines per run, on main too). LP1 moves nobody that way. Under a demo: no squad clock, no member frames;
// after it every move starts its stuck timer anew. [LP1Test] SquadDemoWait=1 (0 = drive on as before; g_demoWait above).
bool g_wasDemo;
unsigned g_demoFrames;
void OnFrame(const char*, double now, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    bool demo = g_demoWait && g_active && Lp1DemoPlaying();
    if (demo) { g_wasDemo = true; g_demoFrames++; return; }
    if (g_wasDemo) {
        g_wasDemo = false;
        for (auto& m : g_m) { m.lastProgress = 0; m.stuckSince = 0; }
        Event("cut-scene over: squad driver on again (%u frames waited)", g_demoFrames);
    }
    if (dt > 0.f && dt < 0.5f) g_sqClock += dt;   // Squad6 2026-11-26: game time (see Now())
    if (g_sqGameClock) now = g_sqClock;
    if (!g_active || g_m.empty()) return;
    if (now - g_lastScan > 0.5) { Scan(); g_lastScan = now; }
    else for (auto& m : g_m) if (m.unit && !Alive(m.unit)) { Scan(); break; }
    u8* me = Me();
    if (me) SampleTrail(me, now);
    StompBrace(now);   // Squad12 2026-12-02
    for (auto& m : g_m) { MemberFrame(m, me, dt, now); GaitFrame(m, dt); MotFrame(m); }
    SqIkFrame();   // Squad7 2026-12-09
    FightDamage(now);   // Squad3 2026-11-24
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto& m : g_m) { m.unit = nullptr; m.ctrl = nullptr; m.driving = false; m.pausedThink = nullptr; }
    g_active = false;
}
const Lp1StageHook kHook = {"squad", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

Member* At(int h) { return h >= 0 && h < (int)g_m.size() ? &g_m[h] : nullptr; }
const char* Who(const char* w) { return w && *w ? w : "api"; }
const char* ModeName(int m) { return m == kLp1SquadHold ? "hold" : m == kLp1SquadFollow ? "follow" : m == kLp1SquadMove ? "move" : "free"; }

float IniF(const wchar_t* key, float def) {
    wchar_t b[64];
    GetPrivateProfileStringW(L"LP1Test", key, L"", b, 64, (g_gameDir + L"\\LPC.ini").c_str());
    return b[0] ? (float)_wtof(b) : def;
}

}  // namespace

// ================================================================ API
int Lp1SquadCount() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_active ? (int)g_m.size() : 0; }
int Lp1SquadFindRecord(int id) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (int i = 0; g_active && i < (int)g_m.size(); i++) if (g_m[i].recordId == id) return i;
    return -1;
}
int Lp1SquadFindMember(int member, int group) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (int i = 0; g_active && i < (int)g_m.size(); i++)
        if (g_m[i].member == member && (group < 0 || g_m[i].group == group)) return i;
    return -1;
}
int Lp1SquadFindUnit(const void* unit) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (int i = 0; g_active && unit && i < (int)g_m.size(); i++) if (g_m[i].unit == unit) return i;
    return -1;
}
bool Lp1SquadGet(int h, Lp1SquadMember* o) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !o) return false;
    memset(o, 0, sizeof(*o));
    o->handle = h; o->recordId = m->recordId; o->recordIndex = m->recordIndex; o->group = m->group; o->member = m->member;
    o->leader = m->leader; o->vs = m->vs; o->pilot = m->pilot; o->present = Present(*m); o->awake = Awake(*m); o->mode = m->mode;
    memcpy(o->goal, m->goal, sizeof(o->goal));
    if (o->present) {
        Pos(m->unit, o->pos);
        o->yaw = YawOf(m->unit);
        o->alive = LifeOf(*m, &o->life) && o->life > 0.f;
        Rd(m->unit + 0x18D4, &o->lifeMax);
        o->unit = m->unit;
    }
    return true;
}
bool Lp1SquadMoveTo(int h, const float pos[3], bool run, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !pos || !Present(*m) || m->vs) return false;
    m->gesture = false;   // Leader 2026-11-26: a move ends an LP1 gesture
    StartMove(*m, pos, run);
    m->mode = kLp1SquadMove;
    m->pathTried = false;   // Squad3 2026-11-24: plan anew
    m->replans = 0;
    Event("%s: member #%d %s to %.0f %.0f %.0f", Who(who), m->recordId, run ? "runs" : "walks", pos[0], pos[1], pos[2]);
    return true;
}
// Squad7 round 3 (2026-12-08): the motion speed of the move just started (MotFrame; 1 = LP2's)
// Squad7 2026-12-09: LP1's plants at an act's start (kSqActRules above)
bool Lp1SquadActPlants(int h, int kind, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    (void)who;
    return SqActStart(g_active ? At(h) : nullptr, kind);
}
// Squad7 2026-12-09: the current move ends within `cm` of its goal (g_arrive's 90 cm left the s223 leader 60-90 cm short
// of LP1's glass-hatch spot: he knelt there short of the hatch)
bool Lp1SquadArriveWithin(int h, float cm) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || m->vs || m->mode != kLp1SquadMove || !(cm > 5.f)) return false;
    m->arriveOnce = cm;
    return true;
}
bool Lp1SquadMotionScale(int h, float scale) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || m->vs || m->mode != kLp1SquadMove || !(scale > 0.2f && scale < 3.f)) return false;
    m->motSpd = scale;
    return true;
}
// Squad8 2026-11-28: LP1's ACT 0x2500 (cThinkNpc, after ACT 0x1100 turned it to its move target): the wire goes out from
// where the member stands, at the move target, and it climbs over where the wire hit. Real LP1 s223 leader (Squad2's
// lp1_leader.out, Squad6's lp1_tour1.json): fires from his (2, 0) spot 17133 70 -48420 (npc_move[1]), the wire hits
// 16468 882 -48450, inside the walkway rail's gap (z -48707 .. -48357, the broken part), he climbs over onto 16331 940
// -48457. Ours ran 4.9 m south-west to lp1_grapple.py's spot 9 (foot 16768 70 -48732) and went up over the rail post
// at z -48732. The aim: the target + aimUp cm (LP1's NPC aim height; the line from his hand then meets the rim inside
// the gap). A shot that doesn't stick falls back to the old move (spot routing). [LP1Test] SquadLp1Shot=1.
// LP2's scripted anchor shot (uHuman::vfunc_502) puts the anchor AT mShootTargetPos (no flight, no collision: Pace), so
// the wire's end is found first the way LP1's flying wire finds it: sPlanetCollision::lineTest 0x0083F980 (bullet list 2,
// mask 0x40800, as lp1_ledge.cpp / LP1's wire test) from the hand (+130 cm) through the aim point, up to 1.5x as far.
bool WireLine(const float a[3], const float b[3], float hit[3]) {
    using LineTest_t = int(__fastcall*)(void* col, void* edx, const float* line, float* hit, float* plane, int p4, int list,
                                        unsigned mask, int p7, int p8, unsigned* p9, int p10, int p11);
    void* col = nullptr;
    if (!Rd((const void*)0x018DE7E4, &col) || !col) return false;
    float line[8] = {a[0], a[1], a[2], 0, b[0], b[1], b[2], 0}, h[4] = {0, 0, 0, 0}, pl[8] = {0};
    int r = 0;
    Lp2LockSnap lp2snap;
    __try { r = ((LineTest_t)0x0083F980)(col, nullptr, line, h, pl, 0, 2, 0x40800, -1, -1, nullptr, 1, 0); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap, "lp1_squad.cpp:WireLine")) { return false; }
    if (!r) return false;
    hit[0] = h[0]; hit[1] = h[1]; hit[2] = h[2];
    return true;
}
bool Lp1SquadGrappleTo(int h, const float target[3], float aimUp, const char* who) {
    static int on = GetPrivateProfileIntW(L"LP1Test", L"SquadLp1Shot", 1, (g_gameDir + L"\\LPC.ini").c_str());
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    float p[3];
    if (!on || !g_anchor || !m || !target || !Present(*m) || m->vs || m->anchoring || !Pos(m->unit, p)) return false;
    if (target[1] - p[1] < 250.f || Dist3(p, target) > 2200.f) return false;   // not up a floor / out of the wire's reach
    m->gesture = false;
    StartMove(*m, target, true);
    m->mode = kLp1SquadMove;
    m->pathTried = false;
    m->replans = 0;
    m->hasSpot = m->viaSpot = false;
    float aim[3] = {target[0], target[1] + aimUp, target[2]};
    {   // where LP1's wire would stick: the first wall / rim on the line (the walkway rim at x 16418, 80 cm under its floor)
        float hand[3] = {p[0], p[1] + 130.f, p[2]}, farPt[3], hit[3];
        for (int i = 0; i < 3; i++) farPt[i] = hand[i] + (aim[i] - hand[i]) * 1.5f;
        if (!WireLine(hand, farPt, hit) || Dist3(hand, hit) > 2200.f) {
            Event("%s: member #%d: LP1's wire from here at %.0f %.0f %.0f meets nothing: the old move", Who(who), m->recordId, aim[0], aim[1], aim[2]);
            return false;
        }
        float d = Dist3(hand, hit);
        for (int i = 0; i < 3; i++) aim[i] = hit[i] - (hit[i] - hand[i]) / d * 10.f;   // 10 cm short, on our side of it
    }
    double now = Now();
    m->lastAnchor = now;
    if (!StartAnchor(*m, aim, target, now)) return false;
    m->lp1Shot = true;
    Event("%s: member #%d fires the wire from where it stands at %.0f %.0f %.0f (LP1 ACT 0x2500)", Who(who), m->recordId, aim[0], aim[1], aim[2]);
    return true;
}
bool Lp1SquadFace(int h, float yawDeg, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m)) return false;
    m->faceYaw = yawDeg;
    m->facing = true;
    m->faceRate = 360.f;
    Event("%s: member #%d faces %.0f deg", Who(who), m->recordId, yawDeg);
    return true;
}
// Squad9 2026-11-29: LP1's act 0x1100 outside a fight: the member stands and turns to its move target before the next
// leg (run / jump) starts; the leg waits for it (lp1_events.cpp NpcLegTurn). The turn takes `seconds` (LP1's time).
bool Lp1SquadTurn(int h, float yawDeg, float seconds, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m) || m->vs) return false;
    float e = yawDeg - YawOf(m->unit);
    while (e > 180.f) e -= 360.f;
    while (e < -180.f) e += 360.f;
    if (m->mode == kLp1SquadMove) {   // still on a leg: stop there (the script moved on: LP1's next act replaces it)
        float p[3];
        if (Pos(m->unit, p)) memcpy(m->goal, p, sizeof(p));
        m->mode = kLp1SquadHold;
        if (m->driving) { SafeReq(m->unit, 0, 0); m->settleUntil = Now() + 0.6; }
    }
    m->faceYaw = yawDeg;
    m->facing = true;
    m->faceRate = seconds > 0.05f ? (fabsf(e) / (seconds * 0.8f) > 90.f ? fabsf(e) / (seconds * 0.8f) : 90.f) : 720.f;   // done a little before the time
    // Squad7 2026-12-09: LP1's ACT 0x1100 is uHuman's turn act (0, 0x11), LP1 0x00830F20: motion 0xC / 0xD (90 deg, 17
    // frames) up to 112.5 deg, else 0xE / 0xF (180 deg, 25 frames), the unit pulled toward the move target. Ours set the
    // heading (TurnToward above): a body that rotated on the spot without its turn motion. Now LP1's act plays
    // (lp1_leadermot.cpp Lp1SquadTurnMotion: LP1's motions, the unit turned along them, ends on its own) and the heading
    // is left to it ([LP1Test] SquadTurnMotion=1; 0 = TurnToward as before). LP2's own port of the act (0, 0x11) did not
    // turn a brain-paused body (probe 2026-12-09).
    float p[3];
    bool motion = false;
    if (g_turnMotion && fabsf(e) <= 3.96f) g_turnSmall++;
    if (g_turnMotion && fabsf(e) > 3.96f && Pos(m->unit, p)) {   // LP1 asks for the act beyond 0x2D of 4096 (cond 9)
        float r = yawDeg * kPi / 180.f, aim[3] = {p[0] + sinf(r) * 1000.f, p[1], p[2] + cosf(r) * 1000.f};
        if (Lp1SquadTurnMotion(h, yawDeg, aim, who) > 0.f) { m->facing = false; motion = true; g_turnMotions++; }
    }
    Event("%s: member #%d turns %.0f deg to %.0f in %.2f s (LP1 act 0x1100%s)", Who(who), m->recordId, e, yawDeg, seconds, motion ? ", LP1 turn motion" : "");
    g_turnActs++;   // Squad7 round 3: door "mission squad" turnActs
    return true;
}
bool Lp1SquadSetMode(int h, int mode, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m) || mode < kLp1SquadFree || mode > kLp1SquadFollow || (m->vs && mode != kLp1SquadFree)) return false;
    if (m->gesture) { m->gesture = false; SafeReq(m->unit, 0, 0); }   // Squad8 2026-11-28: a mode ends an LP1 gesture (a member's hand signal)
    if (m->driving) ResumeBrain(*m);
    if (mode == kLp1SquadHold) Pos(m->unit, m->goal);
    m->mode = mode;
    Event("%s: member #%d mode %s", Who(who), m->recordId, ModeName(mode));
    return true;
}
// Leader 2026-11-26: an LP1 gesture (the leader's act (2, n), lp1_leadermot.cpp) owns the body: brain paused, no drive.
// Off: stand (act 0), the brain back, hold where it is now.
// Squad12 2026-12-02: a member's stomp brace (3, 0x13) is playing (lp1_events.cpp holds its gestures back meanwhile)
bool Lp1SquadBracing(int h) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    return m && m->bracing;
}
// VsDetail2 2026-12-09 (s223_ai_grapple failed every time since Squad12's f0f25a22): s223's script says CMD B 0x10 (the
// idle hand signal (2, 0x10), act 0x1002) to members 1 / 2 every 0.25 s while they wait at the lock door, and the gesture
// came back each time a mode / move ended it. With [LP1Test] SquadHandSignals=2 (default) it took a member the door or
// SquadMode had put in Follow (brain paused, no drive: it never went to the grapple spot), and during a wire it was
// requested although Lp1SquadGesture refused it (anchoring): the body flipped 0x2500 / 0x1002 every frame and never rose
// (4.0 s -> "grapple failed", catch-up teleport). A member on its wire, or a non-leader in Follow (ours; LP1 has no
// Follow), takes no LP1 gesture: Lp1LeaderGesture asks this first and requests nothing.
bool Lp1SquadGestureBlocked(int h) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    return m && Present(*m) && !m->vs && (m->anchoring || (!m->leader && m->mode == kLp1SquadFollow));
}
bool Lp1SquadGesture(int h, bool on, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m) || m->vs) return false;
    if (on == m->gesture) return true;
    if (on) {
        if (m->anchoring) return false;
        if (!Awake(*m)) return false;   // Squad12 2026-12-02: pausing a brain before LP2 set the unit up left it unset (act 0xFFFF, undrawn)
        PauseBrain(*m);
        m->gesture = true;
        m->path.clear();
    } else {
        m->gesture = false;
        if (m->driving) ResumeBrain(*m); else SafeReq(m->unit, 0, 0);
        Pos(m->unit, m->goal);
        m->mode = kLp1SquadHold;
    }
    Event("%s: member #%d gesture %s", Who(who), m->recordId, on ? "on (brain paused)" : "off (stand, hold here)");
    return true;
}
bool Lp1SquadTeleport(int h, const float pos[3], float yawDeg, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !pos || !Present(*m)) return false;
    Wr(m->unit + 0x30, pos[0]); Wr(m->unit + 0x34, pos[1]); Wr(m->unit + 0x38, pos[2]);
    SafeEuler(m->unit, yawDeg * kPi / 180.f);
    if (m->mode == kLp1SquadHold || m->mode == kLp1SquadMove) { memcpy(m->goal, pos, 12); if (m->driving) ResumeBrain(*m); m->mode = kLp1SquadHold; }
    Event("%s: member #%d teleported to %.0f %.0f %.0f (%.0f deg)", Who(who), m->recordId, pos[0], pos[1], pos[2], yawDeg);
    return true;
}
bool Lp1SquadDespawn(int h, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m)) return false;
    ResumeBrain(*m);
    bool ok = SafeKill(m->unit);
    if (m->ctrl && Alive(m->ctrl)) SafeKill(m->ctrl);
    Event("%s: member #%d despawned%s", Who(who), m->recordId, ok ? "" : " (kill faulted)");
    m->unit = nullptr; m->ctrl = nullptr;
    return ok;
}
bool Lp1SquadWake(int h, const char* who) {
    int g;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        Member* m = g_active ? At(h) : nullptr;
        if (!m) return false;
        g = m->group;
    }
    Lp1MissionWake(g, Who(who));
    return true;
}

// ---------------------------------------------------------------- fights (Squad3 2026-11-24; lp1_squad.h)
namespace {
Member* Fighter(int h) {
    Member* m = g_active ? At(h) : nullptr;
    return m && Present(*m) && Awake(*m) && !m->vs ? m : nullptr;
}
}  // namespace
bool Lp1SquadHasTarget(int h, int kind) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    float p[3];
    if (!m || kind != 3 || !Pos(m->unit, p)) return false;
    return (m->fightTgt && AliveChar(m->fightTgt)) || SquadAkrid(m->unit, p) != nullptr;   // Foes2: LP1's search
}
bool Lp1SquadSelectTarget(int h, int kind, float pos[3]) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    float p[3];
    if (!m || kind != 3 || !Pos(m->unit, p)) return false;
    u8* t = SquadAkrid(m->unit, p);   // Foes2 2026-12-03: LP1's search (on screen, seen)
    if (!t) return false;
    if (m->mode == kLp1SquadMove) { ResumeBrain(*m); m->mode = kLp1SquadHold; Pos(m->unit, m->goal); }
    m->fightTgt = t;
    m->thinkTgt.set(t);
    m->fightUntil = Now() + 1.0;
    if (pos) Pos(t, pos);
    return true;
}
// Foes3 2026-12-04 (s223 Trilid kills, parity s223-EN16): LP1's cThink conditions 0x6000001C / 1E / 1F test think +0x38,
// the unit cmd 0x60000025 (LP1 0x006C5570) put there, not the nearest enemy (Script3's reading: Nearest 60 m). LP1n
// (Frida lp1_shottrace + hitlog, Foes3 run md_a): after its Trilid dies the fight loop 0x00C73580 finds +0x38 empty,
// so "IF 6000001C 1388 BREAK" doesn't break: the member stands, fires its 4 rounds and picks the next Akrid ~3.3 s later.
// Ours broke out to the patrol walk (another Trilid was within 50 m) and fought again ~6 s later. [LP1Test] SquadThinkTarget=1.
bool Lp1SquadThinkTarget(int h, float pos[3]) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m) return false;
    u8* t = m->thinkTgt.getQuick();
    if (!t || !AliveChar(t)) { m->thinkTgt.clear(); return false; }
    return Pos(t, pos);
}
// Foes3 2026-12-04 (parity s223-SQ23): LP1n, s223 ending tour (work\scratch\foes3\end_b_lp1_vs.json, sampled every
// 0.15 s after 13/26): the Green Eye's foot shape hit (3500, entry 6) puts the squad uVs04 into act (3, 3) and it goes
// 17 m away from the Green Eye in ~2 s (3179 -51217 -> 3384 -49944), then its fight program goes on. LP2's uVs04 has
// the same act (3, 3), but asked for by us (no hit record) it slides ~3.7 m: so the act plays and we push the body away
// from the hit at [LP1Test] SquadVsKnockSpeed (1900 cm/s) decaying by SquadVsKnockDecay (1.4 / s): ~13 m in 2 s (LP1 12.9 m in the 2 s sampled, 16.5 m by the next 3 s snapshot).
bool Lp1SquadVsKnock(int h, const float from[3]) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    float p[3];
    if (!m || !m->vs || !Present(*m) || !Pos(m->unit, p) || g_knockSpeed <= 0.f) return false;
    float dx = p[0] - from[0], dz = p[2] - from[2], d = sqrtf(dx * dx + dz * dz);
    if (d < 1.f) { dx = 0.f; dz = 1.f; d = 1.f; }
    m->knockDir[0] = dx / d; m->knockDir[1] = dz / d;
    m->knockSpeed = g_knockSpeed;
    m->knockUntil = Now() + g_knockSeconds;
    SafeEuler(m->unit, atan2f(-dx, -dz));   // facing the hit: (3, 3) throws it backwards
    SafeReq(m->unit, 3, 3);
    Event("VS #%d: knocked by a hit from %.0f %.0f %.0f: LP1's act (3, 3), pushed away for %.1f s", m->recordId, from[0], from[1],
          from[2], g_knockSeconds);
    return true;
}
bool Lp1SquadAimAt(int h, float up, float aim[3]) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    if (!m || !m->fightTgt) return false;
    m->aimUp = up;
    if (aim && Pos(m->fightTgt, aim)) aim[1] += up;
    m->fightUntil = Now() + 1.0;
    return true;
}
bool Lp1SquadFire(int h, int slot) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    if (!m || !m->fightTgt || slot < 0 || slot > 7) return false;
    m->fireSlot = slot;
    m->fightUntil = Now() + 1.0;
    return true;
}
bool Lp1SquadAdvance(int h, int how) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    if (!m || !m->fightTgt) return false;
    m->advance = how;
    m->advanceUntil = Now() + 0.2;   // LP1 asks again every frame while it advances
    m->fightUntil = Now() + 1.0;
    return true;
}
bool Lp1SquadFaceTarget(int h) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    if (!m || !m->fightTgt) return false;
    m->advance = 0;
    m->fightUntil = Now() + 1.0;
    return true;
}
// LP1 act 0x0400 (mode 0 step 4): the squad's jump, e.g. up the 1.3 m step out of s223's pit to hm41_move[0x3C]
// (C73080 "ACTW 400" right after turning to it). LP2 humans have the same act: (0, [LP1Test] SquadJumpAct = 4).
bool Lp1SquadJump(int h, const float* faceTo) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = Fighter(h);
    if (!m || !g_jumpAct) return false;
    double now = Now();
    if (now < m->jumpUntil) return true;
    PauseBrain(*m);
    // Squad9 2026-11-29: LP1's ACTW 0x400 comes after its act 0x1100 turned the member to the move target (s223 split-up:
    // out of the pit toward hm41_move[0x3C]); ours jumped along the run it came in on (south) and fell back into the pit
    if (faceTo) {
        float q[3];
        if (Pos(m->unit, q) && (faceTo[0] - q[0]) * (faceTo[0] - q[0]) + (faceTo[2] - q[2]) * (faceTo[2] - q[2]) > 100.f)
            SafeEuler(m->unit, atan2f(faceTo[0] - q[0], faceTo[2] - q[2]));
        m->facing = false;
    }
    if (m->mode == kLp1SquadHold) m->holdAfterJump = true;   // Squad9: hold where it lands, not back at the take-off
    bool ok = SafeReq(m->unit, 0, g_jumpAct);
    m->jumpUntil = now + 1.2;
    m->lastProgress = 0;
    float p[3] = {};
    Pos(m->unit, p);
    Event("member #%d jumps (LP1 act 0x0400 -> LP2 act (0, %d)%s) at %.0f %.0f %.0f", m->recordId, g_jumpAct, ok ? "" : " FAILED", p[0], p[1], p[2]);
    g_jumps++;
    return ok;
}
bool Lp1SquadFighting(int h) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    return m && FightActive(*m, Now());
}

std::string Lp1SquadPrefix(const std::string& stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_prefixStage.clear();
    if (!g_on || stage.empty()) return "";
    std::string rel = "lpc\\redirect_squad_" + stage + ".txt";
    if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end())).c_str()) == INVALID_FILE_ATTRIBUTES)
        return "";
    g_prefixStage = stage;
    ReadLiveSettings();
    Log("lp1 squad: %s goes in front of the %s tables (Wayne's squad)", rel.c_str(), stage.c_str());
    return rel;
}

void Lp1SquadInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Squad", 1, ini.c_str()) != 0;
    ReadLiveSettings();
    g_followFar = IniF(L"SquadFollowFar", g_followFar);
    g_followNear = IniF(L"SquadFollowNear", g_followNear);
    g_catchUp = IniF(L"SquadCatchUp", g_catchUp);
    g_aimCap = IniF(L"SquadAimCap", g_aimCap);   // Squad3 2026-11-24
    g_akridSight = (int)IniF(L"SquadAkridSight", (float)g_akridSight);
    g_knockSpeed = IniF(L"SquadVsKnockSpeed", g_knockSpeed);   // Foes3 2026-12-04
    g_knockDecay = IniF(L"SquadVsKnockDecay", g_knockDecay);
    g_knockSeconds = IniF(L"SquadVsKnockSeconds", g_knockSeconds);   // Foes2 2026-12-03
    g_dmgScale = IniF(L"SquadDamageScale", g_dmgScale);   // Squad3 2026-11-24
    g_dmgLp1 = (int)IniF(L"SquadDamage", (float)g_dmgLp1);   // Squad4 2026-11-24: LP1's rounds (see FightDamage)
    g_roundLp1 = IniF(L"SquadRoundLp1", g_roundLp1);
    g_fallbackSec = IniF(L"SquadFallbackSeconds", g_fallbackSec);   // Squad3 2026-11-24
    g_jumpAct = (int)IniF(L"SquadJumpAct", (float)g_jumpAct);   // Squad3 2026-11-24
    Lp1MissionAddHook(&kHook);
    if (!g_on) { Log("lp1 squad: off ([LP1Test] Squad=0): LP1 friendly NPCs stay out"); return; }
    HookCode((void*)0x00908900, (void*)hkThinkFactory, (void**)&oThinkFactory, "think factory 0x00908900 (LP1 squad brains)");
    Log("lp1 squad: on (brain for LP1 NPCs 0x%08X, side %d, drive %d)", g_think, g_side, g_drive);
}

// ================================================================ door
Json Lp1SquadJson() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json o = Json::Object();
    o["ok"] = true;
    o["on"] = g_on;
    o["stage"] = g_stage;
    o["active"] = g_active;
    char b[32];
    _snprintf_s(b, _TRUNCATE, "0x%08X", g_think);
    o["brain"] = b;
    o["side"] = g_side;
    o["drive"] = g_drive;
    o["brainsHandedOut"] = (int)g_subs;
    o["nav"] = Lp1SquadNavStatus();   // Squad3 2026-11-24
    o["teleportsOurs"] = (int)g_tpFallback; o["jumps"] = (int)g_jumps; o["turnActs"] = (int)g_turnActs; o["turnMotions"] = (int)g_turnMotions; o["turnSmall"] = (int)g_turnSmall; { unsigned a = 0, b = 0, c = 0, d = 0; Lp1SquadTurnCounters(&a, &b, &c, &d); o["turnMotionEnds"] = (int)b; o["turnMotionLate"] = (int)c; o["turnMotionCut"] = (int)d; } o["ik"]["on"] = g_sqIkOn; o["ik"]["stand"] = (double)g_sqIkStand; o["ik"]["calls"] = (int)g_sqIkCalls; o["ik"]["edges"] = (int)g_sqIkEdges; o["ik"]["plants"] = (int)g_sqIkPlants; o["ik"]["moving"] = (int)g_sqIkMoving; o["ik"]["air"] = (int)g_sqIkAir; o["ik"]["fail"] = (int)g_sqIkFail; o["ik"]["would"] = (int)g_sqIkWould; o["ik"]["dup"] = (int)g_sqIkDup; o["act"]["on"] = g_sqActOn; o["act"]["plants"] = (int)g_sqActPlants; o["act"]["fail"] = (int)g_sqActFail; for (int k = 0; k < kSqActKinds; k++) o["act"]["kinds"][std::to_string(k)] = (int)g_sqActKind[k]; o["paths"] = (int)g_paths;
    o["stuckTeleport"] = g_stuckTp; o["damageScale"] = g_dmgScale; o["damageLp1"] = g_dmgLp1; o["lp1Rounds"] = (int)g_lp1Rounds; o["fallbacks"] = (int)g_fallbacks; o["stompBraces"] = (int)g_braces;   // Squad12 2026-12-02
    o["stompBracesVs"] = (int)g_vsBraces;   // End9 2026-12-08
    o["fireCycle"] = g_fireCycle; o["vsRange"] = g_vsRange; o["vsHolds"] = (int)g_vsHolds; o["vsReleases"] = (int)g_vsReleases;   // Squad7 2026-11-28
    o["demoWait"] = g_demoWait; o["demoFrames"] = (int)g_demoFrames;
    o["footWait"] = g_footWait; o["footCaps"] = (double)g_footCaps;   // Squad7 2026-12-08
    Json arr = Json::Array();
    for (int i = 0; i < (int)g_m.size(); i++) {
        Member& m = g_m[i];
        Json r = Json::Object();
        r["h"] = i; r["id"] = m.recordId;
        if (m.vs) { r["vsLeg"] = m.vsLeg; r["vsMoving"] = m.vsMoving; r["vs"] = true; r["pilotId"] = m.pilotId; char pb[24]; _snprintf_s(pb, _TRUNCATE, "%p", m.pilot); r["pilot"] = pb; } r["group"] = m.group; r["member"] = m.member; r["leader"] = m.leader;
        r["present"] = Present(m); r["awake"] = Awake(m); r["mode"] = ModeName(m.mode); r["driving"] = m.driving; r["anchoring"] = m.anchoring; r["motSpd"] = m.motNow;   /* Squad7 round 3 */
        r["path"] = (int)m.path.size(); r["pathI"] = (int)m.pathI;
        r["fighting"] = FightActive(m, Now()); r["fires"] = (int)m.fires; r["shots"] = (int)m.shots;   // Squad3 2026-11-24
        r["fireSkips"] = (int)m.fireSkips;   // Squad7 2026-11-28
        if (m.vs) { r["vsHeld"] = m.vsHeld; r["vsReleased"] = m.vsReleased; }
        if (Present(m)) {
            float p[3] = {}, life = 0.f, lifeMax = 0.f;
            Pos(m.unit, p);
            Json pj = Json::Array(); for (float v : p) pj.a.push_back(Json((double)(int)v)); r["pos"] = pj;
            r["yaw"] = (double)(int)YawOf(m.unit);
            if (LifeOf(m, &life)) r["life"] = life;
            Rd(m.unit + 0x18D4, &lifeMax); r["lifeMax"] = lifeMax;
            u8 a = 0, c2 = 0, c3 = 0, rno[4] = {};
            Rd(m.unit + 0xCD0, &a); Rd(m.unit + 0xCE2, &c2); Rd(m.unit + 0xCE3, &c3);
            for (int k = 0; k < 4; k++) Rd(m.unit + 0x18 + k, &rno[k]);
            _snprintf_s(b, _TRUNCATE, "%u/%u/%u", a, c2, c3); r["sideBytes"] = b;
            _snprintf_s(b, _TRUNCATE, "%02X %02X %02X %02X", rno[0], rno[1], rno[2], rno[3]); r["rno"] = b;
            unsigned short act = 0; Rd(m.unit + 0xB78, &act);
            _snprintf_s(b, _TRUNCATE, "0x%04X", act); r["actNo"] = b;
            DWORD st0 = 0, st1 = 0; Rd(m.unit + 0xCC0, &st0); Rd(m.unit + 0xCC4, &st1);
            _snprintf_s(b, _TRUNCATE, "%08X %08X", st1, st0); r["status"] = b;
            u8* tgt = nullptr; Rd(m.unit + 0x1194, &tgt);
            if (tgt) { DWORD t = 0; Rd(tgt + 0x1C, &t); _snprintf_s(b, _TRUNCATE, "0x%08X", t); r["target"] = b; }
            void* th = m.driving ? m.pausedThink : ThinkOf(m);
            DWORD vt = 0;
            if (th) Rd(th, &vt);
            const char* s = Sym(vt);
            _snprintf_s(b, _TRUNCATE, "%08X", vt); r["brainVtable"] = s ? s : b;
            _snprintf_s(b, _TRUNCATE, "%p", m.unit); r["unit"] = b;
        }
        if (m.mode == kLp1SquadMove || m.mode == kLp1SquadHold) {
            Json g = Json::Array(); for (float v : m.goal) g.a.push_back(Json((double)(int)v)); r["goal"] = g;
        }
        if (!m.gait.empty()) {   // Squad7 2026-12-08: per body act (LP2 +0xB78): seconds, cm, foot contacts
            Json gj = Json::Object();
            for (auto& kv : m.gait) {
                Json e = Json::Array();
                e.a.push_back(Json((double)(int)(kv.second.s * 100) / 100.0)); e.a.push_back(Json((double)(int)kv.second.cm)); e.a.push_back(Json((double)kv.second.steps));
                _snprintf_s(b, _TRUNCATE, "0x%04X", kv.first);
                gj[b] = e;
            }
            r["gait"] = gj;
            Json fj = Json::Array(); fj.a.push_back(Json((double)m.feet[0])); fj.a.push_back(Json((double)m.feet[1])); r["feet"] = fj;
        }
        arr.a.push_back(r);
    }
    o["members"] = arr;
    Json ev = Json::Array();
    for (auto& e : g_events) ev.a.push_back(Json(e));
    o["events"] = ev;
    return o;
}

// Foes3 2026-12-04: door "mission squad shots [since N]": the squad's rounds after shot N (oldest first, at most 500)
Json Lp1SquadShotsJson(unsigned since) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json o = Json::Object();
    o["ok"] = true;
    o["next"] = (double)g_shotSeq;
    Json arr = Json::Array();
    auto v3 = [](const float* f) { Json a = Json::Array(); for (int i = 0; i < 3; i++) a.a.push_back(Json((double)(int)f[i])); return a; };
    for (auto& r : g_shotLog) {
        if (r.seq <= since) continue;
        if (arr.a.size() >= 500) break;
        Json e = Json::Object();
        char b[16];
        e["seq"] = (double)r.seq; e["t"] = r.t; e["id"] = r.id;
        _snprintf_s(b, _TRUNCATE, "0x%08X", r.cls); e["cls"] = b;
        e["unit"] = r.unit; e["from"] = v3(r.from); e["tgt"] = v3(r.tgt); e["vel"] = v3(r.vel); e["aim"] = v3(r.aim);
        arr.a.push_back(e);
    }
    o["shots"] = arr;
    return o;
}

// "move <who> x y z [walk]" | "face <who> yaw" | "mode <who> free|hold|follow" | "tp <who> x y z [yaw]" |
// "despawn <who>" | "wake <who>" | "anchor <who> x y z" | "anchorret <who>";  who = h3 (handle) | #5 (record id) | m2 (LP1 member no., any group) | all
bool Lp1SquadCommandNow(const std::string& line, std::string* what, std::string* why) {
    std::vector<std::string> a;
    {
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && line[i] == ' ') i++;
            size_t j = i;
            while (j < line.size() && line[j] != ' ') j++;
            if (j > i) a.push_back(line.substr(i, j - i));
            i = j;
        }
    }
    if (a.size() >= 7 && a[0] == "path") {   // Squad3 2026-11-24: "path x0 y0 z0 x1 y1 z1": the walk path (test)
        float f0[3], f1[3];
        for (int i = 0; i < 3; i++) { f0[i] = (float)atof(a[1 + i].c_str()); f1[i] = (float)atof(a[4 + i].c_str()); }
        std::vector<Lp1NavPoint> pts;
        bool up = false;
        bool ok = Lp1SquadNavPath(f0, f1, &pts, &up);
        std::string s = ok ? "path:" : (up ? "no path (goal up a grapple link)" : "no path");
        char b[64];
        for (auto& q : pts) { _snprintf_s(b, _TRUNCATE, " (%.0f %.0f %.0f)", q.p[0], q.p[1], q.p[2]); s += b; }
        *what = s;
        if (!ok) { *why = s + "; " + Lp1SquadNavStatus(); return false; }
        return true;
    }
    if (a.size() < 2) { *why = "squad move|face|mode|tp|despawn|wake <h3|#id|m2|all> ... | path x0 y0 z0 x1 y1 z1"; return false; }
    std::vector<int> hs;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_active) { *why = "no squad in this stage (needs [LP1Test] Squad=1, Mission=1 and lpc\\redirect_squad_<stage>.txt)"; return false; }
        const std::string& w = a[1];
        if (w == "all") for (int i = 0; i < (int)g_m.size(); i++) hs.push_back(i);
        else if (w[0] == 'h') hs.push_back(atoi(w.c_str() + 1));
        else if (w[0] == '#') hs.push_back(Lp1SquadFindRecord(atoi(w.c_str() + 1)));
        else if (w[0] == 'm') hs.push_back(Lp1SquadFindMember(atoi(w.c_str() + 1), -1));
        else hs.push_back(atoi(w.c_str()));
    }
    auto f = [&](size_t i) { return i < a.size() ? (float)atof(a[i].c_str()) : 0.f; };
    int ok = 0;
    for (size_t k = 0; k < hs.size(); k++) {
        int h = hs[k];
        bool r = false;
        if (a[0] == "move") {
            float p[3] = {f(2), f(3), f(4)};
            if (hs.size() > 1) { p[0] += (float)((int)k % 3 - 1) * 150.f; p[2] += (float)((int)k / 3) * 150.f; }  // a loose group
            r = Lp1SquadMoveTo(h, p, !(a.size() > 5 && a[5] == "walk"), "door");
        } else if (a[0] == "face") r = Lp1SquadFace(h, f(2), "door");
        else if (a[0] == "mode") {
            std::string md = a.size() > 2 ? a[2] : "";
            int mo = md == "hold" ? kLp1SquadHold : md == "follow" ? kLp1SquadFollow : md == "free" ? kLp1SquadFree : -1;
            r = mo >= 0 && Lp1SquadSetMode(h, mo, "door");
        } else if (a[0] == "tp") { float p[3] = {f(2), f(3), f(4)}; r = Lp1SquadTeleport(h, p, f(5), "door"); }
        else if (a[0] == "despawn") r = Lp1SquadDespawn(h, "door");
        else if (a[0] == "act") {   // Squad3 2026-11-24 (test): "act <who> mode step": an LP2 action request on the body
            std::lock_guard<std::recursive_mutex> l(g_lock);
            Member* m = At(h);
            if (m && Present(*m)) {
                r = SafeReq(m->unit, (int)f(2), (int)f(3));
                Event("door: member #%d act (%d, %d)", m->recordId, (int)f(2), (int)f(3));
            }
        }
        else if (a[0] == "wake") r = Lp1SquadWake(h, "door");
        else if (a[0] == "turn") {   // Squad7 2026-12-09 (test): "turn <who> <deg> <secs>": hold (brain paused) and turn as ACT 0x1100
            {
                std::lock_guard<std::recursive_mutex> l(g_lock);
                Member* m = At(h);
                if (m && Present(*m)) { float q[3]; if (Pos(m->unit, q)) memcpy(m->goal, q, sizeof(q)); m->mode = kLp1SquadHold; PauseBrain(*m); m->settleUntil = Now() + 3.0; }
            }
            r = Lp1SquadTurn(h, f(2), f(3), "door");
        }
        else if (a[0] == "gesture") {   // Leader 2026-11-26 (test): "gesture <who> <step>|end": LP1's leader act (2, step)
            if (a.size() > 2 && a[2] == "end") { Lp1LeaderGestureEnd(h, "door"); r = true; }
            else r = Lp1LeaderGesture(h, (int)f(2), nullptr, "door");
        }
        else if (a[0] == "anchor" || a[0] == "anchorret") {   // test: grapple to x y z (lands there) / take the wire back
            std::lock_guard<std::recursive_mutex> l(g_lock);
            Member* m = At(h);
            if (m && Present(*m)) {
                float p[3] = {f(2), f(3), f(4)};
                r = a[0] == "anchor" ? StartAnchor(*m, p, p, Now()) : SafeAnchorReturn(m->unit);
                Event("door: member #%d %s %.0f %.0f %.0f", m->recordId, a[0].c_str(), p[0], p[1], p[2]);
            }
        }
        else { *why = "unknown squad command '" + a[0] + "'"; return false; }
        if (r) ok++;
    }
    char b[96];
    _snprintf_s(b, _TRUNCATE, "squad %s: %d of %u member(s)", a[0].c_str(), ok, (unsigned)hs.size());
    *what = b;
    if (!ok) { *why = "no such member, or not present (door 'mission squad' lists them)"; return false; }
    return true;
}
