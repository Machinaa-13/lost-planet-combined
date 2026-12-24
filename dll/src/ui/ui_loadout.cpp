// Spawn loadouts and weapon unlocks (Tailor, 2026-11-02; Chris's design). Notes: notes\customization.md "Spawn loadout".
//
// * Every spawn and respawn (level start, checkpoint restart, respawn in place) gives you your loadout: PRIMARY into
//   the hand slot 0, SECONDARY into the stowed slot 7, GRENADES into slot 4. The weapon a slot held drops at your feet.
// * Weapons unlock for the loadout when you FIND them: the first time you hold one, anywhere, in either campaign (the
//   level's spawn weapons and pickups count; the ones we give don't). Kept per player in our own file LPCUnlocks.ini
//   next to the game ([Weapons] <type id hex> = 1 new / 2 seen), never in Capcom's save. New ones show a "*" in the
//   loadout lists until you have looked at them once.
// * Host rule [Rules] Loadouts = Found (default: your found weapons) | All (every weapon) | Off (the level's own spawn
//   weapons, as in LP2 / LP1). Personal choice: [Loadout] Primary / Secondary / Grenade = weapon type id (0 = keep the
//   map's).
// * How (the dev give of dev\spawn.cpp, Armory): create 0x009AB870 (cat 4, model, 0, variant, the player's kind byte
//   +0xCD0, 1, -1, 0), attach 0x009D3F80 (thiscall on the player: weapon, slot, 0; RET 0xC). Only classes that are
//   always loaded (resident: uWp30..34 hand weapons with their variants, uWp15..19 grenades, uWp08 LP1 grenade) are
//   given, so every LP2 chapter and LP1 stage can take them; other found weapons are listed but not given.
// * Co-op later: each player brings their own unlocks (this file); the arsenal rule (Full / LP1 / LP2) filters later.
#include "ui_internal.h"
#include "ui_custom.h"
#include "../rebuild/rebuild.h"
#include "../liveunit.h"
#include "../lp1/lp1_loadout.h"   // Loadout1 2026-12-08: LP1 stages give LP1's start set ([Rules] Loadout=Game)
#include "../lp1/lp1_bandero.h"   // Bandero 2026-12-10: Bandero's pistol (uWp0C variant 0x0B, resident class)
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct finds no weapons
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

namespace ui {
namespace {

using Create_t = BYTE*(__cdecl*)(int cat, int model, int sub, int sub2, int kind, int reg, int netIdx, int zero);
using Attach_t = void(__fastcall*)(BYTE* chr, void* edx, BYTE* weapon, int slot, int flag);
using GetLife_t = float(__fastcall*)(BYTE* chr, void* edx);
const Create_t kCreate = (Create_t)0x009AB870;
const Attach_t kAttach = (Attach_t)0x009D3F80;
const GetLife_t kGetLife = (GetLife_t)0x009B6F80;  // uCharacterBase mLife getter (thiscall; the value is XOR-keyed)

BYTE* PlayerBody() {  // the human the camera follows (null outside gameplay or in a VS)
    BYTE* cam = (BYTE*)rb::CameraIfFresh();
    if (!cam) return nullptr;
    __try {
        BYTE* u = *(BYTE**)(cam + 0x200);
        return (u && u[0x1F] == 0x01) ? u : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool RawLife(BYTE* u, float* life) {
    __try { *life = kGetLife(u, nullptr); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawMode(BYTE* u, BYTE* mode) {
    __try { *mode = u[0xB78]; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
BYTE* RawSlot(BYTE* u, int slot) {
    __try { return *(BYTE**)(u + 0x1688 + slot * 4); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
uint32_t RawTypeId(BYTE* w) {
    if (w && Lp1BanderoIs(w)) return kBanderoId;   // Bandero 2026-12-22: its unit carries variant 0 (LP2's handgun holds)
    __try { return w ? *(uint32_t*)(w + 0x1C) : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
BYTE* RawCreate(BYTE* me, uint32_t id) {
    __try {
        BYTE kind = me[0xCD0];
        return kCreate(4, (id >> 16) & 0xFF, (id >> 8) & 0xFF, id & 0xFF, kind, 1, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool RawAttach(BYTE* me, BYTE* w, int slot) {
    __try { kAttach(me, nullptr, w, slot, 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- unlocks (LPCUnlocks.ini)
std::mutex g_mx;
std::map<uint32_t, int> g_found;  // type id -> 1 new, 2 seen
bool g_loaded;
std::wstring File() { return g_gameDir + L"\\LPCUnlocks.ini"; }
void LoadUnlocks() {
    if (g_loaded) return;
    g_loaded = true;
    wchar_t buf[16384];
    DWORD n = GetPrivateProfileSectionW(L"Weapons", buf, 16384, File().c_str());
    for (wchar_t* p = buf; p < buf + n && *p; p += wcslen(p) + 1) {
        uint32_t id = wcstoul(p, nullptr, 16);
        const wchar_t* eq = wcschr(p, L'=');
        if (id && eq) g_found[id] = _wtoi(eq + 1) >= 2 ? 2 : 1;
    }
}
void SaveOne(uint32_t id, int st) {
    if (CProfileNoProgress()) { CProfileRefused("unlocks"); return; }   // Forge9m 2026-12-22
    wchar_t k[16], v[4];
    swprintf_s(k, L"%08X", id);
    swprintf_s(v, L"%d", st);
    WritePrivateProfileStringW(L"Weapons", k, v, File().c_str());
}

bool Givable(uint32_t id) {  // resident classes only (their files are always loaded)
    int m = (id >> 16) & 0xFF;
    if (Lp1BanderoIsId(id)) return true;   // uWp0C is resident (aPowerOn); lp1_bandero.cpp makes it Bandero's
    return (id >> 24) == 4 && ((m >= 0x30 && m <= 0x34) || (m >= 0x15 && m <= 0x19) || m == 0x08);
}
bool IsGrenade(uint32_t id) { int m = (id >> 16) & 0xFF; return (m >= 0x15 && m <= 0x19) || m == 0x08; }
bool Tracked(uint32_t id) {  // hand weapons and grenades (not the anchor uWp00 / equipment in slots 5, 6)
    int m = (id >> 16) & 0xFF;
    return (id >> 24) == 4 && m != 0x00 && m != 0x0A;
}

LiveUnit g_body;   // LiveUnit 2026-11-30: only compared with this frame's body (is(): also a new area instance = fresh)
bool g_dead, g_applied, g_force;
int g_wait;
std::set<BYTE*> g_given;     // weapon units we created this session (they don't count as found, even picked up again)
std::set<uint32_t> g_givenTypes;  // types we gave: a checkpoint reload brings them back in new units, not a find
std::set<BYTE*> g_seenUnits;  // weapon units already looked at on this body

int Rule() {  // 0 Off, 1 Found, 2 All
    std::string r = IniStr(L"Rules", L"Loadouts", "Found");
    return !_stricmp(r.c_str(), "Off") ? 0 : !_stricmp(r.c_str(), "All") ? 2 : 1;
}
uint32_t Choice(const wchar_t* k) { return (uint32_t)strtoul(IniStr(L"Loadout", k, "0").c_str(), nullptr, 0); }

void Apply(BYTE* me, const char* why, int rule) {
    char log[240];
    int n = sprintf_s(log, "loadout (%s, %s):", why, rule == 2 ? "All" : "Found");
    auto give = [&](const wchar_t* key, int slot) {
        uint32_t id = Choice(key);
        if (!id) return;
        const char* res = "";
        if (!Givable(id)) res = "not givable";
        else if (Lp1BanderoIsId(id) && !Lp1BanderoAllowed()) res = "LP1 weapon, host rule ARSENAL LP2 only";
        else if (rule == 1 && !LoadoutFound(id)) res = "not found yet";
        else if (RawTypeId(RawSlot(me, slot)) == id) res = "kept";
        else {
            BYTE* w = RawCreate(me, id);
            if (w) { g_given.insert(w); g_givenTypes.insert(id); }
            res = w && RawAttach(me, w, slot) && RawSlot(me, slot) == w ? "ok" : "FAILED";
        }
        n += sprintf_s(log + n, sizeof(log) - n, " %ls %08X->slot %d %s;", key, id, slot, res);
    };
    give(L"Secondary", 7);  // stowed first, so the primary's attach doesn't push the map's gun into slot 7
    give(L"Primary", 0);
    give(L"Grenade", 4);
    Log("%s", log);
}

}  // namespace

// ---------------------------------------------------------------- API (ui_custom.h)
int LoadoutRule() { return Rule(); }
int LoadoutFound(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_mx);
    LoadUnlocks();
    auto it = g_found.find(id);
    return it == g_found.end() ? 0 : it->second;
}
void LoadoutMarkSeen(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_mx);
    LoadUnlocks();
    auto it = g_found.find(id);
    if (it != g_found.end() && it->second == 1) { it->second = 2; SaveOne(id, 2); }
}
bool LoadoutGivable(uint32_t id) { return Givable(id); }
bool LoadoutIsGrenade(uint32_t id) { return IsGrenade(id); }
std::vector<uint32_t> LoadoutFoundList() {
    std::lock_guard<std::mutex> lk(g_mx);
    LoadUnlocks();
    std::vector<uint32_t> v;
    for (auto& kv : g_found) v.push_back(kv.first);
    return v;
}

// game thread (CustomGameThread, every frame): note found weapons, then dress a new or respawned body
void LoadoutGameThread() {
    BYTE* me = PlayerBody();
    if (!me) return;  // not in gameplay, in a VS, or paused (the camera stops): nothing changes
    static long lastSwitch = -1;
    long sw = SceneSwitchCount();  // every level load / checkpoint restart switches the scene; body pointers get reused
    bool fresh = !g_body.is(me) || sw != lastSwitch;
    lastSwitch = sw;
    if (fresh) { g_body.set(me); g_applied = false; g_wait = 45; g_dead = false; g_seenUnits.clear(); }
    // found: weapons that come into your hands: the level's spawn weapons (unless we gave that type: a checkpoint
    // reload restores our gifts in new units) and every pickup later on this body
    for (int s : {0, 1, 4, 7}) {
        BYTE* w = RawSlot(me, s);
        if (!w || g_given.count(w) || g_seenUnits.count(w)) continue;
        g_seenUnits.insert(w);
        uint32_t id = RawTypeId(w);
        if (!Tracked(id)) continue;
        if (!g_applied && g_givenTypes.count(id)) continue;  // spawn phase: a reload restoring our gift
        std::lock_guard<std::mutex> lk(g_mx);
        LoadUnlocks();
        if (CProfileNoProgress()) continue;   // Forge9m 2026-12-22: a weapon picked up in Construct isn't "found"
        if (!g_found.count(id)) { g_found[id] = 1; SaveOne(id, 1); Log("loadout: found %08X (new: shows * in the loadout)", id); }
    }
    float life = 1.f;
    if (RawLife(me, &life)) {
        if (life <= 0.f) g_dead = true;
        else if (g_dead) { g_dead = false; g_applied = false; g_wait = 45; }  // respawned in place
    }
    if (g_applied && !g_force) return;
    if (g_wait > 0) { g_wait--; return; }
    BYTE mode = 0xFF;
    if (!RawMode(me, &mode) || mode != 0) return;  // until the body stands (not mid spawn animation / action)
    bool forced = g_force;
    g_applied = true;
    g_force = false;
    int rule = Rule();
    if (rule == 0 && !forced) { Log("loadout: host rule Loadouts=Off: the level's spawn weapons"); return; }
    if (!forced && Lp1LoadoutOwnsSpawn()) { Log("loadout: LP1 stage, [Rules] Loadout=Game: LP1's own start set (lp1_loadout.cpp), no picks"); return; }   // Loadout1 2026-12-08
    Apply(me, forced ? "door" : "spawn", rule == 0 ? 1 : rule);
}

bool LoadoutDoorApply() { g_force = true; return true; }  // door custom.loadout 1: dress the body now

}  // namespace ui
