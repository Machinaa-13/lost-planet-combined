// LP1's start loadout and its carry rules on LP1 stages (Loadout1, 2026-12-08; parity m01-PF15; Chris 12-08: "LP1
// missions start with what the game gives", a loadout modifier may change it later). Notes: notes\engine\weapons.md
// "LP1 start loadout (Loadout1)", notes\lp1-rules\ui-hud.md section 10.
//
// LP1 (LostPlanetDX10.exe 1.004) keeps your weapons in the per-player record cPlayer::PlInfo (body, 8 weapon type ids,
// 8 magazines, 8 round counts, life / T-ENG):
//  - cMissionBase::start 0x009CF8F0 resets it (0x009AC4B0): MG uWp01, hand grenades uWp08 variant 4, anchor uWp00,
//    and the "new" byte, so the first build gives each weapon its parameter row's start count (FUN_008430F0: MG 300,
//    grenades 10). createStage 0x009ADAA0 then applies the stage's own changes (0x009AC740, not on a continue):
//    s223 (Mission 0) has no grenades; s222 / s224 / s621 / s622 start in a VS.
//  - every stage end stores your character back into it (cStageBase::vfunc_07 -> 0x009AC500): the next stage of the
//    mission starts with what you carried;
//  - MISSION FAILED > Retry starts the mission object again (cMissionBase::start resets the record) and rebuilds you
//    new: the mission's start set with full start counts and the stage's changes, whatever you carried at the
//    checkpoint or at the death (T-ENG 1000 the same way). The continue snapshot (continue point 0x00669430 ->
//    0x009A7000, restored by 0x00668370 / 0x00668410 -> 0x009A3880 when the mission object's +0x30 says "continue")
//    is the saved game's (title Continue), not Retry's: CODE, not measured.
// Real LP1 (game\LP1o, work\scratch\loadout1\lp1\m0.json / all_all.json): s223 start MG 300 (magazine 50) + anchor, no
// grenades; s104 start MG 300, grenades 10, anchor; s104 -> s111 keeps yours (155 / 4); Retry after spending (s223 at
// h31 with 200 then 77; s104 at h7; s111 at h2 with 99 / 3 then 40 / 1): MG 300, grenades 10 (s223: none) every time.
//
// LP2 keeps its own record (sGameManager mpPlayer[n]; uCtrlPlayer::spawnBody 0x008FB130 builds the body from it) and
// stores the live body back into it at every area change, so on LP1 stages ours carried everything everywhere: the
// rounds of the last life at a mission start and at a Retry (before, LP2r: s223 start MG 350 + uWp15 325 / 325).
// Hand grenades: LP2 counts 100 units a throw, LP1 throws; lp1_nades.cpp makes uWp15 count throws on LP1 stages, so the
// counts here are throws (Nades 2026-12-23; from Loadout1 12-08 until then LP1's 10 were 10 units = one throw).
//
// Ours ([Rules] Loadout = Game, default; host rule, a co-op guest gets the host's): LP1's rules on top of LP2's spawn,
// a few frames after your body stands (mission.cpp tells the load kind, Lp1MissionLoadKind):
//  - mission start: LP1's start set from lpc\lp1_loadout.ini (work\lp1-port\lp1_loadout.py reads it from LP1's code /
//    parameter rows; built-in copy below when the file is missing), as LP2 twins (uWp01 -> uWp30, uWp08 -> uWp15),
//    with the stage's changes (s223: no grenades). VS starts (s222 / s224 / s621 / s622) give the pilot's set on foot
//    (logged; the VS start itself is not done here);
//  - Retry (and a checkpoint restart / reload of the stage): the same, LP1's start set with the stage's changes;
//  - arrival from another stage of the mission: what you carried (LP2 carries it already; a slot the stage clears is
//    cleared).
// Slot 5 (LP2's T-ENG Supplier) is left to [Rules] TEngSupplier (teng_supplier.cpp). Weapons the target set doesn't
// have are taken out of their slot (dropWeapon's detach without the drop), missing ones made with createUnitById and
// attached quietly (resident classes only, as ui_loadout.cpp), rounds written to the weapon (+0x20FC magazine,
// +0x20FE carried). [Rules] Loadout = Custom: none of this (LP2's spawn, and ui_loadout.cpp's picks, as before).
// Door: lp1.loadoutRule, lp1.loadoutApplied (this load), lp1.loadoutApplies (since start), lp1.loadoutPending.
//
// KEEP WEAPONS (Roar6 2026-12-23, Chris: "Modifier"; [Rules] KeepWeapons = Off (default, LP1's rule) / On; host rule
// through HostRule, each player keeps their own guns): with Loadout = Game, leaving a cleared mission's last stage
// (mission [7] 0x1) remembers what you carried (g_live); the next mission's first stage, when it loads as a mission
// start, gives you that instead of LP1's start set (minus slots the stage clears, as an arrival). That set is this
// mission's "came in with" set, kept per player in LPCStats.ini [KeepWeapons] (Mission, Stage, Slot0..7 = id, magazine,
// rounds): a Retry, a restart of the mission and a start of that mission from the menu (our Continue) give it again.
// Any other mission start (a new game, another mission from the menu, Mission 0) gets LP1's set. T-ENG: LP1's start
// value (lp1_teng.cpp, unchanged); the anchor and slot 5 as above. Guns whose archive only one stage loads: the energy
// gun's archive is pinned before it is made (lp1_wp03.cpp Lp1Wp03Pin); Bandero's pistol is uWp0C variant 0x0B
// (resident; the variant is compared too). Loadout = Custom: none of this. Door: lp1.loadoutKeep / Kept / Carry.
// LPC.log lines "lp1 loadout: ...".
#include "../lpc.h"
#include "mission.h"
#include "lp1_loadout.h"
#include "lp1_teng.h"
#include "lp1_wp03.h"
#include "lp1_nades.h"
#include "../lp2_locks.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kCreate = 0x009AB870;     // createUnitById (cdecl: cat, model, sub, variant, kind, reg, netIdx, 0)
constexpr DWORD kAttach = 0x009D3F80;     // attachWeaponToSlot, thiscall on the body (weapon, slot, quiet), RET 0xC
constexpr DWORD kClearSlot = 0x009B3E60;  // the body's joint records of a weapon slot, thiscall (slot), RET 4
constexpr DWORD kGetLife = 0x009B6F80;    // uCharacterBase mLife getter (XOR-stored), thiscall
constexpr int kWp = 0x1688;               // uCharacterBase mpWp[8]
constexpr int kSlotByte = 0x164D;         // per-slot byte dropWeapon clears first
constexpr int kTypeId = 0x1C;             // unit type id (category << 24 | model << 16 | sub << 8 | variant)
constexpr int kMag = 0x20FC, kCarried = 0x20FE;   // uWeapon mBulletNum / mBulletMax (s16)
constexpr int kParam = 0x2184;            // uWeapon parameter row (+0x32 magazine, +0x34 maximum, < 0 infinite)
constexpr int kMode = 0xB78;              // body mode (0 = standing / moving)
constexpr int kSupplier = 5;              // LP2's T-ENG Supplier slot: [Rules] TEngSupplier's

using Create_t = u8*(__cdecl*)(int cat, int model, int sub, int sub2, int kind, int reg, int netIdx, int zero);
using Attach_t = void(__thiscall*)(u8* body, u8* weapon, int slot, char quiet);
using Slot_t = void(__thiscall*)(u8* body, int slot);
using Vf1_t = void(__thiscall*)(u8* self, int a);
using Vf0_t = void(__thiscall*)(u8* self);
using GetLife_t = float(__thiscall*)(u8* self);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Slot { DWORD id = 0; short mag = -1, carried = -1; };
struct Set { Slot s[8]; bool valid = false; };

// ---------------------------------------------------------------- data (lpc\lp1_loadout.ini)
struct Row { DWORD twin; int rounds, mag; };
std::map<DWORD, Row> g_rows;                       // LP1 type id -> LP2 twin + start rounds / magazine
DWORD g_start[8];                                  // [Start] SlotN (LP1 type ids)
std::map<std::string, std::map<std::string, DWORD>> g_stage;   // "s223" -> {"Slot1": 0, "Body": ...}
bool g_data;
const char* g_dataFrom = "built-in";

void BuiltIn() {   // = lp1_loadout.py's output for LP1 1.004 (used when lpc\lp1_loadout.ini is missing)
    DWORD st[8] = {0x04010000, 0x04080004, 0, 0, 0, 0, 0x04000000, 0};
    memcpy(g_start, st, sizeof st);
    g_rows[0x04000000] = {0x04000000, -1, -1};
    g_rows[0x04010000] = {0x04300000, 300, 50};
    g_rows[0x04080000] = {0x04150000, 10, 10};
    g_rows[0x04080004] = {0x04150000, 10, 10};
    g_rows[0x04410000] = {0x04410000, -1, -1};
    g_stage["s223"]["Slot1"] = 0;
    for (const char* s : {"s222", "s224"}) {
        auto& m = g_stage[s];
        m["Body"] = 0x02080000; m["Vs"] = 0x01000000;
        for (int i = 0; i < 8; i++) { char k[16]; sprintf_s(k, "Slot%d", i); m[k] = 0; sprintf_s(k, "VsSlot%d", i); m[k] = 0; }
        m["Slot0"] = m["Slot1"] = 0x04410000; m["VsSlot0"] = 0x04010000; m["VsSlot1"] = 0x04080000; m["VsSlot6"] = 0x04000000;
    }
    for (const char* s : {"s621", "s622"}) {
        auto& m = g_stage[s];
        m["Body"] = 0x02070000; m["Vs"] = 0x01000000;
        for (int i = 0; i < 8; i++) { char k[16]; sprintf_s(k, "Slot%d", i); m[k] = 0; sprintf_s(k, "VsSlot%d", i); m[k] = 0; }
        m["VsSlot0"] = 0x04010000; m["VsSlot1"] = 0x04080000; m["VsSlot6"] = 0x04000000;
    }
}

void LoadData() {
    if (g_data) return;
    g_data = true;
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\lp1_loadout.ini";
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
        BuiltIn();
        Log("lp1 loadout: lpc\\lp1_loadout.ini missing: LP1 1.004's set built in (run work\\lp1-port\\lp1_loadout.py)");
        return;
    }
    g_dataFrom = "lpc\\lp1_loadout.ini";
    auto hex = [](const wchar_t* s) { return (DWORD)wcstoul(s, nullptr, 16); };
    for (int i = 0; i < 8; i++) {
        wchar_t k[16], v[32];
        swprintf_s(k, L"Slot%d", i);
        GetPrivateProfileStringW(L"Start", k, L"0", v, 32, p.c_str());
        g_start[i] = hex(v);
    }
    static wchar_t buf[32768];
    DWORD n = GetPrivateProfileSectionW(L"Weapons", buf, 32768, p.c_str());
    for (wchar_t* q = buf; q < buf + n && *q; q += wcslen(q) + 1) {
        const wchar_t* eq = wcschr(q, L'=');
        if (*q == L';' || !eq) continue;
        DWORD id = hex(q), twin = 0;
        int r = -1, m = -1, mx = -1;
        if (swscanf_s(eq + 1, L"%x,%d,%d,%d", &twin, &r, &m, &mx) >= 3) g_rows[id] = {twin, r, m};
    }
    n = GetPrivateProfileSectionNamesW(buf, 32768, p.c_str());
    for (wchar_t* q = buf; q < buf + n && *q; q += wcslen(q) + 1) {
        if (wcsncmp(q, L"Stage ", 6)) continue;
        char stage[16] = {};
        WideCharToMultiByte(CP_ACP, 0, q + 6, -1, stage, 15, nullptr, nullptr);
        static wchar_t sec[8192];
        DWORD m = GetPrivateProfileSectionW(q, sec, 8192, p.c_str());
        for (wchar_t* e = sec; e < sec + m && *e; e += wcslen(e) + 1) {
            const wchar_t* eq = wcschr(e, L'=');
            if (*e == L';' || !eq) continue;
            char key[32] = {};
            WideCharToMultiByte(CP_ACP, 0, e, (int)(eq - e), key, 31, nullptr, nullptr);
            g_stage[stage][key] = hex(eq + 1);
        }
    }
    Log("lp1 loadout: %s: start %08X %08X .. slot 6 %08X, %zu weapon rows, %zu stages with their own set", g_dataFrom, g_start[0],
        g_start[1], g_start[6], g_rows.size(), g_stage.size());
}

// LP1's set for a stage start (mission start / arrival: the stage's changes applied to `base`, LP1 type ids)
void StageChanges(const std::string& stage, DWORD lp1[8], const char** note) {
    auto it = g_stage.find(stage);
    if (it == g_stage.end()) return;
    const auto& m = it->second;
    auto body = m.find("Body");
    bool vs = body != m.end() && (body->second >> 24) == 2;
    for (int i = 0; i < 8; i++) {
        char k[16];
        sprintf_s(k, vs ? "VsSlot%d" : "Slot%d", i);   // a VS start: the pilot's set (on foot here)
        auto f = m.find(k);
        if (f != m.end()) lp1[i] = f->second;
    }
    if (vs) *note = " (LP1 starts this stage in a VS: the pilot's set on foot; the VS start isn't done here)";
}

Set FromLp1(const DWORD lp1[8]) {
    Set t;
    t.valid = true;
    for (int i = 0; i < 8; i++) {
        if (!lp1[i]) continue;
        auto r = g_rows.find(lp1[i]);
        if (r == g_rows.end()) r = g_rows.find(lp1[i] & 0xFFFFFF00);   // another variant: the class row
        if (r == g_rows.end()) { Log("lp1 loadout: LP1 type %08X (slot %d) has no LP2 twin: left out", lp1[i], i); continue; }
        t.s[i].id = r->second.twin;
        t.s[i].carried = (short)r->second.rounds;
        t.s[i].mag = (short)r->second.mag;
    }
    return t;
}

// ---------------------------------------------------------------- the body
u8* Body() {   // your character on foot, alive
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    if (!me || !Rd(me + 0x1F, &cat) || cat != 1) return nullptr;
    float life = 0;
    Lp2LockSnap snap;
    __try { life = ((GetLife_t)kGetLife)(me); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_loadout.cpp:Body")) { return nullptr; }
    return life > 0.f ? me : nullptr;
}
u8* SlotW(u8* body, int i) { u8* w = nullptr; Rd(body + kWp + 4 * i, &w); return w; }
DWORD IdOf(u8* w) { DWORD id = 0; if (w) Rd(w + kTypeId, &id); return id; }

Set ReadSet(u8* body) {
    Set t;
    t.valid = true;
    for (int i = 0; i < 8; i++) {
        if (i == kSupplier) continue;
        u8* w = SlotW(body, i);
        if (!w) continue;
        t.s[i].id = IdOf(w);
        Rd(w + kMag, &t.s[i].mag);
        Rd(w + kCarried, &t.s[i].carried);
    }
    return t;
}

std::string Show(const Set& t) {
    std::string o;
    char b[64];
    for (int i = 0; i < 8; i++) {
        if (!t.s[i].id) continue;
        if (t.s[i].carried >= 0) sprintf_s(b, " %d:%08X %d/%d", i, t.s[i].id, t.s[i].mag, t.s[i].carried);
        else sprintf_s(b, " %d:%08X", i, t.s[i].id);
        o += b;
    }
    return o.empty() ? " (none)" : o;
}

bool Givable(DWORD id) {   // resident weapon classes (g_residentUnitClasses 0x017315B8): every LP1 stage can make them
    int m = (id >> 16) & 0xFF;
    if ((id >> 24) == 4 && m == 0x03) return Lp1Wp03Pin();   // Roar6: the energy gun once its archive is pinned
    return (id >> 24) == 4 && ((m >= 0x30 && m <= 0x34) || (m >= 0x15 && m <= 0x19) || m == 0x08 || m == 0x0A ||
                               m == 0x0C || m == 0x40 || m == 0x41 || m == 0x43 || m == 0x44);
}

// dropWeapon's detach (0x009C1550, first part) without the drop, then the unit is removed (teng_supplier.cpp's way)
bool TakeOut(u8* body, int slot) {
    u8* w = SlotW(body, slot);
    if (!w) return false;
    Lp2LockSnap snap;
    __try {
        body[kSlotByte + slot] = 0;
        ((Vf1_t)(*(void***)w)[0x60C / 4])(w, 0);
        ((Slot_t)kClearSlot)(body, slot);
        *(u8**)(body + kWp + 4 * slot) = nullptr;
        *(u8**)(w + 0x24) = nullptr;   // uCoord mpParent / mParentNo, as equipWeapon leaves a free weapon
        *(int*)(w + 0x28) = -1;
        ((Vf0_t)(*(void***)w)[0x30 / 4])(w);   // remove (cUnit vtable +0x30)
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_loadout.cpp:TakeOut")) { return false; }
    return true;
}

u8* Give(u8* body, DWORD id, int slot) {
    Lp2LockSnap snap;
    u8* w = nullptr;
    __try {
        w = ((Create_t)kCreate)(4, (id >> 16) & 0xFF, (id >> 8) & 0xFF, id & 0xFF, body[0xCD0], 1, -1, 0);
        if (w) ((Attach_t)kAttach)(body, w, slot, 1);   // quiet: no pick-up message
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_loadout.cpp:Give")) { return nullptr; }
    return w && SlotW(body, slot) == w ? w : nullptr;
}

void Rounds(u8* w, const Slot& s) {
    if (s.carried < 0) return;   // no count (anchor, VS gun)
    if (s.mag < 0) return;       // Roar6: a carried weapon without a magazine (anchor -1/0, energy gun -1/0): left as made
    Lp1NadesAdopt(w);            // Nades 2026-12-23: a hand grenade counts throws here, not LP2's 100 units a throw
    short carried = s.carried, mag = s.mag < 0 ? s.carried : s.mag;
    u8* par = nullptr;
    short mx = -1;
    if (Rd(w + kParam, &par) && par && Rd(par + 0x34, &mx) && mx >= 0 && carried > mx) carried = mx;
    if (mag > carried) mag = carried;
    Wr(w + kCarried, carried);
    Wr(w + kMag, mag);
}

// ---------------------------------------------------------------- state
Set g_target;            // what this load's apply gives
Set g_live;              // what you carried at the last mission frame (alive, on foot)
bool g_pending;
double g_loadAt;
int g_kind;
int g_respawnsSeen;   // Roar7: Lp1MissionRespawns() handled (mission.cpp: dead -> alive on the same load = LP2's respawn)
long g_respawnApplies;
std::string g_why;
long g_appliedNow, g_applies;

bool g_ruleGame = true, g_ruleKeep = false;
double g_ruleAt = -1e9;
unsigned g_ruleGen;
void ReadRule() {   // [Rules] Loadout / KeepWeapons (host rules), read at most once a second (LPC.ini on disk)
    double now = LpcTestNow();
    // Roar7 2026-12-23: and at once when the host-rules channel says the rules changed (a guest saw the host's change
    // up to 2 s late: this timer on top of the channel's own once-a-second poll)
    unsigned gen = HostRulesGen();
    if (gen != g_ruleGen || now - g_ruleAt >= 1.0 || now < g_ruleAt) {
        g_ruleGen = gen;
        g_ruleAt = now;
        std::string v = HostRule("Loadout");
        g_ruleGame = _stricmp(v.c_str(), "Custom") != 0;
        std::string k = HostRule("KeepWeapons");
        g_ruleKeep = !_stricmp(k.c_str(), "On") || k == "1";
    }
}
bool RuleGame() { ReadRule(); return g_ruleGame; }
bool RuleKeep() { ReadRule(); return g_ruleKeep; }

// ---- KEEP WEAPONS
struct Carry { Set set; std::string next; int mission = -1; bool valid = false; } g_carry;
std::wstring Stats() { return g_gameDir + L"\\LPCStats.ini"; }
void SaveKept(int mission, const std::string& stage, const Set& t) {
    std::wstring f = Stats();
    wchar_t b[64], k[16];
    swprintf_s(b, L"%d", mission);
    WritePrivateProfileStringW(L"KeepWeapons", L"Mission", b, f.c_str());
    std::wstring ws(stage.begin(), stage.end());
    WritePrivateProfileStringW(L"KeepWeapons", L"Stage", ws.c_str(), f.c_str());
    for (int i = 0; i < 8; i++) {
        swprintf_s(k, L"Slot%d", i);
        if (t.s[i].id) swprintf_s(b, L"%08X,%d,%d", t.s[i].id, t.s[i].mag, t.s[i].carried); else b[0] = 0;
        WritePrivateProfileStringW(L"KeepWeapons", k, b, f.c_str());
    }
}
int KeptMission() { return (int)GetPrivateProfileIntW(L"KeepWeapons", L"Mission", -1, Stats().c_str()); }
bool LoadKept(int mission, Set* t) {
    if (mission < 0 || KeptMission() != mission) return false;
    std::wstring f = Stats();
    *t = Set();
    t->valid = true;
    int n = 0;
    for (int i = 0; i < 8; i++) {
        wchar_t k[16], v[64];
        swprintf_s(k, L"Slot%d", i);
        GetPrivateProfileStringW(L"KeepWeapons", k, L"", v, 64, f.c_str());
        unsigned id = 0; int mag = -1, car = -1;
        if (!v[0] || swscanf_s(v, L"%x,%d,%d", &id, &mag, &car) < 1 || !id) continue;
        t->s[i].id = id; t->s[i].mag = (short)mag; t->s[i].carried = (short)car;
        n++;
    }
    return n > 0;
}

void StageClears(const char* stage, Set* t) {   // a slot the stage's LP1 set clears is cleared (not for a VS start)
    auto it = g_stage.find(stage);
    if (it == g_stage.end()) return;
    auto body = it->second.find("Body");
    if (body != it->second.end() && (body->second >> 24) == 2) return;   // (a VS start isn't done here)
    for (auto& kv : it->second) {
        int n = -1;
        if (sscanf_s(kv.first.c_str(), "Slot%d", &n) == 1 && n >= 0 && n < 8 && !kv.second) t->s[n] = Slot();
    }
}

void OnUnload(const char* stage) {   // LP1: the stage end stores you; a cleared mission's last stage: carry it on
    // Nades 2026-12-23: LP2 stores your live weapons for the next area: grenades in its own units again (an LP1 stage's
    // load gives the throws back from g_live / the start set)
    if (u8* body = Body()) for (int i = 0; i < 8; i++) if (u8* w = SlotW(body, i)) Lp1NadesToLp2(w);
    int left = 0;
    if (RuleGame() && g_live.valid) for (auto& s : g_live.s) if ((s.id >> 16) == 0x0415 && s.carried > 0) left = s.carried;
    Lp1NadesLeft(left);
    if (!RuleGame() || !g_live.valid) return;
    std::string next = Lp1MissionNextStage();
    bool cleared = (Lp1MissionWord(8 + 7) & 1u) != 0;
    if (next.empty() || !cleared) return;
    g_carry.set = g_live;
    g_carry.next = next;
    g_carry.mission = Lp1MissionNumber();
    g_carry.valid = true;
    Log("lp1 loadout: Mission %d cleared, leaving %s with:%s (KEEP WEAPONS %s: %s)", g_carry.mission, stage,
        Show(g_live).c_str(), RuleKeep() ? "On" : "Off", RuleKeep() ? ("kept for " + next).c_str() : "LP1's set at the next start");
}

void Apply(u8* body) {
    std::string log;
    char b[160];
    int changed = 0;
    for (int i = 0; i < 8; i++) {
        if (i == kSupplier) continue;
        const Slot& want = g_target.s[i];
        u8* w = SlotW(body, i);
        DWORD have = IdOf(w);
        if (!want.id) {
            if (w) {
                bool ok = TakeOut(body, i);
                sprintf_s(b, " slot %d %08X taken out%s;", i, have, ok ? "" : " (FAILED)");
                log += b; changed++;
            }
            continue;
        }
        bool same = (have >> 16) == (want.id >> 16) && (((want.id >> 16) & 0xFF) != 0x0C || (have & 0xFF) == (want.id & 0xFF));
        if (w && same) {   // same category and model (uWp0C: and variant, Bandero's pistol is 0x0B): the rounds
            short m0 = -1, c0 = -1;
            Rd(w + kMag, &m0); Rd(w + kCarried, &c0);
            Rounds(w, want);
            short m1 = -1, c1 = -1;
            Rd(w + kMag, &m1); Rd(w + kCarried, &c1);
            if (m0 != m1 || c0 != c1) { sprintf_s(b, " slot %d %08X %d/%d -> %d/%d;", i, have, m0, c0, m1, c1); log += b; changed++; }
            continue;
        }
        if (!Givable(want.id)) { sprintf_s(b, " slot %d %08X not given (class not resident);", i, want.id); log += b; continue; }
        if (w) TakeOut(body, i);
        u8* nw = Give(body, want.id, i);
        if (nw) Rounds(nw, want);
        sprintf_s(b, " slot %d %08X -> %08X%s;", i, have, want.id, nw ? "" : " (FAILED)");
        log += b; changed++;
    }
    g_appliedNow++;
    g_applies++;
    Log("lp1 loadout: %s:%s:%s", g_why.c_str(), Show(g_target).c_str(), changed ? log.c_str() : " already so");
    Lp1MissionLog("loadout (%s):%s", g_why.c_str(), Show(g_target).c_str());
}

void OnLoad(const char* stage) {
    LoadData();
    g_appliedNow = 0;
    g_pending = false;
    g_respawnsSeen = Lp1MissionRespawns();   // Roar7: a death before this load was a Retry / Restart (the load gives the set)
    g_kind = Lp1MissionLoadKind();
    g_loadAt = LpcTestNow();
    g_ruleAt = -1e9;   // the rule as it is now
    Carry carry = g_carry;
    g_carry.valid = false;   // a carry is for the very next load only
    if (!RuleGame()) {
        g_live.valid = false;
        Log("lp1 loadout: [Rules] Loadout=Custom: %s keeps LP2's spawn (and the LOADOUTS picks)", stage);
        return;
    }
    int mission = Lp1MissionNumber();
    Set kept;
    if (g_kind == 1 && carry.valid && carry.next == stage && RuleKeep()) {   // KEEP WEAPONS: on from the mission before
        g_target = carry.set;
        StageClears(stage, &g_target);
        SaveKept(mission, stage, g_target);
        g_why = std::string("mission start ") + stage + " (KEEP WEAPONS: what you carried out of Mission " +
                std::to_string(carry.mission) + ")";
    } else if ((g_kind == 1 || g_kind == 3) && RuleKeep() && LoadKept(mission, &kept)) {   // Retry / restart / Continue
        g_target = kept;
        g_why = std::string(g_kind == 1 ? "mission start " : "retry ") + stage + " (KEEP WEAPONS: what you came into Mission " +
                std::to_string(mission) + " with)";
    } else if (g_kind == 1 || g_kind == 3) {   // mission start / Retry: LP1 resets the record and builds you new
        const char* note = "";
        DWORD lp1[8];
        memcpy(lp1, g_start, sizeof lp1);
        StageChanges(stage, lp1, &note);
        g_target = FromLp1(lp1);
        g_why = std::string(g_kind == 1 ? "mission start " : "retry ") + stage + note;
    } else if (g_kind == 2 && g_live.valid) {   // arrival: what you carried, minus a slot the stage clears
        g_target = g_live;
        StageClears(stage, &g_target);
        g_why = std::string("arrival in ") + stage + " (what you carried)";
    } else {
        Log("lp1 loadout: %s loaded (kind %d): LP2's spawn as it is", stage, g_kind);
        return;
    }
    g_pending = true;
}

// Roar7 2026-12-23: LP2's respawn after a death (uCtrlPlayer::vfunc_17 state 5, spawnBody keep 1: co-op, and solo with
// [LP1Test] Lp1Continue=0) loads nothing, so OnLoad never saw it: you stood up with LP2's respawn guns (measured LP2s,
// s104: MG 50/350 and grenades 325/325 instead of LP1's 300 / 10; a kept set lost). A death is LP1's Retry, so the
// respawn gets the Retry's set: with KEEP WEAPONS what you came into the mission with (LPCStats.ini, your own), else
// LP1's start set with the stage's changes. The rule is the host's (HostRule), the set each player's own.
void OnRespawn(const std::string& stage) {
    int mission = Lp1MissionNumber();
    Set kept;
    if (RuleKeep() && LoadKept(mission, &kept)) {
        g_target = kept;
        g_why = "respawn in " + stage + " (KEEP WEAPONS: what you came into Mission " + std::to_string(mission) + " with)";
    } else {
        const char* note = "";
        DWORD lp1[8];
        memcpy(lp1, g_start, sizeof lp1);
        StageChanges(stage.c_str(), lp1, &note);
        g_target = FromLp1(lp1);
        g_why = "respawn in " + stage + note;
    }
    g_appliedNow = 0;
    g_loadAt = LpcTestNow();
    g_pending = true;
    g_respawnApplies++;
}

void OnFrame(const char*, double, float) {
    if (!RuleGame()) { g_pending = false; return; }
    u8* body = Body();
    if (!body) return;
    int rs = Lp1MissionRespawns();
    if (rs != g_respawnsSeen) {   // alive again on the same load: LP2's respawn (hooks get no frames while you're dead)
        g_respawnsSeen = rs;
        std::string stage = Lp1MissionStage();
        if (!stage.empty()) OnRespawn(stage);
    }
    if (g_pending) {
        u8 mode = 0xFF;
        if (LpcTestNow() - g_loadAt < 1.0 || !Rd(body + kMode, &mode) || mode != 0) return;   // LP2's spawn / teleport first
        g_pending = false;
        Apply(body);
    }
    for (int i = 0; i < 8; i++) if (u8* w = SlotW(body, i)) Lp1NadesAdopt(w);   // Nades: made before the stage was up
    g_live = ReadSet(body);   // LP1 stores your character into the record at the stage end (cStageBase::vfunc_07)
}

const Lp1StageHook kHook = {"loadout", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

bool Lp1LoadoutOwnsSpawn() { return !Lp1MissionStage().empty() && RuleGame(); }

bool Lp1LoadoutRuleGame() { return RuleGame(); }

bool Lp1LoadoutDoorGet(const char* name, double* v) {
    if (!strcmp(name, "throws")) {   // Nades 2026-12-23: hand grenades you can throw (as the HUD counts them), -1 = none carried
        *v = -1;
        if (u8* body = Body()) for (int i = 0; i < 8; i++) { int n = Lp1NadesThrows(SlotW(body, i)); if (n >= 0) { *v = n; break; } }
        return true;
    }
    if (!strcmp(name, "rule")) { *v = RuleGame() ? 1 : 0; return true; }
    if (!strcmp(name, "applied")) { *v = (double)g_appliedNow; return true; }
    if (!strcmp(name, "applies")) { *v = (double)g_applies; return true; }
    if (!strcmp(name, "pending")) { *v = g_pending ? 1 : 0; return true; }
    if (!strcmp(name, "keep")) { *v = RuleKeep() ? 1 : 0; return true; }
    if (!strcmp(name, "kept")) { *v = KeptMission(); return true; }
    if (!strcmp(name, "carry")) { *v = g_carry.valid ? 1 : 0; return true; }
    if (!strcmp(name, "respawns")) { *v = (double)g_respawnApplies; return true; }   // Roar7: respawn sets given
    return false;
}

void Lp1LoadoutInstall() {
    static bool done;
    if (done) return;
    done = true;
    Lp1MissionAddHook(&kHook);
    Log("lp1 loadout: installed ([Rules] Loadout = %s, KeepWeapons = %s): LP1's start set at a mission start / Retry on LP1 stages, carried across stages",
        RuleGame() ? "Game" : "Custom", RuleKeep() ? "On" : "Off");
}
