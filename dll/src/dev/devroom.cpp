// The dev room and its door commands (Lab, 2026-11-03). Notes: notes\dev-room.md; data: work\lp1-port\dev_room.py.
//
// The room is an LP1-style "stage" on aArea_1_08: lpc\redirect_devlight_<preset>.txt (light) in front of
// lpc\redirect_dev.txt (the room), loaded through the Warp API like any LP1 table set (1-2 s from gameplay, direct
// start from the title). The table names never contain "_sNNN", so the LP1 mission runtime / weather / scenery code
// sees no stage there. Nothing here runs unless the door is on ([Dev] Door=1) and a command is sent; DevRoomFrame
// only does work while 'party off' is in force or a 'dev light' reload waits to put you back.
//
// Door (all changes are gatekeeper jobs: logged, claimable, undoable where it makes sense):
//   dev room [preset]          load the room (preset: neutral (default), lp2, 223, 104, 111 = LP1 stage looks)
//   dev light <preset>         reload with another light preset and put you back where you stood
//   dev pose <name> [m] | off | list   free-camera poses: front / back / left / right / side / top of your
//                              character (any stage; [m] = distance), or a fixed pose of the room (lpc\dev\devroom.txt)
//   dev stand                  put your character on the model stand (then dev pose front / side / back / top)
//   dev hold on|off            freeze your character (pose and facing kept): the player-relative and stand-* poses
//                              do it themselves (in its ready stance it turns to the camera's direction); pose off lets go
//   dev clear                  remove units spawned through the door (in the room also every group-127 unit:
//                              F11 spawns), with their controllers
//   dev time pause|resume|<x>  LP2's own pause (0x00F29700 / 0x00F299D0, offline) / sMain::mGlobalSpeed (+0x74)
//   dev weapon <class|nick>    a weapon into your hands (= give)
//   dev status                 read: loaded?, preset, pads, poses, party, spawned
//   party off|on|status        AI partners parked (moved 200 m below where they stood and frozen: their unit and
//                              uCtrlPlayer lose the move bit 0x400, sUnit::vfunc_08 0x004A1520 then skips them) /
//                              brought back next to you. Sticky: partners of the next level are parked too. Any stage.
//   spawn <class> <pad|here>   (door.cpp) at a named pad of the room / 3 m in front of you
#include "../door/door_internal.h"
#include "devroom.h"
#include "warp.h"
#include "freecam.h"
#include "spawn.h"
#include "shotcam.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../liveunit.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>

namespace {

typedef unsigned char u8;

constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr DWORD kMain = 0x018D08AC;      // g_sMain (sPlanetMain)
constexpr int kLinePlCtrl = 12, kLinePlChar = 13, kLineControl = 22;
constexpr DWORD kMoveBit = 0x400;        // cUnit flags +4: move (vfunc +0x18) runs only with state 2 and this bit
constexpr float kParkDrop = 20000.f;     // 200 m below where the partner stood (inside the Havok broadphase)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((u8)c); return s; }

std::wstring Wide(const std::string& s) {
    wchar_t w[1024];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 1024);
    return w;
}
bool FileExists(const std::string& rel) {  // relative to nativePC
    return GetFileAttributesW((g_gameDir + L"\\nativePC\\" + Wide(rel)).c_str()) != INVALID_FILE_ATTRIBUTES;
}

// ---------------------------------------------------------------- lpc\dev\devroom.txt (pads, poses, presets)
struct Pose { float eye[3], target[3], fov; };
struct Layout {
    std::map<std::string, std::vector<float>> pads;
    std::map<std::string, Pose> poses;
    std::vector<std::string> presets;
    float start[3] = {};
    FILETIME stamp = {};
    bool ok = false;
};
std::mutex g_layoutLock;
Layout g_layout;

Layout ReadLayout() {
    std::lock_guard<std::mutex> l(g_layoutLock);
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\dev\\devroom.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { g_layout = Layout(); return g_layout; }
    if (g_layout.ok && CompareFileTime(&fa.ftLastWriteTime, &g_layout.stamp) == 0) return g_layout;
    Layout L;
    L.stamp = fa.ftLastWriteTime;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            char kind[32] = {}, name[64] = {};
            float v[7] = {};
            if (line[0] == '#') continue;
            int n = sscanf_s(line, "%31s %63s %f %f %f %f %f %f %f", kind, (unsigned)sizeof(kind), name, (unsigned)sizeof(name),
                             &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
            std::string k = kind;
            if (k == "pad" && n >= 5) L.pads[Lower(name)] = {v[0], v[1], v[2]};
            else if (k == "pose" && n >= 9) L.poses[Lower(name)] = Pose{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, n >= 9 ? v[6] : 0.f};
            else if (k == "preset" && n >= 2) L.presets.push_back(Lower(name));
            else if (k == "start") {
                float s[3] = {};
                if (sscanf_s(line, "%*s %f %f %f", &s[0], &s[1], &s[2]) == 3) memcpy(L.start, s, sizeof(s));
            }
        }
        fclose(f);
        L.ok = true;
    }
    g_layout = L;
    return L;
}

std::string g_preset;  // last preset loaded through us

std::string DefaultPreset() {
    if (!g_preset.empty()) return g_preset;
    wchar_t w[64] = {};
    GetPrivateProfileStringW(L"Dev", L"DevRoomLight", L"neutral", w, 64, (g_gameDir + L"\\LPC.ini").c_str());
    char a[64] = {};
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, 64, nullptr, nullptr);
    return Lower(a);
}

// ---------------------------------------------------------------- units
u8* LineFirst(int line) {
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (su) Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    return u;
}
template <class F> void EachOnLine(int line, F f) {
    u8* u = LineFirst(line);
    for (int n = 0; u && n < 8192; n++) {
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        if (!f(u)) return;
        u = next;
    }
}
bool OnLine(int line, u8* unit) {
    bool found = false;
    EachOnLine(line, [&](u8* u) { if (u == unit) { found = true; return false; } return true; });
    return found;
}
bool Alive(u8* u) { DWORD f = 0; return Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2); }
u8* ControllerOf(u8* unit, int line) {  // uControl: the driven unit at +0x40 (uCtrlPlayer, uCtrlEnemy)
    u8* found = nullptr;
    EachOnLine(line, [&](u8* c) { u8* m = nullptr; if (Rd(c + 0x40, &m) && m == unit) { found = c; return false; } return true; });
    return found;
}
const char* ClassOf(u8* obj) {
    Lp2LockSnap lp2snap150;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = u8*(__fastcall*)(void*, void*);
        u8* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap150, "devroom.cpp:150")) { return "?"; }
}
bool PosOf(u8* u, float p[3]) {
    __try { memcpy(p, u + 0x30, 12); return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetPos(u8* u, const float p[3]) {
    __try { memcpy(u + 0x30, p, 12); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetMove(u8* u, bool on) {
    DWORD f = 0;
    if (!u || !Rd(u + 4, &f)) return false;
    return Wr(u + 4, on ? (f | kMoveBit) : (f & ~kMoveBit));
}
// your heading from the unit's quaternion (+0x40), as dev\spawn.cpp SpawnAheadPos
void Facing(u8* u, float fwd[3]) {
    float q[4] = {0, 0, 0, 1};
    __try { memcpy(q, u + 0x40, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    float fx = 2.f * (q[0] * q[2] + q[3] * q[1]), fz = 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]);
    float l = sqrtf(fx * fx + fz * fz);
    if (l < 1e-4f) { fx = 0.f; fz = 1.f; l = 1.f; }
    fwd[0] = fx / l; fwd[1] = 0.f; fwd[2] = fz / l;
}

// ---------------------------------------------------------------- party off / on
struct Parked { u8* unit; u8* ctrl; float home[3]; float park[3]; int frames; bool frozen; std::string cls; };
std::vector<Parked> g_parked;
bool g_partyOff;
unsigned g_partyExits = ~0u;
double g_loadedAt;
LiveUnit g_myHuman; // the last on-foot character the camera followed (never parked); LiveUnit 2026-11-30: not a new
                    // stage's unit that got its address
std::string g_partyLog;

void ParkNew(u8* me) {
    EachOnLine(kLinePlChar, [&](u8* u) {
        if (u == me || g_myHuman.is(u) || !Alive(u)) return true;
        for (auto& p : g_parked) if (p.unit == u) return true;
        Parked p = {};
        p.unit = u;
        p.cls = ClassOf(u);
        if (!PosOf(u, p.home)) return true;
        p.ctrl = ControllerOf(u, kLinePlCtrl);
        p.park[0] = p.home[0]; p.park[1] = p.home[1] - kParkDrop; p.park[2] = p.home[2];
        SetPos(u, p.park);   // one more update at the park spot (its parts and weapons follow), then frozen
        g_parked.push_back(p);
        Log("devroom: party off: %s %p (ctrl %p) parked from (%.0f, %.0f, %.0f)", p.cls.c_str(), u, p.ctrl, p.home[0], p.home[1], p.home[2]);
        return true;
    });
}

int Unpark(u8* me) {
    float mp[3] = {}, fwd[3] = {0, 0, 1};
    bool havePos = me && PosOf(me, mp);
    if (me) Facing(me, fwd);
    int n = 0;
    for (auto& p : g_parked) {
        if (!OnLine(kLinePlChar, p.unit)) continue;  // gone with its area
        float to[3] = {p.home[0], p.home[1], p.home[2]};
        if (havePos) {  // 2.5 m behind you, 1.5 m apart
            float side = 150.f * (n - 1);
            to[0] = mp[0] - fwd[0] * 250.f - fwd[2] * side;
            to[1] = mp[1] + 20.f;
            to[2] = mp[2] - fwd[2] * 250.f + fwd[0] * side;
        }
        SetPos(p.unit, to);
        SetMove(p.unit, true);
        if (p.ctrl && OnLine(kLinePlCtrl, p.ctrl)) SetMove(p.ctrl, true);
        Log("devroom: party on: %s %p back at (%.0f, %.0f, %.0f)", p.cls.c_str(), p.unit, to[0], to[1], to[2]);
        n++;
    }
    g_parked.clear();
    return n;
}

void PartyFrameWork(u8* me, double now) {
    if (!g_partyOff || now - g_loadedAt < 1.0) return;
    ParkNew(me);
    for (auto& p : g_parked) {
        if (!OnLine(kLinePlChar, p.unit)) continue;
        if (!p.frozen) {
            if (++p.frames < 3) { SetPos(p.unit, p.park); continue; }
            SetMove(p.unit, false);
            if (p.ctrl && OnLine(kLinePlCtrl, p.ctrl)) SetMove(p.ctrl, false);
            p.frozen = true;
        }
        float cur[3];
        if (PosOf(p.unit, cur) && (cur[0] != p.park[0] || cur[1] != p.park[1] || cur[2] != p.park[2])) SetPos(p.unit, p.park);  // catch-up / hideParty moved it
    }
}

// ---------------------------------------------------------------- spawned units ('dev clear')
struct Spawned { u8* unit; u8* ctrl; };
std::vector<Spawned> g_spawned;
std::mutex g_spawnLock;

int ClearSpawned(std::string* what) {
    std::vector<Spawned> list;
    {
        std::lock_guard<std::mutex> l(g_spawnLock);
        list.swap(g_spawned);
    }
    int n = 0;
    std::string why;
    std::vector<u8*> done;
    for (auto& s : list)
        if (SpawnKillNow(s.unit, s.ctrl, &why)) { n++; done.push_back(s.unit); }
    int scanned = 0;
    if (DevRoomActive()) {  // F11 spawns (not registered): every unit of spawn group 127 (dev\spawn.cpp kSpawnGroup)
        u8* me = (u8*)door::PlayerUnit();
        std::vector<u8*> kill;
        for (int line = 0; line < 48; line++) {
            if (line == kLinePlChar || line == kLinePlCtrl) continue;
            EachOnLine(line, [&](u8* u) {
                u8 cat = 0;
                int group = 0;
                if (u == me || !Alive(u) || !Rd(u + 0x1F, &cat)) return true;
                for (u8* d : done) if (d == u) return true;   // killed above (a VS keeps its state for a frame)
                if (cat != 1 && cat != 2 && cat != 3 && cat != 4 && cat != 6) return true;
                if (Rd(u + 0x1160, &group) && group == 127) kill.push_back(u);
                return true;
            });
        }
        for (u8* u : kill) {
            u8* c = ControllerOf(u, kLineControl);
            if (SpawnKillNow(u, c, &why)) scanned++;
        }
    }
    char b[96];
    _snprintf_s(b, _TRUNCATE, "%d door spawns, %d group-127 units removed", n, scanned);
    *what = b;
    return n + scanned;
}

// ---------------------------------------------------------------- 'dev light' puts you back
bool g_restore;
float g_restorePos[3];
unsigned g_restoreExits;
double g_restoreSince;

void RestoreFrame(u8* me, double now) {
    if (!g_restore) return;
    if (now - g_restoreSince > 30.0) { g_restore = false; return; }
    if (AreaExitCount() == g_restoreExits || !me || !DevRoomActive()) return;
    std::string t;
    if (WarpStatus(&t) == WarpState::Loading) return;
    if (now - g_loadedAt < 0.5) return;
    if (SetPos(me, g_restorePos)) DevTeleported(g_restorePos);
    Log("devroom: put back at (%.0f, %.0f, %.0f) after the light switch", g_restorePos[0], g_restorePos[1], g_restorePos[2]);
    g_restore = false;
}

// ---------------------------------------------------------------- weather: off in the room (except the lp2 preset)
// 1-08's script list makes 10 uPlanetEffectVFRWeather units (snowfall streaks); lp1_weather.cpp only switches them for
// LP1 stages (it finds no stage in our table names), so the room hides their draw itself (the same automatic switch).
bool g_weatherDone = true;

std::string LoadedPreset() {  // "neutral" from "lpcedirect_devlight_neutral.txt;..."
    std::string t = Lower(Lp1CurrentTable());
    size_t p = t.find("redirect_devlight_");
    if (p == std::string::npos) return "";
    size_t e = t.find(".txt", p);
    return e == std::string::npos ? "" : t.substr(p + 18, e - p - 18);
}

void WeatherFrame(double now) {
    if (g_weatherDone) return;
    if (now - g_loadedAt > 20.0) { g_weatherDone = true; return; }
    if (now - g_loadedAt < 1.0 || !DevRoomActive()) return;
    std::string why;
    bool hide = LoadedPreset() != "lp2";
    if (ShotAutoHideClass("uPlanetEffectVFRWeather", hide, &why)) {
        g_weatherDone = true;
        Log("devroom: weather %s (preset %s)", hide ? "hidden" : "drawn", LoadedPreset().c_str());
    }
}

// ---------------------------------------------------------------- hold: your character frozen for model shots
// In its ready stance your character turns to face the camera's direction, so with the free camera in front of it,
// it turns its back within a frame. 'dev pose front|back|left|right|side|top' and the stand-* poses therefore freeze it
// first (move bit off, as party off): pose and facing stay; 'dev pose off' / 'dev hold off' let go.
u8* g_held;
unsigned g_heldExits;

bool Hold(u8* me, bool on) {
    if (on) {
        if (!me) return false;
        if (g_held && g_held != me && g_heldExits == AreaExitCount() && OnLine(kLinePlChar, g_held)) SetMove(g_held, true);   // LiveUnit 2026-11-30: as the release below
        g_held = me;
        g_heldExits = AreaExitCount();
        return SetMove(me, false);
    }
    bool ok = true;
    if (g_held && g_heldExits == AreaExitCount() && OnLine(kLinePlChar, g_held)) ok = SetMove(g_held, true);
    g_held = nullptr;
    return ok;
}

// ---------------------------------------------------------------- poses
bool PoseHolds(const std::string& name) {
    return name == "front" || name == "back" || name == "left" || name == "right" || name == "side" || name == "top" ||
           name.rfind("stand-", 0) == 0;
}
bool PoseFor(const std::string& name, float dist, Pose* out, std::string* why) {
    static const char* rel[] = {"front", "back", "left", "right", "side", "top"};
    for (auto* r : rel) {
        if (name != r) continue;
        u8* me = (u8*)door::PlayerUnit();
        float p[3], f[3];
        if (!me || !PosOf(me, p)) { *why = "no player (not in gameplay)"; return false; }
        Facing(me, f);
        float rt[3] = {-f[2], 0.f, f[0]};   // facing +z, +x is on your left (y up, right-handed)
        float d = dist > 0.f ? dist * 100.f : 350.f;
        float dir[3] = {f[0], 0, f[2]};
        if (name == "back") { dir[0] = -f[0]; dir[2] = -f[2]; }
        if (name == "right" || name == "side") { dir[0] = rt[0]; dir[2] = rt[2]; }
        if (name == "left") { dir[0] = -rt[0]; dir[2] = -rt[2]; }
        *out = Pose{{p[0] + dir[0] * d, p[1] + 130.f, p[2] + dir[2] * d}, {p[0], p[1] + 100.f, p[2]}, 40.f};
        if (name == "top") *out = Pose{{p[0] + f[0] * 5.f, p[1] + (dist > 0.f ? dist * 100.f : 650.f), p[2] + f[2] * 5.f}, {p[0], p[1] + 60.f, p[2]}, 40.f};
        return true;
    }
    Layout L = ReadLayout();
    auto it = L.poses.find(name);
    if (it == L.poses.end()) { *why = "no pose '" + name + "' (dev pose list)"; return false; }
    *out = it->second;
    return true;
}

bool CallCdecl(DWORD fn) {
    __try { ((void(__cdecl*)())fn)(); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

}  // namespace

// ================================================================ API
std::string DevRoomTables(const std::string& preset) {
    std::string p = Lower(preset.empty() ? DefaultPreset() : preset);
    return "lpc\\redirect_devlight_" + p + ".txt;lpc\\redirect_dev.txt";
}
bool DevRoomExists() { return FileExists("lpc\\redirect_dev.txt"); }
bool DevRoomActive() {
    std::string t = Lower(Lp1CurrentTable());
    return t.find("redirect_dev.txt") != std::string::npos && !strcmp(CurrentScene(), "aArea_1_08");
}
bool DevRoomWarp(const std::string& preset, std::string* why) {
    std::string p = Lower(preset.empty() ? DefaultPreset() : preset);
    if (!DevRoomExists()) { if (why) *why = "no dev room (run work\\lp1-port\\dev_room.py, then relink this copy)"; return false; }
    if (!FileExists("lpc\\redirect_devlight_" + p + ".txt")) {
        if (why) *why = "no light preset '" + p + "' (dev status lists them)";
        return false;
    }
    if (!WarpToLp1Table(DevRoomTables(p), why)) return false;
    g_preset = p;
    return true;
}
bool DevRoomPad(const std::string& name, float xyz[3]) {
    Layout L = ReadLayout();
    auto it = L.pads.find(Lower(name));
    if (it == L.pads.end() || it->second.size() < 3) return false;
    for (int i = 0; i < 3; i++) xyz[i] = it->second[i];
    xyz[1] += 30.f;  // drop in from 30 cm
    return true;
}
void DevRoomNoteSpawn(void* unit, void* ctrl) {
    if (!unit) return;
    std::lock_guard<std::mutex> l(g_spawnLock);
    if (g_spawned.size() < 512) g_spawned.push_back({(u8*)unit, (u8*)ctrl});
}
bool DevRoomPartyOff() { return g_partyOff; }

static void ForgetSpawned() {  // a new area: the units spawned in the old one are gone
    std::lock_guard<std::mutex> l(g_spawnLock);
    g_spawned.clear();
}

void DevRoomFrame() {
    unsigned exits = AreaExitCount();
    if (!g_partyOff && !g_restore && g_parked.empty() && g_partyExits == exits && g_weatherDone) return;
    double now = door::Now();
    if (exits != g_partyExits) {  // a new area: its units are new (the old ones were deleted with the area)
        g_partyExits = exits;
        g_parked.clear();
        g_loadedAt = now;
        g_weatherDone = false;
        g_held = nullptr;
        ForgetSpawned();
    }
    u8* me = (u8*)door::PlayerUnit();
    __try {
        u8 cat = 0;
        if (me && Rd(me + 0x1F, &cat) && cat == 1) g_myHuman.set(me);
        if (me) PartyFrameWork(me, now);
        RestoreFrame(me, now);
        WeatherFrame(now);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_parked.clear();
    }
}

// ================================================================ door commands
namespace door {

namespace {
Json Ok() { Json j = Json::Object(); j["ok"] = true; return j; }
Json Err(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }
Json Vec(const float* v) { Json a = Json::Array(); for (int i = 0; i < 3; i++) a.push(Json((double)v[i])); return a; }
}  // namespace

Json DevRoomCommand(const std::string& cmdIn, const std::vector<std::string>& args, const std::string& agent) {
    std::string cmd = Lower(cmdIn);
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    auto submit = [&](Job j) { j.agent = agent; return Submit(j); };

    // ---------------------------------------------------------- party off | on | status
    if (cmd == "party") {
        if (sub.empty() || sub == "status") {
            Json j = Ok(), l = Json::Array();
            j["off"] = g_partyOff;
            for (auto& p : g_parked) {
                Json e = Json::Object();
                char b[32];
                _snprintf_s(b, _TRUNCATE, "%p", p.unit);
                e["unit"] = std::string(b);
                e["class"] = p.cls;
                e["frozen"] = p.frozen;
                e["home"] = Vec(p.home);
                l.push(e);
            }
            j["parked"] = l;
            return j;
        }
        if (sub != "off" && sub != "on") return Err("party off|on|status");
        bool off = sub == "off";
        Job j;
        j.kind = "party";
        j.area = "party";
        j.target = sub;
        j.apply = [off](Applied& ap, std::string* why) -> Step {
            u8* me = (u8*)PlayerUnit();
            ap.oldv = g_partyOff ? "off" : "on";
            if (off) {
                g_partyOff = true;
                g_loadedAt = 0;  // park now (not 1 s after a load)
                if (me) ParkNew(me);
                char b[64];
                _snprintf_s(b, _TRUNCATE, "off (%u partners parked)", (unsigned)g_parked.size());
                ap.newv = b;
                ap.undo = [](std::string*) { g_partyOff = false; Unpark((u8*)PlayerUnit()); return true; };
            } else {
                g_partyOff = false;
                int n = Unpark(me);
                char b[64];
                _snprintf_s(b, _TRUNCATE, "on (%d partners back)", n);
                ap.newv = b;
                ap.undo = [](std::string*) { g_partyOff = true; g_loadedAt = 0; return true; };
            }
            ap.watchSeconds = 5.0;
            return Step::Done;
        };
        return submit(j);
    }

    // ---------------------------------------------------------- dev ...
    if (sub.empty() || sub == "status" || sub == "help") {
        Layout L = ReadLayout();
        Json j = Ok();
        j["exists"] = DevRoomExists();
        j["loaded"] = DevRoomActive();
        j["tables"] = Lp1CurrentTable();
        j["preset"] = DefaultPreset();
        Json pr = Json::Array(), pads = Json::Object(), poses = Json::Array();
        for (auto& p : L.presets) pr.push(Json(p));
        for (auto& [k, v] : L.pads) pads[k] = Vec(v.data());
        poses.push(Json("front back left right side top (your character)"));
        for (auto& [k, v] : L.poses) poses.push(Json(k));
        j["presets"] = pr;
        j["pads"] = pads;
        j["poses"] = poses;
        j["party_off"] = g_partyOff;
        j["parked"] = (int)g_parked.size();
        { std::lock_guard<std::mutex> l(g_spawnLock); j["spawned"] = (int)g_spawned.size(); }
        j["freecam"] = FreeCamOn();
        j["held"] = g_held != nullptr;
        if (sub == "help")
            j["commands"] = "dev room [preset] | light <preset> | pose <name> [m] | pose off | pose list | stand | hold on|off | clear | "
                            "time pause|resume|<speed> | weapon <class> | status; party off|on|status; spawn <class> <pad|here>";
        return j;
    }
    if (sub == "units") {  // read: characters, VS, Akrid, objects, pickups with position, state, group
        Json j = Ok(), l = Json::Array();
        u8* me = (u8*)PlayerUnit();
        float mp[3] = {};
        bool haveMe = me && PosOf(me, mp);
        for (int line : {kLinePlChar, 15, 23, 26, 27, 38}) {
            EachOnLine(line, [&](u8* u) {
                u8 cat = 0;
                if (!Rd(u + 0x1F, &cat) || cat < 1 || cat > 6) return true;
                DWORD f = 0, d80 = 0;
                int group = -1;
                float p[3] = {};
                Rd(u + 4, &f);
                Rd(u + 0xD80, &d80);
                Rd(u + 0x1160, &group);
                PosOf(u, p);
                Json e = Json::Object();
                char b[32];
                _snprintf_s(b, _TRUNCATE, "%p", u);
                e["unit"] = std::string(b);
                e["class"] = std::string(ClassOf(u));
                e["line"] = line;
                e["pos"] = Vec(p);
                e["state"] = (int)(f & 7);
                e["moves"] = (f & kMoveBit) != 0;
                e["dormant"] = ((d80 >> 21) & 1) != 0;
                e["group"] = group;
                if (haveMe) e["dist_m"] = (double)(sqrtf((p[0] - mp[0]) * (p[0] - mp[0]) + (p[1] - mp[1]) * (p[1] - mp[1]) + (p[2] - mp[2]) * (p[2] - mp[2])) / 100.f);
                if (u == me) e["you"] = true;
                // CoopSync 2026-12-23: uCharacterBase::isNetPuppet 0x009AAF00 read the same way (Names1: +0xD7C bit 17 of
                // the unit, or of its owner through +0x2334 while +0xD84 bit 22 is set): 1 = another PC runs this unit
                if (cat <= 3) {
                    u8* o = u;
                    DWORD d84 = 0, d7c = 0;
                    for (int k = 0; k < 8 && Rd(o + 0xD84, &d84) && ((d84 >> 22) & 1); k++) {
                        u8* nx = nullptr;
                        if (!Rd(o + 0x2334, &nx) || !nx) break;
                        o = nx;
                    }
                    if (Rd(o + 0xD7C, &d7c)) e["puppet"] = (int)((d7c >> 17) & 1);
                }
                l.push(e);
                return l.a.size() < 200;
            });
        }
        j["units"] = l;
        return j;
    }
    if (sub == "room" || sub == "light") {
        std::string preset = Lower(arg(1));
        if (sub == "light" && preset.empty()) return Err("dev light <preset> (dev status lists them)");
        Job j;
        j.kind = "warp";
        j.area = "level";
        j.target = "dev " + sub + " " + preset;
        bool keepPos = sub == "light";
        j.apply = [preset, keepPos](Applied& ap, std::string* why) -> Step {
            ap.oldv = Lp1CurrentTable();
            ap.watchSeconds = 0;
            u8* me = (u8*)PlayerUnit();
            float p[3];
            bool restore = keepPos && DevRoomActive() && me && PosOf(me, p);
            if (!DevRoomWarp(preset, why)) return Step::Failed;
            if (restore) {
                memcpy(g_restorePos, p, sizeof(p));
                g_restoreExits = AreaExitCount();
                g_restoreSince = Now();
                g_restore = true;
            }
            ap.newv = DevRoomTables(preset) + " requested (door warp status)";
            return Step::Done;
        };
        return submit(j);
    }
    if (sub == "pose") {
        std::string name = Lower(arg(1));
        if (name.empty() || name == "list") {
            Layout L = ReadLayout();
            Json j = Ok(), l = Json::Array();
            for (auto* r : {"front", "back", "left", "right", "side", "top"}) l.push(Json(r));
            for (auto& [k, v] : L.poses) l.push(Json(k));
            j["poses"] = l;
            j["note"] = "front/back/left/right/side/top: around your character ([m] = distance); the rest: fixed views of the dev room";
            return j;
        }
        float dist = (float)atof(arg(2).c_str());
        Job j;
        j.kind = "freecam";
        j.area = "camera";
        j.target = "dev pose " + name;
        j.apply = [name, dist](Applied& ap, std::string* why) -> Step {
            bool wasOn = FreeCamOn();
            FreeCamPose old = FreeCamGetPose();
            u8* heldBefore = g_held;
            ap.oldv = wasOn ? "freecam on" : "freecam off";
            if (name == "off") {
                FreeCamSet(false);
                Hold(nullptr, false);
                ap.newv = "freecam off";
            } else {
                Pose p;
                if (!PoseFor(name, dist, &p, why)) return Step::Failed;
                if (PoseHolds(name)) Hold((u8*)PlayerUnit(), true);
                if (!wasOn) FreeCamSeedFromGame();
                FreeCamSetPose(p.eye, p.target, p.fov > 0.f ? p.fov : old.fov);
                FreeCamSet(true);
                char b[160];
                _snprintf_s(b, _TRUNCATE, "pose %s: %.0f,%.0f,%.0f -> %.0f,%.0f,%.0f fov %.0f", name.c_str(), p.eye[0], p.eye[1],
                            p.eye[2], p.target[0], p.target[1], p.target[2], p.fov);
                ap.newv = b;
            }
            ap.undo = [wasOn, old, heldBefore](std::string*) {
                FreeCamSetPose(old.pos, old.target, old.fov);
                FreeCamSet(wasOn);
                if (!heldBefore) Hold(nullptr, false);
                return true;
            };
            return Step::Done;
        };
        return submit(j);
    }
    if (sub == "hold") {  // dev hold on|off: your character frozen (pose and facing kept) / free
        std::string v = Lower(arg(1));
        if (v != "on" && v != "off") return Err("dev hold on|off");
        bool on = v == "on";
        Job j;
        j.kind = "hold";
        j.area = "player";
        j.target = "dev hold " + v;
        j.apply = [on](Applied& ap, std::string* why) -> Step {
            ap.oldv = g_held ? "held" : "free";
            if (!Hold(on ? (u8*)PlayerUnit() : nullptr, on)) { *why = "no player"; return Step::Failed; }
            ap.newv = on ? "held" : "free";
            ap.undo = [on](std::string*) { return Hold(on ? nullptr : (u8*)PlayerUnit(), !on); };
            return Step::Done;
        };
        return submit(j);
    }
    if (sub == "stand") {
        Layout L = ReadLayout();
        auto it = L.pads.find("stand");
        if (it == L.pads.end()) return Err("no stand in lpc\\dev\\devroom.txt");
        char b[96];
        _snprintf_s(b, _TRUNCATE, "%g,%g,%g", it->second[0], it->second[1] + 5.f, it->second[2]);
        Job j;
        std::string why;
        if (!FieldWriteJob("player.pos", b, false, j, &why)) return Err(why);
        j.kind = "teleport";
        return submit(j);
    }
    if (sub == "clear") {
        Job j;
        j.kind = "spawn";
        j.area = "spawn";
        j.target = "dev clear";
        j.apply = [](Applied& ap, std::string* why) -> Step {
            std::string what;
            ClearSpawned(&what);
            ap.oldv = "-";
            ap.newv = what;
            return Step::Done;
        };
        return submit(j);
    }
    if (sub == "time") {
        std::string v = Lower(arg(1));
        if (v.empty()) {
            Json j = Ok();
            float s = 1.f;
            u8* m = Ptr(kMain);
            if (m) Rd(m + 0x74, &s);
            DWORD st = 0;
            if (m) Rd(m + 0x14594, &st);
            j["speed"] = (double)s;
            j["paused"] = (st & 0x1000) != 0;
            return j;
        }
        Job j;
        j.kind = "time";
        j.area = "time";
        j.target = v;
        if (v == "pause" || v == "resume") {
            bool pause = v == "pause";
            j.apply = [pause](Applied& ap, std::string* why) -> Step {
                ap.oldv = "-";
                if (!CallCdecl(pause ? 0x00F29700 : 0x00F299D0)) { *why = "the game's pause call faulted (caught)"; return Step::Failed; }
                ap.newv = pause ? "paused (LP2's own pause; offline only)" : "resumed";
                ap.undo = [pause](std::string*) { return CallCdecl(pause ? 0x00F299D0 : 0x00F29700); };
                return Step::Done;
            };
        } else {
            float s = (float)atof(v.c_str());
            if (!(s >= 0.05f && s <= 4.f)) return Err("dev time pause|resume|<speed 0.05..4>");
            j.apply = [s](Applied& ap, std::string* why) -> Step {
                u8* m = Ptr(kMain);
                float old = 1.f;
                if (!m || !Rd(m + 0x74, &old) || !Wr(m + 0x74, s)) { *why = "no sMain"; return Step::Failed; }
                char b[64];
                _snprintf_s(b, _TRUNCATE, "%g", old); ap.oldv = b;
                _snprintf_s(b, _TRUNCATE, "%g", s); ap.newv = b;
                ap.undo = [old](std::string*) { u8* m = Ptr(kMain); return m && Wr(m + 0x74, old); };
                return Step::Done;
            };
        }
        return submit(j);
    }
    if (sub == "weapon") {
        std::string cls = arg(1);
        if (cls.empty()) return Err("dev weapon <class|mg|shotgun|rifle|rocket|plasma|grenade|gatling>");
        Job j;
        j.kind = "give";
        j.area = "player";
        j.target = cls;
        j.apply = [cls](Applied& ap, std::string* why) -> Step {
            std::string what;
            void* unit = nullptr;
            if (!SpawnGiveNow(cls.c_str(), true, why, &unit, &what)) return Step::Failed;
            ap.oldv = "-";
            ap.newv = what;
            return Step::Done;
        };
        return submit(j);
    }
    return Err("dev room [preset] | light <preset> | pose <name> [m]|off|list | stand | hold on|off | clear | time pause|resume|<x> | weapon <class> | units | status; party off|on|status");
}

}  // namespace door
