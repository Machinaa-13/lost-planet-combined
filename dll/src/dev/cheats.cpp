// Developer cheats (Chris's wishlist, job 08 E): god mode and infinite T-ENG for your own character.
// LPC.ini [Dev] God=0/1, InfiniteEnergy=0/1 set the start state (needs [Dev] Enabled=1); the F11 overlay and the
// door (CheatSet / CheatGet) switch them live. Offline / host only in spirit: in co-op this only touches your copy.
//
// Fields (uCharacterBase createProperty page "Life & Energy", work\structure\class_fields.csv):
//   mLifeMax +0x18D4 (f32); mLife is an accessor: getter 0x009B6F80 / setter 0x009B6FA0 (__thiscall, float, RET 4).
//     The value at +0x18D8 is stored XORed with a key at (*(BYTE**)0x01852850) + 0x1F58 (sNetRuleMediator), and the
//     setter then calls the character's vfunc +0x230(life), so we always go through the game's own getter / setter.
//   mEnergyMax +0x18E0, mEnergy +0x18E4 (plain f32): the thermal energy (T-ENG) gauge.
//   (mMutekiTimer +0xD04 = the game's invulnerability timer; plain god doesn't use it: it changes how hits look.)
// MissionDiff 2026-12-02: `god lp1` (door `cheat god lp1`, field cheat.godlp1) = LP1's door god for LP1-vs-ours tours:
//   god as above PLUS mMutekiTimer held >= 30 on your on-foot character every camera update, as LP1's lp1door holds
//   its +0xBF4: hits don't land, so no hit reaction / knock-down / hurt SE that LP1's tour never has either.
// God mode: the setter hook keeps your character's life from going down (a one-hit kill never lands), and the camera
// update tops up the followed unit to mLifeMax. "Your character" for the hook = the unit the camera follows, plus the
// last human you were on foot as, so the pilot is covered inside a Vital Suit too.
//
// Ghost 2026-11-06: notarget (LPC.ini [Dev] NoTarget=0/1, door `cheat notarget on|off`, F11 "No target"): enemies don't
// find, keep or aim at your character (on foot and your Vital Suit). LP2's own target code runs and is answered as if
// you weren't there (map of the routes: notes\engine\ai-and-think.md "Target selection"; hooks in rebuild\hooks.csv):
//   * the per-kind target searches: a result that is you -> "nobody" (null, dist FLT_MAX);
//   * cThink::getTarget: the game's order with your units skipped;
//   * the enemy decision tables' player rows (0x0099E7E0): your row goes in as an empty player slot;
//   * the direct target commands (grudge, nearest player): undone when they pick you;
//   * s111's uAk40 ceiling act: no drop onto you;
//   * targets set before (or by act code): your units cleared from enemies' mpTarget every 10th camera update.
// Off = the game's functions run unchanged (the hooks pass straight through). Not covered: the few classes that write
// mpTarget themselves (listed in the engine note). LP1 uAk10 (lp1_ak10.cpp) is scripted: its attack shells are skipped
// while notarget is on (marked edit there).
#include "lpc.h"
#include "liveunit.h"
#include "cheats.h"
#include "photo.h"
#include <intrin.h>  // Regress1: _ReturnAddress
#include <cstring>  // Ghost 2026-11-06: memcpy (notarget)
#include "../ui/ui_ingame.h"  // Atrium 2026-11-02: StatsLifeChanged
#include "../ui/ui.h"  // Vista 2026-11-02: UiHudLifeChanged (HUD damage numbers)

namespace {

constexpr int kCamModel = 0x200;  // uCtrlCamera::mpModel
constexpr int kLifeMax = 0x18D4, kEnergyMax = 0x18E0, kEnergy = 0x18E4;

using GetLife_t = float(__thiscall*)(BYTE*);
using SetLife_t = void(__fastcall*)(BYTE*, void*, float);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
SetLife_t oSetLife;

volatile bool g_god, g_energy;
volatile bool g_godLp1;   // MissionDiff 2026-12-02: god + invulnerability timer (LP1's tour god)
constexpr int kMutekiTimer = 0xD04;   // uCharacterBase mMutekiTimer (f32)
// LiveUnit 2026-11-30: both LiveUnits. After a stage change a new unit (an enemy) can get your old character's address;
// Mine() then took it for yours (god mode / notarget on it). is() = same address, same area instance, same vtable.
LiveUnit g_cam;    // the unit the camera follows (last update)
LiveUnit g_human;  // the last on-foot character (category byte +0x1F != 2)

bool Mine(BYTE* s) { return s && (g_cam.is(s) || g_human.is(s)); }

volatile bool g_dev;       // dev tools on (cheats usable); the hook may also be installed for the HUD alone
volatile bool g_statsLife; // Atrium 2026-11-02: [UI] NewPause: damage dealt per player (ui_stats.cpp)
volatile bool g_hudLife;   // Vista 2026-11-02: [UI] NewHud + DamageNumbers: tell the HUD about life changes

// Regress1 2026-12-08 (s111-FL03): who sets life 0 on a unit leaving by its group's delete request (uCharacterBase
// mIsDeleteUnitReq +0x1938): the first 6 such calls are logged with their caller.
long g_leaveZero;
void __fastcall hkSetLife(BYTE* s, void* edx, float v) {
    if (v <= 0.f && g_leaveZero < 6) {
        __try {
            if (s[0x1938] && GetLife(s) > 0.f)
                Log("cheats: setLife 0 on a leaving unit %p (type %08X) from %p (n %ld)", s, *(DWORD*)(s + 0x1C), _ReturnAddress(), ++g_leaveZero);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    float before = -1.f;
    if ((g_god && Mine(s)) || g_hudLife || g_statsLife) {
        __try {
            float cur = GetLife(s);
            before = cur;
            if (g_god && Mine(s) && v < cur) v = cur;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oSetLife(s, edx, v);
    if (g_hudLife && before >= 0.f && v < before) UiHudLifeChanged(s, before, v);  // Vista: damage numbers
    if (g_statsLife && before >= 0.f && v < before) StatsLifeChanged(s, before, v);  // Atrium: damage per player
}

void Refill(BYTE* s) {
    if (!s) return;
    if (g_god) {
        float max = *(float*)(s + kLifeMax);
        if (max > 0.f && GetLife(s) < max) oSetLife(s, nullptr, max);
    }
    if (g_godLp1 && s[0x1F] != 2 && *(float*)(s + kMutekiTimer) < 30.f) *(float*)(s + kMutekiTimer) = 30.f;  // not a VS
    if (g_energy) {
        float max = *(float*)(s + kEnergyMax);
        if (max > 0.f && *(float*)(s + kEnergy) < max) *(float*)(s + kEnergy) = max;
    }
}

// ---- notarget (Ghost 2026-11-06)
using FindNear_t = BYTE*(__cdecl*)(BYTE* searcher, float* dist, char mustSee, int mode);
using GetTarget_t = BYTE*(__fastcall*)(BYTE* think, void* edx, DWORD slot);
FindNear_t oFindPlayer, oFindOther, oFindEnemyHm, oFindVs;
GetTarget_t oGetTarget;
volatile bool g_notarget;
volatile LONG g_ntSearch, g_ntTarget;  // filtered search results / getTarget answers since the start

__declspec(thread) bool t_ntBypass;   // Map111 2026-12-02: CheatNoTargetBypass (this thread only)
bool Hidden(BYTE* u) { return g_notarget && !t_ntBypass && u && Mine(u); }
BYTE* Filter(BYTE* r, float* dist) {
    if (!r || !Hidden(r)) return r;
    if (dist) *dist = 3.4028235e+38f;
    InterlockedIncrement(&g_ntSearch);
    return nullptr;
}
BYTE* __cdecl hkFindPlayer(BYTE* s, float* d, char see, int mode) { return Filter(oFindPlayer(s, d, see, mode), d); }
BYTE* __cdecl hkFindOther(BYTE* s, float* d, char see, int mode) { return Filter(oFindOther(s, d, see, mode), d); }
BYTE* __cdecl hkFindEnemyHm(BYTE* s, float* d, char see, int mode) { return Filter(oFindEnemyHm(s, d, see, mode), d); }
BYTE* __cdecl hkFindVs(BYTE* s, float* d, char see, int mode) { return Filter(oFindVs(s, d, see, mode), d); }

bool Live(BYTE* u) { DWORD k = *(DWORD*)(u + 4) & 7; return k == 1 || k == 2; }  // cUnit mFlags state, as 0x00905560
BYTE* __fastcall hkGetTarget(BYTE* think, void* edx, DWORD slot) {
    if (!g_notarget) return oGetTarget(think, edx, slot);
    bool skipped = false;
    BYTE* r = nullptr;
    __try {
        BYTE* u = *(BYTE**)(think + 0xB0);
        if (u && Live(u)) { if (!Mine(u)) return u; skipped = true; }
        u = *(BYTE**)(think + 0x104);
        if (u && Live(u)) { if (!Mine(u)) return u; skipped = true; }
        if (slot < 7) {
            WORD id = *(WORD*)(think + 0xD4 + slot * 2);
            if (id != 0xFFFF && (id & 0x7FFF) < 0x200) {
                BYTE* gm = *(BYTE**)0x018520C0;  // g_sGameManager; CtrlPtr[512] at +0x6814
                BYTE* ctrl = gm ? *(BYTE**)(gm + 0x6814 + (id & 0x7FFF) * 4) : nullptr;
                if (ctrl) { r = *(BYTE**)(ctrl + 0x40); if (Mine(r)) { r = nullptr; skipped = true; } }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return oGetTarget(think, edx, slot); }
    if (skipped) InterlockedIncrement(&g_ntTarget);
    return r;
}

// Enemy decision tables (cThinkEnemy::vfunc_143 / 144, cThinkEmAk67 / AkC6 / VsD0 / VsD7): one row per player slot
// from sGameManager::mpPlayer, 0x0099E7E0 __thiscall(table; unit, slot, ctrlId, dist, hdist, angle, dy, f, 0, 0, 0,
// u8 present), RET 0x30 (row unit at table +0x90 + slot * 0x30, present +0x8C). The table's "target this row" callback
// 0x0098C270 then writes mpTarget = the row's unit (uAk0B and the other Akrid on these tables; seen in s104). Your row
// goes in as the game's empty player slot (unit 0, present 0).
using Row_t = DWORD(__fastcall*)(BYTE* tbl, void* edx, BYTE* unit, DWORD slot, DWORD a3, DWORD a4, DWORD a5, DWORD a6,
                                 DWORD a7, DWORD a8, DWORD a9, DWORD a10, DWORD a11, DWORD present);
Row_t oRow;
DWORD __fastcall hkRow(BYTE* tbl, void* edx, BYTE* unit, DWORD slot, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7,
                       DWORD a8, DWORD a9, DWORD a10, DWORD a11, DWORD present) {
    if (Hidden(unit)) { unit = nullptr; present &= ~0xFFu; InterlockedIncrement(&g_ntSearch); }
    return oRow(tbl, edx, unit, slot, a3, a4, a5, a6, a7, a8, a9, a10, a11, present);
}

// cThink::vfunc_31 0x00916290's direct target writers, each __thiscall(think; unit, x), RET 8: 0x0090FDB0 (the worst
// grudge, 0x00909C40), 0x0090FFB0 (grudge rank x of mDmgGrudge), 0x009100E0 (nearest player with +0xCC0 bit 0x2000).
// They set uCharacterBase::mpTarget +0x1194, the target position +0x1480 / aim +0x1500 and think +0xD4 themselves;
// when the new target is you, all of it goes back to what it was before the call (a target that already was you -> 0).
using Writer_t = DWORD(__fastcall*)(BYTE* think, void* edx, BYTE* unit, DWORD x);
Writer_t oGrudge, oGrudgeRank, oNearestPl;
DWORD Guarded(Writer_t o, BYTE* think, void* edx, BYTE* unit, DWORD x) {
    if (!g_notarget || !unit || !think) return o(think, edx, unit, x);
    BYTE pos[16], aim[16];
    BYTE* was;
    WORD slot0;
    __try {
        was = *(BYTE**)(unit + 0x1194);
        memcpy(pos, unit + 0x1480, 16);
        memcpy(aim, unit + 0x1500, 16);
        slot0 = *(WORD*)(think + 0xD4);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return o(think, edx, unit, x); }
    DWORD r = o(think, edx, unit, x);
    __try {
        if (Mine(*(BYTE**)(unit + 0x1194))) {
            *(BYTE**)(unit + 0x1194) = Mine(was) ? nullptr : was;
            memcpy(unit + 0x1480, pos, 16);
            memcpy(unit + 0x1500, aim, 16);
            *(WORD*)(think + 0xD4) = slot0;
            InterlockedIncrement(&g_ntTarget);
            r &= ~0xFFu;  // 0x009100E0: "nobody found"
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return r;
}
DWORD __fastcall hkGrudge(BYTE* t, void* e, BYTE* u, DWORD x) { return Guarded(oGrudge, t, e, u, x); }
DWORD __fastcall hkGrudgeRank(BYTE* t, void* e, BYTE* u, DWORD x) { return Guarded(oGrudgeRank, t, e, u, x); }
DWORD __fastcall hkNearestPl(BYTE* t, void* e, BYTE* u, DWORD x) { return Guarded(oNearestPl, t, e, u, x); }

// uAk40::actCeiling 0x00A718E0 (__thiscall(self), act (2, '@'); LP1 s111's boss): step 2 crawls on the ceiling and, when
// unit +0xEB8 bit 0 is set (a hit, or lp1_boss.cpp's drop assist), step 3 takes the LOCAL player's unit
// (0x00F87DF0 + playerControlledUnit) as mpTarget and drops onto it. With notarget on, step 2 runs with that bit
// cleared: the boss keeps crawling (and its rock rain keeps falling at random points), it never drops onto you.
// Map111 2026-12-02: except its ONE drop after the wake (LP1 drops it under notarget too: CheatNoTargetBypass).
using Act_t = void(__fastcall*)(BYTE* self, void* edx);
Act_t oAk40Ceiling;
void __fastcall hkAk40Ceiling(BYTE* self, void* edx) {
    BYTE had = 0;
    bool held = false;
    if (g_notarget && !t_ntBypass) {   // Map111 2026-12-02: lp1_boss.cpp's one LP1 drop under notarget passes
        __try {
            if (self[0x1B] == 2 && (self[0xEB8] & 1)) { had = 1; held = true; self[0xEB8] &= (BYTE)~1; }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    oAk40Ceiling(self, edx);
    if (held) {
        __try { if (had) self[0xEB8] |= 1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        InterlockedIncrement(&g_ntTarget);
    }
}

// Targets an enemy already had when notarget went on (or that act code set itself, e.g. uAk40's drop) stay in
// mpTarget until its brain picks a new one, and some never do. So while notarget is on, every 10th camera update clears
// your units out of mpTarget[0..7] (+0x1194) of every character (category +0x1F 1..8) of another team (+0xCE2), as the
// game itself does when a target is lost (applyTargetToUnit writes 0). sPlanetUnit 0x018D0CD0: move lines at +0x20,
// 0x18 each, first unit +0xC, next +0xC (spawn.cpp / shotcam.cpp).
volatile LONG g_ntScrubbed;
void NoTargetScrub() {
    static int tick;
    if (!g_notarget || ++tick % 10) return;
    BYTE* me = g_cam.getQuick();
    if (!me) return;
    __try {
        BYTE team = me[0xCE2];
        BYTE* su = *(BYTE**)0x018D0CD0;
        if (!su) return;
        for (int line = 0; line < 48; line++) {
            BYTE* u = *(BYTE**)(su + 0x20 + line * 0x18 + 0xC);
            for (int n = 0; u && n < 8192; n++, u = *(BYTE**)(u + 0xC)) {
                if ((BYTE)(u[0x1F] - 1) >= 8 || Mine(u) || u[0xCE2] == team) continue;
                BYTE** t = (BYTE**)(u + 0x1194);
                for (int i = 0; i < 8; i++)
                    if (t[i] && Mine(t[i])) { t[i] = nullptr; InterlockedIncrement(&g_ntScrubbed); }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool NoTargetHooks() {
    if (oGetTarget) return true;
    bool ok0 = HookCode((void*)0x00A718E0, (void*)hkAk40Ceiling, (void**)&oAk40Ceiling, "uAk40::actCeiling 0x00A718E0 (notarget: no drop onto you)");
    bool ok = HookCode((void*)0x0099E7E0, (void*)hkRow, (void**)&oRow, "enemy decision table player row 0x0099E7E0 (notarget)");
    ok &= HookCode((void*)0x0090FDB0, (void*)hkGrudge, (void**)&oGrudge, "cThink target = worst grudge 0x0090FDB0 (notarget)");
    ok &= HookCode((void*)0x0090FFB0, (void*)hkGrudgeRank, (void**)&oGrudgeRank, "cThink target = grudge rank 0x0090FFB0 (notarget)");
    ok &= HookCode((void*)0x009100E0, (void*)hkNearestPl, (void**)&oNearestPl, "cThink target = nearest player 0x009100E0 (notarget)");
    ok &= HookCode((void*)0x009AF120, (void*)hkFindPlayer, (void**)&oFindPlayer, "cThink::findNearestPlayer 0x009AF120 (notarget)");
    ok &= HookCode((void*)0x009A8D60, (void*)hkFindOther, (void**)&oFindOther, "cThink::findNearestOtherSide 0x009A8D60 (notarget)");
    ok &= HookCode((void*)0x009B3BF0, (void*)hkFindEnemyHm, (void**)&oFindEnemyHm, "findNearestEnemyHuman 0x009B3BF0 (notarget)");
    ok &= HookCode((void*)0x009B31B0, (void*)hkFindVs, (void**)&oFindVs, "findNearestVs 0x009B31B0 (notarget)");
    ok &= HookCode((void*)0x00905560, (void*)hkGetTarget, (void**)&oGetTarget, "cThink::getTarget 0x00905560 (notarget)");
    ok &= ok0;
    return ok;
}

bool Flag(const wchar_t* key) {
    return GetPrivateProfileIntW(L"Dev", key, 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
}

}  // namespace

void CheatsInstall() {
    // Vista 2026-11-02: the same setter hook also feeds the HUD's damage numbers ([UI] NewHud=1 DamageNumbers=1)
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    // HudScale2 2026-12-24: not tied to NewHud any more (HUD STYLE switches live; HudLifeChanged asks the HUD itself)
    g_hudLife = GetPrivateProfileIntW(L"UI", L"DamageNumbers", 1, ini.c_str()) != 0;
    g_statsLife = GetPrivateProfileIntW(L"UI", L"NewPause", 0, ini.c_str()) != 0;  // Atrium 2026-11-02
    g_dev = DevEnabled();
    if (!g_dev && !g_hudLife && !g_statsLife) return;
    if (g_dev) {
        g_god = Flag(L"God");
        g_energy = Flag(L"InfiniteEnergy");
        g_notarget = Flag(L"NoTarget");  // Ghost 2026-11-06
    }
    HookCode((void*)0x009B6FA0, (void*)hkSetLife, (void**)&oSetLife, "uCharacterBase set mLife 0x009B6FA0 (god mode, HUD damage numbers)");
    if (g_dev && !NoTargetHooks()) Log("ERROR: cheats: notarget hooks incomplete (notarget may only partly work)");  // Ghost 2026-11-06
    Log("cheats: god %d, infinite T-ENG %d, notarget %d, HUD damage numbers %d", g_god, g_energy, g_notarget, g_hudLife);
}

void CheatsFrame(void* ctrlCamera) {  // camera update (rebuild.cpp), main thread
    if (!oSetLife || !ctrlCamera || !g_dev) return;
    PhotoGameFrame();  // photo mode switches that must run on the game thread
    __try {
        BYTE* m = *(BYTE**)((BYTE*)ctrlCamera + kCamModel);
        // g_human is only compared in the setter hook, never written through: it may be gone after leaving a VS
        if (!g_cam.is(m)) { g_cam.set(m); if (!m) g_human.clear(); else if (m[0x1F] != 2) g_human.set(m); }
        if (g_god || g_energy) Refill(m);
        if (g_godLp1) {   // also the pilot while you ride a VS (the camera follows the VS then)
            BYTE* h = g_human.get();
            if (h && h != m && *(float*)(h + kMutekiTimer) < 30.f) *(float*)(h + kMutekiTimer) = 30.f;
        }
        NoTargetScrub();  // Ghost 2026-11-06
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_cam.clear(); g_human.clear(); }
}

bool CheatSet(const char* name, bool on) {
    if (!oSetLife || !g_dev) return false;  // dev tools off
    if (!_stricmp(name, "god")) { g_god = on; if (!on) g_godLp1 = false; }
    else if (!_stricmp(name, "godlp1")) { g_godLp1 = on; if (on) g_god = true; }   // MissionDiff 2026-12-02
    else if (!_stricmp(name, "energy") || !_stricmp(name, "infinite-energy")) g_energy = on;
    else if (!_stricmp(name, "notarget")) {  // Ghost 2026-11-06
        if (!oGetTarget) return false;
        g_notarget = on;
        Log("cheats: notarget %s (filtered so far: %ld search results, %ld target answers, %ld stale targets cleared)",
            on ? "on" : "off", g_ntSearch, g_ntTarget, g_ntScrubbed);
        return true;
    }
    else return false;
    Log("cheats: %s %s", name, on ? "on" : "off");
    return true;
}

void CheatNoTargetBypass(bool on) { t_ntBypass = on; }

bool CheatGet(const char* name) {
    if (!_stricmp(name, "god")) return g_god;
    if (!_stricmp(name, "godlp1")) return g_godLp1;   // MissionDiff 2026-12-02
    if (!_stricmp(name, "energy") || !_stricmp(name, "infinite-energy")) return g_energy;
    if (!_stricmp(name, "notarget")) return g_notarget;  // Ghost 2026-11-06
    return false;
}

// Ghost 2026-11-06: how often notarget hid you (search results answered "nothing", getTarget answers that skipped you)
long CheatNoTargetHits(int which) {
    return which == 0 ? g_ntSearch : which == 1 ? g_ntTarget : which == 3 ? g_ntScrubbed : g_ntSearch + g_ntTarget + g_ntScrubbed;
}

bool CheatsAvailable() { return oSetLife != nullptr && g_dev; }
