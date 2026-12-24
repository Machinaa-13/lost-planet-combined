// LP1 real-time event interpreter + s223 NPC think-script runner (Script, 2026-11-02). Header: lp1_events.h.
// Notes: notes\lp1-missions.md "Mission scripting (Script, 2026-11-02)", notes\engine\lp1.md "Real-time events and
// NPC scripts". Data: lpc\lp1_events.json (work\lp1-port\lp1_events.py, decoded from LP1's exe).
//
// LP1 facts this file follows (LP1 addresses):
//   uRealEventCtrl (create 0x006A7B80, start 0x006A8ED0, update 0x006A9710, dispatcher 0x006A9450): 4 contexts of
//   0x2C bytes at +0x18 (+0 start, +4 pc, +8 frame counter, +0xC timer, +0x10 op, +0x18 call stack[4], +0x28 sp,
//   +0x29 state: 1 run, 2 paused, 0x20 timer wait, 0x40 wait while system flag 0x8000000 (demo), 0x80 frame wait,
//   +0x2A condition byte). Each update: every context not paused counts its wait down and, when runnable, runs ops
//   until one yields. op 0 ends the WHOLE controller (vtable +0x30 kill). Kind 1 events fire once (sPlanetMain
//   mBulletSetFlag +0x10494, FUN_00655000).
//   cThinkScript (0xF94 bytes; step 0x006CFBD0, fetch 0x006CF670, cond 0x006CF580): structured bytecode with
//   IF/IFNOT/ELSE/ENDIF, WHILE/UNTIL/WEND, REPEAT, SWITCH/CASE/DEFAULT, TIMELOOP, CALL/RET, 16 float registers
//   (+0xF48), conditions < 0x70000000 asked of the think class (cThinkNpcHm41 / Hm04 slot 21 0x006E0C90) and commands
//   sent to it (slot 22: Hm41 0x006E1410 -> cThinkNpc 0x006E0660 -> cThink 0x006CA540).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "mission.h"
#include "lp1_events.h"
#include "lp1_squad.h"
#include "lp1_voice.h"   // Chime 2026-11-02: event ops 0x1B quake / 0x1C sound -> Lp1AudioCue / Lp1MusicFade
#include "lp1_stage2.h"   // Stage2 2026-11-07
#include "lp1_s223_extra.h"   // Script3 2026-11-03: rumble / shake / camera reset ops, NPC conditions
#include "lp1_routenodes.h"   // Squad7 2026-12-23: the leader's route marks (cond 6)
#include "lp1_demo.h"         // Cine 2026-11-03: puppet demo op 2 plays the LP1 cut-scene, op 0x1F waits for it
#include "lp1_leadermot.h"    // Leader 2026-11-26: the leader's LP1 gestures (act mode 2 with LP1's motions)
#include <cmath>
#include "lp1_squadnav.h"   // Squad6 2026-11-26: the leader's watch points must be walkable
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>

using door::Json;

bool Lp1ScriptRateOn();   // fpssafe.cpp: [LP1Test] Lp1ScriptRate, on LP1 stages
namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetMain = 0x018D08AC;      // LP2 g_sMain (sPlanetMain)
constexpr int kEnemySetFlag = 0x14680;         // LP2 sPlanetMain mEnemySetFlag[4] (group woken)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrVec(u8* p, const float v[3]) { __try { memcpy(p, v, 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool WrQuat(u8* p, const float q[4]) { __try { memcpy(p, q, 16); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
// Squad6 2026-11-26: the NPC brains' clock is game time. LP1 pauses sUnit lines 0..24 (the squad's thinks too) while a
// hint page is up (SYS_EXPOSITION_NOW), so the leader's WAITT 0x78 between 13/15 and 14/1 (0x00C71C0C) does not run
// on under the T-ENG page. Ours used wall time (QPC): a page read for 3 s let 14/1 fire at the close. g_npcClock only
// advances in OnFrame (mission.cpp skips the stage hooks while Lp1HintHolding, dead, jumping or a panel is up).
// [LP1Test] NpcGameClock=1 (0 = wall time as before).
double g_npcClock = 0;
bool g_npcGameClock = true;
double NpcNow() { return g_npcGameClock ? g_npcClock : Now(); }
unsigned Hex(const std::string& s) { return (unsigned)strtoul(s.c_str(), nullptr, 16); }
std::string HexS(unsigned a) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", a); return b; }
unsigned Bit(int no) { return 0x80000000u >> (no & 31); }

// ---------------------------------------------------------------- settings
bool g_inited, g_evOn = true, g_npcOn = true;
std::recursive_mutex g_ev;   // our state (door reads come from the pipe thread)

// ---------------------------------------------------------------- data (lp1_events.json)
struct RtIns { int op = -1; unsigned a[6] = {}; int n = 0; unsigned next = 0; };
struct NpcIns { int op = 0; unsigned a[3] = {}; int n = 0; int end = -1; unsigned addr = 0; };
struct NpcFunc { std::vector<NpcIns> ins; };
struct UnitDef { int record = 0, index = 0, group = 0, member = 0; std::string script, cls; float pos[3] = {}; };
struct Data {
    bool ok = false;
    std::string why;
    std::map<unsigned, RtIns> rt;
    std::vector<unsigned> table[5];
    std::map<std::string, std::vector<unsigned>> stageStart;
    std::vector<std::string> demos;
    std::map<unsigned, NpcFunc> funcs;
    std::map<std::string, unsigned> roots;
    std::map<std::string, std::vector<std::vector<float>>> tables;
    std::map<std::string, std::vector<UnitDef>> units;
} g_d;

const char* kRtName[] = {"end", "waitFrames", "puppetDemo", "bindRecord", "bindHm", "bindVs", "bindAk", "bindWp", "bindOm",
    "bindPlayerVs", "flagOp", "jump", "call", "ret", "nop", "startCtx", "stopCtx", "pauseCtx", "resumeCtx", "setThink",
    "flagTest", "branch", "vibration", "shakeAt", "effect", "teleportPlayer", "playerVsOp", "quake", "sound",
    "killGroup", "cameraReset", "waitDemo", "testPlayerVs", "waitTime"};   // Script3 2026-11-03: 0x1E = camera reset
const char* RtName(int op) { return op >= 0 && op <= 0x21 ? kRtName[op] : "?"; }

bool LoadData(std::string* why) {
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\lp1_events.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { *why = "no lpc\\lp1_events.json (run work\\lp1-port\\lp1_events.py, then relink the copy)"; return false; }
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { *why = "lp1_events.json: bad JSON"; return false; }
    Data d;
    if (const Json* rt = j.get("rt")) {
        if (const Json* c = rt->get("code"))
            for (auto& kv : c->o) {
                RtIns x;
                x.op = (int)kv.second.num("op", -1);
                if (const Json* a = kv.second.get("args"))
                    for (size_t i = 0; i < a->a.size() && i < 6; i++) x.a[x.n++] = (unsigned)(long long)a->a[i].n;
                x.next = Hex(kv.second.str("next"));
                d.rt[Hex(kv.first)] = x;
            }
        if (const Json* t = rt->get("tables"))
            for (auto& kv : t->o) {
                int k = atoi(kv.first.c_str());
                if (k < 0 || k > 4) continue;
                for (auto& v : kv.second.a) d.table[k].push_back(Hex(v.s));
            }
        if (const Json* s = rt->get("stage_start"))
            for (auto& kv : s->o) for (auto& v : kv.second.a) d.stageStart[kv.first].push_back(Hex(v.s));
        if (const Json* s = rt->get("demos")) for (auto& v : s->a) d.demos.push_back(v.type == Json::Str ? v.s : "");
    }
    if (const Json* np = j.get("npc")) {
        if (const Json* fs = np->get("funcs"))
            for (auto& kv : fs->o) {
                NpcFunc fn;
                for (auto& e : kv.second.a) {
                    NpcIns x;
                    x.op = (int)e.num("op");
                    x.end = (int)e.num("end", -1);
                    x.addr = Hex(e.str("a"));
                    if (const Json* a = e.get("args"))
                        for (size_t i = 0; i < a->a.size() && i < 3; i++) x.a[x.n++] = (unsigned)(long long)a->a[i].n;
                    fn.ins.push_back(x);
                }
                d.funcs[Hex(kv.first)] = fn;
            }
        if (const Json* r = np->get("roots")) for (auto& kv : r->o) d.roots[kv.first] = Hex(kv.second.s);
        if (const Json* t = np->get("tables"))
            for (auto& kv : t->o)
                for (auto& row : kv.second.a) {
                    std::vector<float> v;
                    for (auto& x : row.a) v.push_back((float)x.n);
                    d.tables[kv.first].push_back(v);
                }
    }
    if (const Json* u = j.get("units"))
        for (auto& kv : u->o)
            for (auto& r : kv.second.a) {
                UnitDef x;
                x.record = (int)r.num("record"); x.index = (int)r.num("index"); x.group = (int)r.num("group");
                x.member = (int)r.num("member"); x.script = r.str("script"); x.cls = r.str("cls");
                if (const Json* p = r.get("pos")) for (int i = 0; i < 3 && i < (int)p->a.size(); i++) x.pos[i] = (float)p->a[i].n;
                d.units[kv.first].push_back(x);
            }
    d.ok = true;
    g_d = std::move(d);
    return true;
}

// ---------------------------------------------------------------- game helpers
bool LpGroupAwake(int g) {
    u8* pm = nullptr;
    unsigned w = 0;
    return g >= 0 && g < 128 && Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + kEnemySetFlag + (g >> 5) * 4, &w) && (w & Bit(g));
}
bool LpGroupDeleted(int g) {   // LP2 sPlanetMain mEnemyDeleteFlag[4] (+0x146A0)
    u8* pm = nullptr;
    unsigned w = 0;
    return g > 0 && g < 128 && Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + 0x146A0 + (g >> 5) * 4, &w) && (w & Bit(g));
}
bool PlayerPos(float p[3]) {
    u8* me = (u8*)Lp1MissionPlayer();
    return me && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2]);
}
bool PlayerInVs() {
    u8* me = (u8*)Lp1MissionPlayer();
    u8 c = 0;
    return me && Rd(me + 0x1F, &c) && c == 2;
}
bool TeleportPlayer(const float pos[3], float angleDeg) {
    u8* me = (u8*)Lp1MissionPlayer();
    if (!me || !WrVec(me + 0x30, pos)) return false;
    DevTeleported(pos);
    u8 c = 0;
    if (Rd(me + 0x1F, &c) && c == 1) {   // yaw-only quaternion (uCoord +0x40), as mission.cpp's Teleport
        float a = angleDeg * 3.14159265f / 180.f;
        float q[4] = {0.f, sinf(a * 0.5f), 0.f, cosf(a * 0.5f)};
        WrQuat(me + 0x40, q);
    }
    return true;
}
float Dist(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// ---------------------------------------------------------------- event log (door "mission events")
std::deque<std::string> g_log;
void Note(const char* fmt, ...) {
    char b[512];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    Lp1MissionLog("%s", b);
    g_log.push_back(b);
    while (g_log.size() > 40) g_log.pop_front();
}

// ================================================================ uRealEventCtrl
struct Ctx { unsigned pc = 0; int counter = 0; float timer = 0; u8 state = 0; bool cond = false; unsigned stack[4] = {}; int sp = 0; unsigned held = 0; };
struct Ctrl { int id = 0; std::string name; unsigned entry = 0; Ctx ctx[4]; bool dead = false; double started = 0; int ops = 0; };
std::vector<std::unique_ptr<Ctrl>> g_ctrls;
int g_nextId = 1;
std::set<int> g_oneShot;      // kind 1 numbers fired this mission (LP1 mBulletSetFlag)
int g_oneShotMission = -2;
// LP1 runs its controllers once per frame and holds itself at 120 fps (uRealEventCtrl::update 0x006A9710: waitFrames n = n
// frames). Ours ran them once per drawn frame, so at 60 fps s105's and s124's shell hits came half as fast (Turbo3
// 2026-12-24). Now one drawn frame runs as many LP1 frames as have passed. [LP1Test] Lp1ScriptRate=0 = as before.
constexpr float kLp1Frame = 0.25f;   // 1/120 s in the game's 1/30 s units
float g_ctrlRest;                    // LP1 frames left over, -0.5 .. 0.5
unsigned g_ctrlDrawn = 1;            // drawn frames, for Ctx::held

void StartCtrl(unsigned addr, const std::string& name) {
    auto c = std::make_unique<Ctrl>();
    c->id = g_nextId++;
    c->name = name;
    c->entry = addr;
    c->ctx[0].pc = addr;
    c->ctx[0].state = 1;
    c->started = Now();
    Note("event %s started (controller %d, script %s)", name.c_str(), c->id, HexS(addr).c_str());
    g_ctrls.push_back(std::move(c));
}

// runs one context until a command yields (LP1 FUN_006A9450). Returns false when the controller ended.
bool RunCtx(Ctrl& c, int ci) {
    Ctx& x = c.ctx[ci];
    char who[64];
    _snprintf_s(who, _TRUNCATE, "event %s", c.name.c_str());
    for (int guard = 0; guard < 512; guard++) {
        auto it = g_d.rt.find(x.pc);
        if (it == g_d.rt.end()) { Note("%s ctx %d: no code at %s (LP1 BSS / not decoded): controller stopped", who, ci, HexS(x.pc).c_str()); return false; }
        const RtIns& in = it->second;
        const unsigned* a = in.a;
        c.ops++;
        switch (in.op) {
        case 0: Note("%s: end (controller %d, %d ops, %.2f s)", who, c.id, c.ops, Now() - c.started); return false;
        // waitFrames 1 = "the next frame" (a demo just started, a flag just set): never over within the same drawn frame
        case 1: x.counter = (int)a[0]; x.state = 0x80; x.pc = in.next; x.held = a[0] <= 1 ? g_ctrlDrawn : 0; return true;
        case 2: {
            std::string nm = a[0] < g_d.demos.size() ? g_d.demos[a[0]] : "?";
            if (Lp1DemoPlay(nm.c_str(), who)) Note("%s: puppet demo %u (%s) playing", who, a[0], nm.c_str());   // Cine 2026-11-03
            else Note("%s: puppet demo %u (%s) skipped (not converted / Demos=0)", who, a[0], nm.c_str());
            x.pc = in.next; break;
        }
        case 3: Note("%s: bind slot %u to ObjSet record kind %u id %u, think script %s (logged)", who, a[0], a[1], a[2], HexS(a[3]).c_str()); x.pc = in.next; break;
        case 4: case 5: case 6: case 7: case 8: case 9:
            Note("%s: %s slot %u (logged)", who, RtName(in.op), a[0]); x.pc = in.next; break;
        case 0xA: Lp1MissionFlag((int)a[1], (int)a[2] & 31, (int)(a[0] & 0xFF), who); x.pc = in.next; break;
        case 0xB: x.pc = a[0]; break;
        case 0xC:
            if (x.sp >= 4) { Note("%s: call stack full at %s", who, HexS(x.pc).c_str()); return false; }
            x.stack[x.sp++] = in.next; x.pc = a[0]; break;
        case 0xD:
            if (x.sp <= 0) { Note("%s: ret with an empty stack: controller stopped", who); return false; }
            x.pc = x.stack[--x.sp]; break;
        case 0xE: x.pc = in.next; break;
        case 0xF:
            if (a[0] < 4) { Ctx& y = c.ctx[a[0]]; y = Ctx(); y.pc = a[1]; y.state = 1; }
            x.pc = in.next; break;
        case 0x10: if (a[0] < 4) c.ctx[a[0]].state = 0; x.pc = in.next; break;
        case 0x11: if (a[0] < 4) c.ctx[a[0]].state |= 2; x.pc = in.next; break;
        case 0x12: if (a[0] < 4) c.ctx[a[0]].state &= ~2; x.pc = in.next; break;
        case 0x13: Note("%s: think script %s for slot %u (logged)", who, HexS(a[1]).c_str(), a[0]); x.pc = in.next; break;
        case 0x14: {
            bool t = Lp1MissionTest((int)a[1], (int)a[2] & 31);
            if (a[0] == 0) x.cond = t; else if (a[0] == 1) x.cond = x.cond && t; else if (a[0] == 2) x.cond = x.cond || t;
            x.pc = in.next; break;
        }
        case 0x15:
            if ((u8)x.cond == (u8)a[0]) {
                if (a[1] == 0) { x.pc = a[2]; break; }
                if (a[1] == 1) { x.pc = x.pc + (int)a[2] * 4; break; }
            }
            x.pc = in.next; break;
        case 0x16: {   // Script3 2026-11-03: LP1 sVibMgr pad request 0x00699BA0 -> LP2 sVibMgr 0x00875070
            bool ok = Lp1ExtraVibration(a[0], a[1], a[2], a[3], a[4]);
            Note("%s: pad vibration level %u, %u -> %u over %u frames, prio %u: %s", who, a[0], a[1], a[2], a[3], a[4], ok ? "LP2 sVibMgr pad request" : "not sent ([LP1Test] EventRumble / no sVibMgr)");
            x.pc = in.next; break;
        }
        case 0x17: {   // Script3 2026-11-03: LP1 quake request 0x00699EA0 (amp vec, frames, arg5 * 0.01, prio) -> LP2 0x008756B0
            float amp[3] = {(float)a[0], (float)a[1], (float)a[2]};
            bool ok = Lp1ExtraShake(amp, a[3], (float)a[4] * 0.01f, a[5]);
            Note("%s: camera shake %u %u %u, %u frames, decay %.2f, prio %u: %s", who, a[0], a[1], a[2], a[3], a[4] * 0.01f, a[5], ok ? "LP2 sVibMgr camera request" : "not sent ([LP1Test] EventShake / no sVibMgr)");
            x.pc = in.next; break;
        }
        case 0x18: if (!Lp1EventEffect(a[0], who)) Note("%s: effect %u (logged)", who, a[0]); x.pc = in.next; break;   // Stage2 2026-11-07: LP1 opEffect 0x006A8F30 (SE; lp1_stage2.cpp)
        case 0x19: {
            float p[3] = {(float)(int)a[0], (float)(int)a[1], (float)(int)a[2]};
            bool ok = TeleportPlayer(p, (float)(int)a[3]);
            Note("%s: teleport you to %.0f %.0f %.0f (%d deg): %s", who, p[0], p[1], p[2], (int)a[3], ok ? "done" : "FAILED (no player)");
            x.pc = in.next; break;
        }
        case 0x1A: Note("%s: player VS op %u (logged)", who, a[0]); x.pc = in.next; break;
        case 0x1B: Note("%s: quake effect (logged)", who); Lp1AudioCue("quake"); x.pc = in.next; break;   // Chime 2026-11-02: EF_QUAKE SE (lp1_voice.cpp)
        case 0x1C: Note("%s: sound %u/%u (logged)", who, a[0], a[1]); Lp1MusicFade(a[1] / 30.f); x.pc = in.next; break;   // Chime 2026-11-02: LP1 BGM fade (slot, frames)
        case 0x1D: Note("%s: kill group %u", who, a[0]); Lp1MissionDelete((int)a[0], 1, who); x.pc = in.next; break;
        case 0x1E: {   // Script3 2026-11-03: LP1 0x006A88E0 -> 0x006BBD20 = camera behind the player (not "out of the VS")
            x.pc = in.next;
            bool ok = Lp1ExtraCameraBehind();
            Note("%s: camera reset behind you: %s", who, ok ? "LP2 uCtrlCamera 0x008F6390" : "not done (no gameplay camera / [LP1Test] EventCamReset)");
            break;
        }
        case 0x1F: x.state = 0x40; x.pc = in.next; x.held = g_ctrlDrawn; return true;   // wait for the demo: none plays here
        case 0x20: x.cond = PlayerInVs(); x.pc = in.next; break;
        case 0x21: x.timer = (float)(int)a[0]; x.state = 0x20; x.pc = in.next; x.held = 0; return true;
        default: Note("%s: unknown op %d at %s: controller stopped", who, in.op, HexS(x.pc).c_str()); return false;
        }
    }
    Note("%s ctx %d: 512 ops without a wait: yielding", who, ci);
    return true;
}

void StepCtrls(float dt30) {   // one LP1 frame
    for (auto& cp : g_ctrls) {
        Ctrl& c = *cp;
        for (int i = 0; i < 4 && !c.dead; i++) {
            Ctx& x = c.ctx[i];
            if ((x.state & 2) || ((x.state & 0xC0) && x.held == g_ctrlDrawn)) continue;
            if ((x.state & 0x80) && x.counter > 0) { if (--x.counter < 1) x.state = 1; }
            if ((x.state & 0x20) && x.timer > 0.f) { x.timer -= dt30; if (x.timer <= 0.f) x.state = 1; }
            if ((x.state & 0x40) && !Lp1DemoPlaying()) x.state = 1;   // system flag 0x8000000 (demo playing); Cine 2026-11-03: waits for lp1_demo
            if ((x.state & 1) && !RunCtx(c, i)) c.dead = true;
        }
    }
}

void UpdateCtrls(float dt30) {   // dt30: real time, 1/30 s units
    g_ctrlDrawn++;
    if (Lp1ScriptRateOn()) {
        g_ctrlRest += dt30 / kLp1Frame;
        int n = (int)(g_ctrlRest + 0.5f);
        g_ctrlRest -= (float)n;
        for (int i = 0; i < n; i++) StepCtrls(kLp1Frame);
    } else StepCtrls(dt30);
    for (size_t i = 0; i < g_ctrls.size();) {
        if (g_ctrls[i]->dead) g_ctrls.erase(g_ctrls.begin() + i); else i++;
    }
}

bool StartEvent(int kind, int no, const char* who) {
    if (!g_d.ok) { Note("%s: real-time event %d:%d not run: %s", who, kind, no, g_d.why.c_str()); return false; }
    if (kind < 0 || kind > 4 || no < 0 || no >= (int)g_d.table[kind].size()) { Note("%s: real-time event %d:%d out of LP1's tables", who, kind, no); return false; }
    if (kind == 1) {
        if (g_oneShot.count(no)) { Note("%s: event 1:%d already fired this mission (one-shot)", who, no); return true; }
        g_oneShot.insert(no);
    }
    unsigned a = g_d.table[kind][no];
    if (!a) { Note("%s: event %d:%d has no script", who, kind, no); return false; }
    char nm[32];
    _snprintf_s(nm, _TRUNCATE, "%d:%d", kind, no);
    StartCtrl(a, std::string(nm) + " (" + who + ")");
    return true;
}

// ================================================================ NPC think scripts (cThinkScript)
struct Block { int kind = 0; int head = 0; int end = 0; int count = 0; double t0 = 0; float dur = 0; };   // 1 loop 2 repeat 3 switch 4 timeloop
struct Frame { unsigned func = 0; int pc = 0; std::vector<Block> blocks; };
struct Npc {
    UnitDef def;
    bool leader = false, started = false, virt = true, stopped = false;
    unsigned root = 0;
    std::vector<Frame> calls;
    float regs[16] = {};
    double regT[16] = {};   // Squad4 2026-11-24: when REG-DT / REG+DT last counted the register (real time)
    int waitKind = 0;            // 0 none, 1 time, 2 move, 3 the leader's gesture busy (Leader 2026-11-26)
    double waitUntil = 0;
    float target[3] = {}, vpos[3] = {}, vgoal[3] = {}, vspeed = 0;
    bool vmoving = false;
    int handle = -1;
    std::string where = "asleep";
    int ops = 0;
    float look[3] = {};          // Script3 2026-11-03: LP1 unit +0xD20 (look target, NPC cmd 2 / 0x82 / 0x83)
    float ledgeFrom[3] = {};     // Script3 2026-11-03: where the walk to the ledge (condition 3) started
    bool ledgeWalk = false;      // Script3 2026-11-03: a condition-3 walk to the move target is under way / done
    // Gait 2026-11-08: the s223 leader's own acts (LP1 uHm04 act mode 2, cThinkNpc command 0xB n = requestAction(2, n)),
    // measured in real LP1: (2, 0) runs to npc_move[1] and waits, (2, 1) works the door lock where ACT 0x11xx faced,
    // (2, 2) walks to npc_move[2] (stops at the closed glass hatch), (2, 3) a wave in place
    int leadPoint = -1;          // the last (2, n) walk started (one per n)
    float holdAfterMove = 0.f;   // seconds to stay after the current move (the lock's hand work)
    float faceAt[3] = {};        // ACT 0x11xx: turn toward this point (LP1 aims at the move target)
    bool hasFaceAt = false;
    std::vector<std::vector<float>> legs;   // a walk in legs (the leader's walk after his climb, LP1 act 0x7800)
    size_t leg = 0;
    int gestureAfterMove = -1;   // Leader 2026-11-26: the (2, n) gesture to start when the current move ends
    unsigned lp1Act = 0xFFFF;    // Squad7 2026-12-09: the LP1 act the script asked for last (ACT / ACTW value, (b << 8) | 2 for CMD B b)
    int gestureAfterTurn = -1;   // Squad7 2026-12-09: the leader's (2, n) asked for while his turn act runs (waitKind 4)
    float gestureAfterTurnTo[3] = {};
    bool gestureAfterTurnHasTo = false;
    bool footPending = false;    // Squad8 2026-11-28: put the leader at his (2, 0) spot once he wakes (LeaderStartAtFoot)
    float footAt[3] = {}, footYaw = 0.f;
    float gestureTo[3] = {};     // Leader 2026-11-26: where (2, 1) slides him (LP1 +0xC80)
    // Squad6 2026-11-26: the s223 leader's watch loop after the split-up (0x00C71C48, mode 4): CMD D 0 = home here,
    // cThink cmd 0x60000018 = a random point in [home, home + R) (x and z), acts 0x7200 / 0x7800 walk / run there
    float home[3] = {}, wander[3] = {};
    bool hasHome = false, wanderOn = false, wanderMoving = false;
    double wanderSince = 0;
    double turnBusyUntil = 0;    // Squad9 2026-11-29: LP1's act 0x1100 (turn to the move target) is busy until then
    int patrol = 0;              // Squad12 2026-12-02: a member's CMD B 5 / 6 walk / run under way (0 = none)
    bool routeWalk = false;      // Squad7 2026-12-08: the leader's C716E8 route walk was taken (LeaderRouteMasks)
    double routeWalkAt = -100.0; // Squad7 2026-12-10: when (NpcNow)
};
std::vector<Npc> g_npcs;
std::string g_npcStage;

const NpcFunc* Func(unsigned a) { auto it = g_d.funcs.find(a); return it == g_d.funcs.end() ? nullptr : &it->second; }
const std::vector<float>* Tab(const char* name, unsigned i) {
    auto it = g_d.tables.find(name);
    if (it == g_d.tables.end() || i >= it->second.size()) return nullptr;
    return &it->second[i];
}

bool NpcPos(Npc& n, float p[3]) {
    if (!n.virt) {
        Lp1SquadMember m;
        if (n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present) { memcpy(p, m.pos, 12); return true; }
    }
    memcpy(p, n.vpos, 12);
    return true;
}

void NpcName(const Npc& n, char* b, size_t sz) {
    _snprintf_s(b, sz, _TRUNCATE, "npc %s r%d g%d m%d", n.leader ? "leader" : "hm41", n.def.record, n.def.group, n.def.member);
}

void NpcMoveTo(Npc& n, bool run);   // Script3 2026-11-03: used by condition 3 below
float g_ledgeOut = 150.f;          // Squad3 2026-11-24: [LP1Test] NpcLedgeOut (cm past the ledge point)
float g_npcShotUp = 60.f;          // Squad8 2026-11-28: [LP1Test] NpcShotUp (cm over the move target an ACT 0x2500 wire aims)
int g_leaderAtFoot = 1;            // Squad8 2026-11-28: [LP1Test] LeaderStartAtFoot (see LeaderAct (2, 0))
float g_leaderLockArrive = 50.f;   // Squad7 2026-12-10: [LP1Test] LeaderLockArrive (cm; LP1's run ends 51 cm short of the lock)
float g_leaderLockRunSpd = 1.3f;  // Squad7 2026-12-10: [LP1Test] LeaderLockRunSpeed (motion speed of the leader's lock run: LP1 keeps 3.7 m/s up the ramp, LP2 ~2.9)
int g_npcLegTurn = 1;              // Squad9 2026-11-29: [LP1Test] NpcLegTurn (a member's leg starts with LP1's act 0x1100 turn)
int g_npcTurnAlways = 1;           // Squad7 round 3 (2026-12-08): [LP1Test] NpcLegTurnAlways (NpcCond case 9)
float g_npcJumpSec = 1.58f;        // Squad9 2026-11-29: [LP1Test] NpcJumpSeconds (LP1's ACTW 0x400 act length)
float NpcIniF(const wchar_t* key, float def) {   // Squad7 round 3: an [LP1Test] float
    wchar_t b[32] = {}, d[32] = {};
    swprintf_s(d, L"%g", def);
    GetPrivateProfileStringW(L"LP1Test", key, d, b, 32, (g_gameDir + L"\\LPC.ini").c_str());
    return (float)_wtof(b);
}
bool g_npcLedge = true;             // Script3 2026-11-03: [LP1Test] NpcLedge (condition 3 walks to the ledge, ACT 0x45xx drops)

bool NpcCond(Npc& n, unsigned c, unsigned b, unsigned v) {
    if (c >= 0x70000000) {
        if (c == 0x70000001) return true;
        if (c == 0x70000002) { unsigned den = b & 0xFFFF; return den && (unsigned)(rand() & 0xFFFF) % den < (b >> 16); }
        if (c >= 0x70000003 && c <= 0x70000008) {
            if (b >= 16) return false;
            float f = n.regs[b];
            unsigned r = (unsigned)(long long)floorf(f + 0.5f);
            switch (c) {
            case 0x70000003: return r == v;
            case 0x70000004: return r != v;
            case 0x70000005: return r > v;
            case 0x70000006: return r >= v;
            case 0x70000007: return r < v;
            default: return r <= v;
            }
        }
        return false;
    }
    float p[3], me[3];
    switch (c) {
    case 0: NpcPos(n, p); return Dist(p, n.target) < (float)b;                    // near its move target
    case 1: NpcPos(n, p); return PlayerPos(me) && Dist(p, me) < (float)b;         // near your character
    case 2: return (unsigned)n.def.member == b;                                   // unit +0x11DC slot
    case 4: return Lp1MissionTest(13, (int)b & 31);                               // mission [5]
    case 5: return Lp1MissionTest(14, (int)b & 31);                               // mission [6]
    case 7: return Lp1MissionTest(0x23, (int)b & 31);                             // data box word
    case 3:   // Script3 2026-11-03: LP1 "floor 50 cm ahead" (0x006E0C90 case 3, a line test) inside "walk until the
        // floor ends, then jump down" loops. LP1's unit is walking to its move target (the ledge) meanwhile; ours is
        // walked there now, and the floor "ends" on arrival.
        if (!g_npcLedge) return false;
        NpcPos(n, p);
        if (!n.ledgeWalk) {
            float dx = n.target[0] - p[0], dz = n.target[2] - p[2];
            if (sqrtf(dx * dx + dz * dz) < 100.f) return false;
            n.ledgeWalk = true;
            memcpy(n.ledgeFrom, p, 12);
            NpcMoveTo(n, true);   // Squad3 2026-11-24: a run: LP1's act (2, 6) to the ledge goes 3.3 m/s (game\LP1i u1153)
            return true;   // the loop goes round again once the walk is over (waitKind 2)
        }
        return false;
    case 6: {   // Squad7 2026-12-08 (parity s223-TI02): the s223 leader's route walk 0x00C716E8 (reg 1 = a route mask)
        // LP1 C716E8: IF cond 6 (reg 1) { CMD C 1; UNTIL 0x60000000 { CMD 4 0; ACT 0x7200 / 0x7800 } } ELSE { ACT 0;
        // WAITF 20 }. Real LP1 (Leader's game\LP1p trace, work\scratch\leader\ltour_start_lp1.json): at 13/3 (mask
        // 0x40000) he runs (0x7800) the same frame, 4.8 m to the lock in 1.32 s, turns (0x1100, 0.58 s) and kneels (2, 1)
        // 1.90 s after h3; after 14/0 (mask 0x80000) he stands 0.66 s (the ELSE) before his run to the hatch. Ours read
        // cond 6 as the fight loops' "enemy within reg b" (2.6 km here, nobody awake): the ELSE every time, so the lock
        // run started 0.67 s late and 14/0 came 5.7 s after h3 (LP1 5.06-5.08 in 26 refs). For the masks LP1 walks
        // (`[LP1Test] LeaderRouteMasks`, hex, comma list; default 0x40000) the walk is taken; the run itself stays the
        // (2, n) acts' (LeaderAct), so the UNTIL ends at once (routeWalk).
        // Squad7 2026-12-23 (job "routemarks"): LP1's cond 6 = condRouteNodeExists 0x006C4080 (a route node with the mask,
        // no distance), and s223 has all four of his masks as nodes (0x10000 17135 121 -48422 at the grapple foot,
        // 0x20000 16706 1276 -50115 his waiting spot, 0x40000 17198 1538 -50110 the lock, 0x80000 17441 1537 -53571 the
        // hatch): LP1 never takes the ELSE (ACT 0, WAITT 0x14 = 0.67 s). Now answered from lpc\route\route_nodes.bin
        // (lp1_routenodes.cpp); LeaderRouteMasks set = only those (the old way). The hatch run starts 0.67 s earlier
        // (ours ran 1.0 s after LP1's, 19.37 s after the tour's start); the other three end in waits for flags.
        float f = b < 16 ? n.regs[b] : 0.f;
        if (n.leader && g_npcStage == "s223" && f >= 65536.f) {
            static std::vector<unsigned> masks;
            static bool read = false;
            if (!read) {
                read = true;
                wchar_t w[128] = {};
                GetPrivateProfileStringW(L"LP1Test", L"LeaderRouteMasks", L"", w, 128, (g_gameDir + L"\\LPC.ini").c_str());
                for (wchar_t* p = w; *p;) { wchar_t* e = nullptr; unsigned long mv = wcstoul(p, &e, 16); if (e == p) break; if (mv) masks.push_back((unsigned)mv); p = e; while (*p == L',' || *p == L' ') p++; }
            }
            unsigned m = (unsigned)f;
            bool walk = false;
            for (unsigned x : masks) if (x == m) walk = true;
            if (masks.empty()) walk = Lp1RouteOn() ? Lp1RouteNodeExists(m) : m == 0x40000;   // no data: the old default
            if (walk) { n.routeWalk = true; n.routeWalkAt = NpcNow(); char nm[64]; NpcName(n, nm, sizeof(nm)); Note("%s: route walk 0x%X taken (LP1 C716E8: no 20-frame stand)", nm, m); }
            return walk;
        }
        goto other;
    }
    case 0x60000000:   // Squad6 2026-11-26: the leader's watch round ends on arrival / blocked / 12 s (see LeaderWatchCmd)
        if (n.leader && n.routeWalk) { n.routeWalk = false; return true; }   // Squad7 2026-12-08: see case 6
        if (n.leader && n.wanderOn) {
            Lp1SquadMember m;
            bool got = !n.virt && n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present;
            float d = got ? Dist(m.pos, n.wander) : 0.f;
            bool done = !got || d < 150.f || (n.wanderMoving && m.mode != kLp1SquadMove) || NpcNow() - n.wanderSince > 12.0;
            if (done) { n.wanderOn = false; n.wanderMoving = false; }
            return done;
        }
        goto other;
    case 9:   // Squad7 round 3 (2026-12-08): "facing the move target within b" before a member's leg (IFNOT 9 0x2D / 0x71:
        // ACT 1100). Real LP1 s223 split-up: every leg starts with the 0.5-1.0 s turn act (25 of 25, Squad9; 31 turn acts
        // for 6 members in Squad6's LP1x tour); ours answered true for 18 of 29 0x71 asks (3 tours: the member already
        // faced the target after the jump / the short leg to 0x3C), skipped the turn, and the split-up flags came ~1 s
        // early (14/10..14/16 mean 11.6 s after 14/1 over 6 tours, LP1 12.6 s over 7). [LP1Test] NpcLegTurnAlways=1:
        // a member out of a fight on s223 is never "facing" there, so the turn act (at least 0.5 s) always plays.
        if (g_npcTurnAlways && g_npcLegTurn && !n.leader && !n.virt && n.handle >= 0 && g_npcStage == "s223" && !Lp1SquadFighting(n.handle))
            return false;
        goto other;
    case 0x60000034:   // Squad3 2026-11-24: LP1 0x006C4810: target-list slot b holds a unit (3 = an Akrid in range)
        return !n.virt && n.handle >= 0 && Lp1SquadHasTarget(n.handle, (int)(b & 0xFF));
    default:
    other: {   // Script3 2026-11-03: the other LP1 conditions (lp1_s223_extra.cpp)
        Lp1NpcCondCtx x = {};
        x.record = n.def.record;
        NpcPos(n, x.pos);
        Lp1SquadMember m;
        if (!n.virt && n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present) { x.unit = m.unit; x.yaw = m.yaw; x.hasYaw = true; }
        // Foes3 2026-12-04: think +0x38 = the member's cmd 0x60000025 pick (LP1 0x006C5570), not the nearest enemy
        static int thinkTgt = GetPrivateProfileIntW(L"LP1Test", L"SquadThinkTarget", 1, (g_gameDir + L"\\LPC.ini").c_str());
        if (thinkTgt && x.unit) { x.thinkKnown = true; x.hasThink = Lp1SquadThinkTarget(n.handle, x.think); }
        memcpy(x.move, n.target, 12);
        memcpy(x.look, n.look, 12);
        x.regs = n.regs;
        bool r = false;
        if (Lp1NpcCondExtra(x, c, b, &r)) return r;
        return false;   // 0x60000034 and the rest: not ported (false)
    }
    }
}

// Leader 2026-11-26: a later act of the leader ends his LP1 gesture (LP1: the next requestAction replaces it)
void NpcEndGesture(Npc& n, const char* nm) {
    if (n.virt || n.handle < 0) return;
    if (Lp1LeaderGestureStep(n.handle) >= 0) Lp1LeaderGestureEnd(n.handle, nm);   // Squad8: members too
    // Squad12 2026-12-02: the body may have left act mode 2 already (GestureStep forgot the step) while the squad driver
    // still holds the gesture (brain paused, no drive, no turn): a member then stood through its turn act and lost the
    // split-up (SquadHandSignals=2). End that too (a no-op when no gesture is on).
    else Lp1SquadGesture(n.handle, false, nm);
}
void NpcMoveTo(Npc& n, bool run) {
    char nm[64];
    NpcName(n, nm, sizeof(nm));
    NpcEndGesture(n, nm);   // Leader 2026-11-26
    n.legs.clear();   // Gait 2026-11-08: a scripted move ends a walk in legs
    float p[3];
    NpcPos(n, p);
    float d = Dist(p, n.target);
    if (!n.virt && n.handle >= 0 && Lp1SquadMoveTo(n.handle, n.target, run, nm)) {
        n.waitKind = 2;
        n.waitUntil = NpcNow() + d / (run ? 300.f : 150.f) + 8.0;
        Note("%s: %s to %.0f %.0f %.0f (%.0f cm, squad)", nm, run ? "run" : "walk", n.target[0], n.target[1], n.target[2], d);
        return;
    }
    memcpy(n.vgoal, n.target, 12);
    n.vspeed = run ? 450.f : 220.f;
    n.vmoving = true;
    n.waitKind = 2;
    n.waitUntil = NpcNow() + d / n.vspeed + 1.0;
    Note("%s: %s to %.0f %.0f %.0f (%.0f cm, virtual: no squad unit)", nm, run ? "run" : "walk", n.target[0], n.target[1], n.target[2], d);
}

void NpcWarp(Npc& n, const float pos[3], float yaw) {
    char nm[64];
    NpcName(n, nm, sizeof(nm));
    NpcEndGesture(n, nm);   // Leader 2026-11-26
    memcpy(n.vpos, pos, 12);
    if (!n.virt && n.handle >= 0) Lp1SquadTeleport(n.handle, pos, yaw, nm);
    Note("%s: warp to %.0f %.0f %.0f (%.0f deg)%s", nm, pos[0], pos[1], pos[2], yaw, n.virt ? " (virtual)" : "");
}

// Gait 2026-11-08: face a point (squad unit only)
void NpcFace(Npc& n, const float at[3], const char* nm) {
    float p[3];
    NpcPos(n, p);
    float dx = at[0] - p[0], dz = at[2] - p[2];
    if (!n.virt && n.handle >= 0 && dx * dx + dz * dz > 100.f) Lp1SquadFace(n.handle, atan2f(dx, dz) * 180.f / 3.14159265f, nm);
}
// Gait 2026-11-08: the s223 leader's act mode 2 (LP1 uHm04, cThinkNpc command 0xB n). Measured in real LP1 (game\LP1s,
// notes\lp1-missions.md "s223 doors and NPC facing"): (2, 0) the leader runs ahead to npc_move[1] (the grapple foot) and
// waits for you; (2, 1) he walks to the move target (the door lock, npc_move[0x22]) and works it for 3 s before his script
// sets 14/0 (the door opens 5 s after h3 in LP1, 2 s in ours before); (2, 2) he walks to npc_move[2] and stops at the
// closed glass hatch uOm863f (LP1: 17444 1489 -53609) until 14/2; (2, 3) a wave in place. true = yield (LP1 returns 1).
// Leader 2026-11-26: what the acts PLAY is LP1's uHm04 mode-2 handler 0x00824950 (lp1_leadermot.h): (2, 0) the waiting
// loop 0x31D, (2, 1) / (2, 2) kneel (0x308) + lock / hatch work (0x315 / 0x316), (2, 3) stand up (0x308 backwards),
// (2, 4) back off (a walk cycle backwards), (2, 7) 0x31A; LP1's script waits while the act is busy (+0xBEC 0x100), so the
// times are the motions' own: (2, 1) 1.6 s, (2, 3) 1.57 s, (2, 4) 1.17 s (Crumble measured 1.58 / 1.19). With
// [LP1Test] LeaderGestures=1 they play on our leader and the script waits on the same busy bit (waitKind 3); the moves
// Gait added for (2, 0) / (2, 2) (LP1 makes them in C716E8 before the act) stay, the act starts when he stands.
void NpcWaitGesture(Npc& n) {   // Leader 2026-11-26: LP1's script waits while the act is busy
    n.waitKind = 3;
    n.waitUntil = NpcNow() + 8.0;   // safety: never hang the script on a body that went away
}
bool NpcGesture(Npc& n, unsigned b, const float* to, const char* nm) {   // Leader 2026-11-26
    if (n.virt || n.handle < 0 || !Lp1LeaderMotOn()) return false;
    // Squad7 2026-12-09: LP1 starts the act after the turn act (ACT 0x1100) ends (real LP1, ltour_start_lp1.json: at the
    // door lock 0x1100 at 13.43 s, (2, 1) at 14.01 s = turn motion 0xD's 17 frames). Ours started it at once: the leader
    // knelt at the lock facing the way he came (yaw 97, LP1 165.6; Chris: "he looks a different direction while pressing").
    if (Lp1SquadTurning(n.handle)) {
        n.gestureAfterTurn = (int)b;
        n.gestureAfterTurnHasTo = to != nullptr;
        if (to) memcpy(n.gestureAfterTurnTo, to, 12);
        n.waitKind = 4;
        n.waitUntil = NpcNow() + 2.0;
        Note("%s: leader act (2, %u) after his turn act (LP1)", nm, b);
        return true;
    }
    if (Lp1LeaderGestureStep(n.handle) == (int)b) { NpcWaitGesture(n); return true; }   // LP1: the same act goes on
    if (!Lp1LeaderGesture(n.handle, (int)b, to, nm)) return false;
    static const char* const kWhat[8] = {"waits for you (0x31D)", "kneels and works the door lock (0x308, 0x315)",
                                         "kneels and works the glass hatch (0x308, 0x316)", "stands up (0x308 backwards)",
                                         "backs off from the hatch (walk backwards)", "", "0x317", "0x31A"};
    Note("%s: leader act (2, %u): %s (LP1 motion)", nm, b, b < 8 ? kWhat[b] : "");
    if (b == 1 || b == 3) Lp1SquadActPlants(n.handle, b == 1 ? kSqActKneel : kSqActStandUp, nm);   // Squad7 2026-12-09
    NpcWaitGesture(n);
    return true;
}
bool NpcLeaderTurn(Npc& n, const float at[3], const char* nm);   // Squad7 2026-12-09
bool LeaderAct(Npc& n, unsigned b, const char* nm) {
    static int on = GetPrivateProfileIntW(L"LP1Test", L"LeaderActs", 1, (g_gameDir + L"\\LPC.ini").c_str());   // 0 = yield only (as before)
    if (!on) return true;
    const std::vector<float>* t = nullptr;
    if (b == 0 || b == 2) {
        bool first = n.leadPoint < 0;   // Squad8 2026-11-28
        if (n.leadPoint != (int)b && (t = Tab("npc_move", b == 0 ? 1 : 2))) {
            n.leadPoint = (int)b;
            float to[3] = {(*t)[0], (*t)[1], (*t)[2]};
            // short of the closed hatch. Squad7 2026-12-09: LP1's own spot where (2, 2) starts (ltour_start_lp1.json: 17442 1489
            // -53572, yaw 176; the kneel's root motion takes him to -53608); ours stopped 90 cm out (the move's arrival radius)
            // at -53511 and knelt there, short of the hatch: now within 10 cm (Lp1SquadArriveWithin)
            if (b == 2 && !Lp1MissionTest(14, 2)) { to[0] = 17442.f; to[1] = 1489.f; to[2] = -53572.f; }
            // Squad8 2026-11-28: LP1's leader already stands at npc_move[1] when s223's gameplay starts (LP1 runs its NPC scripts
            // under the opening demos, ours freezes every unit there: lp1_demo.cpp). Real LP1 (lp1_tour1.json, lp1_leader.out):
            // t = 0 at 17133 70 -48420 in act (2, 0). Ours woke at the fade-in at his ObjSet spot 18182 8 -49262 and ran 13 m
            // toward you, with a nav jump step up the 66 cm lip at 17617 -49168 (Chris: "jumps randomly when you start").
            // The first (2, 0) of a stage load puts him there (under the fade-in). [LP1Test] LeaderStartAtFoot=1.
            // (The script says (2, 0) while he still sleeps under the demo: the placement waits for his wake, below.)
            if (b == 0 && first && !n.virt && n.handle >= 0 && g_leaderAtFoot) {
                float p[3];
                NpcPos(n, p);
                float dx = to[0] - p[0], dz = to[2] - p[2];
                if (dx * dx + dz * dz > 300.f * 300.f) { n.footPending = true; memcpy(n.footAt, to, 12); n.footYaw = atan2f(dx, dz) * 180.f / 3.14159265f; }
                // Squad7 2026-12-10: LP1 stands there at yaw -33.5 / -36.1 (LP1p 60 Hz sample / Leader's trace); ours faced his run
                // (-51), so his start turn (ACT 0x1100 toward the wire) began 17 deg further round
                if (n.footPending && g_npcStage == "s223") n.footYaw = -34.8f;
            }
            NpcEndGesture(n, nm);   // Leader 2026-11-26
            if (!n.virt && n.handle >= 0 && Lp1SquadMoveTo(n.handle, to, true, nm)) {   // LP1 goes at 3.78 m/s: our run
                if (b == 2) Lp1SquadArriveWithin(n.handle, 10.f);   // Squad7 2026-12-09
                Note("%s: leader act (2, %u): runs to %.0f %.0f %.0f and waits there (LP1)", nm, b, to[0], to[1], to[2]);
                // Crumble4 2026-11-28 (Chris: "that man hatch explodes randomly"): LP1's script waits while the act is busy,
                // and (2, 2) is the run to the hatch + the kneel there. Ours went on at once: with you quick to h5 the
                // leader started (2, 3) / (2, 4) 4.5 m short of the hatch and 14/2 burst it with nobody at it (his
                // 11:57:08 run). Now the script waits for the arrival and the (2, 2) kneel, as LP1.
                if (b == 2 && Lp1LeaderMotOn()) {
                    float p[3];
                    NpcPos(n, p);
                    float dx = to[0] - p[0], dz = to[2] - p[2];
                    memcpy(n.gestureTo, to, 12);
                    n.gestureAfterMove = 2;
                    n.waitKind = 2;
                    n.waitUntil = NpcNow() + sqrtf(dx * dx + dz * dz) / 300.f + 8.0;
                }
                return true;
            }
        }
        // Leader 2026-11-26: LP1 says CMD B 0 / 2 every loop; the act (the waiting loop / the kneel) once he stands there
        Lp1SquadMember m;
        if (b == 0 && n.footPending && !n.virt && n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.awake) {   // Squad8 2026-11-28
            n.footPending = false;
            if (m.mode == kLp1SquadMove) NpcWarp(n, n.footAt, n.footYaw);   // woken (the fade-in): he is there, as in LP1
        }
        if (!n.virt && n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.mode == kLp1SquadMove) return true;
        NpcGesture(n, b, nullptr, nm);
        return true;
    }
    const std::vector<float>* lock = Tab("npc_move", 0x22);   // the door lock (17250 1487 -50100); (2, 1) elsewhere: in place
    if (b == 1 && lock && n.leadPoint != 1 && fabsf(n.target[0] - (*lock)[0]) + fabsf(n.target[2] - (*lock)[2]) < 10.f) {
        // the door lock: walk to the move target, then 1.5 s of hand work (+ the script's own 1.5 s wait)
        n.leadPoint = 1;
        if (!n.virt && n.handle >= 0 && Lp1LeaderMotOn()) {
            // Leader 2026-11-26: LP1 (game\LP1p, ltour_start_lp1.json): his walk (C716E8, act 0x7800 up the ramp) ends 30-50 cm
            // short of the lock, ACT 0x1100 turns him, then (2, 1)'s first 5 frames slide him onto it. Ours runs to the lock
            // (Gait's run, the ramp path), turns, then the act slides him the rest.
            float p[3];
            NpcPos(n, p);
            float dx = n.target[0] - p[0], dz = n.target[2] - p[2], d = sqrtf(dx * dx + dz * dz);
            memcpy(n.gestureTo, n.target, 12);
            if (d > 100.f) {
                NpcEndGesture(n, nm);
                if (Lp1SquadMoveTo(n.handle, n.target, true, nm)) {
                    // Squad7 2026-12-10: LP1's run ends 51 cm short (17199 -50111), ours ended 89 cm out (the radius 90)
                    Lp1SquadArriveWithin(n.handle, g_leaderLockArrive);
                    if (g_leaderLockRunSpd != 1.f) Lp1SquadMotionScale(n.handle, g_leaderLockRunSpd);
                    n.gestureAfterMove = 1;
                    n.waitKind = 2;
                    n.waitUntil = NpcNow() + d / 300.f + 8.0;
                    Note("%s: leader act (2, 1): to the door lock and kneels there (LP1)", nm);
                    return true;
                }
            }
            // Squad7 2026-12-09: at the lock already but his ACT 0x1100 found him still walking: the turn act now
            if (n.hasFaceAt && !Lp1SquadTurning(n.handle)) NpcLeaderTurn(n, n.faceAt, nm);
            n.hasFaceAt = false;
            if (NpcGesture(n, 1, n.gestureTo, nm)) return true;
        }
        n.holdAfterMove = 1.5f;
        Note("%s: leader act (2, 1): to the door lock and works it (LP1)", nm);
        NpcMoveTo(n, true);   // LP1: 5.4 m in 1.5 s
        return true;
    }
    // Leader 2026-11-26: (2, 1) elsewhere (s223's second lock, 16210 72 -55900: LP1 kneels there until 4 s after 13/15),
    // (2, 3) stand up, (2, 4) back off, (2, 6) / (2, 7): LP1's motions, the script waits while the act is busy
    if (b == 1 || b == 3 || b == 4 || b == 6 || b == 7) {
        if (NpcGesture(n, b, b == 1 ? n.target : nullptr, nm)) return true;
    }
    // Crumble 2026-11-24 (WP-Q, s223-WC02): at the glass hatch LP1's script waits on these two acts (real LP1, game\LP1o,
    // rec_hatch: h5 clears 14/0 -> 1.5 s -> (2, 3) the wave, 1.58 s -> (2, 4) he kneels and works the hatch, 1.2 s ->
    // the script's 1.5 s wait -> 14/2 = the burst, 5.8 s after h5). Ours yielded at once (14/2 2.7 s too early).
    // Leader 2026-11-26: without the gestures (LeaderGestures=0 or no motion list) these fixed holds stand in for them
    // (Squad3's earlier "timing only" return in front of this block made it dead code: it runs again now).
    if ((b == 3 || b == 4) && n.leadPoint != (int)(10 + b)) {
        static float hold3 = GetPrivateProfileIntW(L"LP1Test", L"LeaderWaveMs", 1580, (g_gameDir + L"\\LPC.ini").c_str()) / 1000.f;
        static float hold4 = GetPrivateProfileIntW(L"LP1Test", L"LeaderHatchMs", 1190, (g_gameDir + L"\\LPC.ini").c_str()) / 1000.f;
        n.leadPoint = (int)(10 + b);
        n.waitKind = 1;
        n.waitUntil = NpcNow() + (b == 3 ? hold3 : hold4);
        Note("%s: leader act (2, %u): %s, %.2f s (LP1 timing, no motion)", nm, b, b == 3 ? "stands up" : "backs off from the hatch", b == 3 ? hold3 : hold4);
        return true;
    }
    NpcEndGesture(n, nm);   // Leader 2026-11-26: (2, 5) run / (2, 8) turn: LP2's own, a new act
    return true;
}

// Squad6 2026-11-26 (parity s223-SQ15): the s223 leader's watch after the split-up. LP1's mode-4 script (0x00C71C48)
// walks him to npc_move[0x1F] and [0x1A] (15628, 71, -55682), then CMD D 0 (home = here) and, until 13/1, rounds of
// cThink cmd 0x60000018 (0x006C5710: a random point home + (rand % R, 0, rand % R), R = think param +0x1124 +400,
// floor found by a line test / the nav mesh, else his own spot) + UNTIL 0x60000000 { CMD 4 0 (10 m ahead, 0x006EEB30);
// ACT 0x7200 walk / 0x7800 run (REGRND 2 0..5: < 2 walk) }. Real LP1 (Squad3's game\LP1i trace, Tough4's snaps):
// he runs between his post and ~23 m north of it (z -55681 .. -53416), so at 13/1 (the run west to npc_move[0x20])
// he starts from anywhere in that box; ours stood at the post the whole time (those acts only moved fighting
// members) and ran west from there into Green Eye's first lunge (killed in 4 of 4 Retour runs; LP1 0 of 4).
// Ours: the same rounds on the squad driver: a point counts only if the nav mesh reaches it in one straight leg
// (LP1's leader runs straight at it; points behind walls left him in the corridor x 15588..15679 in LP1i), else his own
// spot; a round ends on arrival, when blocked or after 12 s. LP2z: ran 6 m north of his post (15769, 51, -55061) and
// was there at 13/1, not on the lunge line. [LP1Test] LeaderWatch=1 (0 = stand at the post), LeaderWatchCm=2400 (R).
bool g_leaderWatch = true;
float g_leaderWatchR = 2400.f;
bool LeaderWatchCmd(Npc& n, unsigned cmd, const char* nm) {
    float p[3];
    NpcPos(n, p);
    if (cmd == 0xD) { memcpy(n.home, p, 12); n.hasHome = true; Note("%s: watch home %.0f %.0f %.0f (LP1 CMD D 0)", nm, p[0], p[1], p[2]); return false; }
    if (!n.hasHome) { memcpy(n.home, p, 12); n.hasHome = true; }
    memcpy(n.wander, p, 12);   // LP1: no floor there = his own spot
    int r = (int)g_leaderWatchR;
    // Squad7 2026-11-28: the rounds where LP1's go. LP1 (0x006C5710) takes home + (rand % R, 0, rand % R), keeps it when a
    // floor ray hits there, and the leader walks / runs straight at it (acts 0x7200 / 0x7800, no path finding), sliding
    // along walls. Real LP1 (Squad6's LP1x and Squad3's LP1i tours after 14/1, Tough4's LP1 s0 / s9 snaps): every round
    // ends in the alley north of his post, x 15588..15730 (home 15632), z -55681..-53400 (up to ~23 m north): the walls
    // east of the alley turn every eastward point into a run up the alley. Our walk mesh lacks those walls (Squad3), so
    // neither a straight-reach rule (Squad6: the alley needs 2-3 corners from the post, his rounds stayed within 7 m east
    // of it) nor a replay of LP1's straight walk on the mesh (LP2z lunge2..4: onto the east floor and into the pit, or
    // stuck at the alley mouth) gives LP1's rounds. Here: LP1's z offset (rand % R), the x offset LP1's walls leave
    // (rand % 100: its measured spread), reached on the walk path if that stays on his floor (corners within 1.5 m of
    // his height: never through the pit) and is no longer than 1.5 x the straight line + 3 m; else his own spot.
    for (int tries = 0; tries < 6 && r > 0; tries++) {
        float q[3] = {n.home[0] + (float)(rand() % 100), n.home[1], n.home[2] + (float)(rand() % r)};
        std::vector<Lp1NavPoint> path;
        bool up = false;
        if (!Lp1SquadNavReady() || !Lp1SquadNavPath(p, q, &path, &up) || up || path.empty()) continue;
        float len = 0.f, from[3] = {p[0], p[1], p[2]};
        bool level = true;
        for (auto& c : path) { len += Dist(from, c.p); memcpy(from, c.p, 12); if (fabsf(c.p[1] - n.home[1]) > 150.f) level = false; }
        if (level && len <= 1.5f * Dist(p, q) + 300.f) { memcpy(n.wander, path.back().p, 12); break; }
    }
    n.wanderOn = true;
    n.wanderMoving = false;
    n.wanderSince = NpcNow();
    if (Dist(n.wander, p) > 100.f) Note("%s: watch round to %.0f %.0f %.0f (LP1 cThink cmd 0x60000018)", nm, n.wander[0], n.wander[1], n.wander[2]);
    return false;
}

// LP1 eventCommand: Hm41 0x006E1410 (0x80..0x86) -> cThinkNpc 0x006E0660 (0..0x13) -> cThink 0x006CA540
bool NpcCmd(Npc& n, unsigned cmd, unsigned b) {
    char nm[64];
    NpcName(n, nm, sizeof(nm));
    const std::vector<float>* t = nullptr;
    if (!n.leader && cmd >= 0x80 && cmd <= 0x86) {
        switch (cmd) {
        case 0x80: if ((t = Tab("hm41_warp", b)) && t->size() >= 5) { float p[3] = {(*t)[0], (*t)[1], (*t)[2]}; NpcWarp(n, p, (*t)[4]); } return false;
        case 0x81: if ((t = Tab("hm41_move", b))) { memcpy(n.target, t->data(), 12); if (!n.virt && n.handle >= 0) Lp1SquadTurnAim(n.handle, n.target); } n.ledgeWalk = false; return false;   // Script3 2026-11-03: ledgeWalk reset
        case 0x82: if ((t = Tab("hm41_look", b))) memcpy(n.look, t->data(), 12); return false;    // Script3 2026-11-03: LP1 +0xD20
        case 0x83: if ((t = Tab("hm41_look2", b))) memcpy(n.look, t->data(), 12); return false;   // Script3 2026-11-03: +0xD50 -> +0xD20
        default: return false;   // flags of the body
        }
    }
    // Squad3 2026-11-24: the fight commands of LP1's squad scripts (C72B48 / C72E10 / C721A8 / C72258), carried out by
    // lp1_squad.cpp on the LP2 body. LP1: cThink cmd 0x60000025 n (0x006C5570) picks target-list slot n (3 = Akrid) as
    // the target and puts its position into unit +0xC80 (the point the pitch test 0x60000020 and the turns use);
    // cThinkNpc cmd 3 n (0x006E0660) aims at the target n cm up; cThink cmd 0x60000021 n (0x006C54B0) fires slot n.
    if (!n.virt && n.handle >= 0) {
        if (cmd == 0x60000025) { float tp[3]; if (Lp1SquadSelectTarget(n.handle, (int)(b & 0xFF), tp)) memcpy(n.target, tp, 12); return false; }
        if (cmd == 3) { float at[3]; if (Lp1SquadAimAt(n.handle, (float)(int)b, at)) memcpy(n.look, at, 12); return false; }   // LP1 0x006AB090: +0xD20 too (cond 8)
        if (cmd == 0x60000021) { Lp1SquadFire(n.handle, (int)(b & 0xFF)); return false; }
    }
    if (n.leader && g_npcStage == "s223" && g_leaderWatch && !n.virt && n.handle >= 0 && (cmd == 0xD || cmd == 0x60000018))
        return LeaderWatchCmd(n, cmd, nm);   // Squad6 2026-11-26
    switch (cmd) {
    case 0: if ((t = Tab("npc_warp", b))) NpcWarp(n, t->data(), 0.f); return false;
    case 1: if ((t = Tab("npc_move", b))) { memcpy(n.target, t->data(), 12); if (!n.virt && n.handle >= 0) Lp1SquadTurnAim(n.handle, n.target); } n.ledgeWalk = false; return false;   // Squad7: the turn act's pull follows it   // Script3 2026-11-03: ledgeWalk reset
    case 2: if ((t = Tab("npc_look", b))) memcpy(n.look, t->data(), 12); return false;   // Script3 2026-11-03: LP1 +0xD20
    case 8: if ((t = Tab("npc_look8", b))) memcpy(n.look, t->data(), 12); return false;  // Script3 2026-11-03: LP1 0x00C72180 table
    case 0xB: if (n.leader && g_npcStage == "s223") return LeaderAct(n, b, nm);   // Gait 2026-11-08: requestAction(2, b)
        if (!n.virt && n.handle >= 0) {   // Sound8 2026-11-28: a member's act (2, b): LP1 uHm41 0x0082AC30's motion sounds
            if (Lp1SquadBracing(n.handle)) return true;   // Squad12 2026-12-02: the stomp's brace runs: LP1's request waits (no motion, no sound)
            unsigned prevAct = n.lp1Act;   // Squad7 2026-12-09
            n.lp1Act = ((b & 0xFF) << 8) | 2;
            if (prevAct == 0x1400 && (b == 0x10 || b == 0x13)) Lp1SquadActPlants(n.handle, b == 0x13 ? kSqActSignal13FromRun : kSqActSignalFromRun, nm);
            // Squad12 2026-12-02: CMD B 5 / 6 = LP1 uHm41 act (2, 5) walk / (2, 6) run to the move target. The patrol until
            // 13/1 (0x00C73378) says it every frame for 5 s (walk) or 2 s (run) after picking a point [0x1E..0x22], then ACT 0
            // (stand). Ours ignored both: after the split-up the members stood still (MissionDiff: squad footsteps ~1/3 of
            // LP1's, none after ~90 s; LP1 walks on to ~140 s). Start the move once; the ACT 0 that follows stops it.
            if ((b == 5 || b == 6) && !n.leader) {
                // Squad7 2026-12-09: the patrol starts when the turn act before it ends (LP1: the act is busy; the script
                // says CMD B 5 / 6 every frame, so the next one starts it). Ours cut the turn at once (6 of 32 turns).
                if (n.patrol != (int)b && Lp1SquadTurning(n.handle)) return true;
                static int pat = GetPrivateProfileIntW(L"LP1Test", L"SquadPatrolWalk", 1, (g_gameDir + L"\\LPC.ini").c_str());
                if (pat && n.patrol != (int)b && Lp1SquadMoveTo(n.handle, n.target, b == 6, nm)) {
                    n.patrol = (int)b;
                    // Squad7 round 3 (2026-12-08): LP1's patrol gaits have their own speed (Squad6's LP1x tour, 0.25 s
                    // samples: (2, 5) walk 1.34 m/s over 54 s, (2, 6) run 5.19 m/s over 11 s; ours walked 1.67-1.73 and ran
                    // 3.6-3.8): the move plays its motions at that ratio ([LP1Test] SquadPatrolWalkSpeed / RunSpeed, 1 = off).
                    // LP2 sets mBaseMotSpd back to 1 itself, so MotFrame writes it every frame of the move. MissionDiff s223
                    // (LP2f, 0.25 s samples): member walk median 168 -> 135 cm/s, patrol runs up to 513-538 cm/s (p90).
                    static float wsp = NpcIniF(L"SquadPatrolWalkSpeed", 0.8f), rsp = NpcIniF(L"SquadPatrolRunSpeed", 1.37f);
                    if ((b == 6 ? rsp : wsp) != 1.f) Lp1SquadMotionScale(n.handle, b == 6 ? rsp : wsp);
                    Note("%s: patrol %s to %.0f %.0f %.0f (LP1 act (2, %d))", nm, b == 6 ? "run" : "walk", n.target[0], n.target[1], n.target[2], b);
                }
                return true;
            }
            void Lp1UnitSfxSquadAct(int handle, unsigned act, const float* target);
            Lp1UnitSfxSquadAct(n.handle, ((b & 0xFF) << 8) | 2, nullptr);
            // Squad8 2026-11-28: and LP1's hand-signal motion (lp1_leadermot.cpp StepMember: uHm41 0x0082AC30's steps
            // 0x10..0x16 on LP1's hm04 list); the script waits while 0x12 / 0x13 / 0x14 / 0x16 are busy, as for the leader
            static int hs = GetPrivateProfileIntW(L"LP1Test", L"SquadHandSignals", 2, (g_gameDir + L"\\LPC.ini").c_str());
            // 1 = the signals 0x11..0x16; 2 (default since Squad12) = also 0x10's random idle 0x310..0x314 (LP1 x shot: the two
            // men at the lock door stand relaxed, gun low, in it). Squad8's "lost a member" with 2 = the two fixes below
            // (gesture only on an awake body; NpcEndGesture ends a gesture whose step was already forgotten).
            // Squad12 2026-12-02: only on an awake body. s223's members 1 / 2 say CMD B 0x10 from the load on (0x00C72338),
            // before LP2 sets their units up; a gesture then paused the sleeping brain, the unit never set itself up (act
            // 0xFFFF, not drawn: the two men at the lock door were missing) and the request repeated every 0.25 s.
            Lp1SquadMember sm;
            bool bodyUp = Lp1SquadGet(n.handle, &sm) && sm.awake && sm.alive;
            if (bodyUp && b >= (hs >= 2 ? 0x10u : 0x11u) && b <= 0x16 && hs && Lp1LeaderMotOn()) {
                bool busyKind = b == 0x12 || b == 0x13 || b == 0x14 || b == 0x16;
                if (Lp1LeaderGestureStep(n.handle) == (int)b) { if (busyKind) NpcWaitGesture(n); }
                else if (Lp1LeaderGesture(n.handle, (int)b, nullptr, nm)) {
                    Note("%s: hand signal (2, 0x%X) (LP1 motion 0x%X)", nm, b, b == 0x11 ? 0x319 : b == 0x12 ? 0x31A : b == 0x13 ? 0x31B : b >= 0x14 ? 0x31C : 0x310);
                    if (busyKind) NpcWaitGesture(n);
                }
            }
        }
        return true;
    case 9: return true;   // weapon / action requests (LP1 returns 1: yield)
    case 0xF: Lp1MissionFlag(13, (int)b & 31, 1, nm); return false;
    case 0x10: Lp1MissionFlag(14, (int)b & 31, 1, nm); return false;
    case 0x6000002A: Lp1MissionFlag(11, (int)b & 31, 1, nm); return false;
    case 0x6000002B: Lp1MissionFlag(13, (int)b & 31, 1, nm); return false;
    case 0x6000002C: Lp1MissionFlag(14, (int)b & 31, 1, nm); return false;
    case 0x6000002D: Lp1MissionFlag(0x18, (int)b & 31, 1, nm); return false;
    case 0x6000002E: Lp1MissionFlag(0x18, (int)b & 31, 0, nm); return false;
    default: return false;   // looks, aims, voice, weapon sets, combat: LP2's brain does its own
    }
}

void NpcRestartRoot(Npc& n) {
    n.calls.clear();
    Frame f;
    f.func = n.root;
    n.calls.push_back(f);
}

// Squad9 2026-11-29: LP1's ACT 0x1100 is a turn act, and the next ACTW (a run / walk leg, the jump) starts when it ends.
// Real LP1 s223 split-up (Squad6's game\LP1x tour, 0.25 s samples, six members): before every leg and before the jump
// out of the pit the member stands in act 0x1100 for 0.5-0.75 s (turns of 45-69 deg) / 0.75-1.0 s (138-163 deg), 25 of 25
// legs (the scripts ask for it whenever the member is more than 45 / 113 LP1 units = 4 / 10 deg off: IFNOT 9 0x2D / 0x71,
// yawAngleTo 4096 per turn); ACTW 0x400 lasts 1.5-1.75 s. Ours turned at once (NpcFace) and ran / jumped the same
// frame along the way it came in: the jump out of the pit went south and fell back in, and the walk path's own jump from
// there stuck 5-7 s at the pit wall (14/10 20.1 s after 14/1, 2 of 20 runs).
void NpcTurnAct(Npc& n, const char* nm) {
    Lp1SquadMember m;
    if (!Lp1SquadGet(n.handle, &m) || !m.present || !m.alive) return;
    float dx = n.target[0] - m.pos[0], dz = n.target[2] - m.pos[2];
    if (dx * dx + dz * dz < 100.f) return;
    float want = atan2f(dx, dz) * 180.f / 3.14159265f, e = want - m.yaw;
    while (e > 180.f) e -= 360.f;
    while (e < -180.f) e += 360.f;
    float secs = 0.45f + fabsf(e) / 450.f;   // LP1x: ~0.55 s at 50 deg, ~0.8 s at 155 deg; never under 0.5 s
    if (secs < 0.5f) secs = 0.5f;
    if (Lp1SquadTurn(n.handle, want, secs, nm)) {
        if (Lp1SquadTurning(n.handle)) secs = (fabsf(e) > 112.5f ? 25.f : 17.f) / 30.f;   // Squad7 2026-12-09: LP1's motion plays (0xC..0xF)
        n.turnBusyUntil = NpcNow() + secs;
    }
}
// Squad7 2026-12-09: the leader's ACT 0x1100 (ours: NpcFace, which his next act (2, n) cut off at once): LP1's turn act,
// motion by the turn to the move target, pulled toward the move target as it changes (CMD 1 n: Lp1SquadTurnAim)
bool NpcLeaderTurn(Npc& n, const float at[3], const char* nm) {
    if (n.virt || n.handle < 0 || !Lp1LeaderMotOn()) return false;
    static int on = GetPrivateProfileIntW(L"LP1Test", L"SquadTurnMotion", 1, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1SquadMember m;
    if (!on || !Lp1SquadGet(n.handle, &m) || !m.present || !m.alive || m.mode == kLp1SquadMove) return false;
    float dx = at[0] - m.pos[0], dz = at[2] - m.pos[2];
    if (dx * dx + dz * dz < 100.f) return false;
    return Lp1SquadTurnMotion(n.handle, atan2f(dx, dz) * 180.f / 3.14159265f, n.target, nm) > 0.f;
}
// true = the ACTW waits for the turn act (it runs again after it)
bool NpcTurnBusy(Npc& n, bool leg) {
    if (!g_npcLegTurn || !leg || n.leader || n.virt || n.handle < 0) return false;
    double now = NpcNow();
    if (now >= n.turnBusyUntil) return false;
    n.waitKind = 1;
    n.waitUntil = n.turnBusyUntil;
    return true;
}

// one think update: run until a yield (LP1 0x006CFBD0 returns 1)
void NpcStep(Npc& n, float dt30) {
    char nm[64];
    NpcName(n, nm, sizeof(nm));
    double now = NpcNow();   // Squad6 2026-11-26: game time (paused under a hint page, as LP1)
    if (!n.legs.empty()) {   // Gait 2026-11-08: a walk in legs goes on beside the script (LP1's walk is an act)
        Lp1SquadMember m;
        if (n.virt || n.handle < 0 || !Lp1SquadGet(n.handle, &m) || !m.present || !m.alive) n.legs.clear();
        else if (m.mode != kLp1SquadMove) {
            if (++n.leg < n.legs.size()) {
                // Squad7 2026-12-10: the last leg is LP1's waiting spot (16707 -50115, LP1 stands there); ours stopped 88 cm
                // short (the radius 90), so the lock run at h3 was 88 cm longer
                if (Lp1SquadMoveTo(n.handle, n.legs[n.leg].data(), true, nm) && n.leg + 1 == n.legs.size()) Lp1SquadArriveWithin(n.handle, 10.f);
            }
            else { Note("%s: walk in legs done at %.0f %.0f %.0f (LP1)", nm, m.pos[0], m.pos[1], m.pos[2]); n.legs.clear(); }
        }
    }
    if (n.waitKind == 1) { if (now < n.waitUntil) return; n.waitKind = 0; }
    if (n.waitKind == 4) {   // Squad7 2026-12-09: the leader's (2, n) waits for his turn act (LP1: the act is busy)
        if (now < n.waitUntil && n.handle >= 0 && Lp1SquadTurning(n.handle)) return;
        n.waitKind = 0;
        int g = n.gestureAfterTurn;
        n.gestureAfterTurn = -1;
        if (g >= 0) { NpcGesture(n, (unsigned)g, n.gestureAfterTurnHasTo ? n.gestureAfterTurnTo : nullptr, nm); return; }
    }
    if (n.waitKind == 3) {   // Leader 2026-11-26: the leader's act is busy (LP1's script waits on +0xBEC 0x100)
        if (now < n.waitUntil && Lp1LeaderGestureBusy(n.handle)) return;
        if (now >= n.waitUntil) Note("%s: gesture wait timed out, going on", nm);
        n.waitKind = 0;
    }
    if (n.waitKind == 2) {
        bool arrived = false;
        if (n.vmoving) {
            float d = Dist(n.vpos, n.vgoal), step = n.vspeed * dt30 / 30.f;
            if (d <= step || d < 1.f) { memcpy(n.vpos, n.vgoal, 12); n.vmoving = false; arrived = true; }
            else for (int i = 0; i < 3; i++) n.vpos[i] += (n.vgoal[i] - n.vpos[i]) * step / d;
        } else {
            Lp1SquadMember m;
            arrived = !(n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present && m.alive && m.mode == kLp1SquadMove);
            if (n.handle >= 0 && Lp1SquadGet(n.handle, &m)) memcpy(n.vpos, m.pos, 12);
        }
        if (!arrived && now < n.waitUntil) return;
        if (!arrived) Note("%s: move timed out, going on", nm);
        n.vmoving = false;
        n.waitKind = 0;
        if (n.gestureAfterMove >= 0) {   // Leader 2026-11-26: the act after the walk (the lock: ACT 0x1100's turn, then (2, 1))
            int g = n.gestureAfterMove;
            n.gestureAfterMove = -1;
            // Squad7 2026-12-09: LP1's turn act first; the ACT 0x1100's point is used once (it turned the leader round
            // at the glass hatch toward the lock's old move target, 2 acts later)
            if (n.hasFaceAt && !NpcLeaderTurn(n, n.faceAt, nm)) NpcFace(n, n.faceAt, nm);
            n.hasFaceAt = false;
            if (NpcGesture(n, (unsigned)g, n.gestureTo, nm)) return;
        }
        if (n.holdAfterMove > 0.f) {   // Gait 2026-11-08: the leader's lock work (act (2, 1)) after his walk to it
            if (n.hasFaceAt) NpcFace(n, n.faceAt, nm);
            n.waitKind = 1;
            n.waitUntil = now + n.holdAfterMove;
            n.holdAfterMove = 0.f;
            return;
        }
    }
    for (int guard = 0; guard < 400; guard++) {
        if (n.calls.empty()) NpcRestartRoot(n);
        Frame& fr = n.calls.back();
        const NpcFunc* fn = Func(fr.func);
        if (!fn || fr.pc < 0 || fr.pc >= (int)fn->ins.size()) {
            Note("%s: script %s pc %d out of range: stopped", nm, HexS(fr.func).c_str(), fr.pc);
            n.stopped = true;
            return;
        }
        const NpcIns& in = fn->ins[fr.pc];
        const unsigned* a = in.a;
        n.ops++;
        auto popTo = [&](int kinds) -> Block* {   // pop blocks until one of `kinds` (bitmask of 1 << kind); returns it popped (copy kept)
            static Block last;
            while (!fr.blocks.empty()) {
                last = fr.blocks.back();
                fr.blocks.pop_back();
                if (kinds & (1 << last.kind)) return &last;
            }
            return nullptr;
        };
        switch (in.op) {
        case 0:    // END: restart this function (LP1 FUN_006CE940(+0xDD0))
            fr.pc = 0; fr.blocks.clear(); return;
        case 1: case 2: {   // IF / IFNOT
            bool t = NpcCond(n, a[0], in.n > 1 ? a[1] : 0, in.n > 2 ? a[2] : 0);
            if (in.op == 2) t = !t;
            if (t || in.end < 0) fr.pc++;
            else fr.pc = in.end + 1;
            break;
        }
        case 3: fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1; break;   // ELSE reached from the true branch
        case 4: fr.pc++; break;                                        // ENDIF
        case 5: case 6: {   // WHILE / UNTIL
            bool t = NpcCond(n, a[0], in.n > 1 ? a[1] : 0, in.n > 2 ? a[2] : 0);
            bool enter = in.op == 5 ? t : !t;
            if (enter && in.end > 0) { Block b; b.kind = 1; b.head = fr.pc; b.end = in.end; fr.blocks.push_back(b); fr.pc++; }
            else fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1;
            break;
        }
        case 7: {   // WEND: back to the loop head (it tests again)
            Block* b = popTo(1 << 1);
            fr.pc = b ? b->head : fr.pc + 1;
            break;
        }
        case 8: case 0x13:   // WAITF n frames
            fr.pc++;
            if (a[0] && n.waitKind != 2) { n.waitKind = 1; n.waitUntil = now + a[0] / 30.0 - 0.001; }   // Script3 2026-11-03: a walk started by condition 3 keeps waiting
            return;
        case 9: {                           // ACT (action request; one update). 0x25xx: the leader's climb / run to
            // Squad7 2026-12-09: the leader's next act waits for his turn act (LP1 s223 start: 0x1100 at 0.09 s, the wire
            // 0x2500 at 0.75 s = the turn motion's length; ours fired the wire 0.14 s into the turn)
            if (n.leader && !n.virt && n.handle >= 0 && a[0] != 0x1100 && Lp1SquadTurning(n.handle)) return;
            fr.pc++;                        // its move target (0x00C71938 ACT 2500/2600/2800): a blocking move here
            unsigned prevAct = n.lp1Act;    // Squad7 2026-12-09: LP1's act-entry plants (Lp1SquadActPlants)
            n.lp1Act = a[0];
            if (a[0] != 0x1100) n.hasFaceAt = false;   // Squad7 2026-12-09: an ACT 0x1100's point lasts until the next act
            NpcEndGesture(n, nm);           // Leader 2026-11-26: a new act ends the leader's LP1 gesture (ACT 0 = stand)
            if (n.patrol && !n.virt && n.handle >= 0) {   // Squad12 2026-12-02: the patrol leg's time is up (LP1: ACT 0 = stand)
                if (a[0] == 0) Lp1SquadActPlants(n.handle, n.patrol == 6 ? kSqActStopRun : kSqActStopWalk, nm);   // Squad7 2026-12-09
                n.patrol = 0;
                if (a[0] == 0) Lp1SquadSetMode(n.handle, kLp1SquadHold, nm);
            } else if (a[0] == 0 && prevAct == 0x7200 && !n.virt && n.handle >= 0) Lp1SquadActPlants(n.handle, kSqActStopWalkTo, nm);
            if (a[0] == 0x1100 && prevAct != 0x1100 && !n.virt && n.handle >= 0 && !Lp1SquadFighting(n.handle)) {   // Squad7 2026-12-09
                int k = prevAct == 0x1400 ? kSqActTurnFromRun : prevAct == 0x0400 ? kSqActTurnFromJump :
                        (prevAct == 0x7200 || prevAct == 0x1300) ? kSqActTurnFromWalk : -1;
                if (k >= 0) Lp1SquadActPlants(n.handle, k, nm);
            }
            if (!n.virt && n.handle >= 0) {   // Sound8 2026-11-28: the LP1 motion sounds of a turn / ledge drop (lp1_unitsfx.cpp)
                void Lp1UnitSfxSquadAct(int handle, unsigned act, const float* target);
                Lp1UnitSfxSquadAct(n.handle, a[0], Lp1SquadFighting(n.handle) ? nullptr : n.target);   // a fight's turn: to the target
            }
            if ((a[0] & 0xFF) == 0 && ((a[0] >> 8) & 0xFF) == 0x25) {
                // Squad8 2026-11-28: LP1's ACT 0x2500 fires the wire from where it stands at the move target (the s223 leader
                // from his (2, 0) spot, through the walkway rail's gap); the old run to a generated grapple spot is the fallback
                if (!n.virt && n.handle >= 0 && Lp1SquadGrappleTo(n.handle, n.target, g_npcShotUp, nm)) {
                    n.waitKind = 2;
                    n.waitUntil = NpcNow() + 12.0;
                    Note("%s: fires the wire from here at %.0f %.0f %.0f + %.0f cm (LP1 ACT 0x2500)", nm, n.target[0], n.target[1], n.target[2], g_npcShotUp);
                } else NpcMoveTo(n, true);
            }
            if (!n.virt && n.handle >= 0 && Lp1SquadFighting(n.handle)) {   // Squad3 2026-11-24: acts inside a fight loop
                unsigned hi = (a[0] >> 8) & 0xFF;   // LP1 0x78 run / 0x72 walk on the target firing, 0x11 turn to it, 0 stand
                if (hi == 0x78 || hi == 0x72) Lp1SquadAdvance(n.handle, hi == 0x78 ? 2 : 1);
                else if (hi == 0x11) Lp1SquadFaceTarget(n.handle);
                else if (hi == 0) Lp1SquadAdvance(n.handle, 0);
                return;
            }
            if (n.leader && n.wanderOn && !n.wanderMoving && (a[0] & 0xFF) == 0 && (((a[0] >> 8) & 0xFF) == 0x78 || ((a[0] >> 8) & 0xFF) == 0x72) &&
                !n.virt && n.handle >= 0) {   // Squad6 2026-11-26: the watch round's walk / run
                bool run = ((a[0] >> 8) & 0xFF) == 0x78;
                if (Lp1SquadMoveTo(n.handle, n.wander, run, nm)) n.wanderMoving = true;
            }
            if (a[0] == 0x400 && !n.virt && n.handle >= 0) Lp1SquadJump(n.handle);   // Squad3 2026-11-24: LP1 jump
            if ((a[0] & 0xFF) == 0 && ((a[0] >> 8) & 0xFF) == 0x11 && !n.leader && !n.virt && n.handle >= 0)
            {   // Squad3 2026-11-24: LP1 act 0x1100 = turn to the move target (members too)
                if (g_npcLegTurn) NpcTurnAct(n, nm);   // Squad9 2026-11-29: a turn act with LP1's time; the next ACTW waits
                else NpcFace(n, n.target, nm);
            }
            if ((a[0] & 0xFF) == 0 && ((a[0] >> 8) & 0xFF) == 0x28 && n.leader && g_npcStage == "s223" && !n.virt && n.handle >= 0 &&
                GetPrivateProfileIntW(L"LP1Test", L"LeaderActs", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
                // Gait 2026-11-08: LP1's leader walks on after his climb onto the walkway (act 0x2800 -> 0x7800, real LP1
                // game\LP1s): south along the walkway, up the ramp, east to his waiting spot above the door lock, where h3's
                // 13/3 finds him 5 m from the lock (16707 1226 -50115). Points: LP1's own trace.
                static const float kAfterClimb[4][3] = {{16300, 941, -48880}, {16289, 1226, -49713}, {16296, 1226, -50016}, {16707, 1226, -50115}};
                n.legs.clear();
                for (auto& q : kAfterClimb) n.legs.push_back({q[0], q[1], q[2]});
                n.leg = 0;
                if (Lp1SquadMoveTo(n.handle, n.legs[0].data(), true, nm)) Note("%s: walks on after the climb (LP1 act 0x7800, 4 legs)", nm);
                else n.legs.clear();
            }
            if ((a[0] & 0xFF) == 0 && ((a[0] >> 8) & 0xFF) == 0x11 && n.leader) {   // Gait 2026-11-08: LP1 act 0x1100 turns to the move target
                memcpy(n.faceAt, n.target, 12);
                n.hasFaceAt = true;
                // Squad7 2026-12-09: LP1's turn act. The point stays for the next (2, n): ours meets this ACT 5 m before the
                // lock (C716E8's walk is the (2, 1) run here), so after that run he turns again, as LP1 does there
                // Squad7 2026-12-10: at h3 he still stands at his waiting spot 5 m out; LP1 runs first (C716E8) and turns at the
                // lock (17199 -50111, 1.32 s after h3). The turn started here was cut by (2, 1) one frame later: now it waits
                // for that run (s223 lock only; elsewhere as before)
                // (the turn's point lies past the lock: the ACT comes right after the route walk 0x40000 was taken, routeWalkAt)
                bool lockRun = false;
                if (g_npcStage == "s223" && NpcNow() - n.routeWalkAt < 0.5 && Lp1LeaderMotOn()) {
                    float p[3];
                    NpcPos(n, p);
                    float dx = 17250.f - p[0], dz = -50100.f - p[2];
                    lockRun = dx * dx + dz * dz > 150.f * 150.f;
                }
                if (lockRun) Note("%s: ACT 1100 5 m from the lock: the turn waits for the (2, 1) run (LP1 turns at the lock)", nm);
                else if (!NpcLeaderTurn(n, n.target, nm)) NpcFace(n, n.target, nm);
            }
            if (g_npcLedge && n.ledgeWalk && ((a[0] >> 8) & 0xFF) == 0x45) {   // Script3 2026-11-03: ACT 4500 = jump down
                float dx = n.target[0] - n.ledgeFrom[0], dz = n.target[2] - n.ledgeFrom[2], l = sqrtf(dx * dx + dz * dz);
                if (l > 1.f) {                  // off the ledge: 4 m on along the walk's direction, at ledge height (it falls)
                    n.target[0] += dx / l * g_ledgeOut;   // Squad3 2026-11-24: 150 cm (was 400): LP1's members drop
                    n.target[2] += dz / l * g_ledgeOut;   // about straight down off h22's ledge (land z -53570, ledge z -53700)
                    n.target[1] -= 3000.f;   // Squad3 2026-11-24: a drop: the goal lies below (a goal at ledge height made the driver
                                             // grapple back up after the fall and then teleport them onto the ledge)
                    char nm[64];
                    NpcName(n, nm, sizeof(nm));
                    Note("%s: jumps down from the ledge (LP1 ACT 4500 after the floor ended)", nm);
                    NpcMoveTo(n, false);   // Squad3 2026-11-24: a walk off the edge (LP1 drops about straight down)
                }
                n.ledgeWalk = false;
            }
            return;
        }
        case 0xA: {                         // ACTW: action and wait; 0x13xx / 0x14xx = walk / run to the move target
            unsigned hi = (a[0] >> 8) & 0xFF;
            if (NpcTurnBusy(n, (a[0] & 0xFF) == 0 && (hi == 0x13 || hi == 0x14 || hi == 0x04))) return;   // Squad9: after LP1's turn act
            // Squad7 2026-12-10: the leader's ACTW waits for his turn act too (as his ACT, case 9): after the second lock's (2, 3)
            // his ACT 0x1100 turn was cut a frame later by the ACTW 0x1300 walk
            if (n.leader && !n.virt && n.handle >= 0 && Lp1SquadTurning(n.handle)) return;
            fr.pc++;
            n.lp1Act = a[0];                // Squad7 2026-12-09
            NpcEndGesture(n, nm);           // Leader 2026-11-26
            if (!n.virt && n.handle >= 0) {   // Sound8 2026-11-28: the LP1 motion sounds of a turn / ledge drop (lp1_unitsfx.cpp)
                void Lp1UnitSfxSquadAct(int handle, unsigned act, const float* target);
                Lp1UnitSfxSquadAct(n.handle, a[0], Lp1SquadFighting(n.handle) ? nullptr : n.target);   // a fight's turn: to the target
            }
            if ((a[0] & 0xFF) == 0 && (hi == 0x13 || hi == 0x14)) NpcMoveTo(n, hi == 0x14);
            else {
                if (a[0] == 0x400 && !n.virt && n.handle >= 0) Lp1SquadJump(n.handle, g_npcLegTurn && !n.leader ? n.target : nullptr);   // Squad3 2026-11-24: LP1 jump (ACTW 400); Squad9: at the move target
                n.waitKind = 1; n.waitUntil = now + (a[0] == 0x400 && g_npcLegTurn && !n.leader ? g_npcJumpSec : 1.0);   // Squad9: LP1's jump act time
            }
            return;
        }
        case 0xB: fr.pc++; if (NpcCmd(n, a[0], a[1])) return; break;
        case 0xC: case 0x1D: fr.pc++; break;
        case 0xD: {   // CALL
            fr.pc++;
            if (n.calls.size() >= 10 || !Func(a[0])) { Note("%s: call %s refused (depth / not decoded)", nm, HexS(a[0]).c_str()); break; }
            Frame f;
            f.func = a[0];
            n.calls.push_back(f);
            break;
        }
        case 0xE:   // RET
            n.calls.pop_back();
            if (n.calls.empty()) { NpcRestartRoot(n); return; }
            break;
        case 0xF: NpcRestartRoot(n); return;                   // RESET to the base script (registers kept)
        case 0x10: {   // REPEAT n
            if (!a[0]) { fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1; break; }
            Block b; b.kind = 2; b.head = fr.pc; b.end = in.end; b.count = (int)a[0]; fr.blocks.push_back(b); fr.pc++;
            break;
        }
        case 0x11: {   // ENDREP
            if (!fr.blocks.empty() && fr.blocks.back().kind == 2) {
                Block& b = fr.blocks.back();
                if (--b.count > 0) { fr.pc = b.head + 1; break; }
                fr.blocks.pop_back();
            }
            fr.pc++;
            break;
        }
        case 0x12: {   // BREAK: innermost loop / repeat / switch / timeloop
            Block* b = popTo((1 << 1) | (1 << 2) | (1 << 3) | (1 << 4));
            if (!b) { Note("%s: break outside a block: script restarted", nm); fr.pc = 0; fr.blocks.clear(); return; }
            fr.pc = b->end + 1;
            break;
        }
        case 0x14: fr.pc = 0; fr.blocks.clear(); return;     // RESTART this function
        case 0x15: if (a[0] < 16) { n.regs[a[0]] = (float)(int)a[1]; n.regT[a[0]] = now; } fr.pc++; break;
        case 0x16: if (a[0] < 16) { n.regs[a[0]] = (float)((rand() % ((a[1] >> 16) + 1)) + (a[1] & 0xFFFF)); n.regT[a[0]] = now; } fr.pc++; break;
        case 0x17: if (a[0] < 16) n.regs[a[0]] += (float)(int)a[1]; fr.pc++; break;
        case 0x18: if (a[0] < 16) { n.regs[a[0]] -= (float)(int)a[1]; if (n.regs[a[0]] < 0) n.regs[a[0]] = 0; } fr.pc++; break;
        // REG+DT / REG-DT count LP1's delta time (30 per second). LP1 runs them once a frame (WAITF 1 = the next frame);
        // ours waits 1/30 s real time on WAITF 1, so one frame's dt30 per loop counted a 6-7 s REGRND wait (C73080,
        // the split-up) as ~25 s. Squad4 2026-11-24: count the real time since the register was last set / counted.
        case 0x21: case 0x22: if (a[0] < 16) {
            double el = n.regT[a[0]] > 0 ? now - n.regT[a[0]] : dt30 / 30.0;
            if (el < 0 || el > 1.0) el = dt30 / 30.0;
            n.regT[a[0]] = now;
            float d = (float)(int)a[1] * (float)(el * 30.0);
            n.regs[a[0]] += in.op == 0x21 ? d : -d;
            if (n.regs[a[0]] < 0) n.regs[a[0]] = 0;
        } fr.pc++; break;
        case 0x19: {   // SWITCH reg
            int v = a[0] < 16 ? (int)floorf(n.regs[a[0]] + 0.5f) : 0;
            int target = -1, def = -1;
            for (int i = fr.pc + 1; i > fr.pc && i < (int)fn->ins.size() && (in.end < 0 || i < in.end);) {
                const NpcIns& c = fn->ins[i];
                if (c.op == 0x1B && (int)c.a[0] == v && target < 0) target = i + 1;
                if (c.op == 0x1C && def < 0) def = i + 1;
                if (c.op != 0x1B && c.op != 0x1C) break;
                if (c.end <= i) break;
                i = c.end;
            }
            if (target < 0) target = def;
            if (target < 0) { fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1; break; }
            Block b; b.kind = 3; b.head = fr.pc; b.end = in.end; fr.blocks.push_back(b);
            fr.pc = target;
            break;
        }
        case 0x1B: {   // CASE reached from the case above: the switch ends
            Block* b = popTo(1 << 3);
            fr.pc = b ? b->end + 1 : fr.pc + 1;
            break;
        }
        case 0x1C: fr.pc++; break;                     // DEFAULT reached: go on
        case 0x1A: popTo(1 << 3); fr.pc++; break;      // ENDSW
        case 0x1E: {   // CONTINUE: next round of the innermost loop
            Block* b = popTo((1 << 1) | (1 << 2) | (1 << 4));
            if (!b) { fr.pc++; break; }
            if (b->kind == 1) fr.pc = b->head;
            else { fr.blocks.push_back(*b); fr.pc = b->end; }
            break;
        }
        case 0x1F: case 0x20:   // WAITT n (1/30 s)
            fr.pc++;
            if ((int)a[0] > 0) { n.waitKind = 1; n.waitUntil = now + (int)a[0] / 30.0; }
            return;
        case 0x23: {   // TIMELOOP n: run the body until n/30 s passed (checked at ENDTL)
            if ((int)a[0] <= 0 || in.end < 0) { fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1; break; }
            Block b; b.kind = 4; b.head = fr.pc; b.end = in.end; b.t0 = now; b.dur = (int)a[0] / 30.f; fr.blocks.push_back(b);
            fr.pc++;
            break;
        }
        case 0x24: {   // ENDTL
            if (!fr.blocks.empty() && fr.blocks.back().kind == 4) {
                Block& b = fr.blocks.back();
                if (now - b.t0 < b.dur) { fr.pc = b.head + 1; return; }
                fr.blocks.pop_back();
            }
            fr.pc++;
            break;
        }
        default:
            Note("%s: unknown op %X: stopped", nm, in.op);
            n.stopped = true;
            return;
        }
    }
}

void NpcLoad(const std::string& stage) {
    g_npcs.clear();
    g_npcStage = stage;
    auto it = g_d.units.find(stage);
    if (!g_npcOn || it == g_d.units.end()) return;
    for (auto& u : it->second) {
        auto r = g_d.roots.find(u.script);
        if (r == g_d.roots.end() || !Func(r->second)) { Note("npc r%d: no script %s", u.record, u.script.c_str()); continue; }
        Npc n;
        n.def = u;
        n.leader = u.script == "leader";
        n.root = r->second;
        memcpy(n.vpos, u.pos, 12);
        memcpy(n.target, u.pos, 12);
        g_npcs.push_back(n);
    }
    Note("npc scripts: %zu squad brains for %s (%s)", g_npcs.size(), stage.c_str(), Lp1SquadCount() ? "Squad1's units" : "virtual: no squad units");
}

void NpcFrame(float dt30) {
    for (auto& n : g_npcs) {
        if (n.stopped) continue;
        if (!n.started) {
            if (!LpGroupAwake(n.def.group)) continue;
            n.started = true;
            n.handle = Lp1SquadFindRecord(n.def.record);
            Lp1SquadMember m;
            n.virt = !(n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present);
            if (!n.virt) memcpy(n.vpos, m.pos, 12);
            NpcRestartRoot(n);
            char nm[64];
            NpcName(n, nm, sizeof(nm));
            Note("%s: brain %s started (%s)", nm, n.def.script.c_str(), n.virt ? "virtual" : "squad unit");
        }
        if (LpGroupDeleted(n.def.group)) {   // LP1's event killGroup / AreaSet delete: the unit and its brain go
            char nm[64];
            NpcName(n, nm, sizeof(nm));
            Note("%s: group %d deleted: brain stopped", nm, n.def.group);
            n.stopped = true;
            continue;
        }
        if (!n.virt) {
            Lp1SquadMember m;
            if (n.handle >= 0 && Lp1SquadGet(n.handle, &m) && m.present && !m.alive) {
                char nm[64];
                NpcName(n, nm, sizeof(nm));
                Note("%s: died: brain stopped", nm);
                n.stopped = true;
                continue;
            }
        }
        NpcStep(n, dt30);
        n.where = n.waitKind == 2 ? "moving" : n.waitKind == 1 ? "waiting" : "running";
    }
}

// ================================================================ mission hooks
int g_lastMission = -2;
void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    g_ctrls.clear();
    int m = Lp1MissionNumber();
    bool fresh = true;
    for (int k = 8; k < 24; k++) if (Lp1MissionWord(k)) fresh = false;
    if (m != g_oneShotMission || fresh) { g_oneShot.clear(); g_oneShotMission = m; }
    if (!g_evOn) return;
    if (!g_d.ok && !LoadData(&g_d.why)) { Note("events: %s", g_d.why.c_str()); return; }
    auto it = g_d.stageStart.find(stage);
    if (it != g_d.stageStart.end())
        for (unsigned a : it->second) StartCtrl(a, std::string(stage) + " load (cScr load)");
    NpcLoad(stage);
}
void OnFrame(const char*, double, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (!g_evOn) return;
    float dt30 = dt * 30.f;
    if (dt > 0.f && dt < 0.5f) g_npcClock += dt;   // Squad6 2026-11-26: NPC game clock (only while the stage hooks run)
    UpdateCtrls(dt30);
    NpcFrame(dt30);
}
bool OnEvent(int eventNo, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (!g_evOn) return false;
    if (!g_d.ok && !LoadData(&g_d.why)) { Note("events: %s", g_d.why.c_str()); return false; }
    StartEvent(eventNo >> 8, eventNo & 0xFF, who);
    return true;
}
void OnUnload(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (!g_ctrls.empty()) Note("%s unloading: %zu event controller(s) stopped", stage, g_ctrls.size());
    g_ctrls.clear();
    g_npcs.clear();
}
const Lp1StageHook kHook = {"events", nullptr, OnLoad, OnFrame, OnEvent, OnUnload};

}  // namespace

// ================================================================ API
void Lp1EventsInstall() {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (g_inited) return;
    g_inited = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_evOn = GetPrivateProfileIntW(L"LP1Test", L"Events", 1, ini.c_str()) != 0;
    g_npcOn = GetPrivateProfileIntW(L"LP1Test", L"NpcScripts", 1, ini.c_str()) != 0;
    g_npcLedge = GetPrivateProfileIntW(L"LP1Test", L"NpcLedge", 1, ini.c_str()) != 0;   // Script3 2026-11-03
    g_ledgeOut = (float)GetPrivateProfileIntW(L"LP1Test", L"NpcLedgeOut", 150, ini.c_str());   // Squad3 2026-11-24
    g_npcShotUp = (float)GetPrivateProfileIntW(L"LP1Test", L"NpcShotUp", 60, ini.c_str());     // Squad8 2026-11-28
    g_leaderAtFoot = GetPrivateProfileIntW(L"LP1Test", L"LeaderStartAtFoot", 1, ini.c_str());   // Squad8 2026-11-28
    g_npcLegTurn = GetPrivateProfileIntW(L"LP1Test", L"NpcLegTurn", 1, ini.c_str());
    {
        wchar_t w[32] = {};
        GetPrivateProfileStringW(L"LP1Test", L"LeaderLockArrive", L"50", w, 32, ini.c_str());
        g_leaderLockArrive = (float)_wtof(w);
        GetPrivateProfileStringW(L"LP1Test", L"LeaderLockRunSpeed", L"1.3", w, 32, ini.c_str());
        g_leaderLockRunSpd = (float)_wtof(w);
    }
    g_npcTurnAlways = GetPrivateProfileIntW(L"LP1Test", L"NpcLegTurnAlways", 1, ini.c_str());   // Squad7 round 3          // Squad9 2026-11-29
    { wchar_t jb[32]; GetPrivateProfileStringW(L"LP1Test", L"NpcJumpSeconds", L"1.58", jb, 32, ini.c_str()); g_npcJumpSec = (float)_wtof(jb); }   // Squad9
    g_npcGameClock = GetPrivateProfileIntW(L"LP1Test", L"NpcGameClock", 1, ini.c_str()) != 0;   // Squad6 2026-11-26
    g_leaderWatch = GetPrivateProfileIntW(L"LP1Test", L"LeaderWatch", 1, ini.c_str()) != 0;      // Squad6 2026-11-26
    g_leaderWatchR = (float)GetPrivateProfileIntW(L"LP1Test", L"LeaderWatchCm", 2400, ini.c_str());
    srand(GetTickCount());
    Lp1MissionAddHook(&kHook);
    Log("lp1 events: interpreter %s, npc scripts %s ([LP1Test] Events / NpcScripts; lpc\\lp1_events.json)", g_evOn ? "on" : "off", g_npcOn ? "on" : "off");
    Lp1S223Install();
}

bool Lp1EventsStart(int kind, int no, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (!g_d.ok && !LoadData(&g_d.why)) return false;
    return StartEvent(kind, no, who && *who ? who : "door");
}
bool Lp1EventsStartAt(unsigned addr, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    if (!g_d.ok && !LoadData(&g_d.why)) return false;
    if (!g_d.rt.count(addr)) return false;
    StartCtrl(addr, std::string("at ") + HexS(addr) + " (" + (who ? who : "door") + ")");
    return true;
}
int Lp1EventsRunning() { std::lock_guard<std::recursive_mutex> l(g_ev); return (int)g_ctrls.size(); }

int Lp1NpcList(Lp1NpcInfo* out, int max) {
    std::lock_guard<std::recursive_mutex> l(g_ev);
    int k = 0;
    for (auto& n : g_npcs) {
        if (k >= max) break;
        Lp1NpcInfo& i = out[k++];
        i.record = n.def.record; i.group = n.def.group; i.member = n.def.member; i.leader = n.leader;
        i.running = n.started && !n.stopped; i.virt = n.virt; i.script = n.def.script;
        i.where = n.started ? n.where : "asleep";
        memcpy(i.pos, n.vpos, 12);
    }
    return k;
}

namespace door {
Json EventsCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    if (sub == "events" || sub == "npc") {   // read
        std::lock_guard<std::recursive_mutex> l(g_ev);
        Json j = Json::Object();
        j["ok"] = true;
        j["events_on"] = g_evOn;
        j["npc_on"] = g_npcOn;
        j["npc_clock"] = NpcNow();   // Squad6 2026-11-26: the brains' game clock (s)
        j["npc_game_clock"] = g_npcGameClock;
        j["data"] = g_d.ok ? std::string("lpc\\lp1_events.json") : g_d.why.empty() ? std::string("not loaded yet") : g_d.why;
        Json cs = Json::Array();
        for (auto& c : g_ctrls) {
            Json e = Json::Object();
            e["id"] = c->id; e["name"] = c->name; e["entry"] = HexS(c->entry); e["ops"] = c->ops;
            e["age_s"] = Now() - c->started;
            Json xs = Json::Array();
            for (int i = 0; i < 4; i++) {
                if (!c->ctx[i].state && !c->ctx[i].pc) continue;
                Json x = Json::Object();
                char b[32];
                _snprintf_s(b, _TRUNCATE, "0x%02X", c->ctx[i].state);
                x["ctx"] = i; x["pc"] = HexS(c->ctx[i].pc); x["state"] = b; x["timer"] = c->ctx[i].timer;
                x["counter"] = c->ctx[i].counter; x["cond"] = c->ctx[i].cond;
                auto it = g_d.rt.find(c->ctx[i].pc);
                if (it != g_d.rt.end()) x["op"] = RtName(it->second.op);
                xs.push(x);
            }
            e["contexts"] = xs;
            cs.push(e);
        }
        j["controllers"] = cs;
        Json ones = Json::Array();
        for (int n : g_oneShot) ones.push(Json(n));
        j["oneshot_fired_kind1"] = ones;
        Json ns = Json::Array();
        for (auto& n : g_npcs) {
            Json e = Json::Object();
            char nm[64];
            NpcName(n, nm, sizeof(nm));
            e["npc"] = nm; e["script"] = n.def.script; e["started"] = n.started; e["stopped"] = n.stopped;
            e["virtual"] = n.virt; e["handle"] = n.handle;
            e["state"] = n.stopped ? std::string("stopped") : n.started ? n.where : std::string("asleep");
            Json p = Json::Array();
            for (int i = 0; i < 3; i++) p.push(Json((double)n.vpos[i]));
            e["pos"] = p;
            if (!n.calls.empty()) {
                const NpcFunc* fn = Func(n.calls.back().func);
                int pc = n.calls.back().pc;
                e["at"] = fn && pc >= 0 && pc < (int)fn->ins.size() ? HexS(fn->ins[pc].addr) : HexS(n.calls.back().func);
                e["depth"] = (int)n.calls.size();
            }
            Json r = Json::Array();
            for (int i = 0; i < 6; i++) r.push(Json((double)n.regs[i]));
            e["regs0_5"] = r;
            ns.push(e);
        }
        j["npcs"] = ns;
        j["s223"] = Lp1S223Status();
        Json lg = Json::Array();
        for (auto& s : g_log) lg.push(Json(s));
        j["log"] = lg;
        return j;
    }
    Job job;
    job.agent = agent;
    job.area = "lp1:mission";
    job.kind = "mission";
    for (size_t i = 0; i < args.size(); i++) { if (i) job.target += " "; job.target += args[i]; }
    if (sub == "event") {   // mission event <kind>:<no> | <EVENT NO> | 0x<script address>
        std::string s = arg(1);
        if (s.empty()) { Json e = Json::Object(); e["ok"] = false; e["error"] = "mission event <kind>:<no> | <EVENT NO (kind<<8|no)> | 0x<LP1 script address>"; return e; }
        job.apply = [s](Applied& a, std::string* why) -> Step {
            bool ok;
            size_t c = s.find(':');
            if (c != std::string::npos) ok = Lp1EventsStart(atoi(s.c_str()), atoi(s.c_str() + c + 1), "door");
            else if (s.rfind("0x", 0) == 0 && s.size() > 5) ok = Lp1EventsStartAt((unsigned)strtoul(s.c_str(), nullptr, 16), "door");
            else { int no = (int)strtol(s.c_str(), nullptr, 0); ok = Lp1EventsStart(no >> 8, no & 0xFF, "door"); }
            if (!ok) { *why = "not started (door 'mission events' log)"; return Step::Failed; }
            a.oldv = "-"; a.newv = "event " + s + " started";
            return Step::Done;
        };
    } else if (sub == "tut") {   // mission tut <input> <0|1>  (stage_s223.cpp tutorial inputs)
        std::string name = Lower(arg(1));
        int v = args.size() > 2 ? atoi(arg(2).c_str()) : 1;
        job.apply = [name, v](Applied& a, std::string* why) -> Step {
            if (!Lp1S223Input(name, v, why)) return Step::Failed;
            a.oldv = "-"; a.newv = name + "=" + std::to_string(v);
            return Step::Done;
        };
    } else {
        Json e = Json::Object();
        e["ok"] = false;
        e["error"] = "mission events | npc | event <kind>:<no>|<no>|0x<addr> | tut <input> <0|1>";
        return e;
    }
    return Submit(job);
}
}  // namespace door
