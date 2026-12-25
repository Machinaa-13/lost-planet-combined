// LP1 mission runtime (Forge, 2026-11-02). Header: mission.h. Notes: notes\lp1-missions.md "Mission 1 build".
//
// LP1 rules we follow (LP1 exe, notes\engine\lp1.md "Mission logic"):
//   * flag bank: 8 global words (KIND 0..7) and 16 mission words (KIND 8..15 = mission [0..7]; [8] = radio bits);
//     a flag is (KIND, NO), bit 0x80000000 >> NO. Mission [7] bit 0x1 (KIND 15 NO 31) = mission clear.
//   * AreaHit zone (sAreaHit 0x00656980 / 0x00656C60): SHAPE 1 quad prism (4 points, mPosY .. mPosY + mHeight),
//     SHAPE 2 sphere; CHECK 2 action button, 4 / 8 flag tests (CTRL 1 set, 0 clear), 0x10 in a VS. SUCCESS in LP1's
//     order 0x40 flag op, 0x100 filter, 0x200 continue, 0x2 jump (ends the list for this frame), 0x8 event, 0x10
//     puppet, 0x1 message, 0x4 preload, 0x400 stage special; continue and message zones fire once (message zones
//     with CHECK 2 repeat). AreaSet zone (sAreaSet 0x0065BB40): 0x40 flag op, 0x80 ObjSet groups (CTRL 0 spawn once,
//     1 kill, 2 kill + re-arm).
//   * zone messages 0x32 / 0x3C in mission 1 become radio requests (FUN_00655D80); cMissionBase::play 0x009CE6C0
//     runs the per-mission radio list (radioMessage 0x009CDBB0: done bit, request bit, message, delay in 1/30 s).
//   * a boss-flagged unit's death sets mission [7] bit 0x1 (requestMissionClear 0x006AB310 -> 0x009A42E0).
//
// LP2 side (found for this job, notes\engine\lp1.md "LP2 group wake / delete"):
//   * every ObjSet group is CREATED at area load (scrList_loadObjSet 0x008798F0 calls spawnGroup 0x00F84180 for all
//     128 groups) and sleeps until LP2 sets its mEnemySetFlag bit. LP2's own AreaSet obj-set action is
//     0x007D8F50 (thiscall-like: ecx = sAreaSet, one stack arg = LayoutInfo, RET 4): per group of +0xD4/D6/D8/DA,
//     CTRL (+0xDC) 0: if sPlanetMain (g 0x018D08AC) mEnemySetFlag (+0x14680) bit clear -> sGameManager 0x007E1210
//     (group wake request) + sPlanetMain 0x007D6830 (set the bit); else if mEnemyDeleteFlag (+0x146A0) bit clear ->
//     0x007D8EA0 (delete the group's units, set the bit). We call 0x007D8F50 with a LayoutInfo of our own, so a
//     wake / delete is exactly LP2's.
#include "../lpc.h"
#include "../ui/ui_cutscene.h"   // Cine2 2026-11-08: LP1 HUD prompt hidden in cut-scenes
#include "../rebuild/rebuild.h"
#include "../dev/warp.h"
#include "../dev/spawn.h"  // SpawnUnitNow: stand-in for broken boss classes
#include "../door/json.h"
#include "lp1_teng.h"   // Flow3: Lp1TengStartValue
#include "lp1_rearm.h"   // Flow5: LP1's continue re-arm table (0x0065B050)
#include "mission.h"
#include "../dev/debugkit.h"  // DebugKit 2026-11-29: per-hook frame time for the spike watch
#include "lp1_flow.h"   // Flow 2026-11-24
#include "lp1_voice.h"  // Chime 2026-11-02: Lp1VoiceOnShow / Lp1VoiceInstall
#include "lp1_s223_extra.h"  // Script3 2026-11-03: Lp1S223ExtraInstall, LP1 HUD prompts (Lp1ExtraOverlayWanted / Draw)
#include "lp1_demo.h"  // Cine 2026-11-03: LP1 cut-scenes (Lp1DemoInstall, Lp1DemoOverlayWanted / Draw)
#include "lp1_ak10.h"  // Ak10 2026-11-03: LP1 uAk10 in s223 (Lp1Ak10Install, Lp1Ak10Prefix)
#include "lp1_radio_ui.h"  // Callsign 2026-11-05: the radio line's caller name (Lp1RadioDraw)
#include "lp1_doors.h"  // CoopSync 2026-12-23: Lp1DoorStatesText / Lp1DoorFollowHost
#include "lp1_hints.h"  // Hint 2026-11-24: LP1's hint screens (Lp1HintsFrame, Lp1HintHolding)
#include "imgui.h"
#include "../ui/ui_internal.h"  // the LPC UI fonts (ui::GetFont), when [UI] NewMenus loaded them
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct's EMPTY / MISSION profile
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <deque>
int Lp1CoopFast();   // lp1_coop.cpp (CoopSync): 0 no co-op, 1 host, 2 guest following a host's LP1 game (no lock)
#include <map>
#include <mutex>
#include <set>

using door::Json;

bool Lp1BossDying(void* unit);   // lp1_boss.cpp (Hive2 2026-11-24): uAk40 still in LP1's death act
namespace {

typedef unsigned char u8;

// ---------------------------------------------------------------- game addresses (LP2)
constexpr DWORD kAreaSetGlobal = 0x01851ECC;   // g_sAreaSet
constexpr DWORD kPlanetMain = 0x018D08AC;      // g_sMain (sPlanetMain)
constexpr DWORD kPlanetUnit = 0x018D0CD0;      // sPlanetUnit (move lines)
constexpr DWORD kGameManager = 0x018520C0;
constexpr int kEnemySetFlag = 0x14680, kEnemyDeleteFlag = 0x146A0;  // sPlanetMain, 4 words each (128 groups)
using GroupAction_t = void(__fastcall*)(void* areaSet, void* edx, u8* info);   // 0x007D8F50, RET 4
using SpawnGroup_t = char(__fastcall*)(void* ctrl, void* edx, unsigned group, int offset, unsigned count, int onlyStart);  // 0x00F84180, RET 0x10
using GetLife_t = float(__thiscall*)(u8*);     // uCharacterBase mLife getter 0x009B6F80
using SetLife_t = void(__fastcall*)(u8*, void*, float);  // setter 0x009B6FA0 (RET 4; dev\cheats.cpp hooks it)
const GroupAction_t GroupAction = (GroupAction_t)0x007D8F50;
const SpawnGroup_t SpawnGroup = (SpawnGroup_t)0x00F84180;
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
const SetLife_t SetLife = (SetLife_t)0x009B6FA0;

// ---------------------------------------------------------------- guarded memory
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
bool WrVec(u8* p, const float v[3]) {
    __try { memcpy(p, v, 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrQuat(u8* p, const float q[4]) {
    __try { memcpy(p, q, 16); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeGroupAction(u8* info) {
    __try { GroupAction(Ptr(kAreaSetGlobal), nullptr, info); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSpawnGroup(void* ctrl, unsigned g, char* res) {
    Lp2LockSnap lp2snap85;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { *res = SpawnGroup(ctrl, nullptr, g, 0, 0, 0); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap85, "mission.cpp:85")) { return false; }
}
bool SafeLife(u8* u, float* out) {
    __try { *out = GetLife(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetLife(u8* u, float v) {
    __try { SetLife(u, nullptr, v); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeWriteInt(u8* p, int v) {
    __try { *(int*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeOrWord(u8* p, unsigned clearMask) {  // p &= ~clearMask
    __try { *(unsigned*)p &= ~clearMask; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)

// ---------------------------------------------------------------- data
struct FlagRef { int ctrl = 0, kind = 0, no = 0; };
struct Zone {
    char src = 'h';          // 'h' AreaHit (stage), 's' AreaSet (mission pack)
    int index = 0, shape = 1, check = 0, success = 0;
    float posY = 0, height = 0, radius = 0, pts[4][3] = {}, centre[3] = {};
    bool hasF1 = false, hasF2 = false, hasOp = false;
    FlagRef f1, f2, op;
    int msgKind = -1, msgNo = -1;
    bool hasJump = false; std::string jumpStage; int jumpCode = 0; float jumpPos[3] = {}, jumpAngle = 0; bool jumpSet = true;
    bool hasCont = false; float contPos[3] = {}, contAngle = 0;
    int preload = -1, eventNo = -1, puppet = -1, filter[2] = {0, 0};
    std::vector<int> groups; int objCtrl = 0;
    // runtime
    bool inside = false, passed = false, fired = false, warnedButton = false;
    int fires = 0;
    std::string Name() const { char b[16]; _snprintf_s(b, _TRUNCATE, "%c%d", src, index); return b; }
};
struct Page { std::string text; float seconds = 6.f; };
struct Msg { int speaker = -1; std::vector<Page> pages; };
struct Boss {
    std::string cls; DWORD id = 0; int group = 0; float pos[3] = {}, standAt[3] = {}; bool hasStandAt = false;
    bool seenAlive = false, down = false; double goneSince = 0; int alive = 0;
    u8* standIn = nullptr; std::string standInCls;   // broken boss classes: an LP2 unit stands in (see Spawn)
};
struct Radio { int done = 0, req = 0, msg = 0; float delay = 0; int sets = -1; bool always = false; };   // Stage2 2026-11-07: sets / always (mission 9)
struct StageData {
    std::string name, missionName, nextStage, nextMission;
    int code = 0, mission = -1;
    bool lastOfMission = false, firstOfMission = false, hasStart = false;
    float start[3] = {};
    std::vector<Zone> hit, set;
    std::vector<Boss> bosses;
    std::map<std::string, Msg> msgs;
    std::vector<Radio> radio;
    std::map<int, std::pair<int, int>> deferred;  // message -> (request bit, done bit)
    std::multimap<int, std::pair<int, int>> deferredAlso;   // Stage2 2026-11-07: further requests of one message (Mission 2: 99 -> 2 and 4)
    std::set<int> suppressed;                              // Stage2 2026-11-07: deferMessage returns 0, nothing requested (mission 10)
    std::vector<std::string> todo;
};
struct Flags {
    unsigned global[8] = {}, mission[16] = {};
    std::map<int, unsigned> other;   // KIND 0x18.. (system, status, stop, data box): ours only, nothing reads them yet
};
struct Checkpoint { bool valid = false; std::string stage, from; float pos[3] = {}, angle = 0; Flags flags;
                    std::set<int> woken; };   // Flow4 2026-11-26: ObjSet groups awake at the checkpoint (LP1's enemy-set words)
struct Subtitle { std::string text; int speaker = -1; float seconds = 0; std::string key; };

std::recursive_mutex g_lock;   // recursive: stage hooks (Lp1StageHook) call the API from inside Lp1MissionFrame
bool g_on, g_inited;
bool g_autoRespawnTp = true;     // [LP1Test] MissionRespawnAtCheckpoint
float g_respawnDelay = 0.15f;    // [LP1Test] MissionRespawnDelayMs (lead 2026-11-02): LP2 respawn -> checkpoint move
std::string g_brokenBosses = ",,";  // [LP1Test] MissionBrokenBosses: boss classes replaced by a stand-in.
    // Hive 2026-11-02: default empty = the real uAk40 (its rock-rain crash is fixed in lp1_boss.cpp; tested in LP2m:
    // wake, fight, death, clear, 3+ min, next stage). MissionBrokenBosses=uAk40 brings the stand-in back.
std::string g_standIn = "uAk09";
// Battle Gauge (LP2's shared team respawn pool, "B-GAUGE"): a host rule, [Rules] BattleGauge=0/1 (lobby UI later).
// LP1 stages default to 0 = LP1 style: deaths cost nothing and never fail the mission (we hold the gauge); 1 = LP2's.
// The gauge is sInfoManager (g 0x01852238) +0x1080 = cInfoGame (mGame, +0x3E0) +0xCA0, int; at <= 0
// aAreaEpisodeBase::vfunc_12 (0x0087DD9C) calls sGameManager 0x007F3060(1) = mission failed (Forge, 2026-11-02).
constexpr DWORD kInfoManager = 0x01852238;
constexpr int kBattleGauge = 0x1080;
bool g_gaugeOn = false;
int g_gaugeHold = 0;            // value held while the gauge is off (0 = take it at the next stage load)
int g_gaugeHolds;               // how many times we put it back (status)
int g_gaugeStart;               // gauge when the mission started: a checkpoint restart refills an empty gauge to it         // [LP1Test] MissionBossStandIn: the LP2 unit that stands in for them
StageData g_st;                  // the loaded stage's mission data
bool g_loaded;                   // g_st is the stage now playing
std::string g_stageName;         // stage the tables say is loaded
unsigned g_loadExits = ~0u;
double g_loadedAt;
int g_loadKind;                  // Loadout1 2026-12-08: how the stage loaded (Lp1MissionLoadKind, mission.h)
int g_missionNo = -1;
Flags g_flags;
std::set<int> g_spawned, g_deleted, g_rearm;
// Flow4 2026-11-26 (m01-FL21, game\LP1r lp1_h31_retry.json): LP1's continue restores the enemy-set words of its
// checkpoint snapshot (cInfoGame::loadContinue 0x009A3940) but makes only the stage's base set: a group woken BEFORE the
// checkpoint keeps its bit, so its spawn zone never wakes it again and its units stay gone (s223 Retry at h31: groups
// 50 / 60 / 90 / 41 gone, 0x00402008 / 0x20 still set). Those groups are 'spent' here: Spawn() refuses them.
std::set<int> g_spent;
bool g_spentOn = true;   // [LP1Test] ContinueSpentGroups (0 = every group can wake again after a continue)
// Flow5 2026-11-29: except the groups LP1's re-arm table (0x0065B050, lp1_rearm.cpp) clears again for a continue within
// 5 m of its point (s111 h2: boss group 6; s105 h7: 11, 16; s123 h0: 20; s124 h5: 1, 40; later missions too).
bool g_rearmOn = true;   // [LP1Test] ContinueRearm (0 = no exceptions: every group awake at the checkpoint stays spent)
std::set<int> g_rearmedAtContinue;   // re-armed at the last continue (door mission status groups_rearmed)
Checkpoint g_cp;
struct Jump { bool active = false; std::string stage; float pos[3] = {}, angle = 0; bool hasPos = false; double at = 0; std::string why;
              bool keep = false; std::vector<std::array<float, 3>> nearAt; } g_jump;   // Mods1: you stay where you are; partners that were near
double g_teleportAt;             // pending teleport (after a load / respawn) to g_tpPos
double g_settleAt;               // check that the teleport held (LP2's respawn drop keeps its fall speed)
int g_settleTries;
float g_tpPos[3], g_tpAngle;
bool g_keepPos = true;     // [LP1Test] StageJumpKeepPos
bool g_startNet = true;    // [LP1Test] StageStartNet
bool g_tpKeep;                   // Mods1: this teleport is a stage change that keeps your place
bool g_tpLoad;                   // Mods1: this teleport follows a stage load (change, Retry, restart): far partners come along
bool g_tpHasAngle;
bool g_dead;
bool t_hostZone;   // CoopSync 2026-12-23: a co-op guest runs one of the host's zones / takes its groups (game thread only)
int g_deaths, g_respawns;
std::deque<Subtitle> g_subs;
Subtitle g_cur;
double g_curUntil;
struct { int msg = 0, done = 0; float timer = 0; } g_radioPend;
bool g_cleared, g_panel;
bool g_profileClear;             // Forge9m 2026-12-22: the clear went to Construct's end callback (no report, no panel)
std::string g_panelText;
double g_clearedAt;
std::string g_lastEvent;         // last thing that happened (for the panel / status)
std::deque<std::string> g_events;
// Doors 2026-11-25 (parity s223-FL18): every line, numbered, for the door's lp1_log events (Lp1MissionEventsSince).
// The door polled the last 30 lines every 0.25 s and lost lines when more than 30 came in one poll (a stage load
// logs ~40): s223's "zone h30 fired" 0.5 s after the load was never seen by Parity's tours.
std::deque<std::string> g_eventsAll;
unsigned g_eventCount;
double g_lastFrame;
bool g_prefixUsed;               // the mission AreaSet table is in front for the stage now loaded
std::string g_prefixStage;
std::vector<const Lp1StageHook*> g_hooks;   // lead 2026-11-02: per-stage hooks (mission.h "extension API")
template <class F> void EachHook(const std::string& stage, F f) {
    for (auto* h : g_hooks) if (!h->stage || stage == h->stage) f(h);
}

void Event(const char* fmt, ...) {  // under g_lock: log + keep the last 30 for the panel / door
    char b[512];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    Log("lp1 mission: %s", b);
    g_lastEvent = b;
    g_events.push_back(b);
    while (g_events.size() > 30) g_events.pop_front();
    g_eventsAll.push_back(b);
    g_eventCount++;
    while (g_eventsAll.size() > 400) g_eventsAll.pop_front();
}

std::wstring Wide(const std::string& s) {
    wchar_t w[1024];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 1024);
    return w;
}

// "lpc\redirect_env_full_s104.txt;lpc\redirect_sound_s104.txt" -> "s104" (first "_sNNN" in the table names)
std::string StageFromTables(const std::string& t) {
    for (size_t i = 0; i + 4 < t.size(); i++)
        if (t[i] == '_' && (t[i + 1] == 's' || t[i + 1] == 'S') && isxdigit((u8)t[i + 2]) && isxdigit((u8)t[i + 3]) &&
            isxdigit((u8)t[i + 4]) && (i + 5 >= t.size() || !isalnum((u8)t[i + 5])))
            return "s" + std::string(1, (char)tolower(t[i + 2])) + (char)tolower(t[i + 3]) + (char)tolower(t[i + 4]);
    return "";
}

void InitOnce() {
    if (g_inited) return;
    g_inited = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Mission", 1, ini.c_str()) != 0;
    g_keepPos = GetPrivateProfileIntW(L"LP1Test", L"StageJumpKeepPos", 1, ini.c_str()) != 0;
    g_startNet = GetPrivateProfileIntW(L"LP1Test", L"StageStartNet", 1, ini.c_str()) != 0;
    g_autoRespawnTp = GetPrivateProfileIntW(L"LP1Test", L"MissionRespawnAtCheckpoint", 1, ini.c_str()) != 0;
    g_spentOn = GetPrivateProfileIntW(L"LP1Test", L"ContinueSpentGroups", 1, ini.c_str()) != 0;   // Flow4 2026-11-26
    g_respawnDelay = GetPrivateProfileIntW(L"LP1Test", L"MissionRespawnDelayMs", 150, ini.c_str()) / 1000.f;
    wchar_t w[256] = {};
    GetPrivateProfileStringW(L"LP1Test", L"MissionBrokenBosses", L"", w, 256, ini.c_str());   // Hive 2026-11-02: was L"uAk40"
    char a[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, 256, nullptr, nullptr);
    g_brokenBosses = ",";
    for (char* c = a; *c; c++) if (*c != ' ') g_brokenBosses += (char)tolower((u8)*c);
    g_brokenBosses += ",";
    GetPrivateProfileStringW(L"LP1Test", L"MissionBossStandIn", L"uAk09", w, 256, ini.c_str());
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, 256, nullptr, nullptr);
    g_standIn = a;
    g_gaugeOn = GetPrivateProfileIntW(L"Rules", L"BattleGauge", 0, ini.c_str()) != 0;
}

// ---------------------------------------------------------------- JSON -> data
void Vec3(const Json* j, float out[3]) {
    for (int i = 0; i < 3; i++) out[i] = (j && j->type == Json::Arr && (int)j->a.size() > i) ? (float)j->a[i].n : 0.f;
}
FlagRef FlagOf(const Json* j) {
    FlagRef f;
    if (j) { f.ctrl = (int)j->num("ctrl"); f.kind = (int)j->num("kind"); f.no = (int)j->num("no"); }
    return f;
}
Zone ZoneOf(const Json& z) {
    Zone o;
    o.src = z.str("src") == "set" ? 's' : 'h';
    o.index = (int)z.num("index");
    o.shape = (int)z.num("shape", 1);
    o.check = (int)z.num("check");
    o.success = (int)z.num("success");
    o.posY = (float)z.num("posY");
    o.height = (float)z.num("height");
    o.radius = (float)z.num("radius");
    if (const Json* p = z.get("pts"))
        for (int i = 0; i < 4 && i < (int)p->a.size(); i++) Vec3(&p->a[i], o.pts[i]);
    Vec3(z.get("centre"), o.centre);
    if (const Json* f = z.get("flag1")) { o.hasF1 = true; o.f1 = FlagOf(f); }
    if (const Json* f = z.get("flag2")) { o.hasF2 = true; o.f2 = FlagOf(f); }
    if (const Json* f = z.get("flagop")) { o.hasOp = true; o.op = FlagOf(f); }
    if (const Json* m = z.get("msg")) { o.msgKind = (int)m->num("kind"); o.msgNo = (int)m->num("no"); }
    if (const Json* j = z.get("jump")) {
        o.hasJump = true; o.jumpStage = j->str("stage"); o.jumpCode = (int)j->num("code");
        Vec3(j->get("pos"), o.jumpPos); o.jumpAngle = (float)j->num("angle");
        if (j->get("set")) o.jumpSet = j->num("set") != 0;
    }
    if (const Json* c = z.get("cont")) { o.hasCont = true; Vec3(c->get("pos"), o.contPos); o.contAngle = (float)c->num("angle"); }
    if (const Json* p = z.get("preload")) o.preload = (int)p->num("code");
    if (const Json* e = z.get("event")) o.eventNo = (int)e->num("no");
    if (const Json* p = z.get("puppet")) o.puppet = (int)p->n;
    if (const Json* f = z.get("filter")) for (int i = 0; i < 2 && i < (int)f->a.size(); i++) o.filter[i] = (int)f->a[i].n;
    if (const Json* s = z.get("objset")) {
        if (const Json* g = s->get("groups")) for (auto& v : g->a) o.groups.push_back((int)v.n);
        o.objCtrl = (int)s->num("ctrl");
    }
    return o;
}

bool LoadStage(const std::string& stage, StageData* out, std::string* why) {
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\" + Wide(stage) + L"\\mission.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { *why = "no lpc\\" + stage + "\\mission.json (run work\\lp1-port\\lp1_mission.py " + stage + ")"; return false; }
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { *why = stage + "\\mission.json: bad JSON"; return false; }
    StageData s;
    s.name = stage;
    s.code = (int)j.num("code");
    s.mission = (int)j.num("mission", -1);
    s.missionName = j.str("mission_name");
    s.lastOfMission = j.flag("last_stage_of_mission");
    s.firstOfMission = j.flag("first_stage_of_mission");
    if (const Json* st = j.get("start"); st && st->type == Json::Arr) { s.hasStart = true; Vec3(st, s.start); }
    if (const Json* nx = j.get("next"); nx && nx->type == Json::Obj) { s.nextStage = nx->str("stage"); s.nextMission = nx->str("mission"); }
    if (const Json* h = j.get("hit")) for (auto& z : h->a) s.hit.push_back(ZoneOf(z));
    if (const Json* h = j.get("set")) for (auto& z : h->a) s.set.push_back(ZoneOf(z));
    if (const Json* b = j.get("bosses"))
        for (auto& r : b->a) { Boss x; x.cls = r.str("cls"); x.id = strtoul(r.str("id").c_str(), nullptr, 16); x.group = (int)r.num("group"); Vec3(r.get("pos"), x.pos);
            if (const Json* a = r.get("stand_in_at"); a && a->type == Json::Arr) { x.hasStandAt = true; Vec3(a, x.standAt); }
            s.bosses.push_back(x); }
    if (const Json* m = j.get("messages"))
        for (auto& kv : m->o) {
            if (kv.second.type != Json::Obj) continue;
            Msg msg;
            msg.speaker = (int)kv.second.num("speaker", -1);
            if (const Json* p = kv.second.get("pages"))
                for (auto& pg : p->a) { Page x; x.text = pg.str("text"); x.seconds = (float)pg.num("seconds", 6); msg.pages.push_back(x); }
            s.msgs[kv.first] = msg;
        }
    if (const Json* r = j.get("radio"))
        for (auto& e : r->a) { Radio x; x.done = (int)e.num("done"); x.req = (int)e.num("req"); x.msg = (int)e.num("msg"); x.delay = (float)e.num("delay");
            x.sets = (int)e.num("sets", -1); x.always = e.num("always", 0) != 0;   // Stage2 2026-11-07
            s.radio.push_back(x); }
    if (const Json* d = j.get("deferred"))
        for (auto& kv : d->o) { s.deferred[atoi(kv.first.c_str())] = {(int)kv.second.num("req"), (int)kv.second.num("done")};
            if (const Json* al = kv.second.get("also"); al && al->type == Json::Arr)   // Stage2 2026-11-07
                for (auto& pr : al->a) if (pr.type == Json::Arr && pr.a.size() == 2) s.deferredAlso.insert({atoi(kv.first.c_str()), {(int)pr.a[0].n, (int)pr.a[1].n}}); }
    if (const Json* su = j.get("suppressed"); su && su->type == Json::Arr) for (auto& e : su->a) s.suppressed.insert((int)e.n);   // Stage2 2026-11-07
    if (const Json* t = j.get("todo")) for (auto& e : t->a) s.todo.push_back(e.s);
    *out = s;
    return true;
}

// ---------------------------------------------------------------- flags
unsigned* Word(int kind) {
    if (kind >= 0 && kind < 8) return &g_flags.global[kind];
    if (kind >= 8 && kind < 24) return &g_flags.mission[kind - 8];   // 16..23 = mission [8..15] (radio bits etc.)
    return &g_flags.other[kind];
}
unsigned Bit(int no) { return 0x80000000u >> (no & 31); }
bool Test(const FlagRef& f) { return (*Word(f.kind) & Bit(f.no)) != 0; }
void FlagOp(const FlagRef& f, const char* who) {
    unsigned* w = Word(f.kind);
    unsigned old = *w;
    if (f.ctrl == 0) *w &= ~Bit(f.no);
    else if (f.ctrl == 1) *w |= Bit(f.no);
    else *w ^= Bit(f.no);
    Event("%s: flag kind %d no %d %s (word 0x%08X -> 0x%08X)", who, f.kind, f.no, f.ctrl == 0 ? "clear" : f.ctrl == 1 ? "set" : "toggle", old, *w);
}
// mission [7] bit 0x1 = KIND 15 NO 31
bool ClearBit() { return (g_flags.mission[7] & 1u) != 0; }

// ---------------------------------------------------------------- player
u8* Me() {
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* m = nullptr;
    if (cam) Rd(cam + 0x200, &m);
    return m;
}
bool MePos(u8* me, float p[3]) {
    return me && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2]);
}
int MeCategory(u8* me) { u8 c = 0; Rd(me + 0x1F, &c); return c; }

bool Teleport(const float pos[3], bool hasAngle, float angleDeg) {
    u8* me = Me();
    if (!me) return false;
    if (!WrVec(me + 0x30, pos)) return false;
    DevTeleported(pos);
    if (hasAngle && MeCategory(me) == 1) {   // facing: yaw-only quaternion (uCoord +0x40), same form spawn.cpp reads
        float a = angleDeg * 3.14159265f / 180.f;
        float q[4] = {0.f, sinf(a * 0.5f), 0.f, cosf(a * 0.5f)};
        WrQuat(me + 0x40, q);
    }
    return true;
}

// ---- Mods1 2026-12-24: stage changes that leave you where you are, and the net under every arrival
int g_netSaves;            // arrivals the net moved (door mission status)
float g_floorNow = -1.f;   // cm from your feet to the floor below (-1 = none within 40 m; door mission status)
double g_floorAt;
int g_camBehind;           // frames until the camera goes behind you again
constexpr float kNetDepth = 4000.f, kNear = 1500.f;

bool FloorRay(const float p[3], float depth, float* y) {   // sHavok::castRayHit, as construct.cpp's RayHit
    float from[3] = {p[0], p[1] + 100.f, p[2]}, to[3] = {p[0], p[1] - depth, p[2]}, out[4] = {};
    u8* hv = Ptr(0x01852190);
    if (!hv) return false;
    Lp2LockSnap snap;
    __try {
        if (!((char(__fastcall*)(void*, void*, float*, const float*, const float*))0x00808F90)(hv, nullptr, out, from, to)) return false;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "mission.cpp:FloorRay")) { return false; }
    *y = out[1];
    return true;
}
bool ZeroPos(const float p[3]) { return fabsf(p[0]) < 1.f && fabsf(p[1]) < 1.f && fabsf(p[2]) < 1.f; }
float Dist(const float a[3], const float b[3]) { return sqrtf((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2])); }

bool LookYaw(float* deg) {   // where the gameplay camera looks, in a unit's yaw (0 = +z)
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* uc = nullptr;
    float a[3], t[3];
    if (!cam || !Rd(cam + 0x50, &uc) || !uc) return false;
    for (int i = 0; i < 3; i++) if (!Rd(uc + 0x40 + 4 * i, &a[i]) || !Rd(uc + 0x60 + 4 * i, &t[i])) return false;
    if (fabsf(t[0] - a[0]) + fabsf(t[2] - a[2]) < 1.f) return false;
    *deg = atan2f(t[0] - a[0], t[2] - a[2]) * 180.f / 3.14159265f;
    return true;
}
bool OnlineNow() {
    u8* net = Ptr(0x01852144);
    DWORD f = 0;
    return net && Rd(net + 0x20, &f) && (f & 2);
}
std::vector<u8*> Partners() {   // AI partners (offline only: online the others may be people)
    std::vector<u8*> v;
    if (OnlineNow()) return v;
    u8* me = Me();
    for (auto& h : SpawnHumans()) {
        DWORD f = 0;
        if (h.line == 13 && h.unit != me && Rd((u8*)h.unit + 4, &f) && (f & 0x400)) v.push_back((u8*)h.unit);   // 0x400: not frozen (party off)
    }
    return v;
}
// g_jump's place = where you stand and look now
void JumpKeepPlace() {
    u8* me = Me();
    float at[3], q[3], yaw, qy = 0, qw = 1;
    if (!MePos(me, at)) return;   // no character: the stored position; the net catches a bad one
    if (!LookYaw(&yaw)) { Rd(me + 0x44, &qy); Rd(me + 0x4C, &qw); yaw = 2.f * atan2f(qy, qw) * 180.f / 3.14159265f; }
    memcpy(g_jump.pos, at, 12);
    g_jump.angle = yaw;
    g_jump.keep = true;
    for (u8* u : Partners()) if (MePos(u, q) && Dist(q, at) <= kNear) g_jump.nearAt.push_back({q[0], q[1], q[2]});
}
// A free place next to at: behind first, then the sides; on the floor there. n = which one (0, 1, 2 ...)
void PlaceBeside(const float at[3], float yawDeg, int n, float out[3]) {
    for (int k = 0; k < 8; k++) {
        float a = (yawDeg + 180.f + ((k + n) % 2 ? 45.f : -45.f) * (float)((k + n + 1) / 2)) * 3.14159265f / 180.f, y;
        float t[3] = {at[0] + sinf(a) * 200.f, at[1] + 50.f, at[2] + cosf(a) * 200.f};
        if (FloorRay(t, 300.f, &y) && fabsf(y - at[1]) < 150.f) { out[0] = t[0]; out[1] = y + 10.f; out[2] = t[2]; return; }
    }
    memcpy(out, at, 12);
    out[1] += 10.f;
}
std::vector<std::array<float, 3>> g_partnerAt;   // where the partners that were near you stood before the stage change
void GatherPartnersTo(const float at[3], float yaw) {
    int n = 0;
    size_t i = 0;
    for (u8* u : Partners()) {
        float q[3], to[3], y;
        if (!MePos(u, q)) continue;
        if (Dist(q, at) <= kNear) { i++; continue; }
        bool own = i < g_partnerAt.size() && FloorRay(g_partnerAt[i].data(), 300.f, &y);
        if (own) memcpy(to, g_partnerAt[i].data(), 12); else PlaceBeside(at, yaw, n++, to);
        i++;
        WrVec(u + 0x30, to);
        Event("partner %.0f m away: put %s at %.0f %.0f %.0f", Dist(q, at) / 100.f, own ? "where it stood" : "next to you", to[0], to[1], to[2]);
    }
}
// The net: an arrival at 0 0 0 or with no floor below goes to the nearest checkpoint (or the start) of the stage that
// has one. A place with no floor stays when the stage has nothing better (s622's fight is in the air).
void ArrivalNet(float pos[3], float* angle) {
    float y;
    const bool zero = ZeroPos(pos);
    if (!g_startNet || (!zero && FloorRay(pos, kNetDepth, &y))) return;
    struct C { const float* p; float a; std::string n; };
    std::vector<C> c;
    if (g_st.hasStart) c.push_back({g_st.start, 0.f, "stage start"});
    for (auto& z : g_st.hit) if (z.hasCont) c.push_back({z.contPos, z.contAngle, z.Name()});
    const C* best = nullptr;
    float bd = 1e30f;
    for (auto& k : c) {
        if (ZeroPos(k.p) || !FloorRay(k.p, kNetDepth, &y)) continue;
        float d = zero ? (float)(&k - c.data()) : Dist(k.p, pos);
        if (d < bd) { bd = d; best = &k; }
    }
    if (!best && zero) for (auto& k : c) if (!ZeroPos(k.p)) { best = &k; break; }
    if (!best) { Event("arrival at %.0f %.0f %.0f: %s, and no better place in %s", pos[0], pos[1], pos[2], zero ? "the world's origin" : "no floor below", g_st.name.c_str()); return; }
    Event("NET: arrival at %.0f %.0f %.0f %s: you go to %s at %.0f %.0f %.0f instead", pos[0], pos[1], pos[2],
          zero ? "is the world's origin" : "has no floor below", best->n.c_str(), best->p[0], best->p[1], best->p[2]);
    const bool cp = g_cp.valid && g_cp.stage == g_st.name && Dist(g_cp.pos, pos) < 1.f;
    memcpy(pos, best->p, 12);
    *angle = best->a;
    if (cp) { memcpy(g_cp.pos, pos, 12); g_cp.angle = *angle; }   // Retry comes back here too
    g_netSaves++;
}

// ---------------------------------------------------------------- units (sPlanetUnit move lines)
template <class F> void EachUnit(F f) {
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            f(u, line);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
bool Alive(u8* u) { DWORD fl = 0; return Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }
int UnitGroup(u8* u) {  // createFromRecord: group -> unit +0xCD1 (byte); uCharacter mEnemySetFlagNo +0x1160 (u16)
    u8 g = 0xFF;
    Rd(u + 0xCD1, &g);
    return g;
}

// ---------------------------------------------------------------- LP2 group wake / delete
bool LpSetBit(int off, int g) {
    u8* pm = Ptr(kPlanetMain);
    unsigned w = 0;
    return pm && Rd(pm + off + (g >> 5) * 4, &w) && (w & Bit(g)) != 0;
}
bool GroupAct(int g, int ctrl, std::string* why) {
    if (g < 0 || g > 127) { *why = "group out of 0..127"; return false; }
    if (!Ptr(kPlanetMain)) { *why = "no sPlanetMain"; return false; }
    __declspec(align(16)) u8 info[0x100] = {};
    *(unsigned short*)(info + 0xD4) = (unsigned short)g;
    *(short*)(info + 0xD6) = -1;
    *(short*)(info + 0xD8) = -1;
    *(short*)(info + 0xDA) = -1;
    *(short*)(info + 0xDC) = (short)(ctrl ? 1 : 0);
    if (!SafeGroupAction(info)) { *why = "LP2's group action 0x007D8F50 faulted (caught)"; return false; }
    return true;
}
int RecreateGroup(int g) {  // CTRL 2 re-arm: the deleted units are gone, so create the group's records again
    u8* gm = Ptr(kGameManager);
    if (!gm) return 0;
    unsigned oldGroup = 0;
    Rd(gm + 0x2B0, &oldGroup);
    int n = 0;
    for (int i = 0; i < 8; i++) {
        void* ctrl = nullptr;
        Rd(gm + 0x68 + i * 4, &ctrl);
        char r = 0;
        if (ctrl && SafeSpawnGroup(ctrl, (unsigned)g, &r) && r) n++;
    }
    __try { *(unsigned*)(gm + 0x2B0) = oldGroup; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
void ClearLpBits(int g) {
    u8* pm = Ptr(kPlanetMain);
    if (!pm) return;
    SafeOrWord(pm + kEnemySetFlag + (g >> 5) * 4, Bit(g));
    SafeOrWord(pm + kEnemyDeleteFlag + (g >> 5) * 4, Bit(g));
}

bool HardKill(u8* u) {  // vtable slot 12 = kill (state 3; its line deletes it), as dev\spawn.cpp SpawnKillNow
    Lp2LockSnap lp2snap453;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((void(__fastcall*)(u8*, void*))(*(void***)u)[12])(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap453, "mission.cpp:453")) { return false; }
}
bool Broken(const std::string& cls) {
    std::string k = "," + cls + ",";
    for (auto& c : k) c = (char)tolower((u8)c);
    return g_brokenBosses.find(k) != std::string::npos;
}

// floorY: the waking zone's floor (mPosY), where a stand-in is put down (LP1's s111 boss hangs 17 m above it)
void Spawn(int g, const char* who, float floorY = NAN) {
    if (g_spawned.count(g)) return;
    if (g_spent.count(g)) {   // Flow4 2026-11-26: woken before the checkpoint of this continue (LP1: bit kept, no units)
        Event("%s: group %d was awake at the checkpoint: not made again after the continue (LP1)", who, g);
        return;
    }
    std::string why;
    if (g_rearm.count(g)) {
        ClearLpBits(g);
        int n = RecreateGroup(g);
        g_rearm.erase(g);
        g_deleted.erase(g);
        Event("%s: group %d re-armed: created again by %d ObjSet control(s)", who, g, n);
    }
    // Bosses whose LP2 class crashes when woken (uAk40: never placed by LP2 itself; its Havok part update calls through
    // a non-body pointer ~1 s after the wake, EIP 0 from sHavok::setBodyLinearVelocity 0x00808670 (was named setBodyPosition); Forge 2026-11-02):
    // remove the sleeping unit first, wake the rest of the group, and put an LP2 unit in its place as the boss.
    std::vector<Boss*> standIns;
    for (auto& b : g_st.bosses) {
        if (b.group != g || !Broken(b.cls) || b.down) continue;
        int n = 0;
        std::vector<u8*> v;
        EachUnit([&](u8* u, int) { DWORD t = 0; if (Rd(u + 0x1C, &t) && (t & 0xFFFFFF00) == b.id && UnitGroup(u) == g && Alive(u)) v.push_back(u); });
        for (u8* u : v) if (HardKill(u)) n++;
        Event("%s: boss %s is on the broken list ([LP1Test] MissionBrokenBosses): %d sleeping unit(s) removed before the wake", who, b.cls.c_str(), n);
        standIns.push_back(&b);
    }
    bool already = LpSetBit(kEnemySetFlag, g);
    if (!GroupAct(g, 0, &why)) { Event("%s: group %d wake FAILED: %s", who, g, why.c_str()); return; }
    g_spawned.insert(g);
    Event("%s: group %d %s", who, g, already ? "already awake in LP2 (bit set)" : "woken (LP2 group wake 0x007E1210)");
    if (t_hostZone && !standIns.empty()) {   // CoopSync: the host's stand-in boss comes across as LP2 unit: no second one
        Event("%s: stand-in boss: the host's (co-op guest)", who);
        standIns.clear();
    }
    for (Boss* b : standIns) {
        void *unit = nullptr, *ctrl = nullptr;
        std::string what;
        // where: the waking zone's floor point from the converter (stand_in_at), else the boss's spot at the zone floor
        float at[3] = {b->pos[0], std::isnan(floorY) ? b->pos[1] : floorY + 100.f, b->pos[2]};
        if (b->hasStandAt) { memcpy(at, b->standAt, 12); at[1] += 40.f; }
        if (SpawnUnitNow(g_standIn.c_str(), at[0], at[1], at[2], 180.f, 0, &why, &unit, &ctrl, &what)) {
            b->standIn = (u8*)unit;
            b->standInCls = g_standIn;
            Event("%s: stand-in boss for %s: %s", who, b->cls.c_str(), what.c_str());
        } else {
            Event("%s: stand-in boss for %s FAILED (%s): finish with door 'mission clear'", who, b->cls.c_str(), why.c_str());
        }
    }
}
// Match 2026-11-07: a woken unit leaves the LP1 way (see Despawn): no death mark, LP2's own delete request
// Regress1 2026-12-08 (s111-FL03): LP2's flagGroupUnitsDeleted also marks each unit's id (+0x115E, < 0x100) in
// sGameManager's (0x018520C0) dead-id bitset +0x5D00 (FUN_007E0F90, time +0x54F8; test FUN_007E1000). Every enemy controller update
// (uCtrlEnemy::vfunc_16 0x008F8880, worker threads) then kills a unit whose id is marked and whose mStatus (+0xCC0)
// lacks bit 1: FUN_00916C20 sets life 0 (mUCharFlag2 +0xD84 bit 20) and applies a cHitUniqueID hit. So our quiet
// units died a few frames after the delete anyway: life 0, lp1_unitsfx's Akrid dying / dead SEs (60 at s111's kill
// zone s2), the stats' "enemy died". LP1 (requestGroupDelete) marks nothing: the mark is taken back for the units
// that leave quietly. [LP1Test] SilentDeleteIdMark=1 (0 = leave LP2's mark).
static int g_quietIdMark = -1;
static long g_quietIdsCleared;
static void QuietIdUnmark(u8* u) {
    u8* pm = Ptr(kGameManager);   // FUN_007E0F90's this (uCtrlEnemy::vfunc_16 0x008F8938)
    unsigned short id = 0;
    if (!pm || !Rd(u + 0x115E, &id) || id == 0 || id >= 0x100) return;
    __try {
        const bool locked = *(char*)(pm + 0x1C) != 0 || *(char*)0x018DE3A5 != 0;   // as FUN_007E0F90
        if (locked) EnterCriticalSection((LPCRITICAL_SECTION)(pm + 4));
        u8* b = pm + 0x5D00 + (id >> 3);
        const u8 bit = (u8)(1u << (id & 7));
        if (*b & bit) { *b = (u8)(*b & ~bit); g_quietIdsCleared++; }
        if (locked) LeaveCriticalSection((LPCRITICAL_SECTION)(pm + 4));
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static bool QuietIdMarkOn() {   // no __try here: the ini path is a std::wstring
    if (g_quietIdMark < 0) g_quietIdMark = GetPrivateProfileIntW(L"LP1Test", L"SilentDeleteIdMark", 1, (g_gameDir + L"\\LPC.ini").c_str());
    return g_quietIdMark > 0;
}
static bool QuietDelete(u8* u) {
    if (QuietIdMarkOn()) QuietIdUnmark(u);
    __try {
        *(unsigned*)(u + 0xCC4) &= ~0x800u;   // LP2's "deleted by its group" death mark (flagGroupUnitsDeleted)
        *(u8*)(u + 0x1939) = 0;               // uCharacterBase mDeleteUnitRno
        *(u8*)(u + 0x1938) = 1;               // uCharacterBase mIsDeleteUnitReq
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Despawn(int g, int ctrl, const char* who) {
    std::string why;
    bool already = LpSetBit(kEnemyDeleteFlag, g);
    // Match 2026-11-07: LP1's AreaSet CTRL 1 / 2 (sAreaSet::actObjSet 0x0065B980 -> requestGroupDelete 0x0065B800)
    // only raises each unit's delete request (+0x1248 = 1, +0x1249 = 0): the group vanishes, no deaths (Mirror's s111
    // kill zone s2: 68 Akrid, 0 deaths). LP2's deleteGroup (0x007D8EA0 -> flagGroupUnitsDeleted 0x007D89E0) sets 0x800
    // at +0xCC4 instead = they die on the spot. LP2 has LP1's request too: uCharacterBase mIsDeleteUnitReq +0x1938 /
    // mDeleteUnitRno +0x1939, run by the unit's own act update (vfunc_44 0x009BE930, act 1): removed at once when
    // culled, else a 1 s fade (0x009BBBD0), then slot 12 from inside its update.
    // Match 2026-11-07 evening, crash fix (Stage2's LP2w crash, EIP 0 in cAISvBlackBoard::vfunc_06 0x00585950): the first version
    // killed the units with slot 12 from our safe point at the start of the area update; their line freed them in
    // the same frame, before sPlanetAI's blackboard dropped its entries for them -> a vtable call through freed
    // memory. Now LP2's own deleteGroup runs (all its bookkeeping), and for the group's woken humans / VS / Akrid
    // (act 1) the death mark 0x800 is taken back at once and the delete request set instead, so each unit removes
    // itself inside its own update, LP2's normal way. Dormant / other-act units keep LP2's handling.
    // [LP1Test] SilentGroupDelete=1 (0 = LP2's deaths).
    static int silent = -1;
    if (silent < 0) silent = GetPrivateProfileIntW(L"LP1Test", L"SilentGroupDelete", 1, (g_gameDir + L"\\LPC.ini").c_str());
    std::vector<u8*> quiet;
    if (!already && silent > 0) {
        u8* me = Me();
        EachUnit([&](u8* u, int line) {
            if (u == me || line == 13 || UnitGroup(u) != g || !Alive(u)) return;
            u8 cat = 0, act = 0;
            Rd(u + 0x1F, &cat);
            Rd(u + 0x18, &act);
            if (cat >= 1 && cat <= 3 && act == 1) quiet.push_back(u);
        });
    }
    if (!already && !GroupAct(g, 1, &why)) { Event("%s: group %d delete FAILED: %s", who, g, why.c_str()); return; }
    if (!already) Event("%s: group %d deleted (LP2 0x007D8EA0)%s", who, g, ctrl == 2 ? ", re-armed" : "");
    if (!quiet.empty()) {
        int n = 0;
        const long ids0 = g_quietIdsCleared;
        for (u8* u : quiet) if (QuietDelete(u)) n++;
        Event("%s: group %d: %d unit(s) leave silently (LP1's delete request, LP2 mIsDeleteUnitReq; no deaths; %ld id mark(s) taken back)",
              who, g, n, g_quietIdsCleared - ids0);
    }
    g_deleted.insert(g);
    if (ctrl == 2) { g_spawned.erase(g); g_rearm.insert(g); }
}

// ---------------------------------------------------------------- messages
}  // namespace
// Sound 2026-11-24 (m01-HU12, WP-O): LP1's page wait (sMessage 0x00673120 state 4) takes the frame step off twice per
// update, so a page whose wait code (0x109) is n frames stays n / 60 s on screen, not n / 30 s. Measured in LP1
// (lp1door radio voice events = page starts): message 3 (350) 5.88 s, 65 (240) 4.04 s, 58 (280 + 350) 4.71 + 5.88 s,
// 48 page 0 (240) 4.04 s. The next queued message (and its voice) starts then. [LP1Test] RadioPageHalf=0 = old n / 30.
float Lp1RadioPageScale() {
    static int half = -1;
    if (half < 0) half = GetPrivateProfileIntW(L"LP1Test", L"RadioPageHalf", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return half ? 0.5f : 1.f;
}
namespace {
void Show(int kind, int no, const char* who) {
    char key[24];
    _snprintf_s(key, _TRUNCATE, "%d:%d", kind, no);
    auto it = g_st.msgs.find(key);
    if (it == g_st.msgs.end() || it->second.pages.empty()) { Event("%s: message %s (text not converted)", who, key); return; }
    // Sound 2026-11-24: LP1 doesn't queue a message again while it is the last one in the queue (shown or waiting;
    // sMessage request 0x00670840: same number + queued bit 0x80 -> refused)
    if (!g_subs.empty() ? g_subs.back().key == key : (g_curUntil != 0 && g_cur.key == key)) {
        Event("%s: message %s is already the last in the radio queue: LP1 doesn't queue it again", who, key);
        return;
    }
    float scale = Lp1RadioPageScale();
    for (auto& p : it->second.pages) g_subs.push_back({p.text, it->second.speaker, p.seconds * scale, key});
    Lp1VoiceOnShow(kind, no);   // Chime 2026-11-02: LP1's voice for it, starting with its first page (lp1_voice.cpp)
    std::string first = it->second.pages[0].text;
    for (auto& c : first) if (c == '\n') c = ' ';
    Event("%s: radio %s \"%s\"", who, key, first.c_str());
}
void ZoneMessage(const Zone& z) {
    // mission-specific deferral (LP1 FUN_00655D80): this message becomes a radio request instead
    auto d = g_st.deferred.find(z.msgNo);
    if (d != g_st.deferred.end()) {
        unsigned& w = g_flags.mission[8];
        if (!(w & Bit(d->second.second))) {
            w |= Bit(d->second.first);
            Event("%s: message %d deferred: radio request bit %d", z.Name().c_str(), z.msgNo, d->second.first);
        }
        auto rg = g_st.deferredAlso.equal_range(z.msgNo);   // Stage2 2026-11-07: LP1 0x00655D80 makes every request of the message
        for (auto it = rg.first; it != rg.second; ++it)
            if (!(w & Bit(it->second.second))) {
                w |= Bit(it->second.first);
                Event("%s: message %d deferred: radio request bit %d", z.Name().c_str(), z.msgNo, it->second.first);
            }
        return;
    }
    if (g_st.suppressed.count(z.msgNo)) { Event("%s: message %d left to the radio list (LP1 deferMessage)", z.Name().c_str(), z.msgNo); return; }   // Stage2 2026-11-07
    Show(z.msgKind, z.msgNo, z.Name().c_str());
}
// Sound12 2026-12-02 (s111 message 50: LP1 10.40 s after the load in 18 LP1 tours, ours 10.03): LP1's countdown runs only
// from cMissionBase::play 0x009CE6C0's radio part, which a stage's first 32 frames don't reach (LP1 sets the request at
// the load and needs 280 + 32 frames). Ours runs no radio list entry in the stage's first 32 / 30 s.
constexpr double kRadioHoldAfterLoad = 32.0 / 30.0;
bool RadioStep(const Radio& r, float dt, bool hold) {  // LP1 radioMessage 0x009CDBB0
    unsigned& w = g_flags.mission[8];
    if (hold) return false;
    if ((w & Bit(r.done)) || !(w & Bit(r.req))) return false;
    int doneBit = r.done, msg = r.msg;
    if (r.delay > 0.f) {
        if (!g_radioPend.msg) { g_radioPend.msg = r.msg; g_radioPend.done = r.done; g_radioPend.timer = r.delay; return false; }
        if (g_radioPend.timer > 0.f) {
            if (g_radioPend.msg == r.msg) { g_radioPend.timer -= dt * 30.f; return false; }
            doneBit = g_radioPend.done; msg = g_radioPend.msg;   // another one waited: it goes first
            g_radioPend.msg = r.msg; g_radioPend.done = r.done; g_radioPend.timer = r.delay;
        } else {
            g_radioPend.msg = 0; g_radioPend.done = 0; g_radioPend.timer = 0;
        }
    }
    w |= Bit(doneBit);
    Show(33, msg, "radio list");
    return true;
}

// ---------------------------------------------------------------- checkpoints
void SetCheckpoint(const float pos[3], float angle, const std::string& from) {
    g_cp.valid = true;
    g_cp.stage = g_st.name;
    memcpy(g_cp.pos, pos, 12);
    g_cp.angle = angle;
    g_cp.flags = g_flags;
    g_cp.from = from;
    g_cp.woken = g_spawned;   // Flow4 2026-11-26
    g_cp.woken.insert(g_spent.begin(), g_spent.end());
    Event("checkpoint %s at %.0f %.0f %.0f (%.0f deg), flags saved", from.c_str(), pos[0], pos[1], pos[2], angle);
}

// ---------------------------------------------------------------- zones
bool InQuad(const Zone& z, const float p[3]) {
    if (p[1] < z.posY || p[1] > z.posY + z.height) return false;
    bool in = false;
    for (int i = 0, j = 3; i < 4; j = i++) {
        float xi = z.pts[i][0], zi = z.pts[i][2], xj = z.pts[j][0], zj = z.pts[j][2];
        if (((zi > p[2]) != (zj > p[2])) && (p[0] < (xj - xi) * (p[2] - zi) / (zj - zi) + xi)) in = !in;
    }
    return in;
}
bool Inside(const Zone& z, const float p[3]) {
    if (z.shape == 2) {
        float dx = p[0] - z.pts[0][0], dy = p[1] - z.pts[0][1], dz = p[2] - z.pts[0][2];
        return dx * dx + dy * dy + dz * dz <= z.radius * z.radius;
    }
    return InQuad(z, p);
}
bool ChecksPass(Zone& z, u8* me) {
    if ((z.check & 4) && Test(z.f1) != (z.f1.ctrl == 1)) return false;
    if ((z.check & 8) && Test(z.f2) != (z.f2.ctrl == 1)) return false;
    if ((z.check & 0x10) && MeCategory(me) != 2) return false;
    if (z.check & 2) {  // the action button: not read yet; the door's "mission fire" stands in
        if (!z.warnedButton) { z.warnedButton = true; Event("%s: needs the action button (not read yet): door 'mission fire %s'", z.Name().c_str(), z.Name().c_str()); }
        return false;
    }
    return true;
}

// returns false when the zone list must stop for this frame (an area jump)
// CoopSync 2026-12-23 (step 3): the host's zone executions, for its guests (they run the same zones once: messages,
// radio, groups, flags), and t_hostZone while a guest runs one of them (no stage jump: the host's order brings that)
unsigned g_zev;                      // zone executions so far on this stage load (host)
std::deque<std::string> g_zevList;   // the last 32 ("h5", "s3", ...), newest last
bool Execute(Zone& z, const char* how) {
    z.fires++;
    if (!t_hostZone) { g_zev++; g_zevList.push_back(z.Name()); if (g_zevList.size() > 32) g_zevList.pop_front(); }
    if (z.src == 's' && !(z.success & 0x40) && (!how || !*how)) {   // a spawn zone whose groups are all done: say nothing
        bool change = false;
        for (int g : z.groups) change |= z.objCtrl == 0 ? !g_spawned.count(g) && !g_spent.count(g) : !g_deleted.count(g);
        if (!change) return true;
    }
    std::string n = z.Name() + (how && *how ? std::string(" (") + how + ")" : "");
    Event("zone %s fired: SUCCESS 0x%X", n.c_str(), z.success);
    const char* who = n.c_str();
    int S = z.success;
    if (S & 0x40) FlagOp(z.op, who);
    if (z.src == 's') {   // AreaSet zone: flag op, then the ObjSet groups
        if (S & 0x80) for (int g : z.groups) { if (z.objCtrl == 0) Spawn(g, who, z.posY); else Despawn(g, z.objCtrl, who); }
        return true;
    }
    if (S & 0x100) Event("%s: filter frames %d / %d (visual, not applied yet)", who, z.filter[0], z.filter[1]);
    if (S & 0x200) SetCheckpoint(z.contPos, z.contAngle, z.Name());
    if ((S & 0x2) && t_hostZone) { Event("%s: stage jump: the host's order brings it (co-op guest)", who); return false; }
    if (S & 0x2) {
        if (CProfileMissionNow()) {   // Forge9m 2026-12-22: Construct MISSION: the stage crossing ends the level here
            Event("%s: stage jump to %s: Construct MISSION profile: the level ends here (end callback, no warp)", who, z.jumpStage.c_str());
            CProfileEnd("crossing");
            return false;
        }
        g_jump.active = true;
        g_jump.stage = z.jumpStage;
        memcpy(g_jump.pos, z.jumpPos, 12);
        g_jump.angle = z.jumpAngle;
        g_jump.keep = false;
        g_jump.nearAt.clear();
        // Mods1 2026-12-24: LP1 0x009A0D60: JUMP SET 0 = only the stage changes, you stay where you are (0x009A0C00 sets
        // the system flag that makes teleportPlayer 0x009ACFC0 do nothing once; the stored position isn't used, and 29
        // of LP1's jumps have 0 0 0 there: s121 -> s124 dropped you into the void)
        if (!z.jumpSet && g_keepPos) JumpKeepPlace();
        g_jump.at = Now();
        g_jump.why = z.Name();
        std::string why;
        int code = z.jumpCode ? z.jumpCode : (int)strtol(z.jumpStage.c_str() + 1, nullptr, 16);
        int dec = (code >> 8) * 100 + ((code >> 4) & 0xF) * 10 + (code & 0xF);  // 0x111 -> 111 (WarpToLp1 takes the name's digits)
        if (WarpToLp1(dec, &why)) Event("%s: stage jump to %s at %.0f %.0f %.0f (%.0f deg): warp requested", who, z.jumpStage.c_str(), g_jump.pos[0], g_jump.pos[1], g_jump.pos[2], g_jump.angle);
        else { Event("%s: stage jump to %s FAILED: %s", who, z.jumpStage.c_str(), why.c_str()); g_jump.active = false; }
        return false;
    }
    if (S & 0x8) {   // lead 2026-11-02: the event interpreter / stage hooks run it (mission.h Lp1StageHook::onEvent)
        bool ran = false;
        EachHook(g_st.name, [&](const Lp1StageHook* h) { if (!ran && h->onEvent && h->onEvent(z.eventNo, who)) ran = true; });
        if (!ran) Event("%s: real-time event %d (kind %d) not run (stub)", who, z.eventNo, z.eventNo >> 8);
    }
    if (S & 0x10) Event("%s: puppet demo %d not played", who, z.puppet);
    if (S & 0x1) ZoneMessage(z);
    if (S & 0x4) Event("%s: preload s%03x (nothing to do: Warp loads in 1-2 s)", who, z.preload);
    if (S & 0x400) Event("%s: stage special not done (boss arena code)", who);
    if (S & 0x80) for (int g : z.groups) { if (z.objCtrl == 0) Spawn(g, who, z.posY); else Despawn(g, z.objCtrl, who); }
    // fire once: continue-point and message zones (LP1 0x00656630 / 0x006566C0); message zones with CHECK 2 repeat
    if ((S & 0x200) || ((S & 0x1) && !(z.check & 2))) z.fired = true;
    return true;
}

// CoopSync 2026-12-23: the other PCs' players (their characters run here as puppets: isNetPuppet 0x009AAF00 = +0xD7C bit
// 17, line 13), so the host's zones fire for every player of the session (no fixed count). Players riding a VS: open.
struct OtherPlayer { u8* unit; float p[3]; };
std::vector<OtherPlayer> g_others;
void FindOtherPlayers(u8* me) {
    g_others.clear();
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + 13 * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 64; n++) {
        DWORD d7c = 0, st = 0;
        OtherPlayer o{u, {}};
        if (u != me && Rd(u + 0xD7C, &d7c) && ((d7c >> 17) & 1) && Rd(u + 4, &st) && ((st & 7) == 1 || (st & 7) == 2) && MePos(u, o.p))
            g_others.push_back(o);
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}
void CheckZones(std::vector<Zone>& list, u8* me, const float p[3], bool* stop) {
    for (auto& z : list) {
        if (*stop) return;
        bool in = Inside(z, p);
        if (in != z.inside) z.inside = in;
        bool pass = in && !z.fired && ChecksPass(z, me);
        for (auto& o : g_others) if (!pass && !z.fired && Inside(z, o.p) && ChecksPass(z, o.unit)) pass = true;   // another player
        if (pass && !z.passed) {
            z.passed = true;
            if (!Execute(z, "")) { *stop = true; return; }
        } else if (!pass) {
            z.passed = false;
        }
    }
}

// ---------------------------------------------------------------- bosses
// Vista 2026-11-02: the live boss units, for the HUD's boss bar (Lp1MissionBosses; written here on the game thread)
u8* volatile g_bossUnit[4];
char g_bossName[4][32];
volatile int g_bossCount;
void WatchBosses(double now) {
    int nb = 0;  // Vista: live boss units this frame
    for (auto& b : g_st.bosses) {
        if (b.down || !g_spawned.count(b.group)) continue;
        int alive = 0;
        u8* liveUnit = nullptr;  // Vista
        if (b.standIn) EachUnit([&](u8* u, int) { if (u == b.standIn && Alive(u)) { alive++; liveUnit = u; } });
        else if (Broken(b.cls)) continue;   // stand-in failed: nothing to watch (door 'mission clear')
        else EachUnit([&](u8* u, int) {
            DWORD t = 0;
            if (Rd(u + 0x1C, &t) && (t & 0xFFFFFF00) == b.id && UnitGroup(u) == b.group && Alive(u)) {
                // LP2's uAk40 at life 0 drops from the ceiling and lies there with its state still "alive" (its LP1
                // death sequence isn't in LP2): life <= 0 counts as down
                float life = 1.f;
                if (SafeLife(u, &life) && life <= 0.f) {
                    // Hive2 2026-11-24: LP1's own uAk40 death act still running (lp1_boss.cpp): present, not on the bar
                    if (Lp1BossDying(u)) alive++;
                    return;
                }
                alive++;
                if (!liveUnit) liveUnit = u;
            }
        });
        if (liveUnit && nb < 4) { strncpy_s(g_bossName[nb], b.cls.c_str(), _TRUNCATE); g_bossUnit[nb++] = liveUnit; }  // Vista
        if (alive && !b.seenAlive) Event("boss %s (group %d): %d alive", b.cls.c_str(), b.group, alive);
        b.alive = alive;
        if (alive) { b.seenAlive = true; b.goneSince = 0; continue; }
        if (!b.seenAlive) continue;
        if (!b.goneSince) b.goneSince = now;
        if (now - b.goneSince > 1.0) {
            b.down = true;
            Event("boss %s (group %d) is down: mission [7] bit 0x1 (requestMissionClear)", b.cls.c_str(), b.group);
            g_flags.mission[7] |= 1u;
        }
    }
    for (int i = nb; i < 4; i++) g_bossUnit[i] = nullptr;  // Vista
    g_bossCount = nb;
}

// ---------------------------------------------------------------- data posts (lead 2026-11-02)
// LP1: capturing a data post sets mission [5] 0x10 (KIND 13 NO 27) in single player and requests radio bit 0 (mission
// [8] 0x80000000), which Mission 1's radio list answers with message 42 ("You've activated the data post..."). LP2's
// posts: sGameManager +0x52A0 mpDatapost[16], +0x52E0 count; uOm7100 +0x20AC owning group (-1 neutral; in the
// campaign any group >= 0 is the players' side), category byte +0x1F = 6 (as Vista's HUD reads them, ui_hud.cpp).
std::map<u8*, int> g_postGroup;   // post -> owning group last frame (filled at the first look after a stage load)
bool g_postsSeen;
void WatchPosts() {
    u8* gm = Ptr(kGameManager);
    int cnt = 0;
    if (!gm || !Rd(gm + 0x52E0, &cnt)) return;
    for (int i = 0; i < cnt && i < 16; i++) {
        u8* u = nullptr; u8 cat = 0; int grp = -1;
        if (!Rd(gm + 0x52A0 + 4 * i, &u) || !u || !Rd(u + 0x1F, &cat) || cat != 6 || !Rd(u + 0x20AC, &grp)) continue;
        auto it = g_postGroup.find(u);
        int was = it == g_postGroup.end() ? (g_postsSeen ? -1 : grp) : it->second;
        g_postGroup[u] = grp;
        if (grp >= 0 && was < 0) {
            g_flags.mission[5] |= Bit(27);
            unsigned& w = g_flags.mission[8];
            if (g_st.mission != 1) Event("data post %d captured: mission [5] 0x10", i + 1);   // Stage2 2026-11-07: LP1 uOm7100 0x0087805F requestRadio(0, mission 1) only
            else if (!(w & Bit(0))) { w |= Bit(0); Event("data post %d captured: mission [5] 0x10, radio request bit 0", i + 1); }
            else Event("data post %d captured: mission [5] 0x10", i + 1);
        }
    }
    g_postsSeen = true;
}

// ---------------------------------------------------------------- stage load
void OnStageLoaded(const std::string& stage, unsigned exits, double now) {
    // Forge9m 2026-12-22: with a Construct profile (and at the first load after one) every load is the mission from its
    // beginning: no checkpoint retry, no carried flags, no clear left over (Construct restarts = the next load)
    static bool s_profileLoad;
    const bool profile = CProfileActive();
    if (!stage.empty() && (profile || s_profileLoad)) {
        g_cp = Checkpoint();
        g_jump.active = false;
        g_missionNo = -1;
        g_cleared = g_panel = false;
        g_profileClear = false;
        Event("%s: Construct profile (%s): a fresh mission start", stage.c_str(), CProfileEmptyNow() ? "EMPTY" : profile ? "MISSION" : "off again");
    }
    if (!stage.empty()) s_profileLoad = profile;
    // the same stage loaded again without our jump: LP2's own retry (Battle Gauge on: gauge 0 -> mission failed ->
    // retry), a pause-menu restart or a warp reload -> LP1 style: back to the checkpoint with its flag snapshot
    bool retry = g_loaded && stage == g_stageName && !(g_jump.active && g_jump.stage == stage) && g_cp.valid && g_cp.stage == stage;
    if (retry) {
        g_flags = g_cp.flags;
        g_panel = false;
        g_cleared = g_cleared && (g_cp.flags.mission[7] & 1u) != 0;   // Cine2 2026-11-07: the Action Report's
        // RESTART (LP2's own restart) after a clear reloaded with g_cleared still set: the report came back 10 s later
        g_jump.active = true;
        g_jump.stage = stage;
        memcpy(g_jump.pos, g_cp.pos, 12);
        g_jump.angle = g_cp.angle;
        g_jump.why = "reload of " + stage + " (retry): checkpoint " + g_cp.from;
        Event("%s reloaded without a jump: back to checkpoint %s, flags restored", stage.c_str(), g_cp.from.c_str());
    }
    g_gaugeHold = 0;   // Battle Gauge off: take the held value again in this stage
    if (g_jump.active && g_jump.stage == stage && g_jump.why.find("restart") != std::string::npos) retry = true;
    if (retry) {   // LP2's own retry refills the gauge; ours must too, or gauge 0 fails the mission again at once
        u8* im = Ptr(kInfoManager);
        int gauge = 0;
        if (im && Rd(im + kBattleGauge, &gauge) && gauge <= 0 && g_gaugeStart > 0) {
            SafeWriteInt(im + kBattleGauge, g_gaugeStart);
            Event("battle gauge was %d: refilled to %d for the restart", gauge, g_gaugeStart);
        }
    }
    if (g_loaded) EachHook(g_st.name, [&](const Lp1StageHook* h) { if (h->onUnload) h->onUnload(g_st.name.c_str()); });
    // lead 2026-11-03 (Sweep found it): a checkpoint teleport queued in the old stage (respawn, reload) must not fire in
    // the new one at the old stage's coordinates; the jump / restart branch below re-arms it for this stage
    if (stage != g_stageName) { g_teleportAt = 0; g_settleAt = 0; }
    g_stageName = stage;
    g_loadExits = exits;
    g_loaded = false;
    StageData s;
    std::string why;
    if (stage.empty()) return;
    if (!LoadStage(stage, &s, &why)) { Event("%s", why.c_str()); return; }
    bool arriving = g_jump.active && g_jump.stage == stage;   // a stage jump or a checkpoint restart carries the flags
    g_loadKind = retry ? 3 : arriving ? 2 : 4;   // Loadout1 2026-12-08 (retry = a reload or a restart from the checkpoint)
    if (s.mission != g_missionNo || (s.firstOfMission && !arriving)) {
        g_missionNo = s.mission;
        for (auto& w : g_flags.mission) w = 0;
        g_flags.other.clear();
        // Hint 2026-11-24 (parity s223-HU13): LP1 cMissionBase::start 0x009CF8F0 -> 0x0067FC40 also clears global[0], the
        // HUD prompt word (0/5 Fire Anchor, 0/7 Activate Wire ...); 0x00986730 drops hints wanted but not shown (1/n
        // without 2/n). Global 1 / 2 (the hints seen) stay.
        g_flags.global[0] = 0;
        g_flags.global[1] &= g_flags.global[2];
        g_radioPend = {};
        g_cleared = g_panel = false;
        g_cp = Checkpoint();
        Event("mission %d (%s) started in %s", s.mission, s.missionName.c_str(), stage.c_str());
        u8* im = Ptr(kInfoManager);
        int gauge = 0;
        g_gaugeStart = (im && Rd(im + kBattleGauge, &gauge) && gauge > 0) ? gauge : 2500;
        retry = true;   // Flow3 2026-11-25: a mission start rebuilds your character too (T-ENG below)
        g_loadKind = 1;   // Loadout1 2026-12-08: a mission start
    }
    // Flow3 2026-11-25: LP1 makes your character anew at a mission start and at a continue (Retry): T-ENG 1000
    if (retry) Lp1TengStartValue(g_jump.active ? "retry" : "mission start");
    g_st = s;
    g_loaded = true;
    g_loadedAt = now;
    g_spawned.clear();
    g_zev = 0;   // CoopSync: the host's zone executions count per load
    g_zevList.clear();
    g_deleted.clear();
    g_rearm.clear();
    g_postGroup.clear();   // lead 2026-11-02: data posts (WatchPosts)
    g_postsSeen = false;
    g_spawned.insert(0);   // LP2 wakes group 0 when the ObjSet loads (0x008798F0); LP1's start groups = group 0
    // Flow4 2026-11-26: a continue (Retry / checkpoint reload) keeps the groups awake at the checkpoint spent (g_spent)
    g_spent.clear();
    if (retry && g_jump.active && g_cp.valid && g_cp.stage == stage && g_spentOn) {
        std::string list;
        for (int g : g_cp.woken) if (g != 0) { g_spent.insert(g); list += " " + std::to_string(g); }
        if (!g_spent.empty()) Event("continue from %s: group(s)%s were awake at the checkpoint: LP1 doesn't make them again", g_cp.from.c_str(), list.c_str());
    }
    // Flow5 2026-11-29: LP1 0x0065B050 right after loadContinue: a continue point within 5 m of the stage's table point
    // clears the listed groups' enemy-set bits again, so their zones wake them once more (applied whether or not the
    // group was awake at the checkpoint, as LP1 clears the bit either way)
    g_rearmedAtContinue.clear();
    g_rearmOn = GetPrivateProfileIntW(L"LP1Test", L"ContinueRearm", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;   // read per continue (scenario on / off halves)
    if (retry && g_jump.active && g_cp.valid && g_cp.stage == stage && g_rearmOn) {
        int gs[4];
        float d = 0;
        int n = Lp1ContinueRearm(stage.c_str(), g_cp.pos, gs, &d);
        std::string list, was;
        for (int i = 0; i < n; i++) {
            g_rearmedAtContinue.insert(gs[i]);
            list += " " + std::to_string(gs[i]);
            if (g_spent.erase(gs[i])) was += " " + std::to_string(gs[i]);
        }
        if (n) Event("continue from %s (%.0f cm from LP1's re-arm point): group(s)%s re-armed (LP1 0x0065B050)%s%s", g_cp.from.c_str(), d,
                     list.c_str(), was.empty() ? "" : "; were awake at the checkpoint:", was.c_str());
    }
    g_dead = false;
    g_prefixUsed = g_prefixStage == stage;
    Event("stage %s loaded: %zu trigger zones, %zu spawn zones, %zu bosses, %zu messages; AreaSet %s", stage.c_str(), g_st.hit.size(),
          g_st.set.size(), g_st.bosses.size(), g_st.msgs.size(), g_prefixUsed ? "ours (LP2's inert)" : "LP2's ALSO ACTIVE (mission table not in front: warp reload)");
    for (auto& t : g_st.todo) Event("  not done here: %s", t.c_str());
    // where you stand: the jump target, else LP1's stage start
    if (g_jump.active && g_jump.stage == stage) {
        memcpy(g_tpPos, g_jump.pos, 12);
        g_tpAngle = g_jump.angle;
        g_tpKeep = g_jump.keep;
        g_tpLoad = true;
        g_partnerAt = g_jump.nearAt;
        g_tpHasAngle = true;
        g_teleportAt = now + 0.5;
        g_settleTries = 0;
        SetCheckpoint(g_jump.pos, g_jump.angle, "arrival from " + g_jump.why);
        g_jump.active = false;
    } else if (g_st.hasStart && (!g_cp.valid || g_cp.stage != stage)) {
        SetCheckpoint(g_st.start, 0.f, "stage start");
    }
    EachHook(stage, [&](const Lp1StageHook* h) { if (h->onLoad && CProfileLp1HookAllowed(h->name)) h->onLoad(stage.c_str()); });   // Forge9m: EMPTY skips the mission's hooks
}

// lead 2026-11-02: with our menus' Action Report on ([UI] NewMenus, NewPause, ActionReport; ui_report.cpp opens it on
// the status "cleared"), the report takes the clear: our own panel (and its Enter = next mission) never shows
bool ReportTakesClear() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    return GetPrivateProfileIntW(L"UI", L"NewMenus", 1, ini.c_str()) && GetPrivateProfileIntW(L"UI", L"NewPause", 1, ini.c_str()) &&
           GetPrivateProfileIntW(L"UI", L"ActionReport", 1, ini.c_str());
}

void EnterClear(double now) {
    g_cleared = true;
    g_clearedAt = now;
    if (CProfileActive()) {   // Forge9m 2026-12-22: Construct: no Action Report, panel, demos or next mission: the end callback
        g_profileClear = true;
        Event("mission %d clear in %s: Construct profile: the level ends here (end callback, you stay)", g_st.mission, g_st.name.c_str());
        CProfileEnd("clear");
        return;
    }
    if (g_st.lastOfMission && ReportTakesClear() && Lp1FlowDemosAtClear(g_st.mission)) Lp1DemoMissionEnd(g_st.mission, "mission clear");   // Flow 2026-11-24 / Flow2 11-25: with LP1's flow on, every mission's demos follow the report (lp1_flow.cpp)
    // Cine 2026-11-03: LP1 flow demos (Mission 0: d22x02, d70000); with our own panel the stage hooks stop, so only with the Action Report
    if (g_st.lastOfMission && ReportTakesClear()) {
        Event("MISSION %d COMPLETE (%s): the Action Report takes it", g_st.mission, g_st.missionName.c_str());
    } else if (g_st.lastOfMission) {
        char b[256];
        if (!g_st.nextStage.empty())
            _snprintf_s(b, _TRUNCATE, "MISSION %d COMPLETE|Enter: on to %s (%s)    Backspace: stay here", g_st.mission,
                        g_st.nextMission.c_str(), g_st.nextStage.c_str());
        else _snprintf_s(b, _TRUNCATE, "MISSION %d COMPLETE|Backspace: close", g_st.mission);
        g_panelText = b;
        g_panel = true;
        Event("MISSION %d COMPLETE (%s)", g_st.mission, g_st.missionName.c_str());
    } else {
        Event("mission part done in %s (mission [7] bit 0x1); LP1 advances the flow here", g_st.name.c_str());
    }
}

}  // namespace

// ================================================================ API
void Lp1GuardsInstall();   // lp1_guards.cpp
void Lp1SquadInstall();    // Squad1 2026-11-02: lp1_squad.cpp
std::string Lp1SquadPrefix(const std::string& stage);   // Squad1 2026-11-02: lp1_squad.cpp
void Lp1BossInstall();     // lp1_boss.cpp (Hive 2026-11-02)
void Lp1DoorsInstall();    // lp1_doors.cpp (Hatch 2026-11-02)
void Lp1EventsInstall();   // lp1_events.cpp (Script 2026-11-02)
void Lp1FxInstall();       // Flake 2026-11-04: lp1_fx.cpp
void ProbeLp1Install();    // Probe 2026-11-06: door/probe.cpp (door events: LP1 stage load / unload)
void Lp1AuditInstall();    // Audit 2026-11-06: lp1_audit.cpp (LP1 entrances LP2 half runs: s104 roof Akrid)
void Lp1DifficultyInstall();   // Diff1 2026-12-09: lp1_difficulty.cpp (LP1 enemy senses per level)
void Lp1MatchInstall();    // Match 2026-11-07: lp1_match.cpp (LP1 placement rules: difficulty sets)
void Lp1ObjectivesInstall(); // Brief 2026-11-07: lp1_objectives.cpp (objective steps for the Tab / Start menu)
void Lp1LP2ClearInstall();  // Fence 2026-11-07: lp1_lp2clear.cpp (LP2's own area clear dropped on LP1 stages)
void Lp1AkridInstall();     // Kin2 2026-11-07: lp1_akrid.cpp (LP1 Akrid models / sizes / nests / uAk31)
void Lp1GrappleInstall();   // Squad2 2026-11-08: lp1_grapple.cpp (AI grapple on LP1 stages)
std::string Lp1GrapplePrefix(const std::string& stage);   // Squad2 2026-11-08: lp1_grapple.cpp
void Lp1MissionInstall() {
    Lp1GuardsInstall();    // Havok body guard for LP1 classes (uAk40)
    Lp1BossInstall();      // Hive 2026-11-02: the real uAk40 (lp1_boss.cpp)
    { void Lp1DoorLampsInstall(); Lp1DoorLampsInstall(); }   // Hive2 2026-11-24: LP1 door lamps (lp1_doorlamps.cpp), [LP1Test] DoorLamps
    { void Lp1DataPostInstall(); Lp1DataPostInstall(); }   // Map223 2026-12-02: LP1 data posts without LP2's goal outline (lp1_datapost.cpp), [LP1Test] Lp1DataPostOutline
    Lp1SquadInstall();     // Squad1 2026-11-02: Wayne's squad, LP1 friendly NPCs (lp1_squad.cpp)
    Lp1DoorsInstall();     // Hatch 2026-11-02: LP1 doors uOm83xx + uOm8317 flag mirror (lp1_doors.cpp)
    Lp1EventsInstall();    // Script 2026-11-02: LP1 real-time events, s223 squad scripts, cScr223 (lp1_events.cpp)
    Lp1S223ExtraInstall(); // Script3 2026-11-03: event rumble/shake/camera, NPC conditions, LP1 HUD prompts (lp1_s223_extra.cpp)
    Lp1VoiceInstall();     // Chime 2026-11-02: LP1 radio voices + audio cues (lp1_voice.cpp), [LP1Test] Voices
    Lp1DemoInstall();      // Cine 2026-11-03: LP1 cut-scenes (lp1_demo.cpp), [LP1Test] Demos
    Lp1DemoFogInstall();   // Fog 2026-11-24: LP1 cut-scene fog on uColorFog (lp1_demofog.cpp), [LP1Test] DemoFog
    { void Lp1DemoPostInstall(); Lp1DemoPostInstall(); }   // Cine9 2026-12-02: LP1 cut-scene post filters at Present (lp1_demopost.cpp), [LP1Test] DemoPost
    { void Lp1ClothInstall(); Lp1ClothInstall(); }   // Cine9 2026-12-02: LP1 cut-scene cloth (lp1_cloth.cpp), [LP1Test] DemoCloth
    Lp1Ak10Install();      // Ak10 2026-11-03: LP1 uAk10 (Green Eye) in s223 (lp1_ak10.cpp), [LP1Test] Ak10
    Lp1FxInstall();        // Flake 2026-11-04: LP1 effects (lp1_fx.cpp), [LP1Test] Effects
    { void Lp1VsModelsInstall(); Lp1VsModelsInstall(); }   // VsModel2 2026-11-26: LP1 models for uVs04 / uVs05 / uVsE3 (lp1_vsmodels.cpp), [LP1Test] Lp1VsModels
    { void Lp1ZoneColorInstall(); Lp1ZoneColorInstall(); }   // Geo 2026-11-26: LP1 SceneBox effect colour per zone (lp1_zonecolor.cpp), [LP1Test] ZoneEffectColor
    { void Lp1SnowFeelInstall(); Lp1SnowFeelInstall(); }   // SnowFeel 2026-11-28: snow on Wayne + kicked-up snow (lp1_snowfeel.cpp), [LP1Test] SnowFeel
    { void Lp1FxTwinInstall(); Lp1FxTwinInstall(); }   // Fx3 2026-12-02: LP1 unit / weapon effect sets at LP2's effect requests (lp1_fxtwin.cpp), [LP1Test] FxTwin
    { void Lp1TengLandInstall(); Lp1TengLandInstall(); }   // Steps3 2026-12-08: LP1 T-ENG pickup landing resize (lp1_tengland.cpp), [LP1Test] TengLanding
    ProbeLp1Install();     // Probe 2026-11-06: door event ring hook (door/probe.cpp)
    Lp1AuditInstall();     // Audit 2026-11-06: s104 roof Akrid SE / effects / flags (lp1_audit.cpp), [LP1Test] Entrances
    Lp1DifficultyInstall();   // Diff1 2026-12-09: LP1 enemy senses per level, [LP1Test] DifficultySenses
    { void Lp1AttackWinInstall(); Lp1AttackWinInstall(); }   // AttackWin 2026-12-23: LP1 attack tickets (lp1_attackwin.cpp), [LP1Test] AttackWindow
    { void Lp1EnemyLifeInstall(); Lp1EnemyLifeInstall(); }   // EnemyLife 2026-12-23: LP1 enemy life per level (lp1_enemylife.cpp), [LP1Test] EnemyLifeLevel
    Lp1MatchInstall();     // Match 2026-11-07: LP1 difficulty sets userData[15] (lp1_match.cpp), [LP1Test] DifficultySets
    { void Lp1ObjWakeInstall(); Lp1ObjWakeInstall(); }   // Objects 2026-11-26: LP1 objects of a group made at its wake (lp1_objwake.cpp), [LP1Test] ObjWakeSpawn
    { void Lp1ObjBlockInstall(); Lp1ObjBlockInstall(); }   // Squad7 2026-12-23: LP1 objects don't block the nav mesh (lp1_objblock.cpp), [LP1Test] Lp1ObjNavBlock / Lp1ObjNavKeep
    Lp1ObjectivesInstall(); // Brief 2026-11-07: LP1 objective steps (lp1_objectives.cpp, lpc\lp1_objectives.json)
    Lp1LP2ClearInstall();  // Fence 2026-11-07: LP2 area clear gate (lp1_lp2clear.cpp), [LP1Test] LP2ClearGate
    Lp1AkridInstall();     // Kin2 2026-11-07: LP1 Akrid looks / sizes / nests (lp1_akrid.cpp), [LP1Test] Lp1Akrid*
    Lp1GrappleInstall();   // Squad2 2026-11-08: AI grapple, nav-mesh anchor links + squad spots (lp1_grapple.cpp), [LP1Test] GrappleNav
    { void Lp1BreakInstall(); Lp1BreakInstall(); }   // Props2 2026-11-08: LP1 breakables (lp1_break.cpp), [LP1Test] Breakables
    { void Lp1CrumbleInstall(); Lp1CrumbleInstall(); }   // Crumble 2026-11-24: LP1 break / collapse sequences (lp1_crumble.cpp), [LP1Test] Crumble
    { void Lp1ObjDmgInstall(); Lp1ObjDmgInstall(); }   // Crumble6 2026-11-29: object hit log (lp1_objdmg.cpp), [LP1Test] ObjDmgLog
    { void Lp1LostInstall(); Lp1LostInstall(); }       // Crumble6 2026-11-30: LP1 lost-target rule (lp1_lost.cpp), [LP1Test] Lp1LostTarget
    { void Lp1StageShadowInstall(); Lp1StageShadowInstall(); }   // Map111 2026-12-02: no stage shadow on s111 (lp1_stageshadow.cpp), [LP1Look] NoStageShadow
    { void Lp1OddsInstall(); Lp1OddsInstall(); }     // Odds 2026-11-08: windmill rotors, damage zones, Green Eye damage, deaths watch (lp1_odds.cpp)
    { void Lp1HintsInstall(); Lp1HintsInstall(); }   // Hint 2026-11-24: LP1 hint screens drawn + paused (lp1_hints.cpp), [LP1Test] Hints
    { void Lp1FinalInstall(); Lp1FinalInstall(); }   // Final 2026-11-08: audit fixes: LP1 hint flags, s111 13/6 at the boss wake, s104 13/2 / roof pieces (lp1_final.cpp), [LP1Test] FinalFixes
    { void Lp1MarksInstall(); Lp1MarksInstall(); }   // Results 2026-11-08: LP1 target marks (lp1_marks.cpp), [LP1Test] TargetMarks
    { void Lp1DoorSfxInstall(); Lp1DoorSfxInstall(); }   // Gait 2026-11-08: LP1 door sounds OM_8317 / OM_8318 (lp1_doorsfx.cpp), [LP1Test] DoorSfx
    { void Lp1SquadDropInstall(); Lp1SquadDropInstall(); }   // VsModel 2026-11-25 / Drops 2026-11-26: what a dead squad soldier leaves (lp1_squaddrop.cpp), host rule [Rules] SquadDrops On (pickups) / LP1
    { void Lp1Wp03Install(); Lp1Wp03Install(); }   // Wp03 2026-12-02: LP1's energy gun as LP2's own uWp03 (lp1_wp03.cpp), [LP1Test] EnergyGun
    { void Lp1BanderoInstall(); Lp1BanderoInstall(); }   // Bandero 2026-12-10: Bandero's pistol = uWp0C variant 0x0B (lp1_bandero.cpp), [LP1Test] Bandero
    { void Lp1LoadoutInstall(); Lp1LoadoutInstall(); }   // Loadout1 2026-12-08: LP1's start loadout at a mission start / Retry, carried across stages (lp1_loadout.cpp), [Rules] Loadout
    { void Lp1NadesInstall(); Lp1NadesInstall(); }       // Nades 2026-12-23: LP1 stages: hand grenades count throws, 10 a pack, 20 at most (lp1_nades.cpp), [LP1Test] GrenadeThrows
    { void Lp1PickupsInstall(); Lp1PickupsInstall(); }   // Pickup 2026-11-26: LP1 stages: finite MG rounds, LP1's same-weapon pickup rule, uWp08 pickups as uWp15 (lp1_pickups.cpp)
    { void Lp1BaseMapsInstall(); Lp1BaseMapsInstall(); }   // SnowCover 2026-11-28: LP1's per-placement base maps (snowy wrecks, drums, target marks) + ground pickups lit as objects (lp1_basemaps.cpp), [LP1Test] BaseMaps / PickupLight
    { void Lp1PickupLookInstall(); Lp1PickupLookInstall(); }   // SnowCover2 2026-11-28: ground weapons / target marks solid near the camera (lp1_pickuplook.cpp), [LP1Test] PickupSolid
    { void Lp1NpcAimInstall(); Lp1NpcAimInstall(); }     // Gait 2026-11-08: squad aim follows the way they move (lp1_npcaim.cpp), [LP1Test] NpcAim
    { void Lp1ViscullInstall(); Lp1ViscullInstall(); }
    { void Lp1PostGateInstall(); Lp1PostGateInstall(); }   // Doors 2026-11-25: the HUD skips an unwoken group's data post (lp1_postgate.cpp), [LP1Test] PostWakeGate   // Flicker2 2026-11-24: LP1's 200 m object draw range (lp1_viscull.cpp), [LP1Test] Lp1DrawRange
    Lp1FlowInstall();      // Flow 2026-11-24: LP1 AI partners host rule + LP1's flow between missions (lp1_flow.cpp)
    { void Lp1ObjSfxInstall(); Lp1ObjSfxInstall(); }     // Sound 2026-11-24: LP1 object sounds LP2 leaves out (lp1_objsfx.cpp), [LP1Test] ObjectSfx
    { void Lp1UnitSfxInstall(); Lp1UnitSfxInstall(); }   // Sound5 2026-11-26: LP1 footsteps / unit banks for you and the squad (lp1_unitsfx.cpp), [LP1Test] UnitSfx
    { void Lp1CueLogInstall(); Lp1CueLogInstall(); }     // Sound 2026-11-24: cue log door events (lp1_cuelog.cpp), [LP1Test] CueLog
    { void Lp1VsOnlyInstall(); Lp1VsOnlyInstall(); }     // End0: s223 after the gate, on foot with no T-ENG = death (lp1_vsonly.cpp), [LP1Test] VsOnlyRule
    { void Lp1AkfixInstall(); Lp1AkfixInstall(); }       // Akfix 2026-11-24: s223 tutorial Akrid entrance SE (lp1_akfix.cpp), [LP1Test] Ak09Tojo
    { void Lp1AkGlowInstall(); Lp1AkGlowInstall(); }   // Lumen11 2026-12-02: LP1's Akrid glow-map scale on LP1 stages (lp1_akglow.cpp), [LP1Test] AkridGlowLp1
    { void Lp1KnockInstall(); Lp1KnockInstall(); }   // Hybrid1 2026-12-08: LP1-style fewer knock-downs for Hybrid / LP1 movement (lp1_knock.cpp), [LP1Test] Knockdowns
    { void Lp1Ak09RunInstall(); Lp1Ak09RunInstall(); }   // Squad6 2026-11-26: s223 tutorial Akrid entrance act (lp1_ak09run.cpp), [LP1Test] Ak09EntranceAct
    { void Lp1HitSideInstall(); Lp1HitSideInstall(); }   // Roof105 2026-12-06: LP1's same-side contact rule, Akrid volumes never touch Akrid (lp1_hitside.cpp), [LP1Test] Lp1HitSide
    { void Lp1ToughInstall(); Lp1ToughInstall(); }       // Akfix 2026-11-24: LP1 time-to-kill + co-op health per unit, LP1 stages only (lp1_tough.cpp), [LP1Test] Toughness
    { void Lp1GunsInstall(); Lp1GunsInstall(); }         // Guns1 2026-12-23: LP1 machine gun / shotgun / VS gatling, LP1 stages only (lp1_guns.cpp), [LP1Test] GunsLp1
    { void Lp1GreenEyeInstall(); Lp1GreenEyeInstall(); }   // GreenEye 2026-11-28: Green Eye break effects / SE / glow / shapes (lp1_greeneye.cpp), [LP1Test] GreenEyeFx / GreenEyeSe / GreenEyeGlow / GreenEyeShapes
    { void Lp1TengInstall(); Lp1TengInstall(); }         // Thermal: THERMAL ENERGY host rule, LP1 drain / heal / empty gauge (lp1_teng.cpp), [Rules] ThermalEnergy
    { void Lp1LedgeInstall(); Lp1LedgeInstall(); }       // Ledge 2026-11-24: ledge rappel, the wire catches the rim (lp1_ledge.cpp), [LP1Test] LedgeRim
    { void Lp1VsBoardInstall(); Lp1VsBoardInstall(); }   // Board 2026-11-25: LP1's VS entry (follow camera, gate / hint after the ride-in), [LP1Test] VsBoardLp1
    { void Lp1LeaderMotInstall(); Lp1LeaderMotInstall(); }   // Leader 2026-11-26: the s223 leader's LP1 gestures (lp1_leadermot.cpp), [LP1Test] LeaderGestures
    { void Lp1WadeInstall(); Lp1WadeInstall(); }   // Crumble7 2026-12-02: LP1 deep-snow wading (lp1_wade.cpp), [LP1Test] DeepSnowWade
    { void Lp1VsPilotInstall(); Lp1VsPilotInstall(); }   // Board2 2026-11-26: LP1's pilot climbing into the VS, LP1's parked VS pose (lp1_vspilot.cpp), [LP1Test] VsPilotLp1 / VsParkPoseLp1
    { void Lp1CasingsInstall(); Lp1CasingsInstall(); }   // Gloss 2026-11-24: LP1 cartridge cases uOm8201 (lp1_casings.cpp), [LP1Test] Lp1Casings
    { void Lp1MoveInstall(); Lp1MoveInstall(); }         // Ledge 2026-11-24: LP1 slopes / wire rules (lp1_move.cpp), [LP1Test] Lp1Move, [Rules] Movement
    { void Lp1VsMoveInstall(); Lp1VsMoveInstall(); }     // Pace 2026-11-25: LP1 stages: no LP2 area 1-08 prologue VS walk (lp1_vsmove.cpp), [LP1Test] VsMoveLp1
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    Log("lp1 mission: %s ([LP1Test] Mission; door 'mission'; respawn at checkpoint %d)", g_on ? "ON" : "off", g_autoRespawnTp);
}

bool Lp1MissionGauge() { std::lock_guard<std::recursive_mutex> l(g_lock); InitOnce(); return g_gaugeOn; }
void Lp1MissionSetGauge(bool on) {   // [Rules] BattleGauge, live (door "mission gauge on|off")
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    g_gaugeOn = on;
    g_gaugeHold = 0;
    Event("battle gauge %s", on ? "ON (LP2 rules: deaths cost points, 0 = mission failed)" : "OFF (held)");
}
bool Lp1MissionOn() { std::lock_guard<std::recursive_mutex> l(g_lock); InitOnce(); return g_on; }
void Lp1MissionSetOn(bool on) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    g_on = on;
    g_loadExits = ~0u;   // re-read the stage on the next frame
    Log("lp1 mission: switched %s (the mission AreaSet table applies from the next warp)", on ? "on" : "off");
}

std::string Lp1MissionPrefix(const std::string& tables) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    std::string st = StageFromTables(tables);
    g_prefixStage.clear();
    if (!g_on || st.empty()) return "";
    std::string rel = "lpc\\redirect_mission_" + st + ".txt";
    if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + Wide(rel)).c_str()) == INVALID_FILE_ATTRIBUTES) {
        Log("lp1 mission: no %s (run lp1_mission.py %s): LP2's AreaSet stays active", rel.c_str(), st.c_str());
        return "";
    }
    g_prefixStage = st;
    Log("lp1 mission: %s goes in front of the %s tables", rel.c_str(), st.c_str());
    { std::string gr = Lp1GrapplePrefix(st); if (!gr.empty()) rel = gr + ";" + rel; }   // Squad2 2026-11-08: nav mesh with anchor links
    { std::string Lp1BreakPrefix(const std::string&); std::string br = Lp1BreakPrefix(st); if (!br.empty()) rel = br + ";" + rel; }   // Props2 2026-11-08: props' own collision table (lp1_break.cpp)
    { std::string sq = Lp1SquadPrefix(st); std::string ak = Lp1Ak10Prefix(st, !sq.empty());   // Ak10 2026-11-03: uAk10 table in front of the squad's
      if (!ak.empty()) return ak + ";" + (sq.empty() ? "" : sq + ";") + rel;
      if (!sq.empty()) return sq + ";" + rel; }   // Squad1 2026-11-02: squad ObjSet table first
    return rel;
}

void Lp1MissionFrame() {
    double now = Now();
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    float dt = g_lastFrame ? (float)(now - g_lastFrame) : 0.f;
    if (dt > 0.1f) dt = 0.1f;
    g_lastFrame = now;
    // subtitles run on wall time while the game updates
    // HudFeel 2026-12-02 (m01-HU10): ... but not while LP2 is paused (pause menu, solo hint page, MISSION FAILED): the
    // line keeps its time and the queue waits, as LP1's message window is frozen (its voice is paused with LP2's sound)
    static double s_subLast;
    const bool subHeld = Lp1RadioHeld();
    if (subHeld && g_curUntil && s_subLast && now > s_subLast && now - s_subLast < 1.0) g_curUntil += now - s_subLast;
    s_subLast = now;
    if (!subHeld && g_curUntil && now >= g_curUntil) { g_cur = Subtitle(); g_curUntil = 0; }
    if (!subHeld && !g_curUntil && !g_subs.empty()) { g_cur = g_subs.front(); g_subs.pop_front(); g_curUntil = now + g_cur.seconds; }
    if (!g_on) return;
    const bool cpEmpty = CProfileEmptyNow(), cpActive = cpEmpty || CProfileMissionNow();   // Forge9m 2026-12-22
    const char* scene = CurrentScene();
    if (!scene || strcmp(scene, "aArea_1_08") != 0) {
        // Fix2 2026-12-02: an LP2 chapter (another aArea_<ep>_<ch> scene) loaded after an LP1 stage: the LP1 stage is gone.
        // Before, nothing unloaded it until you came back to aArea_1_08, so Lp1MissionStage() kept the old stage on LP2
        // chapters (1-3 pirates named "Snow Pirate", LP1 audio gains on, ...) and the stages' onUnload hooks never ran.
        // Now, once the chapter has finished loading (as an LP1 -> LP1 change unloads after the new stage is in), it is
        // unloaded the same way: onUnload hooks, Lp1MissionStage() "" . Menus / the title / LP2's aEvent keep the stage
        // (a main-menu continue or a cut-scene is not an LP2 chapter); the checkpoint and the mission flags stay, so a
        // Restart from the checkpoint still works.
        std::string ws2;
        if (g_loaded && scene && !strncmp(scene, "aArea_", 6) && WarpStatus(&ws2) != WarpState::Loading) {
            Event("LP2 chapter %s loaded: LP1 stage %s unloaded", scene, g_st.name.c_str());
            OnStageLoaded(std::string(), AreaExitCount(), now);
        }
        return;
    }
    std::string ws;
    if (WarpStatus(&ws) == WarpState::Loading) return;
    if (g_loaded && !cpEmpty) Lp1HintsFrame(now);   // Hint 2026-11-24: LP1's hint screen (lp1_hints.cpp); here: it must tick while the game is paused
    u8* me = Me();
    if (!me) return;
    std::string stage = StageFromTables(Lp1CurrentTable());
    unsigned exits = AreaExitCount();
    if (stage != g_stageName || exits != g_loadExits) OnStageLoaded(stage, exits, now);
    if (!g_loaded) return;
    Lp1SceneryMissionWords(g_flags.mission, 16);  // Horizon 2026-11-02: LP1 scripted scenery reads the mission words (src\lp1_scenery.cpp)
    float p[3];
    if (!MePos(me, p)) return;

    if (g_camBehind && !--g_camBehind) Lp1ExtraCameraBehind();   // the view goes where you looked before the stage change
    if (now - g_floorAt > 0.25) { float y; g_floorAt = now; g_floorNow = FloorRay(p, kNetDepth, &y) ? p[1] - y : -1.f; }

    // death -> respawn at the last continue point (LP2 respawns you at its start / data post; we move you after)
    if (MeCategory(me) == 1) {
        float life = 1.f;
        if (SafeLife(me, &life)) {
            if (!g_dead && life <= 0.f) { g_dead = true; g_deaths++; Event("you died at %.0f %.0f %.0f", p[0], p[1], p[2]); }
            else if (g_dead && life > 0.f) {
                g_dead = false;
                g_respawns++;
                if (g_autoRespawnTp && !cpEmpty && g_cp.valid && g_cp.stage == g_st.name) {   // Forge9m: EMPTY: LP2's respawn point
                    memcpy(g_tpPos, g_cp.pos, 12);
                    g_tpAngle = g_cp.angle;
                    g_tpHasAngle = true;
                    g_tpKeep = g_tpLoad = false;
                    g_teleportAt = now + g_respawnDelay;   // lead 2026-11-02: was 2 s at LP2's respawn point
                    g_settleTries = 0;
                    Event("respawned (LP2) at %.0f %.0f %.0f: moving you to checkpoint %s in %.2f s", p[0], p[1], p[2], g_cp.from.c_str(), g_respawnDelay);
                } else Event("respawned (LP2) at %.0f %.0f %.0f", p[0], p[1], p[2]);
            }
        }
    }
    if (g_teleportAt && now >= g_teleportAt) {
        g_teleportAt = 0;
        ArrivalNet(g_tpPos, &g_tpAngle);   // Mods1 2026-12-24
        if (Teleport(g_tpPos, g_tpHasAngle, g_tpAngle)) {
            if (g_tpKeep) g_camBehind = 3;
            if (g_tpLoad) GatherPartnersTo(g_tpPos, g_tpAngle);
            Event("teleported to %.0f %.0f %.0f", g_tpPos[0], g_tpPos[1], g_tpPos[2]);
            MePos(me, p);
            g_settleAt = now + 1.5;
        }
        return;   // zones from the next frame, at the new place
    }
    if (g_settleAt && now >= g_settleAt) {   // LP2's respawn drop can carry you off a ledge: put you back (twice at most)
        g_settleAt = 0;
        if (g_tpLoad) GatherPartnersTo(p, g_tpAngle);   // the ones that came later
        float dx = p[0] - g_tpPos[0], dy = p[1] - g_tpPos[1], dz = p[2] - g_tpPos[2];
        // lead 2026-11-06 (Chris: "it teleports me back 3 times when I try to walk"): only a fall counts. Walking or
        // sprinting away (8-9 m in 1.5 s) used to look like a failed teleport and pulled him back twice.
        (void)dx; (void)dz;
        if (dy < -250.f && g_settleTries++ < 2) {
            Event("you moved %.0f cm from the checkpoint after the teleport: again", sqrtf(dx * dx + dy * dy + dz * dz));
            g_teleportAt = now + 0.5;
        }
    }
    if (!g_gaugeOn || cpActive) {   // Battle Gauge off: LP1-style deaths, the gauge never drops (nor reaches 0 = mission failed); Forge9m: always in a Construct profile
        u8* im = Ptr(kInfoManager);
        int gauge = 0;
        if (im && Rd(im + kBattleGauge, &gauge)) {
            if (!g_gaugeHold) { g_gaugeHold = gauge < 1500 ? 1500 : gauge; Event("battle gauge off ([Rules] BattleGauge=0): held at %d", g_gaugeHold); }
            if (gauge < g_gaugeHold) {
                SafeWriteInt(im + kBattleGauge, g_gaugeHold);
                g_gaugeHolds++;
                Event("battle gauge %d -> %d (held: gauge off)", gauge, g_gaugeHold);
            }
        }
    }
    if (!cpEmpty) Lp1DemoFrame(dt);   // Cine 2026-11-03: cut-scenes step every stage frame (also dead / jumping / panel up: a death
                        // during a demo waited for a demo that waited for the hooks)
    if (g_dead || g_jump.active || g_panel) return;
    // Continue 2026-11-25 (s223-FL18, Play): LP1 runs no stage under its InterMission screen. Ours keeps the old stage
    // loaded behind it until START: no zones (h31's checkpoint fired 3 s in), no radio, no stage hooks meanwhile (the
    // game is paused too: ui_ingame.cpp). The next stage's load above still runs; zones start when the screen is gone.
    if (Lp1IntermissionNow().up) return;
    if (now - g_loadedAt < 0.5) return;
    { void Lp1MoveFrame(double); Lp1MoveFrame(now); }   // Ledge 2026-11-24: LP1 slopes / wire (lp1_move.cpp), before zones can stop the frame
    if (cpEmpty) {   // Forge9m 2026-12-22: Construct EMPTY: no zones, radio, data posts, bosses, clear; only the map's own hooks
        EachHook(g_st.name, [&](const Lp1StageHook* h) {
            if (!h->onFrame || !CProfileLp1HookAllowed(h->name)) return;
            double dk0 = DkSpikeOn() ? FtNowMs() : 0.0;
            h->onFrame(g_st.name.c_str(), now, dt);
            if (dk0 != 0.0) DkScopeNamed(h->name, FtNowMs() - dk0, "ours: lp1 hook ");
        });
        return;
    }
    const bool hintHold = Lp1HintHolding();   // LP1: SYS_EXPOSITION_NOW pauses sUnit lines 0..24 (events, NPCs, enemies); zones still fire

    bool stop = false;
    // CoopSync 2026-12-23 (step 3): a co-op host checks the zones for every player; a guest in the host's LP1 game
    // checks none: it runs the zones the host ran (Lp1MissionCoopApplyState), so each fires once for the team
    const int coop = Lp1CoopFast();   // 0 none, 1 host, 2 guest following a host
    if (coop == 1) FindOtherPlayers(me); else g_others.clear();
    if (coop != 2) {
        CheckZones(g_st.hit, me, p, &stop);
        if (!stop) CheckZones(g_st.set, me, p, &stop);
    }
    if (stop) return;
    if (hintHold) { if (ClearBit() && !g_cleared) EnterClear(now); return; }   // Hint 2026-11-24: radio, hooks, bosses wait for the hint
    WatchPosts();   // lead 2026-11-02: data post capture -> LP1's radio request (Mission 1: message 42)
    {   // Stage2 2026-11-07: LP1 stops at the first one shown, except "always" entries; "sets" requests a follow-up (mission 9)
        bool shown = false;
        for (auto& r : g_st.radio) {
            if (shown && !r.always) continue;
            if (RadioStep(r, dt, now - g_loadedAt < kRadioHoldAfterLoad)) { shown = true; if (r.sets >= 0) g_flags.mission[8] |= Bit(r.sets); }
        }
    }
    EachHook(g_st.name, [&](const Lp1StageHook* h) {
        if (!h->onFrame) return;
        double dk0 = DkSpikeOn() ? FtNowMs() : 0.0;  // DebugKit 2026-11-29: time per stage hook (spike watch)
        h->onFrame(g_st.name.c_str(), now, dt);
        if (dk0 != 0.0) DkScopeNamed(h->name, FtNowMs() - dk0, "ours: lp1 hook ");
    });
    WatchBosses(now);
    if (ClearBit() && !g_cleared) EnterClear(now);
}

// ---------------------------------------------------------------- door
static Json Words(const unsigned* w, int n) {
    Json a = Json::Array();
    for (int i = 0; i < n; i++) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", w[i]); a.push(Json(b)); }
    return a;
}
static Json ZoneJson(const Zone& z) {
    Json e = Json::Object();
    e["zone"] = z.Name();
    char b[16];
    _snprintf_s(b, _TRUNCATE, "0x%X", z.success); e["success"] = b;
    _snprintf_s(b, _TRUNCATE, "0x%X", z.check); e["check"] = b;
    Json c = Json::Array();
    for (int i = 0; i < 3; i++) c.push(Json((double)z.centre[i]));
    e["centre"] = c;
    e["inside"] = z.inside;
    e["fired"] = z.fired;
    e["fires"] = z.fires;
    if (z.msgNo >= 0) { _snprintf_s(b, _TRUNCATE, "%d:%d", z.msgKind, z.msgNo); e["msg"] = b; }
    if (z.hasJump) e["jump"] = z.jumpStage;
    if (z.hasCont) e["continue"] = true;
    if (!z.groups.empty()) {
        Json g = Json::Array();
        for (int x : z.groups) g.push(Json(x));
        e["groups"] = g;
        e["objctrl"] = z.objCtrl;
    }
    if (z.hasOp) { _snprintf_s(b, _TRUNCATE, "%d/%d/%d", z.op.ctrl, z.op.kind, z.op.no); e["flagop"] = b; }
    if (z.check & 0xC) e["gated"] = true;
    return e;
}

Json Lp1MissionJson(const std::string& what) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    InitOnce();
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    if (what == "flags") {
        j["global"] = Words(g_flags.global, 8);
        j["mission"] = Words(g_flags.mission, 16);
        Json o = Json::Object();
        for (auto& kv : g_flags.other) { char k[8], v[16]; _snprintf_s(k, _TRUNCATE, "%d", kv.first); _snprintf_s(v, _TRUNCATE, "0x%08X", kv.second); o[k] = v; }
        j["other"] = o;
        j["clear_bit"] = ClearBit();
        return j;
    }
    if (what == "zones") {
        Json a = Json::Array();
        for (auto& z : g_st.hit) a.push(ZoneJson(z));
        for (auto& z : g_st.set) a.push(ZoneJson(z));
        j["stage"] = g_st.name;
        j["zones"] = a;
        return j;
    }
    j["stage"] = g_loaded ? g_st.name : std::string("(none)");
    j["mission"] = g_missionNo;
    j["mission_name"] = g_st.missionName;
    j["areaset"] = g_prefixUsed ? "ours (LP2's inert)" : "LP2's (mission table not in front)";
    j["cleared"] = g_cleared && !g_profileClear && !Lp1DemoBusy();   // Cine 2026-11-03: the Action Report waits for the mission's closing cut-scenes; Forge9m: never for a Construct end
    j["profile_clear"] = g_profileClear;   // Forge9m 2026-12-22
    j["panel"] = g_panel;
    Json sp = Json::Array();
    for (int g : g_spawned) sp.push(Json(g));
    j["groups_awake"] = sp;
    Json dl = Json::Array();
    for (int g : g_deleted) dl.push(Json(g));
    j["groups_deleted"] = dl;
    Json spent = Json::Array();   // Flow4 2026-11-26: awake at the checkpoint of the last continue, not made again
    for (int g : g_spent) spent.push(Json(g));
    j["groups_spent"] = spent;
    Json rearmed = Json::Array();   // Flow5 2026-11-29: re-armed by LP1's table at the last continue (0x0065B050)
    for (int g : g_rearmedAtContinue) rearmed.push(Json(g));
    j["groups_rearmed"] = rearmed;
    Json cp = Json::Object();
    cp["valid"] = g_cp.valid;
    if (g_cp.valid) {
        cp["stage"] = g_cp.stage;
        cp["from"] = g_cp.from;
        Json p = Json::Array();
        for (int i = 0; i < 3; i++) p.push(Json((double)g_cp.pos[i]));
        cp["pos"] = p;
        cp["angle"] = (double)g_cp.angle;
    }
    j["checkpoint"] = cp;
    Json bs = Json::Array();
    for (auto& b : g_st.bosses) {
        Json e = Json::Object();
        e["class"] = b.cls; e["group"] = b.group; e["awake"] = g_spawned.count(b.group) != 0;
        e["seen_alive"] = b.seenAlive; e["alive"] = b.alive; e["down"] = b.down;
        if (b.standIn) {
            e["stand_in"] = b.standInCls;
            float p[3] = {}, life = -1.f;
            if (Rd(b.standIn + 0x30, &p[0]) && Rd(b.standIn + 0x34, &p[1]) && Rd(b.standIn + 0x38, &p[2])) {
                Json pj = Json::Array();
                for (int i = 0; i < 3; i++) pj.push(Json((double)p[i]));
                e["stand_in_pos"] = pj;
            }
            if (!b.down && SafeLife(b.standIn, &life)) e["stand_in_life"] = (double)life;
        } else if (!b.down) {   // the real boss: position, life, state of the first live unit
            u8* bu = nullptr;
            EachUnit([&](u8* u, int) { DWORD t = 0; if (!bu && Rd(u + 0x1C, &t) && (t & 0xFFFFFF00) == b.id && UnitGroup(u) == b.group && Alive(u)) bu = u; });
            if (bu) {
                float p[3] = {}, life = -1.f, lmax = 0.f;
                DWORD fl = 0;
                Rd(bu + 0x30, &p[0]); Rd(bu + 0x34, &p[1]); Rd(bu + 0x38, &p[2]); Rd(bu + 4, &fl); Rd(bu + 0x18D4, &lmax);
                Json pj = Json::Array();
                for (int i = 0; i < 3; i++) pj.push(Json((double)p[i]));
                e["pos"] = pj;
                if (SafeLife(bu, &life)) e["life"] = (double)life;
                e["life_max"] = (double)lmax;
                char hb[16]; _snprintf_s(hb, _TRUNCATE, "0x%X", fl & 0xFF); e["state"] = hb;
                char pb[16]; _snprintf_s(pb, _TRUNCATE, "%p", bu); e["unit"] = pb;
            }
        }
        bs.push(e);
    }
    j["bosses"] = bs;
    // live units per group the zones name (sPlanetUnit lines, unit +0xCD1): count + up to 3 positions / state bytes
    std::set<int> gs = g_spawned;
    for (auto& z : g_st.set) for (int g : z.groups) gs.insert(g);
    for (auto& z : g_st.hit) for (int g : z.groups) gs.insert(g);
    Json gu = Json::Object();
    std::map<int, Json> per;
    std::map<int, int> cnt;
    EachUnit([&](u8* u, int line) {
        int g = UnitGroup(u);
        if (!gs.count(g) || !Alive(u)) return;
        if (cnt[g]++ >= 3) return;
        float p[3] = {};
        Rd(u + 0x30, &p[0]); Rd(u + 0x34, &p[1]); Rd(u + 0x38, &p[2]);
        DWORD t = 0, fl = 0;
        Rd(u + 0x1C, &t); Rd(u + 4, &fl);
        char b[96];
        _snprintf_s(b, _TRUNCATE, "%08X line %d st %X at %.0f %.0f %.0f", t, line, fl & 0xFF, p[0], p[1], p[2]);
        per[g].push(Json(b));
    });
    for (int g : gs) {
        char k[8];
        _snprintf_s(k, _TRUNCATE, "%d", g);
        Json e = Json::Object();
        e["alive"] = cnt[g];
        e["sample"] = per[g].type == Json::Arr ? per[g] : Json::Array();
        gu[k] = e;
    }
    j["group_units"] = gu;
    j["battle_gauge"] = g_gaugeOn ? "on (LP2 rules)" : "off (held)";
    {
        u8* im = Ptr(kInfoManager);
        int gauge = 0;
        if (im && Rd(im + kBattleGauge, &gauge)) j["battle_gauge_value"] = gauge;
        j["battle_gauge_holds"] = g_gaugeHolds;
    }
    j["deaths"] = g_deaths;
    j["respawns"] = g_respawns;
    j["dead"] = g_dead;
    j["floor"] = g_floorNow;
    j["net_saves"] = g_netSaves;
    j["jump_pending"] = g_jump.active ? g_jump.stage : std::string();
    j["subtitle"] = g_curUntil ? g_cur.text : std::string();
    j["subtitle_key"] = g_curUntil ? g_cur.key : std::string();
    j["queued_subtitles"] = (int)g_subs.size();
    char b[16];
    _snprintf_s(b, _TRUNCATE, "0x%08X", g_flags.mission[8]);
    j["radio_bits"] = b;
    j["radio_pending"] = g_radioPend.msg;
    Json ev = Json::Array();
    for (auto& e : g_events) ev.push(Json(e));
    j["events"] = ev;
    return j;
}

// Doors 2026-11-25: lines logged after line number SINCE (count so far returned; lines before the kept 400 are gone)
unsigned Lp1MissionEventsSince(unsigned since, std::vector<std::string>* out) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    unsigned first = g_eventCount - (unsigned)g_eventsAll.size();
    if (out) for (unsigned i = since > first ? since : first; i < g_eventCount; i++) out->push_back(g_eventsAll[i - first]);
    return g_eventCount;
}

bool Lp1MissionFireNow(const std::string& zone, std::string* what, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_loaded) { *why = "no mission stage loaded"; return false; }
    if (zone.size() < 2 || (zone[0] != 'h' && zone[0] != 's')) { *why = "zone name: h<index> (trigger zone) or s<index> (spawn zone); door 'mission zones'"; return false; }
    int idx = atoi(zone.c_str() + 1);
    auto& list = zone[0] == 'h' ? g_st.hit : g_st.set;
    for (auto& z : list)
        if (z.index == idx) {
            Execute(z, "door");
            *what = z.Name() + " fired (SUCCESS 0x" + [&] { char b[16]; _snprintf_s(b, _TRUNCATE, "%X", z.success); return std::string(b); }() + "): " + g_lastEvent;
            return true;
        }
    *why = "no zone " + zone + " in " + g_st.name;
    return false;
}

bool Lp1MissionFlagNow(int kind, int no, int ctrl, unsigned* oldWord, unsigned* newWord, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (no < 0 || no > 31 || ctrl < 0 || ctrl > 2) { *why = "flag <kind> <no 0..31> <0 clear|1 set|2 toggle>"; return false; }
    *oldWord = *Word(kind);
    FlagRef f; f.kind = kind; f.no = no; f.ctrl = ctrl;
    FlagOp(f, "door");
    *newWord = *Word(kind);
    return true;
}

bool Lp1MissionWordNow(int kind, unsigned value, unsigned* oldWord, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    (void)why;
    *oldWord = *Word(kind);
    *Word(kind) = value;
    Event("door: flag word kind %d = 0x%08X (was 0x%08X)", kind, value, *oldWord);
    return true;
}

bool Lp1MissionReloadNow(std::string* what, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_stageName.empty()) { *why = "no LP1 stage"; return false; }
    StageData s;
    if (!LoadStage(g_stageName, &s, why)) return false;
    // keep the zones' runtime state by name
    auto keep = [](std::vector<Zone>& nw, const std::vector<Zone>& old) {
        for (auto& z : nw) for (auto& o : old) if (o.index == z.index) { z.fired = o.fired; z.fires = o.fires; z.passed = o.passed; z.inside = o.inside; }
    };
    keep(s.hit, g_st.hit);
    keep(s.set, g_st.set);
    for (auto& b : s.bosses) for (auto& o : g_st.bosses) if (o.group == b.group && o.id == b.id) b = o;
    g_st = s;
    g_loaded = true;
    *what = "reloaded lpc\\" + g_stageName + "\\mission.json (flags and zone state kept)";
    Event("%s", what->c_str());
    return true;
}

bool Lp1MissionDieNow(std::string* why) {
    u8* me = Me();
    if (!me) { *why = "not in gameplay"; return false; }
    if (MeCategory(me) != 1) { *why = "only on foot (the followed unit is not a human)"; return false; }
    if (!SafeSetLife(me, 0.f)) { *why = "setter faulted (caught)"; return false; }
    float life = 1.f;
    SafeLife(me, &life);
    if (life > 0.f) { *why = "life is still above 0 (god mode on? door 'cheat god off')"; return false; }
    Log("lp1 mission: door: your life set to 0");
    return true;
}

// Warp is called OUTSIDE g_lock here (these can run on the Present / pipe thread, and Warp's game-thread tick calls
// Lp1MissionPrefix while it holds Warp's lock: same lock order everywhere = no deadlock).
static int StageDec(const std::string& stage) {  // "s111" -> 111 (WarpToLp1 takes the name's digits)
    int code = (int)strtol(stage.c_str() + 1, nullptr, 16);
    return (code >> 8) * 100 + ((code >> 4) & 0xF) * 10 + (code & 0xF);
}

// test kills: every live unit of a group (or the bosses' groups, g = -1) gets life 0 through the game's setter (a real
// death: the setter calls the unit's vfunc +0x230); hard = vtable slot 12 kill instead (state 3, no death sequence)
static bool SafeKill12(u8* u) {
    Lp2LockSnap lp2snap1352;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((void(__fastcall*)(u8*, void*))(*(void***)u)[12])(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap1352, "mission.cpp:1352")) { return false; }
}
bool Lp1MissionKillGroupNow(int g, bool hard, std::string* what, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    std::set<int> groups;
    if (g >= 0) groups.insert(g);
    else for (auto& b : g_st.bosses) groups.insert(b.group);
    if (groups.empty()) { *why = "no boss in this stage"; return false; }
    u8* me = Me();
    int n = 0, failed = 0;
    std::vector<u8*> victims;
    std::set<u8*> standIns;
    if (g < 0) for (auto& b : g_st.bosses) if (b.standIn) standIns.insert(b.standIn);
    EachUnit([&](u8* u, int line) {
        if (standIns.count(u) && Alive(u)) { victims.push_back(u); return; }
        if (u == me || line == 13 || !groups.count(UnitGroup(u)) || !Alive(u)) return;
        u8 cat = 0;
        Rd(u + 0x1F, &cat);
        if (cat < 1 || cat > 3) return;   // humans, VS, Akrid only
        victims.push_back(u);
    });
    for (u8* u : victims) {
        bool ok = hard ? SafeKill12(u) : SafeSetLife(u, 0.f);
        if (ok) n++; else failed++;
    }
    char b[128];
    _snprintf_s(b, _TRUNCATE, "%d unit(s) of group(s)%s %s%s", n, [&] { std::string s; for (int x : groups) s += " " + std::to_string(x); return s; }().c_str(),
                hard ? "killed (slot 12)" : "life 0", failed ? " (some faulted)" : "");
    *what = b;
    Event("door: %s", b);
    return n > 0;
}

bool Lp1MissionRestartNow(std::string* why) {
    std::string stage;
    Checkpoint cp;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_cp.valid) { *why = "no checkpoint yet"; return false; }
        cp = g_cp;
        u8* im = Ptr(kInfoManager);   // an empty Battle Gauge would fail the reloaded area at once: refill it first
        int gauge = 0;
        if (im && Rd(im + kBattleGauge, &gauge) && gauge <= 0 && g_gaugeStart > 0) {
            SafeWriteInt(im + kBattleGauge, g_gaugeStart);
            Event("battle gauge was %d: refilled to %d for the restart", gauge, g_gaugeStart);
        }
    }
    if (!WarpToLp1(StageDec(cp.stage), why)) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_flags = cp.flags;
    g_cleared = g_panel = false;
    g_jump.active = true;
    g_jump.stage = cp.stage;
    memcpy(g_jump.pos, cp.pos, 12);
    g_jump.angle = cp.angle;
    g_jump.hasPos = true;
    g_jump.at = Now();
    g_jump.why = "restart from " + cp.from;
    g_loadExits = ~0u;   // the same stage reloads: treat it as a fresh load
    Event("restart from checkpoint %s (%s): flags restored, reloading", cp.from.c_str(), cp.stage.c_str());
    return true;
}

// Continue 2026-11-25: LP1's MISSION FAILED > Restart ("Restart the mission from the beginning": LP1 result 4, the
// mission's flow rows again) and the pause menu's RESTART MISSION on LP1 stages. The mission's first stage, with the
// checkpoint forgotten, so the load counts as a mission start (flags, checkpoint and gauge reset) and not as a retry
// (a reload of the same stage used to go back to the checkpoint, e.g. s223 past h31).
int Lp1MissionLoadKind() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_loaded ? g_loadKind : 0; }   // Loadout1 2026-12-08
double Lp1MissionLoadedAt() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_loaded ? g_loadedAt : 0.0; }   // Continue 2026-11-25

bool Lp1MissionRestartMissionNow(std::string* why) {
    std::string first;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_loaded) { *why = "no LP1 stage loaded"; return false; }
        if (g_st.firstOfMission) first = g_st.name;
        else {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((g_gameDir + L"\\nativePC\\lpc\\s*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || wcslen(fd.cFileName) != 4) continue;
                    char n[8] = {};
                    for (int i = 0; i < 4; i++) n[i] = (char)fd.cFileName[i];
                    StageData sd;
                    std::string w;
                    if (LoadStage(n, &sd, &w) && sd.mission == g_st.mission && sd.firstOfMission) { first = n; break; }
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
        if (first.empty()) { *why = "no first stage found for mission " + std::to_string(g_st.mission); return false; }
    }
    if (!WarpToLp1(StageDec(first), why)) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_cp = Checkpoint();
    g_jump.active = false;
    g_cleared = g_panel = false;
    g_missionNo = -1;   // the load is a mission start: flags, checkpoint, gauge
    Event("restart mission %d from its first stage %s: flags and checkpoint reset, loading", g_st.mission, first.c_str());
    return true;
}

// Flow4 2026-11-26: door "mission fresh". A warp to the stage you are on goes back to its checkpoint (a retry, LP1's
// continue rules); after a test that left s223's checkpoint at h31 (13/23 carried) the next scenario's "fresh" s223
// came up with the doors shut and no h30. This forgets the checkpoint and the mission, so the next LP1 load (any
// stage) is a mission start: flags, checkpoint and gauge reset, as after a warp from another mission.
bool Lp1MissionBadCheckpoint(float x, float y, float z) {   // Mods1 2026-12-24: door "mission badcp x y z" (test)
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_cp.valid) return false;
    g_cp.pos[0] = x; g_cp.pos[1] = y; g_cp.pos[2] = z;
    Event("test: checkpoint %s moved to %.0f %.0f %.0f", g_cp.from.c_str(), x, y, z);
    return true;
}
void Lp1MissionForget() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_cp = Checkpoint();
    g_jump.active = false;
    g_missionNo = -1;
    Event("mission forgotten (door 'mission fresh'): the next LP1 load is a mission start");
}

bool Lp1MissionNextNow(std::string* why) {
    std::string next, mission;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_cleared) { *why = "the mission isn't cleared"; return false; }
        if (g_st.nextStage.empty()) { *why = "no next mission"; return false; }
        next = g_st.nextStage;
        mission = g_st.nextMission;
    }
    if (!WarpToLp1(StageDec(next), why)) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_panel = false;
    Event("on to %s (%s)", mission.c_str(), next.c_str());
    return true;
}

void Lp1MissionClosePanel() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_panel) Event("clear panel closed (staying in %s)", g_st.name.c_str());
    g_panel = false;
}

bool Lp1MissionSayNow(int kind, int no, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    char key[24];
    _snprintf_s(key, _TRUNCATE, "%d:%d", kind, no);
    if (!g_st.msgs.count(key)) { *why = std::string("message ") + key + " is not in this stage's mission.json"; return false; }
    Show(kind, no, "door");
    return true;
}

// ================================================================ drawing (Present thread)
static bool Focused() {
    HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}

bool Lp1MissionOverlayWanted() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    return g_on && (g_curUntil != 0 || g_panel || Lp1ExtraOverlayWanted() || Lp1DemoOverlayWanted());   // Script3 2026-11-03: + LP1 HUD prompt; Cine 2026-11-03: + cut-scene
}

void Lp1MissionDraw() {
    if (Lp1IntermissionNow().up) { Lp1DemoScreenUp(); return; }   // Flow 2026-11-24: nothing of the stage (radio line, prompts) over the InterMission screen; Cine5 2026-11-25: ends a held black
    const bool covered = Lp1RadioCovered();   // HudFeel 2026-12-02 (m01-HU10): no radio line / HUD prompt over our menus
    Lp1DemoDraw(covered);   // Cine 2026-11-03: LP1 cut-scene subtitles / fades (lp1_demo.cpp; own lock, no mission lock); Roar7: not over our menus
    std::string text, panel;
    bool showPanel, armed = false;
    int speaker = -1;   // Callsign 2026-11-05: the caller (lp1_radio_ui.cpp)
    std::string subKey;   // HudFeel 2026-12-02: which message (LP1's window opens / CALL per message)
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_on) return;
        if (!g_panel && !covered) {   // Script3 2026-11-03: LP1 HUD prompt (lp1_s223_extra.cpp; atomic state, no lock)
            ImDrawList* fg = ImGui::GetForegroundDrawList();   // Cine2 2026-11-08: faded out in cut-scenes
            int v0 = fg->VtxBuffer.Size;
            Lp1ExtraDraw();
            ui::CutsceneFadeVerts(fg, v0, ui::CutsceneHudAlpha());   // Cine2 2026-11-08
        }
        if (g_curUntil && !covered) { text = g_cur.text; speaker = g_cur.speaker; subKey = g_cur.key; }   // Callsign 2026-11-05: + speaker
        showPanel = g_panel;
        panel = g_panelText;
        armed = Now() - g_clearedAt > 1.0;   // lead 2026-11-02: no Enter in the panel's first second
    }
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float scale = H / 1080.f;
    const ImU32 orange = IM_COL32(255, 122, 26, 255), ice = IM_COL32(232, 242, 250, 255);   // Callsign 2026-11-05: steel moved to lp1_radio_ui.cpp
    if (!text.empty()) Lp1RadioDraw(text, speaker, subKey);   // Callsign 2026-11-05: the line with the caller's name (lp1_radio_ui.cpp)
    if (showPanel) {
        std::string title = panel, hint;
        size_t bar = panel.find('|');
        if (bar != std::string::npos) { title = panel.substr(0, bar); hint = panel.substr(bar + 1); }
        ImFont* tf = ui::GetFont(ui::Font::Title);
        ImFont* hf = ui::GetFont(ui::Font::Body);
        float fs = tf == font ? 56.f * scale : ui::FontSize(ui::Font::Title), hs = hf == font ? 22.f * scale : ui::FontSize(ui::Font::Body);
        ImVec2 tsz = tf->CalcTextSizeA(fs, FLT_MAX, 0.f, title.c_str());
        ImVec2 hsz = hf->CalcTextSizeA(hs, FLT_MAX, 0.f, hint.c_str());
        float bw = (tsz.x > hsz.x ? tsz.x : hsz.x) + 80.f * scale, bh = tsz.y + hsz.y + 70.f * scale;
        ImVec2 a(W * 0.5f - bw * 0.5f, H * 0.38f - bh * 0.5f), b(a.x + bw, a.y + bh);
        dl->AddRectFilled(a, b, IM_COL32(10, 13, 17, 225), 8.f * scale);
        dl->AddRect(a, b, orange, 8.f * scale, 0, 2.f * scale);
        dl->AddText(tf, fs, ImVec2(W * 0.5f - tsz.x * 0.5f, a.y + 22.f * scale), orange, title.c_str());
        dl->AddText(hf, hs, ImVec2(W * 0.5f - hsz.x * 0.5f, a.y + 34.f * scale + tsz.y), ice, hint.c_str());
        // keys (game window in front): Enter = next mission, Backspace = stay
        // lead 2026-11-02: a key already held when the panel opens (or pressed in its first second) does nothing: a
        // fresh press after that is needed, so Enter can't skip ahead by accident
        static bool enterWas, backWas;
        bool enter = Focused() && (GetAsyncKeyState(VK_RETURN) & 0x8000), back = Focused() && (GetAsyncKeyState(VK_BACK) & 0x8000);
        if (!armed) { enter = back = true; }
        if (enter && !enterWas) { std::string why; if (!Lp1MissionNextNow(&why)) Log("lp1 mission: next mission: %s", why.c_str()); }
        if (back && !backWas) Lp1MissionClosePanel();
        enterWas = enter; backWas = back;
    }
}

void Lp1MissionPanel() {
    if (!ImGui::CollapsingHeader("LP1 mission (Forge)")) return;
    Json s = Lp1MissionJson("status");
    bool on = s.flag("on");
    if (ImGui::Checkbox("Mission logic ([LP1Test] Mission; applies from the next warp)", &on)) Lp1MissionSetOn(on);
    ImGui::Text("stage %s   mission %s   AreaSet: %s", s.str("stage").c_str(), s.str("mission").c_str(), s.str("areaset").c_str());
    if (const Json* cp = s.get("checkpoint"); cp && cp->flag("valid")) ImGui::Text("checkpoint: %s (%s)", cp->str("from").c_str(), cp->str("stage").c_str());
    ImGui::Text("deaths %s  respawns %s  cleared %s", s.str("deaths").c_str(), s.str("respawns").c_str(), s.flag("cleared") ? "yes" : "no");
    if (ImGui::Button("Restart from checkpoint")) { std::string why; if (!Lp1MissionRestartNow(&why)) Log("lp1 mission: restart: %s", why.c_str()); }
    ImGui::SameLine();
    if (ImGui::Button("Clear mission (test)")) { std::lock_guard<std::recursive_mutex> l(g_lock); g_flags.mission[7] |= 1u; Event("F11: mission clear bit set"); }
    if (const Json* ev = s.get("events"))
        for (size_t i = ev->a.size() > 8 ? ev->a.size() - 8 : 0; i < ev->a.size(); i++) ImGui::TextDisabled("%s", ev->a[i].s.c_str());
}

// Vista 2026-11-02: the bosses alive now (units + LP1 class names), for the HUD boss bar. Any thread; units may die
// right after (read them under __try).
int Lp1MissionBosses(void** units, const char** names, int max) {
    int n = g_bossCount;
    if (!Lp1MissionOn()) return 0;
    int k = 0;
    for (int i = 0; i < n && i < 4 && k < max; i++) if (g_bossUnit[i]) { units[k] = g_bossUnit[i]; names[k] = g_bossName[i]; k++; }
    return k;
}
// ================================================================ extension API (lead, 2026-11-02; mission.h)
void Lp1MissionAddHook(const Lp1StageHook* hook) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto* h : g_hooks) if (h == hook) return;
    g_hooks.push_back(hook);
    Log("lp1 mission: hook '%s' (%s)", hook->name, hook->stage ? hook->stage : "every stage");
}
unsigned Lp1MissionWord(int kind) { std::lock_guard<std::recursive_mutex> l(g_lock); return *Word(kind); }
bool Lp1MissionTest(int kind, int no) { std::lock_guard<std::recursive_mutex> l(g_lock); return (*Word(kind) & Bit(no)) != 0; }
void Lp1MissionFlag(int kind, int no, int ctrl, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    FlagRef f; f.kind = kind; f.no = no; f.ctrl = ctrl;
    unsigned before = *Word(kind);
    unsigned after = ctrl == 0 ? before & ~Bit(no) : ctrl == 1 ? before | Bit(no) : before ^ Bit(no);
    if (after != before) FlagOp(f, who && *who ? who : "hook");   // no log line for a no-op (hooks set flags every frame)
}
void Lp1MissionLog(const char* fmt, ...) {
    char b[480];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Event("%s", b);
}
void Lp1MissionWake(int group, const char* who) { std::lock_guard<std::recursive_mutex> l(g_lock); if (g_loaded) Spawn(group, who && *who ? who : "hook"); }
void Lp1MissionDelete(int group, int ctrl, const char* who) { std::lock_guard<std::recursive_mutex> l(g_lock); if (g_loaded) Despawn(group, ctrl ? ctrl : 1, who && *who ? who : "hook"); }
int Lp1MissionPages(int kind, int no, float* firstSeconds) {   // Sound 2026-11-24 (lp1_voice.cpp's clicks)
    std::lock_guard<std::recursive_mutex> l(g_lock);
    char key[24];
    _snprintf_s(key, _TRUNCATE, "%d:%d", kind, no);
    auto it = g_st.msgs.find(key);
    if (it == g_st.msgs.end() || it->second.pages.empty()) return 0;
    if (firstSeconds) *firstSeconds = it->second.pages[0].seconds * Lp1RadioPageScale();
    return (int)it->second.pages.size();
}
void Lp1MissionShowMessage(int kind, int no, const char* who) { std::lock_guard<std::recursive_mutex> l(g_lock); Show(kind, no, who && *who ? who : "hook"); }
void Lp1MissionRequestClear(const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_flags.mission[7] & 1u) return;
    g_flags.mission[7] |= 1u;
    Event("%s: mission [7] bit 0x1 (requestMissionClear)", who && *who ? who : "hook");
}
std::string Lp1TableStage() { return StageFromTables(Lp1CurrentTable()); }
std::string Lp1MissionStage() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_loaded ? g_st.name : std::string(); }
int Lp1MissionNumber() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_loaded ? g_st.mission : -1; }
std::string Lp1MissionNextStage() { std::lock_guard<std::recursive_mutex> l(g_lock); return g_loaded && g_st.lastOfMission ? g_st.nextStage : std::string(); }   // Roar6 2026-12-23
void* Lp1MissionPlayer() { return Me(); }
int Lp1MissionRespawns() { return g_respawns; }   // Roar7 2026-12-23 (lp1_loadout.cpp: LP2's respawn gets the Retry's set)

// ---------------------------------------------------------------- co-op (CoopSync 2026-12-23)
// The host's load decision state goes with its stage order (lp1_coop.cpp), so a guest's OnStageLoaded decides the same
// way (mission start / jump / retry, the flags carried, the checkpoint): "key=value" lines, numbers in hex.
static std::string HexWords(const unsigned* w, int n) { std::string s; char b[12]; for (int i = 0; i < n; i++) { _snprintf_s(b, _TRUNCATE, "%s%x", i ? "," : "", w[i]); s += b; } return s; }
static void ReadWords(const std::string& v, unsigned* w, int n) { const char* p = v.c_str(); for (int i = 0; i < n && *p; i++) { w[i] = strtoul(p, (char**)&p, 16); if (*p == ',') p++; } }
static std::string Fl(float f) { char b[32]; _snprintf_s(b, _TRUNCATE, "%.3f", f); return b; }

std::string Lp1MissionCoopState() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    std::string s;
    auto kv = [&](const char* k, const std::string& v) { s += std::string("m.") + k + "=" + v + "\n"; };
    kv("mission", std::to_string(g_missionNo));
    kv("cleared", g_cleared ? "1" : "0");
    kv("global", HexWords(g_flags.global, 8));
    kv("flags", HexWords(g_flags.mission, 16));
    kv("cp", g_cp.valid ? "1" : "0");
    if (g_cp.valid) {
        kv("cp.stage", g_cp.stage);
        kv("cp.from", g_cp.from);
        kv("cp.pos", Fl(g_cp.pos[0]) + "," + Fl(g_cp.pos[1]) + "," + Fl(g_cp.pos[2]) + "," + Fl(g_cp.angle));
        kv("cp.global", HexWords(g_cp.flags.global, 8));
        kv("cp.flags", HexWords(g_cp.flags.mission, 16));
        std::string w;
        for (int g : g_cp.woken) w += (w.empty() ? "" : ",") + std::to_string(g);
        kv("cp.woken", w);
    }
    kv("jump", g_jump.active ? "1" : "0");
    if (g_jump.active) {
        kv("jump.stage", g_jump.stage);
        kv("jump.pos", Fl(g_jump.pos[0]) + "," + Fl(g_jump.pos[1]) + "," + Fl(g_jump.pos[2]) + "," + Fl(g_jump.angle));
        kv("jump.haspos", g_jump.hasPos ? "1" : "0");
        kv("jump.keep", g_jump.keep ? "1" : "0");
        kv("jump.why", g_jump.why);
    }
    return s;
}

void Lp1MissionCoopApply(const std::map<std::string, std::string>& m, const char* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    auto get = [&](const char* k) { auto it = m.find(std::string("m.") + k); return it == m.end() ? std::string() : it->second; };
    auto pos = [](const std::string& v, float* p, float* a) { sscanf_s(v.c_str(), "%f,%f,%f,%f", &p[0], &p[1], &p[2], a); };
    if (get("mission").empty()) return;
    g_missionNo = atoi(get("mission").c_str());
    g_cleared = get("cleared") == "1";
    g_panel = false;
    ReadWords(get("global"), g_flags.global, 8);
    ReadWords(get("flags"), g_flags.mission, 16);
    g_cp = Checkpoint();
    if (get("cp") == "1") {
        g_cp.valid = true;
        g_cp.stage = get("cp.stage");
        g_cp.from = get("cp.from");
        pos(get("cp.pos"), g_cp.pos, &g_cp.angle);
        ReadWords(get("cp.global"), g_cp.flags.global, 8);
        ReadWords(get("cp.flags"), g_cp.flags.mission, 16);
        std::string w = get("cp.woken");
        for (const char* p = w.c_str(); *p;) { g_cp.woken.insert((int)strtol(p, (char**)&p, 10)); if (*p == ',') p++; else break; }
    }
    g_jump = Jump();
    if (get("jump") == "1") {
        g_jump.active = true;
        g_jump.stage = get("jump.stage");
        pos(get("jump.pos"), g_jump.pos, &g_jump.angle);
        g_jump.hasPos = get("jump.haspos") == "1";
        g_jump.at = Now();
        g_jump.why = get("jump.why");
        if (get("jump.keep") == "1") {   // Mods1 2026-12-24: near the host you keep your own place, further off you go next to him
            float host[3] = {g_jump.pos[0], g_jump.pos[1], g_jump.pos[2]}, mine[3];
            const float ha = g_jump.angle;
            g_jump.keep = true;
            if (MePos(Me(), mine) && Dist(mine, host) <= kNear) { JumpKeepPlace(); Event("co-op: you stay where you are (%.0f m from the host)", Dist(mine, host) / 100.f); }
            else {   // no floor check: this is still the old stage
                static int s_n = (int)(GetCurrentProcessId() % 3);
                float a = (ha + 135.f + 45.f * s_n) * 3.14159265f / 180.f;
                g_jump.pos[0] = host[0] + sinf(a) * 100.f; g_jump.pos[2] = host[2] + cosf(a) * 100.f; g_jump.pos[1] = host[1] + 10.f;
                Event("co-op: you go next to the host");
            }
        }
    }
    Event("co-op: the host's mission state for %s: mission %d, checkpoint %s, jump %s", why, g_missionNo,
          g_cp.valid ? g_cp.from.c_str() : "none", g_jump.active ? g_jump.why.c_str() : "none");
}

// CoopSync 2026-12-23 (step 2): the host's mission clear for its guests. Cleared = the clear reached this stage's mission
// code (g_cleared; a Construct end doesn't count); the guest's clear sets the same bit LP1's clear sets (mission [15]
// bit 31, as door "mission clear"), so everything after it (Action Report, demos, InterMission, LP1 voice) runs as solo.
bool Lp1MissionCoopCleared(int* mission, std::string* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_loaded) return false;
    if (mission) *mission = g_st.mission;
    if (stage) *stage = g_st.name;
    return g_cleared && !g_profileClear;
}
bool Lp1MissionCoopClear(const char* why, std::string* err) {
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_loaded) { if (err) *err = "no LP1 stage loaded"; return false; }
        if (g_cleared) return true;
    }
    unsigned o = 0, n = 0;
    std::string w;
    if (!Lp1MissionFlagNow(15, 31, 1, &o, &n, &w)) { if (err) *err = w; return false; }
    Event("co-op: the host cleared the mission (%s): the clear here too", why);
    return true;
}

// CoopSync 2026-12-23 (step 3): the host's live mission state for its guests, full every time (a guest that loads late,
// comes back or missed a change ends up the same): stage, flags (global / mission / other), the zone executions (count +
// the last 32, which a guest runs once: messages, radio, groups), awake groups, checkpoint, doors. "s.key=value" lines.
std::string Lp1MissionCoopLive() {
    std::string doors = Lp1DoorStatesText();
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_loaded) return std::string();
    std::string s;
    auto kv = [&](const char* k, const std::string& v) { s += std::string("s.") + k + "=" + v + "\n"; };
    kv("stage", g_st.name);
    kv("age", std::to_string((int)(Now() - g_loadedAt)));   // seconds since the host's load (a late joiner replays nothing)
    kv("global", HexWords(g_flags.global, 8));
    kv("flags", HexWords(g_flags.mission, 16));
    std::string o;
    for (auto& e : g_flags.other) { char b[32]; _snprintf_s(b, _TRUNCATE, "%s%d:%08X", o.empty() ? "" : ",", e.first, e.second); o += b; }
    kv("other", o);
    kv("zev", std::to_string(g_zev));
    std::string zl;
    for (auto& z : g_zevList) zl += (zl.empty() ? "" : ",") + z;
    kv("zevl", zl);
    std::string aw;
    for (int g : g_spawned) aw += (aw.empty() ? "" : ",") + std::to_string(g);
    kv("awake", aw);
    if (g_cp.valid) kv("cp", g_cp.stage + "|" + g_cp.from + "|" + Fl(g_cp.pos[0]) + "," + Fl(g_cp.pos[1]) + "," + Fl(g_cp.pos[2]) + "," + Fl(g_cp.angle));
    kv("doors", doors);
    return s;
}

namespace { unsigned g_zevApplied; std::string g_zevStage; }
int Lp1MissionCoopApplyLive(const std::map<std::string, std::string>& m, std::string* what) {
    auto get = [&](const char* k) { auto it = m.find(std::string("s.") + k); return it == m.end() ? std::string() : it->second; };
    int changes = 0;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (!g_loaded || get("stage") != g_st.name || g_dead) return 0;
        // 1. the host's zone executions this guest hasn't run: run them once (messages, radio, groups, flag ops)
        unsigned zev = (unsigned)strtoul(get("zev").c_str(), nullptr, 10);
        if (g_zevStage != g_st.name + "@" + std::to_string(g_loadedAt)) {   // a new load of ours
            g_zevStage = g_st.name + "@" + std::to_string(g_loadedAt);
            // both start together (LP2's area-start sync): what the host ran so far, run here too; a guest that comes in
            // later (rejoin) takes the host's flags / groups / checkpoint instead of replaying old messages
            g_zevApplied = Now() - g_loadedAt < 15.0 && atoi(get("age").c_str()) < 25 ? 0 : zev;
        }
        if (zev > g_zevApplied) {
            std::vector<std::string> list;
            std::string zl = get("zevl");
            for (size_t i = 0; i < zl.size();) { size_t e = zl.find(',', i); if (e == std::string::npos) e = zl.size(); list.push_back(zl.substr(i, e - i)); i = e + 1; }
            size_t n = zev - g_zevApplied;
            if (n > list.size()) n = list.size();   // more than 32 behind: the flags below carry the rest
            for (size_t i = list.size() - n; i < list.size(); i++) {
                for (auto* zs : {&g_st.hit, &g_st.set})
                    for (auto& z : *zs) if (z.Name() == list[i]) { t_hostZone = true; Execute(z, "the host's"); t_hostZone = false; changes++; }
            }
            g_zevApplied = zev;
        }
        // 2. flags: the host's (after its zones, so a guest's own changes never stay apart)
        unsigned gw[8] = {}, mw[16] = {};
        ReadWords(get("global"), gw, 8);
        ReadWords(get("flags"), mw, 16);
        if (memcmp(gw, g_flags.global, sizeof(gw)) || memcmp(mw, g_flags.mission, sizeof(mw))) {
            memcpy(g_flags.global, gw, sizeof(gw));
            memcpy(g_flags.mission, mw, sizeof(mw));
            changes++;
        }
        std::map<int, unsigned> other;
        std::string o = get("other");
        for (const char* p = o.c_str(); *p;) {
            int k = (int)strtol(p, (char**)&p, 10);
            if (*p != ':') break;
            unsigned v = (unsigned)strtoul(p + 1, (char**)&p, 16);
            other[k] = v;
            if (*p == ',') p++; else break;
        }
        if (other != g_flags.other) { g_flags.other = other; changes++; }
        // 3. groups the host has awake (a late or missed wake)
        std::string aw = get("awake");
        for (const char* p = aw.c_str(); *p;) {
            int g = (int)strtol(p, (char**)&p, 10);
            if (!g_spawned.count(g)) { t_hostZone = true; Spawn(g, "the host's group (co-op)"); t_hostZone = false; changes++; }
            if (*p == ',') p++; else break;
        }
        // 4. the checkpoint
        std::string cp = get("cp");
        if (!cp.empty()) {
            size_t a = cp.find('|'), b = cp.find('|', a + 1);
            if (a != std::string::npos && b != std::string::npos) {
                std::string st = cp.substr(0, a), from = cp.substr(a + 1, b - a - 1);
                if (!g_cp.valid || g_cp.stage != st || g_cp.from != from) {
                    g_cp.valid = true;
                    g_cp.stage = st;
                    g_cp.from = from;
                    sscanf_s(cp.c_str() + b + 1, "%f,%f,%f,%f", &g_cp.pos[0], &g_cp.pos[1], &g_cp.pos[2], &g_cp.angle);
                    g_cp.flags = g_flags;
                    g_cp.woken = g_spawned;
                    Event("co-op: the host's checkpoint %s (%s)", from.c_str(), st.c_str());
                    changes++;
                }
            }
        }
    }
    // 5. doors the host opened (outside our lock: the doors have their own)
    int opened = Lp1DoorFollowHost(get("doors"));
    if (what && (changes || opened)) *what = std::to_string(changes) + " change(s), " + std::to_string(opened) + " door(s)";
    return changes + opened;
}
