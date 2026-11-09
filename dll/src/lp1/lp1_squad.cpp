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
#include "lp1_grapple.h"   // Squad2 2026-11-08: grapple spots (a goal up a ledge: run to the spot's foot, wire to its rim)
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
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
int g_stuckTp = 1;         // SquadStuckTeleport: a scripted move that can't get through finishes by moving the unit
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
    __try { ((ReqAct_t)(*(void***)u)[0xE8 / 4])(u, nullptr, mode, step); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeEuler(u8* u, float yawRad) {
    __declspec(align(16)) float e[4] = {0.f, yawRad, 0.f, 0.f};
    __try { SetEuler(u, nullptr, e); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeKill(u8* u) {
    __try { ((Kill_t)(*(void***)u)[12])(u, nullptr); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// LP2's scripted grapple: uHuman::vfunc_502 (vtable +0x7D8, thiscall, no args; the FSM command "Event Anchor Shoot"
// 0x01029410) fires the anchor weapon in hand slot 6 (uWp00, every human has one) at uCharacterBase::mShootTargetPos
// (+0x1600) and sets mStatus 0x400000; uHuman 0x00C5F790 ("Event Anchor Return", 0x01029460) takes it back.
using Anchor_t = void(__fastcall*)(u8* self, void* edx);
using ClearStatus_t = void(__fastcall*)(u8* self, void* edx, DWORD lo, DWORD hi);   // uCharacter::vfunc_69 0x008CD260, RET 8
bool SafeAnchorShoot(u8* u, const float tgt[3]) {
    __try {
        float* st = (float*)(u + 0x1600);
        st[0] = tgt[0]; st[1] = tgt[1]; st[2] = tgt[2]; st[3] = 0.f;
        ((Anchor_t)(*(void***)u)[0x7D8 / 4])(u, nullptr);
        // vfunc_502 also sets mStatus 0x400000: with it the wire only swings (the FSM's scripted swing); without it
        // LP2 reels the human up to the anchor like the player's grapple. Clear it (vtable +0x114 = clear status bits)
        ((ClearStatus_t)(*(void***)u)[0x114 / 4])(u, nullptr, 0x400000, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeAnchorReturn(u8* u) {
    __try { ((Anchor_t)0x00C5F790)(u, nullptr); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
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
};
std::recursive_mutex g_lock;
std::vector<Member> g_m;
std::string g_stage, g_prefixStage;
bool g_active;                 // the squad ObjSet was loaded for this stage
double g_lastScan;
std::vector<std::string> g_events;  // last few, for the door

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

double Now() { static LARGE_INTEGER f = {}; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }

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
int DriveStep(Member& m, float dt, double now) {
    float p[3];
    if (!Pos(m.unit, p)) return 0;
    // Squad2 2026-11-08: a goal on a higher floor: run to the foot of the grapple spot that leads up there (3 = at it)
    const float* g = m.goal;
    m.hasSpot = false;
    if (g_anchor && !m.vs && m.goal[1] - p[1] > 250.f && now - m.spotFailAt > 8.0 && Lp1GrappleFind(p, m.goal, &m.spot)) {
        m.hasSpot = true;
        if (Dist2(p, m.spot.foot) <= 110.f) return 3;
        g = m.spot.foot;
    }
    float d = Dist2(p, g);
    if (g[1] - p[1] > 250.f) { if (d <= 300.f) return 2; }   // within 3 m of a goal on a higher floor: blocked (grapple)
    else if (d <= g_arrive) return m.hasSpot ? 3 : 1;           // Squad2 2026-11-08: at a spot's foot = 3
    float yaw = atan2f(g[0] - p[0], g[2] - p[2]) * 180.f / kPi;
    if (!g_drive) {   // slide: move the position, keep the brain
        float sp = (m.run ? 376.f : 150.f) * dt, f = sp < d ? sp / d : 1.f;
        float np[3] = {p[0] + (g[0] - p[0]) * f, p[1], p[2] + (g[2] - p[2]) * f};
        Wr(m.unit + 0x30, np[0]); Wr(m.unit + 0x38, np[2]);
        SafeEuler(m.unit, yaw * kPi / 180.f);
        return 0;
    }
    PauseBrain(m);
    TurnToward(m, yaw, dt, 540.f);
    unsigned short act = 0;
    Rd(m.unit + 0xB78, &act);
    int want = m.run ? 2 : 1;
    if ((act & 0xFF) != 0 || (act >> 8) != want) SafeReq(m.unit, 0, want);
    // stuck = the unit itself hasn't moved 50 cm in 2.5 s (the goal may change every frame while following)
    if (!m.lastProgress || Dist2(p, m.progPos) > 50.f) { memcpy(m.progPos, p, sizeof(p)); m.lastProgress = now; }
    else if (now - m.lastProgress > 2.5) return 2;
    return 0;
}
bool Teleport(Member& m, const float to[3], float yawDeg) {
    if (!Present(m)) return false;
    bool ok = Wr(m.unit + 0x30, to[0]) && Wr(m.unit + 0x34, to[1]) && Wr(m.unit + 0x38, to[2]);
    SafeEuler(m.unit, yawDeg * kPi / 180.f);
    m.lastProgress = 0;
    return ok;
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
    if (!SafeAnchorShoot(m.unit, aim)) { ResumeBrain(m); return false; }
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
    if (stuck && age > 0.3 && now - m.anchorRiseAt > 0.25 && rose > 120.f) {   // reeled up as far as it goes
        if (rose >= 0.5f * need) result = 1;
        else { result = 2; why = "the wire stuck too low"; }
    } else if (age > 4.0) { result = 2; why = stuck ? "still not up after 4 s" : "the wire didn't stick"; }
    else if (age > 1.5 && !stuck) { result = 2; why = "the wire didn't stick"; }
    if (!result) return 0;
    if (st & 0xC00000) SafeAnchorReturn(m.unit);
    m.anchoring = false;
    if (result == 1) {
        float yaw = atan2f(m.anchorLand[0] - p[0], m.anchorLand[2] - p[2]) * 180.f / kPi;
        float to[3] = {m.anchorLand[0], m.anchorLand[1] + 20.f, m.anchorLand[2]};
        Teleport(m, to, yaw);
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

void MemberFrame(Member& m, u8* me, float dt, double now) {
    if (!Present(m)) { m.driving = false; m.pausedThink = nullptr; return; }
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
    if (!Awake(m) || m.vs) return;   // the squad's VS: its brain drives it
    if (m.anchoring) {
        int r = AnchorStep(m, now);
        if (r == 2 && (m.mode == kLp1SquadMove || m.mode == kLp1SquadHold) && g_stuckTp) {   // fallback: put it there
            Teleport(m, m.anchorLand, YawOf(m.unit));
            Event("member #%d moved to %.0f %.0f %.0f instead", m.recordId, m.anchorLand[0], m.anchorLand[1], m.anchorLand[2]);
        }
        bool onward = m.viaSpot && r == 1 && Dist2(m.anchorLand, m.goal) > 2.f * g_arrive;   // Squad2 2026-11-08: up a spot, the goal further on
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
    float p[3];
    Pos(m.unit, p);
    switch (m.mode) {
    case kLp1SquadMove: {
        int r = DriveStep(m, dt, now);
        if ((r == 2 || r == 3) && WantsAnchor(m, p, m.goal, now) && TryAnchor(m, m.goal, now)) break;   // Squad2 2026-11-08: r 3 = at a spot
        if (r == 2 && g_stuckTp) {
            Event("member #%d stuck %.0f cm short of its goal: moved there", m.recordId, Dist2(p, m.goal));
            Teleport(m, m.goal, YawOf(m.unit));
            r = 1;
        } else if (r == 2) {
            Event("member #%d stuck %.0f cm short of its goal: holding there", m.recordId, Dist2(p, m.goal));
            memcpy(m.goal, p, sizeof(p));
            r = 1;
        }
        if (r == 1) {
            ResumeBrain(m);
            m.mode = kLp1SquadHold;
            Event("member #%d arrived at %.0f %.0f %.0f (hold)", m.recordId, m.goal[0], m.goal[1], m.goal[2]);
        }
        break;
    }
    case kLp1SquadHold: {
        u8* tgt = nullptr;
        Rd(m.unit + 0x1194, &tgt);
        if (tgt) m.busyUntil = now + 2.0;   // fighting: let the brain place itself
        if (m.driving) {
            int r = DriveStep(m, dt, now);
            if ((r == 2 || r == 3) && WantsAnchor(m, p, m.goal, now) && TryAnchor(m, m.goal, now)) break;   // Squad2 2026-11-08: r 3 = at a spot
            if (r == 2 && g_stuckTp) { Teleport(m, m.goal, YawOf(m.unit)); r = 1; }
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
        } else if (d > g_followFar + 60.f * (float)(m.slot % 4)) {
            m.run = true; m.lastProgress = 0; m.lastDist = 0;
            memcpy(m.goal, mp, sizeof(m.goal));
            DriveStep(m, dt, now);
        }
        break;
    }
    default:
        if (m.driving) ResumeBrain(m);
    }
    if (m.facing && !m.driving) {
        TurnToward(m, m.faceYaw, dt, 360.f);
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
    g_anchor = GetPrivateProfileIntW(L"LP1Test", L"SquadGrapple", g_anchor, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"SquadMode", L"hold", b, 32, ini.c_str());
    g_defaultMode = !_wcsicmp(b, L"free") ? kLp1SquadFree : !_wcsicmp(b, L"follow") ? kLp1SquadFollow : kLp1SquadHold;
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
    g_trailCount = g_trailHead = g_steady = 0;
    Event("%s: %u squad members (lpc\\%s\\squad), brain 0x%08X, side %d, drive %d", g_stage.c_str(), (unsigned)g_m.size(),
          g_stage.c_str(), g_think, g_side, g_drive);
}
void OnFrame(const char*, double now, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_active || g_m.empty()) return;
    if (now - g_lastScan > 0.5) { Scan(); g_lastScan = now; }
    else for (auto& m : g_m) if (m.unit && !Alive(m.unit)) { Scan(); break; }
    u8* me = Me();
    if (me) SampleTrail(me, now);
    for (auto& m : g_m) MemberFrame(m, me, dt, now);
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
    StartMove(*m, pos, run);
    m->mode = kLp1SquadMove;
    Event("%s: member #%d %s to %.0f %.0f %.0f", Who(who), m->recordId, run ? "runs" : "walks", pos[0], pos[1], pos[2]);
    return true;
}
bool Lp1SquadFace(int h, float yawDeg, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m)) return false;
    m->faceYaw = yawDeg;
    m->facing = true;
    Event("%s: member #%d faces %.0f deg", Who(who), m->recordId, yawDeg);
    return true;
}
bool Lp1SquadSetMode(int h, int mode, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Member* m = g_active ? At(h) : nullptr;
    if (!m || !Present(*m) || mode < kLp1SquadFree || mode > kLp1SquadFollow || (m->vs && mode != kLp1SquadFree)) return false;
    if (m->driving) ResumeBrain(*m);
    if (mode == kLp1SquadHold) Pos(m->unit, m->goal);
    m->mode = mode;
    Event("%s: member #%d mode %s", Who(who), m->recordId, ModeName(mode));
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
    Json arr = Json::Array();
    for (int i = 0; i < (int)g_m.size(); i++) {
        Member& m = g_m[i];
        Json r = Json::Object();
        r["h"] = i; r["id"] = m.recordId;
        if (m.vs) { r["vs"] = true; r["pilotId"] = m.pilotId; char pb[24]; _snprintf_s(pb, _TRUNCATE, "%p", m.pilot); r["pilot"] = pb; } r["group"] = m.group; r["member"] = m.member; r["leader"] = m.leader;
        r["present"] = Present(m); r["awake"] = Awake(m); r["mode"] = ModeName(m.mode); r["driving"] = m.driving; r["anchoring"] = m.anchoring;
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
        arr.a.push_back(r);
    }
    o["members"] = arr;
    Json ev = Json::Array();
    for (auto& e : g_events) ev.a.push_back(Json(e));
    o["events"] = ev;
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
    if (a.size() < 2) { *why = "squad move|face|mode|tp|despawn|wake <h3|#id|m2|all> ..."; return false; }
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
        else if (a[0] == "wake") r = Lp1SquadWake(h, "door");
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
