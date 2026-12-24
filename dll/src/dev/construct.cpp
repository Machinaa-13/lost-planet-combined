// Construct (Forge1, 2026-12-08): our in-game map editing mode (Chris: "make a forge like mode"; named Construct by
// Chris the same day). Our own design and code; notes\construct.md has the design, the controls and the how-to.
//
// Pieces:
//   * modes: Off (normal game) -> Edit (free camera, markers, palette; the game gets no keyboard / mouse) <-> Play
//     (your character at a placed player spawn, enemy spawners live). [Construct] Key (default P) switches Edit <-> Play,
//     and Off -> Edit when [Construct] Enabled=1.
//   * the layout: a list of items (player spawn, weapon pickup, Vital Suit, object, enemy spawner) with class, position
//     (cm) and yaw (degrees). Weapons / VS / objects are live units in both modes, spawned through dev\spawn.cpp's
//     SpawnUnitNow (the game's own ObjSet spawners with a template record); spawners are markers in Edit and live units
//     in Play; player spawns are markers only.
//   * every change is an Edit message (add / set / del) applied by ApplyEdit on the game thread: the input, the F11
//     panel and the door all make the same messages, undo / redo are inverse messages, and co-op editing later sends
//     them to the host (host authority) instead of applying them locally.
//   * cursor: a Havok ray from the camera along its view (sHavok::castRayHit 0x00808F90, the area's static Havok mesh
//     plus bodies), snapped to the grid; the item nearest the view ray is "hovered".
//   * save / load: nativePC\lpc\construct\<map>.json (data only), <map> from the loaded table (dev room "dev", Epitaph
//     "custom_h3_epitaph", LP1 stages "s104") or LP2's area class.
// Threads: DirectInput hooks + Present (overlay.cpp) only read input, fly the camera and queue actions; everything
// that touches the layout or LP2 runs in ConstructFrame / door jobs on the game thread (start of the sPlanetArea update).
#include "../lpc.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>
#include "construct.h"
#include "construct_kit.h"
#include "construct_bake.h"
#include "construct_rot.h"
#include "construct_fx.h"
#include "warp.h"
#include "freecam.h"
#include "spawn.h"
#include "shotcam.h"
#include "cheats.h"   // Forge8 (ForgeCheck 31): your character is safe while you edit
#include "construct_profile.h"   // Forge9: the mode's EMPTY / MISSION profiles (Forge9m)
#include "devroom.h"             // Forge9: the dev room's tables
#include "../door/door_internal.h"
#include "../liveunit.h"
#include "../lp2_locks.h"
#include "imgui.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

bool UiCapturing();   // ui\ui_input.cpp (Forge8: the game clock and the keys wait while our menus have the input)
void IngameRequestAction(int a);   // Forge9: ui_ingame.cpp (4 = quit to the title)
namespace ui { bool NameBoxInject(const char* text, int action); std::string NameBoxText(); bool NameBoxIsOpen(); }   // Forge9: ui_namebox.cpp
namespace {

typedef unsigned char u8;

constexpr DWORD kHavokG = 0x01852190;        // g_sPlanetHavok (sHavok)
constexpr DWORD kCastRayHit = 0x00808F90;    // sHavok::castRayHit(out[4], from[3], to[3]) thiscall, RET 0xC, cm
using CastRayHit_t = char(__fastcall*)(void* havok, void* edx, float* out, const float* from, const float* to);
// Forge7: map settings (MapTick)
constexpr DWORD kSetGravity = 0x008081A0;    // sHavok: the world's gravity: thiscall (char own, float g[4]), RET 8; own 0 =
                                             // sGameManager mHavokGravity (+0x511D0; its reflected "Set Gravity" event 0x007E1750)
using SetGravity_t = void(__fastcall*)(void* havok, void* edx, char own, float* g);
constexpr DWORD kGameManagerG = 0x018520C0;  // g_sGameManager
constexpr DWORD kMainG = 0x018D08AC;         // g_sMain (sPlanetMain): +0x74 mGlobalSpeed (mDeltaTime *= it)
constexpr float kPi = 3.14159265f, kDeg = kPi / 180.f;

// ---------------------------------------------------------------- settings
bool g_enabled;
int g_keyVk = VK_OEM_3;        // [Controls] ConstructKey: backtick (` ~ on US keyboards); free in LP2 and ours
int g_keyDik = DIK_GRAVE;
int g_maxItems = 200, g_maxVs = 12, g_maxSpawners = 32, g_maxPieces = 120;
float g_reach = 30000.f;      // ray length, cm
bool g_autoLoad;
bool g_autoBake = true;        // Forge3: [Construct] AutoBake: entering play-test rebuilds the nav when blocks changed

// ---------------------------------------------------------------- the layout
enum class T { Spawn, Weapon, Vs, Object, Spawner, Piece, Zone, Teleport, Prefab, Light, Effect, Sound, Count };   // Forge4: kill zones, teleporters; Forge6: prefabs (palette only); Forge8: lights, effects, sounds
const char* kTypeName[] = {"spawn", "weapon", "vs", "object", "spawner", "piece", "zone", "teleport", "prefab", "light", "effect", "sound"};
const char* kTypeLabel[] = {"Player spawns", "Weapons", "Vital Suits", "Objects", "Enemy spawners", "Building blocks", "Kill zones", "Teleporters", "Prefabs",
                            "Lights", "Effects", "Sound emitters"};
const float kPickRadius[] = {90.f, 90.f, 320.f, 160.f, 110.f, 80.f, 120.f, 100.f, 100.f, 80.f, 80.f, 80.f};
const float kCentreUp[] = {90.f, 25.f, 220.f, 100.f, 90.f, 40.f, 0.f, 60.f, 60.f, 60.f, 60.f, 60.f};   // pieces / zones: above their top
constexpr float kLightUp = 100.f;   // Forge8: a light shines 1 m above its marker's ground point
int g_maxLights = 16;               // Forge8: [Construct] MaxLights (each is a per-pixel light on everything in range)
std::string g_pieceStyle;           // Forge10: the surface the next building blocks get ("" = each piece's default)
unsigned g_fxEpoch = 1;             // Forge8: +1 at each edit / play-test start: one-shot effects and sounds fire again
bool IsFx(T t) { return t == T::Light || t == T::Effect || t == T::Sound; }

struct Item {
    unsigned id = 0;
    T type = T::Object;
    std::string cls;            // unit class ("" for a player spawn)
    float pos[3] = {};          // cm, where it stands (ground point)
    float yaw = 0;              // degrees
    float pitch = 0, roll = 0;  // Forge5: building blocks only: tilt in degrees (construct_rot.h: R = Ry Rx Rz)
    int team = 0;               // spawns / spawners: team (0 = any); kept for versus / co-op rules later
    bool locked = false;        // can't be moved, rotated or deleted until unlocked (L)
    // per-item settings (Forge3, the properties panel; notes\construct.md "Item settings")
    int order = 0;              // player spawns: the start when no cursor picks one (lowest first; 0 = unordered, last)
    float respawn = 0;          // weapons / VS / objects: seconds after it was taken or destroyed; spawners: after one
                                // of its enemies died (0 = never)
    int ammo = 0;               // weapons: rounds on the pickup, magazine included (0 = the weapon's own)
    int count = 1;              // spawners: enemies alive at once (1..8)
    float zsize[3] = {400.f, 300.f, 400.f};   // Forge4: kill zones: width (x), height (y), depth (z), cm; origin bottom centre
    bool soft = false;          // Forge4: kill zones: soft = 10 s to get out, hard = at once
    int channel = 1;            // Forge4: teleporters: pads with the same channel send you on to each other (1..9)
    float rate = 50.f;          // Forge6: heat / cold zones (class heatzone / coldzone): T-ENG per second in / out
    int modes = 0;              // Forge7: gametype labels: bit per ConstructMode (construct.h); 0 = every mode
    int colour = 0;             // Forge8: lights: colour preset (construct_fx.cpp)
    float bright = 1.f;         // Forge8: lights: brightness (x the colour)
    float range = 1000.f;       // Forge8: lights: reach, cm (full inside a quarter of it, none past it)
    int request = 0;            // Forge8: sound emitters: the bank's request number
    unsigned fxEpoch = 0;       // Forge8: effects / sounds: the g_fxEpoch they last fired in
    double firedAt = 0;         // Forge8: sounds: when they last played (repeat)
    LiveUnit unit, ctrl;        // live unit (weapons / VS / objects; spawners in Play)
    std::vector<std::pair<LiveUnit, LiveUnit>> more;   // spawners: the enemies after the first (count > 1): unit, ctrl
    double goneAt = 0;          // Play: when the live unit (or a spawner's enemy) went (respawn timer)
    bool occluded = false;      // Edit: its marker is behind a wall / piece from the camera (drawn faint)
    KitPlaced kit;              // building blocks: the collision entry and the uScr that draws it (construct_kit.cpp)
    std::string style;          // Forge10: building blocks: surface style id ("" = the piece's default; construct_kit.h)
    std::string why;            // last spawn failure
};

// Forge7: map-wide settings, saved with the layout ("settings"); MapTick applies them
struct MapSet {
    int speed = 100;            // game speed in play-test, % (offline only)
    int gravity = 100;          // physics (Havok) gravity, %: props, debris, ragdolls, thrown things; not walking
    bool weather = true;        // the weather effect drawn
    bool fog = true;            // the fog post pass drawn
    int preview = -1;           // the gametype the play-test runs as (ConstructMode; -1 = everything)
    int mission = 0;            // Forge9: MISSION: 0 off (the map empty), 1 on (the level's own play under the layout in play-tests)
    bool levelItems = false;    // Forge9: LEVEL PICKUPS: the level's own weapon pickups and parked Vital Suits (mission off)
    bool operator==(const MapSet& o) const { return speed == o.speed && gravity == o.gravity && weather == o.weather && fog == o.fog && preview == o.preview && mission == o.mission && levelItems == o.levelItems; }
};
MapSet g_mapSet;
const char* kModeKey[kModeCount] = {"elimination", "team", "postgrab", "eggbattle", "fugitive"};
bool InMode(const Item& i) { return g_mapSet.preview < 0 || i.modes == 0 || ((i.modes >> g_mapSet.preview) & 1); }

struct Edit {
    enum Op { Add, Set, Del, File, Map } op = Add;   // Forge7: File = a prefab file written / removed; Map = the map settings
    unsigned id = 0;
    Item item;                  // Add / Set: the new data (live fields unused)
    std::string file, data;     // File: the prefab's name and its new content (empty = no file)
    MapSet map;                 // Map: the new settings
};

enum class Mode { Off, Edit, Play };

std::mutex g_mx;                // layout, mode, cursor, snapshot (game thread writes; pipe / Present threads read)
std::vector<Item> g_items;
unsigned g_nextId = 1;
Mode g_mode = Mode::Off;
std::string g_map;              // map key of the loaded area
unsigned g_mapExits = ~0u;
bool g_dirty;
std::deque<std::vector<Edit>> g_undo, g_redo;   // each entry: the messages that undo / redo one user action
double g_autoLoadAt;            // pending auto-load (QPC seconds)

// cursor and editing state (game thread)
struct Cursor { bool hit = false; float hitPos[3] = {}; float place[3] = {}; float eye[3] = {}; float fwd[3] = {0, 0, 1}; float dist = 0; };
Cursor g_cur;
unsigned g_hover, g_grab;
float g_ghost[3], g_ghostYaw, g_ghostPitch, g_ghostRoll;   // Forge5: + tilt of the held piece
bool g_nudgeWorld;              // Forge5: arrows move along the world axes (N toggles), else the way you face
std::vector<unsigned> g_sel;    // Forge6: the selection (ids, in the order picked)
std::vector<unsigned> g_follow;  // Forge6: the rest of the selection, carried with the held item
std::vector<unsigned> g_dupCopies;   // Forge8 (ForgeCheck 28): the copies the carry came from (Ctrl+D): cancel removes them
size_t g_dupUndoN;                   //   while the undo list still ends with that Ctrl+D
void ClearGrab();                    // Forge8 (ForgeCheck 12): below
float g_grabFrom[3];            // Forge6: where the held item stood and how it was turned when picked up (followers)
float g_grabFromRot[3];         // yaw, pitch, roll
bool g_boxing;                  // Forge6: box select: first corner set, waiting for the second
float g_boxA[3];
struct Prefab { std::string name; std::vector<Item> items; };   // Forge6: positions relative to the group's pivot
std::vector<Prefab> g_prefabs;  // Forge6: <game>\nativePC\lpc\construct\prefabs\*.json (LoadPrefabs)
int g_pal;                      // palette index
int g_gridIdx = 3, g_rotIdx = 1;
const float kGrid[] = {0.f, 10.f, 25.f, 50.f, 100.f, 200.f, 500.f};
const float kRot[] = {5.f, 15.f, 45.f, 90.f};
bool g_free;                    // carry: placement at the hold distance instead of on the surface (G)
std::atomic<bool> g_noSnap;     // Alt held: no grid / rotation snap
std::atomic<bool> g_padUsed;    // Forge4: the last input came from the pad (hints)
float g_hold = 800.f;           // cm
uint8_t g_hudWas;
bool g_hudSaved;
std::string g_toast;
double g_toastAt;

// palette (game thread builds it from SpawnChoices)
struct Pal { T type; std::string cls; std::string label; };
std::vector<Pal> g_palette;

double Now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }

void Toast(const char* fmt, ...) {
    char b[256];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    g_toast = b;
    g_toastAt = Now();
    Log("construct: %s", b);
}

template <class T2> bool Rd(const void* p, T2* out) { __try { *out = *(const T2*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
// Forge8 (ForgeCheck 25): zone, respawn and repeat timers count game time: at the game's speed (sMain mGlobalSpeed),
// and not while one of our menus (the pause menu, alerts) has the input. Advanced once per frame (FrameWork).
double g_gameClock, g_gameClockAt;
void GameClockTick() {
    double t = Now(), dt = g_gameClockAt > 0 ? (std::min)(0.25, t - g_gameClockAt) : 0.0;
    g_gameClockAt = t;
    if (::UiCapturing()) return;
    float sp = 1.f, v = 0.f;
    u8* m = nullptr;
    if (Rd((void*)kMainG, &m) && m && Rd(m + 0x74, &v) && v > 0.f && v < 10.f) sp = v;
    g_gameClock += dt * sp;
}
double GameNow() { return g_gameClock; }
template <class T2> bool Wr(void* p, const T2& v) { __try { *(T2*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

float Grid() { return g_noSnap ? 0.f : kGrid[g_gridIdx]; }
float RotStep() { return g_noSnap ? 1.f : kRot[g_rotIdx]; }
float GridSetting() { return kGrid[g_gridIdx]; }
float RotSetting() { return kRot[g_rotIdx]; }
float SnapF(float v, float g) { return g > 0.f ? floorf(v / g + 0.5f) * g : v; }
float R2(float v) { return roundf(v * 100.f) / 100.f; }   // Forge6: hundredths (angles and positions after a turn)
float WrapYaw(float y) { y = fmodf(y, 360.f); if (y < 0) y += 360.f; return y; }
float WrapTilt(float a) { a = WrapYaw(a); return a > 180.f ? a - 360.f : a; }   // Forge5: pitch / roll in -180..180

// building blocks: the piece's size (cm) and whether its collision is in this area instance
const float* PieceSize(const Item& i) { static const float z[3] = {100.f, 100.f, 100.f}; const KitPieceInfo* k = KitFind(i.cls); return k ? k->size : z; }
float PieceTop(const Item& i) { return i.pos[1] + PieceSize(i)[1]; }
bool Tilts(T t) { return t == T::Piece || t == T::Zone; }   // Forge6: kill zones tilt too
ConRot RotOf(const Item& i) { return Tilts(i.type) ? ConRot(i.yaw, i.pitch, i.roll) : ConRot(i.yaw); }
void MarkerCentre(const Item& i, float c[3]) {   // Forge5: a piece's marker stands on its (turned) top centre
    float up[3] = {0.f, i.type == T::Piece ? PieceSize(i)[1] : 0.f, 0.f}, w[3];
    RotOf(i).apply(up, w);
    for (int k = 0; k < 3; k++) c[k] = i.pos[k] + w[k];
    c[1] += kCentreUp[(int)i.type];
}
bool PieceLive(const Item& i) { return i.kit.col > 0 && i.kit.exits == AreaExitCount(); }
bool IsLive(const Item& i) {
    if (i.type == T::Zone || i.type == T::Teleport) return true;   // Forge4: our own runtime, nothing to spawn
    if (i.type == T::Sound) return i.why.empty();                  // Forge8: a sound has no unit: fine unless it failed
    if (i.type == T::Effect) return i.unit.getQuick() != nullptr || (i.fxEpoch != 0 && i.why.empty());   // a one-shot that ended is fine
    return i.type == T::Piece ? PieceLive(i) : i.unit.getQuick() != nullptr;
}

Item* Find(unsigned id) { for (auto& i : g_items) if (i.id == id) return &i; return nullptr; }
int CountType(T t) { int n = 0; for (auto& i : g_items) if (i.type == t) n++; return n; }

bool TypeFromName(const std::string& s, T* t) {
    for (int i = 0; i < (int)T::Count; i++) if (s == kTypeName[i]) { *t = (T)i; return true; }
    return false;
}
T TypeFromKind(char k) {
    switch (k) { case 'W': return T::Weapon; case 'V': return T::Vs; case 'O': return T::Object; default: return T::Spawner; }
}

// ---------------------------------------------------------------- map key and files
std::string Sanitize(std::string s) {
    std::string o;
    for (char c : s) if (isalnum((u8)c) || c == '_' || c == '-') o += c;
    return o.empty() ? "unknown" : o;
}
std::string MapKey() {
    std::string t = Lp1CurrentTable();
    if (!t.empty()) {
        for (size_t p = t.find("_s"); p != std::string::npos; p = t.find("_s", p + 1))
            if (p + 5 <= t.size() && isdigit((u8)t[p + 2]) && isdigit((u8)t[p + 3]) && isdigit((u8)t[p + 4]) && (p + 5 == t.size() || !isdigit((u8)t[p + 5])))
                return "s" + t.substr(p + 2, 3);
        size_t sc = t.rfind(';');
        std::string last = sc == std::string::npos ? t : t.substr(sc + 1);
        size_t sl = last.find_last_of("\\/");
        if (sl != std::string::npos) last = last.substr(sl + 1);
        if (last.rfind("redirect_", 0) == 0) last = last.substr(9);
        if (last.size() > 4 && last.substr(last.size() - 4) == ".txt") last.resize(last.size() - 4);
        return Sanitize(last);
    }
    const char* sc = CurrentScene();
    return Sanitize(sc ? sc : "");
}
std::wstring Dir() { return g_gameDir + L"\\nativePC\\lpc\\construct"; }
std::wstring FileOf(const std::string& name) { return Dir() + L"\\" + std::wstring(name.begin(), name.end()) + L".json"; }
std::string Narrow(const std::wstring& w) { char b[MAX_PATH * 2]; WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr); return b; }

bool Taken(const Item& i, u8* u);   // Forge4: a weapon in someone's hands (below)
door::Json ItemJson(const Item& i, bool live) {
    door::Json j = door::Json::Object();
    j["id"] = i.id;
    j["type"] = kTypeName[(int)i.type];
    if (!i.cls.empty()) j["class"] = i.cls;
    door::Json p = door::Json::Array();
    for (int k = 0; k < 3; k++) p.push(door::Json((double)roundf(i.pos[k] * 10.f) / 10.0));
    j["pos"] = p;
    j["yaw"] = (double)roundf(i.yaw * 100.f) / 100.0;
    if (i.pitch != 0.f) j["pitch"] = (double)roundf(i.pitch * 100.f) / 100.0;
    if (i.roll != 0.f) j["roll"] = (double)roundf(i.roll * 100.f) / 100.0;
    if (i.team) j["team"] = i.team;
    if (i.locked) j["locked"] = true;
    if (i.order) j["order"] = i.order;
    if (i.respawn > 0) j["respawn"] = (double)i.respawn;
    if (i.ammo) j["ammo"] = i.ammo;
    if (i.type == T::Spawner && i.count != 1) j["count"] = i.count;
    if (i.type == T::Zone) {
        door::Json z = door::Json::Array();
        for (int k = 0; k < 3; k++) z.push(door::Json((double)roundf(i.zsize[k])));
        j["size"] = z;
        if (i.soft) j["soft"] = true;
        if (i.cls != "killzone") j["rate"] = (double)i.rate;   // Forge6: heat / cold zones
    }
    if (i.type == T::Teleport) j["channel"] = i.channel;
    if (i.type == T::Light) { j["colour"] = i.colour; j["bright"] = (double)i.bright; j["range"] = (double)i.range; }   // Forge8
    if (i.type == T::Sound) j["request"] = i.request;
    if (i.type == T::Piece && !i.style.empty()) j["surface"] = i.style;   // Forge10
    if (i.modes) {   // Forge7: gametype labels
        door::Json m = door::Json::Array();
        for (int k = 0; k < kModeCount; k++) if ((i.modes >> k) & 1) m.push(door::Json(kModeKey[k]));
        j["modes"] = m;
    }
    if (live) {
        j["live"] = IsLive(i);
        if (!i.why.empty()) j["why"] = i.why;
        if (g_mode == Mode::Edit) j["occluded"] = i.occluded;
        if (i.type == T::Piece) if (u8* u = i.kit.scr.getQuick()) { char a[16]; _snprintf_s(a, _TRUNCATE, "0x%08X", (unsigned)(uintptr_t)u); j["look_unit"] = a; }   // Forge10 (door raw reads)
        if (!InMode(i)) j["out_mode"] = true;   // Forge7: not in the gametype the play-test previews
        if (i.type == T::Weapon && i.cls.compare(0, 3, "uWp") == 0) { u8* u = i.unit.getQuick(); short r = 0; if (u && Rd(u + 0x20FE, &r)) j["rounds"] = (int)r; if (u && Taken(i, u)) j["held"] = true; }
        if (i.type == T::Spawner && g_mode == Mode::Play) { int n = i.unit.getQuick() ? 1 : 0; for (auto& m : i.more) n += m.first.getQuick() ? 1 : 0; j["alive"] = n; }
    }
    return j;
}
bool ItemFromJson(const door::Json& j, Item* it, std::string* why) {
    if (j.type != door::Json::Obj) { *why = "item is not an object"; return false; }
    if (!TypeFromName(j.str("type"), &it->type)) { *why = "unknown item type '" + j.str("type") + "'"; return false; }
    it->id = (unsigned)j.num("id", 0);
    it->cls = j.str("class");
    if (it->type != T::Spawn && it->cls.empty()) { *why = "item without a class"; return false; }
    const door::Json* p = j.get("pos");
    if (!p || p->type != door::Json::Arr || p->a.size() < 3) { *why = "item without pos [x,y,z]"; return false; }
    for (int k = 0; k < 3; k++) {
        it->pos[k] = (float)p->a[k].n;
        if (!_finite(it->pos[k]) || fabsf(it->pos[k]) > 1e7f) { *why = "position out of range"; return false; }
    }
    it->yaw = WrapYaw((float)j.num("yaw", 0));
    it->pitch = Tilts(it->type) ? WrapTilt((float)j.num("pitch", 0)) : 0.f;
    it->roll = Tilts(it->type) ? WrapTilt((float)j.num("roll", 0)) : 0.f;
    it->team = (std::max)(0, (std::min)(4, (int)j.num("team", 0)));
    it->locked = j.flag("locked", false);
    it->order = (std::max)(0, (std::min)(99, (int)j.num("order", 0)));
    it->respawn = (float)(std::max)(0.0, (std::min)(3600.0, j.num("respawn", 0)));
    it->ammo = (std::max)(0, (std::min)(9999, (int)j.num("ammo", 0)));
    it->count = (std::max)(1, (std::min)(8, (int)j.num("count", 1)));
    if (const door::Json* z = j.get("size"))
        if (z->type == door::Json::Arr && z->a.size() >= 3)
            for (int k = 0; k < 3; k++) it->zsize[k] = (float)(std::max)(50.0, (std::min)(20000.0, z->a[k].n));
    it->soft = j.flag("soft", false);
    it->rate = (float)(std::max)(1.0, (std::min)(1000.0, j.num("rate", 50)));
    it->channel = (std::max)(1, (std::min)(9, (int)j.num("channel", 1)));
    it->colour = (std::max)(0, (std::min)(ConstructFxColourCount() - 1, (int)j.num("colour", 0)));   // Forge8
    it->bright = (float)(std::max)(0.05, (std::min)(8.0, j.num("bright", 1)));
    it->range = (float)(std::max)(100.0, (std::min)(5000.0, j.num("range", 1000)));
    it->request = (std::max)(0, (std::min)(65535, (int)j.num("request", 0)));
    it->style = it->type == T::Piece ? j.str("surface") : std::string();   // Forge10 (unknown ids fall back to the default)
    if (it->style.size() > 31) it->style.clear();
    it->modes = 0;
    if (const door::Json* m = j.get("modes"))   // Forge7: gametype labels (unknown names ignored)
        if (m->type == door::Json::Arr)
            for (auto& e : m->a) for (int k = 0; k < kModeCount; k++) if (e.s == kModeKey[k]) it->modes |= 1 << k;
    return true;
}
door::Json MapJson() {   // Forge7: the map settings as saved / shown
    door::Json j = door::Json::Object();
    j["speed"] = g_mapSet.speed;
    j["gravity"] = g_mapSet.gravity;
    j["weather"] = g_mapSet.weather;
    j["fog"] = g_mapSet.fog;
    j["preview"] = std::string(g_mapSet.preview < 0 ? "everything" : kModeKey[g_mapSet.preview]);
    j["mission"] = std::string(g_mapSet.mission ? "on" : "off");   // Forge9
    j["level_items"] = g_mapSet.levelItems;
    return j;
}
MapSet MapFromJson(const door::Json* j) {
    MapSet m;
    if (!j || j->type != door::Json::Obj) return m;
    m.speed = (std::max)(25, (std::min)(200, (int)j->num("speed", 100)));
    m.gravity = (std::max)(0, (std::min)(300, (int)j->num("gravity", 100)));
    m.weather = j->flag("weather", true);
    m.fog = j->flag("fog", true);
    for (int k = 0; k < kModeCount; k++) if (j->str("preview") == kModeKey[k]) m.preview = k;
    m.mission = j->str("mission") == "on" ? 1 : 0;   // Forge9 (older files: off)
    m.levelItems = j->flag("level_items", false);
    return m;
}

unsigned g_editSerial, g_autoSerial;   // Forge4: edits so far / at the last periodic auto-save
double g_autoSaveEvery = 180.0, g_autoSaveAt;   // [Construct] AutoSaveMinutes (0 = off)
std::string g_autoSaved;   // when (hh:mm:ss) and where the last periodic auto-save went

// Forge8 (ForgeCheck A 2, 3, 6): saving safely. Every layout / prefab write goes to a new temp file, is flushed to disk
// and read back; only then does the file it replaces move to lpc\construct\backup\<name>.1.json (the last 5 kept, .1 the
// newest) and the temp take its place (renames only: pool copies share files as hard links, nothing is written in place).
// A failure at any step leaves the saved file as it was.
int g_failWrites;   // door "construct failwrite <n>": the next n writes fail after the temp file is written (tests: a full disk)
std::set<std::string> g_known;   // layouts loaded or saved this session (saving over any other asks first)
std::vector<std::pair<std::string, std::string>> g_kept;   // items a load left out: (their JSON, why); saved back as they were
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
std::wstring BackupDir() { return Dir() + L"\\backup"; }
std::wstring BackupFile(const std::wstring& stem, int n) { return BackupDir() + L"\\" + stem + L"." + std::to_wstring(n) + L".json"; }
bool BackupMove(const std::wstring& path, const std::wstring& stem) {   // path -> stem.1 (stem.5 dropped); true when nothing to move
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    CreateDirectoryW(Dir().c_str(), nullptr);
    CreateDirectoryW(BackupDir().c_str(), nullptr);
    DeleteFileW(BackupFile(stem, 5).c_str());
    for (int n = 4; n >= 1; n--) MoveFileExW(BackupFile(stem, n).c_str(), BackupFile(stem, n + 1).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    return MoveFileExW(path.c_str(), BackupFile(stem, 1).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
std::string ErrText(DWORD e) {
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) return "the disk is full";
    if (e == ERROR_ACCESS_DENIED) return "access denied";
    return "error " + std::to_string(e);
}
bool WriteVerified(const std::wstring& path, const std::wstring& stem, const std::string& data, std::string* why) {
    std::wstring tmp = path + L".tmp";
    DeleteFileW(tmp.c_str());
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { *why = "can't write " + Narrow(tmp) + " (" + ErrText(GetLastError()) + "): nothing changed"; return false; }
    DWORD put = 0, err = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == (DWORD)data.size();
    if (!ok) err = GetLastError();
    if (ok && g_failWrites > 0) { g_failWrites--; ok = false; err = ERROR_DISK_FULL; }   // the test's full disk
    if (ok && !FlushFileBuffers(h)) { ok = false; err = GetLastError(); }
    CloseHandle(h);
    if (ok) {   // read it back
        std::ifstream f(tmp, std::ios::binary);
        std::string back((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (back != data) { ok = false; err = ERROR_CRC; }
    }
    if (!ok) { DeleteFileW(tmp.c_str()); *why = "the save failed (" + ErrText(err) + "): the saved file is unchanged"; return false; }
    bool had = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (had && !BackupMove(path, stem)) { DeleteFileW(tmp.c_str()); *why = "can't move the old file to the backups (" + ErrText(GetLastError()) + "): unchanged"; return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        if (had) MoveFileExW(BackupFile(stem, 1).c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH);   // the old one back in place
        DeleteFileW(tmp.c_str());
        *why = "the save failed (" + ErrText(e) + "): the saved file is unchanged";
        return false;
    }
    return true;
}
// a layout file's item count: -1 no file, -2 there but damaged
int FileItemCount(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return -1;
    std::ifstream f(path, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    door::Json j;
    if (!door::Json::parse(s, j) || j.str("format") != "lpc-construct") return -2;
    const door::Json* items = j.get("items");
    return items && items->type == door::Json::Arr ? (int)items->a.size() : -2;
}
ULONGLONG FileTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime;
}
std::string FileClock(const std::wstring& path) {   // "14:05" today, else "21 Dec 14:05"
    WIN32_FILE_ATTRIBUTE_DATA d;
    FILETIME lt;
    SYSTEMTIME t, now;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) || !FileTimeToLocalFileTime(&d.ftLastWriteTime, &lt) || !FileTimeToSystemTime(&lt, &t)) return "?";
    GetLocalTime(&now);
    static const char* mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[32];
    if (t.wYear == now.wYear && t.wMonth == now.wMonth && t.wDay == now.wDay) _snprintf_s(b, _TRUNCATE, "%02d:%02d", t.wHour, t.wMinute);
    else _snprintf_s(b, _TRUNCATE, "%d %s %02d:%02d", t.wDay, mon[(t.wMonth + 11) % 12], t.wHour, t.wMinute);
    return b;
}

std::string LayoutNameFor(const std::string& base);   // Forge9 (below): the layout's name for its file
std::string BaseStem(const std::string& name) {   // "dev@2.autosave" -> "dev@2"
    size_t p = name.find(".autosave");
    return p == std::string::npos ? name : name.substr(0, p);
}
bool SaveFile(const std::string& name, std::string* why) {
    CreateDirectoryW(Dir().c_str(), nullptr);
    std::ostringstream o;
    o << "{\n  \"format\": \"lpc-construct\",\n  \"version\": 1,\n  \"map\": \"" << g_map << "\",\n";
    o << "  \"name\": " << door::Json(LayoutNameFor(BaseStem(name))).dump() << ",\n";   // Forge9: several named layouts per map
    o << "  \"tables\": " << door::Json(Lp1CurrentTable()).dump() << ",\n";
    o << "  \"units\": \"centimetres, y up; yaw in degrees\",\n";
    o << "  \"settings\": " << MapJson().dump() << ",\n";   // Forge7
    o << "  \"grid\": " << GridSetting() << ",\n  \"rotStep\": " << RotSetting() << ",\n  \"items\": [";
    size_t n = 0;
    for (size_t k = 0; k < g_items.size(); k++, n++) o << (n ? ",\n    " : "\n    ") << ItemJson(g_items[k], false).dump();
    for (auto& kept : g_kept) o << (n++ ? ",\n    " : "\n    ") << kept.first;   // Forge8: what the load left out, as it was
    o << (n == 0 ? "]\n}\n" : "\n  ]\n}\n");
    CreateDirectoryW(Dir().c_str(), nullptr);
    if (!WriteVerified(FileOf(name), Widen(name), o.str(), why)) return false;
    if (name.find(".autosave") == std::string::npos) g_known.insert(name);
    return true;
}

// ---------------------------------------------------------------- live units
u8* Me() { return (u8*)door::PlayerUnit(); }

bool UnitPos(u8* u, float p[3]) { return Rd(u + 0x30, &p[0]) && Rd(u + 0x34, &p[1]) && Rd(u + 0x38, &p[2]); }

bool WantsLive(const Item& i) { return i.type == T::Weapon || i.type == T::Vs || i.type == T::Object || i.type == T::Piece || (i.type == T::Spawner && g_mode == Mode::Play); }

// units a character was working when we wanted them gone (SpawnUnitInUse): killed once it lets go
struct Later { LiveUnit unit, ctrl; unsigned id; std::string cls; int frames; };
std::vector<Later> g_later;
// Forge8 (ForgeCheck 11, 17): a Vital Suit driven away (or one somebody sits in) is let go when its item respawns; it is
// kept on this list and removed when nobody is in or next to it: always when edit starts, and the oldest first when
// more than [Construct] MaxLeftBehind (8) are out. Before, each respawn added one more for good.
struct Released { LiveUnit unit, ctrl; unsigned id; std::string cls; };
std::deque<Released> g_released;
int g_maxReleased = 8;
int g_releasedKilled;   // status released_removed
bool Occupied(u8* u) {   // you drive it, a character works it, or a character stands in / next to it (a pilot sits inside)
    if (!u) return false;
    if (u == Me() || SpawnUnitInUse(u)) return true;
    float p[3];
    if (!UnitPos(u, p)) return false;
    for (auto& h : SpawnHumans()) if (fabsf(h.pos[0] - p[0]) + fabsf(h.pos[2] - p[2]) < 300.f && fabsf(h.pos[1] - p[1]) < 400.f) return true;
    return false;
}
void Release(const Item& i, LiveUnit& U, LiveUnit& C) {
    u8* u = U.get();
    if (u) {
        Released r;
        r.unit.set(u);
        if (u8* c = C.get()) r.ctrl.set(c);
        r.id = i.id;
        r.cls = i.cls;
        g_released.push_back(r);
    }
    U.clear();
    C.clear();
}
void ReleasedTick(bool all) {   // all: edit starts (every unused one goes); else only past the cap, oldest first
    size_t keep = all ? 0 : (size_t)(std::max)(0, g_maxReleased);
    for (size_t k = 0; k < g_released.size();) {
        if (!g_released[k].unit.get()) { g_released.erase(g_released.begin() + k); continue; }   // gone already (destroyed)
        k++;
    }
    for (size_t k = 0; k < g_released.size() && g_released.size() > keep;) {
        Released& r = g_released[k];
        u8* u = r.unit.get();
        if (Occupied(u)) { k++; continue; }
        std::string why;
        if (SpawnKillNow(u, r.ctrl.get(), &why)) { g_releasedKilled++; Log("construct: #%u %s left behind: removed", r.id, r.cls.c_str()); }
        else Log("construct: #%u %s left behind: kill: %s", r.id, r.cls.c_str(), why.c_str());
        g_released.erase(g_released.begin() + k);
    }
}
void KillLater() {
    for (size_t k = 0; k < g_later.size();) {
        Later& l = g_later[k];
        u8* u = l.unit.get();
        if (u && SpawnUnitInUse(u)) {   // never forced: a kill while it is used crashed the user's brain (see Despawn)
            if (++l.frames % (60 * 30) == 0) Log("construct: #%u %s still in use by a character (%d frames)", l.id, l.cls.c_str(), l.frames);
            k++;
            continue;
        }
        if (u) {
            std::string why;
            if (!SpawnKillNow(u, l.ctrl.get(), &why)) Log("construct: #%u %s: kill (later): %s", l.id, l.cls.c_str(), why.c_str());
            else Log("construct: #%u %s removed after a character let go (%d frames)", l.id, l.cls.c_str(), l.frames);
        }
        g_later.erase(g_later.begin() + k);
    }
}

void DropUnit(Item& i, LiveUnit& U, LiveUnit& C);
void Despawn(Item& i) {
    if (i.type == T::Piece) { KitRemove(&i.kit); return; }
    if (IsFx(i.type)) {   // Forge8: our light / effect unit goes; a sound is stopped
        if (u8* u = i.unit.get()) ConstructFxKill(u);
        i.unit.clear();
        if (i.type == T::Sound && i.fxEpoch) ConstructFxSoundStop(i.cls, i.request);
        i.fxEpoch = 0;
        i.goneAt = 0;
        return;
    }
    DropUnit(i, i.unit, i.ctrl);
    for (auto& m : i.more) DropUnit(i, m.first, m.second);
    i.more.clear();
    i.goneAt = 0;
}
void DropUnit(Item& i, LiveUnit& U, LiveUnit& C) {
    u8* u = U.get();
    u8* c = C.get();
    if (u && i.type == T::Vs && Occupied(u)) { Release(i, U, C); return; }   // Forge8 (ForgeCheck 11, 17): someone is in it: later
    U.clear();
    C.clear();
    if (!u) return;
    if (u == Me()) return;                          // you are driving it: leave it
    if (i.type == T::Weapon) {                     // picked up and carried away: it's yours now
        if (Taken(i, u)) return;                   // Forge4: in someone's hands, even on its spot
        float p[3];
        if (UnitPos(u, p) && fabsf(p[0] - i.pos[0]) + fabsf(p[2] - i.pos[2]) > 300.f) return;
    }
    if (SpawnUnitInUse(u)) {                        // a character works it (data post...): killing it now crashes its brain
        Later l;
        l.unit.set(u);
        l.ctrl.set(c);
        l.id = i.id;
        l.cls = i.cls;
        l.frames = 0;
        g_later.push_back(l);
        Log("construct: #%u %s is in use by a character: removed when it lets go", i.id, i.cls.c_str());
        return;
    }
    std::string why;
    if (!SpawnKillNow(u, c, &why)) Log("construct: #%u %s: kill: %s", i.id, i.cls.c_str(), why.c_str());
}

// Forge8: lights stand while the layout is shown (edit and play-test); an effect and a sound fire once per edit /
// play-test start (and again after a change), then RespawnTick repeats them when "AGAIN AFTER" is set
void FxLive(Item& i) {
    if (!Me()) { i.why = "not in gameplay"; return; }
    float p[3] = {i.pos[0], i.pos[1], i.pos[2]};
    std::string why;
    if (i.type == T::Light) {
        if (i.unit.getQuick()) return;
        p[1] += kLightUp;
        void* u = ConstructFxLight(p, i.colour, i.bright, i.range, &why);
        if (u) { i.unit.set(u); i.why.clear(); } else { i.why = why; Log("construct: #%u light: %s", i.id, why.c_str()); }
        return;
    }
    if (i.fxEpoch == g_fxEpoch || i.unit.getQuick()) return;
    i.fxEpoch = g_fxEpoch;
    i.goneAt = 0;
    if (i.type == T::Effect) {
        void* u = ConstructFxEffect(i.cls, p, i.yaw, &why);
        if (u) { i.unit.set(u); i.why.clear(); } else { i.why = why; Log("construct: #%u effect %s: %s", i.id, i.cls.c_str(), why.c_str()); }
    } else {
        i.firedAt = GameNow();
        if (ConstructFxSound(i.cls, i.request, p, &why)) i.why.clear(); else { i.why = why; Log("construct: #%u sound %s %d: %s", i.id, i.cls.c_str(), i.request, why.c_str()); }
    }
}

void SpawnLive(Item& i) {
    if (g_mode == Mode::Play && i.type != T::Piece && !InMode(i)) return;   // Forge7: not in the previewed gametype
    if (IsFx(i.type)) { if (g_mode != Mode::Off) FxLive(i); return; }      // Forge8
    if (i.type == T::Piece) {   // building block: collision + look, no unit of LP2's own
        if (PieceLive(i)) return;
        if (!Me()) { i.why = "not in gameplay"; return; }
        KitRemove(&i.kit);       // what is left of an earlier area instance (files)
        std::string why;
        if (KitPlace(i.cls, i.pos, i.yaw, &i.kit, &why, i.pitch, i.roll, i.style)) i.why = why.empty() ? "" : "look: " + why;
        else { i.why = why; Log("construct: #%u piece %s not placed: %s", i.id, i.cls.c_str(), why.c_str()); }
        return;
    }
    if (!WantsLive(i)) return;
    if (!Me()) { i.why = "not in gameplay"; return; }
    // spawners: count enemies, the first on the marker, the others on a ring around it (1.5 m)
    int want = i.type == T::Spawner ? (std::max)(1, (std::min)(8, i.count)) : 1;
    i.more.resize(want - 1);
    for (int k = 0; k < want; k++) {
        LiveUnit& U = k == 0 ? i.unit : i.more[k - 1].first;
        LiveUnit& C = k == 0 ? i.ctrl : i.more[k - 1].second;
        if (U.getQuick()) continue;
        void *u = nullptr, *c = nullptr;
        std::string why, what;
        float x = i.pos[0], z = i.pos[2];
        if (k) { float a = (i.yaw + 360.f * (k - 1) / (want - 1)) * kDeg; x += sinf(a) * 150.f; z += cosf(a) * 150.f; }
        float y = i.pos[1] + (i.type == T::Weapon ? 30.f : i.type == T::Vs ? 20.f : 0.f);
        if (SpawnUnitNow(i.cls.c_str(), x, y, z, i.yaw, 0, &why, &u, &c, &what)) {
            U.set(u);
            C.clear();
            if (c) C.set(c);
            i.why.clear();
        } else {
            i.why = why;
            Log("construct: #%u %s not spawned: %s", i.id, i.cls.c_str(), why.c_str());
            break;
        }
    }
}

// weapons with a set amount (Forge3): uWeapon +0x20FE mBulletMax = all rounds carried, magazine included; +0x20FC
// mBulletNum = the magazine (notes\engine\weapons.md). Kept while the pickup lies on its spot (the pickup may set its
// own numbers in its first updates); once taken it's the player's.
// Forge4: a weapon somebody carries has its owner at uWeapon +0x2194 (null while it lies on the ground)
bool Taken(const Item& i, u8* u) {
    u8* owner = nullptr;
    return u && i.type == T::Weapon && i.cls.compare(0, 3, "uWp") == 0 && Rd(u + 0x2194, &owner) && owner;
}
void KeepAmmo(Item& i) {
    if (i.type != T::Weapon || i.ammo <= 0 || i.cls.compare(0, 3, "uWp") != 0) return;
    u8* u = i.unit.getQuick();
    float p[3];
    if (!u || Taken(i, u) || !UnitPos(u, p) || fabsf(p[0] - i.pos[0]) + fabsf(p[2] - i.pos[2]) > 150.f) return;
    short total = (short)(std::min)(i.ammo, 9999), mag = 0, cur = 0;
    if (!Rd(u + 0x20FE, &cur) || !Rd(u + 0x20FC, &mag)) return;
    if (cur != total) Wr(u + 0x20FE, total);
    if (mag > total) Wr(u + 0x20FC, total);
}

// Play: things taken or destroyed come back after their respawn time; a spawner refills its count (Forge3)
void RespawnTick() {
    static double next;
    double now = GameNow();   // Forge8 (ForgeCheck 25): game time
    if (now < next) return;
    next = now + 0.25;
    if (!g_released.empty()) ReleasedTick(false);   // Forge8 (ForgeCheck 11): past the cap, the oldest unused goes
    for (auto& i : g_items) {
        if (i.type == T::Spawn || i.type == T::Piece || i.type == T::Zone || i.type == T::Teleport || i.type == T::Light) continue;
        KeepAmmo(i);
        if (i.respawn <= 0.f || (g_mode != Mode::Play && !(IsFx(i.type) && g_mode == Mode::Edit))) continue;   // Forge8: effects / sounds repeat in edit too
        if (i.type == T::Sound) {   // Forge8: a sound plays again every "AGAIN AFTER" seconds (it has no end we see)
            if (!InMode(i) || now - i.firedAt < i.respawn) continue;
            i.fxEpoch = 0;
            FxLive(i);
            continue;
        }
        if (i.type == T::Effect) {   // Forge8: an effect fires again that long after it ended (a looping one never ends)
            if (!InMode(i)) continue;
            if (i.unit.getQuick()) { i.goneAt = 0; continue; }
            if (i.goneAt == 0) { i.goneAt = now; continue; }
            if (now - i.goneAt < i.respawn) continue;
            i.fxEpoch = 0;
            FxLive(i);
            continue;
        }
        bool gone;
        if (i.type == T::Spawner) {
            gone = !i.unit.getQuick();
            for (auto& m : i.more) gone = gone || !m.first.getQuick();
        } else {
            u8* u = i.unit.getQuick();
            float p[3];
            gone = !u || Taken(i, u) || (UnitPos(u, p) && (fabsf(p[0] - i.pos[0]) + fabsf(p[2] - i.pos[2]) > 300.f || fabsf(p[1] - i.pos[1]) > 600.f));
        }
        if (!gone) { i.goneAt = 0; continue; }
        if (i.goneAt == 0) { i.goneAt = now; continue; }
        if (now - i.goneAt < i.respawn) continue;
        i.goneAt = 0;
        // taken / driven away: a weapon in someone's hands is theirs; a Vital Suit is let go (tracked, capped, removed
        // when unused); anything else that was moved or fell goes now (Forge8, ForgeCheck 11: before, every one stayed)
        if (i.type == T::Vs) Release(i, i.unit, i.ctrl);
        else if (i.type == T::Weapon && Taken(i, i.unit.getQuick())) { i.unit.clear(); i.ctrl.clear(); }
        else if (i.type != T::Spawner) DropUnit(i, i.unit, i.ctrl);
        SpawnLive(i);
        Log("construct: #%u %s respawned (%.0f s)", i.id, i.cls.c_str(), i.respawn);
    }
}

// Edit entry / any time: every item that should be live and isn't (picked up, destroyed, driven away) comes back
void Resync(bool killSpawners) {
    for (auto& i : g_items) {
        if (i.type == T::Spawner && killSpawners) { Despawn(i); continue; }
        if (g_mode == Mode::Play && i.type != T::Piece && !InMode(i)) { Despawn(i); continue; }   // Forge7
        u8* u = i.unit.get();
        if (u && Taken(i, u)) { i.unit.clear(); i.ctrl.clear(); u = nullptr; }   // Forge4: in someone's hands: theirs now
        if (u && i.type != T::Spawn && !IsFx(i.type)) {   // Forge8: lights / effects keep their own position fields
            float p[3];
            bool moved = UnitPos(u, p) && (fabsf(p[0] - i.pos[0]) + fabsf(p[2] - i.pos[2]) > 300.f || fabsf(p[1] - i.pos[1]) > 600.f);
            if (moved) Despawn(i);
        }
        SpawnLive(i);
    }
}
void DespawnAll() { for (auto& i : g_items) Despawn(i); }

// ---------------------------------------------------------------- edits
bool Budget(const Item& it, std::string* why) {
    if (it.type == T::Prefab) { *why = "a prefab is placed as its items, not as one"; return false; }
    if ((int)g_items.size() >= g_maxItems) { *why = "budget: " + std::to_string(g_maxItems) + " items ([Construct] MaxItems)"; return false; }
    if (it.type == T::Vs && CountType(T::Vs) >= g_maxVs) { *why = "budget: " + std::to_string(g_maxVs) + " Vital Suits ([Construct] MaxVs)"; return false; }
    if (it.type == T::Piece && !KitFind(it.cls)) { *why = "no building block '" + it.cls + "' (kit not installed: work\\lp1-port\\construct_kit.py)"; return false; }
    if (it.type == T::Piece && CountType(T::Piece) >= g_maxPieces) { *why = "budget: " + std::to_string(g_maxPieces) + " building blocks ([Construct] MaxPieces)"; return false; }
    if (it.type == T::Spawner && CountType(T::Spawner) >= g_maxSpawners) { *why = "budget: " + std::to_string(g_maxSpawners) + " spawners ([Construct] MaxSpawners)"; return false; }
    if (it.type == T::Light && CountType(T::Light) >= g_maxLights) { *why = "budget: " + std::to_string(g_maxLights) + " lights ([Construct] MaxLights)"; return false; }   // Forge8
    return true;
}

Item Data(const Item& i) {
    Item d;
    d.id = i.id; d.type = i.type; d.cls = i.cls; memcpy(d.pos, i.pos, sizeof(d.pos)); d.yaw = i.yaw; d.team = i.team; d.locked = i.locked;
    d.order = i.order; d.respawn = i.respawn; d.ammo = i.ammo; d.count = i.count;
    memcpy(d.zsize, i.zsize, sizeof(d.zsize)); d.soft = i.soft; d.channel = i.channel;
    d.pitch = i.pitch; d.roll = i.roll; d.rate = i.rate;
    d.modes = i.modes;   // Forge7
    d.colour = i.colour; d.bright = i.bright; d.range = i.range; d.request = i.request;   // Forge8
    d.style = i.style;   // Forge10
    return d;
}

void Resync(bool killSpawners);
bool PrefabRead(const std::string& name, std::string* data);                        // Forge7 (prefabs, below)
bool PrefabWrite(const std::string& name, const std::string& data, std::string* why);
void LoadPrefabs();
void RefreshPalette();

// the one place the layout changes. inverse (optional) receives the message that undoes this one
bool ApplyEdit(const Edit& e, std::string* why, Edit* inverse) {
    if (e.op == Edit::File) {   // Forge7: a prefab file (save / rename / delete in the library): not the layout
        std::string old;
        bool had = PrefabRead(e.file, &old);
        if (!PrefabWrite(e.file, e.data, why)) return false;
        if (inverse) { inverse->op = Edit::File; inverse->file = e.file; inverse->data = had ? old : std::string(); }
        LoadPrefabs();
        RefreshPalette();
        return true;
    }
    if (e.op == Edit::Map) {   // Forge7: map settings
        if (inverse) { inverse->op = Edit::Map; inverse->map = g_mapSet; }
        bool preview = e.map.preview != g_mapSet.preview;
        g_mapSet = e.map;
        g_dirty = true;
        g_editSerial++;
        if (preview) Resync(false);   // play-test: what the previewed gametype has comes, the rest goes
        return true;
    }
    if (e.op == Edit::Add) {
        Item it = Data(e.item);
        if (!Budget(it, why)) return false;
        if (it.id == 0 || Find(it.id)) it.id = g_nextId;
        g_nextId = (std::max)(g_nextId, it.id + 1);
        g_items.push_back(it);
        SpawnLive(g_items.back());
        if (inverse) { inverse->op = Edit::Del; inverse->id = it.id; }
    } else if (e.op == Edit::Set) {
        Item* it = Find(e.id);
        if (!it) { *why = "no item #" + std::to_string(e.id); return false; }
        if (inverse) { inverse->op = Edit::Set; inverse->id = e.id; inverse->item = Data(*it); }
        bool respawn = it->cls != e.item.cls || it->type != e.item.type || memcmp(it->pos, e.item.pos, sizeof(it->pos)) || it->yaw != e.item.yaw ||
                       it->pitch != e.item.pitch || it->roll != e.item.roll ||
                       it->count != e.item.count || (it->type == T::Weapon && it->ammo != e.item.ammo) || it->modes != e.item.modes ||
                       it->colour != e.item.colour || it->bright != e.item.bright || it->range != e.item.range || it->request != e.item.request ||
                       it->style != e.item.style ||   // Forge10: a new surface = a new look
                       (IsFx(it->type) && it->respawn != e.item.respawn);   // Forge8: lights / effects / sounds show the change at once
        if (respawn) Despawn(*it);
        it->type = e.item.type; it->cls = e.item.cls; memcpy(it->pos, e.item.pos, sizeof(it->pos)); it->yaw = WrapYaw(e.item.yaw); it->team = e.item.team; it->locked = e.item.locked;
        it->order = e.item.order; it->respawn = e.item.respawn; it->ammo = e.item.ammo; it->count = (std::max)(1, (std::min)(8, e.item.count));
        memcpy(it->zsize, e.item.zsize, sizeof(it->zsize)); it->soft = e.item.soft; it->channel = e.item.channel;
        it->pitch = Tilts(it->type) ? WrapTilt(e.item.pitch) : 0.f; it->roll = Tilts(it->type) ? WrapTilt(e.item.roll) : 0.f;
        it->rate = e.item.rate;
        it->modes = e.item.modes;   // Forge7
        it->colour = e.item.colour; it->bright = e.item.bright; it->range = e.item.range; it->request = e.item.request;   // Forge8
        it->style = e.item.style;   // Forge10
        SpawnLive(*it);
    } else {
        auto f = std::find_if(g_items.begin(), g_items.end(), [&](const Item& i) { return i.id == e.id; });
        if (f == g_items.end()) { *why = "no item #" + std::to_string(e.id); return false; }
        if (inverse) { inverse->op = Edit::Add; inverse->item = Data(*f); inverse->id = f->id; }
        Despawn(*f);
        if (g_hover == e.id) g_hover = 0;
        if (g_grab == e.id) ClearGrab();
        g_items.erase(f);
    }
    g_dirty = true;
    g_editSerial++;
    return true;
}

// one user action = a group of messages; recorded for undo
bool Do(const std::vector<Edit>& group, std::string* why) {
    std::vector<Edit> inv;
    for (auto& e : group) {
        Edit i;
        if (!ApplyEdit(e, why, &i)) {   // Forge8 (ForgeCheck 8, 16): all or nothing: what this group did is taken back
            for (auto& r : inv) { std::string w; ApplyEdit(r, &w, nullptr); }
            return false;
        }
        inv.insert(inv.begin(), i);
    }
    g_undo.push_back(inv);
    if (g_undo.size() > 200) g_undo.pop_front();
    g_redo.clear();
    return true;
}
bool UndoRedo(bool undo, std::string* why) {
    auto& from = undo ? g_undo : g_redo;
    auto& to = undo ? g_redo : g_undo;
    if (from.empty()) { *why = undo ? "nothing to undo" : "nothing to redo"; return false; }
    std::vector<Edit> group = from.back(), inv;
    for (auto& e : group) {
        Edit i;
        if (!ApplyEdit(e, why, &i)) {   // Forge8: a step that fails (a prefab file can't be written) is taken back and kept
            for (auto& r : inv) { std::string w; ApplyEdit(r, &w, nullptr); }
            return false;
        }
        inv.insert(inv.begin(), i);
    }
    from.pop_back();
    to.push_back(inv);
    return true;
}

// Forge8 (ForgeCheck 3, 7): an item that can't be read or placed (budget, no kit, a bad number) is left out, kept as it
// was (g_kept) and written back by the next save; *note says how many and why. A damaged file changes nothing.
bool LoadFile(const std::string& name, std::string* why, std::string* note = nullptr) {
    std::ifstream f(FileOf(name), std::ios::binary);
    if (!f) { *why = "no layout " + Narrow(FileOf(name)); return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    door::Json j;
    const char* damaged = "the layout file is damaged (%s): nothing loaded; older copies are in lpc\\construct\\backup";
    char b[200];
    if (!door::Json::parse(ss.str(), j) || j.str("format") != "lpc-construct") { _snprintf_s(b, _TRUNCATE, damaged, "not a Construct layout"); *why = b; return false; }
    if (j.num("version", 0) > 1) { *why = "layout version " + j.str("version") + " is newer than this build"; return false; }
    const door::Json* items = j.get("items");
    if (!items || items->type != door::Json::Arr) { _snprintf_s(b, _TRUNCATE, damaged, "no item list"); *why = b; return false; }
    std::vector<Item> v;
    std::vector<std::pair<std::string, std::string>> kept;
    for (auto& e : items->a) {
        Item it;
        std::string w;
        if (!ItemFromJson(e, &it, &w)) { kept.push_back({e.dump(), w}); Log("construct: load: item left out: %s", w.c_str()); continue; }
        v.push_back(it);
    }
    DespawnAll();
    g_kept.clear();
    g_items.clear();
    g_undo.clear();
    g_redo.clear();
    g_hover = 0;
    ClearGrab();
    g_sel.clear();   // Forge6: ids start again from 1
    g_nextId = 1;
    g_mapSet = MapFromJson(j.get("settings"));   // Forge7 (before the items: the previewed gametype decides what spawns)
    int skipped = 0;
    for (auto& it : v) {
        Edit e;
        e.op = Edit::Add;
        e.item = it;
        std::string w;
        if (!ApplyEdit(e, &w, nullptr)) { skipped++; kept.push_back({ItemJson(it, false).dump(), w}); Log("construct: load: item left out: %s", w.c_str()); }
    }
    g_kept = kept;
    for (int k = 0; k < (int)(sizeof(kGrid) / sizeof(kGrid[0])); k++) if (kGrid[k] == (float)j.num("grid", -1)) g_gridIdx = k;
    for (int k = 0; k < 4; k++) if (kRot[k] == (float)j.num("rotStep", -1)) g_rotIdx = k;
    g_dirty = false;
    if (name.find(".autosave") == std::string::npos) g_known.insert(name);
    if (note) {
        note->clear();
        if (!g_kept.empty()) {   // "; 2 left out (budget: 120 building blocks): kept in the file"
            *note = "; " + std::to_string(g_kept.size()) + " left out (" + g_kept[0].second + (g_kept.size() > 1 ? ", ..." : "") + "): kept in the file";
        }
    }
    return true;
}

// ---------------------------------------------------------------- cursor
bool RayHit(const float from[3], const float to[3], float out[4]) {
    u8* hv = nullptr;
    if (!Rd((void*)kHavokG, &hv) || !hv) return false;
    Lp2LockSnap snap;
    __try { return ((CastRayHit_t)kCastRayHit)(hv, nullptr, out, from, to) != 0; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct.cpp:RayHit")) { return false; }
}

// ray (unit direction d) against a piece's turned box; t = distance to the entry point
bool PieceRay(const Item& i, const float o[3], const float d[3], float maxT, float* t) {
    const float* s = PieceSize(i);
    ConRot R = RotOf(i);   // Forge5: yaw / pitch / roll
    float ro[3] = {o[0] - i.pos[0], o[1] - i.pos[1], o[2] - i.pos[2]}, lo[3], ld[3];
    R.inverse(ro, lo);   // into the piece's frame
    R.inverse(d, ld);
    float mn[3] = {-s[0] * 0.5f, 0.f, -s[2] * 0.5f}, mx[3] = {s[0] * 0.5f, s[1], s[2] * 0.5f};
    float t0 = 0.f, t1 = maxT;
    for (int k = 0; k < 3; k++) {
        if (fabsf(ld[k]) < 1e-6f) { if (lo[k] < mn[k] || lo[k] > mx[k]) return false; continue; }
        float a = (mn[k] - lo[k]) / ld[k], b = (mx[k] - lo[k]) / ld[k];
        if (a > b) std::swap(a, b);
        t0 = (std::max)(t0, a);
        t1 = (std::min)(t1, b);
        if (t0 > t1) return false;
    }
    *t = t0;
    return t0 > 0.f;
}

// Forge3: which markers are behind a wall or a piece from the camera (drawn faint, no label). A few rays a frame, round
// robin: LP2's Havok ray (the area's walls and floors, the bake's body) and the pieces' own boxes (SBC only before a
// bake). The ray stops short of the item by its pick radius, so the item's own body (a VS, a piece) doesn't hide it.
size_t g_occAt;
void UpdateOcclusion(const float eye[3]) {
    if (g_items.empty()) return;
    int n = (std::min)((int)g_items.size(), 12);
    for (int k = 0; k < n; k++) {
        Item& i = g_items[g_occAt++ % g_items.size()];
        int t = (int)i.type;
        float c[3];
        MarkerCentre(i, c);
        float d[3] = {c[0] - eye[0], c[1] - eye[1], c[2] - eye[2]};
        float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float stop = len - kPickRadius[t];
        if (stop < 60.f) { i.occluded = false; continue; }
        for (int a = 0; a < 3; a++) d[a] /= len;
        float from[3], to[3], out[4];
        for (int a = 0; a < 3; a++) { from[a] = eye[a] + d[a] * 30.f; to[a] = eye[a] + d[a] * stop; }
        bool hit = RayHit(from, to, out);
        for (auto& q : g_items) {
            if (hit) break;
            float tt;
            if (q.type == T::Piece && q.id != i.id && q.id != g_grab && PieceRay(q, from, d, stop - 30.f, &tt)) hit = true;
        }
        i.occluded = hit;
    }
}

// Forge3: magnets for building blocks. A piece you place or carry near another piece lines up with it: its facing
// turns to the other piece's (in 90 degree steps, within 20 degrees), and along each of the other piece's axes it
// snaps flush (edge to edge), edge-aligned or centred when within 60 cm. Alt (no snap) turns it off. The nearest
// magnet wins; the grid applies where no magnet does.
float g_placeYaw;               // the yaw a click would place with (the UI's preview uses it too)
bool g_magnet;                  // the last cursor update snapped to a piece
// Forge6: tilted blocks have magnets too: a held block whose up axis is within 20 deg of a neighbour's snaps in the
// neighbour's own frame (edges flush, on its base plane or on its top) and takes its exact tilt (turned by k * 90 deg
// about its up axis). Only when the caller can take a tilt (pitch / roll given: a held block, not a new placement)
bool MagnetSnap(const std::string& cls, float pos[3], float* yaw, unsigned self, float* pitch = nullptr, float* roll = nullptr) {
    if (g_noSnap) return false;
    const KitPieceInfo* P = KitFind(cls);
    if (!P) return false;
    float bestMove = 1e30f, bx = 0, bz = 0, by = *yaw;
    float tPos[3] = {}, tYaw = 0, tPitch = 0, tRoll = 0;
    bool tBest = false;
    bool heldLevel = !pitch || (*pitch == 0.f && *roll == 0.f);
    for (auto& q : g_items) {
        if (q.type != T::Piece || q.id == self) continue;
        if (!heldLevel || q.pitch != 0.f || q.roll != 0.f) {
            if (!pitch || !roll) continue;
            float d[3] = {pos[0] - q.pos[0], pos[1] - q.pos[1], pos[2] - q.pos[2]};
            if (fabsf(d[0]) + fabsf(d[2]) > 1500.f || fabsf(d[1]) > 1500.f) continue;
            ConRot Rq = RotOf(q), rel = Rq.transposed() * ConRot(*yaw, *pitch, *roll);
            if (rel.m[1][1] < 0.94f) continue;   // up axes more than 20 deg apart
            float ang = atan2f(rel.m[0][2], rel.m[2][2]) / kDeg;
            int k = (int)floorf(ang / 90.f + 0.5f);
            if (fabsf(ang - k * 90.f) > 20.f) continue;
            const float* Q = PieceSize(q);
            float psx = (k & 1) ? P->size[2] : P->size[0], psz = (k & 1) ? P->size[0] : P->size[2];
            float l[3];
            Rq.inverse(d, l);
            if (fabsf(l[0]) > Q[0] * 0.5f + psx * 0.5f + 60.f || fabsf(l[2]) > Q[2] * 0.5f + psz * 0.5f + 60.f) continue;
            auto snapT = [](float v, float qs, float ps, bool* hit) {
                const float cand[] = {qs * 0.5f + ps * 0.5f, -(qs * 0.5f + ps * 0.5f), qs * 0.5f - ps * 0.5f, -(qs * 0.5f - ps * 0.5f), 0.f};
                float best = v, dd = 60.f;
                for (float t : cand) if (fabsf(v - t) < dd) { dd = fabsf(v - t); best = t; *hit = true; }
                return best;
            };
            bool hx = false, hz = false;
            float nl[3] = {snapT(l[0], Q[0], psx, &hx), l[1], snapT(l[2], Q[2], psz, &hz)};
            if (fabsf(l[1]) < 150.f) nl[1] = 0.f; else if (fabsf(l[1] - Q[1]) < 150.f) nl[1] = Q[1]; else continue;   // beside it / on its top
            if (!hx && !hz) continue;
            float w[3];
            Rq.apply(nl, w);
            float wp[3] = {q.pos[0] + w[0], q.pos[1] + w[1], q.pos[2] + w[2]};
            float move = fabsf(wp[0] - pos[0]) + fabsf(wp[1] - pos[1]) + fabsf(wp[2] - pos[2]);
            if (move < bestMove) {
                bestMove = move;
                tBest = true;
                memcpy(tPos, wp, 12);
                (Rq * ConRot((float)(k * 90))).euler(&tYaw, &tPitch, &tRoll);
            }
            continue;
        }
        float dx = pos[0] - q.pos[0], dz = pos[2] - q.pos[2];
        if (fabsf(dx) + fabsf(dz) > 1500.f || fabsf(pos[1] - q.pos[1]) > 600.f) continue;
        float rel = WrapYaw(*yaw - q.yaw);
        int k = (int)floorf(rel / 90.f + 0.5f);
        if (fabsf(rel - k * 90.f) > 20.f) continue;
        const float* Q = PieceSize(q);
        float psx = (k & 1) ? P->size[2] : P->size[0], psz = (k & 1) ? P->size[0] : P->size[2];
        float c = cosf(q.yaw * kDeg), s = sinf(q.yaw * kDeg);
        float lx = dx * c - dz * s, lz = dx * s + dz * c;   // into q's frame
        if (fabsf(lx) > Q[0] * 0.5f + psx * 0.5f + 60.f || fabsf(lz) > Q[2] * 0.5f + psz * 0.5f + 60.f) continue;
        auto snap = [](float v, float qs, float ps, bool* hit) {
            const float cand[] = {qs * 0.5f + ps * 0.5f, -(qs * 0.5f + ps * 0.5f), qs * 0.5f - ps * 0.5f, -(qs * 0.5f - ps * 0.5f), 0.f};
            float best = v, d = 60.f;
            for (float t : cand) if (fabsf(v - t) < d) { d = fabsf(v - t); best = t; *hit = true; }
            return best;
        };
        bool hx = false, hz = false;
        float nx = snap(lx, Q[0], psx, &hx), nz = snap(lz, Q[2], psz, &hz);
        if (!hx && !hz) continue;
        float wx = q.pos[0] + nx * c + nz * s, wz = q.pos[2] - nx * s + nz * c;
        float move = fabsf(wx - pos[0]) + fabsf(wz - pos[2]);
        if (move < bestMove) { bestMove = move; bx = wx; bz = wz; by = WrapYaw(q.yaw + k * 90.f); tBest = false; }
    }
    if (bestMove > 1e29f) return false;
    if (tBest) {
        for (int k = 0; k < 3; k++) pos[k] = R2(tPos[k]);
        *yaw = WrapYaw(R2(tYaw)); *pitch = WrapTilt(R2(tPitch)); *roll = WrapTilt(R2(tRoll));
        return true;
    }
    pos[0] = bx;
    pos[2] = bz;
    *yaw = by;
    return true;
}
void UpdatePlacement() {   // end of UpdateCursor: what a click places / where the held piece lands
    float y = SnapF(atan2f(g_cur.fwd[0], g_cur.fwd[2]) / kDeg, RotStep());
    g_magnet = false;
    if (!g_palette.empty()) {
        const Pal& p = g_palette[(std::min)(g_pal, (int)g_palette.size() - 1)];
        g_placeYaw = WrapYaw(p.type == T::Spawn || p.type == T::Piece || p.type == T::Teleport || p.type == T::Zone || p.type == T::Prefab || IsFx(p.type) ? y : y + 180.f);
        if (!g_grab && !g_hover && p.type == T::Piece) g_magnet = MagnetSnap(p.cls, g_cur.place, &g_placeYaw, 0);
    }
    if (const Item* h = g_grab ? Find(g_grab) : nullptr)
        if (h->type == T::Piece) g_magnet = MagnetSnap(h->cls, g_ghost, &g_ghostYaw, h->id, &g_ghostPitch, &g_ghostRoll);   // Forge6: tilted too
}

void UpdateCursor() {
    FreeCamPose p = FreeCamGetPose();
    float f[3] = {p.target[0] - p.pos[0], p.target[1] - p.pos[1], p.target[2] - p.pos[2]};
    float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-3f) return;
    for (int k = 0; k < 3; k++) { f[k] /= l; g_cur.fwd[k] = f[k]; g_cur.eye[k] = p.pos[k]; }
    float from[3], to[3], out[4] = {};
    for (int k = 0; k < 3; k++) { from[k] = p.pos[k] + f[k] * 30.f; to[k] = p.pos[k] + f[k] * g_reach; }
    g_cur.hit = !g_free && RayHit(from, to, out);
    if (!g_free) {   // building blocks: their own boxes (sCollision only: LP2's Havok ray doesn't see them)
        float best = g_cur.hit ? sqrtf((out[0] - from[0]) * (out[0] - from[0]) + (out[1] - from[1]) * (out[1] - from[1]) + (out[2] - from[2]) * (out[2] - from[2])) : g_reach;
        for (auto& i : g_items) {
            if (i.type != T::Piece || i.id == g_grab) continue;
            float t;
            if (PieceRay(i, from, f, best, &t)) { best = t; g_cur.hit = true; for (int k = 0; k < 3; k++) out[k] = from[k] + f[k] * t; }
        }
    }
    if (g_cur.hit) {
        memcpy(g_cur.hitPos, out, 12);
        g_cur.dist = sqrtf((out[0] - p.pos[0]) * (out[0] - p.pos[0]) + (out[1] - p.pos[1]) * (out[1] - p.pos[1]) + (out[2] - p.pos[2]) * (out[2] - p.pos[2]));
        g_cur.place[0] = SnapF(out[0], Grid());
        g_cur.place[1] = out[1];
        g_cur.place[2] = SnapF(out[2], Grid());
    } else {
        g_cur.dist = g_hold;
        for (int k = 0; k < 3; k++) { g_cur.hitPos[k] = p.pos[k] + f[k] * g_hold; g_cur.place[k] = SnapF(g_cur.hitPos[k], Grid()); }
    }
    // hovered item: nearest to the view ray, not behind what the ray hit
    g_hover = 0;
    float best = 1e30f;
    for (auto& i : g_items) {
        if (i.id == g_grab) continue;
        int t = (int)i.type;
        float c[3];
        MarkerCentre(i, c);
        float v[3] = {c[0] - p.pos[0], c[1] - p.pos[1], c[2] - p.pos[2]};
        float along = v[0] * f[0] + v[1] * f[1] + v[2] * f[2];
        if (along < 0 || (g_cur.hit && along > g_cur.dist + kPickRadius[t] * 2.f)) continue;
        float d[3] = {v[0] - f[0] * along, v[1] - f[1] * along, v[2] - f[2] * along};
        float perp = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float r = kPickRadius[t] * (1.f + along / 6000.f);   // a little wider far away
        if (perp < r && along < best) { best = along; g_hover = i.id; }
    }
    if (g_grab) {
        memcpy(g_ghost, g_cur.place, sizeof(g_ghost));
        const Item* h = Find(g_grab);
        if (h && h->type == T::Piece && !g_free && (g_ghostPitch != 0.f || g_ghostRoll != 0.f)) {   // Forge5: a tilted piece rests its lowest corner on the surface
            ConRot R(g_ghostYaw, g_ghostPitch, g_ghostRoll);
            const float* sz = PieceSize(*h);
            float lo = 0.f;
            for (int k = 0; k < 8; k++) {
                float l[3] = {(k & 1 ? 0.5f : -0.5f) * sz[0], k & 2 ? sz[1] : 0.f, (k & 4 ? 0.5f : -0.5f) * sz[2]}, w[3];
                R.apply(l, w);
                lo = fminf(lo, w[1]);
            }
            g_ghost[1] -= lo;
        }
    }
    UpdatePlacement();
    UpdateOcclusion(p.pos);
}

// ---------------------------------------------------------------- palette
// readable names for the classes we know (notes\engine\weapons.md); others show their class
std::string FriendlyName(const std::string& cls) {
    static const struct { const char* cls; const char* name; } k[] = {
        {"uWp30", "Machine gun"}, {"uWp31", "Shotgun"}, {"uWp32", "Rifle"}, {"uWp33", "Rocket launcher"},
        {"uWp34", "Plasma gun"}, {"uWp03", "Energy gun"}, {"uWp08", "Grenades"}, {"uWp0A", "T-ENG supplier"},
        {"uWp15", "Hand grenade"}, {"uWp41", "VS gatling gun"}, {"uWp01", "Machine gun (LP1)"},
        {"bandero", "Bandero's pistol (LP1)"}, {"uWp0C", "Handgun"},   // Bandero 2026-12-10 (uWp0C variant 0x0B)
        // Forge3: Akrid (notes\engine\units-and-characters.md, lp1.md; LP1's names)
        {"uAk00", "Chryatis"}, {"uAk01", "Trilid"}, {"uAk09", "Dongo"}, {"uAk0B", "Sepia"}, {"uAk0D", "Akrid generator"},
        {"uAk0E", "Akrid nest"}, {"uAk10", "Green Eye"}, {"uAk20", "Green Eye (LP2 host)"}, {"uAk40", "Giant Dongo"},
        // soldiers
        {"uHm41", "Trooper"}, {"uHm42", "NEVEC soldier"}, {"uHm43", "Pirate"}, {"uHm04", "Squad leader"},
        // Vital Suits (LP1's names by class number: lp1\lp1_hints.cpp)
        {"uVs00", "PTX-140"}, {"uVs01", "GTB-22"}, {"uVs03", "GAB-25M"}, {"uVs04", "GTF-11"}, {"uVs06", "GTF-13M"},
        {"uVs07", "L-P-9999"}, {"uVs08", "PTX-140"},
        {"uVs05", "VS (LP1 Mission 1)"}, {"uVsE3", "VS wreck"},
        // objects
        {"uOm7100", "Data post"}, {"uOm7003", "Target mark"}, {"uOm8317", "Door"}, {"killzone", "Kill zone"}, {"teleporter", "Teleporter"},
    };
    for (auto& e : k) if (cls == e.cls) return e.name;
    return cls;
}
std::string Friendly(const std::string& cls) {   // Forge9: the internal class name only for devs ([Dev] Enabled=1)
    std::string n = FriendlyName(cls);
    return n == cls ? cls : DevEnabled() ? n + "  " + cls : n;
}

void RefreshPalette() {
    std::vector<Pal> v;
    v.push_back({T::Spawn, "", "Player spawn"});
    auto ch = SpawnChoices();
    for (T t : {T::Weapon, T::Vs, T::Object, T::Spawner})
        for (auto& c : ch)
            if (TypeFromKind(c.kind) == t) v.push_back({t, c.cls, Friendly(c.cls)});
    for (auto& k : KitPieces()) v.push_back({T::Piece, k.name, k.label});
    v.push_back({T::Zone, "killzone", "Kill zone"});      // Forge4: our own runtime (ZoneTick), every map
    v.push_back({T::Zone, "heatzone", "Heat zone (T-ENG in)"});    // Forge6: LP: thermal energy flows in
    v.push_back({T::Zone, "coldzone", "Cold zone (T-ENG out)"});   // Forge6: LP1's cold: thermal energy drains
    v.push_back({T::Teleport, "teleporter", "Teleporter"});
    // Forge8: a light (our own uPointLight), and what this map has loaded: its effect lists and its SE banks
    // (the cache walk runs every 2 s, not every frame)
    v.push_back({T::Light, "pointlight", "Point light"});
    {
        static double at = -1e9;
        static std::vector<std::string> fx, banks;
        static unsigned exits = ~0u;
        if (Now() - at > 2.0 || exits != AreaExitCount()) { at = Now(); exits = AreaExitCount(); fx = ConstructFxEffects(); banks = ConstructFxBanks(); }
        auto label = [](const std::string& path) {   // "effect\efl\om\om831700" -> "om831700  (om)"
            size_t s = path.find_last_of("\\/");
            std::string name = s == std::string::npos ? path : path.substr(s + 1), dir;
            if (s != std::string::npos && s > 0) { size_t t = path.find_last_of("\\/", s - 1); dir = path.substr(t == std::string::npos ? 0 : t + 1, s - (t == std::string::npos ? 0 : t + 1)); }
            return dir.empty() ? name : name + "  (" + dir + ")";
        };
        for (auto& p : fx) v.push_back({T::Effect, p, label(p)});
        for (auto& p : banks) v.push_back({T::Sound, p, label(p)});
    }
    for (auto& p : g_prefabs) v.push_back({T::Prefab, p.name, p.name + " (" + std::to_string(p.items.size()) + ")"});   // Forge6
    bool same = v.size() == g_palette.size();
    for (size_t k = 0; same && k < v.size(); k++) same = v[k].cls == g_palette[k].cls && v[k].type == g_palette[k].type;
    if (same) { for (size_t k = 0; k < v.size(); k++) g_palette[k].label = v[k].label; return; }   // Forge8 (ForgeCheck minor): a replaced prefab's count
    if (!same) {
        std::string keep = g_pal >= 0 && g_pal < (int)g_palette.size() ? g_palette[g_pal].label : "";
        std::string keepCls = g_pal >= 0 && g_pal < (int)g_palette.size() ? g_palette[g_pal].cls : "";   // Forge7
        T keepType = g_pal >= 0 && g_pal < (int)g_palette.size() ? g_palette[g_pal].type : T::Spawn;
        g_palette = v;
        g_pal = 0;
        for (int k = 0; k < (int)v.size(); k++) if (v[k].label == keep) g_pal = k;
        for (int k = 0; k < (int)v.size(); k++) if (v[k].type == keepType && v[k].cls == keepCls) g_pal = k;
    }
}
int PalFind(const std::string& s) {
    std::string l = door::Lower(s);
    if (l == "spawn" || l == "player" || l == "playerspawn") return 0;
    for (int k = 0; k < (int)g_palette.size(); k++) if (door::Lower(g_palette[k].cls) == l || door::Lower(g_palette[k].cls) == "u" + l) return k;
    return -1;
}

// ---------------------------------------------------------------- modes
struct CamReq { bool set = false; float pos[3]; float yaw, pitch, fov; };
std::mutex g_camLock;
CamReq g_camReq;               // game thread / door -> Present thread (it owns the flight state)

void RequestCam(const float pos[3], float yaw, float pitch, float fov) {
    std::lock_guard<std::mutex> l(g_camLock);
    g_camReq.set = true;
    memcpy(g_camReq.pos, pos, 12);
    g_camReq.yaw = yaw;
    g_camReq.pitch = pitch;
    g_camReq.fov = fov;
}

void LoadPrefabs();   // Forge6 (below)
bool NetOnline();
void EditGuard(bool on);   // below
bool EnterEdit(std::string* why) {
    LoadPrefabs();
    if (!Me()) { *why = "not in gameplay"; return false; }
    // Forge8 (ForgeCheck 23): edits, spawns, teleports and the bake's reload all run on this PC only: offline for v1
    if (NetOnline()) { *why = "Construct works in offline games only (no co-op editing yet)"; return false; }
    if (!FreeCamOn()) {
        if (!FreeCamSeedFromGame()) { *why = "no game camera to start from"; return false; }
        FreeCamPose p = FreeCamGetPose();
        float d[3] = {p.target[0] - p.pos[0], p.target[1] - p.pos[1], p.target[2] - p.pos[2]};
        float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 1.f) { d[0] = 0; d[1] = 0; d[2] = 1; len = 1; }
        float fov = p.fov > 0.f ? p.fov : (g_cfg.fov > 0.f ? g_cfg.fov : 45.f);
        // start a little above and behind the game camera, looking slightly down
        RequestCam(p.pos, atan2f(d[0], d[2]), asinf(fmaxf(-1.f, fminf(1.f, d[1] / len))), fov);
        FreeCamSet(true);
    }
    if (!g_hudSaved) { g_hudWas = g_shotCam.hideHud; g_hudSaved = true; }
    g_shotCam.hideHud = 1;
    g_mode = Mode::Edit;
    g_fxEpoch++;     // Forge8
    EditGuard(true);      // Forge8 (ForgeCheck 31)
    ReleasedTick(true);   // Forge8 (ForgeCheck 11)
    Resync(true);
    // Forge3: the last bake's Havok body goes while you edit (pieces move; the cursor tests the pieces' own boxes).
    // Play puts it back when the blocks still match that bake (EnsureHavok), else the next bake makes a new one
    if (KitHavokStatus() != "none") { std::string w; KitHavokLoad("", &w); }
    return true;
}

// Forge8 (ForgeCheck 31): while you edit, your character can't be hurt, keeps its T-ENG and enemies don't see it
// (the dev cheats god / energy / notarget, each put back as it was when edit ends). Needs [Dev] Enabled=1 (the cheat
// hooks); without it the character is unguarded as before.
bool g_guardOn, g_guardWas[3];
const char* kGuard[3] = {"god", "energy", "notarget"};
void EditGuard(bool on) {
    if (!CheatsAvailable() || on == g_guardOn) return;
    for (int k = 0; k < 3; k++) {
        if (on) { g_guardWas[k] = CheatGet(kGuard[k]); CheatSet(kGuard[k], true); }
        else CheatSet(kGuard[k], g_guardWas[k]);
    }
    g_guardOn = on;
}
void LeaveEditCamera() {
    EditGuard(false);
    FreeCamSet(false);
    if (g_hudSaved) { g_shotCam.hideHud = g_hudWas; g_hudSaved = false; }
    ClearGrab();
}
void ClearGrab() { g_grab = 0; g_follow.clear(); g_dupCopies.clear(); }

void TeleportMe(const float pos[3], float yaw) {
    u8* me = Me();
    if (!me) return;
    float p[3] = {pos[0], pos[1] + 20.f, pos[2]};
    Wr(me + 0x30, p[0]); Wr(me + 0x34, p[1]); Wr(me + 0x38, p[2]);
    float h = yaw * kDeg * 0.5f;
    float q[4] = {0.f, sinf(h), 0.f, cosf(h)};
    u8 cat = 0;
    if (Rd(me + 0x1F, &cat) && cat == 1) for (int k = 0; k < 4; k++) Wr(me + 0x40 + k * 4, q[k]);
    DevTeleported(p);
}

// Forge4: AI partners come along to the play-test start. On Epitaph the area's start drops them into the lift shaft
// (y -539, no way out on the nav), and LP2's follow needs a path: after a play-test teleport (or the bake's reload,
// which makes new partners at the area start) they stayed ~34 m away; party.cpp's catch-up only acts beyond 40 m and
// out of view. Each partner further than 8 m goes 2.5 m behind the start, 1.5 m apart, on the floor under that spot
// (Havok ray + pieces) when nothing stands between it and you; else onto the start itself (0.6 m steps apart).
// Offline only (online, the other characters may be people). Frozen partners (door 'party off') stay parked.
// [Construct] GatherPartners=1 (default).
bool g_gather = true;
int g_gathered;   // partners the last play-test start moved (door status)
bool NetOnline() {
    u8* net = nullptr;
    DWORD f = 0;
    return Rd((void*)0x01852144, &net) && net && Rd(net + 0x20, &f) && (f & 2);
}
bool ClearBetween(const float a[3], const float b[3]) {   // Havok + pieces, chest height
    float from[3] = {a[0], a[1] + 100.f, a[2]}, to[3] = {b[0], b[1] + 100.f, b[2]}, out[4];
    if (RayHit(from, to, out)) return false;
    float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1.f) return true;
    for (auto& k : d) k /= len;
    for (auto& q : g_items) {
        float t;
        if (q.type == T::Piece && PieceRay(q, from, d, len, &t)) return false;
    }
    return true;
}
bool FloorUnder(const float at[3], float topY, float* y) {   // the highest floor under (x, z) between topY and 3 m below
    float from[3] = {at[0], topY, at[2]}, to[3] = {at[0], topY - 450.f, at[2]}, out[4];
    float best = -1e30f;
    if (RayHit(from, to, out)) best = out[1];
    const float down[3] = {0.f, -1.f, 0.f};
    for (auto& q : g_items) {
        float t;
        if (q.type == T::Piece && PieceRay(q, from, down, 450.f, &t)) best = (std::max)(best, topY - t);
    }
    if (best < -1e29f) return false;
    *y = best;
    return true;
}
int GatherPartners(const float at[3], float yaw) {
    if (!g_gather || NetOnline()) return 0;
    u8* me = Me();
    float fx = sinf(yaw * kDeg), fz = cosf(yaw * kDeg);   // facing (yaw 0 = +z)
    int n = 0, onStart = 0;
    for (auto& h : SpawnHumans()) {
        u8* u = (u8*)h.unit;
        if (h.line != 13 || u == me) continue;
        DWORD f = 0;
        if (!Rd(u + 4, &f) || !(f & 0x400)) continue;   // frozen (party off)
        float dx = h.pos[0] - at[0], dy = h.pos[1] - at[1], dz = h.pos[2] - at[2];
        if (dx * dx + dy * dy + dz * dz < 800.f * 800.f) continue;
        float side = 150.f * (n - 1);
        float to[3] = {at[0] - fx * 250.f + fz * side, at[1], at[2] - fz * 250.f - fx * side};
        float fy;
        if (ClearBetween(at, to) && FloorUnder(to, at[1] + 150.f, &fy) && fabsf(fy - at[1]) < 150.f) {
            to[1] = fy + 20.f;
        } else {
            to[0] = at[0] + fz * 60.f * (onStart + 1); to[1] = at[1] + 20.f; to[2] = at[2] - fx * 60.f * (onStart + 1);
            onStart++;
        }
        Wr(u + 0x30, to[0]); Wr(u + 0x34, to[1]); Wr(u + 0x38, to[2]);
        Log("construct: partner %p %.0f m away -> (%.0f, %.0f, %.0f)", u, sqrtf(dx * dx + dy * dy + dz * dz) / 100.f, to[0], to[1], to[2]);
        n++;
    }
    return n;
}

// where play-test starts: the given spawn; from Edit the player spawn nearest the cursor, else the cursor itself; from
// elsewhere the first spawn by order (1, 2, ... then unordered), else where you stand
struct Start { unsigned spawn = 0; bool atCursor = false; float pos[3] = {}; float yaw = 0; };
float g_playStart[3], g_playStartYaw;   // Forge4: where this play-test started (kill zones send you back)
double g_zoneSoftSince;                // Forge4: when you went into a soft kill zone (0 = not in one)
int g_zoneSoftShown = -1;              // the countdown second last shown
unsigned g_tpFrom;                     // Forge4: the teleporter you arrived on (no send-back until you step off)
int g_zoneKills, g_teleports;          // door status (tests)

bool ChooseStart(unsigned spawnId, Start* s, std::string* why) {
    *s = Start();
    if (spawnId) {
        const Item* it = Find(spawnId);
        if (!it || it->type != T::Spawn) { *why = "#" + std::to_string(spawnId) + " is not a player spawn"; return false; }
        s->spawn = spawnId;
        return true;
    }
    const Item* best = nullptr;
    if (g_mode == Mode::Edit) {
        float bd = 1e30f;
        for (auto& i : g_items) {
            if (i.type != T::Spawn || !InMode(i)) continue;   // Forge7
            float d = (i.pos[0] - g_cur.place[0]) * (i.pos[0] - g_cur.place[0]) + (i.pos[2] - g_cur.place[2]) * (i.pos[2] - g_cur.place[2]);
            if (d < bd) { bd = d; best = &i; }
        }
        if (!best && g_cur.hit) {
            s->atCursor = true;
            memcpy(s->pos, g_cur.place, 12);
            s->yaw = atan2f(g_cur.fwd[0], g_cur.fwd[2]) / kDeg;
            return true;
        }
    } else {
        for (auto& i : g_items)
            if (i.type == T::Spawn && InMode(i) && (!best || (unsigned)(i.order - 1) < (unsigned)(best->order - 1))) best = &i;
    }
    if (best) s->spawn = best->id;
    return true;
}

// ---------------------------------------------------------------- play-test bake (Forge3)
// Entering play-test with changed building blocks rebuilds the map's nav (and the pieces' Havok body) in the
// background (dev\construct_bake.cpp runs work\lp1-port\construct_bake.py --job), then reloads the area with the new
// nav in front of the map's tables and starts Play where you asked. Unchanged blocks and a loaded bake: Play at once.
enum class Bake { Idle, Building, Reloading, EditReload };   // Forge9: EditReload = the map again without its mission, then edit
Bake g_bake = Bake::Idle;
std::atomic<int> g_bakeAtomic{0};
Start g_bakeStart;
unsigned long long g_jobHash, g_bakedHash;
std::string g_bakedMap, g_bakedStem, g_bakeErr;
bool g_bakedHk;
int g_jobPieces;
unsigned g_bakeExits;
double g_bakeT0, g_reloadSeen, g_bakeSecs, g_reloadT0;
bool g_reloadBake;   // Forge9: the reload under way carries a new nav (else: the mission's start / back to edit)
// ================================================================ Forge9: Construct as its own mode (session)
// Started from the main menu's map screen (ConstructModeStart, UI thread). Every load of the session's map runs with a
// Construct profile (construct_profile.h): EMPTY while you edit (and in play-tests with MISSION off), MISSION for a
// play-test with MISSION on (a reload: the mission starts from its beginning; back to edit reloads it EMPTY again:
// pausing a running LP1 / LP2 mission under the editor isn't safe, its scripts and timers keep their own clocks).
struct Session {
    bool active = false;
    ConstructMapChoice map;
    bool cont = false;          // load the newest of the saved layout / auto-save on arrival
    int mission = 0;            // the MISSION setting asked for in the map screen
    bool arrived = false;       // the first arrival on the map is done
    bool leaving = false;       // gone back to the title; ConstructModeAtTitle finishes it
    bool toMapScreen = false;
    double enterAt = 0;         // enter edit then (Now()); 0 = nothing pending
    bool resumePlay = false;    // Forge9 12-23: then play on instead (a checkpoint reload inside a MISSION play-test)
    double startAt = 0;
    std::string stem, name;     // the layout: file stem ("dev@2") and name ("Arena test")
};
Session g_sess;
std::mutex g_sessLock;          // g_sess between the UI thread (start / leave) and the game thread
std::atomic<bool> g_sessAtomic{false}, g_sessLoading{false}, g_sessUnsaved{false}, g_pauseWanted{false};
std::atomic<bool> g_keyAnywhere{false};   // dev / tests: door "construct enable" lets the key open the editor outside the mode
std::atomic<int> g_sessReq{0};  // pause menu: 1 save, 2 load, 3 map settings, 4 leave, 5 leave + save
std::atomic<const char*> g_sessEnd{nullptr};   // a MISSION profile's level ended (the profile's callback)
std::string g_sessLabel;
std::atomic<int> g_sessNameKind{0};   // pause menu: 1 save as new, 2 rename (g_sessNameText under g_sessLock)
std::string g_sessNameText;

// Forge9 (Chris: "several, each with its own name"): the file stem the editor saves to. In the mode: the session's
// layout; else the map's first layout (<map>.json, as before)
std::string Stem() { return g_sess.active && !g_sess.stem.empty() && g_map == g_sess.map.key ? g_sess.stem : g_map; }
std::string DefaultLayoutName(const std::string& stem) {   // older files have no name: "Layout 1", "<map>@3" -> "Layout 3"
    size_t at = stem.rfind('@');
    if (at != std::string::npos && at + 1 < stem.size() && stem.find_first_not_of("0123456789", at + 1) == std::string::npos) return "Layout " + stem.substr(at + 1);
    return "Layout 1";
}
bool ReadLayoutJson(const std::wstring& path, door::Json* j) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return door::Json::parse(s, *j) && j->str("format") == "lpc-construct";
}
std::string NameInFile(const std::string& stem) {
    for (const std::string& n : {stem, stem + ".autosave"}) {
        door::Json j;
        if (ReadLayoutJson(FileOf(n), &j) && !j.str("name").empty()) return j.str("name");
    }
    return "";
}
std::string LayoutNameFor(const std::string& base) {
    if (g_sess.active && base == g_sess.stem) { std::lock_guard<std::mutex> l(g_sessLock); if (!g_sess.name.empty()) return g_sess.name; }
    std::string n = NameInFile(base);
    return n.empty() ? DefaultLayoutName(base) : n;
}
std::string LayoutLabel() {   // toasts: "Arena test" in the mode, else the file stem as before
    if (g_sess.active && Stem() == g_sess.stem) { std::lock_guard<std::mutex> l(g_sessLock); return "\"" + g_sess.name + "\""; }
    return Stem();
}

ConstructProfile EditProfile() { ConstructProfile p; p.kind = CProfile::Empty; p.pickups = p.vs = g_mapSet.levelItems; return p; }
ConstructProfile PlayProfile() {
    ConstructProfile p = EditProfile();
    if (g_mapSet.mission) { p.kind = CProfile::Mission; p.pickups = p.vs = true; }
    return p;
}
bool SessMission() { return g_sess.active && g_mapSet.mission != 0; }
// load the session's map again (LP1 / dev room: the tables loaded now, so a bake's nav table stays while g_bake says so)
bool SessReload(std::string* why) {
    if (g_sess.map.game == 2) return WarpToLp2(g_sess.map.episode, g_sess.map.chapter, why);
    std::string t = Lp1CurrentTable();
    if (t.empty()) t = g_sess.map.game == 0 ? DevRoomTables("") : g_sess.map.lp1Table;
    return WarpToLp1Table(t, why);
}
void StartReload(Bake kind) {   // the reload's bookkeeping (BakeTick follows it to the end)
    g_bake = kind;
    g_reloadT0 = Now();
    g_bakeExits = AreaExitCount();
    g_reloadSeen = 0;
    g_bakedMap = g_map;
    g_bakeT0 = Now();
}
void OnMissionEnd(const char* why) {   // game thread, from the profile's gates: FrameWork acts (why may not outlive the call: kept as our own text)
    static const char* kEnds[] = {"clear", "crossing", "game over", "area change"};
    const char* lit = "end";
    for (const char* k : kEnds) if (why && !strcmp(why, k)) lit = k;
    g_sessEnd = lit;
}


unsigned long long PiecesHash() {
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) { for (size_t k = 0; k < n; k++) { h ^= ((const u8*)p)[k]; h *= 1099511628211ull; } };
    for (auto& i : g_items) {
        if (i.type != T::Piece) continue;
        mix(i.cls.data(), i.cls.size());
        long q[6] = {lroundf(i.pos[0] * 10.f), lroundf(i.pos[1] * 10.f), lroundf(i.pos[2] * 10.f), lroundf(i.yaw * 100.f),
                     lroundf(i.pitch * 100.f), lroundf(i.roll * 100.f)};   // Forge5: tilt
        mix(q, sizeof(q));
    }
    return h;
}
bool IsBakeTable(const std::string& t) {
    size_t sl = t.find_last_of("\\/");
    return door::Lower(sl == std::string::npos ? t : t.substr(sl + 1)).rfind("construct_bake_", 0) == 0;
}
std::vector<std::string> MapTables(bool* bakeLoaded) {   // the loaded tables without our bake table
    std::vector<std::string> v;
    std::string all = Lp1CurrentTable(), cur;
    if (bakeLoaded) *bakeLoaded = false;
    for (size_t k = 0; k <= all.size(); k++) {
        if (k == all.size() || all[k] == ';') {
            if (!cur.empty()) { if (IsBakeTable(cur)) { if (bakeLoaded) *bakeLoaded = true; } else v.push_back(cur); }
            cur.clear();
        } else cur += all[k];
    }
    return v;
}
// why: empty = no bake needed; else the reason one can't run (no tables)
bool NeedBake(std::string* cant) {
    cant->clear();
    if (!g_autoBake) return false;
    bool loaded = false;
    auto tables = MapTables(&loaded);
    int pieces = CountType(T::Piece);
    if (!pieces && !loaded) return false;
    if (loaded && g_bakedMap == g_map && g_bakedHash == PiecesHash()) return false;
    if (tables.empty()) { *cant = "this map isn't a converted one: AI paths ignore the blocks"; return false; }
    return true;
}

void EnsureHavok() {   // the last bake's Havok body, when that bake still matches (an area reload drops it)
    bool loaded = false;
    MapTables(&loaded);
    if (!g_bakedHk || !loaded || g_bakedMap != g_map || g_bakedHash != PiecesHash() || KitHavokStatus() != "none") return;
    std::string why;
    if (!KitHavokLoad(g_bakedStem, &why)) Log("construct: Havok body %s: %s", g_bakedStem.c_str(), why.c_str());
}

void DeleteOlderBakes(const std::string& map, const std::string& keepStem) {
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\construct\\bake\\";
    std::string keep = keepStem.substr(keepStem.find_last_of("\\/") + 1);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + std::wstring(map.begin(), map.end()) + L"_*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    int n = 0;
    do {
        std::wstring f = fd.cFileName;
        size_t dot = f.find_last_of(L'.');
        std::wstring ext = dot == std::wstring::npos ? L"" : f.substr(dot);
        std::string base = Narrow(f.substr(0, dot));
        std::string tail = base.size() > map.size() + 1 ? base.substr(map.size() + 1) : std::string();   // Forge8 (ForgeCheck 15)
        bool ours = !tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos;      // <map>_<number> only
        if (ours && (ext == L".lnv" || ext == L".hkx") && base != keep && DeleteFileW((dir + f).c_str())) n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (n) Log("construct: %d older bake file(s) of %s deleted", n, map.c_str());
}

bool InKillZone(const float p[3]);   // Forge8 (ForgeCheck 30): below
extern double g_zoneGrace, g_playStartAt;
bool EnterPlayAt(const Start& s, std::string* where) {
    if (!Me()) { *where = "not in gameplay"; return false; }
    const Item* sp = s.spawn ? Find(s.spawn) : nullptr;
    LeaveEditCamera();
    g_mode = Mode::Play;
    char b[128];
    if (sp) {
        TeleportMe(sp->pos, sp->yaw);
        g_gathered = GatherPartners(sp->pos, sp->yaw);
        _snprintf_s(b, _TRUNCATE, "player spawn #%u", sp->id);
    } else if (s.atCursor) {
        TeleportMe(s.pos, s.yaw);
        g_gathered = GatherPartners(s.pos, s.yaw);
        _snprintf_s(b, _TRUNCATE, "the cursor (no player spawn placed)");
    } else {
        _snprintf_s(b, _TRUNCATE, "where you stood");
    }
    *where = b;
    if (u8* me = Me()) { UnitPos(me, g_playStart); g_playStartYaw = sp ? sp->yaw : s.yaw; }   // Forge4: kill zones send you back here
    g_zoneGrace = InKillZone(g_playStart) ? GameNow() + 3.0 : 0.0;   // Forge8 (ForgeCheck 30): only a start inside a kill zone waits
    g_playStartAt = GameNow();       // Forge8: a death right at the start is explained (water, a drop)
    if (InKillZone(g_playStart)) *where += " (inside a kill zone: move the zone or the spawn)";
    g_zoneSoftSince = 0; g_tpFrom = 0;
    g_fxEpoch++;     // Forge8: effects and sounds fire again for the play-test
    Resync(false);   // spawners come alive now
    EnsureHavok();
    return true;
}

// Forge4: kill zones and teleporters, in play-test (notes\construct.md "Kill zones and teleporters"). Our own runtime,
// checked every frame at the safe point against your character's position. A kill zone (a box, turned by its yaw)
// sends you back to the play-test start: at once (hard) or after 10 s inside (soft, with a countdown). LP2's own death
// isn't used (in a borrowed campaign area it ends the chapter). A teleporter pad (1 m round) sends you to the next pad
// with the same channel, facing its arrow; you have to step off the pad you arrived on before it sends you again.
// Forge7: map settings at work (game thread, every frame while in gameplay): game speed in play-test (offline), physics
// gravity, weather and fog. Only what we changed is put back (Construct off: all of it), so the dev room's own weather
// switch and `dev time` keep working when the map leaves them alone
struct MapOwn { bool speed = false, gravity = false, weather = false, fog = false; } g_mapOwn;
bool HavokGravity(float g[3]) {   // the Havok world's gravity now (m / s^2, y up)
    u8* hv = nullptr;
    u8* w = nullptr;
    return Rd((void*)kHavokG, &hv) && hv && Rd(hv + 0x38, &w) && w && Rd(w + 0x10, &g[0]) && Rd(w + 0x14, &g[1]) && Rd(w + 0x18, &g[2]);
}
bool SetHavokGravity(const float* g) {   // nullptr: the game's own (sGameManager mHavokGravity)
    u8* hv = nullptr;
    u8* w = nullptr;
    if (!Rd((void*)kHavokG, &hv) || !hv || !Rd(hv + 0x38, &w) || !w) return false;
    __declspec(align(16)) float v[4] = {g ? g[0] : 0.f, g ? g[1] : 0.f, g ? g[2] : 0.f, 0.f};
    Lp2LockSnap snap;
    __try { ((SetGravity_t)kSetGravity)(hv, nullptr, g ? 1 : 0, v); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct.cpp:SetHavokGravity")) { return false; }
}
bool GameGravity(float g[3]) {   // sGameManager mHavokGravity: what the area asked for
    u8* gm = nullptr;
    return Rd((void*)kGameManagerG, &gm) && gm && Rd(gm + 0x511D0, &g[0]) && Rd(gm + 0x511D4, &g[1]) && Rd(gm + 0x511D8, &g[2]);
}
void MapSpeedBack() {   // Forge8 (ForgeCheck 19): our play-test speed goes, also with no player (loading, title, menus)
    u8* m = nullptr;
    if (g_mapOwn.speed && Rd((void*)kMainG, &m) && m) { Wr(m + 0x74, 1.f); g_mapOwn.speed = false; }
}
void MapTick() {
    bool on = g_mode != Mode::Off;
    u8* m = nullptr;
    if (Rd((void*)kMainG, &m) && m) {   // game speed: play-test only, never online
        float want = g_mode == Mode::Play && !NetOnline() ? g_mapSet.speed / 100.f : 1.f, cur = 1.f;
        if (want != 1.f) { if (Rd(m + 0x74, &cur) && cur != want) Wr(m + 0x74, want); g_mapOwn.speed = true; }
        else if (g_mapOwn.speed) { Wr(m + 0x74, 1.f); g_mapOwn.speed = false; }
    }
    float base[3], now[3];
    if (on && g_mapSet.gravity != 100 && GameGravity(base) && HavokGravity(now)) {   // physics gravity (a new area: again)
        float f = g_mapSet.gravity / 100.f, want[3] = {base[0] * f, base[1] * f, base[2] * f};
        if (fabsf(now[0] - want[0]) + fabsf(now[1] - want[1]) + fabsf(now[2] - want[2]) > 1e-3f && SetHavokGravity(want)) {
            if (!g_mapOwn.gravity) Log("construct: physics gravity %d%% (%.2f -> %.2f m/s2)", g_mapSet.gravity, now[1], want[1]);
            g_mapOwn.gravity = true;
        }
    } else if (g_mapOwn.gravity) {
        if (SetHavokGravity(nullptr)) Log("construct: physics gravity: the game's own again");
        g_mapOwn.gravity = false;
    }
    static const char* kWeather = "uPlanetEffectVFRWeather";
    static const char* kFog = "uColorFog";
    std::string w;
    bool hideW = on && !g_mapSet.weather, hideF = on && !g_mapSet.fog;
    if (hideW && !g_mapOwn.weather && !ShotClassHidden(kWeather)) { if (ShotHideClass(kWeather, true, &w)) g_mapOwn.weather = true; }
    else if (!hideW && g_mapOwn.weather) { ShotHideClass(kWeather, false, &w); g_mapOwn.weather = false; }
    if (hideF && !g_mapOwn.fog && !ShotClassHidden(kFog)) { if (ShotHideClass(kFog, true, &w)) g_mapOwn.fog = true; }
    else if (!hideF && g_mapOwn.fog) { ShotHideClass(kFog, false, &w); g_mapOwn.fog = false; }
}

double g_tengAt;              // Forge6: heat / cold zones: last tick, the rate in force, the zone you're in
float g_tengRate;
unsigned g_tengZone;
struct TengMate { u8* unit; float rate, teng; };
int g_partnerSaves;    // Forge8: partners a kill zone sent back (status partner_saves)
bool g_frozenShown;    // Forge8: the "cold takes your life" toast is up
using LifeGet_t = float(__fastcall*)(void* chr, void* edx);
using LifeSet_t = void(__fastcall*)(void* chr, void* edx, float v);
bool CharLife(u8* c, float* v) {   // uCharacterBase mLife getter 0x009B6F80 (stored XORed; cheats.cpp)
    Lp2LockSnap snap;
    __try { *v = ((LifeGet_t)0x009B6F80)(c, nullptr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct.cpp:CharLife")) { return false; }
}
bool SetCharLife(u8* c, float v) {   // setter 0x009B6FA0 (thiscall float, RET 4)
    Lp2LockSnap snap;
    __try { ((LifeSet_t)0x009B6FA0)(c, nullptr, v); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct.cpp:SetCharLife")) { return false; }
}
std::vector<TengMate> g_tengMates;   // Forge7: AI partners standing in a heat / cold zone this tick (status)
bool InZone(const Item& z, const float p[3]) {
    float d[3] = {p[0] - z.pos[0], p[1] - z.pos[1], p[2] - z.pos[2]}, l[3];
    RotOf(z).inverse(d, l);   // Forge6: in the zone's own frame (yaw, pitch, roll)
    return fabsf(l[0]) <= z.zsize[0] * 0.5f && fabsf(l[2]) <= z.zsize[2] * 0.5f && l[1] >= -20.f && l[1] <= z.zsize[1];
}
// Forge8 (ForgeCheck 30): a spot inside a (hard) kill zone of this mode
bool InKillZone(const float p[3]) {
    for (auto& z : g_items)
        if (z.type == T::Zone && z.cls != "heatzone" && z.cls != "coldzone" && !z.soft && InMode(z) && InZone(z, p)) return true;
    return false;
}
double g_zoneGrace;   // Forge8 (ForgeCheck 30): kill zones wait until then (3 s after a send-back / the start into a kill zone)
double g_playStartAt; // Forge8: when the play-test started (game time; 0 = said already)
void ZoneRespawn(const char* why) {
    const Item* best = nullptr;   // the first player spawn by order (in mode, not in a kill zone), else where this play-test started
    for (auto& i : g_items)
        if (i.type == T::Spawn && InMode(i) && !InKillZone(i.pos) && (!best || (unsigned)(i.order - 1) < (unsigned)(best->order - 1))) best = &i;   // Forge8: in mode
    if (!best && InKillZone(g_playStart)) Toast("Every way back is inside a kill zone: move the zone or the player spawn");
    float pos[3], yaw;
    if (best) { memcpy(pos, best->pos, 12); yaw = best->yaw; } else { memcpy(pos, g_playStart, 12); yaw = g_playStartYaw; }
    g_zoneGrace = InKillZone(pos) ? GameNow() + 3.0 : 0.0;   // Forge8 (ForgeCheck 30): 3 s only when the way back is inside one (no loop)
    TeleportMe(pos, yaw);
    GatherPartners(pos, yaw);   // Forge8: partners left far behind come along (as at play-test start)
    g_zoneSoftSince = 0;
    g_zoneSoftShown = -1;
    g_zoneKills++;
    Toast("%s: back to %s", why, best ? "the player spawn" : "the start");
    Log("construct: zone: %s -> (%.0f, %.0f, %.0f)", why, pos[0], pos[1], pos[2]);
}
void ZoneTick() {
    u8* me = Me();
    float p[3];
    if (!me || !UnitPos(me, p)) return;
    // Forge8 (new-user pass, aArea_2_01): a player spawn on the sea's surface (the cursor lands on its Havok plane)
    // kills you and the partners the moment the play-test starts. LP2 does the dying; we say why
    if (g_playStartAt > 0 && GameNow() - g_playStartAt < 4.0) {
        float life = 1.f;
        if (CharLife(me, &life) && life <= 0.f) {
            g_playStartAt = 0;
            Toast("You died right at the start: the player spawn is over water or a drop (both kill). Move it and play again");
        }
    } else g_playStartAt = 0;
    bool soft = false;
    float teng = 0.f;   // Forge6: heat / cold zones: T-ENG per second, summed
    const Item* tz = nullptr;
    for (auto& z : g_items) {
        if (z.type != T::Zone || !InMode(z) || !InZone(z, p)) continue;
        if (z.cls == "heatzone" || z.cls == "coldzone") { teng += z.cls == "heatzone" ? z.rate : -z.rate; tz = &z; continue; }
        if (!z.soft) { if (GameNow() < g_zoneGrace) continue; ZoneRespawn("Kill zone"); return; }
        soft = true;
    }
    {
        double now = GameNow();   // Forge8 (ForgeCheck 25)
        float dt = g_tengAt > 0 ? (float)(std::min)(0.25, now - g_tengAt) : 0.f;
        g_tengAt = now;
        g_tengRate = teng;
        float en = 0.f, mx = 0.f;
        if (teng != 0.f && dt > 0.f && Rd(me + 0x18E4, &en) && Rd(me + 0x18E0, &mx) && mx > 0.f)   // uCharacterBase mEnergy / mEnergyMax (f32)
            Wr(me + 0x18E4, (std::max)(0.f, (std::min)(mx, en + teng * dt)));
        // Forge8: LP1's empty gauge: in a cold zone with no T-ENG left your life drains (10 % of the most a second);
        // when it would run out you are sent back like a kill zone, with your life full again (LP2's own death would
        // end a borrowed chapter)
        if (teng < 0.f && dt > 0.f && Rd(me + 0x18E4, &en) && en <= 0.f) {
            float life = 0.f, lmax = 0.f;
            if (CharLife(me, &life) && Rd(me + 0x18D4, &lmax) && lmax > 0.f) {
                float next = life - lmax * 0.10f * dt;
                if (next <= 1.f) { ZoneRespawn("Frozen"); SetCharLife(me, lmax); return; }
                SetCharLife(me, next);
                if (!g_frozenShown) { g_frozenShown = true; Toast("No T-ENG left: the cold takes your life"); }
            }
        } else g_frozenShown = false;
        // Forge7: AI partners (line 13, the party) take the same flow while they stand in the zone. Solo / offline
        // only: in co-op each player's own game runs its zones for its own character
        g_tengMates.clear();
        bool thermal = false, kills = false;
        for (auto& z : g_items) if (z.type == T::Zone && InMode(z)) { if (z.cls == "heatzone" || z.cls == "coldzone") thermal = true; else kills = true; }
        if ((thermal || kills) && dt > 0.f && !NetOnline())
            for (auto& h : SpawnHumans()) {
                u8* u = (u8*)h.unit;
                if (h.line != 13 || u == me) continue;
                DWORD f = 0;
                float q[3];
                if (!Rd(u + 4, &f) || !(f & 0x400) || !UnitPos(u, q)) continue;   // frozen (party off)
                float r = 0.f;
                bool dead = false;
                for (auto& z : g_items) {
                    if (z.type != T::Zone || !InMode(z) || !InZone(z, q)) continue;
                    if (z.cls == "heatzone" || z.cls == "coldzone") r += z.cls == "heatzone" ? z.rate : -z.rate;
                    else dead = true;   // Forge8: a kill zone (hard or soft) sends a partner back at once
                }
                float mp[3];
                if (dead && UnitPos(me, mp)) {   // back beside you (you stand on a floor; LP2 settles them from there)
                    float to[3] = {mp[0] + 60.f * (float)(g_partnerSaves % 3 - 1), mp[1] + 20.f, mp[2] + 60.f};
                    Wr(u + 0x30, to[0]); Wr(u + 0x34, to[1]); Wr(u + 0x38, to[2]);
                    g_partnerSaves++;
                    Log("construct: partner %p in a kill zone -> back to the start", u);
                    continue;
                }
                if (r == 0.f) continue;
                float pe = 0.f, pm = 0.f;
                if (!Rd(u + 0x18E4, &pe) || !Rd(u + 0x18E0, &pm) || pm <= 0.f) continue;
                pe = (std::max)(0.f, (std::min)(pm, pe + r * dt));
                Wr(u + 0x18E4, pe);
                g_tengMates.push_back({u, r, pe});
            }
        unsigned zid = tz ? tz->id : 0;
        if (zid != g_tengZone) {
            g_tengZone = zid;
            if (tz) Toast(teng > 0 ? "Heat zone: T-ENG +%.0f / s" : "Cold zone: T-ENG %.0f / s", teng);
        }
    }
    if (soft) {
        double now = GameNow();   // Forge8 (ForgeCheck 25)
        if (g_zoneSoftSince == 0) g_zoneSoftSince = now;
        int left = (int)ceil(10.0 - (now - g_zoneSoftSince));
        if (left <= 0) { ZoneRespawn("Out of bounds"); return; }
        if (left != g_zoneSoftShown) { g_zoneSoftShown = left; Toast("Out of bounds: back in %d s", left); }
    } else if (g_zoneSoftSince != 0) {
        g_zoneSoftSince = 0;
        g_zoneSoftShown = -1;
        Toast("Back in bounds");
    }
    // teleporters
    const Item* on = nullptr;
    for (auto& t : g_items)
        if (t.type == T::Teleport && InMode(t) && fabsf(p[0] - t.pos[0]) + fabsf(p[2] - t.pos[2]) < 100.f && p[1] - t.pos[1] > -60.f && p[1] - t.pos[1] < 200.f) on = &t;
    if (!on) { g_tpFrom = 0; return; }
    if (on->id == g_tpFrom) return;
    size_t at = 0;
    for (size_t k = 0; k < g_items.size(); k++) if (&g_items[k] == on) at = k;
    for (size_t n = 1; n < g_items.size(); n++) {
        const Item& d = g_items[(at + n) % g_items.size()];
        if (d.type != T::Teleport || d.channel != on->channel || !InMode(d)) continue;
        TeleportMe(d.pos, d.yaw);
        GatherPartners(d.pos, d.yaw);   // Forge8: partners take the teleporter with you
        g_tpFrom = d.id;
        g_teleports++;
        Log("construct: teleporter #%u -> #%u (channel %d)", on->id, d.id, on->channel);
        return;
    }
}

bool EnterPlay(unsigned spawnId, std::string* why, std::string* where) {
    if (!Me()) { *why = "not in gameplay"; return false; }
    Start s;
    if (!ChooseStart(spawnId, &s, why)) return false;
    return EnterPlayAt(s, where);
}

// the play key / door "play": bakes first when the blocks changed (force: always), else plays at once
bool RequestPlay(unsigned spawnId, bool allowBake, bool force, std::string* why, std::string* where) {
    if (!Me()) { *why = "not in gameplay"; return false; }
    if (NetOnline()) { *why = "Construct works in offline games only (no co-op editing yet)"; return false; }   // Forge8 (ForgeCheck 23)
    if (g_bake != Bake::Idle) { *why = "the nav is being built"; return false; }
    Start s;
    if (!ChooseStart(spawnId, &s, why)) return false;
    std::string cant;
    bool need = allowBake && (NeedBake(&cant) || (force && !MapTables(nullptr).empty()));
    if (need) {
        door::Json j = door::Json::Object(), t = door::Json::Array(), it = door::Json::Array();
        j["native"] = Narrow(g_gameDir + L"\\nativePC");
        j["map"] = g_map;
        for (auto& x : MapTables(nullptr)) t.push(door::Json(x));
        j["tables"] = t;
        int n = 0;
        for (auto& i : g_items) {
            if (i.type != T::Piece) continue;
            door::Json e = door::Json::Object(), p = door::Json::Array();
            e["id"] = i.id;
            e["class"] = i.cls;
            for (int k = 0; k < 3; k++) p.push(door::Json((double)i.pos[k]));
            e["pos"] = p;
            e["yaw"] = (double)i.yaw;
            e["pitch"] = (double)i.pitch;   // Forge5
            e["roll"] = (double)i.roll;
            it.push(e);
            n++;
        }
        j["items"] = it;
        j["slope"] = 50.0;
        std::string w;
        if (BakeLaunch(g_map, j.dump(), &w)) {
            g_jobHash = PiecesHash();
            g_jobPieces = n;
            g_bakeStart = s;
            g_bake = Bake::Building;
            g_bakeT0 = Now();
            g_bakeErr.clear();
            *where = "building the nav (" + std::to_string(n) + " blocks)";
            return true;
        }
        cant = "nav not rebuilt: " + w;
        g_bakeErr = w;
    }
    if (SessMission()) {   // Forge9: MISSION on: the map loads again with its mission (it starts from its beginning)
        ConstructProfileSet(PlayProfile());
        std::string w;
        if (!SessReload(&w)) { ConstructProfileSet(EditProfile()); *why = "the mission can't start: " + w; return false; }
        g_bakeStart = s;
        StartReload(Bake::Reloading);
        g_reloadBake = false;
        *where = "the mission's start";
        return true;
    }
    if (!EnterPlayAt(s, where)) { *why = *where; return false; }
    if (!cant.empty()) *where += "; " + cant;
    return true;
}

void BakeTick() {
    if (g_bake == Bake::Building) {
        BakeResult r;
        int st = BakePoll(&r);
        if (st == 1) return;
        if (st == 0) r.error = "the bake stopped";
        if (r.ok) {
            std::string tl = r.table;
            for (auto& x : MapTables(nullptr)) tl += ";" + x;
            std::string w;
            if (g_sess.active) ConstructProfileSet(PlayProfile());   // Forge9: MISSION on: the reload starts the mission
            if (WarpToLp1Table(tl, &w)) {
                g_bake = Bake::Reloading;
                g_reloadBake = true;
                g_reloadT0 = Now();   // Forge8 (ForgeCheck 13): the reload's own clock (a bake may take minutes)
                g_bakeExits = AreaExitCount();
                g_reloadSeen = 0;
                g_bakedHash = g_jobHash;
                g_bakedMap = g_map;
                g_bakedStem = r.stem;
                g_bakedHk = r.hkx;
                g_bakeSecs = r.seconds;
                return;
            }
            r.error = "reload refused: " + w;
        }
        g_bake = Bake::Idle;
        g_bakeErr = r.error;
        std::string where;
        if (g_mode == Mode::Edit && EnterPlayAt(g_bakeStart, &where)) Toast("Play (nav not rebuilt: %s)", r.error.c_str());
        else Toast("Nav not rebuilt: %s", r.error.c_str());
        return;
    }
    if (g_bake != Bake::Reloading && g_bake != Bake::EditReload) return;
    std::string ws;
    WarpState w = WarpStatus(&ws);
    if (w == WarpState::Failed) {   // Forge8 (ForgeCheck 13): the reload was refused or failed: back to editing
        if (g_bake == Bake::EditReload) { g_bake = Bake::Idle; Toast("The reload failed (%s): press the Construct key to edit", ws.c_str()); return; }   // Forge9
        g_bake = Bake::Idle;
        g_bakeErr = "the reload failed: " + ws;
        Toast("Play-test: the reload failed (%s); still editing", ws.c_str());
        return;
    }
    bool fresh = AreaExitCount() != g_bakeExits && Me() && w != WarpState::Loading && w != WarpState::Menus;
    if (!fresh) {
        if (Now() - g_reloadT0 > 90.0) { g_bake = Bake::Idle; g_bakeErr = "the reload took too long"; Toast("Play-test: the reload took too long; press the Construct key to edit"); }
        return;
    }
    if (g_map != g_bakedMap) {   // Forge8 (ForgeCheck 15): it ended on another map (a warp meanwhile): no play-test there
        g_bake = Bake::Idle;
        Toast("Play-test cancelled: you are on another map now");
        return;
    }
    if (g_reloadSeen == 0) { g_reloadSeen = Now(); return; }
    if (Now() - g_reloadSeen < 1.0) return;   // let the new area settle (units, partners) before we place ours
    if (g_bake == Bake::EditReload) {   // Forge9: back to editing on the map without its mission
        g_bake = Bake::Idle;
        std::string why;
        if (EnterEdit(&why)) Toast("Edit: %s (%u items)%s", LayoutLabel().c_str(), (unsigned)g_items.size(), g_mapSet.mission ? "; the mission starts again at the next play-test" : "");
        else Toast("Edit: %s", why.c_str());
        return;
    }
    g_bake = Bake::Idle;
    std::string where;
    EnterPlayAt(g_bakeStart, &where);
    bool missionNow = ConstructProfileNow().kind == CProfile::Mission;
    if (!g_reloadBake) { Toast("Play: the mission starts from its beginning (%.1f s); you start at %s", Now() - g_bakeT0, where.c_str()); return; }   // Forge9
    DeleteOlderBakes(g_map, g_bakedStem);
    Toast("Play: nav rebuilt for %d blocks (%.1f s)%s; you start at %s", g_jobPieces, Now() - g_bakeT0, missionNow ? ", the mission starts" : "", where.c_str());
}

void TurnOff() {
    if (g_bake == Bake::Building) { BakeCancel(); g_bake = Bake::Idle; }
    DespawnAll();
    ReleasedTick(true);   // Forge8 (ForgeCheck 11)
    if (g_mode == Mode::Edit) LeaveEditCamera();
    g_mode = Mode::Off;
    if (KitHavokStatus() != "none") { std::string w; KitHavokLoad("", &w); }   // Forge8 (ForgeCheck 21): the bake's physics body
}

// ---------------------------------------------------------------- actions (input -> game thread)
enum class Act { Toggle, Primary, Secondary, Rotate, RotReset, Delete, Dup, Undo, Redo, GridUp, GridDown, RotUp, RotDown,
                 Carry, Save, Load, PalNext, PalPrev, PalSet, Hold, Nudge, Lock, Prop, Pitch, Roll, NudgeAxes,   // Forge5: tilt, nudge axes
                 SelToggle, SelBox, SelAll, PrefabSave, Floor,   // Forge6: selection, prefabs, drop to floor
                 PrefabRename, PrefabDelete,                     // Forge7: the library's prefab rows
                 Answer };                                       // Forge8: yes / no to a question (arg 1 / 0, id = the Ask)
struct Action { Act a; int arg; unsigned id; float val; std::string text; };   // Forge7: text = prefab name(s)
std::mutex g_actLock;
std::deque<Action> g_acts;
void Push(Act a, int arg = 0, unsigned id = 0, float val = 0.f) { std::lock_guard<std::mutex> l(g_actLock); if (g_acts.size() < 64) g_acts.push_back({a, arg, id, val, std::string()}); }
void PushText(Act a, const std::string& text) { std::lock_guard<std::mutex> l(g_actLock); if (g_acts.size() < 64) g_acts.push_back({a, 0, 0u, 0.f, text}); }

// the properties panel's fields (ConstructProp in construct.h): one Set edit per change, so undo / redo and co-op work
bool ResetRotation(unsigned id, std::string* why);   // Forge5 (below)
bool DropToFloor(unsigned id, std::string* why);   // Forge6 (below)
bool SnapNow(unsigned id, std::string* why);
// Forge8 (ForgeCheck A): questions before load / save replace something. The game thread asks (g_ask); the Present
// thread answers with Act::Answer (Enter / A yes, Esc / B no); the UI draws the panel (ConstructView::ask)
enum class Ask { None, LoadSaved, Recover, LoadOver, SaveOver, SaveEmpty, Leave };
Ask g_ask = Ask::None;
std::string g_askText, g_askYes, g_askNo, g_askTitle;
std::atomic<int> g_askAtomic{0};
void AskFor(Ask k, const std::string& text, const char* yes, const char* no) {
    g_ask = k; g_askText = text; g_askYes = yes; g_askNo = no; g_askAtomic = (int)k;
    g_askTitle = k == Ask::Leave ? "LEAVE CONSTRUCT" : "SAVED LAYOUT";
}
void AskClear() { g_ask = Ask::None; g_askText.clear(); g_askAtomic = 0; }
std::string KeptNote() { return g_kept.empty() ? std::string() : ", " + std::to_string(g_kept.size()) + " left out kept"; }
void Resync(bool killSpawners);
bool SaveNow(bool sure, std::string* why) {
    if (g_mode == Mode::Off || g_map.empty()) { *why = "open Construct on a map first (the Construct key)"; return false; }   // ForgeCheck 10
    int had = FileItemCount(FileOf(Stem()));
    char b[256];
    if (!sure && had != -1 && !g_known.count(Stem())) {
        if (had == -2) _snprintf_s(b, _TRUNCATE, "This map has a saved layout that can't be read (damaged).\nReplace it? The old file goes to lpc\\construct\\backup.");
        else _snprintf_s(b, _TRUNCATE, "This map has a saved layout (%d items, %s)\nthat you haven't loaded. Replace it?\nThe old one goes to lpc\\construct\\backup.", had, FileClock(FileOf(Stem())).c_str());
        AskFor(Ask::SaveOver, b, "replace it", "keep it");
        return true;
    }
    if (!sure && had > 0 && g_items.empty() && g_kept.empty()) {
        _snprintf_s(b, _TRUNCATE, "Save an empty layout over the saved one (%d items)?\nThe old one goes to lpc\\construct\\backup.", had);
        AskFor(Ask::SaveEmpty, b, "save empty", "keep it");
        return true;
    }
    if (!SaveFile(Stem(), why)) return false;
    g_dirty = false;
    Toast("Saved %s (%u items%s)", LayoutLabel().c_str(), (unsigned)g_items.size(), KeptNote().c_str());
    return true;
}
bool LoadNow(bool sure, std::string* why, const std::string& from = std::string()) {
    if (g_mode == Mode::Off || g_map.empty()) { *why = "open Construct on a map first (the Construct key)"; return false; }
    std::string name = from.empty() ? Stem() : from;
    if (FileItemCount(FileOf(name)) == -1) { *why = "this map has no saved layout yet (Ctrl+S saves one)"; return false; }
    if (!sure && g_dirty && !g_items.empty()) {
        AskFor(Ask::LoadOver, "Load the saved layout?\nYour unsaved changes here go (an auto-save of them is kept).", "load", "keep editing");
        return true;
    }
    if (g_dirty && !g_items.empty()) { std::string w; if (SaveFile(Stem() + ".autosave", &w)) Log("construct: unsaved work kept in %s.autosave.json before a load", g_map.c_str()); }
    std::string note;
    if (!LoadFile(name, why, &note)) return false;
    if (name != Stem()) { g_dirty = true; g_known.insert(Stem()); }   // a recovered auto-save: not yet the map's save
    if (g_mode == Mode::Edit) Resync(true);
    Toast("%s %s (%u items%s)", name != Stem() ? "Recovered the auto-save of" : "Loaded", LayoutLabel().c_str(), (unsigned)g_items.size(), note.c_str());
    return true;
}
// entering edit on a map with nothing placed: offer its auto-save when that is newer, else its saved layout
void OfferSaved(bool afterRecover = false) {
    if (!g_items.empty() || g_known.count(Stem())) return;
    std::wstring sf = FileOf(Stem()), af = FileOf(Stem() + ".autosave");
    int n = FileItemCount(sf), na = FileItemCount(af);
    char b[256];
    if (!afterRecover && na > 0 && (n == -1 || FileTime(af) > FileTime(sf))) {
        _snprintf_s(b, _TRUNCATE, "An auto-save of this map (%d items, %s)\nis newer than its saved layout. Load the auto-save?", na, FileClock(af).c_str());
        AskFor(Ask::Recover, b, "load the auto-save", n == -1 ? "start empty" : "not this one");   // Forge8: then the saved layout is offered
    } else if (n >= 0) {
        _snprintf_s(b, _TRUNCATE, "This map has a saved layout (%d items, %s).\nLoad it?", n, FileClock(sf).c_str());
        AskFor(Ask::LoadSaved, b, "load", "start empty");
    } else if (n == -2) {
        AskFor(Ask::LoadSaved, "This map's saved layout can't be read (damaged).\nTry to load what can be read?", "try", "start empty");
    }
}

// Forge8 (ForgeCheck 27): back to normal play from the map settings; unsaved work asks first and goes to the auto-save
void SessLeave(bool save, bool toMapScreen);   // Forge9 (below)
bool LeaveNow(bool sure, std::string* why) {
    if (g_mode == Mode::Off) { *why = "Construct is already off"; return false; }
    if (g_sess.active) {   // Forge9: in the mode, leaving goes back to the main menu
        if (!sure && g_dirty && !g_items.empty()) {
            AskFor(Ask::Leave, "Leave to the main menu with unsaved changes?\nThey are kept in this layout's auto-save (CONTINUE opens it).", "leave", "stay");
            return true;
        }
        SessLeave(false, false);
        return true;
    }
    bool unsaved = g_dirty && !g_items.empty();
    if (!sure && unsaved) {
        AskFor(Ask::Leave, "Leave Construct with unsaved changes?\nThey are kept in this map's auto-save (offered next time).", "leave", "stay");
        return true;
    }
    if (unsaved) { std::string w; if (!SaveFile(Stem() + ".autosave", &w)) Log("construct: leave: auto-save: %s", w.c_str()); }
    TurnOff();
    Toast("Construct is off: normal play (the Construct key opens it again)");
    return true;
}
// Forge9: the session ends: save (asked by the pause menu) or keep unsaved work in the auto-save, editor off, then
// LP2 goes to the title (our pause menu's quit). The profile and the progress block stay until the title is up
// (ConstructModeAtTitle), so nothing on the way out writes campaign progress.
void SessLeave(bool save, bool toMapScreen) {
    std::string w;
    if (save && g_mode != Mode::Off && !g_map.empty()) { if (SaveFile(Stem(), &w)) g_dirty = false; else Toast("Not saved: %s (kept in the auto-save)", w.c_str()); }
    if (g_dirty && !g_items.empty() && !g_map.empty() && SaveFile(Stem() + ".autosave", &w))
        Log("construct: leave: unsaved work kept in %s.autosave.json", g_map.c_str());
    if (g_bake == Bake::Building) BakeCancel();
    g_bake = Bake::Idle;
    TurnOff();
    AskClear();
    {
        std::lock_guard<std::mutex> l(g_sessLock);
        g_sess.leaving = true;
        g_sess.toMapScreen = toMapScreen;
        g_sess.enterAt = 0;
    }
    IngameRequestAction(4);   // quit to the title (ui_ingame.cpp: LP2's scene change to aTitle)
    Log("construct: mode: leaving %s to the main menu%s", g_map.c_str(), toMapScreen ? " (map screen)" : "");
}
std::atomic<bool> g_openMapSettings{false};   // Forge9: the pause menu's MAP SETTINGS (the Present thread opens the panel)
bool SetMap(int field, float val, std::string* why);
// Forge9: the session's game-thread side, every frame in gameplay: the editor comes up on arrival (and after a reload
// we didn't ask for), the pause menu's requests, a mission's end (back to editing)
void SessTick() {
    if (!g_sess.active || g_sess.leaving) return;
    g_sessUnsaved = g_dirty && !g_items.empty();
    std::string why;
    if (int r = g_sessReq.exchange(0)) {
        if (r == 1) { if (!SaveNow(false, &why)) Toast("Not saved: %s", why.c_str()); }
        else if (r == 2) { if (!LoadNow(false, &why)) Toast("%s", why.c_str()); }
        else if (r == 3) g_openMapSettings = true;
        else if (r == 4 || r == 5) { SessLeave(r == 5, false); return; }
        else if (r == 6 || r == 7) { SessLeave(r == 7, true); return; }
    }
    if (int k = g_sessNameKind.exchange(0)) {   // Forge9: SAVE AS NEW / RENAME from the pause menu
        std::string typed, oldStem, oldName;
        { std::lock_guard<std::mutex> l(g_sessLock); typed = g_sessNameText; oldStem = g_sess.stem; oldName = g_sess.name; }
        std::string n = ConstructLayoutCleanName(typed);
        if (n.empty()) n = k == 1 ? ConstructLayoutSuggest(g_map) : oldName;
        if (k == 1) {
            std::string st = ConstructLayoutNewStem(g_map);
            n = ConstructLayoutUniqueName(g_map, n, "");
            { std::lock_guard<std::mutex> l(g_sessLock); g_sess.stem = st; g_sess.name = n; }
            if (SaveFile(st, &why)) {
                g_dirty = false;
                Toast("Saved as a new layout \"%s\" (%u items); \"%s\" stays as it was", n.c_str(), (unsigned)g_items.size(), oldName.c_str());
                Log("construct: mode: save as new %s \"%s\" (from %s)", st.c_str(), n.c_str(), oldStem.c_str());
            } else {
                { std::lock_guard<std::mutex> l(g_sessLock); g_sess.stem = oldStem; g_sess.name = oldName; }
                Toast("Not saved: %s", why.c_str());
            }
        } else {
            n = ConstructLayoutUniqueName(g_map, n, oldStem);
            { std::lock_guard<std::mutex> l(g_sessLock); g_sess.name = n; }
            bool files = FileItemCount(FileOf(oldStem)) >= 0 || FileItemCount(FileOf(oldStem + ".autosave")) >= 0;
            if (files && !ConstructLayoutRename(g_map, oldStem, n, &why)) {
                { std::lock_guard<std::mutex> l(g_sessLock); g_sess.name = oldName; }
                Toast("Not renamed: %s", why.c_str());
            } else Toast("Renamed to \"%s\"%s", n.c_str(), files ? "" : " (saved with that name)");
        }
    }
    if (const char* end = g_sessEnd.exchange(nullptr)) {
        Log("construct: mode: the mission ended (%s) in %s", end, g_mode == Mode::Play ? "a play-test" : "edit");
        if (g_mode == Mode::Play && g_bake == Bake::Idle) {
            ConstructProfileSet(EditProfile());
            DespawnAll();
            if (SessReload(&why)) {
                StartReload(Bake::EditReload);
                g_mode = Mode::Off;
                Toast(!strcmp(end, "clear") ? "Mission complete: back to editing (the map reloads)"
                    : !strcmp(end, "crossing") ? "The mission went on to its next stage: back to editing here (the map reloads)"
                    : !strcmp(end, "game over") ? "Game over: back to editing (the map reloads)"
                    : "The mission ended: back to editing (the map reloads)");
            } else Toast("The mission ended; the map can't reload (%s): the Construct key edits", why.c_str());
        }
    }
    if (g_sess.enterAt > 0 && Now() >= g_sess.enterAt && g_bake == Bake::Idle) {
        WarpState w = WarpStatus(nullptr);
        if (w == WarpState::Loading || w == WarpState::Menus) return;
        g_sess.enterAt = 0;
        if (g_sess.resumePlay) {   // Forge9 12-23: the mission goes on from its checkpoint, with the layout back in it
            g_sess.resumePlay = false;
            std::string where;
            if (EnterPlayAt(Start(), &where)) {
                Log("construct: mode: checkpoint reload in a mission play-test: playing on (%u items)", (unsigned)g_items.size());
                Toast("Checkpoint: the mission goes on from it, your layout is back.   Construct key: edit");
                return;
            }
        }
        if (g_mode == Mode::Play) DespawnAll();
        if (!EnterEdit(&why)) { Toast("Construct: %s", why.c_str()); return; }
        if (!g_sess.arrived) {
            g_sess.arrived = true;
            g_sessLoading = false;
            g_known.insert(Stem());   // the map screen chose CONTINUE or NEW: saving needs no "replace?" question
            if (g_sess.cont) {   // the newest of the saved layout and its auto-save
                std::wstring sf = FileOf(Stem()), af = FileOf(Stem() + ".autosave");
                int n = FileItemCount(sf), na = FileItemCount(af);
                bool fromAuto = na > 0 && (n < 0 || FileTime(af) > FileTime(sf));
                if (!LoadNow(true, &why, fromAuto ? Stem() + ".autosave" : std::string())) Toast("Can't load the layout: %s", why.c_str());
            } else {   // NEW: an empty layout, even when the last session on this map left its items in memory (the
                       // title isn't an area we see change, so dev -> title -> dev kept them; found 2026-12-22)
                DespawnAll();
                ClearGrab();
                g_sel.clear();
                g_items.clear(); g_undo.clear(); g_redo.clear(); g_kept.clear();
                g_nextId = 1; g_hover = 0; g_dirty = false;
                g_mapSet = MapSet();
                if (FileItemCount(FileOf(Stem())) != -1) g_known.erase(Stem());   // NEW over a saved layout: saving asks first
            }
            if (g_mapSet.mission != g_sess.mission) SetMap(kPropMapMission, (float)g_sess.mission, &why);
            Toast("\"%s\"%s%s.   Esc: menu   %s play-test   H: all keys", ConstructModeLayoutName().c_str(), g_items.empty() ? " (new)" : "",
                  g_mapSet.mission ? ", mission ON in play-tests" : "", "Construct key:");
            Log("construct: mode: editing %s (%s, %u items, mission %s)", g_map.c_str(), g_sess.cont ? "continue" : "new",
                (unsigned)g_items.size(), g_mapSet.mission ? "on" : "off");
        } else Toast("Edit: %s (%u items)", LayoutLabel().c_str(), (unsigned)g_items.size());
    }
}

bool SetMap(int field, float val, std::string* why) {   // Forge7: one undoable change of the map settings
    if (field == kPropMapLeave) return LeaveNow(false, why);   // Forge8 (ForgeCheck 27)
    if (field == kPropMapLoad) return LoadNow(false, why);   // Forge8: pad / mouse way to load (the map settings)
    if (field == kPropMapAutoSave) {   // Forge8: minutes (0 = off), kept in LPC.ini
        int m = (std::max)(0, (std::min)(30, (int)lroundf(val)));
        ConstructSetAutoSave(m);
        return true;
    }
    Edit e;
    e.op = Edit::Map;
    e.map = g_mapSet;
    switch (field) {
    case kPropMapSpeed: e.map.speed = (std::max)(25, (std::min)(200, (int)lroundf(val))); break;
    case kPropMapGravity: e.map.gravity = (std::max)(0, (std::min)(300, (int)lroundf(val))); break;
    case kPropMapWeather: e.map.weather = val != 0.f; break;
    case kPropMapFog: e.map.fog = val != 0.f; break;
    case kPropMapPreview: e.map.preview = (std::max)(-1, (std::min)(kModeCount - 1, (int)lroundf(val))); break;
    case kPropMapMission: e.map.mission = val != 0.f ? 1 : 0; break;   // Forge9: used by the next play-test (edit is always EMPTY)
    case kPropMapLevelItems: e.map.levelItems = val != 0.f; break;     // Forge9: the map reloads (below)
    default: *why = "not a map setting (speed, gravity, weather, fog, preview, mission, levelitems)"; return false;
    }
    if (e.map == g_mapSet) return true;
    bool reload = e.map.levelItems != g_mapSet.levelItems && g_sess.active && g_mode == Mode::Edit;
    if (!Do({e}, why)) return false;
    if (field == kPropMapMission)
        Toast(g_mapSet.mission ? "Mission ON: play-tests run the level's own mission from its start, with your layout in it"
                               : "Mission OFF: play-tests run on the empty map");
    if (reload) {   // Forge9: the level's pickups / Vital Suits come or go with a reload (your layout stays in memory)
        ConstructProfileSet(EditProfile());
        std::string w;
        if (SessReload(&w)) { StartReload(Bake::EditReload); Toast("Level pickups %s: the map reloads, your layout stays", g_mapSet.levelItems ? "on" : "off"); }
        else Toast("Level pickups: applies at the next load (%s)", w.c_str());
    }
    return true;
}
bool SetProp(unsigned id, int field, float val, std::string* why) {
    if (id == kConstructMapId) return SetMap(field, val, why);   // Forge7
    Item* it = Find(id);
    if (!it) { *why = "no item #" + std::to_string(id); return false; }
    if (it->locked && field != kPropLock) { *why = "#" + std::to_string(id) + " is locked (L unlocks)"; return false; }
    if (g_grab == id && field >= kPropX && field <= kPropRoll) ClearGrab();   // Forge5: typed coordinates put down what you hold
    Edit e;
    e.op = Edit::Set;
    e.id = id;
    e.item = Data(*it);
    switch (field) {
    case kPropTeam: e.item.team = (std::max)(0, (std::min)(4, (int)val)); break;
    case kPropOrder: e.item.order = (std::max)(0, (std::min)(99, (int)val)); break;
    case kPropRespawn: e.item.respawn = (std::max)(0.f, (std::min)(3600.f, val)); break;
    case kPropAmmo: if (it->type != T::Weapon) { *why = "ammo: weapons only"; return false; } e.item.ammo = (std::max)(0, (std::min)(9999, (int)val)); break;
    case kPropCount: if (it->type != T::Spawner) { *why = "count: spawners only"; return false; } e.item.count = (std::max)(1, (std::min)(8, (int)val)); break;
    case kPropType: {
        int k = (int)val;
        if (k < 0 || k >= (int)g_palette.size() || g_palette[k].type != it->type) { *why = "not a type for this item"; return false; }
        e.item.cls = g_palette[k].cls;
        break;
    }
    case kPropLock: e.item.locked = val != 0.f; break;
    case kPropYaw: e.item.yaw = WrapYaw(val); break;
    case kPropWidth: case kPropHeight: case kPropDepth:
        if (it->type != T::Zone) { *why = "size: kill zones only"; return false; }
        e.item.zsize[field == kPropWidth ? 0 : field == kPropHeight ? 1 : 2] = (std::max)(50.f, (std::min)(20000.f, val));
        break;
    case kPropSoft: if (it->type != T::Zone) { *why = "soft: kill zones only"; return false; } e.item.soft = val != 0.f; break;
    case kPropX: case kPropY: case kPropZ:   // Forge8 (ForgeCheck 7): the range a layout file accepts
        if (!_finite(val) || fabsf(val) > 1e7f) { *why = "out of range: positions go to 100 km (100000 m) either way"; return false; }
        e.item.pos[field - kPropX] = val;
        break;
    case kPropPitch: case kPropRoll:
        if (!Tilts(it->type)) { *why = "only building blocks and kill zones tilt"; return false; }
        (field == kPropPitch ? e.item.pitch : e.item.roll) = WrapTilt(val);
        break;
    case kPropStyle: {   // Forge10: the next pieces you place get the same surface
        if (it->type != T::Piece) { *why = "surface: building blocks only"; return false; }
        const auto& st = KitStyles();
        if (st.empty()) { *why = "the kit has no surface styles (run work\\lp1-port\\construct_kit.py)"; return false; }
        int n = (int)st.size(), k = (((int)lroundf(val)) % n + n) % n;
        e.item.style = st[k].id;
        g_pieceStyle = st[k].id;
        break;
    }
    case kPropResetRot: if (g_grab == id) ClearGrab(); return ResetRotation(id, why);
    case kPropSnapNow: if (g_grab == id) ClearGrab(); return SnapNow(id, why);
    case kPropRate: if (it->type != T::Zone || it->cls == "killzone") { *why = "rate: heat / cold zones only"; return false; } e.item.rate = (std::max)(1.f, (std::min)(1000.f, val)); break;
    case kPropFloor: if (g_grab == id) ClearGrab(); return DropToFloor(id, why);
    case kPropChannel: if (it->type != T::Teleport) { *why = "channel: teleporters only"; return false; } e.item.channel = (std::max)(1, (std::min)(9, (int)val)); break;
    case kPropModes: e.item.modes = (int)val & ((1 << kModeCount) - 1); break;   // Forge7: gametype labels
    case kPropColour: if (it->type != T::Light) { *why = "colour: lights only"; return false; } e.item.colour = ((int)lroundf(val) % ConstructFxColourCount() + ConstructFxColourCount()) % ConstructFxColourCount(); break;   // Forge8
    case kPropBright: if (it->type != T::Light) { *why = "brightness: lights only"; return false; } e.item.bright = (std::max)(0.05f, (std::min)(8.f, val)); break;
    case kPropRange: if (it->type != T::Light) { *why = "range: lights only"; return false; } e.item.range = (std::max)(100.f, (std::min)(5000.f, val)); break;
    case kPropRequest: {
        if (it->type != T::Sound) { *why = "request: sound emitters only"; return false; }
        e.item.request = (std::max)(0, (std::min)(65535, (int)lroundf(val)));
        bool have = false;
        for (auto& r : ConstructFxRequests(it->cls)) have = have || r.number == e.item.request;
        if (!have) { *why = "the bank has no request " + std::to_string(e.item.request); return false; }
        break;
    }
    default: *why = "unknown setting"; return false;
    }
    return Do({e}, why);
}

Item PaletteItem(const float pos[3], float yaw) {
    Item it;
    const Pal& p = g_palette[(std::min)(g_pal, (int)g_palette.size() - 1)];
    it.type = p.type;
    it.cls = p.cls;
    memcpy(it.pos, pos, 12);
    it.yaw = yaw;
    if (it.type == T::Piece) it.style = g_pieceStyle;   // Forge10: the surface chosen last ("" = each piece's default)
    return it;
}
float FacingYaw() {   // the way the camera looks, snapped
    float y = atan2f(g_cur.fwd[0], g_cur.fwd[2]) / kDeg;
    return SnapF(y, RotStep());
}

bool PlacePrefab(const std::string& name, const float pos[3], float yaw, std::string* why);
bool Place(std::string* why, unsigned* id) {
    if (g_palette.empty()) { *why = "empty palette"; return false; }
    {
        const Pal& p = g_palette[(std::min)(g_pal, (int)g_palette.size() - 1)];
        if (p.type == T::Prefab) {   // Forge6: a prefab: all its items, selected
            size_t n0 = g_items.size();
            if (!PlacePrefab(p.cls, g_cur.place, g_placeYaw, why)) return false;
            if (id && g_items.size() > n0) *id = g_items[n0].id;
            return true;
        }
    }
    Item it = PaletteItem(g_cur.place, 0);
    // spawns face the way you look (and ramps / stairs rise away from you); things face you
    it.yaw = g_placeYaw;   // UpdatePlacement: facing (spawns, pieces: the way you look; things: toward you), magnets
    Edit e;
    e.op = Edit::Add;
    e.item = it;
    if (!Do({e}, why)) return false;
    if (id) *id = g_items.back().id;
    return true;
}

bool Locked(const Item* it, std::string* why) {
    if (it && it->locked) { *why = "#" + std::to_string(it->id) + " is locked (L unlocks)"; return true; }
    return false;
}

void TurnItem(Item* it, const ConRot& G, const float from[3], const float to[3]);   // Forge6 (groups, below)
bool Tilts(T t);
bool Drop(std::string* why) {
    Item* it = Find(g_grab);
    if (!it) { ClearGrab(); *why = "nothing held"; return false; }
    g_dupCopies.clear();
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    memcpy(e.item.pos, g_ghost, 12);
    e.item.yaw = g_ghostYaw;
    e.item.pitch = g_ghostPitch;
    e.item.roll = g_ghostRoll;
    g_grab = 0;
    std::vector<Edit> v{e};
    if (!g_follow.empty()) {   // Forge6: the rest of the selection comes along: the held item's move and turn
        bool t = Tilts(it->type);
        ConRot now = t ? ConRot(g_ghostYaw, g_ghostPitch, g_ghostRoll) : ConRot(g_ghostYaw);
        ConRot was = t ? ConRot(g_grabFromRot[0], g_grabFromRot[1], g_grabFromRot[2]) : ConRot(g_grabFromRot[0]);
        ConRot G = now * was.transposed();
        for (unsigned id : g_follow) if (Item* f = Find(id)) {
            Edit m;
            m.op = Edit::Set;
            m.id = id;
            m.item = Data(*f);
            TurnItem(&m.item, G, g_grabFrom, g_ghost);
            v.push_back(m);
        }
        g_follow.clear();
    }
    return Do(v, why);
}

bool SetYaw(unsigned id, float yaw, bool relative, std::string* why) {
    if (g_grab && (id == 0 || id == g_grab)) { g_ghostYaw = WrapYaw(relative ? g_ghostYaw + yaw : yaw); return true; }
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to rotate (aim at an item)"; return false; }
    if (Locked(it, why)) return false;
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    e.item.yaw = WrapYaw(relative ? it->yaw + yaw : yaw);
    return Do({e}, why);
}

// Forge5: tilt a building block (axis 0 pitch, 1 roll) by the rotation step (Alt: 1 degree), or set it
bool SetTilt(unsigned id, int axis, float v, bool relative, std::string* why) {
    Item* it = g_grab && (id == 0 || id == g_grab) ? Find(g_grab) : Find(id ? id : g_hover);
    if (!it) { *why = "nothing to tilt (aim at a building block)"; return false; }
    if (!Tilts(it->type)) { *why = "only building blocks and kill zones tilt (others stand upright)"; return false; }
    if (it->id == g_grab) { float& g = axis ? g_ghostRoll : g_ghostPitch; g = WrapTilt(relative ? g + v : v); return true; }
    if (Locked(it, why)) return false;
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    float& f = axis ? e.item.roll : e.item.pitch;
    f = WrapTilt(relative ? f + v : v);
    return Do({e}, why);
}
bool ResetRotation(unsigned id, std::string* why) {   // yaw, pitch, roll all 0 (one undo step)
    if (g_grab && (id == 0 || id == g_grab)) { g_ghostYaw = g_ghostPitch = g_ghostRoll = 0.f; return true; }
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to reset (aim at an item)"; return false; }
    if (Locked(it, why)) return false;
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    e.item.yaw = e.item.pitch = e.item.roll = 0.f;
    return Do({e}, why);
}
bool SnapNow(unsigned id, std::string* why) {   // Forge5: position onto the grid (x, z; y to 10 cm or the grid), angles onto the rotation step
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to snap (aim at an item)"; return false; }
    if (Locked(it, why)) return false;
    float g = GridSetting() > 0 ? GridSetting() : 10.f, r = RotSetting() > 0 ? RotSetting() : 15.f;
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    e.item.pos[0] = SnapF(e.item.pos[0], g);
    e.item.pos[2] = SnapF(e.item.pos[2], g);
    e.item.pos[1] = SnapF(e.item.pos[1], (std::min)(g, 10.f));
    e.item.yaw = WrapYaw(SnapF(e.item.yaw, r));
    e.item.pitch = WrapTilt(SnapF(e.item.pitch, r));
    e.item.roll = WrapTilt(SnapF(e.item.roll, r));
    return Do({e}, why);
}

bool Delete(unsigned id, std::string* why) {
    if (!id && g_grab && !g_follow.empty()) {   // Forge8 (ForgeCheck 12): carrying a group: the whole group goes (one step)
        std::vector<Edit> v;
        std::vector<unsigned> ids{g_grab};
        ids.insert(ids.end(), g_follow.begin(), g_follow.end());
        for (unsigned d : ids) { if (Locked(Find(d), why)) return false; Edit e; e.op = Edit::Del; e.id = d; v.push_back(e); }
        ClearGrab();
        if (!Do(v, why)) return false;
        g_sel.clear();
        Toast("Deleted %u items", (unsigned)v.size());
        return true;
    }
    unsigned t = id ? id : (g_grab ? g_grab : g_hover);
    if (!t) { *why = "nothing to delete (aim at an item)"; return false; }
    if (Locked(Find(t), why)) return false;
    Edit e;
    e.op = Edit::Del;
    e.id = t;
    if (!Do({e}, why)) return false;
    Toast("Deleted (Ctrl+Z brings it back)");   // Forge8 (ForgeCheck minor: deleting said nothing)
    return true;
}

bool Grab(unsigned id, std::string* why);   // below
bool Dup(unsigned id, bool grab, std::string* why, unsigned* out) {
    if (!id && g_grab) { *why = "put down what you hold first (click), then Ctrl+D"; return false; }   // Forge8 (ForgeCheck 12)
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to duplicate (aim at an item)"; return false; }
    Edit e;
    e.op = Edit::Add;
    e.item = Data(*it);
    e.item.id = 0;
    e.item.locked = false;
    float step = GridSetting() > 0 ? (std::max)(GridSetting(), 100.f) : 100.f;
    e.item.pos[0] += step;
    if (!Do({e}, why)) return false;
    unsigned nid = g_items.back().id;
    if (out) *out = nid;
    if (grab) {   // Forge8 (ForgeCheck 12, 28): through Grab (its start pose; no old followers); cancel takes the copy back
        std::string w;
        g_sel.clear();
        Grab(nid, &w);
        g_dupCopies = {nid};
        g_dupUndoN = g_undo.size();
    }
    return true;
}

// arrows / PgUp / PgDn: one grid step (1 cm with Alt), camera-relative on the ground plane. dir: 0 fwd 1 back 2 left
// 3 right 4 up 5 down
bool GroupOp();   // Forge6 (below)
bool GroupTurn(const ConRot& G, const float d[3], std::string* why);
bool Nudge(unsigned id, int dir, std::string* why) {
    float step = g_noSnap ? 1.f : (GridSetting() > 0 ? GridSetting() : 10.f);
    float f[2] = {g_cur.fwd[0], g_cur.fwd[2]};   // the camera's dominant ground axis
    if (fabsf(f[0]) > fabsf(f[1])) { f[0] = f[0] > 0 ? 1.f : -1.f; f[1] = 0; } else { f[1] = f[1] > 0 ? 1.f : -1.f; f[0] = 0; }
    float r[2] = {-f[1], f[0]};                   // right = (-f.z, f.x)
    if (g_nudgeWorld) { f[0] = 0.f; f[1] = 1.f; r[0] = -1.f; r[1] = 0.f; }   // Forge5: world axes: as if facing +z (forward +z, right -x)
    float d[3] = {};
    switch (dir) {
    case 0: d[0] = f[0]; d[2] = f[1]; break;
    case 1: d[0] = -f[0]; d[2] = -f[1]; break;
    case 2: d[0] = -r[0]; d[2] = -r[1]; break;
    case 3: d[0] = r[0]; d[2] = r[1]; break;
    case 4: d[1] = 1; break;
    default: d[1] = -1; break;
    }
    if (g_grab && (id == 0 || id == g_grab)) { for (int k = 0; k < 3; k++) g_ghost[k] += d[k] * step; return true; }
    if (id == 0 && GroupOp()) { float m[3] = {d[0] * step, d[1] * step, d[2] * step}; return GroupTurn(ConRot(), m, why); }   // Forge6
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to nudge (aim at an item)"; return false; }
    if (Locked(it, why)) return false;
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    for (int k = 0; k < 3; k++) e.item.pos[k] += d[k] * step;
    return Do({e}, why);
}

bool Grab(unsigned id, std::string* why);

// ---------------------------------------------------------------- Forge6: selection, groups, prefabs
// The selection is a list of ids (Shift+click toggles, Ctrl+Shift+click twice = a box on the ground, Ctrl+A all, right
// click clears). With a selection, the usual keys work on all of it at once when you point at one of its items or at
// nothing: move (carry one, the rest follow), nudge, R / T / F turn and tilt the group about its centre, Ctrl+D
// duplicates it, Delete, L, Ctrl+R levels every member. Every group change is ONE undo step (one Do).
bool InSel(unsigned id) { return std::find(g_sel.begin(), g_sel.end(), id) != g_sel.end(); }
void SelPrune() {
    g_sel.erase(std::remove_if(g_sel.begin(), g_sel.end(), [](unsigned id) { return !Find(id); }), g_sel.end());
    g_follow.erase(std::remove_if(g_follow.begin(), g_follow.end(), [](unsigned id) { return !Find(id); }), g_follow.end());
}
bool GroupOp() {   // the next edit key works on the whole selection
    if (g_sel.empty()) return false;
    if (g_grab) return false;   // carrying: the carry handles it (the followers come along)
    return g_hover == 0 || InSel(g_hover);
}
void SelPivot(const std::vector<unsigned>& ids, float pv[3]) {   // the group's centre in x / z, its lowest point in y
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (unsigned id : ids) if (const Item* i = Find(id)) for (int k = 0; k < 3; k++) { lo[k] = fminf(lo[k], i->pos[k]); hi[k] = fmaxf(hi[k], i->pos[k]); }
    if (lo[0] > hi[0]) { pv[0] = pv[1] = pv[2] = 0.f; return; }
    pv[0] = (lo[0] + hi[0]) * 0.5f;
    pv[1] = lo[1];
    pv[2] = (lo[2] + hi[2]) * 0.5f;
}
// an item turned by G about pivot `from`, which goes to `to`. Blocks and kill zones take the whole turn; upright items
// (spawns, units, teleporters) keep upright and take only the new heading
void TurnItem(Item* it, const ConRot& G, const float from[3], const float to[3]) {
    float rel[3] = {it->pos[0] - from[0], it->pos[1] - from[1], it->pos[2] - from[2]}, w[3];
    G.apply(rel, w);
    for (int k = 0; k < 3; k++) it->pos[k] = R2(to[k] + w[k]);
    if (Tilts(it->type)) {
        ConRot R = G * RotOf(*it);
        float y, p, r;
        R.euler(&y, &p, &r);
        it->yaw = WrapYaw(R2(y)); it->pitch = WrapTilt(R2(p)); it->roll = WrapTilt(R2(r));
    } else {
        float f[3] = {sinf(it->yaw * kDeg), 0.f, cosf(it->yaw * kDeg)}, g[3];
        G.apply(f, g);
        if (g[0] * g[0] + g[2] * g[2] > 1e-6f) it->yaw = WrapYaw(R2(atan2f(g[0], g[2]) / kDeg));
    }
}
bool SelLocked(const std::vector<unsigned>& ids, std::string* why) {
    for (unsigned id : ids) if (Locked(Find(id), why)) return true;
    return false;
}
bool GroupTurn(const ConRot& G, const float d[3], std::string* why) {   // turn about the pivot, then move by d
    SelPrune();
    if (g_sel.empty()) { *why = "nothing selected"; return false; }
    if (SelLocked(g_sel, why)) return false;
    float pv[3], to[3];
    SelPivot(g_sel, pv);
    for (int k = 0; k < 3; k++) to[k] = pv[k] + d[k];
    std::vector<Edit> v;
    for (unsigned id : g_sel) {
        Edit e;
        e.op = Edit::Set;
        e.id = id;
        e.item = Data(*Find(id));
        TurnItem(&e.item, G, pv, to);
        v.push_back(e);
    }
    return Do(v, why);
}
bool GroupDelete(std::string* why) {
    SelPrune();
    if (SelLocked(g_sel, why)) return false;
    std::vector<Edit> v;
    for (unsigned id : g_sel) { Edit e; e.op = Edit::Del; e.id = id; v.push_back(e); }
    size_t n = v.size();
    if (!Do(v, why)) return false;
    g_sel.clear();
    Toast("Deleted %u items", (unsigned)n);
    return true;
}
bool GroupLock(std::string* why) {   // any unlocked -> lock all, else unlock all
    SelPrune();
    bool any = false;
    for (unsigned id : g_sel) if (!Find(id)->locked) any = true;
    std::vector<Edit> v;
    for (unsigned id : g_sel) { Edit e; e.op = Edit::Set; e.id = id; e.item = Data(*Find(id)); e.item.locked = any; v.push_back(e); }
    if (!Do(v, why)) return false;
    Toast(any ? "Locked %u items" : "Unlocked %u items", (unsigned)v.size());
    return true;
}
bool GroupLevel(std::string* why) {   // Ctrl+R on a group: every member's pitch and roll back to 0 (yaw and places kept)
    SelPrune();
    if (SelLocked(g_sel, why)) return false;
    std::vector<Edit> v;
    for (unsigned id : g_sel) { Edit e; e.op = Edit::Set; e.id = id; e.item = Data(*Find(id)); e.item.pitch = e.item.roll = 0.f; v.push_back(e); }
    return Do(v, why);
}
// Add edits for items (copies), then the new ids become the selection; grab = carry them (the first one in hand)
bool AddGroup(std::vector<Item> items, bool grab, std::string* why, std::vector<unsigned>* out = nullptr) {
    if (items.empty()) { *why = "nothing to add"; return false; }
    std::vector<Edit> v;
    for (auto& it : items) { Edit e; e.op = Edit::Add; e.item = it; e.item.id = 0; e.item.locked = false; v.push_back(e); }
    size_t n0 = g_items.size();
    if (!Do(v, why)) return false;
    std::vector<unsigned> ids;
    for (size_t k = n0; k < g_items.size(); k++) ids.push_back(g_items[k].id);
    if (out) *out = ids;
    g_sel = ids;
    if (grab && !ids.empty()) {
        std::string w;
        Grab(ids[0], &w);
    }
    return true;
}
bool GroupDup(std::string* why) {
    SelPrune();
    std::vector<Item> v;
    float step = GridSetting() > 0 ? (std::max)(GridSetting(), 100.f) : 100.f;
    unsigned first = g_hover && InSel(g_hover) ? g_hover : g_sel.empty() ? 0 : g_sel[0];
    if (const Item* f = Find(first)) { Item c = Data(*f); c.pos[0] += step; v.push_back(c); }   // the one you point at comes to hand
    for (unsigned id : g_sel) if (id != first) { Item c = Data(*Find(id)); c.pos[0] += step; v.push_back(c); }
    if (!AddGroup(v, true, why)) return false;
    g_dupCopies = g_sel;          // Forge8 (ForgeCheck 28)
    g_dupUndoN = g_undo.size();
    Toast("Duplicated %u items (carrying them; right click takes them back)", (unsigned)v.size());
    return true;
}
bool SelToggle(unsigned id, std::string* why) {
    if (!Find(id)) { *why = "aim at an item to select it"; return false; }
    if (InSel(id)) g_sel.erase(std::find(g_sel.begin(), g_sel.end(), id)); else g_sel.push_back(id);
    Toast("%u selected", (unsigned)g_sel.size());
    return true;
}
int SelBox(const float a[3], const float b[3]) {   // add everything standing inside the ground rectangle a-b (and up to 6 m above)
    float x0 = fminf(a[0], b[0]), x1 = fmaxf(a[0], b[0]), z0 = fminf(a[2], b[2]), z1 = fmaxf(a[2], b[2]);
    float y0 = fminf(a[1], b[1]) - 100.f, y1 = fmaxf(a[1], b[1]) + 600.f;
    int n = 0;
    for (auto& i : g_items)
        if (i.pos[0] >= x0 && i.pos[0] <= x1 && i.pos[2] >= z0 && i.pos[2] <= z1 && i.pos[1] >= y0 && i.pos[1] <= y1 && !InSel(i.id)) { g_sel.push_back(i.id); n++; }
    return n;
}

// prefabs: a selection saved on its own (<game>\nativePC\lpc\construct\prefabs\<name>.json), placed on any map. Positions
// are relative to the group's pivot as built (facing yaw 0); placing turns it to the way you face (like a block)
std::wstring PrefabDir() { return Dir() + L"\\prefabs"; }
std::wstring PrefabFile(const std::string& n) { return PrefabDir() + L"\\" + std::wstring(n.begin(), n.end()) + L".json"; }
void LoadPrefabs() {
    g_prefabs.clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((PrefabDir() + L"\\*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring fn = fd.cFileName;
        std::ifstream f(PrefabDir() + L"\\" + fn, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        door::Json j;
        if (!door::Json::parse(ss.str(), j) || j.str("format") != "lpc-construct-prefab") continue;
        Prefab p;
        p.name = Narrow(fn.substr(0, fn.size() - 5));
        if (const door::Json* items = j.get("items"))
            if (items->type == door::Json::Arr)
                for (auto& e : items->a) { Item it; std::string w; if (ItemFromJson(e, &it, &w)) p.items.push_back(it); }
        if (!p.items.empty()) g_prefabs.push_back(p);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_prefabs.begin(), g_prefabs.end(), [](const Prefab& a, const Prefab& b) { return a.name < b.name; });
}
const Prefab* FindPrefab(const std::string& n) { for (auto& p : g_prefabs) if (door::Lower(p.name) == door::Lower(n)) return &p; return nullptr; }
std::string SafeName(std::string n) {
    for (auto& c : n) if (!(isalnum((unsigned char)c) || c == ' ' || c == '_' || c == '-')) c = '_';
    while (!n.empty() && n.back() == ' ') n.pop_back();
    if (n.size() > 40) n.resize(40);
    return n;
}
// Forge7: a prefab file read / written whole (data empty = the file removed); every save, rename and delete goes
// through an Edit::File so Ctrl+Z brings it back
bool PrefabRead(const std::string& name, std::string* data) {
    std::ifstream f(PrefabFile(name), std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    *data = ss.str();
    return true;
}
bool PrefabWrite(const std::string& name, const std::string& data, std::string* why) {
    std::wstring path = PrefabFile(name), stem = L"prefab_" + Widen(name);
    if (data.empty()) {   // Forge8: a deleted prefab goes to the backups (Ctrl+Z still brings it back from memory)
        if (!BackupMove(path, stem)) { *why = "can't remove " + Narrow(path) + " (" + ErrText(GetLastError()) + ")"; return false; }
        return true;
    }
    CreateDirectoryW(Dir().c_str(), nullptr);
    CreateDirectoryW(PrefabDir().c_str(), nullptr);
    return WriteVerified(path, stem, data, why);   // Forge8 (ForgeCheck 6): flushed, read back, old one to the backups
}
std::string NextPrefabName() {
    std::string name;
    for (int k = 1; k < 1000; k++) { name = "Prefab " + std::to_string(k); if (GetFileAttributesW(PrefabFile(name).c_str()) == INVALID_FILE_ATTRIBUTES) break; }
    return name;
}
bool SavePrefab(std::string name, const std::vector<unsigned>& ids, std::string* why, std::string* saved) {
    std::vector<unsigned> v;
    for (unsigned id : ids) if (Find(id)) v.push_back(id);
    if (v.empty()) { *why = "select something first (Shift+click, Ctrl+Shift+click a box)"; return false; }
    name = SafeName(name);
    if (name.empty()) name = NextPrefabName();
    LoadPrefabs();
    if (const Prefab* same = FindPrefab(name)) name = same->name;   // the same name in other letters: replaces that file
    float pv[3];
    SelPivot(v, pv);
    std::ostringstream o;
    o << "{\n  \"format\": \"lpc-construct-prefab\",\n  \"version\": 1,\n  \"name\": " << door::Json(name).dump()
      << ",\n  \"made_on\": " << door::Json(g_map).dump() << ",\n  \"units\": \"centimetres from the group's centre (bottom), y up; degrees\",\n  \"items\": [";
    for (size_t k = 0; k < v.size(); k++) {
        Item c = Data(*Find(v[k]));
        for (int a = 0; a < 3; a++) c.pos[a] = R2(c.pos[a] - pv[a]);
        c.id = (unsigned)k + 1;
        c.locked = false;
        o << (k ? ",\n    " : "\n    ") << ItemJson(c, false).dump();
    }
    o << "\n  ]\n}\n";
    Edit e;
    e.op = Edit::File;
    e.file = name;
    e.data = o.str();
    if (!Do({e}, why)) return false;
    if (saved) *saved = name;
    return true;
}
// Forge7: rename (the file and its "name"), delete; both one undo step
bool RenamePrefab(const std::string& from, std::string to, std::string* why, std::string* done) {
    LoadPrefabs();
    const Prefab* p = FindPrefab(from);
    if (!p) { *why = "no prefab '" + from + "'"; return false; }
    std::string old = p->name, data;
    to = SafeName(to);
    if (to.empty()) { *why = "type a name"; return false; }
    if (to == old) { *why = "that is its name already"; return false; }
    if (door::Lower(to) != door::Lower(old) && FindPrefab(to)) { *why = "there is a prefab called " + FindPrefab(to)->name + " already"; return false; }
    if (!PrefabRead(old, &data)) { *why = "can't read " + Narrow(PrefabFile(old)); return false; }
    door::Json j;
    if (door::Json::parse(data, j)) {   // keep the name inside the file in step (written the way SavePrefab writes it)
        std::string was = "\"name\": " + door::Json(old).dump(), now = "\"name\": " + door::Json(to).dump();
        size_t at = data.find(was);
        if (at != std::string::npos) data.replace(at, was.size(), now);
    }
    Edit a, b;
    a.op = b.op = Edit::File;
    a.file = old;
    b.file = to;
    b.data = data;
    bool caseOnly = door::Lower(to) == door::Lower(old);
    if (!(caseOnly ? Do({a, b}, why) : Do({b, a}, why))) return false;   // Forge8 (ForgeCheck 8): write the new one first
    if (done) *done = to;
    return true;
}
bool DeletePrefab(const std::string& name, std::string* why, std::string* done) {
    LoadPrefabs();
    const Prefab* p = FindPrefab(name);
    if (!p) { *why = "no prefab '" + name + "'"; return false; }
    Edit e;
    e.op = Edit::File;
    e.file = p->name;
    if (done) *done = p->name;
    return Do({e}, why);
}
// a prefab's items placed with its pivot at pos, turned by yaw; items this map can't make are left out (counted)
std::vector<Item> PrefabItems(const Prefab& p, const float pos[3], float yaw, int* skipped) {
    std::vector<Item> v;
    ConRot G(yaw);
    float o[3] = {0, 0, 0};
    int n = 0;
    for (auto it : p.items) {
        bool ok = it.type == T::Spawn || it.type == T::Zone || it.type == T::Teleport || it.type == T::Light || (it.type == T::Piece && KitFind(it.cls));
        if (!ok) for (auto& q : g_palette) if (q.type == it.type && q.cls == it.cls) ok = true;
        if (!ok) { n++; continue; }
        TurnItem(&it, G, o, pos);
        v.push_back(it);
    }
    if (skipped) *skipped = n;
    return v;
}
bool PlacePrefab(const std::string& name, const float pos[3], float yaw, std::string* why) {
    const Prefab* p = FindPrefab(name);
    if (!p) { *why = "no prefab '" + name + "'"; return false; }
    int skipped = 0;
    std::vector<Item> v = PrefabItems(*p, pos, yaw, &skipped);
    if (v.empty()) { *why = "nothing in '" + name + "' can be made on this map"; return false; }
    if (!AddGroup(v, false, why)) return false;
    if (skipped) Toast("Placed %s: %u items (%d not on this map)", p->name.c_str(), (unsigned)v.size(), skipped);
    else Toast("Placed %s: %u items (selected)", p->name.c_str(), (unsigned)v.size());
    return true;
}

// Forge6: drop to the floor (Ctrl+F; settings "DROP TO FLOOR"; door `floor [id]`): straight down onto the first floor
// under it (LP2's Havok ray + the other blocks' boxes), by its lowest point (a tilted block's lowest corner). A selection
// drops as one: by the smallest gap, so it keeps its shape
float LowestY(const Item& i) {
    if (!Tilts(i.type) || (i.pitch == 0.f && i.roll == 0.f)) return i.pos[1];
    const float* sz = i.type == T::Zone ? i.zsize : PieceSize(i);
    ConRot R = RotOf(i);
    float lo = 0.f;
    for (int k = 0; k < 8; k++) {
        float l[3] = {(k & 1 ? 0.5f : -0.5f) * sz[0], k & 2 ? sz[1] : 0.f, (k & 4 ? 0.5f : -0.5f) * sz[2]}, w[3];
        R.apply(l, w);
        lo = fminf(lo, w[1]);
    }
    return i.pos[1] + lo;
}
bool GapBelow(const Item& i, const std::vector<unsigned>& skip, float* gap) {
    float low = LowestY(i);
    float from[3] = {i.pos[0], low + 1.f, i.pos[2]}, to[3] = {i.pos[0], low - 5000.f, i.pos[2]}, out[4];
    float best = -1e30f;
    if (RayHit(from, to, out)) best = out[1];
    const float down[3] = {0.f, -1.f, 0.f};
    for (auto& q : g_items) {
        float t;
        if (q.type == T::Piece && std::find(skip.begin(), skip.end(), q.id) == skip.end() && PieceRay(q, from, down, 5000.f, &t))
            best = (std::max)(best, from[1] - t);
    }
    if (best < -1e29f) return false;
    *gap = low - best;
    return true;
}
bool DropIds(const std::vector<unsigned>& ids, std::string* why) {
    float gap = 1e30f;
    for (unsigned id : ids) { float g; if (const Item* i = Find(id)) if (GapBelow(*i, ids, &g)) gap = fminf(gap, g); }
    if (gap > 1e29f) { *why = "no floor under it"; return false; }
    if (fabsf(gap) < 0.05f) { Toast("Already on the floor"); return true; }
    std::vector<Edit> v;
    for (unsigned id : ids) {
        Item* i = Find(id);
        if (!i) continue;
        if (Locked(i, why)) return false;
        Edit e;
        e.op = Edit::Set;
        e.id = id;
        e.item = Data(*i);
        e.item.pos[1] = R2(e.item.pos[1] - gap);
        v.push_back(e);
    }
    if (!Do(v, why)) return false;
    Toast("Dropped %.2f m to the floor", gap / 100.f);
    return true;
}
bool DropToFloor(unsigned id, std::string* why) {
    if (id == 0 && GroupOp()) { SelPrune(); return DropIds(g_sel, why); }
    unsigned t = id ? id : g_hover;
    if (!Find(t)) { *why = "nothing to drop (aim at an item)"; return false; }
    return DropIds({t}, why);
}

bool Lock(unsigned id, int set, std::string* why, bool* now) {   // set: -1 toggle, 0 unlock, 1 lock
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to lock (aim at an item)"; return false; }
    Edit e;
    e.op = Edit::Set;
    e.id = it->id;
    e.item = Data(*it);
    e.item.locked = set < 0 ? !it->locked : set != 0;
    if (now) *now = e.item.locked;
    return Do({e}, why);
}

bool InSel(unsigned id);
bool Grab(unsigned id, std::string* why) {
    Item* it = Find(id ? id : g_hover);
    if (!it) { *why = "nothing to grab"; return false; }
    if (Locked(it, why)) return false;
    g_follow.clear();
    if (InSel(it->id) && g_sel.size() > 1) {   // Forge6: carry the whole selection
        for (unsigned s : g_sel) if (s != it->id && Find(s)) { if (Locked(Find(s), why)) { g_follow.clear(); return false; } g_follow.push_back(s); }
    }
    memcpy(g_grabFrom, it->pos, 12);
    g_grabFromRot[0] = it->yaw; g_grabFromRot[1] = it->pitch; g_grabFromRot[2] = it->roll;
    g_grab = it->id;
    g_ghostYaw = it->yaw;
    g_ghostPitch = it->pitch;
    g_ghostRoll = it->roll;
    memcpy(g_ghost, it->pos, 12);
    return true;
}

const int kGridN = (int)(sizeof(kGrid) / sizeof(kGrid[0]));

void RunAction(const Action& a) {
    std::string why;
    bool ok = true;
    if (g_bake != Bake::Idle && a.a != Act::Toggle) { Toast(g_bake == Bake::Reloading ? "Loading the play-test: a moment" : g_bake == Bake::EditReload ? "Loading the map: a moment" : "Building the nav: a moment (the play key cancels)"); return; }   // Forge8 (ForgeCheck 13)
    if (g_ask != Ask::None && a.a != Act::Answer) return;   // Forge8: answer the question first
    switch (a.a) {
    case Act::Toggle:
        if (g_bake == Bake::Building) { BakeCancel(); g_bake = Bake::Idle; Toast("Nav build cancelled: still editing"); return; }
        if (g_bake == Bake::Reloading) { Toast("Loading the play-test: a moment"); return; }   // Forge8 (ForgeCheck 13)
        if (g_bake == Bake::EditReload) { Toast("Loading the map: a moment"); return; }      // Forge9
        if (g_mode == Mode::Play && g_sess.active && ConstructProfileNow().kind == CProfile::Mission) {
            // Forge9: out of a mission play-test: the map again without the mission (pausing it under the editor isn't
            // safe: its scripts, spawns and timers run on their own); the next play-test starts it from its beginning
            ConstructProfileSet(EditProfile());
            DespawnAll();
            if (SessReload(&why)) { StartReload(Bake::EditReload); g_mode = Mode::Off; Toast("Back to editing: the map reloads without the mission"); return; }
            ok = false;
            break;
        }
        if (g_mode == Mode::Edit) {
            std::string where;
            ok = RequestPlay(0, true, false, &why, &where);
            if (ok && g_bake == Bake::Idle) Toast("Play: you start at %s", where.c_str());
        } else {
            bool fromOff = g_mode == Mode::Off;
            ok = EnterEdit(&why);
            if (ok) Toast("Edit: %s (%u items)", g_map.c_str(), (unsigned)g_items.size());
            if (ok && fromOff && !g_sess.active) OfferSaved();   // Forge8 (ForgeCheck 2, 9): a saved layout / newer auto-save is offered (Forge9: the map screen chose already in the mode)
        }
        break;
    case Act::Prop: if (g_mode == Mode::Off) return; ok = SetProp(a.id, a.arg, a.val, &why); break;   // Forge8 (ForgeCheck 10)
    case Act::Primary:
        if (g_mode != Mode::Edit) return;
        if (g_grab) ok = Drop(&why);
        else if (g_hover) ok = Grab(g_hover, &why);
        else ok = Place(&why, nullptr);
        break;
    case Act::Secondary:   // Forge6: cancel the move, else the box, else clear the selection
        if (g_grab && !g_dupCopies.empty() && g_undo.size() == g_dupUndoN) {   // Forge8 (ForgeCheck 28): the copies go again
            size_t n = g_dupCopies.size();
            ClearGrab();
            if (UndoRedo(true, &why)) { if (!g_redo.empty()) g_redo.pop_back(); g_sel.clear(); Toast(n > 1 ? "Copies removed" : "Copy removed"); }
            else Toast("%s", why.c_str());
        } else if (g_grab) { ClearGrab(); Toast("Move cancelled"); }
        else if (g_boxing) { g_boxing = false; Toast("Box select cancelled"); }
        else if (!g_sel.empty()) { g_sel.clear(); Toast("Selection cleared"); }
        return;
    case Act::SelToggle: if (g_mode == Mode::Edit) ok = SelToggle(g_hover, &why); break;
    case Act::SelBox:
        if (g_mode != Mode::Edit) return;
        if (!g_boxing) { g_boxing = true; memcpy(g_boxA, g_cur.place, 12); Toast("Box: Ctrl+Shift+click the other corner (right click cancels)"); return; }
        g_boxing = false;
        { int n = SelBox(g_boxA, g_cur.place); Toast("Box: %d added, %u selected", n, (unsigned)g_sel.size()); }
        return;
    case Act::Floor: if (g_mode == Mode::Edit) ok = DropToFloor(0, &why); break;
    case Act::SelAll: if (g_mode == Mode::Edit) { g_sel.clear(); for (auto& i : g_items) g_sel.push_back(i.id); Toast("%u selected", (unsigned)g_sel.size()); } return;
    case Act::PrefabSave: {   // Forge7: a.text = the name typed in the name field (empty = the next free "Prefab N")
        std::string n;
        ok = SavePrefab(a.text, g_sel, &why, &n);
        if (ok) Toast("Saved prefab \"%s\" (%u items): in the library under Prefabs, on every map", n.c_str(), (unsigned)g_sel.size());
        break;
    }
    case Act::PrefabRename: {   // Forge7: a.text = "old\nnew"
        size_t nl = a.text.find('\n');
        std::string n;
        ok = nl != std::string::npos && RenamePrefab(a.text.substr(0, nl), a.text.substr(nl + 1), &why, &n);
        if (ok) Toast("Renamed the prefab to \"%s\" (Ctrl+Z undoes)", n.c_str());
        break;
    }
    case Act::PrefabDelete: {
        std::string n;
        ok = DeletePrefab(a.text, &why, &n);
        if (ok) Toast("Deleted the prefab \"%s\" (Ctrl+Z brings it back)", n.c_str());
        break;
    }
    case Act::Rotate: if (g_mode == Mode::Edit) { float z[3] = {}; ok = GroupOp() ? GroupTurn(ConRot(a.arg * RotStep()), z, &why) : SetYaw(0, a.arg * RotStep(), true, &why); } break;
    case Act::RotReset: if (g_mode == Mode::Edit) ok = GroupOp() ? GroupLevel(&why) : ResetRotation(0, &why); break;   // Forge5: yaw, pitch and roll
    case Act::Pitch: if (g_mode == Mode::Edit) { float z[3] = {}; ok = GroupOp() ? GroupTurn(ConRot(0.f, a.arg * RotStep(), 0.f), z, &why) : SetTilt(0, 0, a.arg * RotStep(), true, &why); } break;
    case Act::Roll: if (g_mode == Mode::Edit) { float z[3] = {}; ok = GroupOp() ? GroupTurn(ConRot(0.f, 0.f, a.arg * RotStep()), z, &why) : SetTilt(0, 1, a.arg * RotStep(), true, &why); } break;
    case Act::NudgeAxes: g_nudgeWorld = !g_nudgeWorld; Toast(g_nudgeWorld ? "Nudge: along the world axes (x, z)" : "Nudge: the way you face"); return;
    case Act::Delete: if (g_mode == Mode::Edit) ok = GroupOp() ? GroupDelete(&why) : Delete(0, &why); break;
    case Act::Dup: if (g_mode == Mode::Edit) ok = GroupOp() ? GroupDup(&why) : Dup(0, true, &why, nullptr); break;
    case Act::Nudge: if (g_mode == Mode::Edit) ok = Nudge(0, a.arg, &why); break;
    case Act::Lock: if (g_mode == Mode::Edit) { if (GroupOp()) { ok = GroupLock(&why); break; } bool now = false; ok = Lock(0, -1, &why, &now); if (ok) Toast(now ? "Locked" : "Unlocked"); } break;
    case Act::Undo: if (g_mode == Mode::Off) return; ok = UndoRedo(true, &why); if (ok) Toast("Undone"); break;
    case Act::Redo: if (g_mode == Mode::Off) return; ok = UndoRedo(false, &why); if (ok) Toast("Redone"); break;
    case Act::GridUp: case Act::GridDown:
        g_gridIdx = (std::max)(0, (std::min)(kGridN - 1, g_gridIdx + (a.a == Act::GridUp ? 1 : -1)));
        Toast(GridSetting() > 0 ? "Grid %.0f cm" : "Grid off", GridSetting());
        return;
    case Act::RotUp: case Act::RotDown:
        g_rotIdx = (std::max)(0, (std::min)(3, g_rotIdx + (a.a == Act::RotUp ? 1 : -1)));
        Toast("Rotation step %.0f degrees", RotSetting());
        return;
    case Act::Carry: g_free = !g_free; Toast(g_free ? "Carry: %.0f m ahead (wheel = distance)" : "Placing on surfaces", g_hold / 100.f); return;
    case Act::Hold: g_hold = (std::max)(150.f, (std::min)(g_reach, g_hold + a.arg * 100.f)); return;
    case Act::Save: ok = SaveNow(false, &why); break;   // Forge8: asks before replacing a layout not loaded / saved this session
    case Act::Load: ok = LoadNow(false, &why); break;   // Forge8: asks first when there is unsaved work
    case Act::Answer: {
        if ((int)a.id != (int)g_ask || g_ask == Ask::None) return;   // an answer to an older question
        Ask k = g_ask;
        AskClear();
        if (!a.arg) {
            if (k == Ask::Recover) { OfferSaved(true); if (g_ask == Ask::None) Toast("Starting empty: the auto-save stays in lpc\\construct"); return; }
            if (k == Ask::LoadSaved) { Toast("Starting empty: Ctrl+S will ask before it replaces the saved layout"); return; }
            Toast(k == Ask::LoadOver || k == Ask::Leave ? "Still editing" : "Not saved: the saved layout is as it was");
            return;
        }
        if (k == Ask::Leave) ok = LeaveNow(true, &why);
        else if (k == Ask::LoadSaved || k == Ask::LoadOver) ok = LoadNow(true, &why);
        else if (k == Ask::Recover) ok = LoadNow(true, &why, Stem() + ".autosave");
        else ok = SaveNow(true, &why);
        break;
    }
    case Act::PalNext: case Act::PalPrev:
        if (!g_palette.empty()) { int n = (int)g_palette.size(); g_pal = ((g_pal + (a.a == Act::PalNext ? 1 : -1)) % n + n) % n; }
        return;
    case Act::PalSet: if (a.arg >= 0 && a.arg < (int)g_palette.size()) g_pal = a.arg; return;
    }
    if (!ok) Toast("%s", why.c_str());
}

// ---------------------------------------------------------------- the view for the UI (built on the game thread)
ConstructView g_view;            // under g_mx

std::string FxLabel(const Item& i) {   // Forge8: "Light: warm", "Effect: om831700", "Sound: OM_8601 #12"
    if (i.type == T::Light) return std::string("Light: ") + ConstructFxColourName(i.colour);
    size_t s = i.cls.find_last_of("\\/");
    std::string n = s == std::string::npos ? i.cls : i.cls.substr(s + 1);
    return i.type == T::Effect ? "Effect: " + n : "Sound: " + n + " #" + std::to_string(i.request);
}
void StyleView(const Item& i, ConstructItemView& iv) {   // Forge10: the surface a building block shows
    if (i.type != T::Piece) return;
    std::string s = KitStyleFor(i.cls, i.style);
    const auto& st = KitStyles();
    for (int k = 0; k < (int)st.size(); k++) if (st[k].id == s) { iv.style = k; iv.styleLabel = st[k].label; }
}
ConstructItemView ItemView(const Item& i) {   // Forge6: one item for the UI (the layout's, or a ghost)
    const KitPieceInfo* k = i.type == T::Piece ? KitFind(i.cls) : nullptr;
    ConstructItemView iv{i.id, (int)i.type, i.cls, {i.pos[0], i.pos[1], i.pos[2]}, i.yaw, IsLive(i), !IsLive(i) && !i.why.empty(), i.locked,
                         i.type == T::Spawn ? std::string("Player spawn") : k ? k->label : FriendlyName(i.cls)};
    if (k) memcpy(iv.size, k->size, 12);
    if (i.type == T::Zone) memcpy(iv.size, i.zsize, 12);
    iv.soft = i.soft; iv.channel = i.channel; iv.pitch = i.pitch; iv.roll = i.roll; iv.rate = i.rate;
    iv.colour = i.colour; iv.bright = i.bright; iv.range = i.range; iv.request = i.request; iv.respawn = i.respawn;   // Forge8
    if (IsFx(i.type)) iv.label = FxLabel(i);
    StyleView(i, iv);   // Forge10
    return iv;
}
extern std::atomic<unsigned> g_propsId;   // (below)
void BuildView() {
    ConstructView v;
    v.mode = (int)g_mode;
    v.maxLights = g_maxLights;   // Forge8
    if (const Item* s = Find(g_propsId))   // Forge8: the sound emitter in the properties panel: its bank's requests
        if (s->type == T::Sound) for (auto& r : ConstructFxRequests(s->cls)) { v.reqNums.push_back(r.number); v.req3d.push_back(r.pos3d ? 1 : 0); }
    SelPrune();
    for (auto& i : g_items) {
        const KitPieceInfo* k = i.type == T::Piece ? KitFind(i.cls) : nullptr;
        ConstructItemView iv{i.id, (int)i.type, i.cls, {i.pos[0], i.pos[1], i.pos[2]}, i.yaw, IsLive(i), !IsLive(i) && !i.why.empty(), i.locked,
                             i.type == T::Spawn ? std::string("Player spawn") : k ? k->label : FriendlyName(i.cls)};
        if (k) memcpy(iv.size, k->size, 12);
        iv.team = i.team; iv.order = i.order; iv.ammo = i.ammo; iv.count = i.count; iv.respawn = i.respawn;
        iv.occluded = i.occluded;
        if (i.type == T::Zone) memcpy(iv.size, i.zsize, 12);
        iv.soft = i.soft; iv.channel = i.channel;
        iv.pitch = i.pitch; iv.roll = i.roll;
        iv.selected = InSel(i.id);
        iv.rate = i.rate;
        iv.modes = i.modes;   // Forge7
        iv.outMode = !InMode(i);
        iv.colour = i.colour; iv.bright = i.bright; iv.range = i.range; iv.request = i.request;   // Forge8
        if (IsFx(i.type)) iv.label = FxLabel(i);
        StyleView(i, iv);   // Forge10
        v.items.push_back(iv);
        if (i.type != T::Piece && i.type != T::Spawn) {
            v.liveUnits += i.unit.getQuick() ? 1 : 0;
            for (auto& m : i.more) v.liveUnits += m.first.getQuick() ? 1 : 0;
        }
    }
    v.bake = (int)g_bake;
    v.bakeSeconds = g_bake != Bake::Idle ? Now() - g_bakeT0 : 0.0;
    v.bakePieces = g_jobPieces;
    v.bakeErr = g_bakeErr;
    {
        std::string cant;
        bool loaded = false;
        MapTables(&loaded);
        if (!g_autoBake) v.nav = "off ([Construct] AutoBake)";
        else if (NeedBake(&cant)) v.nav = "rebuilt when you play";
        else if (!cant.empty()) v.nav = "not on this map";
        else if (loaded) v.nav = "up to date";
        else v.nav = "no blocks";
    }
    v.hit = g_cur.hit;
    memcpy(v.place, g_cur.place, 12);
    memcpy(v.eye, g_cur.eye, 12);
    memcpy(v.fwd, g_cur.fwd, 12);
    v.dist = g_cur.dist;
    v.hover = g_hover;
    v.grab = g_grab;
    memcpy(v.ghost, g_ghost, 12);
    v.ghostYaw = g_ghostYaw;
    v.ghostPitch = g_ghostPitch;
    v.ghostRoll = g_ghostRoll;
    v.nudgeWorld = g_nudgeWorld;
    v.placeYaw = g_placeYaw;
    v.selCount = (int)g_sel.size();
    v.mapSpeed = g_mapSet.speed; v.mapGravity = g_mapSet.gravity; v.mapPreview = g_mapSet.preview;   // Forge7
    v.mapWeather = g_mapSet.weather; v.mapFog = g_mapSet.fog;
    v.mapMission = g_mapSet.mission; v.mapLevelItems = g_mapSet.levelItems; v.inMode = g_sess.active;   // Forge9
    if (g_sess.active) {
        std::lock_guard<std::mutex> sl(g_sessLock);
        v.layout = g_sess.name;
        v.mapLabel = g_sessLabel;
        if (!DevEnabled()) { size_t p = v.mapLabel.rfind(" (s"); if (p != std::string::npos && v.mapLabel.back() == ')') v.mapLabel.resize(p); }   // no stage code for players
    }
    v.boxing = g_boxing;
    if (g_ask != Ask::None) { v.ask = g_askText; v.askYes = g_askYes; v.askNo = g_askNo; v.askTitle = g_askTitle; }   // Forge8
    v.autoSaveMin = (int)lround(g_autoSaveEvery / 60.0);
    v.kept = (int)g_kept.size();
    memcpy(v.boxA, g_boxA, 12);
    if (const Item* h = g_grab && !g_follow.empty() ? Find(g_grab) : nullptr) {   // Forge6: the carried group
        bool t = Tilts(h->type);
        ConRot now = t ? ConRot(g_ghostYaw, g_ghostPitch, g_ghostRoll) : ConRot(g_ghostYaw);
        ConRot was = t ? ConRot(g_grabFromRot[0], g_grabFromRot[1], g_grabFromRot[2]) : ConRot(g_grabFromRot[0]);
        ConRot G = now * was.transposed();
        for (unsigned id : g_follow) if (const Item* f = Find(id)) { Item c = Data(*f); TurnItem(&c, G, g_grabFrom, g_ghost); v.ghosts.push_back(ItemView(c)); }
    } else if (!g_grab && !g_hover && !g_palette.empty() && g_mode == Mode::Edit) {   // Forge6: the prefab a click would place
        const Pal& p = g_palette[(std::min)(g_pal, (int)g_palette.size() - 1)];
        if (p.type == T::Prefab) if (const Prefab* pf = FindPrefab(p.cls)) for (auto& c : PrefabItems(*pf, g_cur.place, g_placeYaw, nullptr)) v.ghosts.push_back(ItemView(c));
    }
    v.magnet = g_magnet;
    v.map = g_map;
    v.toast = g_toast;
    v.toastAge = g_toastAt > 0 ? Now() - g_toastAt : 1e9;
    v.grid = GridSetting();
    v.rot = RotSetting();
    v.hold = g_hold;
    v.free = g_free;
    v.dirty = g_dirty;
    v.noSnap = g_noSnap;
    v.pad = g_padUsed;
    v.pal = g_pal;
    for (auto& p : g_palette) {
        ConstructPalView pv{(int)p.type, p.cls, p.label};
        if (const KitPieceInfo* k = p.type == T::Piece ? KitFind(p.cls) : nullptr) memcpy(pv.size, k->size, 12);
        if (p.type == T::Zone) memcpy(pv.size, Item().zsize, 12);
        v.palette.push_back(pv);
    }
    v.undo = (int)g_undo.size();
    v.redo = (int)g_redo.size();
    v.maxItems = g_maxItems;
    v.maxVs = g_maxVs;
    v.maxSpawners = g_maxSpawners;
    v.maxPieces = g_maxPieces;
    v.keyVk = g_keyVk;
    g_view = std::move(v);
}

// ---------------------------------------------------------------- input state (DirectInput hook threads / Present)
std::mutex g_inLock;
BYTE g_kb[256], g_kbPrev[256];
// Forge4: the controller (notes\construct-research.md 5.3, close to Halo MCC's layout). LP2's XInputGetState for pad 0
// goes through ui_input.cpp, which hands each read here (ConstructPadState) and blanks it for the game while we edit.
// L3 + R3 together toggles edit / play-test (as the Construct key). The door can drive a fake pad for tests.
struct PadIn { WORD btn = 0; short lx = 0, ly = 0, rx = 0, ry = 0; BYTE lt = 0, rt = 0; };
PadIn g_pad, g_padFake;
double g_padFakeUntil, g_padReadAt;   // fake pad end; the game's last pad read
int g_padFakeFrames, g_padFakeReads;  // Forge9 (Turbo3): a fake pad press lasts at least 3 Present frames and 3 game reads
// Forge8: a fake keyboard / mouse for tests and the new-user pass (door "construct keys" / "construct mouse"): merged
// into the device state where real input arrives (ConstructPresent), so every key goes the way a real press does
BYTE g_kbFake[256];
double g_kbFakeUntil;
int g_kbFakeFrames, g_mFakeFrames;   // and at least this many frames see them (a busy PC can stall frames past the time)
long g_mFakeDx, g_mFakeDy, g_mFakeDz;
unsigned g_mFakeBtn;
double g_mFakeUntil;
bool g_padToggle = true;            // [Construct] PadToggle (L3 + R3)
bool g_padNoSnap;                   // D-pad up toggles snap
std::atomic<long> g_mdx, g_mdy, g_mdz;
std::atomic<unsigned> g_mbtn;
std::atomic<bool> g_libOpen;
std::atomic<unsigned> g_propsId;   // Forge3: the properties panel's item (0 = closed)
std::atomic<int> g_nameOpen;       // Forge7: the name field: 0 closed, 1 save the selection as a prefab, 2 rename a prefab
std::mutex g_nameLock;
std::string g_nameOld, g_nameInit;  // rename: the prefab's name now; the text the field opens with
std::string g_namePreset;           // door `namefield type <text>` / `namefield enter|cancel` (tests, screenshots)
int g_namePresetKey;                // 1 = Enter, 2 = Esc
float g_mouseCur[2] = {-1, -1};
unsigned g_mbtnPrev;
LARGE_INTEGER g_qf, g_last;
ConstructLibInput g_lib;         // Present thread: the library's input of this frame
// flight state (Present thread)
float g_camPos[3], g_yaw, g_pitch, g_fov = 45.f;
bool g_camValid;
std::atomic<int> g_modeAtomic{0};   // Mode for the input threads
std::atomic<double> g_toastSeen{0};

const char* kPropNames[] = {"", "team", "order", "respawn", "ammo", "count", "type", "lock", "yaw", "width", "depth", "height", "soft", "channel",
                            "x", "y", "z", "pitch", "roll", "resetrot", "snapnow", "rate", "floor",
                            "modes", "speed", "gravity", "weather", "fog", "preview",
                            "load", "autosave", "leave", "colour", "bright", "range", "request", "mission", "levelitems",   // Forge9: + mission, levelitems
                            "surface"};   // Forge10   // door names of ConstructProp (Forge7: + labels, map; Forge8: + load, autosave, leave, lights, sounds)
int PropField(const std::string& name) { for (int k = 1; k < kPropLast; k++) if (name == kPropNames[k]) return k; return 0; }

char DikChar(int dik) {   // letters / digits / space for the library search
    UINT vk = MapVirtualKeyW((UINT)dik, MAPVK_VSC_TO_VK);
    if (vk >= 'A' && vk <= 'Z') return (char)(vk - 'A' + 'a');
    if (vk >= '0' && vk <= '9') return (char)vk;
    if (dik == DIK_SPACE) return ' ';
    return 0;
}
char NameChar(int dik, bool shift) {   // Forge7: the name field: letters (Shift = capitals), digits, space, - and _
    if (dik == DIK_MINUS || dik == DIK_SUBTRACT) return shift && dik == DIK_MINUS ? '_' : '-';
    char c = DikChar(dik);
    if (c >= 'a' && c <= 'z' && shift) c = (char)(c - 'a' + 'A');
    if (c >= '0' && c <= '9' && shift) return 0;
    return c;
}

}  // namespace

// ================================================================ public
bool ConstructEnabled() { return g_enabled; }
const char* ConstructTypeLabel(int t) { return t >= 0 && t < (int)T::Count ? kTypeLabel[t] : "?"; }
const char* ConstructModeLabel(int m) {   // Forge7: LP2's Versus modes
    static const char* k[kModeCount] = {"Elimination", "Team Elimination", "Post Grab", "Akrid Egg Battle", "Fugitive"};
    return m >= 0 && m < kModeCount ? k[m] : "everything";
}
std::string ConstructModesText(int mask) {
    mask &= (1 << kModeCount) - 1;
    if (!mask || mask == (1 << kModeCount) - 1) return "every mode";
    if (mask == ((1 << kModeTeam) | (1 << kModePost) | (1 << kModeEgg))) return "team modes";
    if (mask == ((1 << kModeElim) | (1 << kModeFugitive))) return "free-for-all modes";
    std::string s;
    for (int k = 0; k < kModeCount; k++) if ((mask >> k) & 1) s += (s.empty() ? "" : ", ") + std::string(ConstructModeLabel(k));
    return s;
}

void ConstructInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_enabled = GetPrivateProfileIntW(L"Construct", L"Enabled", 1, ini.c_str()) != 0;   // Forge9: on by default (its own mode; 0 hides it)
    g_keyVk = GetPrivateProfileIntW(L"Controls", L"ConstructKey", VK_OEM_3, ini.c_str());
    g_keyDik = (int)MapVirtualKeyW((UINT)g_keyVk, MAPVK_VK_TO_VSC);
    g_maxItems = GetPrivateProfileIntW(L"Construct", L"MaxItems", 200, ini.c_str());
    g_maxVs = GetPrivateProfileIntW(L"Construct", L"MaxVs", 12, ini.c_str());
    g_maxReleased = GetPrivateProfileIntW(L"Construct", L"MaxLeftBehind", 8, ini.c_str());   // Forge8 (ForgeCheck 11)
    g_maxSpawners = GetPrivateProfileIntW(L"Construct", L"MaxSpawners", 32, ini.c_str());
    g_maxPieces = GetPrivateProfileIntW(L"Construct", L"MaxPieces", 120, ini.c_str());
    g_maxLights = GetPrivateProfileIntW(L"Construct", L"MaxLights", 16, ini.c_str());   // Forge8
    g_reach = 100.f * GetPrivateProfileIntW(L"Construct", L"ReachMetres", 300, ini.c_str());
    g_autoLoad = GetPrivateProfileIntW(L"Construct", L"AutoLoad", 0, ini.c_str()) != 0;
    g_autoBake = GetPrivateProfileIntW(L"Construct", L"AutoBake", 1, ini.c_str()) != 0;
    g_padToggle = GetPrivateProfileIntW(L"Construct", L"PadToggle", 1, ini.c_str()) != 0;
    {
        wchar_t b[32];
        GetPrivateProfileStringW(L"Construct", L"AutoSaveMinutes", L"3", b, 32, ini.c_str());
        g_autoSaveEvery = (std::max)(0.0, _wtof(b) * 60.0);
    }
    g_gather = GetPrivateProfileIntW(L"Construct", L"GatherPartners", 1, ini.c_str()) != 0;
    QueryPerformanceFrequency(&g_qf);
    if (!g_enabled) return;   // the settings are read anyway: door "construct enable" (dev builds) turns it on later
    ConstructProfileOnEnd(OnMissionEnd);   // Forge9: a MISSION play-test's level end comes back to the editor
    ConstructKitInit();
    SpawnAllowConstruct();
    Log("construct: ready (key %#x / DIK %#x, max %d items, %d VS, %d spawners, reach %.0f m, autoload %d; layouts in nativePC\\lpc\\construct)",
        g_keyVk, g_keyDik, g_maxItems, g_maxVs, g_maxSpawners, g_reach / 100.f, (int)g_autoLoad);
}

namespace {
__declspec(noinline) void FrameWork() {
            GameClockTick();   // Forge8 (ForgeCheck 25)
            if (!g_later.empty()) KillLater();
            unsigned ex = AreaExitCount();
            // Forge9: a session started from the title: the first area leaves no exit behind (the title isn't an area)
            bool sessFirst = g_sess.active && !g_sess.arrived && !g_sess.leaving && g_sess.enterAt == 0 && g_bake == Bake::Idle && Me() &&
                             MapKey() == g_sess.map.key;
            if (ex != g_mapExits || sessFirst) {       // a new area instance: its own map key; the old one's units are gone
                g_mapExits = ex;
                g_later.clear();
                std::string key = MapKey();
                { std::lock_guard<std::mutex> al(g_actLock); g_acts.clear(); }   // Forge8 (ForgeCheck 10): keys pressed on the old map
                AskClear();
                bool newMap = key != g_map;
                if (key != g_map || g_mode != Mode::Off || sessFirst) {
                    if (g_dirty && !g_items.empty() && !g_map.empty()) {
                        std::string why;
                        if (SaveFile(Stem() + ".autosave", &why)) Log("construct: %s had unsaved changes: kept in %s.autosave.json", g_map.c_str(), g_map.c_str());
                    }
                    if (g_mode == Mode::Edit) LeaveEditCamera();
                    bool sess = g_sess.active && !g_sess.leaving;   // Forge9: the mode's own map
                    if (g_mode != Mode::Off && g_bake == Bake::Idle && !newMap && !sess)   // Forge8 (ForgeCheck 31): a death / restart reload
                        Toast("The area reloaded: Construct is off (the layout is kept; the Construct key edits again)");
                    if (sess && key == g_sess.map.key && g_bake == Bake::Idle && (!g_sess.arrived || !newMap)) {
                        // the first arrival, or a reload we didn't ask for (a death's continue, LP2's restart): edit again
                        g_sess.enterAt = Now() + 1.5;
                        // Forge9 12-23: a checkpoint reload during a MISSION play-test plays on from the checkpoint with
                        // the layout (edit would need the empty map: a second reload); anything else goes back to edit
                        g_sess.resumePlay = g_sess.arrived && g_mode == Mode::Play && ConstructProfileNow().kind == CProfile::Mission;
                        if (g_sess.arrived && !g_sess.resumePlay) Toast("The map reloaded: your layout is kept; back to editing");
                    } else if (sess && g_sess.arrived && key != g_sess.map.key && strncmp(key.c_str(), "aTitle", 6)) {
                        // the level moved on to another map (shouldn't: the profile holds it): back to the session's map
                        ConstructProfileSet(EditProfile());
                        std::string w;
                        bool back = g_sess.map.game == 2 ? WarpToLp2(g_sess.map.episode, g_sess.map.chapter, &w)
                                                         : WarpToLp1Table(g_sess.map.game == 0 ? DevRoomTables("") : g_sess.map.lp1Table, &w);
                        Log("construct: mode: the level went to %s; back to %s: %s", key.c_str(), g_sess.map.key.c_str(), back ? "requested" : w.c_str());
                    }
                    MapSpeedBack();   // Forge8 (ForgeCheck 19)
                    g_mode = Mode::Off;
                    if (key != g_map) { g_items.clear(); g_undo.clear(); g_redo.clear(); g_nextId = 1; g_dirty = false; g_mapSet = MapSet(); g_kept.clear(); }
                    ConstructFxForget();   // Forge8: our references to the old map's effect lists / SE banks
                    for (auto& i : g_items) { i.unit.clear(); i.ctrl.clear(); KitRemove(&i.kit); }   // the area took its collision
                    g_hover = 0;
                    ClearGrab();
                    g_released.clear();   // Forge8 (ForgeCheck 11): the area took those units too
                    g_map = key;
                    Log("construct: map '%s'", g_map.c_str());
                    // Forge8 (ForgeCheck 5): only on arriving at another map, never after a play-test's reload of this one
                    if (newMap && g_autoLoad && FileItemCount(FileOf(Stem())) >= 0) g_autoLoadAt = Now() + 2.0;
                }
            }
            BakeTick();
            g_bakeAtomic = (int)g_bake;
            if (!Me()) { MapSpeedBack(); return; }   // Forge8 (ForgeCheck 19)
            SessTick();   // Forge9
            if (g_mode != Mode::Off && NetOnline()) {   // Forge8 (ForgeCheck 23): the game went online under us
                TurnOff();
                Toast("Construct is off: it works in offline games only (no co-op editing yet)");
            }
            RespawnTick();
            if (g_mode == Mode::Play) ZoneTick();
            MapTick();   // Forge7
            RefreshPalette();
            // Forge4: unsaved edits go to <map>.autosave.json every few minutes too (not only when you leave the map)
            if (g_autoSaveEvery > 0 && g_dirty && g_editSerial != g_autoSerial && !g_map.empty() && !g_items.empty() && Now() >= g_autoSaveAt) {
                g_autoSaveAt = Now() + g_autoSaveEvery;
                std::string why;
                if (SaveFile(Stem() + ".autosave", &why)) {
                    g_autoSerial = g_editSerial;
                    SYSTEMTIME t; GetLocalTime(&t);
                    char b[16]; _snprintf_s(b, _TRUNCATE, "%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
                    g_autoSaved = b;
                    Log("construct: auto-saved %u items to %s.autosave.json", (unsigned)g_items.size(), g_map.c_str());
                } else Log("construct: auto-save failed: %s", why.c_str());
            } else if (g_autoSaveAt == 0 || (!g_dirty && Now() >= g_autoSaveAt)) g_autoSaveAt = Now() + g_autoSaveEvery;
            if (g_autoLoadAt > 0 && Now() > g_autoLoadAt) {
                g_autoLoadAt = 0;
                std::string why;
                std::string note;
                if (LoadFile(g_map, &why, &note)) { g_mode = Mode::Play; Resync(false); Toast("Layout %s loaded (%u items%s)", g_map.c_str(), (unsigned)g_items.size(), note.c_str()); }
                else Log("construct: auto-load: %s", why.c_str());
            }
            if (g_mode == Mode::Edit && !FreeCamOn()) {   // someone switched the free camera off (door / photo mode)
                std::string why;
                if (!EnterEdit(&why)) { TurnOff(); Toast("Edit mode ended: %s", why.c_str()); }   // Forge8 (ForgeCheck 18): HUD back
            }
            std::deque<Action> acts;
            { std::lock_guard<std::mutex> al(g_actLock); acts.swap(g_acts); }
            for (auto& a : acts) RunAction(a);
            if (g_mode == Mode::Edit) UpdateCursor();
}
bool FrameGuarded() { __try { FrameWork(); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
}  // namespace

void ConstructFrame() {
    if (!g_enabled) return;
    std::lock_guard<std::mutex> l(g_mx);
    if (!FrameGuarded()) {
        static int n;
        if (n++ < 5) Log("construct: ERROR frame faulted (caught)");
    }
    g_modeAtomic = (int)g_mode;
    BuildView();
}

// Forge8: the auto-save interval from our menus (the map settings row, Settings > Gameplay): now and in LPC.ini
void ConstructSetAutoSave(int minutes) {
    minutes = (std::max)(0, (std::min)(30, minutes));
    g_autoSaveEvery = minutes * 60.0;
    g_autoSaveAt = Now() + g_autoSaveEvery;
    WritePrivateProfileStringW(L"Construct", L"AutoSaveMinutes", std::to_wstring(minutes).c_str(), (g_gameDir + L"\\LPC.ini").c_str());
}
int ConstructAutoSaveMinutes() { return (int)lround(g_autoSaveEvery / 60.0); }

void ConstructGetView(ConstructView* v) {
    std::unique_lock<std::mutex> l(g_mx, std::try_to_lock);
    static ConstructView last;
    if (l.owns_lock()) last = g_view;
    *v = last;
}

bool ConstructCapturing() { return g_enabled && g_modeAtomic == (int)Mode::Edit && !OverlayOpen(); }
bool ConstructOverlayWanted() {
    if (!g_enabled) return false;
    if (g_modeAtomic == (int)Mode::Edit || g_bakeAtomic != 0) return true;
    std::unique_lock<std::mutex> l(g_mx, std::try_to_lock);
    return l.owns_lock() ? (g_toastAt > 0 && Now() - g_toastAt < 3.5) : true;
}
bool ConstructLibraryOpen() { return g_libOpen && ConstructCapturing(); }
bool ConstructPropsOpen() { return g_propsId != 0 && ConstructCapturing(); }
unsigned ConstructPropsItem() { return ConstructPropsOpen() ? (unsigned)g_propsId : 0u; }
void ConstructPropsClose() { g_propsId = 0; }
void ConstructSetProp(unsigned id, int field, float value) { Push(Act::Prop, field, id, value); }
static std::mutex g_propsPresetLock;
static int g_propsFieldPreset;          // Forge5: door props <id> <field> [<typed>|enter]: select that row, type, Enter
static std::string g_propsTypePreset;
static bool g_propsEnterPreset;
void ConstructPropsTake(ConstructLibInput* in) {
    if (g_nameOpen) { *in = ConstructLibInput(); return; }
    *in = g_lib;
    g_lib = ConstructLibInput();
    std::lock_guard<std::mutex> l(g_propsPresetLock);
    if (g_propsFieldPreset) { in->field = g_propsFieldPreset; g_propsFieldPreset = 0; return; }   // select first, type next frame
    if (!g_propsTypePreset.empty()) { in->typed += g_propsTypePreset; g_propsTypePreset.clear(); return; }
    if (g_propsEnterPreset) { in->enter = true; g_propsEnterPreset = false; }
}
void ConstructLibraryClose() { g_libOpen = false; }
void ConstructPick(int k) { Push(Act::PalSet, k); }
// Forge7: the name field (save a selection as a prefab under a name; rename a prefab in the library)
int ConstructNameOpen() { return ConstructCapturing() ? g_nameOpen.load() : 0; }
std::string ConstructNameInitial() { std::lock_guard<std::mutex> l(g_nameLock); return g_nameInit; }
std::string ConstructNameOld() { std::lock_guard<std::mutex> l(g_nameLock); return g_nameOld; }
void ConstructNameTake(ConstructLibInput* in) {
    *in = g_lib;
    g_lib = ConstructLibInput();
    std::lock_guard<std::mutex> l(g_nameLock);
    if (!g_namePreset.empty()) { in->typed += g_namePreset; g_namePreset.clear(); return; }   // type first, keys next frame
    if (g_namePresetKey == 1) in->enter = true;
    if (g_namePresetKey == 2) in->back = true;
    g_namePresetKey = 0;
}
void ConstructNameDone(const std::string& text) {
    int m = g_nameOpen.exchange(0);
    std::string old;
    { std::lock_guard<std::mutex> l(g_nameLock); old = g_nameOld; }
    if (m == 1) PushText(Act::PrefabSave, text);
    else if (m == 2) PushText(Act::PrefabRename, old + "\n" + text);
}
void ConstructNameCancel() { g_nameOpen = 0; }
void ConstructPrefabRename(const std::string& name) {
    { std::lock_guard<std::mutex> l(g_nameLock); g_nameOld = g_nameInit = name; }
    g_lib = ConstructLibInput();
    g_nameOpen = 2;
}
void ConstructPrefabDelete(const std::string& name) { PushText(Act::PrefabDelete, name); }
void ConstructUndo(bool redo) { Push(redo ? Act::Redo : Act::Undo); }
static std::mutex g_presetLock;
static std::string g_libPreset;   // door "library on <text>": typed into the search once (tests, screenshots)
void ConstructLibraryTake(ConstructLibInput* in) {
    if (g_nameOpen) { *in = ConstructLibInput(); in->mx = g_lib.mx; in->my = g_lib.my; return; }   // Forge7: the name field has the keys
    *in = g_lib;
    g_lib = ConstructLibInput();
    std::lock_guard<std::mutex> l(g_presetLock);
    if (!g_libPreset.empty()) { in->typed += g_libPreset; g_libPreset.clear(); }
}

void ConstructDeviceState(int dev, void* data, unsigned size) {
    if (!g_enabled || !data) return;
    if (dev == 2 && size >= 256) {
        std::lock_guard<std::mutex> l(g_inLock);
        memcpy(g_kb, data, 256);
        if (g_keyDik > 0 && g_keyDik < 256) ((BYTE*)data)[g_keyDik] = 0;   // the Construct key is ours
    } else if (dev == 1 && size >= sizeof(DIMOUSESTATE) && ConstructCapturing()) {
        auto* m = (DIMOUSESTATE*)data;
        g_mdx += m->lX; g_mdy += m->lY; g_mdz += m->lZ;
        g_mbtn = (m->rgbButtons[0] & 0x80 ? 1u : 0u) | (m->rgbButtons[1] & 0x80 ? 2u : 0u);
    }
}

bool ConstructPadState(void* gamepad) {   // game thread, every XInputGetState(0): true = blank it for the game
    if (!g_enabled || !gamepad) return false;
    auto* g = (XINPUT_GAMEPAD*)gamepad;
    PadIn in;
    in.btn = g->wButtons; in.lx = g->sThumbLX; in.ly = g->sThumbLY; in.rx = g->sThumbRX; in.ry = g->sThumbRY;
    in.lt = g->bLeftTrigger; in.rt = g->bRightTrigger;
    {
        std::lock_guard<std::mutex> l(g_inLock);
        if (Now() < g_padFakeUntil || g_padFakeReads > 0) { in = g_padFake; if (g_padFakeReads > 0) g_padFakeReads--; }   // Forge9: and 3 game reads
        g_pad = in;
        g_padReadAt = Now();
    }
    return ConstructCapturing();
}
void ConstructPadFake(unsigned btn, int lx, int ly, int rx, int ry, int lt, int rt, double seconds) {
    std::lock_guard<std::mutex> l(g_inLock);
    g_padFake.btn = (WORD)btn; g_padFake.lx = (short)lx; g_padFake.ly = (short)ly; g_padFake.rx = (short)rx; g_padFake.ry = (short)ry;
    g_padFake.lt = (BYTE)lt; g_padFake.rt = (BYTE)rt;
    g_padFakeUntil = Now() + seconds;
    g_padFakeFrames = 3;
    g_padFakeReads = 3;
}
float Stick(short v, float dead) {   // -1..1 past the dead zone, squared for fine aim near the centre
    float f = v / 32767.f, d = dead / 32767.f;
    if (fabsf(f) < d) return 0.f;
    f = (f - (f > 0 ? d : -d)) / (1.f - d);
    return fmaxf(-1.f, fminf(1.f, f)) * fabsf(f);
}
struct Repeat { double next = 0; int dir = 0; };
int Rep(Repeat& r, int dir, double now) {   // 0.3 s then every 0.12 s while held
    if (!dir) { r.dir = 0; return 0; }
    if (dir != r.dir) { r.dir = dir; r.next = now + 0.3; return dir; }
    if (now >= r.next) { r.next = now + 0.12; return dir; }
    return 0;
}

void OpenSaveName() {   // Forge7: Ctrl+G / LB+Y: the name field, opened with the next free "Prefab N"
    unsigned n = 0;
    { std::unique_lock<std::mutex> l(g_mx, std::try_to_lock); n = l.owns_lock() ? (unsigned)g_view.selCount : 1u; }
    if (!n) { Push(Act::PrefabSave); return; }   // says "select something first"
    { std::lock_guard<std::mutex> l(g_nameLock); g_nameOld.clear(); g_nameInit = NextPrefabName(); }
    g_lib = ConstructLibInput();
    g_nameOpen = 1;
}

bool UiCapturing();   // ui\ui_input.cpp: our menus (title, pause menu, alerts, the bug note box) have the input
std::atomic<bool> g_helpOpen{false};   // Forge8: the help panel (H / pad Back), all keys
bool ConstructHelpOpen() { return g_helpOpen && g_modeAtomic == (int)Mode::Edit; }
// Forge8 (ForgeCheck 20): warp.cpp keeps a construct_bake_ table only in the reload Construct asks for (game thread)
bool ConstructBakeTables() { return g_bake != Bake::Idle; }

// ---------------------------------------------------------------- Forge9: the mode (public side)
void ConstructLayoutInfoOf(const std::string& key, bool autosave, ConstructLayoutInfo* out) {
    *out = ConstructLayoutInfo();
    std::wstring f = FileOf(autosave ? key + ".autosave" : key);
    out->items = FileItemCount(f);
    if (out->items == -1) return;
    out->when = FileClock(f);
    out->time = FileTime(f);
    std::ifstream in(f, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    door::Json j;
    if (door::Json::parse(s, j)) { MapSet m = MapFromJson(j.get("settings")); out->mission = m.mission; out->levelItems = m.levelItems; }
}
// ---- Forge9: several named layouts per map (construct.h ConstructLayout)
namespace {
bool StemOfMap(const std::string& key, const std::string& stem) {   // "dev" / "dev@<n>"
    if (stem == key) return true;
    return stem.size() > key.size() + 1 && stem.compare(0, key.size(), key) == 0 && stem[key.size()] == '@' &&
           stem.find_first_not_of("0123456789", key.size() + 1) == std::string::npos;
}
std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((u8)c); return s; }
// a layout file's name line set to name (the text as it is, else the JSON written again); written safely (WriteVerified)
bool SetNameInFile(const std::wstring& src, const std::wstring& dst, const std::string& dstStem, const std::string& name, std::string* why) {
    std::ifstream f(src, std::ios::binary);
    if (!f) { *why = "no such layout file"; return false; }
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    door::Json j;
    if (!door::Json::parse(s, j) || j.str("format") != "lpc-construct") { *why = "the layout file is damaged"; return false; }
    std::string line = "  \"name\": " + door::Json(name).dump() + ",";
    size_t p = s.find("\n  \"name\": ");
    if (p != std::string::npos) {
        size_t e = s.find('\n', p + 1);
        if (e == std::string::npos) p = std::string::npos;
        else { std::string rest = s.substr(p + 1, e - p - 1); if (!rest.empty() && rest.back() == '\r') rest.pop_back(); s.replace(p + 1, rest.size(), line); }
    }
    if (p == std::string::npos) {
        size_t fm = s.find("\"format\": \"lpc-construct\",\n");
        if (fm != std::string::npos) s.insert(fm + strlen("\"format\": \"lpc-construct\",\n"), line + "\n");
        else { j["name"] = name; s = j.dump(); }
    }
    return WriteVerified(dst, Widen(dstStem), s, why);
}
}  // namespace
std::vector<ConstructLayout> ConstructLayoutsOf(const std::string& key) {
    std::vector<ConstructLayout> out;
    if (key.empty()) return out;
    std::set<std::string> stems;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((Dir() + L"\\" + Widen(key) + L"*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::string f = Narrow(fd.cFileName);
            f.resize(f.size() - 5);   // ".json"
            std::string base = BaseStem(f);
            if (base != f && f != base + ".autosave") continue;
            if (StemOfMap(key, base)) stems.insert(base);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (auto& st : stems) {
        ConstructLayout l;
        l.stem = st;
        std::wstring sf = FileOf(st), af = FileOf(st + ".autosave");
        l.items = FileItemCount(sf);
        l.autoItems = FileItemCount(af);
        if (l.autoItems == -2) l.autoItems = -1;
        ULONGLONG ts = l.items == -1 ? 0 : FileTime(sf), ta = l.autoItems < 0 ? 0 : FileTime(af);
        if (l.items == -1 && l.autoItems < 0) continue;   // a damaged auto-save alone: nothing to open
        l.autoNewer = l.autoItems > 0 && (l.items == -1 || ta > ts);
        std::wstring newest = l.autoNewer ? af : sf;
        l.time = l.autoNewer ? ta : ts;
        l.when = FileClock(newest);
        door::Json j;
        if (ReadLayoutJson(newest, &j)) { MapSet m = MapFromJson(j.get("settings")); l.mission = m.mission; l.levelItems = m.levelItems; }
        l.name = NameInFile(st);
        if (l.name.empty()) l.name = DefaultLayoutName(st);
        out.push_back(l);
    }
    std::sort(out.begin(), out.end(), [](const ConstructLayout& a, const ConstructLayout& b) { return a.time > b.time; });
    return out;
}
std::string ConstructLayoutCleanName(const std::string& typed) {
    std::string o;
    int cps = 0;
    for (size_t i = 0; i < typed.size();) {
        u8 c = (u8)typed[i];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (i + n > typed.size()) break;
        if (n == 1 && (c < 0x20 || c == 0x7F)) c = ' ';
        if (n == 1 && c >= 0x80) { i++; continue; }   // a stray byte
        if (c == ' ' && (o.empty() || o.back() == ' ')) { i += n; continue; }
        if (cps >= 40) break;
        if (n == 1) o += (char)c; else o.append(typed, i, n);
        cps++;
        i += n;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
std::string ConstructLayoutUniqueName(const std::string& key, const std::string& name, const std::string& exceptStem) {
    std::set<std::string> taken;
    for (auto& l : ConstructLayoutsOf(key)) if (l.stem != exceptStem) taken.insert(Lower(l.name));
    if (!taken.count(Lower(name))) return name;
    for (int k = 2; k < 1000; k++) { std::string t = name + " " + std::to_string(k); if (!taken.count(Lower(t))) return t; }
    return name;
}
std::string ConstructLayoutSuggest(const std::string& key) {
    auto ls = ConstructLayoutsOf(key);
    std::set<std::string> taken;
    for (auto& l : ls) taken.insert(Lower(l.name));
    for (int k = (int)ls.size() + 1;; k++) { std::string t = "Layout " + std::to_string(k); if (!taken.count(Lower(t))) return t; }
}
std::string ConstructLayoutNewStem(const std::string& key) {
    auto none = [](const std::string& st) { return FileItemCount(FileOf(st)) == -1 && FileItemCount(FileOf(st + ".autosave")) == -1; };
    if (none(key)) return key;
    for (int n = 2;; n++) { std::string st = key + "@" + std::to_string(n); if (none(st)) return st; }
}
bool ConstructLayoutRename(const std::string& key, const std::string& stem, const std::string& name, std::string* why) {
    if (!StemOfMap(key, stem)) { *why = "not a layout of this map"; return false; }
    std::string n = ConstructLayoutCleanName(name);
    if (n.empty()) { *why = "the name is empty"; return false; }
    n = ConstructLayoutUniqueName(key, n, stem);
    bool any = false;
    for (const std::string& st : {stem, stem + ".autosave"}) {
        if (FileItemCount(FileOf(st)) < 0) continue;
        if (!SetNameInFile(FileOf(st), FileOf(st), st, n, why)) return false;
        any = true;
    }
    if (!any) { *why = "that layout has no file yet"; return false; }
    Log("construct: layout %s renamed to \"%s\"", stem.c_str(), n.c_str());
    return true;
}
bool ConstructLayoutCopy(const std::string& key, const std::string& stem, const std::string& name, std::string* newStem, std::string* why) {
    if (!StemOfMap(key, stem)) { *why = "not a layout of this map"; return false; }
    std::string n = ConstructLayoutUniqueName(key, ConstructLayoutCleanName(name).empty() ? "Layout copy" : ConstructLayoutCleanName(name), "");
    int ns = FileItemCount(FileOf(stem)), na = FileItemCount(FileOf(stem + ".autosave"));
    bool fromAuto = na > 0 && (ns < 0 || FileTime(FileOf(stem + ".autosave")) > FileTime(FileOf(stem)));
    if (!fromAuto && ns < 0) { *why = ns == -2 ? "the layout file is damaged" : "that layout has no file yet"; return false; }
    std::string to = ConstructLayoutNewStem(key);
    if (!SetNameInFile(FileOf(fromAuto ? stem + ".autosave" : stem), FileOf(to), to, n, why)) return false;
    if (newStem) *newStem = to;
    Log("construct: layout %s copied to %s \"%s\"", stem.c_str(), to.c_str(), n.c_str());
    return true;
}
bool ConstructLayoutDelete(const std::string& key, const std::string& stem, std::string* why) {
    if (!StemOfMap(key, stem)) { *why = "not a layout of this map"; return false; }
    if (g_sessAtomic) { std::lock_guard<std::mutex> l(g_sessLock); if (g_sess.stem == stem) { *why = "that layout is open"; return false; } }
    for (const std::string& st : {stem, stem + ".autosave"})
        if (!BackupMove(FileOf(st), Widen(st))) { *why = "can't move it to the backups (" + ErrText(GetLastError()) + ")"; return false; }
    Log("construct: layout %s deleted (moved to lpc\\construct\\backup)", stem.c_str());
    return true;
}
bool ConstructModeStart(const ConstructMapChoice& m, const std::string& stemIn, const std::string& nameIn, bool cont, int mission, std::string* why) {
    if (!g_enabled) { *why = "Construct is switched off ([Construct] Enabled=0)"; return false; }
    if (g_sessAtomic) { *why = "a Construct session is already running"; return false; }
    if (m.key.empty()) { *why = "no map chosen"; return false; }
    g_pieceStyle.clear();   // Forge10: each session starts with the pieces' own default surface
    std::string stem = stemIn.empty() ? (cont ? m.key : ConstructLayoutNewStem(m.key)) : stemIn;
    if (!StemOfMap(m.key, stem)) { *why = "that layout isn't on this map"; return false; }
    ConstructLayoutInfo li;
    ConstructLayoutInfoOf(stem, false, &li);
    if (cont) {   // the newest file's settings decide the first load's profile
        ConstructLayoutInfo la;
        ConstructLayoutInfoOf(stem, true, &la);
        if (la.items > 0 && (li.items < 0 || la.time > li.time)) li = la;
        if (li.items < 0) { *why = "that layout has no saved file (NEW LAYOUT starts one)"; return false; }
        if (mission < 0) mission = li.mission;
    }
    if (mission < 0) mission = 0;
    std::string name = ConstructLayoutCleanName(nameIn);
    if (name.empty()) name = cont ? LayoutNameFor(stem) : ConstructLayoutSuggest(m.key);
    if (!cont) name = ConstructLayoutUniqueName(m.key, name, stem);
    ConstructProfile p;
    p.kind = CProfile::Empty;
    p.pickups = p.vs = cont && li.levelItems;
    ConstructProfileOnEnd(OnMissionEnd);   // ours again (a test's "cprofile endtest" may have replaced it)
    ConstructProgressBlock(true);   // before the warp: the whole session writes no campaign progress, stats, unlocks
    ConstructProfileSet(p);
    WarpStartOptions o;
    o.direct = true;
    WarpSetStartOptions(o);
    bool ok = m.game == 2 ? WarpToLp2(m.episode, m.chapter, why) : WarpToLp1Table(m.game == 0 ? DevRoomTables("") : m.lp1Table, why);
    if (!ok) {
        ConstructProfileSet(ConstructProfile());
        ConstructProgressBlock(false);
        WarpSetStartOptions(WarpStartOptions());
        if (why->empty()) *why = "can't load that map now";
        return false;
    }
    {
        std::lock_guard<std::mutex> l(g_sessLock);
        g_sess = Session();
        g_sess.active = true;
        g_sess.map = m;
        g_sess.cont = cont;
        g_sess.mission = mission ? 1 : 0;
        g_sess.startAt = Now();
        g_sess.stem = stem;
        g_sess.name = name;
        g_sessLabel = m.label;
    }
    g_sessAtomic = true;
    g_sessLoading = true;
    Log("construct: mode: start %s (%s), layout %s \"%s\" (%s, mission %s)", m.key.c_str(), m.label.c_str(), stem.c_str(), name.c_str(),
        cont ? "continue" : "new", mission ? "on" : "off");
    return true;
}
bool ConstructModeActive() { return g_sessAtomic; }
bool ConstructModeLoading() { return g_sessAtomic && g_sessLoading; }
std::string ConstructModeMapLabel() { std::lock_guard<std::mutex> l(g_sessLock); return g_sessLabel; }
bool ConstructModeUnsaved() { return g_sessUnsaved; }
void ConstructModeRequest(int what) { if (g_sessAtomic && what >= 1 && what <= 3) g_sessReq = what; }
void ConstructModeLeave(bool save, bool toMapScreen) { if (g_sessAtomic) g_sessReq = toMapScreen ? (save ? 7 : 6) : (save ? 5 : 4); }
bool ConstructModeAtTitle() {
    if (!g_sessAtomic) return false;
    bool toMap = false;
    {
        std::lock_guard<std::mutex> l(g_sessLock);
        // a start still loading (the title is where it starts from) is not a leave
        if (!g_sess.leaving && !(g_sess.arrived && Now() - g_sess.startAt > 5.0)) return false;
        if (!g_sess.leaving) Log("construct: mode: back at the title without a leave (the game left the map)");
        toMap = g_sess.toMapScreen;
        g_sess = Session();
    }
    g_sessAtomic = false;
    g_sessLoading = false;
    g_sessUnsaved = false;
    ConstructProfileSet(ConstructProfile());
    ConstructProgressBlock(false);
    Log("construct: mode: ended (at the title)%s", toMap ? "; the map screen opens" : "");
    return toMap;
}
bool ConstructModePauseWanted() { return g_pauseWanted.exchange(false); }
std::string ConstructModeLayoutName() { std::lock_guard<std::mutex> l(g_sessLock); return g_sess.name; }
std::string ConstructModeLayoutStem() { std::lock_guard<std::mutex> l(g_sessLock); return g_sess.stem; }
void ConstructModeNameOp(int kind, const std::string& name) {
    if (!g_sessAtomic || (kind != 1 && kind != 2)) return;
    { std::lock_guard<std::mutex> l(g_sessLock); g_sessNameText = name; }
    g_sessNameKind = kind;
}
void ConstructPresent() {
    if (!g_enabled) return;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g_last.QuadPart ? (float)(now.QuadPart - g_last.QuadPart) / (float)g_qf.QuadPart : 0.f;
    g_last = now;
    if (dt > 0.1f) dt = 0.1f;
    BYTE kb[256], prev[256];
    long fdx = 0, fdy = 0, fdz = 0;
    unsigned fbtn = 0;
    // Forge8 (ForgeCheck 32): without focus the real keys count as let go (DirectInput keeps the last state it read, so
    // W held through an Alt+Tab flew on); the fake keyboard / mouse still work (tests run in unfocused copies)
    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    bool focused = fgPid == GetCurrentProcessId();
    {
        std::lock_guard<std::mutex> l(g_inLock);
        memcpy(kb, g_kb, 256);
        if (!focused) memset(kb, 0, 256);
        double t = Now();
        if (t < g_kbFakeUntil || g_kbFakeFrames > 0) { for (int k = 0; k < 256; k++) kb[k] |= g_kbFake[k]; if (g_kbFakeFrames > 0) g_kbFakeFrames--; }   // Forge8: the fake keyboard
        if (t < g_mFakeUntil || g_mFakeFrames > 0) { fbtn = g_mFakeBtn; if (g_mFakeFrames > 0) g_mFakeFrames--; }
        fdx = g_mFakeDx; fdy = g_mFakeDy; fdz = g_mFakeDz;
        g_mFakeDx = g_mFakeDy = g_mFakeDz = 0;
        memcpy(prev, g_kbPrev, 256);
        memcpy(g_kbPrev, kb, 256);   // edges against what this frame saw (fake keys included)
    }
    auto down = [&](int dik) { return (kb[dik] & 0x80) != 0; };
    auto press = [&](int dik) { return (kb[dik] & 0x80) && !(prev[dik] & 0x80); };
    bool ctrl = down(DIK_LCONTROL) || down(DIK_RCONTROL);
    bool shift = down(DIK_LSHIFT) || down(DIK_RSHIFT);
    bool alt = down(DIK_LMENU) || down(DIK_RMENU);
    // Forge8 (ForgeCheck 22): the Construct key, L3+R3 and every edit key wait while a menu or text box of ours is up
    bool overlay = OverlayOpen() || UiCapturing();
    // Forge8 (ForgeCheck minor): not while the prefab name field is open (it would drop the typed name)
    // Forge9: only inside the Construct mode (main menu), or an editor a dev / test opened by the door; the campaign
    // never sees the key
    bool keyLive = g_sessAtomic || g_modeAtomic != (int)Mode::Off || g_keyAnywhere;
    if (!overlay && !g_nameOpen && keyLive && g_keyDik > 0 && press(g_keyDik)) { g_libOpen = false; g_helpOpen = false; Push(Act::Toggle); }
    {   // a pose asked for by the game thread / door
        std::lock_guard<std::mutex> l(g_camLock);
        if (g_camReq.set) {
            memcpy(g_camPos, g_camReq.pos, 12);
            g_yaw = g_camReq.yaw;
            g_pitch = g_camReq.pitch;
            if (g_camReq.fov > 0) g_fov = g_camReq.fov;
            g_camReq.set = false;
            g_camValid = true;
        }
    }
    PadIn pad;
    {   // the fake pad wins while it lasts; a pad the game stopped reading (no focus) counts as let go
        std::lock_guard<std::mutex> l(g_inLock);
        double t = Now();
        pad = t < g_padFakeUntil || g_padFakeFrames > 0 ? g_padFake : t - g_padReadAt < 0.5 ? g_pad : PadIn();
        if (g_padFakeFrames > 0) g_padFakeFrames--;   // Forge9 (Turbo3): at least 3 frames see a fake press (frames stall under load)
    }
    static WORD padPrev;
    WORD pb = pad.btn, pp = padPrev;
    padPrev = pb;
    auto pdown = [&](WORD b) { return (pb & b) != 0; };
    auto ppress = [&](WORD b) { return (pb & b) && !(pp & b); };
    const WORD kChord = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    bool chord = g_padToggle && (pb & kChord) == kChord && (pp & kChord) != kChord;
    if (!overlay && !g_nameOpen && keyLive && chord) { g_libOpen = false; g_propsId = 0; Push(Act::Toggle); }
    double tnow = Now();
    static Repeat rUD, rLR, rRot, rHold;
    bool padAny = pb || pad.lt > 30 || pad.rt > 30 || Stick(pad.lx, 7849) || Stick(pad.ly, 7849) || Stick(pad.rx, 8689) || Stick(pad.ry, 8689);
    long dx = g_mdx.exchange(0) + fdx, dy = g_mdy.exchange(0) + fdy, dz = g_mdz.exchange(0) + fdz;
    if (padAny) g_padUsed = true;
    else if (dx || dy || dz || memcmp(kb, prev, 256)) g_padUsed = false;
    unsigned btn = (focused ? (unsigned)g_mbtn : 0u) | fbtn, bprev = g_mbtnPrev;
    g_mbtnPrev = btn;
    if (g_modeAtomic != (int)Mode::Edit || !g_camValid || !FreeCamOn()) { g_libOpen = false; g_propsId = 0; g_nameOpen = 0; g_helpOpen = false; return; }
    if (int k = g_askAtomic.load()) {   // Forge8: a question (load / save): Enter / Y / A yes, Esc / N / B / right click no
        g_libOpen = false; g_propsId = 0;
        if (!overlay) {
            if (press(DIK_RETURN) || press(DIK_NUMPADENTER) || press(DIK_Y) || ppress(XINPUT_GAMEPAD_A)) Push(Act::Answer, 1, (unsigned)k);
            else if (press(DIK_ESCAPE) || press(DIK_N) || ((btn & 2) && !(bprev & 2)) || ppress(XINPUT_GAMEPAD_B)) Push(Act::Answer, 0, (unsigned)k);
        }
        float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)}, t[3];
        for (int i = 0; i < 3; i++) t[i] = g_camPos[i] + f[i] * 1000.f;
        FreeCamSetPose(g_camPos, t, g_fov);
        return;
    }
    if (g_nameOpen) {   // Forge7: the name field has every key; the camera holds still. Pad: D-pad spells (UI), A saves, B cancels
        if (!overlay) {
            if (press(DIK_ESCAPE) || ((btn & 2) && !(bprev & 2)) || ppress(XINPUT_GAMEPAD_B)) g_lib.back = true;
            if (press(DIK_RETURN) || press(DIK_NUMPADENTER) || ppress(XINPUT_GAMEPAD_A)) g_lib.enter = true;
            if (press(DIK_BACK)) g_lib.backspace = true;
            for (int k = 1; k < 256; k++) if (press(k)) { char c = NameChar(k, shift); if (c) g_lib.typed += c; }
            int ud = pdown(XINPUT_GAMEPAD_DPAD_UP) ? -1 : pdown(XINPUT_GAMEPAD_DPAD_DOWN) ? 1 : 0;
            int lr = pdown(XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : pdown(XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : 0;
            int u = Rep(rUD, ud, tnow), h = Rep(rLR, lr, tnow);
            if (u < 0) g_lib.up = true;
            if (u > 0) g_lib.down = true;
            if (h < 0) g_lib.left = true;
            if (h > 0) g_lib.right = true;
        }
        float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)}, t[3];
        for (int i = 0; i < 3; i++) t[i] = g_camPos[i] + f[i] * 1000.f;
        FreeCamSetPose(g_camPos, t, g_fov);
        return;
    }
    // Forge8: the help panel (H, pad Back): every key; H / Esc / Back / B / right click close it; the camera holds still
    if (!overlay && !g_libOpen && !g_propsId && (press(DIK_H) || press(DIK_F1) || ppress(XINPUT_GAMEPAD_BACK))) { g_helpOpen = !g_helpOpen; return; }
    // Forge9: the mode's pause menu (Esc / Start with no panel open) and its MAP SETTINGS row
    if (g_openMapSettings.exchange(false) && !g_libOpen) { g_helpOpen = false; g_propsId = kConstructMapId; g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return; }
    if (g_sessAtomic && !overlay && !g_libOpen && !g_propsId && !g_helpOpen && (press(DIK_ESCAPE) || ppress(XINPUT_GAMEPAD_START))) { g_pauseWanted = true; return; }
    if (g_helpOpen) {
        if (!overlay && (press(DIK_ESCAPE) || ((btn & 2) && !(bprev & 2)) || ppress(XINPUT_GAMEPAD_B))) g_helpOpen = false;
        float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)}, t[3];
        for (int i = 0; i < 3; i++) t[i] = g_camPos[i] + f[i] * 1000.f;
        FreeCamSetPose(g_camPos, t, g_fov);
        return;
    }
    bool lb = pdown(XINPUT_GAMEPAD_LEFT_SHOULDER), rb = pdown(XINPUT_GAMEPAD_RIGHT_SHOULDER), combo = lb && rb;
    if (!overlay && !g_libOpen && !g_propsId && !combo && pad.rt <= 128 && ppress(XINPUT_GAMEPAD_DPAD_UP)) g_padNoSnap = !g_padNoSnap;
    bool heldNow;
    { std::unique_lock<std::mutex> l(g_mx, std::try_to_lock); heldNow = l.owns_lock() ? g_grab != 0 : false; }
    bool precise = heldNow && pad.lt > 128;   // LT with something in hand: precision (slow, no snap)
    g_noSnap = (alt || g_padNoSnap || precise) && !overlay;
    if (!overlay && !g_libOpen && !g_propsId && lb && !rb && ppress(XINPUT_GAMEPAD_X)) {   // Forge7: LB + X: the map's settings
        g_propsId = kConstructMapId; g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return;
    }
    if (!overlay && !g_libOpen && !g_propsId && !(lb && rb) && ppress(XINPUT_GAMEPAD_X)) {   // pad X: settings of what you point at / hold, else the library
        unsigned id = 0;
        { std::unique_lock<std::mutex> l(g_mx, std::try_to_lock); if (l.owns_lock()) id = g_view.grab ? g_view.grab : g_view.hover; }
        if (id) g_propsId = id; else g_libOpen = true;
        g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return;
    }
    if (!overlay && !g_libOpen && !g_propsId && !ctrl && !alt && (press(DIK_TAB) || press(DIK_O) || press(DIK_1))) { g_libOpen = true; g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return; }   // Forge8: not with Ctrl (Ctrl+O loads) or Alt (Alt+Tab)
    if (!overlay && !g_libOpen && !g_propsId && press(DIK_E)) {   // Forge3: the properties of what you point at (or hold)
        unsigned id = 0;
        { std::unique_lock<std::mutex> l(g_mx, std::try_to_lock); if (l.owns_lock()) id = g_view.grab ? g_view.grab : g_view.hover; }
        if (!id) id = kConstructMapId;   // Forge7: nothing there: the map's settings
        g_propsId = id; g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return;
    }
    if (!overlay && !g_libOpen && !g_propsId && !ctrl && press(DIK_M)) { g_propsId = kConstructMapId; g_mouseCur[0] = -1; g_lib = ConstructLibInput(); return; }   // Forge7
    if (overlay || g_libOpen || g_propsId) {   // the mouse and keys belong to a panel; the camera holds still
        if ((g_libOpen || g_propsId) && !overlay) {
            ImGuiIO& io = ImGui::GetIO();
            if (g_mouseCur[0] < 0) { g_mouseCur[0] = io.DisplaySize.x * 0.5f; g_mouseCur[1] = io.DisplaySize.y * 0.5f; }
            g_mouseCur[0] = fmaxf(0.f, fminf(io.DisplaySize.x - 1, g_mouseCur[0] + dx));
            g_mouseCur[1] = fmaxf(0.f, fminf(io.DisplaySize.y - 1, g_mouseCur[1] + dy));
            g_lib.mx = g_mouseCur[0];
            g_lib.my = g_mouseCur[1];
            if ((btn & 1) && !(bprev & 1)) g_lib.click = true;
            if (((btn & 2) && !(bprev & 2)) || press(DIK_ESCAPE) || press(DIK_TAB) || (g_propsId && press(DIK_E))) g_lib.back = true;
            if (dz) g_lib.wheel += dz > 0 ? 1 : -1;   // Forge8 (ForgeCheck minor): the arrow keys repeat with the pad's directions below
            if (press(DIK_RETURN) || press(DIK_NUMPADENTER)) g_lib.enter = true;
            if (press(DIK_BACK)) g_lib.backspace = true;
            if (g_libOpen && ctrl && press(DIK_Z)) Push(shift ? Act::Redo : Act::Undo);   // Forge7: a prefab deleted / renamed here comes back
            if (g_libOpen && (press(DIK_DELETE) || ppress(XINPUT_GAMEPAD_Y))) g_lib.del = true;   // Forge7: delete the prefab (asks first)
            if (g_libOpen && (press(DIK_F2) || ppress(XINPUT_GAMEPAD_START))) g_lib.rename = true;  // Forge7: rename it
            if (g_libOpen && !ctrl) for (int k = 1; k < 256; k++) if (press(k) && k != DIK_TAB) { char c = DikChar(k); if (c) g_lib.typed += c; }
            if (g_propsId) for (int k = 1; k < 256; k++) if (press(k)) {   // Forge5: numbers for the coordinates rows
                char c = DikChar(k);
                if (k == DIK_MINUS || k == DIK_SUBTRACT) c = '-';
                else if (k == DIK_PERIOD || k == DIK_DECIMAL) c = '.';
                if (c && (isdigit((unsigned char)c) || c == '-' || c == '.')) g_lib.typed += c;
            }
            // pad: D-pad / left stick move and change (repeating), A picks, B / X close, LB / RB page through the kinds
            int ud = (pdown(XINPUT_GAMEPAD_DPAD_UP) || pad.ly > 16000 || down(DIK_UP)) ? -1 : (pdown(XINPUT_GAMEPAD_DPAD_DOWN) || pad.ly < -16000 || down(DIK_DOWN)) ? 1 : 0;
            int lr = (pdown(XINPUT_GAMEPAD_DPAD_LEFT) || pad.lx < -16000 || down(DIK_LEFT)) ? -1 : (pdown(XINPUT_GAMEPAD_DPAD_RIGHT) || pad.lx > 16000 || down(DIK_RIGHT)) ? 1 : 0;
            int u = Rep(rUD, ud, tnow), h = Rep(rLR, lr, tnow);
            if (u < 0) g_lib.up = true;
            if (u > 0) g_lib.down = true;
            if (h < 0) g_lib.left = true;
            if (h > 0) g_lib.right = true;
            if (ppress(XINPUT_GAMEPAD_A)) g_lib.enter = true;
            if (ppress(XINPUT_GAMEPAD_B) || ppress(XINPUT_GAMEPAD_X)) g_lib.back = true;
            if (ppress(XINPUT_GAMEPAD_LEFT_SHOULDER)) g_lib.wheel += 1;
            if (ppress(XINPUT_GAMEPAD_RIGHT_SHOULDER)) g_lib.wheel -= 1;
        }
        float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)}, t[3];
        for (int i = 0; i < 3; i++) t[i] = g_camPos[i] + f[i] * 1000.f;
        FreeCamSetPose(g_camPos, t, g_fov);
        return;
    }
    const float sens = 0.12f * kDeg;   // mouse looks always (centre reticle selects)
    g_yaw -= dx * sens;
    g_pitch -= dy * sens;
    bool rt = pad.rt > 128;   // RT held: the right stick turns / pulls the held thing instead of looking
    if (!rt) {
        g_yaw -= Stick(pad.rx, 8689) * 160.f * kDeg * dt;
        g_pitch += Stick(pad.ry, 8689) * 110.f * kDeg * dt;
    }
    g_pitch = fmaxf(-89.f * kDeg, fminf(89.f * kDeg, g_pitch));
    float f[3] = {sinf(g_yaw) * cosf(g_pitch), sinf(g_pitch), cosf(g_yaw) * cosf(g_pitch)};
    float r[3] = {-f[2], 0.f, f[0]};
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl > 1e-4f) { r[0] /= rl; r[2] /= rl; }
    // fly: W A S D, Space up, C down, Shift x4, Alt x0.25. Forge8 (ForgeCheck 26): Ctrl is only for shortcuts now (it
    // was "down", so Ctrl+Shift+click sank the camera and flying down then pressing S / D / A saved / duplicated)
    float fw = 0, st = 0, up = 0;
    if (!ctrl) {
        fw = (down(DIK_W) ? 1.f : 0.f) - (down(DIK_S) ? 1.f : 0.f);
        st = (down(DIK_D) ? 1.f : 0.f) - (down(DIK_A) ? 1.f : 0.f);
        up = (down(DIK_SPACE) ? 1.f : 0.f) - (down(DIK_C) ? 1.f : 0.f);
    }
    fw += Stick(pad.ly, 7849);
    st += Stick(pad.lx, 7849);
    // LB is down only on its own: LB + A / X / Y are shortcuts (Forge8, ForgeCheck 26)
    bool face = pdown(XINPUT_GAMEPAD_A) || pdown(XINPUT_GAMEPAD_X) || pdown(XINPUT_GAMEPAD_Y) || pdown(XINPUT_GAMEPAD_B);
    if (!combo && !face) up += (rb ? 1.f : 0.f) - (lb ? 1.f : 0.f);
    bool boost = pad.lt > 128 && !precise;
    float speed = 900.f * (shift || boost ? 4.f : 1.f) * (alt || precise ? 0.25f : 1.f) * dt;
    for (int i = 0; i < 3; i++) g_camPos[i] += (f[i] * fw + r[i] * st) * speed;
    g_camPos[1] += up * speed;
    float t[3];
    for (int i = 0; i < 3; i++) t[i] = g_camPos[i] + f[i] * 1000.f;
    FreeCamSetPose(g_camPos, t, g_fov);
    // actions
    if ((btn & 1) && !(bprev & 1)) Push(shift && ctrl ? Act::SelBox : shift ? Act::SelToggle : Act::Primary);   // Forge6: Shift+click select, Ctrl+Shift+click box
    if ((btn & 2) && !(bprev & 2)) Push(Act::Secondary);
    if (ctrl && press(DIK_A)) Push(Act::SelAll);
    if (ctrl && press(DIK_G)) OpenSaveName();   // Forge7: type the name first
    if (ctrl && press(DIK_F)) Push(Act::Floor);
    if (dz) {
        bool carrying;
        { std::unique_lock<std::mutex> l(g_mx, std::try_to_lock); carrying = l.owns_lock() ? (g_grab != 0 && g_free) : false; }
        if (carrying) Push(Act::Hold, dz > 0 ? 1 : -1);
        else Push(dz > 0 ? Act::PalPrev : Act::PalNext);
    }
    if (press(DIK_R)) Push(ctrl ? Act::RotReset : Act::Rotate, shift ? -1 : 1);
    if (!ctrl && press(DIK_T)) Push(Act::Pitch, shift ? -1 : 1);   // Forge5: tilt building blocks: T pitch, F roll (Shift: back)
    if (!ctrl && press(DIK_F)) Push(Act::Roll, shift ? -1 : 1);
    if (!ctrl && press(DIK_N)) Push(Act::NudgeAxes);
    if (press(DIK_DELETE) || press(DIK_X)) Push(Act::Delete);
    if (ctrl && press(DIK_D)) Push(Act::Dup);
    if (ctrl && press(DIK_Z)) Push(shift ? Act::Redo : Act::Undo);
    if (ctrl && press(DIK_Y)) Push(Act::Redo);
    if (ctrl && press(DIK_S)) Push(Act::Save);
    if (ctrl && press(DIK_O)) Push(Act::Load);
    if (press(DIK_LBRACKET)) Push(shift ? Act::RotDown : Act::GridDown);
    if (press(DIK_RBRACKET)) Push(shift ? Act::RotUp : Act::GridUp);
    if (!ctrl && press(DIK_G)) Push(Act::Carry);
    if (!ctrl && press(DIK_L)) Push(Act::Lock);
    if (press(DIK_UP)) Push(Act::Nudge, 0);
    if (press(DIK_DOWN)) Push(Act::Nudge, 1);
    if (press(DIK_LEFT)) Push(Act::Nudge, 2);
    if (press(DIK_RIGHT)) Push(Act::Nudge, 3);
    if (press(DIK_PRIOR)) Push(Act::Nudge, 4);
    if (press(DIK_NEXT)) Push(Act::Nudge, 5);
    // pad (5.3): A grab / place / drop, B cancel, Y delete, D-pad left lock, right reset rotation, down duplicate,
    // up snap on / off; LB + RB held: D-pad left undo, right redo, up save, down carry mode; RT + right stick: turn
    // (x) and pull nearer / farther (y) what you hold
    if (ppress(XINPUT_GAMEPAD_A)) Push(lb && !rb ? Act::SelToggle : Act::Primary);   // Forge6: LB + A selects
    if (ppress(XINPUT_GAMEPAD_B)) Push(Act::Secondary);
    if (ppress(XINPUT_GAMEPAD_Y)) { if (lb && !rb) OpenSaveName(); else Push(Act::Delete); }   // Forge6: LB + Y saves the selection as a prefab (Forge7: named)
    if (rt) {   // Forge5: RT + D-pad up / down pitch, left / right roll
        if (ppress(XINPUT_GAMEPAD_DPAD_UP)) Push(Act::Pitch, 1);
        if (ppress(XINPUT_GAMEPAD_DPAD_DOWN)) Push(Act::Pitch, -1);
        if (ppress(XINPUT_GAMEPAD_DPAD_LEFT)) Push(Act::Roll, 1);
        if (ppress(XINPUT_GAMEPAD_DPAD_RIGHT)) Push(Act::Roll, -1);
    } else if (combo) {
        if (ppress(XINPUT_GAMEPAD_X)) Push(Act::NudgeAxes);
        if (ppress(XINPUT_GAMEPAD_DPAD_LEFT)) Push(Act::Undo);
        if (ppress(XINPUT_GAMEPAD_DPAD_RIGHT)) Push(Act::Redo);
        if (ppress(XINPUT_GAMEPAD_DPAD_UP)) Push(Act::Save);
        if (ppress(XINPUT_GAMEPAD_DPAD_DOWN)) Push(Act::Carry);
    } else {
        if (ppress(XINPUT_GAMEPAD_DPAD_LEFT)) Push(Act::Lock);
        if (ppress(XINPUT_GAMEPAD_DPAD_RIGHT)) Push(Act::RotReset);
        if (ppress(XINPUT_GAMEPAD_DPAD_DOWN)) Push(Act::Dup);
    }
    if (rt) {
        int r = Rep(rRot, pad.rx > 16000 ? -1 : pad.rx < -16000 ? 1 : 0, tnow);
        if (r) Push(Act::Rotate, r);
        int h = Rep(rHold, pad.ry > 16000 ? 1 : pad.ry < -16000 ? -1 : 0, tnow);
        if (h) Push(Act::Hold, h);
    } else { Rep(rRot, 0, tnow); Rep(rHold, 0, tnow); }
}

void ConstructPanel() {   // F11 overlay: a debug readout + the basic switches
    if (!g_enabled) return;
    ImGui::SeparatorText("Construct (map editing)");
    ConstructView s;
    { std::lock_guard<std::mutex> l(g_mx); s = g_view; }
    const char* m = s.mode == 1 ? "editing" : s.mode == 2 ? "playing" : "off";
    ImGui::Text("Map %s: %s, %u items%s; cursor %s %.0f %.0f %.0f", s.map.c_str(), m, (unsigned)s.items.size(), s.dirty ? " (unsaved)" : "",
                s.hit ? "hit" : "free", s.place[0], s.place[1], s.place[2]);
    if (ImGui::Button(s.mode == 1 ? "Play it" : "Edit")) Push(Act::Toggle);
    ImGui::SameLine();
    if (ImGui::Button("Save")) Push(Act::Save);
    ImGui::SameLine();
    if (ImGui::Button("Load")) Push(Act::Load);
    ImGui::SameLine();
    ImGui::TextDisabled("close F11 to edit");
}

// ================================================================ door
namespace door {

namespace {
Json COk() { Json j = Json::Object(); j["ok"] = true; return j; }
Json CErr(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }
Json V3(const float* v) { Json a = Json::Array(); for (int i = 0; i < 3; i++) a.push(Json((double)roundf(v[i] * 10.f) / 10.0)); return a; }
}  // namespace

Json ConstructCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    auto num = [&](size_t i) { return (float)atof(arg(i).c_str()); };
    std::string sub = Lower(arg(0));
    if (sub == "enable" && !g_enabled) {   // tests: on for this session without an ini change (the door is dev-only)
        Job j;
        j.agent = agent;
        j.kind = "construct";
        j.area = "construct";
        j.target = "enable";
        j.apply = [](Applied& out, std::string*) -> Step {
            out.oldv = "off";
            SpawnAllowConstruct();
            ConstructKitInit();
            ConstructProfileOnEnd(OnMissionEnd);   // Forge9
            g_keyAnywhere = true;
            g_enabled = true;
            Log("construct: enabled for this session (door)");
            out.newv = "on";
            out.watchSeconds = 0;
            return Step::Done;
        };
        return Submit(j);
    }
    if (!g_enabled) return CErr("Construct is off ([Construct] Enabled=1 in LPC.ini, or door 'construct enable')");
    if (sub == "enable") { g_keyAnywhere = true; Json j = COk(); j["already"] = true; j["key_anywhere"] = true; return j; }   // Forge9: tests drive the key outside the mode
    if (sub == "library") {   // the library panel (UI only, no layout change): library on [search text] | off
        bool on = Lower(arg(1)) != "off";
        if (on && g_modeAtomic != (int)Mode::Edit) return CErr("not in edit mode (construct edit)");
        std::string text;
        for (size_t i = 2; i < args.size(); i++) text += (text.empty() ? "" : " ") + Lower(args[i]);
        { std::lock_guard<std::mutex> l(g_presetLock); g_libPreset = on ? text : ""; }
        g_libOpen = on;
        Json j = COk();
        j["library"] = on;
        return j;
    }
    if (sub == "namefield") {   // Forge7: the name field (UI): namefield save | rename <prefab> | type <text> | enter | cancel
        std::string m = Lower(arg(1)), text;
        for (size_t i = 2; i < args.size(); i++) text += (text.empty() ? "" : " ") + args[i];
        if (g_modeAtomic != (int)Mode::Edit) return CErr("not in edit mode (construct edit)");
        if (m == "save") OpenSaveName();
        else if (m == "rename") ConstructPrefabRename(text);
        else if (m == "type" || m == "enter" || m == "cancel") {
            if (!g_nameOpen) return CErr("the name field is closed (namefield save | rename <prefab>)");
            std::lock_guard<std::mutex> l(g_nameLock);
            if (m == "type") g_namePreset += text; else g_namePresetKey = m == "enter" ? 1 : 2;
        } else return CErr("namefield save | rename <prefab> | type <text> | enter | cancel");
        Json j = COk();
        j["namefield"] = g_nameOpen.load();
        return j;
    }
    if (sub == "nudgeaxes") {   // Forge5: nudgeaxes world|view (arrows along the world axes or the way you face)
        std::string m = Lower(arg(1));
        if (m != "world" && m != "view") return CErr("nudgeaxes world|view");
        { std::lock_guard<std::mutex> l(g_mx); g_nudgeWorld = m == "world"; }
        Json j = COk();
        j["nudge"] = m;
        return j;
    }
    if (sub == "namebox") {   // Forge9: the menus' name box (layout names): namebox type <text> | enter | esc | clear | status
        std::string w = args.size() > 1 ? args[1] : "status";
        Json j = COk();
        if (w == "type" || w == "enter" || w == "esc" || w == "clear") {
            std::string t;
            if (w == "type") for (size_t k = 2; k < args.size(); k++) t += (k > 2 ? " " : "") + args[k];
            if (!ui::NameBoxInject(t.c_str(), w == "enter" ? 1 : w == "esc" ? 2 : w == "clear" ? 3 : 0)) return CErr("the name box is closed");
        } else if (w != "status") return CErr("namebox type <text> | enter | esc | clear | status");
        j["open"] = ui::NameBoxIsOpen();
        j["text"] = ui::NameBoxText();
        return j;
    }
    if (sub == "mode") {   // Forge9: the mode by the door (tests): mode start <map> <stem|new> <mission -1|0|1> [name] | leave [save] [map] | saveas <name> | rename <name>
        std::string w = args.size() > 1 ? args[1] : "";
        auto rest = [&](size_t from) { std::string t; for (size_t k = from; k < args.size(); k++) t += (k > from ? " " : "") + args[k]; return t; };
        std::string why;
        if (w == "start") {
            if (args.size() < 5) return CErr("mode start <dev|sNNN|aArea_E_CC> <stem|new> <mission -1|0|1> [name]");
            ConstructMapChoice m;
            m.key = args[2];
            if (m.key == "dev") { m.game = 0; m.label = "Dev room"; }
            else if (m.key.size() == 4 && m.key[0] == 's') {
                int n = atoi(m.key.c_str() + 1);
                for (auto& l : WarpLevels(false)) if (l.lp1Stage == n) { m.lp1Table = l.table; m.label = l.label; }
                if (m.lp1Table.empty()) return CErr("no LP1 stage " + m.key);
                m.game = 1;
            } else if (m.key.rfind("aArea_", 0) == 0 && m.key.size() >= 10) {
                m.game = 2; m.episode = atoi(m.key.c_str() + 6); m.chapter = atoi(m.key.c_str() + 8); m.label = m.key;
            } else return CErr("map: dev, sNNN or aArea_E_CC");
            bool cont = args[3] != "new";
            if (!ConstructModeStart(m, cont ? args[3] : std::string(), rest(5), cont, atoi(args[4].c_str()), &why)) return CErr(why);
            Json j = COk();
            { std::lock_guard<std::mutex> l(g_sessLock); j["stem"] = g_sess.stem; j["name"] = g_sess.name; }
            return j;
        }
        if (!g_sessAtomic) return CErr("no Construct session");
        if (w == "leave") { bool save = false, map = false; for (size_t k = 2; k < args.size(); k++) { save |= args[k] == "save"; map |= args[k] == "map"; } ConstructModeLeave(save, map); return COk(); }
        if (w == "saveas" || w == "rename") { ConstructModeNameOp(w == "saveas" ? 1 : 2, rest(2)); return COk(); }
        return CErr("mode start ... | leave [save] [map] | saveas <name> | rename <name>");
    }
    if (sub == "layout") {   // Forge9: layout rename|copy|delete <map> <stem> [name] (the map screen's actions)
        if (args.size() < 4) return CErr("layout rename|copy|delete <map> <stem> [name]");
        std::string w = args[1], name, why, st;
        for (size_t k = 4; k < args.size(); k++) name += (k > 4 ? " " : "") + args[k];
        bool ok = w == "rename" ? ConstructLayoutRename(args[2], args[3], name, &why)
                : w == "copy" ? ConstructLayoutCopy(args[2], args[3], name, &st, &why)
                : w == "delete" ? ConstructLayoutDelete(args[2], args[3], &why) : (why = "rename|copy|delete", false);
        if (!ok) return CErr(why);
        Json j = COk();
        if (!st.empty()) j["stem"] = st;
        return j;
    }
    if (sub == "layouts") {   // Forge9: layouts <map>: the map's named layouts (newest first)
        if (args.size() < 2) return CErr("layouts <map key>");
        Json j = COk(), l = Json::Array();
        for (auto& x : ConstructLayoutsOf(args[1])) {
            Json e = Json::Object();
            e["stem"] = x.stem; e["name"] = x.name; e["items"] = x.items; e["auto_items"] = x.autoItems; e["auto_newer"] = x.autoNewer;
            e["mission"] = x.mission; e["when"] = x.when;
            l.push(e);
        }
        j["layouts"] = l;
        return j;
    }
    if (sub == "autosave") {   // Forge4: autosave <minutes> (this session; 0 = off; ini AutoSaveMinutes)
        if (args.size() < 2) return CErr("autosave <minutes> (0 = off)");
        double m = atof(arg(1).c_str());
        if (m < 0 || m > 600) return CErr("autosave: 0..600 minutes");
        std::lock_guard<std::mutex> l(g_mx);
        g_autoSaveEvery = m * 60.0;
        g_autoSaveAt = Now() + g_autoSaveEvery;
        Json j = COk();
        j["note"] = "this session only (the map settings' AUTO-SAVE row and Settings > Gameplay keep it)";
        j["autosave_every_s"] = g_autoSaveEvery;
        return j;
    }
    // Forge8: keys <k1+k2+...> [seconds] holds keys (DirectInput names: a..z, 0..9, f1..f12, ctrl, shift, alt, enter,
    // esc, tab, space, back, del, up, down, left, right, pgup, pgdn, home, end, grave, minus, equals, lbracket, rbracket,
    // comma, period, slash, semicolon); mouse <dx> <dy> [l|r|lr|none] [seconds] [wheel]: moves once, holds the buttons
    if (sub == "keys") {
        static const struct { const char* n; int d; } names[] = {
            {"ctrl", DIK_LCONTROL}, {"shift", DIK_LSHIFT}, {"alt", DIK_LMENU}, {"enter", DIK_RETURN}, {"esc", DIK_ESCAPE},
            {"tab", DIK_TAB}, {"space", DIK_SPACE}, {"back", DIK_BACK}, {"del", DIK_DELETE}, {"up", DIK_UP}, {"down", DIK_DOWN},
            {"left", DIK_LEFT}, {"right", DIK_RIGHT}, {"pgup", DIK_PRIOR}, {"pgdn", DIK_NEXT}, {"home", DIK_HOME}, {"end", DIK_END},
            {"grave", DIK_GRAVE}, {"minus", DIK_MINUS}, {"equals", DIK_EQUALS}, {"lbracket", DIK_LBRACKET}, {"rbracket", DIK_RBRACKET},
            {"f1", DIK_F1}, {"f2", DIK_F2}, {"f3", DIK_F3}, {"f4", DIK_F4}, {"f5", DIK_F5}, {"f6", DIK_F6}, {"f7", DIK_F7},
            {"f8", DIK_F8}, {"f9", DIK_F9}, {"f10", DIK_F10}, {"f11", DIK_F11}, {"f12", DIK_F12}, {"comma", DIK_COMMA},
            {"period", DIK_PERIOD}, {"slash", DIK_SLASH}, {"semicolon", DIK_SEMICOLON}};
        static const char* row1 = "qwertyuiop";
        static const char* row2 = "asdfghjkl";
        static const char* row3 = "zxcvbnm";
        BYTE k[256] = {};
        std::string list = Lower(arg(1)) + "+";
        for (size_t a0 = 0, b0; (b0 = list.find('+', a0)) != std::string::npos; a0 = b0 + 1) {
            std::string n = list.substr(a0, b0 - a0);
            if (n.empty() || n == "none") continue;
            int d = 0;
            for (auto& e : names) if (n == e.n) d = e.d;
            if (!d && n.size() == 1) {
                char c = n[0];
                const char *p1 = strchr(row1, c), *p2 = strchr(row2, c), *p3 = strchr(row3, c);
                if (c >= '1' && c <= '9') d = DIK_1 + (c - '1');
                else if (c == '0') d = DIK_0;
                else if (c && p1) d = DIK_Q + (int)(p1 - row1);
                else if (c && p2) d = DIK_A + (int)(p2 - row2);
                else if (c && p3) d = DIK_Z + (int)(p3 - row3);
            }
            if (!d) return CErr("keys: unknown key '" + n + "'");
            k[d] = 0x80;
        }
        double secs = args.size() > 2 ? atof(arg(2).c_str()) : 0.12;
        if (secs <= 0 || secs > 30) secs = 0.12;
        {
            std::lock_guard<std::mutex> l(g_inLock);
            memcpy(g_kbFake, k, 256);
            g_kbFakeUntil = Now() + secs;
            g_kbFakeFrames = 3;
        }
        Json j = COk();
        j["seconds"] = secs;
        return j;
    }
    if (sub == "mouse") {
        std::string b = Lower(arg(3));
        unsigned btn = (b.find('l') != std::string::npos ? 1u : 0u) | (b.find('r') != std::string::npos ? 2u : 0u);
        double secs = args.size() > 4 ? atof(arg(4).c_str()) : 0.12;
        if (secs <= 0 || secs > 30) secs = 0.12;
        {
            std::lock_guard<std::mutex> l(g_inLock);
            g_mFakeDx += atol(arg(1).c_str()); g_mFakeDy += atol(arg(2).c_str()); g_mFakeDz += atol(arg(5).c_str());
            g_mFakeBtn = btn;
            g_mFakeUntil = Now() + secs;
            g_mFakeFrames = 3;
        }
        return COk();
    }
    if (sub == "forget") {   // Forge8 tests: forget which layouts were loaded / saved this session (as after a restart)
        std::lock_guard<std::mutex> l(g_mx);
        g_known.clear();
        return COk();
    }
    if (sub == "failwrite") {   // Forge8 tests: the next <n> layout / prefab writes fail after the temp file (a full disk)
        std::lock_guard<std::mutex> l(g_mx);
        g_failWrites = (std::max)(0, atoi(arg(1).c_str()));
        Json j = COk();
        j["failwrites"] = g_failWrites;
        return j;
    }
    if (sub == "answer") {   // Forge8 tests: answer the open question: answer yes|no (the keys do the same: Enter / Esc)
        int k = g_askAtomic.load();
        if (!k) return CErr("no question open");
        Push(Act::Answer, Lower(arg(1)) == "yes" ? 1 : 0, (unsigned)k);
        return COk();
    }
    if (sub == "pad") {   // Forge4 tests: a fake controller for pad 0: pad <a+b+x+y+lb+rb+l3+r3+up+down+left+right+start+back|none> [lx ly rx ry lt rt] [seconds]
        static const struct { const char* n; WORD b; } names[] = {
            {"a", XINPUT_GAMEPAD_A}, {"b", XINPUT_GAMEPAD_B}, {"x", XINPUT_GAMEPAD_X}, {"y", XINPUT_GAMEPAD_Y},
            {"lb", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"rb", XINPUT_GAMEPAD_RIGHT_SHOULDER}, {"l3", XINPUT_GAMEPAD_LEFT_THUMB},
            {"r3", XINPUT_GAMEPAD_RIGHT_THUMB}, {"up", XINPUT_GAMEPAD_DPAD_UP}, {"down", XINPUT_GAMEPAD_DPAD_DOWN},
            {"left", XINPUT_GAMEPAD_DPAD_LEFT}, {"right", XINPUT_GAMEPAD_DPAD_RIGHT}, {"start", XINPUT_GAMEPAD_START},
            {"back", XINPUT_GAMEPAD_BACK}};
        unsigned btn = 0;
        std::string list = Lower(arg(1)) + "+";
        for (size_t a0 = 0, b0; (b0 = list.find('+', a0)) != std::string::npos; a0 = b0 + 1) {
            std::string n = list.substr(a0, b0 - a0);
            if (n.empty() || n == "none") continue;
            bool found = false;
            for (auto& e : names) if (n == e.n) { btn |= e.b; found = true; }
            if (!found) return CErr("pad: unknown button '" + n + "' (a b x y lb rb l3 r3 up down left right start back, joined by +)");
        }
        int v[6] = {};
        for (int k = 0; k < 6; k++) v[k] = atoi(arg(2 + k).c_str());
        double secs = args.size() > 8 ? atof(arg(8).c_str()) : 0.2;
        if (secs <= 0 || secs > 30) secs = 0.2;
        ConstructPadFake(btn, v[0], v[1], v[2], v[3], v[4], v[5], secs);
        Json j = COk();
        j["pad"] = (int)btn;
        j["seconds"] = secs;
        return j;
    }
    if (sub == "props") {   // the properties panel (UI only; screenshots, tests): props <id> | off
        bool on = Lower(arg(1)) != "off";
        if (on && g_modeAtomic != (int)Mode::Edit) return CErr("not in edit mode (construct edit)");
        g_libOpen = false;
        g_propsId = on ? (Lower(arg(1)) == "map" ? kConstructMapId : (unsigned)strtoul(arg(1).c_str(), nullptr, 10)) : 0u;   // Forge7: props map
        if (on && !arg(2).empty()) {   // Forge5: props <id> <field> [<text>|enter]: pick the row, type the text and press Enter
            int f = PropField(Lower(arg(2)));
            if (!f) return CErr("props <id> [x|y|z|yaw|pitch|roll|resetrot|snapnow|... [<number>|enter]]");
            std::lock_guard<std::mutex> l(g_propsPresetLock);
            g_propsFieldPreset = f;
            g_propsTypePreset = Lower(arg(3)) == "enter" ? std::string() : arg(3);
            g_propsEnterPreset = !arg(3).empty();
        }
        Json j = COk();
        j["props"] = (int)g_propsId;
        return j;
    }
    if (sub.empty() || sub == "status" || sub == "help") {
        std::lock_guard<std::mutex> l(g_mx);
        const ConstructView& s = g_view;
        Json j = COk();
        j["mode"] = s.mode == 1 ? "edit" : s.mode == 2 ? "play" : "off";
        j["map"] = s.map;
        j["file"] = Narrow(FileOf(s.map));
        j["file_exists"] = GetFileAttributesW(FileOf(s.map).c_str()) != INVALID_FILE_ATTRIBUTES;
        j["items"] = (int)s.items.size();
        j["dirty"] = s.dirty;
        j["palette"] = s.pal < (int)s.palette.size() ? s.palette[s.pal].label : "";
        j["palette_size"] = (int)s.palette.size();
        Json c = Json::Object();
        c["hit"] = s.hit;
        c["place"] = V3(s.place);
        c["eye"] = V3(s.eye);
        c["fwd"] = V3(s.fwd);
        c["dist_m"] = (double)s.dist / 100.0;
        j["cursor"] = c;
        j["hover"] = (int)s.hover;
        j["grab"] = (int)s.grab;
        if (s.grab) { j["ghost"] = V3(s.ghost); j["ghost_yaw"] = (double)s.ghostYaw; }
        j["grid_cm"] = (double)s.grid;
        j["rot_step"] = (double)s.rot;
        j["free"] = s.free;
        j["undo"] = s.undo;
        j["redo"] = s.redo;
        j["no_snap"] = s.noSnap;
        j["key"] = s.keyVk;
        Json b = Json::Object();
        b["items"] = g_maxItems; b["vs"] = g_maxVs; b["spawners"] = g_maxSpawners; b["pieces"] = g_maxPieces;
        b["max_lights"] = g_maxLights;   // Forge8
        j["kit"] = KitStatus();
        {   // Forge10: surface styles, the look in use, the next pieces' surface
            door::Json st = door::Json::Array();
            for (auto& s : KitStyles()) st.push(door::Json(s.id));
            j["styles"] = st;
            j["kit_look"] = KitObjectLook() ? "object" : "scenery";
            j["next_surface"] = g_pieceStyle.empty() ? std::string("default") : g_pieceStyle;
        }
        j["havok"] = KitHavokStatus();
        j["tables"] = Lp1CurrentTable();
        {   // Forge3: the play-test bake
            Json bk = Json::Object();
            bk["state"] = s.bake == 1 ? "building" : s.bake == 2 ? "reloading" : "idle";
            if (s.bake) bk["seconds"] = s.bakeSeconds;
            bk["auto"] = g_autoBake;
            bk["baked"] = g_bakedStem;
            bk["baked_map"] = g_bakedMap;
            std::string cant;
            bk["needed"] = s.bake == 0 && NeedBake(&cant);
            if (!cant.empty()) bk["cant"] = cant;
            if (!s.bakeErr.empty()) bk["error"] = s.bakeErr;
            bk["where"] = BakeWhere();
            j["bake"] = bk;
            j["gathered"] = g_gathered;   // Forge4: partners the last play-test start brought along
            j["panel"] = g_libOpen ? std::string("library") : g_propsId ? "settings #" + std::to_string((unsigned)g_propsId) : std::string();   // Forge4
            j["namefield"] = g_nameOpen == 1 ? std::string("save") : g_nameOpen == 2 ? std::string("rename") : std::string();   // Forge7
            j["pad"] = (bool)g_padUsed;
            j["snap"] = !g_noSnap;
            j["nudge"] = g_nudgeWorld ? "world" : "view";   // Forge5
            { Json a = Json::Array(); for (unsigned id : g_sel) a.push(Json((int)id)); j["selected"] = a; }   // Forge6
            j["boxing"] = g_boxing;
            { Json a = Json::Array(); for (auto& p : g_prefabs) a.push(Json(p.name)); j["prefabs"] = a; }
            { Json o = Json::Object(); for (auto& p : g_prefabs) o[p.name] = (int)p.items.size(); j["prefab_items"] = o; }   // Forge7
            j["carrying"] = (int)(g_grab ? 1 + g_follow.size() : 0);
            j["teng_rate"] = (double)g_tengRate;
            j["partner_saves"] = g_partnerSaves;   // Forge8
            { u8* me = Me(); float l = 0.f; if (me && CharLife(me, &l)) j["life"] = (double)l; }
            j["map_settings"] = MapJson();   // Forge7: + what is at work now
            {
                u8* m = nullptr;
                float sp = 0.f, g[3];
                if (Rd((void*)kMainG, &m) && m && Rd(m + 0x74, &sp)) j["global_speed"] = (double)sp;
                if (HavokGravity(g)) { Json a = Json::Array(); for (float x : g) a.push(Json((double)x)); j["havok_gravity"] = a; }
                if (GameGravity(g)) { Json a = Json::Array(); for (float x : g) a.push(Json((double)x)); j["game_gravity"] = a; }
                j["weather_drawn"] = !ShotClassHidden("uPlanetEffectVFRWeather");
                j["fog_drawn"] = !ShotClassHidden("uColorFog");
            }
            {   // Forge7: partners in a heat / cold zone
                Json m = Json::Array();
                for (auto& t : g_tengMates) {
                    Json e = Json::Object();
                    char b[16];
                    _snprintf_s(b, _TRUNCATE, "%p", t.unit);
                    e["unit"] = std::string(b);
                    e["rate"] = (double)t.rate;
                    e["teng"] = (double)t.teng;
                    m.push(e);
                }
                j["teng_partners"] = m;
            }
            { u8* me = Me(); float en = 0; if (me && Rd(me + 0x18E4, &en)) j["teng"] = (double)en; }
            j["live_units"] = s.liveUnits;
            j["zone_kills"] = g_zoneKills;
            j["teleports"] = g_teleports;
            j["autosaved"] = g_autoSaved;
            j["autosave_every_s"] = g_autoSaveEvery;
        }
        j["ask"] = g_ask == Ask::None ? std::string() : g_askText;   // Forge8: the open question
        j["kept"] = (int)g_kept.size();                                // Forge8: items the load left out (saved back)
        j["left_behind"] = (int)g_released.size();          // Forge8 (ForgeCheck 11): Vital Suits let go by a respawn
        j["left_behind_removed"] = g_releasedKilled;
        { Json c = Json::Array(); for (int k = 0; k < 3; k++) c.push(Json((double)g_camPos[k])); j["cam"] = c; }   // Forge8: the edit camera
        j["help_open"] = ConstructHelpOpen();                             // Forge8: the keys panel (H)
        {   // Forge9: the mode's session and the profile the map runs with
            door::Json s = door::Json::Object();
            s["active"] = g_sess.active; s["map"] = g_sess.map.key; s["arrived"] = g_sess.arrived; s["leaving"] = g_sess.leaving;
            s["cont"] = g_sess.cont; s["mission"] = g_mapSet.mission; s["level_items"] = g_mapSet.levelItems;
            s["stem"] = g_sess.stem; s["name"] = ConstructModeLayoutName(); s["file"] = Stem();   // Forge9: the layout
            ConstructProfile p = ConstructProfileNow();
            s["profile"] = std::string(p.kind == CProfile::Empty ? "empty" : p.kind == CProfile::Mission ? "mission" : "off");
            s["blocked"] = ConstructProgressBlocked();
            s["reload"] = std::string(g_bake == Bake::EditReload ? "edit" : g_bake == Bake::Reloading ? "play" : g_bake == Bake::Building ? "bake" : "");
            j["session"] = s;
        }
        j["known"] = g_known.count(Stem()) != 0;                         // Forge8: this map's layout loaded / saved this session
        j["budget"] = b;
        j["toast"] = s.toast;
        if (sub == "help")
            j["commands"] = "construct status|list|palette|humans | edit|play [spawnId] [nobake]|bake|off | props <id>|off | pad <buttons> [lx ly rx ry lt rt] [s] | autosave <min> | prop <id> <field> <value> | gone <id> | bakescript <path>|default | pick <class|spawn> | place [class] [x y z [yaw]] | grab [id] | drop | cancel | "
                            "move <id> x y z [yaw] | rotate [id] <deg> | yaw [id] <deg> | nudge [id] fwd|back|left|right|up|down | lock|unlock [id] | "
                            "delete [id] | dup [id] | undo | redo | grid <cm> | rotstep <deg> | carry on|off [m] | "
                            "save [name] | load [name] | new | cam x y z yaw pitch [fov] | apply <edit json>";
        return j;
    }
    if (sub == "humans") {   // tests: every human character and where it is (partners following onto pieces)
        Json j = COk(), a = Json::Array();
        void* me = door::PlayerUnit();
        for (auto& h : SpawnHumans()) {
            Json e = Json::Object();
            e["line"] = h.line;
            char b[16];
            _snprintf_s(b, _TRUNCATE, "%08X", h.typeId);
            e["type"] = std::string(b);
            e["me"] = h.unit == me;
            e["pos"] = V3(h.pos);
            a.push(e);
        }
        j["humans"] = a;
        return j;
    }
    if (sub == "list") {
        std::lock_guard<std::mutex> l(g_mx);
        Json j = COk(), a = Json::Array();
        for (auto& i : g_items) a.push(ItemJson(i, true));
        j["items"] = a;
        return j;
    }
    if (sub == "palette") {
        std::lock_guard<std::mutex> l(g_mx);
        Json j = COk(), a = Json::Array();
        for (int k = 0; k < (int)g_palette.size(); k++) {
            Json e = Json::Object();
            e["i"] = k; e["type"] = kTypeName[(int)g_palette[k].type]; e["class"] = g_palette[k].cls; e["label"] = g_palette[k].label;
            a.push(e);
        }
        j["palette"] = a;
        j["selected"] = g_pal;
        return j;
    }
    // every other command changes something: a job on the game thread (area "construct")
    Job job;
    job.agent = agent;
    job.area = "construct";
    job.kind = "construct";
    job.target = sub;
    std::vector<std::string> a(args);
    job.apply = [a, sub](Applied& ap, std::string* why) -> Step {
        auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
        auto num = [&](size_t i) { return (float)atof(arg(i).c_str()); };
        auto uid = [&](size_t i) { return (unsigned)strtoul(arg(i).c_str(), nullptr, 10); };
        std::lock_guard<std::mutex> l(g_mx);
        ap.watchSeconds = 3.0;
        ap.oldv = std::to_string(g_items.size()) + " items";
        bool ok = true;
        std::string res;
        if (sub == "edit") { ok = g_mode == Mode::Edit || EnterEdit(why); res = "edit"; }
        else if (sub == "play" || sub == "bake") {   // play [spawnId] [nobake]: like the play key (bakes changed blocks first)
            bool nobake = false;
            unsigned sid = 0;
            for (size_t k = 1; k < a.size(); k++) { if (Lower(a[k]) == "nobake") nobake = true; else if (isdigit((u8)a[k][0])) sid = uid(k); }
            std::string where;
            ok = RequestPlay(sid, !nobake, sub == "bake", why, &where);
            res = (g_bake == Bake::Building ? std::string("") : std::string("play at ")) + where;
        }
        else if (sub == "gone") {   // tests: gone <id>: its live unit (a spawner: its first enemy) disappears as if taken / killed
            Item* it = Find(uid(1));
            if (!it || it->type == T::Spawn || it->type == T::Piece || it->type == T::Zone || it->type == T::Teleport) { *why = "gone <id of a weapon / VS / object / spawner>"; return Step::Failed; }
            DropUnit(*it, it->unit, it->ctrl);
            res = "#" + arg(1) + " gone (respawn " + std::to_string((int)it->respawn) + " s)";
        }
        else if (sub == "bakescript") {   // tests: the bake script of the tree under test; bakescript default
            std::string p;
            for (size_t k = 1; k < a.size(); k++) p += (p.empty() ? "" : " ") + a[k];
            BakeSetScript(Lower(p) == "default" ? std::string() : p);
            res = BakeWhere();
            ap.watchSeconds = 0;
        }
        else if (sub == "prop") {   // prop <id> team|order|respawn|ammo|count|type|lock|yaw <value> (type: a class)
            const char* const* names = kPropNames;
            int f = PropField(Lower(arg(2)));
            bool action = f == kPropResetRot || f == kPropSnapNow || f == kPropFloor;
            if (!f || a.size() < (action ? 3u : 4u)) { *why = "prop <id> team|order|respawn|ammo|count|type|lock|yaw|width|depth|height|soft|channel|x|y|z|pitch|roll <value> | prop <id> resetrot|snapnow"; return Step::Failed; }
            float v = num(3);
            if (f == kPropType) { RefreshPalette(); int k = PalFind(arg(3)); if (k < 0) { *why = "not in the palette: " + arg(3); return Step::Failed; } v = (float)k; }
            if (f == kPropStyle && !isdigit((unsigned char)arg(3)[0])) {   // Forge10: prop <id> surface wood
                v = -1.f;
                for (int k = 0; k < (int)KitStyles().size(); k++) if (Lower(arg(3)) == KitStyles()[k].id) v = (float)k;
                if (v < 0) { *why = "surface: one of the kit's styles (construct status: styles)"; return Step::Failed; }
            }
            if (f == kPropLock || f == kPropSoft) v = (Lower(arg(3)) == "on" || arg(3) == "1") ? 1.f : 0.f;
            if (f == kPropMapWeather || f == kPropMapFog) v = (Lower(arg(3)) == "on" || arg(3) == "1") ? 1.f : 0.f;   // Forge7
            if (f == kPropMapPreview) { v = -1.f; for (int k = 0; k < kModeCount; k++) if (Lower(arg(3)) == kModeKey[k]) v = (float)k; }
            if (f == kPropModes && !isdigit((unsigned char)arg(3)[0])) {   // modes elimination,postgrab | all
                int m = 0;
                std::string s = Lower(arg(3)) + ",";
                for (size_t at = 0, c; (c = s.find(',', at)) != std::string::npos; at = c + 1)
                    for (int k = 0; k < kModeCount; k++) if (s.substr(at, c - at) == kModeKey[k]) m |= 1 << k;
                v = (float)m;
            }
            ok = SetProp(Lower(arg(1)) == "map" ? kConstructMapId : uid(1), f, v, why);   // Forge7: prop map speed|gravity|weather|fog|preview <v>
            res = "#" + arg(1) + " " + names[f] + (action ? std::string() : " " + arg(3));
        }
        else if (sub == "off") { TurnOff(); res = "off"; }
        else if (sub == "ray") {   // tests: LP2's own Havok ray only (not the building-block boxes): ray x0 y0 z0 x1 y1 z1
            float f[3] = {num(1), num(2), num(3)}, t[3] = {num(4), num(5), num(6)}, out[4] = {};
            char b[96];
            if (RayHit(f, t, out)) _snprintf_s(b, _TRUNCATE, "hit %.1f %.1f %.1f", out[0], out[1], out[2]);
            else _snprintf_s(b, _TRUNCATE, "miss");
            res = b;
            ap.watchSeconds = 0;
        }
        else if (sub == "hkx") {   // the play-test bake's Havok body (work\lp1-port\construct_bake.py): hkx <path without .hkx> | hkx off
            std::string p = Lower(arg(1)) == "off" ? std::string() : arg(1);
            ok = KitHavokLoad(p, why);
            res = "havok " + KitHavokStatus();
        }
        else if (sub == "pick") {
            RefreshPalette();
            int k = PalFind(arg(1));
            if (k < 0) { *why = "not in the palette: " + arg(1) + " (construct palette)"; ok = false; }
            else { g_pal = k; res = g_palette[k].label; }
        } else if (sub == "place") {
            RefreshPalette();
            size_t n = 1;
            if (a.size() >= 2 && !isdigit((u8)a[1][0]) && a[1][0] != '-') {
                int k = PalFind(a[1]);
                if (k < 0) { *why = "not in the palette: " + a[1]; return Step::Failed; }
                g_pal = k;
                n = 2;
            }
            if (g_mode == Mode::Edit && a.size() < n + 3) UpdateCursor();
            if (a.size() >= n + 3) {
                float p[3] = {num(n), num(n + 1), num(n + 2)};
                Item it = PaletteItem(p, a.size() >= n + 4 ? num(n + 3) : 0.f);
                Edit e;
                e.op = Edit::Add;
                e.item = it;
                ok = Do({e}, why);
            } else if (g_mode == Mode::Edit) ok = Place(why, nullptr);
            else { *why = "place without x y z needs edit mode (the cursor)"; ok = false; }
            if (ok) res = "#" + std::to_string(g_items.back().id) + " " + (g_items.back().cls.empty() ? "spawn" : g_items.back().cls);
        } else if (sub == "grab") {
            if (g_mode == Mode::Edit) UpdateCursor();
            ok = Grab(a.size() > 1 ? uid(1) : 0, why);
            if (ok) res = "holding #" + std::to_string(g_grab);
        } else if (sub == "drop") { if (g_mode == Mode::Edit) UpdateCursor(); ok = Drop(why); res = "dropped"; }
        else if (sub == "cancel") { ClearGrab(); res = "cancelled"; }
        else if (sub == "move") {
            Item* it = Find(uid(1));
            if (!it || a.size() < 5) { *why = "move <id> x y z [yaw]"; ok = false; }
            else if (Locked(it, why)) ok = false;
            else {
                Edit e; e.op = Edit::Set; e.id = it->id; e.item = Data(*it);
                e.item.pos[0] = num(2); e.item.pos[1] = num(3); e.item.pos[2] = num(4);
                if (a.size() > 5) e.item.yaw = num(5);
                ok = Do({e}, why);
                res = "moved #" + std::to_string(e.id);
            }
        } else if (sub == "rotate") {
            unsigned id = a.size() > 2 ? uid(1) : 0;
            float deg = a.size() > 2 ? num(2) : (a.size() > 1 ? num(1) : RotStep());
            if (g_mode == Mode::Edit && !id) UpdateCursor();
            ok = SetYaw(id, deg, true, why);
            res = "rotated";
        } else if (sub == "yaw") {
            unsigned id = a.size() > 2 ? uid(1) : 0;
            if (g_mode == Mode::Edit && !id) UpdateCursor();
            ok = SetYaw(id, a.size() > 2 ? num(2) : num(1), false, why);
            res = "yaw set";
        } else if (sub == "pitch" || sub == "roll") {   // Forge5: pitch|roll [id] <deg> (relative, like rotate); held / hovered without id
            unsigned id = a.size() > 2 ? uid(1) : 0;
            float deg = a.size() > 2 ? num(2) : (a.size() > 1 ? num(1) : RotStep());
            if (g_mode == Mode::Edit && !id) UpdateCursor();
            ok = SetTilt(id, sub == "roll", deg, true, why);
            res = sub + " turned";
        } else if (sub == "resetrot") {
            if (g_mode == Mode::Edit && a.size() < 2) UpdateCursor();
            ok = ResetRotation(uid(1), why);
            res = "rotation reset";
        } else if (sub == "kitlook") {   // Forge10: kitlook 1|0: the lit object look or the old scenery copy (A / B)
            KitSetObjectLook(arg(1) != "0" && Lower(arg(1)) != "off");
            for (auto& i : g_items) if (i.type == T::Piece) { Despawn(i); SpawnLive(i); }
            res = KitObjectLook() ? "object look" : "scenery look";
            ok = true;
        } else if (sub == "floor") {   // Forge6: floor [id]: drop to the floor (no id: what you point at, or the selection)
            if (g_mode == Mode::Edit && a.size() < 2) UpdateCursor();
            ok = DropToFloor(a.size() > 1 ? uid(1) : 0, why);
            res = "dropped";
        } else if (sub == "select") {   // Forge6: select <ids> | add <ids> | toggle <id> | box x0 z0 x1 z1 [y] | all | none
            std::string m = Lower(arg(1));
            size_t from = 1;
            if (m == "none") g_sel.clear();
            else if (m == "all") { g_sel.clear(); for (auto& i : g_items) g_sel.push_back(i.id); }
            else if (m == "box") { float y = a.size() > 6 ? num(6) : 0.f; float p0[3] = {num(2), y, num(3)}, p1[3] = {num(4), y, num(5)}; SelBox(p0, p1); }
            else {
                if (m == "add" || m == "toggle") from = 2; else g_sel.clear();
                for (size_t k = from; k < a.size(); k++) {
                    unsigned id = uid(k);
                    if (!Find(id)) { *why = "no item #" + std::to_string(id); ok = false; break; }
                    if (m == "toggle" && InSel(id)) g_sel.erase(std::find(g_sel.begin(), g_sel.end(), id)); else if (!InSel(id)) g_sel.push_back(id);
                }
            }
            res = std::to_string(g_sel.size()) + " selected";
        } else if (sub == "group") {   // Forge6: group rotate|pitch|roll <deg> | move dx dy dz | nudge <dir> | delete | dup | lock | level
            std::string m = Lower(arg(1));
            float z[3] = {};
            if (g_grab) { *why = "drop what you hold first"; ok = false; }
            else if (m == "rotate") ok = GroupTurn(ConRot(num(2)), z, why);
            else if (m == "pitch") ok = GroupTurn(ConRot(0.f, num(2), 0.f), z, why);
            else if (m == "roll") ok = GroupTurn(ConRot(0.f, 0.f, num(2)), z, why);
            else if (m == "move") { float d[3] = {num(2), num(3), num(4)}; ok = GroupTurn(ConRot(), d, why); }
            else if (m == "nudge") {
                static const char* dirs[] = {"fwd", "back", "left", "right", "up", "down"};
                int k = -1;
                for (int i = 0; i < 6; i++) if (Lower(arg(2)) == dirs[i]) k = i;
                if (k < 0) { *why = "group nudge fwd|back|left|right|up|down"; ok = false; }
                else { g_hover = 0; ok = Nudge(0, k, why); }
            }
            else if (m == "delete") ok = GroupDelete(why);
            else if (m == "dup") ok = GroupDup(why);
            else if (m == "lock") ok = GroupLock(why);
            else if (m == "level") ok = GroupLevel(why);
            else { *why = "group rotate|pitch|roll <deg> | move dx dy dz | nudge <dir> | delete | dup | lock | level"; ok = false; }
            res = "group " + m + " (" + std::to_string(g_sel.size()) + " items)";
        } else if (sub == "prefab") {   // Forge6: prefab save [name] | place <name> [x y z [yaw]] | delete <name> | list
            std::string m = Lower(arg(1));
            if (m == "save") {
                std::string n;
                for (size_t k = 2; k < a.size(); k++) n += (k > 2 ? " " : "") + arg(k);
                std::string saved;
                ok = SavePrefab(n, g_sel, why, &saved);
                res = saved;
            } else if (m == "place") {
                LoadPrefabs();
                if (a.size() >= 6) { float p[3] = {num(3), num(4), num(5)}; ok = PlacePrefab(arg(2), p, a.size() > 6 ? num(6) : 0.f, why); }
                else { if (g_mode == Mode::Edit) UpdateCursor(); ok = PlacePrefab(arg(2), g_cur.place, g_placeYaw, why); }
                res = std::to_string(g_sel.size()) + " placed";
            } else if (m == "delete") {   // Forge7: names with spaces; one undo step (`undo` brings it back)
                std::string n, done;
                for (size_t k = 2; k < a.size(); k++) n += (k > 2 ? " " : "") + arg(k);
                ok = DeletePrefab(n, why, &done);
                res = "deleted " + done;
            } else if (m == "rename") {   // Forge7: prefab rename <old> to <new> (names with spaces), or <old> <new>
                std::string from, to, done;
                size_t sep = 0;
                for (size_t k = 3; k + 1 < a.size() && !sep; k++) if (Lower(arg(k)) == "to") sep = k;
                if (!sep && a.size() == 4) sep = 3;
                for (size_t k = 2; k < sep; k++) from += (k > 2 ? " " : "") + arg(k);
                for (size_t k = sep + (a.size() == 4 && Lower(arg(3)) != "to" ? 0 : 1); sep && k < a.size(); k++) to += (to.empty() ? "" : " ") + arg(k);
                if (!sep) { *why = "prefab rename <old> to <new>"; ok = false; }
                else ok = RenamePrefab(from, to, why, &done);
                res = "renamed to " + done;
            } else if (m == "list" || m.empty()) {
                LoadPrefabs();
                RefreshPalette();
                for (auto& p : g_prefabs) res += (res.empty() ? "" : ", ") + p.name + " (" + std::to_string(p.items.size()) + ")";
                if (res.empty()) res = "no prefabs";
            } else { *why = "prefab save [name] | place <name> [x y z [yaw]] | rename <old> to <new> | delete <name> | list"; ok = false; }
        } else if (sub == "nudge") {
            static const char* dirs[] = {"fwd", "back", "left", "right", "up", "down"};
            unsigned id = a.size() > 2 ? uid(1) : 0;
            std::string d = Lower(a.size() > 2 ? arg(2) : arg(1));
            int k = -1;
            for (int i = 0; i < 6; i++) if (d == dirs[i]) k = i;
            if (k < 0) { *why = "nudge [id] fwd|back|left|right|up|down"; return Step::Failed; }
            if (g_mode == Mode::Edit) UpdateCursor();
            ok = Nudge(id, k, why);
            res = "nudged " + d;
        } else if (sub == "lock" || sub == "unlock") {
            if (g_mode == Mode::Edit && a.size() < 2) UpdateCursor();
            bool now = false;
            ok = Lock(uid(1), sub == "lock" ? 1 : 0, why, &now);
            res = now ? "locked" : "unlocked";
        } else if (sub == "delete") { if (g_mode == Mode::Edit) UpdateCursor(); ok = Delete(uid(1), why); res = "deleted"; }
        else if (sub == "dup") { unsigned nid = 0; if (g_mode == Mode::Edit) UpdateCursor(); ok = Dup(uid(1), false, why, &nid); res = "#" + std::to_string(nid); }
        else if (sub == "undo" || sub == "redo") { ok = UndoRedo(sub == "undo", why); res = sub; }
        else if (sub == "grid") {
            float g = num(1);
            int k = -1;
            for (int i = 0; i < (int)(sizeof(kGrid) / sizeof(kGrid[0])); i++) if (kGrid[i] == g) k = i;
            if (k < 0) { *why = "grid 0|10|25|50|100|200|500"; ok = false; } else { g_gridIdx = k; res = arg(1) + " cm"; }
        } else if (sub == "rotstep") {
            int k = -1;
            for (int i = 0; i < 4; i++) if (kRot[i] == num(1)) k = i;
            if (k < 0) { *why = "rotstep 5|15|45|90"; ok = false; } else { g_rotIdx = k; res = arg(1) + " deg"; }
        } else if (sub == "carry" || sub == "free") { g_free = Lower(arg(1)) == "on"; if (a.size() > 2) g_hold = num(2) * 100.f; res = g_free ? "carry" : "surface"; }
        else if (sub == "save") { std::string n = a.size() > 1 ? Sanitize(arg(1)) : Stem(); ok = SaveFile(n, why); if (ok) { if (n == Stem()) g_dirty = false; res = Narrow(FileOf(n)); } }
        else if (sub == "load") {
            std::string n = a.size() > 1 ? Sanitize(arg(1)) : Stem(), note;
            ok = LoadFile(n, why, &note);
            if (ok && g_mode == Mode::Edit) Resync(true);
            res = std::to_string(g_items.size()) + " items from " + n + note;
        }
        else if (sub == "new") {
            std::vector<Edit> g;
            for (auto& i : g_items) { Edit e; e.op = Edit::Del; e.id = i.id; g.push_back(e); }
            if (!(g_mapSet == MapSet())) { Edit e; e.op = Edit::Map; g.push_back(e); }   // Forge7: map settings to normal
            ok = g.empty() || Do(g, why);
            if (ok) g_kept.clear();   // Forge8
            res = "empty layout";
        } else if (sub == "cam") {
            if (a.size() < 6) { *why = "cam x y z yaw pitch [fov] (cm, degrees; yaw 0 = +z)"; ok = false; }
            else {
                float p[3] = {num(1), num(2), num(3)};
                RequestCam(p, num(4) * kDeg, num(5) * kDeg, a.size() > 6 ? num(6) : 0.f);
                // the Present thread picks it up; the pose is set here too so the cursor follows at once
                float y = num(4) * kDeg, pt = num(5) * kDeg;
                float t[3] = {p[0] + sinf(y) * cosf(pt) * 1000.f, p[1] + sinf(pt) * 1000.f, p[2] + cosf(y) * cosf(pt) * 1000.f};
                FreeCamPose old = FreeCamGetPose();
                FreeCamSetPose(p, t, a.size() > 6 ? num(6) : old.fov);
                if (g_mode == Mode::Edit) UpdateCursor();
                res = "camera set";
            }
        } else if (sub == "apply") {   // a raw Edit message (the co-op path): {"op":"add|set|del","id":N,"item":{...}}
            Json j;
            if (!Json::parse(arg(1), j)) { *why = "apply <json>: not JSON"; return Step::Failed; }
            Edit e;
            std::string op = j.str("op");
            e.op = op == "add" ? Edit::Add : op == "set" ? Edit::Set : op == "del" ? Edit::Del : (Edit::Op)-1;
            if ((int)e.op < 0) { *why = "op add|set|del"; return Step::Failed; }
            e.id = (unsigned)j.num("id", 0);
            if (e.op != Edit::Del) { const Json* it = j.get("item"); if (!it || !ItemFromJson(*it, &e.item, why)) { if (why->empty()) *why = "no item"; return Step::Failed; } }
            ok = Do({e}, why);
            res = op;
        } else { *why = "unknown: construct help"; return Step::Failed; }
        if (!ok) return Step::Failed;
        if (g_mode == Mode::Edit) UpdateCursor();
        g_modeAtomic = (int)g_mode;
        BuildView();
        ap.newv = res + " (" + std::to_string(g_items.size()) + " items)";
        return Step::Done;
    };
    (void)num;
    return Submit(job);
}

}  // namespace door
