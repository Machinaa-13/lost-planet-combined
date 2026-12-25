// LP1 s223 (Mission 0): the remaining scripting gaps (Script3, 2026-11-03). Header and overview: lp1_s223_extra.h.
// Notes: notes\lp1-missions.md "Mission 0 remaining gaps (Script3, 2026-11-03)", notes\engine\lp1.md.
//
// LP1 facts (LP1 addresses; names in work\function-map\lp1_names.csv):
//   sVibMgr (LP1 0x00CD3B10 DTI): pad request 0x00699BA0 (level, u16 start, u16 end, s16 frames, prio) and camera
//   quake request 0x00699EA0 (vec3 amplitude, s16 frames, float decay, prio). The event ops 0x16 / 0x17 (0x006A85C0 /
//   0x006A8610) pass their args straight through, the shake's 5th arg times 0.01 (0x00C5CE00).
//   LP2 has the same manager with a player index first: pad 0x00875070 (__thiscall, RET 0x18), camera 0x008756B0
//   (__thiscall, RET 0x14), global g_sVibMgr 0x01852FA4 (LP2's FSM orders PadVibSetParameter / CameraVibSetParameter
//   feed the same requests).
//   Event op 0x1E (0x006A88E0) calls 0x006BBD20 on the player's camera unit: the camera is put behind the player
//   (used right after teleportPlayer). LP2: uCtrlCamera 0x008F6390 (__thiscall(float time, char flip), RET 8).
//   cThinkNpc conditions 0x006E0C90: 0 near move target, 1 near you, 2 member no., 3 floor 50 cm ahead (line test),
//   4/5/7 flags, 6 -> cThink 0x60000001 with register b (FUN_006C4080 = condRouteNodeExists: a route node with the
//   mask in register b exists; no enemy search, no distance: Squad7 2026-12-23, lp1_routenodes.cpp; only the s223
//   leader's route walk 0x00C716E8 uses it),
//   8 you are in front (angle to the look target +0xD20, FUN_006E0A00), 9 facing the move target within b (4096 per
//   turn, FUN_009F1190), 10..12 s223 boxes (constants 0x00B65D24..40), 13 your x < unit x + 200.
//   cThink conditions 0x006CAC10: 0x60000000 = unit +0xD90 bit 21 (the fight loop's end), 0x6000001C / 1E target
//   (think +0x38) within b (3D / 2D), 0x6000001F facing the target within b, 0x60000020 pitch to the move target < b,
//   0x60000034 think slot b set.
//   LP1 HUD (0x0094F750, "053_b-button-action"): global word 0 bits NO 5 / 6 / 7 / 8 show patterns 0xBF / 0xC0 / 0xC1 /
//   0x7C of etc\cockpit\interf_01 = "C/X: Fire Anchor", "E/B: Close Gate", "S/W/LS: Activate Wire", "C/X: Release".
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_s223_extra.h"
#include "lp1_routenodes.h"   // Squad7 2026-12-23: NPC condition 6
#include "imgui.h"
#include "../ui/ui_internal.h"   // ui::GetFont
#include "../ui/ui_keys.h"       // ui::KeyDisplayName
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
constexpr DWORD kVibMgr = 0x01852FA4;        // LP2 g_sVibMgr
constexpr DWORD kPlanetUnit = 0x018D0CD0;    // LP2 g_sPlanetUnit
constexpr DWORD kPlanetMain = 0x018D08AC;    // LP2 g_sMain
constexpr DWORD kInfoManager = 0x01852238;   // LP2 g_sInfoManager (+0x68: key config, 45 dwords)
constexpr float kPi = 3.14159265f;
constexpr float kAng = 4096.f / (2.f * kPi); // LP1 angle units (0x00C5CDC0 = 651.9)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }
bool IniOn(const wchar_t* k, int def = 1) { return GetPrivateProfileIntW(L"LP1Test", k, def, Ini().c_str()) != 0; }

bool g_rumble = true, g_shake = true, g_camReset = true, g_cond = true, g_prompts = true;
bool g_shakeTime = true;   // [LP1Test] Lp1ShakeTime
int g_camAgain;   // mission frames until the second camera-behind (event op 0x1E)

// ---------------------------------------------------------------- LP2 calls
using PadReq_t = void(__thiscall*)(void*, char, u8, unsigned short, unsigned short, unsigned short, u8);
using CamReq_t = void(__thiscall*)(void*, char, const float*, short, float, u8);
using CamBehind_t = void(__thiscall*)(void*, float, char);
const PadReq_t PadReq = (PadReq_t)0x00875070;
const CamReq_t CamReq = (CamReq_t)0x008756B0;
const CamBehind_t CamBehind = (CamBehind_t)0x008F6390;
using GetLife_t = float(__thiscall*)(const u8*);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;

bool SafePad(void* m, u8 lv, unsigned short a, unsigned short b, unsigned short f, u8 p) {
    __try { PadReq(m, 0, lv, a, b, f, p); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeCam(void* m, const float* v, short f, float d, u8 p) {
    __try { CamReq(m, 0, v, f, d, p); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeBehind(void* cam) {
    __try { CamBehind(cam, 0.f, 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeLife(const u8* u, float* out) { __try { *out = GetLife(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

// ---------------------------------------------------------------- hostiles (Akrid of woken groups), cached per 0.1 s
struct Hostile { const u8* unit; float pos[3]; };
std::vector<Hostile> g_hostiles;
double g_hostilesAt = -1;
bool GroupAwake(int g) {
    u8* pm = nullptr;
    unsigned w = 0;
    if (g == 0) return true;
    return g > 0 && g < 128 && Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + 0x14680 + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31)));
}
const std::vector<Hostile>& Hostiles() {
    double now = Now();
    if (now - g_hostilesAt < 0.1) return g_hostiles;
    g_hostilesAt = now;
    g_hostiles.clear();
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return g_hostiles;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int k = 0; u && k < 8192; k++) {
            DWORD fl = 0;
            u8 cat = 0, g = 0;
            if (Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2) && Rd(u + 0x1F, &cat) && cat == 3 && Rd(u + 0xCD1, &g) && GroupAwake(g)) {
                float life = 0;
                Hostile h;
                h.unit = u;
                if (SafeLife(u, &life) && life > 0.f && Rd(u + 0x30, &h.pos[0]) && Rd(u + 0x34, &h.pos[1]) && Rd(u + 0x38, &h.pos[2]))
                    g_hostiles.push_back(h);
            }
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
    return g_hostiles;
}
float D3(const float a[3], const float b[3]) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
float D2(const float a[3], const float b[3]) { float x = a[0] - b[0], z = a[2] - b[2]; return sqrtf(x * x + z * z); }
const Hostile* Nearest(const float p[3], float within) {
    const Hostile* best = nullptr;
    float bd = within;
    for (auto& h : Hostiles()) { float d = D3(p, h.pos); if (d < bd) { bd = d; best = &h; } }
    return best;
}
// LP1 horizontal angle (4096 per turn) between a heading (degrees) and the direction from p to q
int YawAngle(float yawDeg, const float p[3], const float q[3]) {
    float dx = q[0] - p[0], dz = q[2] - p[2], l = sqrtf(dx * dx + dz * dz);
    if (l < 0.01f) return 0;
    float r = yawDeg * kPi / 180.f, dot = (sinf(r) * dx + cosf(r) * dz) / l;
    if (dot > 1.f) dot = 1.f;
    if (dot < -1.f) dot = -1.f;
    return (int)(acosf(dot) * kAng) & 0xFFF;
}
bool PlayerPos(float p[3]) {
    u8* me = (u8*)Lp1MissionPlayer();
    return me && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2]);
}

// per-NPC state: the fight range of the last condition 6 and when the fight started
struct Fight { float range = 0; double since = 0; };
std::map<int, Fight> g_fight;
std::map<long long, int> g_condLast;   // (record, condition) -> last answer (the log)
std::recursive_mutex g_lock;

// ---------------------------------------------------------------- LP1 action prompts (game thread -> Present thread)
std::atomic<int> g_prompt{-1};      // global 0 bit NO (5..8), -1 none
std::mutex g_promptLock;
std::string g_promptKey, g_promptLabel;
int g_promptLast = -1;
double g_promptSince = 0;

std::string KeyName(int idx) {   // LP2 key config entry -> display text
    u8* im = nullptr;
    unsigned v = 0xFFFFFFFF;
    if (!Rd((void*)kInfoManager, &im) || !im || !Rd(im + 0x68 + idx * 4, &v) || v == 0xFFFFFFFF) return "?";
    if (v & 0x80000000u) {
        static const int mouse[] = {1, 2, 4, 5, 6};
        unsigned m = v & 0xFF;
        if (m < 5) return ui::KeyDisplayName(mouse[m]);
        char b[16];
        _snprintf_s(b, _TRUNCATE, "MOUSE %u", m);
        return b;
    }
    return ui::KeyDisplayName((int)(v & 0xFF));
}

void PromptFrame() {
    int no = -1;
    if (g_prompts) {
        if (Lp1MissionTest(0, 5)) no = 5;
        else if (Lp1MissionTest(0, 6)) no = 6;
        else if (Lp1MissionTest(0, 7)) no = 7;
        else if (Lp1MissionTest(0, 8)) no = 8;
    }
    if (no != g_promptLast) {
        std::string key, label;
        switch (no) {   // LP2 key config index: 10 ANCHOR, 13 BACT, 0 / 1 FRONT / BACK
        case 5: key = KeyName(10); label = "Fire Anchor"; break;
        case 6: key = KeyName(13); label = "Close Gate"; break;
        case 7: key = KeyName(0) + " / " + KeyName(1); label = "Activate Wire"; break;
        case 8: key = KeyName(10); label = "Release"; break;
        }
        {
            std::lock_guard<std::mutex> l(g_promptLock);
            g_promptKey = key;
            g_promptLabel = label;
        }
        if (no >= 0) Lp1MissionLog("s223 extra: LP1 HUD prompt (global 0/%d): [%s] : %s", no, key.c_str(), label.c_str());
        else if (g_promptLast >= 0) Lp1MissionLog("s223 extra: LP1 HUD prompt off");
        g_promptLast = no;
        g_promptSince = Now();
        g_prompt = no;
    }
}

// ---------------------------------------------------------------- level-triggered flag zones
// LP1's sAreaHit update (0x00656E00) runs every zone that isn't marked fired EVERY frame while you are inside it (the
// fired mark only comes from one-shot actions: messages, continue points). mission.cpp runs a zone once per entry.
// For plain flag-op zones (SUCCESS 0x40 only, no CHECK gates, set / clear) the difference shows where zones overlap:
// s223 h19 (set global 0/5, "Fire Anchor") lies inside h18 (clear 0/5, 6 m high): on the ground under the ledge both
// run (index order: clear, set), once you are reeled up above h19's 2 m only h18 runs and the prompt goes. We re-apply
// those zones' flag ops every frame while you are inside, in index order ([LP1Test] ZoneLevel=1).
struct FlagZone { int index; int shape; float pts[4][2]; float posY, height, radius, centre[3]; int kind, no, ctrl; };
std::vector<FlagZone> g_flagZones;
bool g_zoneLevel = true;
void LoadFlagZones(const char* stage) {
    g_flagZones.clear();
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\";
    for (const char* s = stage; *s; s++) path += (wchar_t)*s;
    path += L"\\mission.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    door::Json j;
    if (!door::Json::parse(text, j)) return;
    const door::Json* hit = j.get("hit");
    if (!hit) return;
    for (auto& z : hit->a) {
        const door::Json* op = z.get("flagop");
        if ((int)z.num("success") != 0x40 || (int)z.num("check") != 0 || !op) continue;
        FlagZone fz = {};
        fz.index = (int)z.num("index");
        fz.shape = (int)z.num("shape");
        fz.posY = (float)z.num("posY");
        fz.height = (float)z.num("height");
        fz.radius = (float)z.num("radius");
        fz.kind = (int)op->num("kind");
        fz.no = (int)op->num("no");
        fz.ctrl = (int)op->num("ctrl");
        if (fz.ctrl != 0 && fz.ctrl != 1) continue;   // toggles stay edge-triggered (mission.cpp)
        if (const door::Json* p = z.get("pts"))
            for (int i = 0; i < 4 && i < (int)p->a.size(); i++) { fz.pts[i][0] = (float)p->a[i].a[0].n; fz.pts[i][1] = (float)p->a[i].a[2].n; }
        if (const door::Json* c = z.get("centre"))
            for (int i = 0; i < 3 && i < (int)c->a.size(); i++) fz.centre[i] = (float)c->a[i].n;
        g_flagZones.push_back(fz);
    }
}
bool InZone(const FlagZone& z, const float p[3]) {
    if (z.shape == 2) return D3(p, z.centre) <= z.radius;
    if (p[1] < z.posY || p[1] > z.posY + z.height) return false;
    int sgn = 0;
    for (int i = 0; i < 4; i++) {
        const float* a = z.pts[i];
        const float* b = z.pts[(i + 1) & 3];
        float cr = (b[0] - a[0]) * (p[2] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
        int s = cr > 0 ? 1 : cr < 0 ? -1 : 0;
        if (s && sgn && s != sgn) return false;
        if (s) sgn = s;
    }
    return true;
}
void ZoneLevelFrame() {
    float me[3];
    if (!g_zoneLevel || g_flagZones.empty() || !PlayerPos(me)) return;
    // Hint 2026-11-24 (parity s223-HU13): LP1 runs the overlapping zones within one frame (h18 clears 0/5, h19 sets it
    // again), so what anyone sees after the frame is the last zone's word. Writing each step made the flag flicker
    // (clear + set, logged, every frame): only the frame's end result is applied now, once, by the zone that decides it.
    struct Net { int kind, no, ctrl, index; };
    Net net[16];
    int n = 0;
    for (auto& z : g_flagZones) {
        if (!InZone(z, me)) continue;
        int i = 0;
        while (i < n && !(net[i].kind == z.kind && net[i].no == z.no)) i++;
        if (i == n) { if (n == 16) continue; n++; }
        net[i] = {z.kind, z.no, z.ctrl, z.index};
    }
    for (int i = 0; i < n; i++) {
        if (Lp1MissionTest(net[i].kind, net[i].no) == (net[i].ctrl == 1)) continue;
        char who[48];
        _snprintf_s(who, _TRUNCATE, "h%d (LP1 every frame inside)", net[i].index);
        Lp1MissionFlag(net[i].kind, net[i].no, net[i].ctrl, who);
    }
}

// ---------------------------------------------------------------- stage hook
void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    LoadFlagZones(stage);
    g_fight.clear();
    g_condLast.clear();
    g_hostilesAt = -1;
    g_promptLast = -2;
}
void OnFrame(const char*, double, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    ZoneLevelFrame();
    PromptFrame();
    if (g_camAgain > 0 && --g_camAgain == 0) {
        void* cam = rb::CameraIfFresh();
        bool ok = cam && SafeBehind(cam);
        Lp1MissionLog("s223 extra: camera behind you again 3 frames after the reset (the body's new heading): %s", ok ? "done" : "no camera");
    }
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_prompt = -1;
    g_promptLast = -1;
    g_fight.clear();
}
const Lp1StageHook kHook = {"s223 extra (Script3)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// Turbo3 2026-12-24: how long a shake or rumble lasts. LP1 and LP2 both count the "frames" of a request by time, not by
// drawn frames, but in their own unit: LP1's is 1/60 s (sPlanetMain +0x38 / +0x68), LP2's 1/30 s (sMain mFps 29.97).
// Passed on as they were, LP1's shakes lasted twice as long (s223's quake 9.3 s instead of 4.7), at any frame rate.
static unsigned Lp2Frames(unsigned lp1Frames) {
    if (!g_shakeTime || !lp1Frames) return lp1Frames;
    unsigned n = (unsigned)(lp1Frames * (29.97f / 60.f) + 0.5f);
    return n ? n : 1;
}

bool Lp1ShakeTimeOn() { return g_shakeTime; }
void Lp1ShakeTimeSet(bool on) { g_shakeTime = on; }
// ================================================================ API
void Lp1S223ExtraInstall() {
    g_rumble = IniOn(L"EventRumble");
    g_shake = IniOn(L"EventShake");
    g_shakeTime = IniOn(L"Lp1ShakeTime");
    g_camReset = IniOn(L"EventCamReset");
    g_cond = IniOn(L"NpcConditions");
    g_prompts = IniOn(L"Lp1Prompts");
    g_zoneLevel = IniOn(L"ZoneLevel");
    Lp1MissionAddHook(&kHook);
    Log("lp1 s223 extra (Script3): rumble %d, shake %d, camera reset %d, npc conditions %d, LP1 prompts %d ([LP1Test] EventRumble / "
        "EventShake / EventCamReset / NpcConditions / Lp1Prompts)", g_rumble, g_shake, g_camReset, g_cond, g_prompts);
}

bool Lp1ExtraVibration(unsigned level, unsigned startValue, unsigned endValue, unsigned frames, unsigned prio) {
    if (!g_rumble) return false;
    void* m = nullptr;
    if (!Rd((void*)kVibMgr, &m) || !m) return false;
    return SafePad(m, (u8)level, (unsigned short)startValue, (unsigned short)endValue, (unsigned short)Lp2Frames(frames), (u8)prio);
}

bool Lp1ExtraShake(const float amp[3], unsigned frames, float decay, unsigned prio) {
    if (!g_shake) return false;
    void* m = nullptr;
    if (!Rd((void*)kVibMgr, &m) || !m) return false;
    return SafeCam(m, amp, (short)Lp2Frames(frames), decay, (u8)prio);
}

bool Lp1ExtraCameraBehind() {
    if (!g_camReset) return false;
    void* cam = rb::CameraIfFresh();
    // LP2's camera-behind reads the body's matrix of the last update, so right after a teleport (event op 0x19 then
    // 0x1E in one frame) it would use the old heading: do it again 3 mission frames later (tested: faces -Z then).
    g_camAgain = 3;
    return cam && SafeBehind(cam);
}

bool Lp1PlayerOnWire() {
    u8* me = (u8*)Lp1MissionPlayer();
    DWORD f2 = 0, st = 0;
    u8 cat = 0;
    return me && Rd(me + 0x1F, &cat) && cat == 1 && Rd(me + 0xD7C, &f2) && Rd(me + 0xCC0, &st) && (f2 & 0x20000000u) && (st & 0x800000u);
}

namespace { bool CondExtra(const Lp1NpcCondCtx& c, unsigned cond, unsigned arg, bool* r); }

bool Lp1NpcCondExtra(const Lp1NpcCondCtx& c, unsigned cond, unsigned arg, bool* r) {
    if (!g_cond) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!CondExtra(c, cond, arg, r)) return false;
    long long key = ((long long)c.record << 32) | cond;   // log each answer change once (evidence; quiet otherwise)
    auto it = g_condLast.find(key);
    if (it == g_condLast.end() || it->second != (int)*r) {
        g_condLast[key] = (int)*r;
        Lp1MissionLog("s223 extra: npc r%d condition 0x%X(%u) -> %s", c.record, cond, arg, *r ? "true" : "false");
    }
    return true;
}

namespace {
bool CondExtra(const Lp1NpcCondCtx& c, unsigned cond, unsigned arg, bool* r) {
    float me[3];
    switch (cond) {
    case 6: {   // cThink 0x60000001 (register b): a route node with that mask exists (LP1 0x006C4080 -> 0x00678C50)
        // Squad7 2026-12-23: was read as "an enemy within that range" (and fed the fight's range below). In LP1's NPC
        // scripts only the s223 leader's route walk 0x00C716E8 asks it (lp1_events.cpp answers his masks first), so the
        // squad's fight loops never went through here; 0x60000000 keeps its own 30 m default.
        float m = arg < 16 && c.regs ? c.regs[arg] : 0.f;
        *r = m >= 1.f && Lp1RouteNodeExists((unsigned)m);
        return true;
    }
    case 0x60000000: {   // unit +0xD90 bit 21: the fight is over (no enemy left in the range; 90 s cap)
        Fight& f = g_fight[c.record];
        float range = f.range > 0.f ? f.range : 3000.f;
        bool none = Nearest(c.pos, range) == nullptr;
        // Squad10 2026-11-29 (parity s223-SQ04 / SQ14): LP1's bit 21 is the end of the unit's path move (LP1 FUN_007d9410
        // state 3: within 400 cm of its goal +0x1160, or no path). In the fight loops (C72B48 / C72E10) the goal is the
        // target (cmd 0x6000000E every frame), so the advance phase (REGRND 5 = 60..120 frames, run / walk, the 6-round
        // burst at reg 5 60..40) runs its course unless the member gets within 4 m of the Akrid or there is none (60 m).
        // The old reading ("no enemy within 30 m") broke that phase at once while the tutorial Akrid held 30 m north:
        // every member went straight to the 10-round stand bursts, 3-4 at once from 5.8 s (LP1: 1-2 at a time, after a
        // 6-round burst on the move), and it died in 9.3-10.6 s (LP1 11.8-19.0); no one advanced north (Squad9's open
        // "LP1's fight ends further north"). [LP1Test] SquadFightAdvance=1 (0 = the old reading).
        static int advance = GetPrivateProfileIntW(L"LP1Test", L"SquadFightAdvance", 1, Ini().c_str());
        if (advance && c.unit) {
            const Hostile* h = Nearest(c.pos, 6000.f);
            none = !h || D3(c.pos, h->pos) < 400.f;
        }
        bool capped = f.since && Now() - f.since > 90.0;
        if (capped && !none) Lp1MissionLog("s223 extra: npc r%d fight loop ended by the 90 s cap (enemy still within %.0f cm)", c.record, range);
        *r = none || capped;
        if (*r) f.since = 0;
        return true;
    }
    case 8: {   // you are in front: closer than the look target and within angle b of its direction (FUN_006E0A00)
        if (!PlayerPos(me)) { *r = false; return true; }
        float dp = D3(me, c.pos), dl = D3(c.look, c.pos);
        if (dp > dl) { *r = false; return true; }
        if (dp < 200.f) { *r = true; return true; }
        float dx = c.look[0] - c.pos[0], dz = c.look[2] - c.pos[2];
        float yaw = atan2f(dx, dz) * 180.f / kPi;
        *r = YawAngle(yaw, c.pos, me) <= (int)arg;
        return true;
    }
    case 9:   // facing the move target within b
        *r = c.hasYaw && YawAngle(c.yaw, c.pos, c.move) <= (int)arg;
        return true;
    case 10:  // LP1 s223 boxes (0x00B65D2C..0x00B65D40)
        *r = ((c.pos[0] >= 17200.f && c.pos[0] <= 17450.f) || (c.pos[0] >= 16300.f && c.pos[0] <= 16530.f)) &&
             c.pos[2] >= -54480.f && c.pos[2] <= -53400.f;
        return true;
    case 11: *r = c.pos[2] >= -55388.f; return true;   // 0x00B65D28
    case 12: *r = c.pos[0] >= 16540.f; return true;    // 0x00B65D24
    case 13: *r = PlayerPos(me) && me[0] < c.pos[0] + 200.f; return true;
    case 0x6000001C: case 0x6000001E: case 0x6000001F: {   // the brain's target (think +0x38): cmd 0x60000025's pick (Foes3); else the nearest enemy (60 m)
        const Hostile* h = c.thinkKnown ? nullptr : Nearest(c.pos, 6000.f);
        if (c.thinkKnown && !c.hasThink) { *r = false; return true; }   // Foes3: think +0x38 empty (its Akrid died)
        if (!c.thinkKnown && !h) { *r = false; return true; }
        const float* tp = c.thinkKnown ? c.think : h->pos;
        if (cond == 0x6000001C) *r = D3(c.pos, tp) < (float)arg;
        else if (cond == 0x6000001E) *r = D2(c.pos, tp) < (float)arg;
        else *r = c.hasYaw && YawAngle(c.yaw, c.pos, tp) <= (int)(short)arg;
        return true;
    }
    case 0x60000020: {   // pitch of the move target direction < b (FUN_006C8BA0)
        float d[3] = {c.move[0] - c.pos[0], c.move[1] - c.pos[1], c.move[2] - c.pos[2]};
        float l3 = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), l2 = sqrtf(d[0] * d[0] + d[2] * d[2]);
        if (l3 < 0.01f || l2 < 0.01f) { *r = false; return true; }
        float dot = l2 / l3;
        *r = ((int)(acosf(dot > 1.f ? 1.f : dot) * kAng) & 0xFFF) < (int)arg;
        return true;
    }
    default:
        return false;
    }
}
}  // namespace

bool Lp1ExtraOverlayWanted() { return g_prompt.load() >= 0; }

void Lp1ExtraDraw() {
    int no = g_prompt.load();
    if (no < 0) return;
    std::string key, label;
    {
        std::lock_guard<std::mutex> l(g_promptLock);
        key = g_promptKey;
        label = g_promptLabel;
    }
    if (label.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float W = io.DisplaySize.x, H = io.DisplaySize.y, s = H / 1080.f;
    ImFont* body = ui::GetFont(ui::Font::Body);
    if (!body) body = ImGui::GetFont();
    float fs = 26.f * s;
    const ImU32 orange = IM_COL32(255, 122, 26, 255), ice = IM_COL32(232, 242, 250, 255), steel = IM_COL32(14, 18, 24, 210);
    std::string colon = " : " + label;
    ImVec2 ks = body->CalcTextSizeA(fs, FLT_MAX, 0.f, key.c_str());
    ImVec2 ls = body->CalcTextSizeA(fs, FLT_MAX, 0.f, colon.c_str());
    float pad = 12.f * s, kp = 8.f * s;
    float w = pad + ks.x + kp * 2 + ls.x + pad, h = ks.y + pad * 1.4f;
    // LP1 draws it in the HUD's action slot; ours sits above the radio line, centred (inside the 16:9 middle at 32:9)
    ImVec2 a(W * 0.5f - w * 0.5f, H * 0.68f - h * 0.5f), b(a.x + w, a.y + h);
    dl->AddRectFilled(a, b, steel, 6.f * s);
    ImVec2 ka(a.x + pad, a.y + h * 0.5f - ks.y * 0.5f - 3.f * s), kb(ka.x + ks.x + kp * 2, ka.y + ks.y + 6.f * s);
    dl->AddRect(ka, kb, orange, 4.f * s, 0, 2.f * s);
    dl->AddText(body, fs, ImVec2(ka.x + kp, ka.y + 3.f * s), orange, key.c_str());
    dl->AddText(body, fs, ImVec2(kb.x, a.y + h * 0.5f - ls.y * 0.5f), ice, colon.c_str());
}
