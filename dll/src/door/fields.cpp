// Dev door: named fields (read / write with type and range checks), raw memory reads, LPC.ini values, composite reads
// (scene, player, camera, fps, party, status) and the per-frame sanity check the rollback watch uses.
// Offsets come from our structs (game\types.h, feel\feel.h) and the notes they cite; add new ones to kFields.
namespace ui { bool ThemeDoorGet(const char* name, double* v); bool ThemeDoorSet(const char* name, double v); }  // MenuTheme2 2026-12-03 (ui_theme.cpp: ui.theme*)
namespace ui { void HudReloadSettings(); }  // HudScale2 2026-12-24: [UI] Hud* keys written through the door apply live
#include "../lp1/lp1_teng.h"  // Thermal 2026-11-24: teng.* fields (TengDoorGet)
#include "door_internal.h"
#include "../lp2_locks.h"  // Hang 2026-11-25: locks.* fields
#include "../feel/feel.h"
#include "../game/types.h"
#include "../rebuild/rebuild.h"
#include "../dev/warp.h"
#include "../dev/cheats.h"
#include "../dev/shotcam.h"  // Lens 2026-11-02
#include "../ui/ui_ingame.h"  // Atrium 2026-11-02
#include "../ui/ui_custom.h"  // Tailor 2026-11-02: loadout screen fields (custom.*)
#include "../ui/ui_keys.h"    // Keys 2026-11-02: settings pages / keybinds fields (keys.*)
#include "../dev/bgcopy.h"   // Gate 2026-11-06: background copies (input.*)
#include "../lp1/lp1_difficulty.h"  // Diff1 2026-12-09: lp1.diff* fields
#include "../lp1/lp1_attackwin.h"  // AttackWin 2026-12-23: lp1.attack* fields
#include "../lp1/lp1_enemylife.h"  // EnemyLife 2026-12-23: lp1.enemyLife* fields
#include "../lp1/lp1_demo.h"        // Diff3 2026-12-22: lp1.demoSkip* (cut-scene skip keys, test input)
#include "../lp1/lp1_s223_extra.h"   // Turbo3 2026-12-24: fps.lp1Shakes
#include "../lp1/lp1_hints.h"  // Hint 2026-11-24: lp1.hint*
#include "../ui/ui.h"          // Hint 2026-11-24: ui.capturing
#include "../ui/ui_intermission.h"  // Flow 2026-11-24: LP1's InterMission screen (ui.intermission*)
#include "../lp1/lp1_flow.h"         // Flow 2026-11-24: LP1 AI partners rule (lp1.partners*)
#include "../lp1/lp1_squaddrop.h"    // Drops 2026-11-26: squad weapon drops rule (lp1.squaddrops*)
#include "../teng_supplier.h"         // Supplier 2026-11-26: T-ENG SUPPLIER rule (teng.supplier*)
#include "../mods.h"                  // Mods1 2026-12-23: gameplay modifiers (mods.*)
#include "../lp1/lp1_pickups.h"     // Pickup 2026-11-26: LP1 pickup rules (lp1.pickup*)
#include "../lp1/lp1_loadout.h"     // Loadout1 2026-12-08: LP1 start loadout (lp1.loadout*)
#include "../lp1/lp1_wp03.h"        // Wp03 2026-12-02: LP1's energy gun (lp1.wp03*)
#include "../lp1/lp1_bandero.h"     // Bandero 2026-12-10: Bandero's pistol (lp1.bandero*)
#include "../lp1/lp1_basemaps.h"
#include "../lp1/lp1_pickuplook.h"
namespace ui { bool HudAmmoDoorGet(const char* name, double* v); }   // AmmoHud 2026-11-28 (ui_hud.cpp: hud.hand*)
bool Lp1SoundLoopDoorGet(const char* name, double* v);   // Loop 2026-11-29 (lp1\lp1_soundloop.cpp: soundloop.*)
bool D3dHooksDoorGet(const char* name, double* v);   // Lumen16 2026-12-03 (d3d11hooks.cpp: d3d.*)
bool Hdr16DoorGet(const char* name, double* v);      // Lumen16 2026-12-03 (hdr16.cpp: hdr16.*)
bool Lp1Lm7DoorGet(const char* name, double* v);     // Look7 2026-12-22 (lp1_lm7.cpp: lm7.*)
bool Lp1Lm7DoorSet(double v);
bool GetLm7_on(double* v) { return Lp1Lm7DoorGet("on", v); }
bool SetLm7_on(double v) { return Lp1Lm7DoorSet(v); }
bool GetLm7_hits(double* v) { return Lp1Lm7DoorGet("hits", v); }
bool GetLm7_lines(double* v) { return Lp1Lm7DoorGet("lines", v); }
bool GetLm7_failed(double* v) { return Lp1Lm7DoorGet("failed", v); }
bool Lp1SeaDoorGet(const char* name, double* v);     // Look7 2026-12-22 (lp1_sea.cpp: sea.*)
bool Lp1SeaDoorSet(double v);
bool GetSea_on(double* v) { return Lp1SeaDoorGet("on", v); }
bool SetSea_on(double v) { return Lp1SeaDoorSet(v); }
bool GetSea_draws(double* v) { return Lp1SeaDoorGet("draws", v); }
bool GetSea_gpuMs(double* v) { return Lp1SeaDoorGet("gpuMs", v); }
bool Lp1SoundLoopDoorSet(const char* name, double v);
bool MsgLoopDoorGet(const char* name, double* v);   // Crash4 2026-12-03: src\msgloop.cpp
#include <cmath>
#include <cstddef>

long EngagedGuardCount();   // Squad7 2026-12-24: engagedguard.cpp (engaged.guarded)
namespace door {

// Probe 2026-11-06: reads / writes by struct field path (src/door/probe.cpp, LPC.types)
bool ProbeIsPath(const std::string& name);                                              // Probe 2026-11-06
bool ProbePathValue(const std::string& name, Json& out, std::string* why);              // Probe 2026-11-06
bool ProbeWriteJob(const std::string& name, const std::string& value, bool unsafe, Job& job, std::string* why);  // Probe

namespace {

enum class T { F32, I32, U32, U8, B8, Vec3, Fn };

// base pointers; null = not available right now (e.g. not in gameplay)
uint8_t* Base(const char* b) {
    __try {
        if (!strcmp(b, "ctrlcam")) return (uint8_t*)CtrlCamera();
        if (!strcmp(b, "ucam")) { auto c = (uint8_t*)CtrlCamera(); return c ? *(uint8_t**)(c + 0x50) : nullptr; }
        if (!strcmp(b, "player")) return (uint8_t*)PlayerUnit();
        if (!strcmp(b, "main")) return *(uint8_t**)0x018D08AC;     // g_sMain (sPlanetMain)
        if (!strcmp(b, "pad")) return *(uint8_t**)0x018DE7F4;      // g_sPlanetPad
        if (!strcmp(b, "gm")) return *(uint8_t**)0x018520C0;       // g_sGameManager
        if (!strcmp(b, "area")) return *(uint8_t**)0x018D0CD4;     // g_sPlanetArea
        if (!strcmp(b, "camera")) return *(uint8_t**)0x018D0CDC;   // g_sCamera
        if (!strcmp(b, "unit")) return *(uint8_t**)0x018D0CD0;     // g_sPlanetUnit
        if (!strcmp(b, "mouse")) return *(uint8_t**)0x018DE828;    // g_sPlanetMouse
        if (!strcmp(b, "cfg")) return (uint8_t*)&g_cfg;
        if (!strcmp(b, "feel")) return (uint8_t*)&feel::g_set;
        if (!strcmp(b, "shot")) return (uint8_t*)&g_shotCam;  // Lens 2026-11-02
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

struct Field {
    const char* name;
    const char* base;
    int offset;
    T type;
    double lo, hi;      // write range
    bool writable;
    const char* area;   // claim area
    const char* what;
    bool (*get)(double*);       // T::Fn
    bool (*set)(double);
};

bool GetFly(double* v) { *v = DevFly() ? 1 : 0; return true; }
bool SetFly(double v) { DevSetFly(v != 0); return true; }
// cheats (dev\cheats.cpp, lead 2026-11-02): false when the dev tools are off
bool GetGod(double* v) { *v = CheatGet("god") ? 1 : 0; return CheatsAvailable(); }
bool SetGod(double v) { return CheatSet("god", v != 0); }
bool GetGodLp1(double* v) { *v = CheatGet("godlp1") ? 1 : 0; return CheatsAvailable(); }   // MissionDiff 2026-12-02
bool SetGodLp1(double v) { return CheatSet("godlp1", v != 0); }
bool GetEnergy(double* v) { *v = CheatGet("energy") ? 1 : 0; return CheatsAvailable(); }
bool SetEnergy(double v) { return CheatSet("energy", v != 0); }
// Ghost 2026-11-06: notarget (enemies don't find / keep / aim at you) + how often it hid you
bool GetNoTarget(double* v) { *v = CheatGet("notarget") ? 1 : 0; return CheatsAvailable(); }
bool SetNoTarget(double v) { return CheatSet("notarget", v != 0); }
bool GetNoTargetHits(double* v) { *v = (double)CheatNoTargetHits(2); return CheatsAvailable(); }
// weather draw (dev\shotcam.cpp, Lens 2026-11-02): 1 = drawn (game default), 0 = the blizzard / snowfall is not drawn
bool GetWeather(double* v) { *v = ShotClassHidden("uPlanetEffectVFRWeather") ? 0 : 1; return true; }
bool SetWeather(double v) { std::string why; return ShotHideClass("uPlanetEffectVFRWeather", v == 0, &why); }
// in-game pause menu (ui\ui_ingame.cpp, Atrium 2026-11-02); writes need [UI] NewPause=1 and gameplay
bool GetUiPause(double* v) { return IngameDoorGet("pause", v); }
bool SetUiPause(double v) { return IngameDoorSet("pause", v); }
bool GetUiTab(double* v) { return IngameDoorGet("tab", v); }
bool SetUiTab(double v) { return IngameDoorSet("tab", v); }
bool GetUiAction(double* v) { return IngameDoorGet("action", v); }
bool SetUiAction(double v) { return IngameDoorSet("action", v); }
bool GetUiPaused(double* v) { return IngameDoorGet("paused", v); }
bool GetUiKills(double* v) { return IngameDoorGet("kills", v); }
bool GetUiDeaths(double* v) { return IngameDoorGet("deaths", v); }
bool GetUiPartnerKills(double* v) { return IngameDoorGet("partnerKills", v); }
bool GetAreaExitSafe(double* v) { return AreaExitDoorGet("safe", v); }   // Cine14 2026-12-23: areaexit.cpp
bool GetAreaExits(double* v) { return AreaExitDoorGet("exits", v); }
bool GetAreaExitStale(double* v) { return AreaExitDoorGet("stale", v); }
bool GetAreaExitReused(double* v) { return AreaExitDoorGet("reused", v); }
bool GetAreaExitPoison(double* v) { return AreaExitDoorGet("poison", v); }
bool GetAreaExitPoisoned(double* v) { return AreaExitDoorGet("poisoned", v); }
bool GetEngagedGuarded(double* v) { *v = (double)EngagedGuardCount(); return true; }
bool GetUiHint(double* v) { return IngameDoorGet("hint", v); }
bool SetUiHint(double v) { return IngameDoorSet("hint", v); }
bool GetUiFailed(double* v) { return IngameDoorGet("failed", v); }
// Continue 2026-11-25: LP1's MISSION FAILED screen (ui_lp1continue.cpp)
bool GetUiLp1Cont(double* v) { return IngameDoorGet("lp1continue", v); }
bool SetUiLp1Cont(double v) { return IngameDoorSet("lp1continue", v); }
bool GetUiLp1ContSel(double* v) { return IngameDoorGet("lp1continuesel", v); }
bool GetUiLp1ContScreen(double* v) { return IngameDoorGet("lp1continuescreen", v); }
bool GetUiLp1ContControl(double* v) { return IngameDoorGet("lp1continuecontrol", v); }
bool GetUiLp1ContTotal(double* v) { return IngameDoorGet("lp1continuetotal", v); }
bool SetUiFailTest(double v) { return IngameDoorSet("failtest", v); }
bool SetUiFailSel(double v) { return IngameDoorSet("failsel", v); }
bool GetUiObjective(double* v) { return IngameDoorGet("objective", v); }   // Brief 2026-11-07
bool SetUiObjective(double v) { return IngameDoorSet("objective", v); }
bool GetUiObjectiveSince(double* v) { return IngameDoorGet("objectiveSince", v); }
bool GetUiBriefing(double* v) { return IngameDoorGet("briefing", v); }   // Brief 2026-11-08
bool GetUiTabMap(double* v) { *v = TabVisible() ? 1 : 0; return true; }
bool SetUiTabMap(double v) { return TabDoorSet(v); }
bool GetUiAlert(double* v) { *v = IngameAlertVisible() ? 1 : 0; return true; }
bool SetUiAlert(double v) { return IngameAlertDoor("alert", v); }
bool SetUiAlertTest(double v) { return IngameAlertDoor("alerttest", v); }
bool SetUiAlertDump(double v) { return IngameAlertDoor("alertdump", v); }
bool SetUiPostTest(double v) { return TabPostTest(v); }
// Nameplates 2026-11-28: partner nameplates (ui\ui_hud.cpp UiHudPlates)
bool GetHudPlates(double* v) { *v = UiHudPlates(0); return true; }
bool GetHudPlatesBehind(double* v) { *v = UiHudPlates(1); return true; }
bool GetHudLp2TagsSkipped(double* v) { *v = UiHudPlates(2); return true; }
bool GetHudLp2TagsShown(double* v) { *v = UiHudPlates(3); return true; }
bool GetHudTeamRuleOff(double* v) { *v = UiHudPlates(4); return true; }
bool GetHudPlatesMode(double* v) { *v = UiHudPlates(5); return true; }
bool GetHudRayTest(double* v) { *v = UiHudPlates(6); return true; }
bool GetHudLp1Boss(double* v) { *v = UiHudPlates(7); return true; }   // HudFeel 2026-12-02
bool GetHudLp2BossSkipped(double* v) { *v = UiHudPlates(8); return true; }
bool GetHudLp1Msg2(double* v) { *v = UiHudPlates(9); return true; }   // HudFeel 2026-12-02
bool GetHudHandPlasma(double* v) { *v = UiHudPlates(10); return true; }   // EnemyGuns 2026-12-24
bool GetHudBossBars(double* v) { *v = UiHudPlates(11); return true; }   // HudScale2 2026-12-24
bool GetHudStaleGauges(double* v) { *v = UiHudPlates(12); return true; }
bool GetHudLp1Look(double* v) { *v = UiHudPlates(13); return true; }    // HudScale2 2026-12-24
bool GetHudLp1Ready(double* v) { *v = UiHudPlates(14); return true; }   // HudScale2 2026-12-24
bool GetHudPostArrow(double* v) { *v = UiPostArrow(0); return true; }   // PostArrow 2026-12-23
bool GetHudPostArrowLast(double* v) { *v = UiPostArrow(1); return true; }
bool GetHudPostArrowNext(double* v) { *v = UiPostArrow(2); return true; }
bool GetHudPostArrowDist(double* v) { *v = UiPostArrow(3); return true; }
bool GetHudPostArrowData(double* v) { *v = UiPostArrow(4); return true; }
bool SetHudRayTest(double v) { if (v) UiHudRayTest(); return true; }
bool GetUiPostCard(double* v) { *v = TabCardVisible() ? 1 : 0; return true; }
bool SetUiPostCard(double v) { return TabCardTest(v); }
bool GetUiReport(double* v) { *v = ReportVisible() ? 1 : 0; return true; }
bool SetUiReport(double v) { return ReportDoor("open", v); }
bool SetUiReportAction(double v) { return ReportDoor("action", v); }
bool SetUiResults(double v) { return ReportDoor("results", v); }
bool GetUiRank(double* v) { return ReportDoorGet("rank", v); }           // Results 2026-11-06
bool GetUiChapterRank(double* v) { return ReportDoorGet("chapterrank", v); }  // Results 2026-11-06
bool GetUiLp1Rank(double* v) { return ReportDoorGet("lp1rank", v); }      // Results 2026-11-08
bool GetUiMarks(double* v) { return ReportDoorGet("marks", v); }          // Results 2026-11-08
bool GetUiMarksNow(double* v) { return ReportDoorGet("marksnow", v); }    // Results 2026-11-08
bool GetUiResultsState(double* v) { return ReportDoorGet("state", v); }  // Results 2026-11-06
bool SetUiClear(double v) { return ReportDoor("clear", v); }             // Results 2026-11-06
bool GetUiLp2Screens(double* v) { return ReportDoorGet("lp2screens", v); }  // Results 2026-11-06
// Flow 2026-11-24: LP1's InterMission screen and the LP1 AI partners host rule
bool GetUiIm(double* v) { return ui::IntermissionDoorGet("up", v); }
bool SetUiIm(double v) { return ui::IntermissionDoorSet("up", v); }
bool GetUiImTyped(double* v) { return ui::IntermissionDoorGet("typed", v); }
bool SetUiImShowAll(double v) { (void)v; return ui::IntermissionDoorSet("showall", 1); }
bool GetUiImSince(double* v) { return ui::IntermissionDoorGet("since", v); }
bool GetUiImLast(double* v) { return ui::IntermissionDoorGet("last", v); }
bool SetUiImStart(double v) { (void)v; return ui::IntermissionDoorSet("start", 1); }
bool GetLp1Partners(double* v) { *v = Lp1PartnersRule() ? 1 : 0; return true; }
bool SetLp1Partners(double v) { ui::IniWrite(L"Rules", L"Lp1Partners", v != 0 ? "On" : "Off"); return true; }
bool GetLp1PartnersMade(double* v) { *v = Lp1PartnersMade(); return true; }
bool GetLp1SquadDrops(double* v) { *v = Lp1SquadDropsRule() ? 1 : 0; return true; }
bool SetLp1SquadDrops(double v) { ui::IniWrite(L"Rules", L"SquadDrops", v != 0 ? "On" : "LP1"); return true; }
bool GetLp1SquadDropped(double* v) { return Lp1SquadDropsDoorGet("dropped", v); }
bool SetTengSupplier(double v) { ui::IniWrite(L"Rules", L"TEngSupplier", v != 0 ? "On" : "Off"); return true; }   // Supplier 2026-11-26
#define SUPPLIERF(n) bool GetSup_##n(double* v) { return TengSupplierDoorGet("teng." #n, v); }
SUPPLIERF(supplier) SUPPLIERF(supplierSlot) SUPPLIERF(supplierBlocked) SUPPLIERF(supplierRemoved) SUPPLIERF(supplierGiven)
SUPPLIERF(supplierRetired) SUPPLIERF(supplierPending)
bool GetLp1PickupMg(double* v) { return Lp1PickupsDoorGet("mgRounds", v); }
#define LOADOUTF(n) bool GetLp1Loadout_##n(double* v) { return Lp1LoadoutDoorGet(#n, v); }   // Loadout1 2026-12-08
LOADOUTF(rule) LOADOUTF(applied) LOADOUTF(applies) LOADOUTF(pending)
LOADOUTF(keep) LOADOUTF(kept) LOADOUTF(carry)   // Roar6 2026-12-23: KEEP WEAPONS
LOADOUTF(respawns)   // Roar7 2026-12-23
LOADOUTF(throws)     // Nades 2026-12-23
bool SetLp1LoadoutRule(double v) { ui::IniWrite(L"Rules", L"Loadout", v != 0 ? "Game" : "Custom"); return true; }
bool GetLp1PickupOffers(double* v) { return Lp1PickupsDoorGet("offers", v); }
bool GetLp1PickupGrenades(double* v) { return Lp1PickupsDoorGet("grenades", v); }
bool GetLp1BasemapSwaps(double* v) { return Lp1BaseMapsDoorGet("swaps", v); }
bool GetLp1BasemapUnits(double* v) { return Lp1BaseMapsDoorGet("units", v); }
bool GetLp1PickupSolid(double* v) { return Lp1PickupLookDoorGet("solid", v); }
bool GetLp1PickupHud(double* v) { return Lp1PickupsDoorGet("hudPatched", v); }   // AmmoHud 2026-11-28
bool GetLp1Wp03On(double* v) { return Lp1Wp03DoorGet("on", v); }
bool GetLp1Wp03Patched(double* v) { return Lp1Wp03DoorGet("patched", v); }
bool GetLp1Wp03Tables(double* v) { return Lp1Wp03DoorGet("tables", v); }
bool GetLp1Wp03Locks(double* v) { return Lp1Wp03DoorGet("locks", v); }
bool GetLp1Wp03Fires(double* v) { return Lp1Wp03DoorGet("fires", v); }
bool GetLp1Wp03Dry(double* v) { return Lp1Wp03DoorGet("dry", v); }
bool GetLp1Wp03Costs(double* v) { return Lp1Wp03DoorGet("costs", v); }
bool GetLp1Wp03LastCost(double* v) { return Lp1Wp03DoorGet("lastCost", v); }
bool GetLp1Wp03Fx(double* v) { return Lp1Wp03DoorGet("fx", v); }
bool GetLp1Wp03Lp1Gun(double* v) { return Lp1Wp03DoorGet("lp1gun", v); }
bool GetLp1Wp03Pinned(double* v) { return Lp1Wp03DoorGet("pinned", v); }
bool GetLp1Wp03Water(double* v) { return Lp1Wp03DoorGet("water", v); }
bool GetLp1Wp03Se(double* v) { return Lp1Wp03DoorGet("se", v); }
bool GetLp1Wp03Lp2Fx(double* v) { return Lp1Wp03DoorGet("lp2fx", v); }
bool GetBanderoOn(double* v) { return Lp1BanderoDoorGet("on", v); }
bool GetBanderoAdopted(double* v) { return Lp1BanderoDoorGet("adopted", v); }
bool GetBanderoFires(double* v) { return Lp1BanderoDoorGet("fires", v); }
bool GetBanderoSpent(double* v) { return Lp1BanderoDoorGet("spent", v); }
bool GetBanderoCarry(double* v) { return Lp1BanderoDoorGet("carry", v); }
bool GetBanderoFlash(double* v) { return Lp1BanderoDoorGet("flash", v); }
bool GetBanderoShells(double* v) { return Lp1BanderoDoorGet("shells", v); }
bool GetBanderoSe(double* v) { return Lp1BanderoDoorGet("se", v); }
bool GetBanderoModels(double* v) { return Lp1BanderoDoorGet("models", v); }
bool GetBanderoModel(double* v) { return Lp1BanderoDoorGet("model", v); }
bool GetBanderoBank(double* v) { return Lp1BanderoDoorGet("bank", v); }
bool GetBanderoAllowed(double* v) { return Lp1BanderoDoorGet("allowed", v); }
bool GetBanderoDamage(double* v) { return Lp1BanderoDoorGet("damage", v); }
bool GetBanderoMagazine(double* v) { return Lp1BanderoDoorGet("magazine", v); }
bool GetHudHandColor(double* v) { return ui::HudAmmoDoorGet("handColor", v); }   // AmmoHud 2026-11-28
bool GetHudHandCount(double* v) { return ui::HudAmmoDoorGet("handCount", v); }
bool GetHudLeftCount(double* v) { return ui::HudAmmoDoorGet("leftCount", v); }   // Nades 2026-12-23
bool GetLp1FlowBusy(double* v) { *v = Lp1FlowBusy() ? 1 : 0; return true; }
bool NoSet(double) { return false; }
// Hint 2026-11-24: LP1's hint screens (lp1\lp1_hints.cpp); writes run at the safe point (game thread)
// Diff1 2026-12-09: difficulty now (LP2's value) and LP1's per-level enemy senses (lp1\lp1_difficulty.cpp)
bool GetGameDifficulty(double* v) { int d = WarpDifficultyNow(); *v = d; return d >= 0; }
bool SetGameDifficulty(double v) { return WarpApplyDifficulty((int)v); }
// AttackWin 2026-12-23: LP1 attack tickets (lp1_attackwin.cpp)
bool GetLp1AttackOn(double* v) { *v = Lp1AttackWinOn(); return true; }
bool SetLp1AttackOn(double v) { Lp1AttackWinSetOn(v != 0); return true; }
bool GetLp1AttackAsks(double* v) { *v = (double)Lp1AttackWinCount(0, -1); return true; }
bool GetLp1AttackGranted(double* v) { *v = (double)Lp1AttackWinCount(1, -1); return true; }
bool GetLp1AttackDenied(double* v) { *v = (double)Lp1AttackWinCount(2, -1); return true; }
bool GetLp1AttackClosed(double* v) { *v = (double)Lp1AttackWinCount(3, -1); return true; }
bool GetLp1AttackGranted1(double* v) { *v = (double)Lp1AttackWinCount(1, 1); return true; }
bool GetLp1EnemyLifeOn(double* v) { *v = Lp1EnemyLifeOn(); return true; }
bool SetLp1EnemyLifeOn(double v) { Lp1EnemyLifeSetOn(v != 0); return true; }
bool GetLp1EnemyLifeUnits(double* v) { *v = (double)Lp1EnemyLifeUnits(); return true; }
bool GetLp1DiffLevel(double* v) { return Lp1DifficultyDoorGet("level", v); }
bool GetLp1DiffFactor(double* v) { return Lp1DifficultyDoorGet("factor", v); }
bool GetLp1DiffScaled(double* v) { return Lp1DifficultyDoorGet("scaled", v); }
bool GetFpsSafe(double* v) { return FpsSafeDoorGet("safe", v); }   // Turbo3 2026-12-23: fpssafe.cpp
bool GetFpsFactor(double* v) { return FpsSafeDoorGet("factor", v); }
bool GetFpsSites(double* v) { return FpsSafeDoorGet("sites", v); }
bool GetFpsBoss(double* v) { return FpsSafeDoorGet("bossThink", v); }
bool GetKeepPartners(double* v) { *v = WarpKeepPartners() ? 1 : 0; return true; }   // Turbo3 2026-12-24
bool SetKeepPartners(double v) { WarpKeepPartnersSet(v != 0); return true; }
bool GetLobbyDrops(double* v) { *v = WarpLobbyDrops() ? 1 : 0; return true; }
bool SetLobbyDrops(double v) { WarpLobbyDropsSet(v != 0); return true; }
bool GetLp1Tables(double* v) { *v = Lp1CurrentTable().empty() ? 0 : 1; return true; }
bool GetFpsLp1(double* v) { return FpsSafeDoorGet("lp1Scripts", v); }
bool GetFpsShakes(double* v) { *v = Lp1ShakeTimeOn() ? 1 : 0; return true; }
bool SetFpsShakes(double v) { Lp1ShakeTimeSet(v != 0); return true; }
bool GetLp1DiffForced(double* v) { return Lp1DifficultyDoorGet("forced", v); }
bool GetLp1DiffCalls(double* v) { return Lp1DifficultyDoorGet("calls", v); }
bool GetLp1DiffEnemyCalls(double* v) { return Lp1DifficultyDoorGet("enemyCalls", v); }
bool GetLp1DiffAimCalls(double* v) { return Lp1DifficultyDoorGet("aimCalls", v); }
bool GetLp1DiffAimMiss(double* v) { return Lp1DifficultyDoorGet("aimMiss", v); }
bool GetLp1DemoSkipKeys(double* v) { *v = Lp1DemoSkipKeys(); return true; }
bool SetLp1DemoSkipKeys(double v) { Lp1DemoSetSkipKeys((int)v); return true; }
bool GetLp1DemoSkipTest(double* v) { *v = Lp1DemoSkipTest(); return true; }
bool SetLp1DemoSkipTest(double v) { Lp1DemoSetSkipTest((int)v); return true; }
bool GetLp1DemoShadowSoft(double* v) { *v = Lp1DemoShadowSoft(); return true; }
bool SetLp1DemoShadowSoft(double v) { Lp1DemoSetShadowSoft(v != 0); return true; }
bool GetLp1DemoShadowTwins(double* v) { *v = Lp1DemoShadowTwins(); return true; }
bool GetLp1ShadowClean(double* v) { *v = Lp1ShadowClean(); return true; }
bool SetLp1ShadowClean(double v) { Lp1SetShadowClean((int)v); return true; }
bool GetLp1ShadowCleaned(double* v) { *v = Lp1ShadowCleaned(); return true; }
bool GetLp1DemoSkips(double* v) { *v = Lp1DemoSkipCount(); return true; }
bool GetLp1DiffAimLp1(double* v) { return Lp1DifficultyDoorGet("aimLp1", v); }
bool GetLp1DiffAimTable(double* v) { return Lp1DifficultyDoorGet("aimTable", v); }
bool GetLp1Hint(double* v) { return Lp1HintDoorGet("page", v); }
bool SetLp1Hint(double v) { return Lp1HintDoorSet("page", v); }
bool GetLp1HintState(double* v) { return Lp1HintDoorGet("state", v); }
bool GetLp1HintShown(double* v) { return Lp1HintDoorGet("shown", v); }
bool GetLp1HintUp(double* v) { return Lp1HintDoorGet("upSeconds", v); }
bool GetLp1HintQueued(double* v) { return Lp1HintDoorGet("queued", v); }
bool SetLp1HintClose(double v) { return Lp1HintDoorSet("close", v); }
bool GetLp1HintClose(double* v) { *v = 0; return true; }
bool GetLp1HintCoop(double* v) { return Lp1HintDoorGet("coop", v); }
bool SetLp1HintCoop(double v) { return Lp1HintDoorSet("coop", v); }
bool GetLp1HintCoopCard(double* v) { return Lp1HintDoorGet("coopCard", v); }
bool GetLp1HintHumans(double* v) { return Lp1HintDoorGet("humans", v); }
bool GetUiCapturing(double* v) { *v = UiCapturing() ? 1 : 0; return true; }   // Hint 2026-11-24
// Clock 2026-11-06: door time control (door\clock.cpp), read-only time.* fields for `door.py wait`
extern "C" bool LpcClockField(const char* name, double* v);  // Clock 2026-11-06 (C linkage: this is the anonymous namespace)
#define CLOCKF(n) bool GetTm_##n(double* v) { return LpcClockField(#n, v); }            // Clock 2026-11-06
CLOCKF(paused) CLOCKF(scale) CLOCKF(uncapped) CLOCKF(updates) CLOCKF(stepLeft) CLOCKF(frames) CLOCKF(gameTime)  // Clock
CLOCKF(speed) CLOCKF(gameSeconds) CLOCKF(achieved)  // Turbo 2026-11-29: time speed
#undef CLOCKF                                                                           // Clock 2026-11-06
// partner engage range (party.cpp, Squad 2026-11-02)
bool GetEngage(double* v) { *v = PartyEngageGet(); return true; }
bool SetEngage(double v) { return PartyEngageSet((float)v); }
// loadout & customization screen (ui_custom.cpp, Tailor 2026-11-02)
#define CUSTOMF(n) bool GetCu_##n(double* v) { return CustomDoorGet(#n, v); } bool SetCu_##n(double v) { return CustomDoorSet(#n, v); }
CUSTOMF(open) CUSTOMF(tab) CUSTOMF(row) CUSTOMF(pick) CUSTOMF(colour) CUSTOMF(char) CUSTOMF(look)
CUSTOMF(part0) CUSTOMF(part1) CUSTOMF(part2) CUSTOMF(part3) CUSTOMF(wset0) CUSTOMF(gren0) CUSTOMF(react0)
CUSTOMF(abil0) CUSTOMF(abil1) CUSTOMF(nick) CUSTOMF(nickShow) CUSTOMF(campaign) CUSTOMF(save) CUSTOMF(saveState)
CUSTOMF(storageBusy) CUSTOMF(names) CUSTOMF(dirty) CUSTOMF(entries) CUSTOMF(emote) CUSTOMF(wheel) CUSTOMF(loadout)
CUSTOMF(bandero)   // Bandero 2026-12-10
#undef CUSTOMF
// settings pages / keybinds (ui\ui_keys.cpp, Keys 2026-11-02)
#define KEYSF(n) bool GetKy_##n(double* v) { return ui::KeysDoorGet(#n, v); } bool SetKy_##n(double v) { return ui::KeysDoorSet(#n, v); }
KEYSF(page) KEYSF(idx) KEYSF(row) KEYSF(next) KEYSF(cfg) KEYSF(live) KEYSF(ed) KEYSF(save) KEYSF(reset) KEYSF(dump)
KEYSF(sel) KEYSF(step)   // Expo 2026-11-07
KEYSF(peek)              // HudScale2 2026-12-24
KEYSF(layout) KEYSF(lpick) KEYSF(lmove) KEYSF(lsize) KEYSF(lreset)   // HudScale2 2026-12-24: the HUD layout screen
#undef KEYSF
// our menus' test input and state (ui_menu.cpp, Menus 2026-11-28)
#define MENUF(n) bool GetMn_##n(double* v) { return ui::MenuDoorGet(#n, v); } bool SetMn_##n(double v) { return ui::MenuDoorSet(#n, v); }
MENUF(mx) MENUF(my) MENUF(click) MENUF(rclick) MENUF(wheel) MENUF(nav) MENUF(padNav) MENUF(changes) MENUF(editing) MENUF(hitList) MENUF(hitRow) MENUF(hitShown) MENUF(hitY) MENUF(hitX) MENUF(hitVX) MENUF(hitLX) MENUF(hitRX) MENUF(screen) MENUF(sel) MENUF(edit) MENUF(top) MENUF(value)
MENUF(modCat) MENUF(modCatSel) MENUF(modSel) MENUF(modValue) MENUF(modChanged) MENUF(modResetAsk) MENUF(ruleCount) MENUF(catCount) MENUF(catErrors) MENUF(modReread)
MENUF(modCatChanged0) MENUF(modCatChanged1) MENUF(modCatChanged2) MENUF(modCatChanged3) MENUF(modCatChanged4) MENUF(modCatChanged5) MENUF(modCatChanged6) MENUF(modCatChanged7) MENUF(modCatChanged8)
MENUF(con_group) MENUF(con_map) MENUF(con_mission) MENUF(con_maps) MENUF(con_act) MENUF(con_layouts) MENUF(con_ask)   // Forge9: CONSTRUCT's map screen
#undef MENUF
// menu themes (ui\ui_theme.cpp, MenuTheme2 2026-12-03)
#define THEMEF(n) bool GetTh_##n(double* v) { return ui::ThemeDoorGet(#n, v); } bool SetTh_##n(double v) { return ui::ThemeDoorSet(#n, v); }
THEMEF(theme) THEMEF(themeReload) THEMEF(drawHash) THEMEF(drawVerts) THEMEF(themeGame) THEMEF(sounds) THEMEF(soundLast) THEMEF(soundSource) THEMEF(fontGame) THEMEF(fontGlyphs)
#undef THEMEF
// background copies (dev\bgcopy.cpp, Gate 2026-11-06)
#define BGF(n) bool GetBg_##n(double* v) { return BgCopyDoorGet(#n, v); }
BGF(gated) BGF(front) BGF(backgroundInput) BGF(noActivate) BGF(droppedMouse) BGF(droppedKeys) BGF(droppedPad)
BGF(droppedRumble) BGF(blockedCursor) BGF(blockedFocus) BGF(handBacks) BGF(activations) BGF(clickActivations) BGF(xinputHooked)
BGF(sinks) BGF(armed) BGF(selfTest) BGF(blockedClip) BGF(blockedCursorPos) BGF(blockedHide)
BGF(yieldFps) BGF(chrisRunning)  // Smooth 2026-11-06
BGF(hidden) BGF(raisesBlocked) BGF(hangReports)  // Guard2 2026-11-24
bool SetBg_selfTest(double v) { return BgCopyDoorSet("selfTest", v); }
#undef BGF
// Lumen16 2026-12-03: shared D3D11 device hooks (src\d3d11hooks.cpp) and hdr16's format rewrite (src\hdr16.cpp)
#define D3F(n) bool GetD3_##n(double* v) { return D3dHooksDoorGet(#n, v); }
D3F(hooked) D3F(hookFailed) D3F(tex2dLayers) D3F(srvLayers)
#undef D3F
#define H16F(n) bool GetH16_##n(double* v) { return Hdr16DoorGet(#n, v); }
H16F(on) H16F(textures) H16F(views)
#undef H16F
// Hang 2026-11-25: LP2 locks left held by a fault in a guarded sound / resource call (src\lp2_locks.cpp)
#define LKF(n) bool GetLk_##n(double* v) { return Lp2LockDoorGet(#n, v); }
LKF(healed) LKF(faults) LKF(heldIdle)
#undef LKF
// Loop 2026-11-29: our LP1 SEs that play past their wave's end (src\lp1\lp1_soundloop.cpp; declared at the top)
#define SLF(n) bool GetSl_##n(double* v) { return Lp1SoundLoopDoorGet(#n, v); }
SLF(active) SLF(overruns) SLF(stopped) SLF(held) SLF(worst) SLF(guard) SLF(stress) SLF(stressCalls) SLF(lastReq)   // Crash4: + stress
#undef SLF
bool SetSl_guard(double v) { return Lp1SoundLoopDoorSet("guard", v); }
bool GetSl_reset(double* v) { *v = 0; return true; }
bool SetSl_reset(double v) { return Lp1SoundLoopDoorSet("reset", v); }
bool SetSl_dump(double v) { return Lp1SoundLoopDoorSet("dump", v); }
bool SetSl_stress(double v) { return Lp1SoundLoopDoorSet("stress", v); }   // Crash4 2026-12-03
#define MLF(n) bool GetMl_##n(double* v) { return MsgLoopDoorGet(#n, v); }
MLF(patched) MLF(phantoms) MLF(messages)
#undef MLF
// Mouse 2026-11-07: the cursor owner (mouseclip.cpp)
// Thermal 2026-11-24: THERMAL ENERGY host rule read-outs (src\lp1\lp1_teng.cpp)
#define TENGF(n) bool GetTeng_##n(double* v) { return TengDoorGet("teng." #n, v); }
TENGF(mode) TENGF(fromHost) TENGF(level) TENGF(drained) TENGF(emptyLoss) TENGF(healLife) TENGF(healEnergy) TENGF(heals) TENGF(steps)
TENGF(startSets) TENGF(startWas)   // Flow3 2026-11-25
TENGF(hitLoss) TENGF(hitDrains)   // Diff2 2026-12-10
// Mods1 2026-12-23: gameplay modifiers (src\mods.cpp)
#define MODSF(n) bool GetMods_##n(double* v) { return ModsDoorGet("mods." #n, v); }
MODSF(senses) MODSF(speed) MODSF(damage) MODSF(size) MODSF(weak) MODSF(ammo) MODSF(rate) MODSF(blast)
MODSF(armor) MODSF(gravity) MODSF(steal) MODSF(hitsEnemy) MODSF(hitsArmor) MODSF(hitsWeak) MODSF(lastFactor) MODSF(lastShape)
MODSF(stolen) MODSF(speedUnits) MODSF(speedOwn) MODSF(rateTicks) MODSF(blasts) MODSF(blastWas) MODSF(blastNow) MODSF(gravityCalls) MODSF(sized)
MODSF(respawn) MODSF(respawns) MODSF(respawnWas) MODSF(respawnNow) MODSF(aggro) MODSF(asks) MODSF(asksYes)
MODSF(vsEnergy) MODSF(vsSpends) MODSF(vsSaved) MODSF(hover) MODSF(hoverWas) MODSF(hoverNow) MODSF(aim) MODSF(heal) MODSF(aims) MODSF(aimWas) MODSF(aimNow)
#undef MODSF
#define MCF(n) bool GetMc_##n(double* v) { return MouseClipDoorGet(#n, v); }
MCF(confine) MCF(simulateActive) MCF(simulateLoss) MCF(clipTest) MCF(clipMode) MCF(clipHeld) MCF(clipOurs) MCF(clipBy)
MCF(clipCaller) MCF(clipLastNull) MCF(clipL) MCF(clipT) MCF(clipR) MCF(clipB) MCF(clipNowL) MCF(clipNowT) MCF(clipNowR)
MCF(clipNowB) MCF(simClipL) MCF(simClipT) MCF(simClipR) MCF(simClipB) MCF(ownerClips) MCF(ownerReapplies) MCF(ownerReleases)
MCF(watchReleases) MCF(foreignLeft) MCF(realCalls) MCF(lp2ClipNull) MCF(lp2ClipNullSwallowed) MCF(lp2ClipNullDropped)
MCF(lp2ClipRect) MCF(lp2ClipRectRefused) MCF(simClips) MCF(simReapplies) MCF(simReleases) MCF(showCalls) MCF(showLast)
MCF(showCount) MCF(showCaller) MCF(cursorShowing) MCF(cursorInWindow) MCF(lp2CursorWanted) MCF(lp2ClipWanted) MCF(lp2Active)
MCF(lp2LimitWindow)
#undef MCF
bool SetMc_confine(double v) { return MouseClipDoorSet("confine", v); }
bool SetMc_simulateActive(double v) { return MouseClipDoorSet("simulateActive", v); }
bool SetMc_simulateLoss(double v) { return MouseClipDoorSet("simulateLoss", v); }
bool SetMc_clipTest(double v) { return MouseClipDoorSet("clipTest", v); }
bool GetSpeed(double* v) { *v = DevSpeedLevel(); return true; }
bool SetSpeed(double v) { DevSetSpeedLevel((int)v); return true; }

#define FEEL(f) (int)offsetof(feel::Settings, f)
#define CFG(f) (int)offsetof(Config, f)
const Field kFields[] = {
    // player (the unit the camera follows; cUnit / uCoord)
    {"player.pos", "player", 0x30, T::Vec3, -1e6, 1e6, true, "player", "uCoord::mPos, centimetres (write = teleport)"},
    {"player.typeId", "player", 0x1C, T::U32, 0, 0, false, "player", "explicit type id; top byte = category (01 human, 02 VS, 03 Akrid)"},
    // gameplay camera (uCtrlCamera, game\types.h CtrlCamera; feel\feel.h)
    {"camera.mode", "ctrlcam", 0x234, T::U32, 0, 0, false, "camera", "uCtrlCamera::mMode (1 normal, 2 quick turn, 0x0B gunner seat, ...)"},
    {"camera.defaultFov", "ctrlcam", 0x22C, T::F32, 0, 0, false, "camera", "uCtrlCamera::mDefaultFov (game units)"},
    {"camera.zoomLevel", "ctrlcam", 0xDA4 + 0x08, T::U8, 0, 0, false, "camera", "mZoomCtrl.mZoomLevel"},
    {"camera.zoomNow", "ctrlcam", 0xDA4 + 0x18, T::F32, 0, 0, false, "camera", "mZoomCtrl.mZoomNow (1 = no zoom)"},
    {"camera.fov", "ucam", (int)offsetof(lp2::Camera, fov), T::F32, 0, 0, false, "camera", "uCamera::mFov this frame (the game blends it every frame: write cfg.fov instead)"},
    {"camera.aspect", "ucam", (int)offsetof(lp2::Camera, aspect), T::F32, 0, 0, false, "camera", "uCamera::mAspect"},
    {"camera.near", "ucam", (int)offsetof(lp2::Camera, nearPlane), T::F32, 0, 0, false, "camera", "uCamera::mNearPlane"},
    {"camera.far", "ucam", (int)offsetof(lp2::Camera, farPlane), T::F32, 0, 0, false, "camera", "uCamera::mFarPlane"},
    {"camera.pos", "ucam", (int)offsetof(lp2::Camera, pos), T::Vec3, 0, 0, false, "camera", "uCamera::mCameraPos"},
    {"camera.target", "ucam", (int)offsetof(lp2::Camera, target), T::Vec3, 0, 0, false, "camera", "uCamera::mTargetPos"},
    // time base (sMain; feel\feel.h)
    {"main.fps", "main", 0x38, T::F32, 0, 0, false, "main", "sMain::mFps: the time unit (1.0 delta = one frame at this rate)"},
    {"main.maxFps", "main", 0x3C, T::F32, 0, 0, false, "main", "sMain::mMaxFps: frame limiter (the game rewrites it every frame: a write doesn't stick)"},
    {"main.delta", "main", 0x68, T::F32, 0, 0, false, "main", "sMain::mDeltaTime (x mGlobalSpeed)"},
    {"main.trueDelta", "main", 0x14810, T::F32, 0, 0, false, "main", "sPlanetMain::mTrueDeltaTime"},
    {"fps.lp1Scripts", nullptr, 0, T::Fn, 0, 1, true, "main", "[LP1Test] Lp1ScriptRate: on LP1 stages the scripts' WAITF, the stage events' waits and the boss counter run at LP1's 120 per second at any fps (Turbo3 2026-12-24; this run only)", GetFpsLp1, Lp1ScriptRateDoorSet},
    {"fps.lp1Shakes", nullptr, 0, T::Fn, 0, 1, true, "main", "[LP1Test] Lp1ShakeTime: LP1's camera shakes and rumbles last n / 60 s as in LP1, not LP2's n / 30 s (Turbo3 2026-12-24; this run only)", GetFpsShakes, SetFpsShakes},
    {"fps.safe", nullptr, 0, T::Fn, 0, 1, true, "main", "[General] FpsSafe: the exe's fixed values per call follow the frame time (Turbo3 2026-12-23; this run only)", GetFpsSafe, FpsSafeDoorSet},
    {"fps.factor", nullptr, 0, T::Fn, 0, 0, false, "main", "this frame's time / a 60 fps frame's time (1 while fps.safe is 0)", GetFpsFactor, NoSet},
    {"fps.sites", nullptr, 0, T::Fn, 0, 0, false, "main", "values patched by fpssafe.cpp", GetFpsSites, NoSet},
    {"fps.bossThink", nullptr, 0, T::Fn, 0, 0, false, "main", "address of the last cThinkEmAk15 / Ak40 that ticked (0 = none yet; only valid while that boss lives)", GetFpsBoss, NoSet},
    // Clock 2026-11-06: door time control (change with `time ...`; these are read-only)
    {"time.paused", nullptr, 0, T::Fn, 0, 0, false, "time", "door time pause is on (1)", GetTm_paused, NoSet},
    {"time.scale", nullptr, 0, T::Fn, 0, 0, false, "time", "door time scale (1 = normal)", GetTm_scale, NoSet},
    {"time.uncapped", nullptr, 0, T::Fn, 0, 0, false, "time", "door time uncap: no frame limiter, no vsync (1)", GetTm_uncapped, NoSet},
    {"time.updates", nullptr, 0, T::Fn, 0, 0, false, "time", "game updates that ran (frozen frames don't count)", GetTm_updates, NoSet},
    {"time.stepLeft", nullptr, 0, T::Fn, 0, 0, false, "time", "updates a running `time step` still has to run", GetTm_stepLeft, NoSet},
    {"time.frames", nullptr, 0, T::Fn, 0, 0, false, "time", "sPlanetMain mSystemTimer +0x14800: frames since start (+1 every frame, frozen too)", GetTm_frames, NoSet},
    {"time.gameTime", nullptr, 0, T::Fn, 0, 0, false, "time", "sPlanetMain mSystemTimerVF +0x14804: sum of mTrueDeltaTime (time units, 29.97 per s)", GetTm_gameTime, NoSet},
    {"time.speed", nullptr, 0, T::Fn, 0, 0, false, "time", "door time speed: fixed-step fast test mode (0 = off; Turbo)", GetTm_speed, NoSet},
    {"time.gameSeconds", nullptr, 0, T::Fn, 0, 0, false, "time", "game seconds since the door opened (sum of applied deltas / mFps; event gt; Turbo)", GetTm_gameSeconds, NoSet},
    {"time.achieved", nullptr, 0, T::Fn, 0, 0, false, "time", "game seconds per wall second over the last second (Turbo)", GetTm_achieved, NoSet},
    {"pad.lastInputPc", "pad", 0xB2C, T::U8, 0, 0, false, "input", "sPlanetPad: the last input came from keyboard / mouse"},
    {"game.progress", "gm", 0xF4, T::U32, 0, 0, false, "level", "sGameManager mCampaignProgressNo (furthest chapter index)"},
    // our live settings (LPC.ini values in memory; not saved: write ini:Section.Key to keep them)
    {"cfg.fov", "cfg", CFG(fov), T::F32, 0, 170, true, "camera", "[Camera] FOV in memory (0 = game default); applies next frame"},
    {"feel.rawMouse", "feel", FEEL(rawMouse), T::B8, 0, 1, true, "feel", "[Mouse] RawMouse"},
    {"feel.sensFoot", "feel", FEEL(sensFoot), T::F32, 0.001, 5, true, "feel", "[Mouse] Sensitivity, degrees per count"},
    {"feel.sensAim", "feel", FEEL(sensAim), T::F32, 0.001, 5, true, "feel", "[Mouse] AimSensitivity"},
    {"feel.sensVS", "feel", FEEL(sensVS), T::F32, 0.001, 5, true, "feel", "[Mouse] VSSensitivity"},
    {"feel.aimScaleWithZoom", "feel", FEEL(aimScaleWithZoom), T::B8, 0, 1, true, "feel", "[Mouse] AimScaleWithZoom"},
    {"feel.yScale", "feel", FEEL(yScale), T::F32, 0.1, 10, true, "feel", "[Mouse] VerticalScale"},
    {"feel.invertY", "feel", FEEL(invertY), T::B8, 0, 1, true, "feel", "[Mouse] InvertY"},
    {"feel.lockedReticle", "feel", FEEL(lockedReticle), T::B8, 0, 1, true, "feel", "[Feel] Reticle=Locked (1) / Free (0)"},
    {"feel.blurOff", "feel", FEEL(blurOff), T::B8, 0, 1, true, "feel", "[Feel] MotionBlur=0 (1 = blur off; needs the blur hook from start-up)"},
    {"feel.quickTurnMK", "feel", FEEL(quickTurnMK), T::B8, 0, 1, true, "feel", "[Feel] QuickTurnMouseKeyboard"},
    {"feel.quickTurnPad", "feel", FEEL(quickTurnPad), T::B8, 0, 1, true, "feel", "[Feel] QuickTurnController"},
    {"feel.quickTurnTime", "feel", FEEL(quickTurnTime), T::F32, 0, 5, true, "feel", "[Feel] QuickTurnTime, seconds (0 = game's)"},
    {"feel.vsTurnSound", "feel", FEEL(vsTurnSound), T::B8, 0, 1, true, "feel", "[Feel] VsTurnSound: a Vital Suit's turning sound with the mouse too (vsturnse.cpp)"},
    {"feel.vsTurnSpeed", "feel", FEEL(vsTurnSpeed), T::F32, 0, 0, false, "player", "degrees a second the mouse turns the view (smoothed)"},
    {"feel.vsTurnStarts", "feel", FEEL(vsTurnStarts), T::U32, 0, 0, false, "player", "Vital Suit turning sound: starts so far"},
    {"feel.vsTurnEnds", "feel", FEEL(vsTurnEnds), T::U32, 0, 0, false, "player", "Vital Suit turning sound: ends so far"},
    {"feel.vsTurnLp1", "feel", FEEL(vsTurnLp1), T::U32, 0, 0, false, "player", "LP1's own turning loops started on LP1 stages (lp1_unitsfx.cpp VsTurnFrame)"},
    {"feel.vsTurnLp1End", "feel", FEEL(vsTurnLp1End), T::U32, 0, 0, false, "player", "LP1's own turning loops stopped"},
    {"dev.mouseHw", "feel", FEEL(devMouseHw), T::I32, -2000, 2000, true, "player", "test input: mouse x counts a frame where DirectInput leaves them, before LP2 reads the mouse: every user of the mouse sees them; 0 = off"},
    {"feel.swapWhileMoving", "feel", FEEL(swapWhileMoving), T::B8, 0, 1, true, "feel", "[Feel] SwapWhileMoving"},
    {"feel.swapUpperBody", "feel", FEEL(swapUpperBody), T::B8, 0, 1, true, "feel", "[Feel] SwapUpperBody"},
    {"feel.swapUpperAnim", "feel", FEEL(swapUpperAnim), T::B8, 0, 1, true, "feel", "[Feel] SwapUpperAnim"},
    {"feel.diagnostics", "feel", FEEL(diagnostics), T::B8, 0, 1, true, "feel", "[Feel] Diagnostics"},
    // Snap 2026-11-02: reload canceling / grapple mid-air / active reload (feel\reloadcancel.cpp)
    {"feel.reloadCancel", "feel", FEEL(reloadCancel), T::B8, 0, 1, true, "feel", "[Feel] ReloadCancel"},
    {"feel.reloadCancelPoint", "feel", FEEL(reloadCancelPoint), T::F32, 0, 1, true, "feel", "[Feel] ReloadCancelPoint (share of the reload motion)"},
    {"feel.reloadThroughJump", "feel", FEEL(reloadThroughJump), T::B8, 0, 1, true, "feel", "[Feel] ReloadThroughJump"},
    {"feel.grappleInAir", "feel", FEEL(grappleInAir), T::B8, 0, 1, true, "feel", "[Feel] GrappleInAir"},
    {"feel.activeReload", "feel", FEEL(activeReload), T::B8, 0, 1, true, "feel", "[Rules] ActiveReload (host rule)"},
    {"rc.press", "feel", FEEL(rcPress), T::U8, 0, 9, true, "player", "test input for your character: 1 gun swap 2 T-ENG 3 melee 4 roll 5 jump 6 grapple 7 reload 8 reload key again (active reload) 9 action / pick up (command 0x18)"},
    {"rc.state", "feel", FEEL(rcState), T::U8, 0, 0, false, "player", "1 = your character is reloading (mStatus 0x1000)"},
    {"rc.progress", "feel", FEEL(rcProgress), T::F32, 0, 0, false, "player", "reload motion progress 0..1"},
    {"rc.last", "feel", FEEL(rcLast), T::U8, 0, 0, false, "player", "last reload cancel: 1 swap 2 melee 3 roll 4 grapple 5 other action 6 jump; +16 = magazine kept"},
    {"rc.cancels", "feel", FEEL(rcCancels), T::U32, 0, 0, false, "player", "reload cancels so far"},
    {"rc.arResult", "feel", FEEL(arResult), T::U8, 0, 0, false, "player", "active reload: 0 pending 1 perfect 2 good 3 miss"},
    // Stride 2026-11-02: sprint (feel\sprint.cpp)
    {"feel.sprint", "feel", FEEL(sprint), T::B8, 0, 1, true, "feel", "[Rules] Sprint (host rule): 1 On, 0 Off"},
    {"feel.sprintKey", "feel", FEEL(sprintKey), T::I32, 0, 255, true, "feel", "[Controls] SprintKey as a VK code (0xA0 LShift)"},
    {"dev.sprint", "feel", FEEL(sprintForce), T::U8, 0, 4, true, "player",
     "sprint test input: 0 off, 1 sprint input forced, 2 left stick forward (walk), 3 both, 4 LP2's own DASH command held (Stride2) (needs [Dev] Enabled)"},
    {"feel.crouchToggle", "feel", FEEL(crouchToggle), T::B8, 0, 1, true, "feel", "[Controls] CrouchToggle: 1 press = crouch on/off, 0 hold"},
    {"dev.sprintTrace", "feel", FEEL(sprintTrace), T::U8, 0, 3, true, "player", "1 = record the camera every frame into game\\<copy>\\sprint_camera.csv until written (back to 0); 2 / 3 = 4 s write watchpoint on ViewControl mParamNext / mZoomNow (LPC.log)"},
    {"dev.turn", "feel", FEEL(devTurn), T::F32, -2000, 2000, true, "player", "test input: fake mouse turn, degrees per second (written into sPlanetMouse lX before the camera update)"},
    {"feel.sprintSpeed", "feel", FEEL(sprintSpeed), T::F32, 0.5, 2, true, "feel", "[Feel] SprintSpeed: dash loop motion speed multiplier (1.0 = LP2's dash)"},
    {"dev.keys", "feel", FEEL(devKeys), T::U8, 0, 255, true, "player", "test input: keys held as LP2's key map sees them (sPlanetPad key test 0x008610D0) and as our sprint input sees them: 1 W, 2 LShift, 4 A, 8 D, 16 C, 64 S, 128 Q (Post 2026-11-05); +32 = the sprint's camera fix off (A/B)"},
    {"dev.crouch", "feel", FEEL(crouchForce), T::U8, 0, 1, true, "player", "test input: 1 = one press of the crouch key (moving = roll, else toggle)"},
    // Stride2 2026-11-03: omni sprint, free camera, grapple range / chain (feel\sprint.cpp, feel\grapple.cpp)
    {"feel.sprintOmni", "feel", FEEL(sprintOmni), T::B8, 0, 1, true, "feel", "[Feel] SprintOmni: sprint in any direction (0 = forward only)"},
    {"feel.cameraFree", "feel", FEEL(cameraFree), T::B8, 0, 1, true, "feel", "[Feel] CameraFree: LP2's dash never turns the camera behind you"},
    {"feel.grappleRange", "feel", FEEL(grappleRange), T::F32, 0.1, 20000, true, "feel", "[Feel] GrappleRange: <= 10 = times LP2's 1100 cm, > 10 = cm"},
    {"feel.grappleChain", "feel", FEEL(grappleChain), T::B8, 0, 1, true, "feel", "[Feel] GrappleChain: grapple again after a grapple jump / from a hang jump"},
    {"feel.grappleRangeCm", "feel", FEEL(grappleRangeCm), T::F32, 0, 0, false, "feel", "grapple range in use, cm (reticle and anchor)"},
    {"feel.grappleChains", "feel", FEEL(grappleChains), T::U32, 0, 0, false, "player", "grapples fired by GrappleChain so far"},
    {"feel.camTurnsBlocked", "feel", FEEL(camTurnsBlocked), T::U32, 0, 0, false, "player", "LP2 dash camera turns stopped by CameraFree so far"},
    {"feel.sprintSwap", "feel", FEEL(sprintSwap), T::B8, 0, 1, true, "feel", "[Feel] SprintSwap: weapon / T-ENG swap during a sprint (upper body, sprint goes on)"},
    {"feel.grappleShoot", "feel", FEEL(grappleShoot), T::B8, 0, 1, true, "feel", "[Feel] GrappleShoot: aim and fire in every grapple state"},
    {"feel.grappleShots", "feel", FEEL(grappleShots), T::U32, 0, 0, false, "player", "shot requests GrappleShoot let through so far"},
    // Stride2 2026-11-05 (round 7): movement host rules ([Rules], MODIFIERS) and their read-outs
    {"feel.grappleAfterFlip", "feel", FEEL(grappleAfterFlip), T::B8, 0, 1, true, "feel", "[Rules] GrappleAfterFlip: grapple during / after LP2's flip off a pull (0, 0x29)"},
    {"feel.doubleRoll", "feel", FEEL(doubleRoll), T::B8, 0, 1, true, "feel", "[Rules] DoubleRoll: back-to-back rolls"},
    {"feel.lp2Dash", "feel", FEEL(lp2Dash), T::B8, 0, 1, true, "feel", "[Rules] LP2Dash: LP2's own 5 s on-foot dash (off = only our sprint)"},
    {"feel.sprintTeng", "feel", FEEL(sprintTeng), T::F32, 0, 1000, true, "feel", "[Rules] SprintTeng: T-ENG per second of sprint (0 = free)"},
    {"feel.rollsChained", "feel", FEEL(rollsChained), T::U32, 0, 0, false, "player", "rolls started by DoubleRoll so far"},
    // Roll 2026-11-28: swap during a roll waits for its end, roll out of crouch only after moving a moment
    {"feel.swapAfterRoll", "feel", FEEL(swapAfterRoll), T::B8, 0, 1, true, "feel", "[Feel] SwapAfterRoll: a swap pressed during a roll starts right after it (0 = old: upper-body swap over the roll)"},
    {"feel.crouchRollDelay", "feel", FEEL(crouchRollDelay), T::F32, 0, 2, true, "feel", "[Controls] CrouchRollDelay: crouched, the crouch key rolls only after moving this many seconds (else stands up); 0 = at once"},
    {"feel.swapsBuffered", "feel", FEEL(swapsBuffered), T::U32, 0, 0, false, "player", "swap presses held back during a roll so far"},
    {"feel.swapsAfterRoll", "feel", FEEL(swapsAfterRoll), T::U32, 0, 0, false, "player", "held-back swaps started after the roll so far"},
    {"feel.swapsDropped", "feel", FEEL(swapsDropped), T::U32, 0, 0, false, "player", "held-back swaps dropped (no start within 0.5 s of the roll's end)"},
    {"feel.swapRollFrames", "feel", FEEL(swapRollFrames), T::U32, 0, 0, false, "player", "camera updates with an upper-body swap motion on layer 4 during a roll (the contortion; should stay 0)"},
    {"feel.crouchStands", "feel", FEEL(crouchStands), T::U32, 0, 0, false, "player", "crouch-key presses from crouch while moving that stood you up (moved < CrouchRollDelay)"},
    {"feel.crouchRolls", "feel", FEEL(crouchRolls), T::U32, 0, 0, false, "player", "crouch-key presses that rolled"},
    {"feel.crouchMoveHeld", "feel", FEEL(crouchMoveHeld), T::F32, 0, 0, false, "player", "seconds the move keys had been held at the last crouch-key press"},
    {"feel.sprintTengUsed", "feel", FEEL(sprintTengUsed), T::F32, 0, 0, false, "player", "T-ENG the sprint has cost so far"},
    {"dev.fire", "feel", FEEL(devFire), T::U8, 0, 2, true, "player", "test input: 1 = fire button held for your character, 2 = the grenade button held (Tough)"},
    // Visor 2026-11-05: first-person camera (feel\firstperson.cpp)
    {"feel.firstPerson", "feel", FEEL(firstPerson), T::B8, 0, 1, true, "feel", "[Feel] FirstPerson: first-person view on foot"},
    {"feel.fpKey", "feel", FEEL(fpKey), T::I32, 0, 255, true, "feel", "[Controls] FirstPersonKey as a VK code (0 = unbound)"},
    {"feel.fpFov", "feel", FEEL(fpFov), T::F32, 0, 150, true, "feel", "[Camera] FOVFirstPerson, vertical degrees (0 = same as FOV)"},
    {"feel.fpUp", "feel", FEEL(fpUp), T::F32, -50, 50, true, "feel", "[Feel] FirstPersonUp: eye above the head joint, cm"},
    {"feel.fpForward", "feel", FEEL(fpForward), T::F32, -50, 80, true, "feel", "[Feel] FirstPersonForward: eye ahead of the head joint, cm"},
    {"feel.fpBlend", "feel", FEEL(fpBlend), T::F32, 0, 3, true, "feel", "[Feel] FirstPersonBlend: seconds to / from third person"},
    {"feel.fpSmooth", "feel", FEEL(fpSmooth), T::F32, 0, 1, true, "feel", "[Feel] FirstPersonSmooth: head smoothing time constant, s"},
    {"feel.fpNear", "feel", FEEL(fpNear), T::F32, -1, 100, true, "feel", "[Feel] FirstPersonNear: near plane in first person, cm (0 = auto, -1 = game's; Visor2 2026-11-06)"},
    {"feel.fpBody", "feel", FEEL(fpBody), T::U8, 0, 1, true, "feel", "[Feel] FirstPersonBody: 1 = your body solid, 0 = LP2's near-camera fade"},
    {"feel.fpHideBack", "feel", FEEL(fpHideBack), T::U8, 0, 1, true, "feel", "[Feel] FirstPersonHideBack: hide your backpack too"},
    {"fp.state", "feel", FEEL(fpState), T::U8, 0, 0, false, "camera", "first person: 0 off, 1 first person, 2 automatic third person (reason in LPC.log)"},
    // Post2 2026-11-06: data posts (feel\datapost.cpp)
    {"feel.dataPostHold", "feel", FEEL(dataPostHold), T::B8, 0, 1, true, "feel", "[Feel] DataPostHold: holding the action key = tapping it at DataPostHoldRate"},
    {"feel.holdToMash", "feel", FEEL(holdToMash), T::B8, 0, 1, true, "feel", "[Feel] HoldToMash: a held key counts as fast tapping wherever LP2 wants button mashing"},
    {"feel.dataPostHoldRate", "feel", FEEL(dataPostHoldRate), T::F32, 1, 15, true, "feel", "[Feel] DataPostHoldRate: presses per second while held (10 = a fast tapper)"},
    {"feel.dataPostStandFirm", "feel", FEEL(dataPostStandFirm), T::B8, 0, 1, true, "feel", "[Feel] DataPostStandFirm: no sliding down a slope while activating a data post"},
    {"dp.presses", "feel", FEEL(dpPresses), T::U32, 0, 0, false, "player", "presses the hold gave in the current / last data post activation"},
    {"dp.pinCm", "feel", FEEL(dpPinCm), T::F32, 0, 0, false, "player", "cm of sliding StandFirm undid in the current / last data post activation"},
    {"dp.state", "feel", FEEL(dpState), T::U8, 0, 0, false, "player", "last data post step your character ran: 0 none yet, 1 start, 2 loop, 3 end"},
    {"fp.weight", "feel", FEEL(fpWeight), T::F32, 0, 0, false, "camera", "first person blend: 0 third person .. 1 first person"},
    {"fp.act", "feel", FEEL(fpAct), T::U32, 0, 0, false, "camera", "your character's act seen by first person (mode | step << 8)"},
    // Visor2 2026-11-06: steady eye, viewmodel offsets, FOV per mode (feel\firstperson.cpp, camera.cpp)
    {"feel.fpBob", "feel", FEEL(fpBob), T::F32, 0, 1, true, "feel", "[Feel] FirstPersonBob: share of the head's step motion the eye follows (0..1)"},
    {"feel.fpSteady", "feel", FEEL(fpSteady), T::F32, 0, 2, true, "feel", "[Feel] FirstPersonSteady: steady-eye time constant, game seconds"},
    {"feel.fpViewX", "feel", FEEL(fpViewX), T::F32, -40, 40, true, "feel", "[Feel] FirstPersonViewX: arms + gun right in view, cm"},
    {"feel.fpViewY", "feel", FEEL(fpViewY), T::F32, -40, 40, true, "feel", "[Feel] FirstPersonViewY: arms + gun up in view, cm"},
    {"feel.fpViewZ", "feel", FEEL(fpViewZ), T::F32, -40, 40, true, "feel", "[Feel] FirstPersonViewZ: arms + gun further away, cm"},
    {"feel.fovVS", "feel", FEEL(fovVS), T::F32, 0, 150, true, "feel", "[Camera] FOVVitalSuit, vertical degrees (0 = LP2's VS view scaled by FOV / 45)"},
    {"feel.fovSwitch", "feel", FEEL(fovSwitch), T::F32, 0, 5, true, "feel", "[Camera] FOVSwitchTime: seconds to ease to a new mode's FOV"},
    {"fov.mode", "feel", FEEL(fovMode), T::U8, 0, 0, false, "camera", "FOV mode: 0 third person on foot, 1 first person, 2 Vital Suit"},
    {"fov.now", "feel", FEEL(fovNow), T::F32, 0, 0, false, "camera", "the mode's FOV in use, degrees (before aim zoom)"},
    // Optic 2026-11-08: LP1 camera style (feel\lp1camera.cpp)
    {"feel.lp1CamStyle", "feel", FEEL(lp1CamStyle), T::U8, 0, 1, true, "feel", "[Camera] Lp1CameraStyle: 0 Combined, 1 LP1's camera on LP1 stages"},
    {"lp1cam.on", "feel", FEEL(lp1CamOn), T::U8, 0, 0, false, "camera", "LP1 camera style applied this frame: 0 no, 1 on foot, 2 Vital Suit"},
    {"lp1cam.stage", "feel", FEEL(lp1Stage), T::U8, 0, 0, false, "camera", "an LP1 stage table is loaded (camera.cpp)"},
    {"lp1cam.fov", "feel", FEEL(lp1CamFov), T::F32, 0, 0, false, "camera", "the FOV the LP1 style showed last (0 = not applied)"},
    {"lp1cam.posDist", "feel", FEEL(lp1CamParam[1]), T::F32, 0, 0, false, "camera", "PosDist the LP1 style set last (cm)"},
    {"lp1cam.centerOfsY", "feel", FEEL(lp1CamParam[4]), T::F32, 0, 0, false, "camera", "CenterOfsY the LP1 style set last (cm)"},
    {"lp1cam.dbg", "feel", FEEL(lp1CamDbg), T::U8, 0, 255, true, "camera", "LP1 camera style test switches: 1 no FOV write, 2 no parameters, 4 no pitch limits, 8 no sight move, 16 game's blends run"},
    {"dev.keys2", "feel", FEEL(devKeys2), T::U8, 0, 255, true, "player", "test input: more keys for LP2's key map: 1 = Z (zoom in / aim), 2 = Space (jump), 4 = V (dash), 8 / 16 = left / right mouse button, 32 = X (repair a Vital Suit), 64 = U (the same from inside)"},
    {"fp.eyeRel", "feel", FEEL(fpEyeRel), T::Vec3, 0, 0, false, "camera", "steady eye - your position, body frame (right, up, forward), cm"},
    {"fp.headRel", "feel", FEEL(fpHeadRel), T::Vec3, 0, 0, false, "camera", "head joint - your position, body frame (right, up, forward), cm"},
    {"fp.near", "feel", FEEL(fpNearNow), T::F32, 0, 0, false, "camera", "near plane in use in first person, cm"},
    {"dev.turnY", "feel", FEEL(devTurnY), T::F32, -2000, 2000, true, "player", "test input: fake mouse pitch, degrees per second (+ = mouse down)"},
    {"dev.rstick", "feel", FEEL(devRStick), T::I32, -32767, 32767, true, "player", "test input: right stick x held (+-32767, + = right) through the game's pad path (pad dead zone, curve, speed); 0 = off (VsMove)"},
    // VsMove2 2026-11-26: raw mouse path test input + counters (feel.cpp MouseCounts, mouse.cpp hkSight, sprint.cpp dev.turn); write 0 to reset
    {"dev.mouseRaw", "feel", FEEL(devMouseRaw), T::I32, -2000, 2000, true, "player", "test input: raw mouse x counts added to sMouse lX (x its scale) in every camera update, read by the raw camera turn like a real mouse; 0 = off (VsMove2)"},
    {"feel.mouseReads", "feel", FEEL(mouseReads), T::U32, 0, 4e9, true, "player", "camera updates that got dev.mouseRaw counts (VsMove2)"},
    {"feel.sightCalls", "feel", FEEL(sightCalls), T::U32, 0, 4e9, true, "player", "camera sight updates (hkSight) so far (VsMove2)"},
    {"feel.sightCounts", "feel", FEEL(sightCounts), T::F32, -1e9, 1e9, true, "player", "mouse x counts the raw camera turn used, signed sum (VsMove2)"},
    {"feel.sightYaw", "feel", FEEL(sightYaw), T::F32, -1e9, 1e9, true, "player", "yaw degrees the raw camera turn applied, signed sum (VsMove2)"},
    {"feel.turnCounts", "feel", FEEL(turnCounts), T::F32, -1e9, 1e9, true, "player", "counts dev.turn asked for, signed sum (VsMove2)"},
    {"feel.zoomBase", "feel", FEEL(zoomBase), T::F32, 0, 0, false, "camera", "the follow mode's unzoomed zoomNow the mouse sensitivity is relative to (1 on foot, 1.40625 in a VS) (VsMove2)"},
    {"feel.turnLost", "feel", FEEL(turnLost), T::F32, -1e9, 1e9, true, "player", "dev.turn counts dropped before a camera update used them (VsMove2)"},
    // dev tools (dev.cpp)
    {"dev.fly", nullptr, 0, T::Fn, 0, 1, true, "player", "F5 fly on/off", GetFly, SetFly},
    {"dev.speed", nullptr, 0, T::Fn, 0, 3, true, "player", "F6 speed level 0..3 = x1/x2/x4/x8", GetSpeed, SetSpeed},
    {"cheat.god", nullptr, 0, T::Fn, 0, 1, true, "player", "god mode: your life never goes down", GetGod, SetGod},
    {"cheat.godlp1", nullptr, 0, T::Fn, 0, 1, true, "player", "LP1's tour god: god + invulnerability timer held (hits don't land, no hit reactions); door `cheat god lp1`", GetGodLp1, SetGodLp1},  // MissionDiff 2026-12-02
    {"cheat.energy", nullptr, 0, T::Fn, 0, 1, true, "player", "infinite T-ENG: mEnergy kept at mEnergyMax", GetEnergy, SetEnergy},
    {"cheat.notarget", nullptr, 0, T::Fn, 0, 1, true, "player", "notarget: enemies' target searches and getTarget skip you (on foot and your VS)", GetNoTarget, SetNoTarget},  // Ghost 2026-11-06
    {"cheat.notargetHits", nullptr, 0, T::Fn, 0, 0, false, "player", "notarget: times an enemy search / target answer skipped you since the start", GetNoTargetHits, NoSet},  // Ghost 2026-11-06
    // Mods1 2026-12-23: gameplay modifiers, the host rule in force (a co-op guest: the host's) and what each has done
    {"mods.senses", nullptr, 0, T::Fn, 0, 0, false, "player", "ENEMY SENSES in force: 0 Normal 1 Dull 2 Sharp", GetMods_senses, NoSet},
    {"mods.speed", nullptr, 0, T::Fn, 0, 0, false, "player", "ENEMY SPEED in force: 0 Normal 1 Slow 2 Fast", GetMods_speed, NoSet},
    {"mods.damage", nullptr, 0, T::Fn, 0, 0, false, "player", "ENEMY DAMAGE in force: 0 Normal 1 Half 2 Double", GetMods_damage, NoSet},
    {"mods.size", nullptr, 0, T::Fn, 0, 0, false, "player", "AKRID SIZE in force: 0 Normal 1 Small 2 Big", GetMods_size, NoSet},
    {"mods.weak", nullptr, 0, T::Fn, 0, 0, false, "player", "WEAK SPOTS in force: 0 Normal 1 Double 2 Triple", GetMods_weak, NoSet},
    {"mods.ammo", nullptr, 0, T::Fn, 0, 0, false, "player", "AMMO in force: 0 Normal 1 Bottomless", GetMods_ammo, NoSet},
    {"mods.rate", nullptr, 0, T::Fn, 0, 0, false, "player", "FIRE RATE in force: 0 Normal 1 Fast 2 Slow", GetMods_rate, NoSet},
    {"mods.blast", nullptr, 0, T::Fn, 0, 0, false, "player", "BLAST SIZE in force: 0 Normal 1 Big 2 Huge", GetMods_blast, NoSet},
    {"mods.armor", nullptr, 0, T::Fn, 0, 0, false, "player", "VS ARMOR in force: 0 Normal 1 Sturdy 2 Fragile", GetMods_armor, NoSet},
    {"mods.gravity", nullptr, 0, T::Fn, 0, 0, false, "player", "GRAVITY in force: 0 Normal 1 Low 2 Moon", GetMods_gravity, NoSet},
    {"mods.steal", nullptr, 0, T::Fn, 0, 0, false, "player", "LIFE STEAL in force: 0 Off 1 On", GetMods_steal, NoSet},
    {"mods.hitsEnemy", nullptr, 0, T::Fn, 0, 0, false, "player", "hits on your side ENEMY DAMAGE changed", GetMods_hitsEnemy, NoSet},
    {"mods.hitsArmor", nullptr, 0, T::Fn, 0, 0, false, "player", "hits VS ARMOR changed", GetMods_hitsArmor, NoSet},
    {"mods.hitsWeak", nullptr, 0, T::Fn, 0, 0, false, "player", "hits WEAK SPOTS raised", GetMods_hitsWeak, NoSet},
    {"mods.lastFactor", nullptr, 0, T::Fn, 0, 0, false, "player", "the last changed hit: its damage factor", GetMods_lastFactor, NoSet},
    {"mods.lastShape", nullptr, 0, T::Fn, 0, 0, false, "player", "the last changed hit: hit shape", GetMods_lastShape, NoSet},
    {"mods.stolen", nullptr, 0, T::Fn, 0, 0, false, "player", "life LIFE STEAL gave you back", GetMods_stolen, NoSet},
    {"mods.speedUnits", nullptr, 0, T::Fn, 0, 0, false, "player", "enemy updates ENEMY SPEED changed", GetMods_speedUnits, NoSet},
    {"mods.speedOwn", nullptr, 0, T::Fn, 0, 0, false, "player", "enemy updates it left alone (scripted, in the air, frozen, dead)", GetMods_speedOwn, NoSet},
    {"mods.rateTicks", nullptr, 0, T::Fn, 0, 0, false, "player", "shot-timer ticks FIRE RATE changed", GetMods_rateTicks, NoSet},
    {"mods.blasts", nullptr, 0, T::Fn, 0, 0, false, "player", "explosions of your side / objects made", GetMods_blasts, NoSet},
    {"mods.blastWas", nullptr, 0, T::Fn, 0, 0, false, "player", "the last explosion: LP2 radius", GetMods_blastWas, NoSet},
    {"mods.blastNow", nullptr, 0, T::Fn, 0, 0, false, "player", "the last explosion: radius in force", GetMods_blastNow, NoSet},
    {"mods.gravityCalls", nullptr, 0, T::Fn, 0, 0, false, "player", "jump steps GRAVITY changed", GetMods_gravityCalls, NoSet},
    {"mods.sized", nullptr, 0, T::Fn, 0, 0, false, "player", "living Akrid AKRID SIZE has changed", GetMods_sized, NoSet},
    {"mods.respawn", nullptr, 0, T::Fn, 0, 0, false, "player", "RESPAWN TIME in force: 0 Normal 1 Fast 2 Slow", GetMods_respawn, NoSet},
    {"mods.respawns", nullptr, 0, T::Fn, 0, 0, false, "player", "deaths that wait for LP2's respawn", GetMods_respawns, NoSet},
    {"mods.respawnWas", nullptr, 0, T::Fn, 0, 0, false, "player", "the last one: LP2's shortest wait, seconds", GetMods_respawnWas, NoSet},
    {"mods.respawnNow", nullptr, 0, T::Fn, 0, 0, false, "player", "the last one: the wait in force, seconds", GetMods_respawnNow, NoSet},
    {"mods.aggro", nullptr, 0, T::Fn, 0, 0, false, "player", "ENEMY AGGRESSION in force: 0 Normal 1 Calm 2 Very calm", GetMods_aggro, NoSet},
    {"mods.asks", nullptr, 0, T::Fn, 0, 0, false, "player", "attack starts enemies asked for", GetMods_asks, NoSet},
    {"mods.asksYes", nullptr, 0, T::Fn, 0, 0, false, "player", "of these, granted", GetMods_asksYes, NoSet},
    {"mods.vsEnergy", nullptr, 0, T::Fn, 0, 0, false, "player", "VS ENERGY in force: 0 Normal 1 Half 2 Free", GetMods_vsEnergy, NoSet},
    {"mods.vsSpends", nullptr, 0, T::Fn, 0, 0, false, "player", "times a suit of yours spent energy under VS ENERGY", GetMods_vsSpends, NoSet},
    {"mods.vsSaved", nullptr, 0, T::Fn, 0, 0, false, "player", "energy it saved", GetMods_vsSaved, NoSet},
    {"mods.hover", nullptr, 0, T::Fn, 0, 0, false, "player", "HOVER TIME in force: 0 Normal 1 Long 2 Very long", GetMods_hover, NoSet},
    {"mods.hoverWas", nullptr, 0, T::Fn, 0, 0, false, "player", "your suit's last hover: LP2's time, ticks of 1/29.97 s", GetMods_hoverWas, NoSet},
    {"mods.hoverNow", nullptr, 0, T::Fn, 0, 0, false, "player", "the time in force", GetMods_hoverNow, NoSet},
    {"mods.aim", nullptr, 0, T::Fn, 0, 0, false, "player", "ENEMY AIM in force: 0 Normal 1 Poor 2 Stormtrooper", GetMods_aim, NoSet},
    {"mods.heal", nullptr, 0, T::Fn, 0, 0, false, "player", "FREE HEALING: 1 = on", GetMods_heal, NoSet},
    {"mods.aims", nullptr, 0, T::Fn, 0, 0, false, "player", "enemy aim updates ENEMY AIM changed", GetMods_aims, NoSet},
    {"mods.aimWas", nullptr, 0, T::Fn, 0, 0, false, "player", "the last one: LP2's smallest spread, cm at 20 m", GetMods_aimWas, NoSet},
    {"mods.aimNow", nullptr, 0, T::Fn, 0, 0, false, "player", "the spread in force", GetMods_aimNow, NoSet},
    {"feel.mashPresses", "feel", FEEL(mashPresses), T::U32, 0, 0, false, "player", "presses HoldToMash gave so far"},
    {"teng.mode", nullptr, 0, T::Fn, 0, 0, false, "player", "THERMAL ENERGY rule in force: 0 Normal (LP2), 1 LP1 drain, 2 Infinite ([Rules] ThermalEnergy; a co-op guest: the host's)", GetTeng_mode, NoSet},  // Thermal 2026-11-24
    {"teng.fromHost", nullptr, 0, T::Fn, 0, 0, false, "player", "1 = the rule came from the session host (co-op guest)", GetTeng_fromHost, NoSet},  // Thermal 2026-11-24
    {"teng.level", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 difficulty level for the drain (0 Easy .. 3 Extreme, from LP2's difficulty)", GetTeng_level, NoSet},  // Thermal 2026-11-24
    {"teng.drained", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: T-ENG taken over time since the start", GetTeng_drained, NoSet},  // Thermal 2026-11-24
    {"teng.emptyLoss", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: life lost with an empty gauge since the start", GetTeng_emptyLoss, NoSet},  // Thermal 2026-11-24
    {"teng.healLife", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: life healed from T-ENG since the start", GetTeng_healLife, NoSet},  // Thermal 2026-11-24
    {"teng.healEnergy", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: T-ENG spent on healing since the start", GetTeng_healEnergy, NoSet},  // Thermal 2026-11-24
    {"teng.heals", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: heals started", GetTeng_heals, NoSet},  // Thermal 2026-11-24
    {"teng.hitLoss", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: T-ENG lost to hits on you (Extreme: damage x 0.01 of LP1's)", GetTeng_hitLoss, NoSet},  // Diff2
    {"teng.hitDrains", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: hits on you that cost T-ENG", GetTeng_hitDrains, NoSet},  // Diff2
    {"teng.steps", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 drain: 120 Hz LP1 steps run", GetTeng_steps, NoSet},  // Thermal 2026-11-24
    {"teng.startSets", nullptr, 0, T::Fn, 0, 0, false, "player", "LP1 start T-ENG (1000) set at a mission start / Retry: how many times", GetTeng_startSets, NoSet},  // Flow3 2026-11-25
    {"teng.startWas", nullptr, 0, T::Fn, 0, 0, false, "player", "T-ENG just before the last LP1 start value (-1 = none yet)", GetTeng_startWas, NoSet},  // Flow3 2026-11-25
    // chapter shots (dev\shotcam.cpp, Lens 2026-11-02)
    {"shot.hideHud", "shot", (int)offsetof(ShotCam, hideHud), T::B8, 0, 1, true, "shot", "skip every Flash draw (HUD, reticle, subtitles, menus)"},
    {"fx.weather", nullptr, 0, T::Fn, 0, 1, true, "fx", "weather effect drawn (1) or skipped (0): uPlanetEffectVFRWeather draw, vtable slot 9", GetWeather, SetWeather},
    {"shot.hideParty", "shot", (int)offsetof(ShotCam, hideParty), T::B8, 0, 1, true, "shot", "partners are put on your character every frame"},
    {"coop.engage", nullptr, 0, T::Fn, 0.25, 5, true, "coop", "[Coop] PartnerEngageRange live: x on the AI partners' cCharParam view / detection range (1 = LP2's own)", GetEngage, SetEngage},
    // in-game pause menu (ui\ui_ingame.cpp, Atrium 2026-11-02; needs [UI] NewPause=1)
    {"ui.pause", nullptr, 0, T::Fn, 0, 1, true, "ui", "our in-game pause menu open (1) / closed (0); opening pauses the game (solo)", GetUiPause, SetUiPause},
    {"ui.tab", nullptr, 0, T::Fn, 0, 10, true, "ui", "pause menu row: 0 resume 1 objectives 2 challenges 3 stats 4 scoreboard 5 hints 6 settings 7 modifiers (CHANGE RULES MID-GAME on) 8 restart checkpoint 9 restart mission 10 quit", GetUiTab, SetUiTab},
    {"menu.mx", nullptr, 0, T::Fn, -1, 99999, true, "ui", "menu test cursor x in pixels (write: the cursor jumps there = a mouse move)", GetMn_mx, SetMn_mx},
    {"menu.my", nullptr, 0, T::Fn, -1, 99999, true, "ui", "menu test cursor y in pixels", GetMn_my, SetMn_my},
    {"menu.click", nullptr, 0, T::Fn, 1, 1, true, "ui", "1 = a left click at the cursor (test input, never real input)", GetMn_click, SetMn_click},
    {"menu.rclick", nullptr, 0, T::Fn, 1, 1, true, "ui", "1 = a right click (= Back)", GetMn_rclick, SetMn_rclick},
    {"menu.wheel", nullptr, 0, T::Fn, -20, 20, true, "ui", "mouse wheel notches at the cursor (+ = up)", GetMn_wheel, SetMn_wheel},
    {"menu.nav", nullptr, 0, T::Fn, 1, 511, true, "ui", "keyboard-style press, Nav bits: 1 up 2 down 4 left 8 right 16 accept 32 back 64 tab 128 prev 256 next", GetMn_nav, SetMn_nav},
    {"menu.padNav", nullptr, 0, T::Fn, 1, 511, true, "ui", "the same as a controller press (pad key hints)", GetMn_padNav, SetMn_padNav},
    {"menu.changes", nullptr, 0, T::Fn, 0, 0, false, "ui", "value rows changed so far (lobby, modifiers, settings pages)", GetMn_changes, NoSet},
    {"menu.editing", nullptr, 0, T::Fn, 0, 0, false, "ui", "1 = a value row is in the click-to-edit state", GetMn_editing, NoSet},
    {"menu.hitList", nullptr, 0, T::Fn, 1, 5, true, "ui", "row geometry list: 1 campaign lobby 2 modifiers (lobby or pause page; row = kRules index) 3 settings pages 4 pause menu rows (ui.tab numbers) 5 modifier categories (0..7, 99 BACK, 100 RESET ALL, 101 the category's RESET, 200 + c tab)", GetMn_hitList, SetMn_hitList},
    {"menu.hitRow", nullptr, 0, T::Fn, 0, 255, true, "ui", "row geometry: row index in hitList", GetMn_hitRow, SetMn_hitRow},
    {"menu.hitShown", nullptr, 0, T::Fn, 0, 0, false, "ui", "1 = (hitList, hitRow) was drawn last frame", GetMn_hitShown, NoSet},
    {"menu.hitY", nullptr, 0, T::Fn, 0, 0, false, "ui", "that row's centre y (-1 not drawn)", GetMn_hitY, NoSet},
    {"menu.hitX", nullptr, 0, T::Fn, 0, 0, false, "ui", "a point on that row's label", GetMn_hitX, NoSet},
    {"menu.hitVX", nullptr, 0, T::Fn, 0, 0, false, "ui", "that row's value centre x (-1 none)", GetMn_hitVX, NoSet},
    {"menu.hitLX", nullptr, 0, T::Fn, 0, 0, false, "ui", "that row's < arrow x (-1 none)", GetMn_hitLX, NoSet},
    {"menu.hitRX", nullptr, 0, T::Fn, 0, 0, false, "ui", "that row's > arrow x (-1 none)", GetMn_hitRX, NoSet},
    {"menu.screen", nullptr, 0, T::Fn, 0, 6, true, "ui", "our menu screen: 0 main 1 campaign 2 settings 3 modifiers 4 stage list 5 loadout 6 construct 7 construct map list 8 construct layouts (write 0..3, 6 at the title)", GetMn_screen, SetMn_screen},
    {"menu.con_group", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT map screen: MAPS (0 dev room 1 LP1 2 LP2)", GetMn_con_group, NoSet},
    {"menu.con_map", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT map screen: the chosen map's index in its group", GetMn_con_map, NoSet},
    {"menu.con_mission", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT map screen: MISSION (0 off 1 on, -1 not read yet)", GetMn_con_mission, NoSet},
    {"menu.con_maps", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT map screen: maps in the chosen group", GetMn_con_maps, NoSet},
    {"menu.con_act", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT layouts list: the action panel row (0 open 1 rename 2 copy 3 delete; -1 closed)", GetMn_con_act, NoSet},
    {"menu.con_layouts", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT map screen: layouts of the chosen map", GetMn_con_layouts, NoSet},
    {"menu.con_ask", nullptr, 0, T::Fn, 0, 0, false, "ui", "Forge9: CONSTRUCT: 1 the name box is up, 2 the delete question", GetMn_con_ask, NoSet},
    {"menu.sel", nullptr, 0, T::Fn, 0, 0, false, "ui", "selected row of the screen showing", GetMn_sel, NoSet},
    {"menu.edit", nullptr, 0, T::Fn, 0, 0, false, "ui", "row being edited (click-to-edit), -1 none", GetMn_edit, NoSet},
    {"menu.top", nullptr, 0, T::Fn, 0, 0, false, "ui", "first row shown (modifiers, stage list)", GetMn_top, NoSet},
    {"menu.value", nullptr, 0, T::Fn, 0, 0, false, "ui", "the selected row's value index (modifiers: option; campaign: game / stage / difficulty)", GetMn_value, NoSet},
    {"menu.modCat", nullptr, 0, T::Fn, -1, 8, true, "ui", "modifiers (Roar6): the open category, -1 = the category list (write N opens it; lobby list and pause page alike)", GetMn_modCat, SetMn_modCat},
    {"menu.modCatSel", nullptr, 0, T::Fn, 0, 0, false, "ui", "the category list's highlighted row (0..8, 9 RESET ALL, 10 BACK)", GetMn_modCatSel, NoSet},
    {"menu.modSel", nullptr, 0, T::Fn, 0, 0, false, "ui", "the highlighted rule (kRules index; ruleCount = BACK, ruleCount + 1 = the category's RESET)", GetMn_modSel, NoSet},
    {"menu.modValue", nullptr, 0, T::Fn, 0, 0, false, "ui", "the highlighted rule's option index (-1 on BACK / RESET)", GetMn_modValue, NoSet},
    {"menu.modChanged", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default (all categories)", GetMn_modChanged, NoSet},
    {"menu.modResetAsk", nullptr, 0, T::Fn, 0, 0, false, "ui", "the RESET YES / NO box: -1 none, 0..8 that category, 9 everything", GetMn_modResetAsk, NoSet},
    {"menu.ruleCount", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules in the modifiers list", GetMn_ruleCount, NoSet},
    {"menu.catCount", nullptr, 0, T::Fn, 0, 0, false, "ui", "modifier categories", GetMn_catCount, NoSet},
    {"menu.catErrors", nullptr, 0, T::Fn, 0, 0, false, "ui", "0 = every rule in exactly one category (else see LPC.log 'ui: modifiers:')", GetMn_catErrors, NoSet},
    {"menu.modReread", nullptr, 0, T::Fn, 1, 1, true, "ui", "write 1 = read LPC.ini [Rules] again (what a restart does)", GetMn_modReread, SetMn_modReread},
    {"menu.modCatChanged0", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 0", GetMn_modCatChanged0, NoSet},
    {"menu.modCatChanged1", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 1", GetMn_modCatChanged1, NoSet},
    {"menu.modCatChanged2", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 2", GetMn_modCatChanged2, NoSet},
    {"menu.modCatChanged3", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 3", GetMn_modCatChanged3, NoSet},
    {"menu.modCatChanged4", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 4", GetMn_modCatChanged4, NoSet},
    {"menu.modCatChanged5", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 5", GetMn_modCatChanged5, NoSet},
    {"menu.modCatChanged6", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 6", GetMn_modCatChanged6, NoSet},
    {"menu.modCatChanged7", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 7", GetMn_modCatChanged7, NoSet},
    {"menu.modCatChanged8", nullptr, 0, T::Fn, 0, 0, false, "ui", "rules off their default in category 8", GetMn_modCatChanged8, NoSet},
    {"ui.theme", nullptr, 0, T::Fn, 0, 1, true, "ui", "menu theme: 0 Halo, 1 Lost Planet (write = switch live, not saved; the settings row saves [UI] Theme)", GetTh_theme, SetTh_theme},
    {"ui.themeReload", nullptr, 0, T::Fn, 1, 1, true, "ui", "write 1 = reload the theme data (nativePC\\lpc\\ui\\themes\\<id>.theme overrides the built-in data)", GetTh_themeReload, SetTh_themeReload},
    {"ui.themeGame", nullptr, 0, T::Fn, 0, 2, false, "ui", "the game the theme's second accent follows now (1 LP1 frost, 2 LP2 violet)", GetTh_themeGame, NoSet},
    {"ui.drawHash", nullptr, 0, T::Fn, 0, 0, false, "ui", "FNV-1a of every vertex our UI drew last frame (position, uv, colour): same screen + same hash = same pixels", GetTh_drawHash, NoSet},
    {"ui.sounds", nullptr, 0, T::Fn, 0, 0, false, "ui", "menu sounds played (Lost Planet theme: move / decide / back / change)", GetTh_sounds, NoSet},
    {"ui.soundLast", nullptr, 0, T::Fn, 0, 0, false, "ui", "the last menu sound: 0 move 1 decide 2 back 3 change, -1 none", GetTh_soundLast, NoSet},
    {"ui.soundSource", nullptr, 0, T::Fn, 0, 0, false, "ui", "where it came from: 1 LP1's SYSTEM_00 bank, 2 LP2's Flash menu bank, 3 ours (synthesized), 0 none", GetTh_soundSource, NoSet},
    {"ui.fontGame", nullptr, 0, T::Fn, 0, 0, false, "ui", "1 = the Lost Planet theme's titles use LP2's own 3rdPlanet face from the player's font_region*.gnd (0 = Bahnschrift SemiBold Condensed / not built yet)", GetTh_fontGame, NoSet},
    {"ui.fontGlyphs", nullptr, 0, T::Fn, 0, 0, false, "ui", "glyphs in the Lost Planet theme's own font texture (game + Windows)", GetTh_fontGlyphs, NoSet},
    {"ui.drawVerts", nullptr, 0, T::Fn, 0, 0, false, "ui", "vertices our UI drew last frame", GetTh_drawVerts, NoSet},
    {"ui.tabmap", nullptr, 0, T::Fn, 0, 1, true, "ui", "hold-Tab scoreboard + map: 1 = as if Tab were held, 0 = released (read = on screen)", GetUiTabMap, SetUiTabMap},
    {"hud.plates", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: our partner nameplates drawn last frame (new HUD)", GetHudPlates, NoSet},
    {"hud.bossBars", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudScale2: boss / target / ship bars our HUD drew last frame (LP2-style bars; LP1 look: hud.lp1Boss)", GetHudBossBars, NoSet},
    {"hud.staleGauges", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudScale2: LP2 gauges left on at 0 % (value older than 2.5 s) that our HUD left out last frame", GetHudStaleGauges, NoSet},
    {"hud.lp1Look", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudScale2: HUD STYLE LP1 CLASSIC really drew LP1's look in play (last 300 ms)", GetHudLp1Look, NoSet},
    {"hud.lp1Ready", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudScale2: lpc\\ui\\hud1 is there (LP1 CLASSIC can draw; 0 = ours draws instead)", GetHudLp1Ready, NoSet},
    {"hud.platesBehind", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: of those, behind a wall (LP2 sight ray from the camera)", GetHudPlatesBehind, NoSet},
    {"hud.lp2TagsSkipped", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: LP2 name tag calls (0x008B27F0, per player per frame) skipped for ours", GetHudLp2TagsSkipped, NoSet},
    {"hud.lp2TagsShown", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: LP2 name tag calls passed to LP2 (new HUD off)", GetHudLp2TagsShown, NoSet},
    {"hud.teamRuleOff", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: 1 = LP2's area 1-08 name tag team rule is off (LP1 stage, new HUD off)", GetHudTeamRuleOff, NoSet},
    {"hud.platesMode", nullptr, 0, T::Fn, 0, 0, false, "ui", "Nameplates 2026-11-28: [UI] PartnerNames 0 Off / 1 Aimed / 2 Always", GetHudPlatesMode, NoSet},
    {"hud.lp1Boss", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudFeel 2026-12-02: LP1's boss gauge (bottom centre) drawn now (new HUD, LP1 stage)", GetHudLp1Boss, NoSet},
    {"hud.lp2BossSkipped", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudFeel 2026-12-02: LP2's own boss / area gauge is up but left out (LP1 stage)", GetHudLp2BossSkipped, NoSet},
    {"hud.lp1Message2Skipped", nullptr, 0, T::Fn, 0, 0, false, "ui", "HudFeel 2026-12-02: LP2 uMessage2 draws (the \"+500\" at a data post) left out on LP1 stages so far", GetHudLp1Msg2, NoSet},
    {"hud.handPlasma", nullptr, 0, T::Fn, 0, 0, false, "ui", "EnemyGuns 2026-12-24: 1 = the HUD names the gun in your hand PLASMA GUN", GetHudHandPlasma, NoSet},
    {"hud.postArrow", nullptr, 0, T::Fn, 0, 0, false, "ui", "PostArrow 2026-12-23: LP1's arrow to the next data post: alpha drawn now (0..0.88)", GetHudPostArrow, NoSet},
    {"hud.postArrowLast", nullptr, 0, T::Fn, 0, 0, false, "ui", "PostArrow: LP1 number of the highest taken post within 100 m (-1 none)", GetHudPostArrowLast, NoSet},
    {"hud.postArrowNext", nullptr, 0, T::Fn, 0, 0, false, "ui", "PostArrow: LP1 number the arrow points at (-1 none)", GetHudPostArrowNext, NoSet},
    {"hud.postArrowDist", nullptr, 0, T::Fn, 0, 0, false, "ui", "PostArrow: distance to that post (m, x / z)", GetHudPostArrowDist, NoSet},
    {"hud.postArrowData", nullptr, 0, T::Fn, 0, 0, false, "ui", "PostArrow: lpc\\lp1_postarrow.json loaded", GetHudPostArrowData, NoSet},
    {"hud.rayTest", nullptr, 0, T::Fn, 0, 1, true, "ui", "Nameplates 2026-11-28: write 1 = one sight ray (the nameplates' wall test) from 1 m above you to 4 m below; read 1 blocked / 0 clear / -1 failed / -9 not run", GetHudRayTest, SetHudRayTest},
    {"ui.objective", nullptr, 0, T::Fn, -1, 69, true, "ui", "current objective: LP2 = its number (PDA +0x1BE4, MsgGJ 0x684+n, -1 none), LP1 = the current step row; write (LP2 test) = set the PDA number as LP2's radio window does (Brief 2026-11-07)", GetUiObjective, SetUiObjective},
    {"ui.objectiveSince", nullptr, 0, T::Fn, -1, 1e9, false, "ui", "seconds since the current objective changed (-1 never; the UPDATED pulse shows for 8 s) (Brief 2026-11-07)", GetUiObjectiveSince, NoSet},
    {"ui.briefing", nullptr, 0, T::Fn, 0, 0, false, "ui", "LP1 mission number whose intermission rundown (BRIEFING) the Tab / Start menu show, 0 = none (LP2, the prologue) (Brief 2026-11-08)", GetUiBriefing, NoSet},
    {"ui.alert", nullptr, 0, T::Fn, 1, 2, true, "ui", "our alert box: read = up; write 1 = YES / OK, 2 = NO (LP2's own input check takes it)", GetUiAlert, SetUiAlert},
    {"ui.alerttest", nullptr, 0, T::Fn, 0, 65535, true, "ui", "raise LP2's own alert box with MsgAlert id N, two choices (test)", GetUiAlert, SetUiAlertTest},
    {"ui.alertdump", nullptr, 0, T::Fn, 1, 1, true, "ui", "log MsgAlert 0..255 (find ids)", GetUiAlert, SetUiAlertDump},
    {"ui.posttest", nullptr, 0, T::Fn, 0, 15, true, "level", "tap data post N (local player) once per frame until captured, through the post's own handler (test)", GetUiTabMap, SetUiPostTest},
    {"ui.postcard", nullptr, 0, T::Fn, 0, 15, true, "ui", "show the data-post-activated map card for post N (read = up)", GetUiPostCard, SetUiPostCard},
    {"ui.report", nullptr, 0, T::Fn, 0, 1, true, "ui", "Action Report: read = up; write 0 = show now (LP2 style data), 1 = as for an LP1 mission (test)", GetUiReport, SetUiReport},
    {"ui.reportaction", nullptr, 0, T::Fn, 1, 3, true, "level", "Action Report action: 1 next level, 2 quit to main menu, 3 restart mission", GetUiReport, SetUiReportAction},
    {"ui.results", nullptr, 0, T::Fn, 1, 1, true, "level", "test: switch to LP2's results scene (aCampaignResult) from gameplay", GetUiReport, SetUiResults},
    // Results 2026-11-06: area clear (a real chapter end), LP2's rank, the results flow state
    {"ui.clear", nullptr, 0, T::Fn, 1, 1, true, "level", "test: end this LP2 area the way its scripts do (clearArea 0x0084DBC0(0)): LP2's results flow follows", GetUiReport, SetUiClear},
    {"ui.rank", nullptr, 0, T::Fn, -1, 4, false, "ui", "LP2's rank for the chapter in the results flow: 0 S, 1 A, 2 B, 3 C, 4 D, -1 not known", GetUiRank, NoSet},
    {"ui.chapterrank", nullptr, 0, T::Fn, -1, 4, false, "ui", "at a chapter end: LP2's chapter rank (0x00EC29B0: 0 S .. 4 D), -1 otherwise", GetUiChapterRank, NoSet},
    // Results 2026-11-08: LP1 rank and target marks
    {"ui.lp1rank", nullptr, 0, T::Fn, -1, 4, false, "ui", "the LP1 report's rank (ours; 0 S .. 4 D), -1 none", GetUiLp1Rank, NoSet},
    {"ui.marks", nullptr, 0, T::Fn, 0, 65535, false, "ui", "LP1 target marks found in the run the report shows (bit n = letter n of the mission's word)", GetUiMarks, NoSet},
    {"lp1.marks", nullptr, 0, T::Fn, 0, 65535, false, "lp1", "LP1 target marks found in this mission run so far (bit n = letter n)", GetUiMarksNow, NoSet},
    // Diff1 2026-12-09: difficulty (takes effect for what the game reads from now on; LP1 sets come at the next stage load)
    {"game.difficulty", nullptr, 0, T::Fn, 0, 3, true, "rules", "LP2 difficulty: 3 Easy, 0 Normal, 1 Hard, 2 Extreme (write = all three copies, as a title start)", GetGameDifficulty, SetGameDifficulty},
    {"lp1.attackWindow", nullptr, 0, T::Fn, 0, 1, true, "lp1", "LP1 stages: 1 = LP1's attack tickets for condition 0x40000008, 0 = LP2's (AttackWin)", GetLp1AttackOn, SetLp1AttackOn},
    {"lp1.attackAsks", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: enemy asks for an attack ticket (condition 0x40000008), both kinds, since the start", GetLp1AttackAsks, NoSet},
    {"lp1.attackGranted", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: tickets granted (attack starts), both kinds", GetLp1AttackGranted, NoSet},
    {"lp1.attackGranted1", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: tickets granted, kind 1 (attribute 0x17F77)", GetLp1AttackGranted1, NoSet},
    {"lp1.attackDenied", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: tickets refused, both kinds", GetLp1AttackDenied, NoSet},
    {"lp1.attackClosed", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: refused because the window was in its pause (LP1 rule only)", GetLp1AttackClosed, NoSet},
    {"lp1.enemyLifeLevel", nullptr, 0, T::Fn, 0, 1, true, "lp1", "LP1 stages: 1 = enemy life x LP1's factor per level (0.7 / 1 / 1.15 / 1.35 of LP2's Normal), 0 = LP2's factors; units made from now on (EnemyLife)", GetLp1EnemyLifeOn, SetLp1EnemyLifeOn},
    {"lp1.enemyLifeUnits", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 stages: enemy units whose life got LP1's level factor, since the start", GetLp1EnemyLifeUnits, NoSet},
    {"lp1.diffLevel", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 level from LP2's difficulty (0 Easy .. 3 Extreme)", GetLp1DiffLevel, NoSet},
    {"lp1.diffSenseFactor", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 enemy sight / hearing reach factor at this level (0.8 / 1 / 2 / 2)", GetLp1DiffFactor, NoSet},
    {"lp1.diffSenseScaled", nullptr, 0, T::Fn, 0, 0, false, "lp1", "enemy sense ranges / angles scaled by LP1's level so far", GetLp1DiffScaled, NoSet},
    {"lp1.diffSenseForced", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Extreme: enemy senses answered yes outright so far (LP1 0x0099F3C0 / F570 / F640)", GetLp1DiffForced, NoSet},
    {"lp1.diffSenseCalls", nullptr, 0, T::Fn, 0, 0, false, "lp1", "sight / detection / hearing tests run so far (any sensor)", GetLp1DiffCalls, NoSet},
    {"lp1.diffSenseEnemyCalls", nullptr, 0, T::Fn, 0, 0, false, "lp1", "... of them by an enemy sensor (flag 1: the ones LP1 scales)", GetLp1DiffEnemyCalls, NoSet},
    {"lp1.diffAimCalls", nullptr, 0, T::Fn, 0, 0, false, "lp1", "enemy shell aim scatter calls so far (LP2 0x00E3AE60 uShellAD / 0x00E3CFD0 uShellBB, B6, D5, DB)", GetLp1DiffAimCalls, NoSet},
    {"lp1.diffAimMiss", nullptr, 0, T::Fn, 0, 0, false, "lp1", "... of them that moved the aim 300 cm off (a planned miss)", GetLp1DiffAimMiss, NoSet},
    {"lp1.diffAimLp1", nullptr, 0, T::Fn, 0, 0, false, "lp1", "1 = the aim tables hold LP1's per-level values (an LP1 stage is up)", GetLp1DiffAimLp1, NoSet},
    {"lp1.demoSkipKeys", nullptr, 0, T::Fn, 0, 1, true, "lp1", "cut-scene skip keys: 0 = LP1's Esc / pad Start (real LP1 skips on nothing else), 1 = also Enter / Space / pad B ([LP1Test] DemoSkipKeys)", GetLp1DemoSkipKeys, SetLp1DemoSkipKeys},
    {"lp1.demoSkipTest", nullptr, 0, T::Fn, 0, 31, true, "lp1", "test input: skip keys held while set (1 Esc, 2 Enter, 4 Space, 8 pad Start, 16 pad B; 0 = the real keys / pad, which need focus)", GetLp1DemoSkipTest, SetLp1DemoSkipTest},
    {"lp1.demoShadowSoft", nullptr, 0, T::Fn, 0, 1, true, "lp1", "LP1 cut-scenes: 1 = the cast shadow also dims the soft light on people, as in LP1 ([LP1Test] DemoShadowSoft)", GetLp1DemoShadowSoft, SetLp1DemoShadowSoft},
    {"lp1.demoShadowTwins", nullptr, 0, T::Fn, 0, 0, false, "lp1", "shaders with an LP1 shadow twin (negative: so many got none)", GetLp1DemoShadowTwins, NoSet},
    {"lp1.shadowClean", nullptr, 0, T::Fn, 0, 1, true, "lp1", "shadow passes start from LP2's default state, so hair and fur keep their shadow in every frame ([LP1Test] ShadowClean; 0 = LP2)", GetLp1ShadowClean, SetLp1ShadowClean},
    {"lp1.shadowCleaned", nullptr, 0, T::Fn, 0, 0, false, "lp1", "shadow passes that had another job's leftover state so far", GetLp1ShadowCleaned, NoSet},
    {"lp1.demoSkips", nullptr, 0, T::Fn, 0, 0, false, "lp1", "LP1 cut-scenes skipped so far (any way)", GetLp1DemoSkips, NoSet},
    {"lp1.diffAimTable", nullptr, 0, T::Fn, 0, 0, false, "lp1", "aim threshold now (rand & 15 above it = miss): LP1 Easy 4, Normal 8, Hard 12, Extreme 16", GetLp1DiffAimTable, NoSet},
    // Hint 2026-11-24: LP1's hint screens
    {"lp1.hint", nullptr, 0, T::Fn, 1, 9, true, "lp1", "LP1 hint page on screen (-1 none); write N = show page N (test, no flags; shows when the game may stop)", GetLp1Hint, SetLp1Hint},
    {"lp1.hintClose", nullptr, 0, T::Fn, 1, 1, true, "lp1", "write 1 = close the LP1 hint page (as A / Enter)", GetLp1HintClose, SetLp1HintClose},
    {"lp1.hintState", nullptr, 0, T::Fn, 0, 3, false, "lp1", "LP1 hint screen: 0 idle, 1 LP1's delay, 2 up (game held), 3 closing (0.33 s)", GetLp1HintState, NoSet},
    {"lp1.hintShown", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "LP1 hint pages shown since the start", GetLp1HintShown, NoSet},
    {"lp1.hintQueued", nullptr, 0, T::Fn, 0, 99, false, "lp1", "LP1 hint pages waiting (cut-scene, pause menu, LP1's delay)", GetLp1HintQueued, NoSet},
    {"lp1.hintUpSeconds", nullptr, 0, T::Fn, -1, 1e9, false, "lp1", "how long the last LP1 hint page was up (s, -1 none yet)", GetLp1HintUp, NoSet},
    {"lp1.hintCoop", nullptr, 0, T::Fn, -1, 1, true, "lp1", "read: LP1 hints run in co-op mode now (online or 2+ humans); write -1 auto, 0 never, 1 always (test the co-op card alone)", GetLp1HintCoop, SetLp1HintCoop},
    {"lp1.hintCoopCard", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = the LP1 hint page on screen is a co-op card (local, no pause, no hold, input to the game)", GetLp1HintCoopCard, NoSet},
    {"ui.capturing", nullptr, 0, T::Fn, 0, 1, false, "ui", "1 = our UI takes the keyboard / mouse / pad from the game now (menus, solo LP1 hint pages)", GetUiCapturing, NoSet},
    {"lp1.humans", nullptr, 0, T::Fn, 0, 16, false, "lp1", "human players (sGameManager mPlayerNum - sNetRuleMediator aiSlot)", GetLp1HintHumans, NoSet},
    // Flow 2026-11-24: LP1's InterMission screen, the flow between missions, the LP1 AI partners host rule
    {"ui.intermission", nullptr, 0, T::Fn, 0, 11, true, "ui", "LP1 InterMission screen: read = mission shown (0 = not up); write N = show mission N's (test, no mission behind it), 0 = close it (the test one, or a real one without START: no load, the stage plays on; Warp2 2026-12-03) (Flow 2026-11-24)", GetUiIm, SetUiIm},
    {"ui.intermissiontyped", nullptr, 0, T::Fn, 1, 1, true, "ui", "1 = the briefing text is all on screen; write 1 = show all now (as the first press)", GetUiImTyped, SetUiImShowAll},
    {"ui.intermissionsince", nullptr, 0, T::Fn, -1, 1e9, false, "ui", "seconds the InterMission screen has been up (-1 not up)", GetUiImSince, NoSet},
    {"ui.intermissionlast", nullptr, 0, T::Fn, 0, 11, false, "ui", "the last mission whose InterMission screen showed (0 none yet)", GetUiImLast, NoSet},
    {"ui.intermissionstart", nullptr, 0, T::Fn, 1, 1, true, "level", "START MISSION on the InterMission screen (loads the next mission)", GetUiIm, SetUiImStart},
    {"lp1.flowbusy", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = LP1's flow runs a clear (closing demos / InterMission screen / loading the next mission)", GetLp1FlowBusy, NoSet},
    {"lp1.partners", nullptr, 0, T::Fn, 0, 1, true, "lp1", "host rule [Rules] Lp1Partners: AI partners on LP1 stages (0 off = Wayne alone, default; 1 on); applies at the next stage load", GetLp1Partners, SetLp1Partners},
    {"rules.keepPartners", nullptr, 0, T::Fn, 0, 1, true, "lp1", "[Rules] KeepPartners: a start from the title has LP2's three AI partner slots again after LP2's campaign menu emptied them (Turbo3 2026-12-24; this run only)", GetKeepPartners, SetKeepPartners},
    {"lp1.lobbyDropsStage", nullptr, 0, T::Fn, 0, 1, true, "lp1", "[LP1Test] LobbyDropsStage: arriving in LP2's campaign menu after a failed mission drops the LP1 stage's tables (Turbo3 2026-12-24; this run only)", GetLobbyDrops, SetLobbyDrops},
    {"lp1.tables", nullptr, 0, T::Fn, 0, 1, false, "lp1", "read: an LP1 stage's tables are loaded", GetLp1Tables, nullptr},
    {"lp1.partnersmade", nullptr, 0, T::Fn, -1, 16, false, "lp1", "AI partners the last area set-up built (sGameManager +0x50188; -1 none seen)", GetLp1PartnersMade, NoSet},
    {"lp1.squaddrops", nullptr, 0, T::Fn, 0, 1, true, "lp1", "host rule [Rules] SquadDrops: what a dead LP1 squad soldier leaves (1 On = his MG + grenades as pickups, default; 0 LP1 = gone with the body at 2.27 s)", GetLp1SquadDrops, SetLp1SquadDrops},
    {"lp1.squaddropped", nullptr, 0, T::Fn, 0, 1e6, false, "lp1", "squad weapons dropped as pickups by the SquadDrops rule since the start", GetLp1SquadDropped, NoSet},
    // Supplier 2026-11-26: the T-ENG SUPPLIER host rule (teng_supplier.cpp)
    {"teng.supplier", nullptr, 0, T::Fn, 0, 1, true, "player", "host rule [Rules] TEngSupplier: players carry LP2's T-ENG Supplier (1 On, default; 0 Off = none at spawn / respawn, taken away mid-game)", GetSup_supplier, SetTengSupplier},
    {"teng.supplierSlot", nullptr, 0, T::Fn, -2, 7, false, "player", "the slot your T-ENG Supplier is in (5 stowed, 1 in hand; -1 none, -2 not in gameplay)", GetSup_supplierSlot, NoSet},
    {"teng.supplierBlocked", nullptr, 0, T::Fn, 0, 1e6, false, "player", "spawns (level start / restart) made without the supplier by the rule", GetSup_supplierBlocked, NoSet},
    {"teng.supplierRetired", nullptr, 0, T::Fn, 0, 1e6, false, "player", "respawns whose carried-over supplier the rule removed", GetSup_supplierRetired, NoSet},
    {"teng.supplierRemoved", nullptr, 0, T::Fn, 0, 1e6, false, "player", "suppliers taken from you mid-game (rule turned Off)", GetSup_supplierRemoved, NoSet},
    {"teng.supplierGiven", nullptr, 0, T::Fn, 0, 1e6, false, "player", "suppliers given back (rule turned On: at once or at a respawn)", GetSup_supplierGiven, NoSet},
    {"teng.supplierPending", nullptr, 0, T::Fn, 0, 1, false, "player", "1 = a rule change waits to be applied to you (supplier in your hand, not standing, or not in gameplay)", GetSup_supplierPending, NoSet},
    // Loadout1 2026-12-08: LP1's start loadout on LP1 stages (lp1\lp1_loadout.cpp)
    {"lp1.loadoutRule", nullptr, 0, T::Fn, 0, 1, true, "lp1", "host rule [Rules] Loadout: 1 Game (default: LP1 stages give LP1's start set at a mission start / Retry, carried across stages) / 0 Custom (LP2's spawn + LOADOUTS picks)", GetLp1Loadout_rule, SetLp1LoadoutRule},
    {"lp1.loadoutApplied", nullptr, 0, T::Fn, 0, 1e6, false, "lp1", "LP1 loadouts applied to you since this LP1 stage loaded (0 = LP2's spawn as it is)", GetLp1Loadout_applied, NoSet},
    {"lp1.loadoutApplies", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "LP1 loadouts applied since the start", GetLp1Loadout_applies, NoSet},
    {"lp1.loadoutKeep", nullptr, 0, T::Fn, 0, 1, false, "lp1", "host rule [Rules] KeepWeapons (Roar6): 1 On = an LP1 mission start keeps what you carried out of the mission before; a Retry / restart gives that set again", GetLp1Loadout_keep, NoSet},
    {"lp1.loadoutKept", nullptr, 0, T::Fn, -1, 99, false, "lp1", "KEEP WEAPONS: the mission whose start set LPCStats.ini [KeepWeapons] holds for you (-1 none)", GetLp1Loadout_kept, NoSet},
    {"lp1.loadoutCarry", nullptr, 0, T::Fn, 0, 1, false, "lp1", "KEEP WEAPONS: 1 = you left a cleared mission's last stage and what you carried waits for the next mission's start", GetLp1Loadout_carry, NoSet},
    {"lp1.loadoutRespawns", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Roar7: LP2 respawns (co-op / Lp1Continue=0) given the Retry's set (KEEP WEAPONS: the kept set; else LP1's start set)", GetLp1Loadout_respawns, NoSet},
    {"lp1.loadoutPending", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = this load's LP1 loadout waits for your body to stand", GetLp1Loadout_pending, NoSet},
    {"lp1.pickupMgRounds", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "MG rounds taken off what players carry on LP1 stages (aArea_1_08 kept them: endless MG) since the start", GetLp1PickupMg, NoSet},
    {"lp1.pickupOffers", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "same-weapon pickup tests answered yes by LP1's rule (carried < max) on LP1 stages since the start", GetLp1PickupOffers, NoSet},
    {"lp1.pickupGrenades", nullptr, 0, T::Fn, 0, 1e6, false, "lp1", "uWp08 grenade pickups made as uWp15 on LP1 stages since the start", GetLp1PickupGrenades, NoSet},
    {"lp1.basemapSwaps", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "material slots given LP1's per-placement base map (snowy wrecks, drum colours, target-mark letters) since the start", GetLp1BasemapSwaps, NoSet},
    {"lp1.basemapUnits", nullptr, 0, T::Fn, 0, 1e6, false, "lp1", "units of this LP1 stage matched to a basemaps.txt line in the last scan", GetLp1BasemapUnits, NoSet},
    {"lp1.pickupSolid", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "draws of target marks (and ground weapons with [LP1Test] PickupSolid=1) made solid on LP1 stages (LP2 fades them near the camera) since the start", GetLp1PickupSolid, NoSet},
    {"lp1.pickupHud", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = the HUD's 1_08 infinity sign is off for the MG (LP1 stage up; lp1_pickups.cpp)", GetLp1PickupHud, NoSet},
    {"lp1.wp03", nullptr, 0, T::Fn, 0, 1, false, "lp1", "[LP1Test] EnergyGun: 1 = LP1's energy gun pickups are LP2's own uWp03 (Capcom's port), 0 = stand-in uWp34 (lp1_wp03.cpp)", GetLp1Wp03On, NoSet},
    {"lp1.wp03Patched", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = spawnWp's model-3 patch is in (lp1_wp03.cpp)", GetLp1Wp03Patched, NoSet},
    {"lp1.wp03Tables", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = LP1's energy gun tables are in LP2's uWp03 / uShell04 data (lp1_wp03.cpp)", GetLp1Wp03Tables, NoSet},
    {"lp1.wp03Locks", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "energy gun lock-ons (new target picked by LP1's search) since the start", GetLp1Wp03Locks, NoSet},
    {"lp1.wp03Fires", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "energy gun shots (uWp03 fire) since the start", GetLp1Wp03Fires, NoSet},
    {"lp1.wp03Dry", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "energy gun releases with no T-ENG (LP1: no shot) since the start", GetLp1Wp03Dry, NoSet},
    {"lp1.wp03Costs", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "energy gun shots that cost T-ENG (LP1: 2 / 12) since the start", GetLp1Wp03Costs, NoSet},
    {"lp1.wp03LastCost", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "T-ENG the last energy gun shot cost", GetLp1Wp03LastCost, NoSet},
    {"lp1.wp03Pinned", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = uWp03's archive is kept resident (a carried energy gun survives stage changes)", GetLp1Wp03Pinned, NoSet},
    {"lp1.wp03Water", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "energy gun shell hits in water (EF_WATER 0x1C) since the start", GetLp1Wp03Water, NoSet},
    {"lp1.wp03Lp1Gun", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = the next LP1 stage load places LP1's energy gun as uWp03; 0 = as LP2's plasma gun uWp32 variant 2 (EnergyGun=0 or ARSENAL LP2 only)", GetLp1Wp03Lp1Gun, NoSet},
    {"lp1.wp03Fx", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "LP1 energy gun effects made (charge, shot, shell trail, hit) since the start", GetLp1Wp03Fx, NoSet},
    {"lp1.wp03Se", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "LP1 energy gun SEs played (WP_0300 / SH_0403) since the start", GetLp1Wp03Se, NoSet},
    {"lp1.bandero", nullptr, 0, T::Fn, 0, 1, false, "lp1", "[LP1Test] Bandero: 1 = Bandero's pistol (uWp0C variant 0x0B) is on (lp1_bandero.cpp)", GetBanderoOn, NoSet},
    {"lp1.banderoAdopted", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "uWp0C units made Bandero's pistol (rows, model) since the start", GetBanderoAdopted, NoSet},
    {"lp1.banderoFires", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Bandero's pistol shots (uWp0C::vfunc_356 on a variant 0x0B unit) since the start", GetBanderoFires, NoSet},
    {"lp1.banderoSpent", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "rounds taken off Bandero's carried stock after LP2's spend (model 0x0C never spends them) since the start", GetBanderoSpent, NoSet},
    {"lp1.banderoFlash", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Bandero's pistol shots fired without LP2's muzzle flash (suppressed; [LP1Test] BanderoFlash=1 keeps it) since the start", GetBanderoFlash, NoSet},
    {"lp1.banderoCarry", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "cPlayer record slots set to 0x040C000B (Bandero's pistol carried to the next spawn) since the start", GetBanderoCarry, NoSet},
    {"lp1.banderoShells", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Bandero's pistol shells made with its own hit rows since the start", GetBanderoShells, NoSet},
    {"lp1.banderoSe", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "suppressed shot SEs played (lpc\\voice\\sound\\WP_0B_SUPP) since the start", GetBanderoSe, NoSet},
    {"lp1.banderoModels", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "setModel calls with lpc\\wp\\wp0b\\wp0b since the start", GetBanderoModels, NoSet},
    {"lp1.banderoModel", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = lpc\\wp\\wp0b\\wp0b loaded (lp1_bandero.py ran)", GetBanderoModel, NoSet},
    {"lp1.banderoBank", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = the suppressed shot bank WP_0B_SUPP loaded", GetBanderoBank, NoSet},
    {"lp1.banderoAllowed", nullptr, 0, T::Fn, 0, 1, false, "lp1", "1 = host rule ARSENAL lets Bandero's pistol in (not LP2 only)", GetBanderoAllowed, NoSet},
    {"lp1.banderoDamage", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Bandero's shot damage (its WP0C_HM_BULLET copy, +0x00; 0 = not built yet)", GetBanderoDamage, NoSet},
    {"lp1.banderoMagazine", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "Bandero's magazine size (its parameter row +0x32; 0 = not built yet)", GetBanderoMagazine, NoSet},
    {"lp1.wp03Lp2Fx", nullptr, 0, T::Fn, 0, 1e9, false, "lp1", "LP2 effect requests of uWp03 / uShell04 replaced by LP1's since the start", GetLp1Wp03Lp2Fx, NoSet},
    {"hud.handColor", nullptr, 0, T::Fn, 0, 255, false, "ui", "the hand weapon slot colour LP2's weapon panel feed gives the HUDs (cockpit +0x97; 6 = unlimited: infinity sign)", GetHudHandColor, NoSet},
    {"hud.handCount", nullptr, 0, T::Fn, -1, 1e6, false, "ui", "the hand weapon rounds both HUDs show (cockpit +0xA0)", GetHudHandCount, NoSet},
    {"hud.leftCount", nullptr, 0, T::Fn, -1, 1e6, false, "ui", "the grenade number both HUDs show (left slot, cockpit +0xB4)", GetHudLeftCount, NoSet},
    {"lp1.loadoutThrows", nullptr, 0, T::Fn, -1, 1000, false, "lp1", "hand grenades you can still throw (weapon count / cost per throw, rounded up; -1 = none carried)", GetLp1Loadout_throws, NoSet},
    {"ui.lp2screens", nullptr, 0, T::Fn, 0, 1, false, "ui", "1 = LP2's own results scene without our Action Report over it (its old Flash screens would show)", GetUiLp2Screens, NoSet},
    {"ui.resultsstate", nullptr, 0, T::Fn, -1, 1e9, false, "ui", "aCampaignResult flow: state | sub-state << 8 | inner state << 16, -1 not in the results scene", GetUiResultsState, NoSet},
    {"ui.hint", nullptr, 0, T::Fn, 0, 20, true, "ui", "show LP2 message post N (0..20) as our hint card (needs [UI] NewHints=1); read = card on screen (-1 none)", GetUiHint, SetUiHint},
    {"ui.failed", nullptr, 0, T::Fn, 0, 1, true, "level", "read: our mission-failed screen is up; write 1 = LP2's own game-over request (test)", GetUiFailed, SetUiFailTest},
    {"ui.lp1continue", nullptr, 0, T::Fn, 0, 6, true, "level", "LP1 death screen phase: 0 none, 1 dying (2.3 s), 2 MISSION FAILED, 3 confirm, 4 fade out, 5 loading, 6 fade in; write 1 Retry / 2 Restart / 3 Quit (confirmed) (Continue 2026-11-25)", GetUiLp1Cont, SetUiLp1Cont},
    {"ui.lp1continuesel", nullptr, 0, T::Fn, 0, 2, false, "level", "LP1 death screen: the row selected (0 Retry, 1 Restart, 2 Quit)", GetUiLp1ContSel, NoSet},
    {"ui.lp1continuescreen", nullptr, 0, T::Fn, -1, 1e9, false, "level", "last LP1 death: seconds from the death to the screen (-1 none yet)", GetUiLp1ContScreen, NoSet},
    {"ui.lp1continuecontrol", nullptr, 0, T::Fn, -1, 1e9, false, "level", "last LP1 death: seconds from the pick to control again", GetUiLp1ContControl, NoSet},
    {"ui.lp1continuetotal", nullptr, 0, T::Fn, -1, 1e9, false, "level", "last LP1 death: seconds from the death to control again", GetUiLp1ContTotal, NoSet},
    {"ui.failsel", nullptr, 0, T::Fn, 0, 2, true, "level", "mission-failed screen pick: 0 restart checkpoint, 1 restart mission, 2 quit to menu", GetUiFailed, SetUiFailSel},
    {"ui.action", nullptr, 0, T::Fn, 1, 4, true, "level", "pause menu action without the confirm: 1 resume 2 restart checkpoint 3 restart mission 4 quit to menu", GetUiAction, SetUiAction},
    {"ui.paused", nullptr, 0, T::Fn, 0, 0, false, "ui", "the game is paused by our menu (LP2's pause 0x00F29700 called)", GetUiPaused, NoSet},
    {"ui.kills", nullptr, 0, T::Fn, 0, 0, false, "ui", "your kills this chapter (our counter)", GetUiKills, NoSet},
    {"ui.deaths", nullptr, 0, T::Fn, 0, 0, false, "ui", "your deaths this chapter (our counter)", GetUiDeaths, NoSet},
    {"ui.partnerKills", nullptr, 0, T::Fn, 0, 0, false, "ui", "AI partners' kills this chapter (our counter)", GetUiPartnerKills, NoSet},
    {"area.exitSafe", nullptr, 0, T::Fn, 0, 1, true, "main", "[General] AreaExitSafe: a deleted area scheduler leaves its owner's list, no call into freed memory (this run only)", GetAreaExitSafe, AreaExitDoorSet},
    {"area.exits", nullptr, 0, T::Fn, 0, 0, false, "main", "areas left so far (global schedulers deleted)", GetAreaExits, NoSet},
    {"area.exitStale", nullptr, 0, T::Fn, 0, 0, false, "main", "deleted area schedulers still in their owner's list when it goes (0 with AreaExitSafe, 6 per area without)", GetAreaExitStale, NoSet},
    {"engaged.guarded", nullptr, 0, T::Fn, 0, 0, false, "main", "[General] EngagedTargetGuard: engaged enemy thinks that found no target and skipped a tick (LP2 read address 0x1F there)", GetEngagedGuarded, NoSet},
    {"area.exitReused", nullptr, 0, T::Fn, 0, 0, false, "main", "of those: memory used again and saying alive, LP2 crashes there without AreaExitSafe", GetAreaExitReused, NoSet},
    {"area.exitPoison", nullptr, 0, T::Fn, 0, 1, true, "main", "TEST: a deleted area scheduler's memory holds the crash's words until its owner is gone; without AreaExitSafe the next area change crashes", GetAreaExitPoison, AreaExitPoisonSet},
    {"area.exitPoisoned", nullptr, 0, T::Fn, 0, 0, false, "main", "deleted schedulers poisoned so far", GetAreaExitPoisoned, NoSet},
    // Tailor 2026-11-02: loadout & customization (writes need the screen open: custom.open 1 at the title)
    {"custom.open", nullptr, 0, T::Fn, 0, 1, true, "custom", "our loadout screen open (title: menu + room; over the action report: as CHANGE LOADOUT); 0 closes without saving", GetCu_open, SetCu_open},
    {"custom.tab", nullptr, 0, T::Fn, 0, 5, true, "custom", "tab: 0 parts 1 weapons 2 emotes 3 abilities 4 title 5 presets", GetCu_tab, SetCu_tab},
    {"custom.row", nullptr, 0, T::Fn, 0, 9, true, "custom", "highlighted row of the tab", GetCu_row, SetCu_row},
    {"custom.pick", nullptr, 0, T::Fn, 0, 600, true, "custom", "pick choice n of the highlighted row (as a click; locked = refused)", GetCu_pick, SetCu_pick},
    {"custom.colour", nullptr, 0, T::Fn, -1, 1, true, "custom", "parts row: next (+1) / previous (-1) owned colour", GetCu_colour, SetCu_colour},
    {"custom.char", nullptr, 0, T::Fn, 0, 4, true, "custom", "sGameManager +0x50790 current soldier", GetCu_char, SetCu_char},
    {"custom.look", nullptr, 0, T::Fn, 0, 1, true, "custom", "+0x507E4[soldier] which of its 2 looks", GetCu_look, SetCu_look},
    {"custom.part0", nullptr, 0, T::Fn, 0, 255, true, "custom", "head part id of the current look (+0x50794 record byte 0)", GetCu_part0, SetCu_part0},
    {"custom.part1", nullptr, 0, T::Fn, 0, 255, true, "custom", "torso part id (record byte 1)", GetCu_part1, SetCu_part1},
    {"custom.part2", nullptr, 0, T::Fn, 0, 255, true, "custom", "backpack part id (record byte 2)", GetCu_part2, SetCu_part2},
    {"custom.part3", nullptr, 0, T::Fn, 0, 255, true, "custom", "legs part id (record byte 3)", GetCu_part3, SetCu_part3},
    {"custom.wset0", nullptr, 0, T::Fn, 0, 6, true, "custom", "+0x501E0[0] Standard set weapon choice (others: custom.tab/row/pick)", GetCu_wset0, SetCu_wset0},
    {"custom.gren0", nullptr, 0, T::Fn, 0, 4, true, "custom", "+0x501E5[0] Normal grenade choice", GetCu_gren0, SetCu_gren0},
    {"custom.react0", nullptr, 0, T::Fn, 0, 119, true, "custom", "+0x501D8[0] emote slot 1 (reaction id)", GetCu_react0, SetCu_react0},
    {"custom.abil0", nullptr, 0, T::Fn, -1, 41, true, "custom", "+0x501F4[0] ability id (-1 none)", GetCu_abil0, SetCu_abil0},
    {"custom.abil1", nullptr, 0, T::Fn, -1, 41, true, "custom", "+0x501F4[1] ability id (-1 none)", GetCu_abil1, SetCu_abil1},
    {"custom.nick", nullptr, 0, T::Fn, 0x30, 0x224, true, "custom", "+0x5086C title id (MsgNickname)", GetCu_nick, SetCu_nick},
    {"custom.nickShow", nullptr, 0, T::Fn, 0, 1, true, "custom", "+0x5086C bit 15: title shown", GetCu_nickShow, SetCu_nickShow},
    {"custom.campaign", nullptr, 0, T::Fn, 0, 1, true, "custom", "+0x50870 bit 3: your soldier in the campaign (else the story character)", GetCu_campaign, SetCu_campaign},
    {"custom.save", nullptr, 0, T::Fn, 1, 1, true, "custom", "1 = write the fields and ask LP2's save (sPlanetStorage 0x008646C0(3, 0))", GetCu_save, SetCu_save},
    {"custom.saveState", nullptr, 0, T::Fn, 0, 0, false, "custom", "0 idle 1 requested 2 waiting for LP2 3 done 4 failed", GetCu_saveState, NoSet},
    {"custom.storageBusy", nullptr, 0, T::Fn, 0, 0, false, "custom", "sPlanetStorage +0x5A08 (0 = no save/load running)", GetCu_storageBusy, NoSet},
    {"custom.names", nullptr, 0, T::Fn, 0, 0, false, "custom", "LP2's item names are loaded", GetCu_names, NoSet},
    {"custom.dirty", nullptr, 0, T::Fn, 0, 0, false, "custom", "unsaved changes", GetCu_dirty, NoSet},
    {"custom.bandero", nullptr, 0, T::Fn, -2, 1, false, "custom", "Bandero's pistol in the loadout screen's Primary list (built as the screen builds it, open or not): -2 names loading, -1 not listed, 0 listed but locked, 1 selectable", GetCu_bandero, NoSet},
    {"custom.entries", nullptr, 0, T::Fn, 0, 0, false, "custom", "choices in the highlighted row's list", GetCu_entries, NoSet},
    {"custom.emote", nullptr, 0, T::Fn, 0, 7, true, "player", "gameplay: play emote slot 0..7 (LP2's appeal action, as the emote wheel does)", GetCu_emote, SetCu_emote},
    {"custom.wheel", nullptr, 0, T::Fn, 0, 1, true, "player", "emote wheel as if the key were held (1) / released (0: plays the selection)", GetCu_wheel, SetCu_wheel},
    {"custom.loadout", nullptr, 0, T::Fn, 1, 1, true, "player", "gameplay: give your spawn loadout now (primary slot 0, secondary 7, grenades 4), as at a spawn", GetCu_loadout, SetCu_loadout},
    // Keys 2026-11-02: settings pages + KEYBINDS (ui\ui_keys.cpp). Key ids: VK code, 1 / 2 / 4 = left / right / middle
    // mouse, 5 / 6 = Mouse 4 / 5, 256 / 257 = wheel up / down, 0 = none
    {"keys.page", nullptr, 0, T::Fn, 0, 6, true, "ui", "settings page: 0 controls 1 keybinds 2 camera 3 gameplay 4 hud 5 audio 6 display", GetKy_page, SetKy_page},
    {"keys.idx", nullptr, 0, T::Fn, 0, 108, true, "ui", "action for keys.row / keys.cfg / keys.live / keys.ed: LP2 config entry 0..44, or 100 + ours (0 sprint 1 crouch 2 emote wheel 3 scoreboard 4 screenshot 5 photo 6 dev menu 7 first person 8 bug report; Report 2026-11-29: was 0..106)", GetKy_idx, SetKy_idx},
    {"keys.row", nullptr, 0, T::Fn, 1, 1, true, "ui", "write 1 = start rebinding the keys.idx action (KEYBINDS page showing); read = row being rebound (-1 none)", GetKy_row, SetKy_row},
    {"keys.next", nullptr, 0, T::Fn, 1, 257, true, "ui", "test input during a rebind: the next key pressed (key id; 27 = Esc cancels, 8 = Backspace unbinds)", GetKy_row, SetKy_next},
    {"keys.cfg", nullptr, 0, T::Fn, 0, 0, false, "ui", "LP2's key config for keys.idx (sInfoManager +0x68 + 4 idx), as a key id", GetKy_cfg, NoSet},
    {"keys.live", nullptr, 0, T::Fn, 0, 0, false, "ui", "LP2's live key map for keys.idx (sPlanetPad +0xF58 + 16 idx), as a key id", GetKy_live, NoSet},
    {"keys.ed", nullptr, 0, T::Fn, 0, 0, false, "ui", "what the KEYBINDS page shows for keys.idx", GetKy_ed, NoSet},
    {"keys.save", nullptr, 0, T::Fn, 0, 0, false, "ui", "LP2 key save: 0 idle 1 wanted 2 waiting 3 done 4 failed 5 deferred (profile not loaded)", GetKy_save, NoSet},
    {"keys.reset", nullptr, 0, T::Fn, 1, 1, true, "ui", "1 = every key back to the defaults (LP2's and ours)", GetKy_save, SetKy_reset},
    {"keys.sel", nullptr, 0, T::Fn, 0, 99, true, "ui", "settings: the selected row of the page showing (headers refused; scrolls to it)", GetKy_sel, SetKy_sel},  // Expo 2026-11-07
    {"keys.step", nullptr, 0, T::Fn, -1, 1, true, "ui", "settings: -1 / 1 = left / right on the selected row (writes LPC.ini, applies like the menu)", GetKy_step, SetKy_step},  // Expo 2026-11-07
    {"keys.peek", nullptr, 0, T::Fn, 0, 1, true, "ui", "HudScale2: write 1 = hold the full-screen HUD preview key (F / pad Y) on the HUD settings page, 0 = let go; read 1 = the full-screen preview showed last frame", GetKy_peek, SetKy_peek},
    {"keys.layout", nullptr, 0, T::Fn, 0, 2, true, "ui", "HudScale2: the HUD layout screen: write 1 = open (EDIT LAYOUT), 0 = leave without saving, 2 = save and leave; read 1 = open", GetKy_layout, SetKy_layout},
    {"keys.lpick", nullptr, 0, T::Fn, 0, 5, true, "ui", "HudScale2: layout screen: the picked piece (0 life, 1 weapon, 2 battle gauge, 3 squad list, 4 compass, 5 radio)", GetKy_lpick, SetKy_lpick},
    {"keys.lmove", nullptr, 0, T::Fn, 0, 19999999, true, "ui", "HudScale2: layout screen: move the picked piece by (dx+1000)*10000 + (dy+1000), in 1/1000 of the screen height", GetKy_lmove, SetKy_lmove},
    {"keys.lsize", nullptr, 0, T::Fn, -20, 20, true, "ui", "HudScale2: layout screen: size steps (5 %) for the picked piece's group", GetKy_lsize, SetKy_lsize},
    {"keys.lreset", nullptr, 0, T::Fn, 1, 2, true, "ui", "HudScale2: layout screen: 1 = reset the picked piece, 2 = reset all", GetKy_lreset, SetKy_lreset},
    {"keys.dump", nullptr, 0, T::Fn, 1, 1, true, "ui", "1 = log LP2's 45 key entries (config, live map, LP2's names) and ours to LPC.log", GetKy_save, SetKy_dump},
    // Gate 2026-11-06: background copies (dev\bgcopy.cpp, notes\door.md "Background copies: input and focus")
    {"input.gated", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = real keyboard / mouse / pad input is being dropped now ([Dev] BackgroundInput=0 and another program is in front, or in front without a click into it)", GetBg_gated, NoSet},
    {"input.front", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = this copy's window is the foreground window", GetBg_front, NoSet},
    {"input.backgroundInput", nullptr, 0, T::Fn, 0, 0, false, "input", "[Dev] BackgroundInput (1 = read input in the background as before, 0 = gate it)", GetBg_backgroundInput, NoSet},
    {"input.noActivate", nullptr, 0, T::Fn, 0, 0, false, "input", "[Dev] NoActivate: 0 off, 1 on (focus grabs refused), 2 on and the hand-back guard still running ([Dev] NoActivateGuard s)", GetBg_noActivate, NoSet},
    {"input.droppedMouse", nullptr, 0, T::Fn, 0, 0, false, "input", "DirectInput mouse reads / event batches with real movement or buttons that were dropped", GetBg_droppedMouse, NoSet},
    {"input.droppedKeys", nullptr, 0, T::Fn, 0, 0, false, "input", "keyboard reads with keys held that were dropped (DirectInput, GetAsyncKeyState, GetKeyState, GetKeyboardState)", GetBg_droppedKeys, NoSet},
    {"input.droppedPad", nullptr, 0, T::Fn, 0, 0, false, "input", "XInputGetState reads with real buttons / sticks / triggers that were zeroed", GetBg_droppedPad, NoSet},
    {"input.droppedRumble", nullptr, 0, T::Fn, 0, 0, false, "input", "XInputSetState rumble requests dropped", GetBg_droppedRumble, NoSet},
    {"input.blockedCursor", nullptr, 0, T::Fn, 0, 0, false, "input", "ClipCursor / SetCursorPos / ShowCursor / SetCursor calls held back while in the background", GetBg_blockedCursor, NoSet},
    {"input.blockedClip", nullptr, 0, T::Fn, 0, 0, false, "input", "of those: ClipCursor(rect) (sMouse::vfunc_06 0x00693320 every frame while LP2 thinks it is active: it would trap the mouse in the copy)", GetBg_blockedClip, NoSet},
    {"input.blockedCursorPos", nullptr, 0, T::Fn, 0, 0, false, "input", "of those: SetCursorPos (0x00693040, called by sPlanetPad::vfunc_06: it would move the mouse)", GetBg_blockedCursorPos, NoSet},
    {"input.blockedHide", nullptr, 0, T::Fn, 0, 0, false, "input", "of those: ShowCursor(FALSE)", GetBg_blockedHide, NoSet},
    {"input.blockedFocus", nullptr, 0, T::Fn, 0, 0, false, "input", "SetForegroundWindow / SetActiveWindow / AttachThreadInput / activating ShowWindow / SPI calls refused", GetBg_blockedFocus, NoSet},
    {"input.handBacks", nullptr, 0, T::Fn, 0, 0, false, "input", "times the window became active without a click during the guard time and gave the foreground back", GetBg_handBacks, NoSet},
    {"input.activations", nullptr, 0, T::Fn, 0, 0, false, "input", "times the window became active", GetBg_activations, NoSet},
    {"input.clickActivations", nullptr, 0, T::Fn, 0, 0, false, "input", "of those, by the user: a click, Alt+Tab, Task View or the taskbar (allowed)", GetBg_clickActivations, NoSet},
    {"input.xinputHooked", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = the XInput hooks are in (XInputSetState; XInputGetState is ui_input.cpp's)", GetBg_xinputHooked, NoSet},
    {"input.sinks", nullptr, 0, T::Fn, 0, 0, false, "input", "times the window was found above the window in front and sent to the bottom of the z-order", GetBg_sinks, NoSet},
    {"input.armed", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = clicked into since it came to the front (only then does a copy in front read input; NoActivate=1)", GetBg_armed, NoSet},
    {"input.selfTest", nullptr, 0, T::Fn, 1, 1, true, "input", "write 1 (copy in the background) = feed fake mouse / keys / pad / cursor calls through the gate; read = bits passed, 0xFF all (LPC.log line), -1 not run", GetBg_selfTest, SetBg_selfTest},
    {"input.yieldFps", nullptr, 0, T::Fn, 0, 0, false, "input", "Smooth 2026-11-06: the frame cap this copy runs at because Chris's game\\LP2 runs ([Dev] YieldFps, default 60); 0 = none", GetBg_yieldFps, NoSet},
    {"input.chrisRunning", nullptr, 0, T::Fn, 0, 0, false, "input", "Smooth 2026-11-06: 1 = Chris's game (the un-renamed sPlanetMain mutex) is running", GetBg_chrisRunning, NoSet},
    {"input.hidden", nullptr, 0, T::Fn, 0, 0, false, "input", "Guard2 2026-11-24: 1 = the window is a tool window that never activates ([Dev] HideWindow=1): not in Alt+Tab / taskbar, kept at the bottom of the z-order", GetBg_hidden, NoSet},
    {"input.raisesBlocked", nullptr, 0, T::Fn, 0, 0, false, "input", "Guard2 2026-11-24: z-order changes of the window that were sent to the bottom instead (HideWindow=1)", GetBg_raisesBlocked, NoSet},
    {"input.hangReports", nullptr, 0, T::Fn, 0, 0, false, "input", "Guard2 2026-11-24: hang reports written (no frame for [Dev] HangReport s: crash\\<time>-hang.txt + .dmp)", GetBg_hangReports, NoSet},
    {"d3d.hooked", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen16 2026-12-03: ID3D11Device methods hooked by d3d11hooks.cpp (one MinHook each; hdr16 / spike watch add layers)", GetD3_hooked, NoSet},
    {"d3d.hookFailed", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen16 2026-12-03: device methods whose hook failed (LPC.log ERROR; their layers stay idle); should be 0", GetD3_hookFailed, NoSet},
    {"d3d.tex2dLayers", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen16 2026-12-03: layers on CreateTexture2D (hdr16 + spike watch = 2)", GetD3_tex2dLayers, NoSet},
    {"d3d.srvLayers", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen16 2026-12-03: layers on CreateShaderResourceView (hdr16 + spike watch = 2)", GetD3_srvLayers, NoSet},
    {"hdr16.on", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen15 2026-12-03: 1 = [Display] HdrFloat16 layers are in (R11G11B10_FLOAT scene targets become R16G16B16A16_FLOAT)", GetH16_on, NoSet},
    {"hdr16.textures", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen15 2026-12-03: textures created as R16G16B16A16_FLOAT instead of R11G11B10_FLOAT", GetH16_textures, NoSet},
    {"hdr16.views", nullptr, 0, T::Fn, 0, 0, false, "d3d", "Lumen15 2026-12-03: SRV / RTV / UAV descs moved to R16G16B16A16_FLOAT with their texture", GetH16_views, NoSet},
    {"lm7.on", nullptr, 0, T::Fn, 0, 1, true, "lp1", "Look7 2026-12-22: 1 = LP1 stages load their lightmaps as BC7 (lp1_lm7.cpp, [LP1Look] SmoothLightmaps); write 0 / 1, counts from the next stage load on", GetLm7_on, SetLm7_on},
    {"lm7.hits", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Look7 2026-12-22: lightmap requests sent to their BC7 twin", GetLm7_hits, NoSet},
    {"lm7.lines", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Look7 2026-12-22: lightmaps with a BC7 twin (lpc\\lm7\\*.txt)", GetLm7_lines, NoSet},
    {"lm7.failed", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Look9 2026-12-23: light maps whose table line or BC7 file was missing since the start (each also in LPC.log)", GetLm7_failed, NoSet},
    {"sea.on", nullptr, 0, T::Fn, 0, 1, true, "lp1", "Look7 2026-12-22: 1 = LP1's water shader draws this stage's sea (lp1_sea.cpp, [LP1Look] SeaShader); write 0 / 1 (live; also reads env\\sea.txt again)", GetSea_on, SetSea_on},
    {"sea.draws", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Look7 2026-12-22: sea draws done with LP1's water shader", GetSea_draws, NoSet},
    {"sea.gpuMs", nullptr, 0, T::Fn, 0, 0, false, "lp1", "Look9 2026-12-24: what the sea costs on the graphics card, ms (median of its last 64 draws; the first read starts measuring and gives -1)", GetSea_gpuMs, NoSet},
    {"locks.healed", nullptr, 0, T::Fn, 0, 0, false, "locks", "Hang 2026-11-25: LP2 sound / resource locks a faulting guarded call left held and we gave back (each one would have frozen the game)", GetLk_healed, NoSet},
    {"locks.faults", nullptr, 0, T::Fn, 0, 0, false, "locks", "Hang 2026-11-25: exceptions caught in guarded LP2 sound / resource calls (lp1 voice / demo)", GetLk_faults, NoSet},
    {"locks.heldIdle", nullptr, 0, T::Fn, 0, 0, false, "locks", "Hang 2026-11-25: locks found still held by the game thread between frames (a leak from an unguarded path; LPC.log WARNING)", GetLk_heldIdle, NoSet},
    {"soundloop.active", nullptr, 0, T::Fn, 0, 0, false, "sound", "Loop 2026-11-29: SE voices of our LP1 one-shot banks (lpc\\<stage>\\sound\\unit, lpc\\voice) playing now", GetSl_active, NoSet},
    {"soundloop.overruns", nullptr, 0, T::Fn, 0, 0, false, "sound", "Loop 2026-11-29: voices of those banks that played 0.5 s past their wave's end without being held or asked again (door event sound_overrun); should stay 0", GetSl_overruns, NoSet},
    {"soundloop.stopped", nullptr, 0, T::Fn, 0, 0, false, "sound", "Loop 2026-11-29: of those, stops the guard sent (sSound::stopSe)", GetSl_stopped, NoSet},
    {"soundloop.held", nullptr, 0, T::Fn, 0, 0, false, "sound", "Loop 2026-11-29: loops we hold on purpose now (WP_0000 14 while a human is on the wire)", GetSl_held, NoSet},
    {"soundloop.worst", nullptr, 0, T::Fn, 0, 0, false, "sound", "Loop 2026-11-29: the most seconds any voice played past its wave's end + 0.5 s (since start / reset)", GetSl_worst, NoSet},
    {"soundloop.guard", nullptr, 0, T::Fn, 0, 1, true, "sound", "Loop 2026-11-29: 1 = overrunning voices are stopped ([LP1Test] SoundLoopGuard), 0 = watch only", GetSl_guard, SetSl_guard},
    {"soundloop.reset", nullptr, 0, T::Fn, 1, 1, true, "sound", "Loop 2026-11-29: write 1 = overruns / stopped / worst back to 0", GetSl_reset, SetSl_reset},
    {"soundloop.dump", nullptr, 0, T::Fn, 1, 1, true, "sound", "Loop 2026-11-29: write 1 = log every SE voice playing now (any bank) with request, owner and age (LPC.log lp1 soundloop: voice)", GetSl_reset, SetSl_dump},
    {"loop.patched", nullptr, 0, T::Fn, 0, 0, false, "time", "Crash4 2026-12-03: 1 = LP2's main loop never waits in GetMessageW (src\\msgloop.cpp, [Window] NonBlockingLoop)", GetMl_patched, NoSet},
    {"loop.phantoms", nullptr, 0, T::Fn, 0, 0, false, "time", "Crash4 2026-12-03: messages PeekMessageW saw that the removing peek did not return (each one was a stall in LP2's own loop: the LP1 warp hangs)", GetMl_phantoms, NoSet},
    {"loop.messages", nullptr, 0, T::Fn, 0, 0, false, "time", "Crash4 2026-12-03: window / thread messages the main loop handed out", GetMl_messages, NoSet},
    {"soundloop.stress", nullptr, 0, T::Fn, 0, 30, true, "sound", "Crash4 2026-12-03: write N = 4 threads note SE requests for N s while the game thread searches / clears (the worker race behind the s111 hang); reads 1 while they run", GetSl_stress, SetSl_stress},
    {"soundloop.stressCalls", nullptr, 0, T::Fn, 0, 0, false, "sound", "Crash4 2026-12-03: requests the last stress run noted", GetSl_stressCalls, NoSet},
    {"soundloop.lastReq", nullptr, 0, T::Fn, 0, 0, false, "sound", "Crash4 2026-12-03: entries in the request table (cleared above 2048)", GetSl_lastReq, NoSet},
    // Mouse 2026-11-07: the cursor owner (mouseclip.cpp, notes\engine\input.md "Cursor owner")
    {"input.confine", nullptr, 0, T::Fn, 0, 1, true, "input", "[Mouse] ConfineCursor: 1 = the cursor is confined to the game window while it is in front (live switch; not saved)", GetMc_confine, SetMc_confine},
    {"input.simulateActive", nullptr, 0, T::Fn, 0, 1, true, "input", "1 = run the clip logic as if this copy were in front, on a virtual clip (input.simClip*): never the real one, never the foreground", GetMc_simulateActive, SetMc_simulateActive},
    {"input.simulateLoss", nullptr, 0, T::Fn, 1, 1, true, "input", "write 1 = the virtual clip is released as if another program / Windows had done it (the next frame must put it back)", GetMc_simulateLoss, SetMc_simulateLoss},
    {"input.clipTest", nullptr, 0, T::Fn, 1, 1, true, "input", "write 1 (copy in the background) = run the owner's logic on the virtual clip with LP2-style calls; read = bits passed, 0xFF all (LPC.log line), -1 not run, -2 refused (in front), -3 ConfineCursor=0", GetMc_clipTest, SetMc_clipTest},
    {"input.clipMode", nullptr, 0, T::Fn, 0, 0, false, "input", "0 released (not in front, real or simulated), 1 gameplay, 2 our menu / UI has the mouse, 3 F11 overlay open, 4 LP2 wants its own cursor (Flash menu)", GetMc_clipMode, NoSet},
    {"input.clipHeld", nullptr, 0, T::Fn, 0, 0, false, "input", "0 no clip of ours, 1 the real cursor is confined by us, 2 the virtual clip (simulateActive) is", GetMc_clipHeld, NoSet},
    {"input.clipOurs", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = the desktop's clip right now (GetClipCursor) is the one we set", GetMc_clipOurs, NoSet},
    {"input.clipBy", nullptr, 0, T::Fn, 0, 0, false, "input", "last clip event: 1 confined 2 put back 3 released 4 replaced by someone else, left alone 5 watchdog released 6 LP2 NULL swallowed 7 LP2 NULL dropped 8 LP2 rect (ours in force) 9 LP2 rect refused 10/11 LP2 rect/NULL passed (ConfineCursor=0) 12-14 simulated confine / put back / release", GetMc_clipBy, NoSet},
    {"input.clipCaller", nullptr, 0, T::Fn, 0, 0, false, "input", "exe return address of the last ClipCursor call (0x0069342E = sMouse::vfunc_06, rect and NULL alike; 0 = not from the exe, e.g. input.clipTest)", GetMc_clipCaller, NoSet},
    {"input.clipLastNull", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = the exe's last ClipCursor call was ClipCursor(NULL), 0 = a rect, -1 none yet", GetMc_clipLastNull, NoSet},
    {"input.clipL", nullptr, 0, T::Fn, 0, 0, false, "input", "the clip the owner wants: the game window's client area in screen coordinates (left)", GetMc_clipL, NoSet},
    {"input.clipT", nullptr, 0, T::Fn, 0, 0, false, "input", "(top)", GetMc_clipT, NoSet},
    {"input.clipR", nullptr, 0, T::Fn, 0, 0, false, "input", "(right, exclusive)", GetMc_clipR, NoSet},
    {"input.clipB", nullptr, 0, T::Fn, 0, 0, false, "input", "(bottom, exclusive)", GetMc_clipB, NoSet},
    {"input.clipNowL", nullptr, 0, T::Fn, 0, 0, false, "input", "the desktop's real clip now (GetClipCursor; the whole virtual screen = not confined) (left)", GetMc_clipNowL, NoSet},
    {"input.clipNowT", nullptr, 0, T::Fn, 0, 0, false, "input", "(top)", GetMc_clipNowT, NoSet},
    {"input.clipNowR", nullptr, 0, T::Fn, 0, 0, false, "input", "(right)", GetMc_clipNowR, NoSet},
    {"input.clipNowB", nullptr, 0, T::Fn, 0, 0, false, "input", "(bottom)", GetMc_clipNowB, NoSet},
    {"input.simClipL", nullptr, 0, T::Fn, 0, 0, false, "input", "the virtual clip (simulateActive) (left)", GetMc_simClipL, NoSet},
    {"input.simClipT", nullptr, 0, T::Fn, 0, 0, false, "input", "(top)", GetMc_simClipT, NoSet},
    {"input.simClipR", nullptr, 0, T::Fn, 0, 0, false, "input", "(right)", GetMc_simClipR, NoSet},
    {"input.simClipB", nullptr, 0, T::Fn, 0, 0, false, "input", "(bottom)", GetMc_simClipB, NoSet},
    {"input.ownerClips", nullptr, 0, T::Fn, 0, 0, false, "input", "times the owner confined the real cursor (gaining the front, window moved)", GetMc_ownerClips, NoSet},
    {"input.ownerReapplies", nullptr, 0, T::Fn, 0, 0, false, "input", "times the real clip had been released / changed by someone else while in front and was put back", GetMc_ownerReapplies, NoSet},
    {"input.ownerReleases", nullptr, 0, T::Fn, 0, 0, false, "input", "times the owner released the real cursor (lost the front, minimised, gated, switched off)", GetMc_ownerReleases, NoSet},
    {"input.watchReleases", nullptr, 0, T::Fn, 0, 0, false, "input", "of those, from the 50 ms watchdog thread (before the next frame)", GetMc_watchReleases, NoSet},
    {"input.foreignLeft", nullptr, 0, T::Fn, 0, 0, false, "input", "releases skipped because the clip in force was no longer ours (another program's)", GetMc_foreignLeft, NoSet},
    {"input.realCalls", nullptr, 0, T::Fn, 0, 0, false, "input", "real ClipCursor calls the owner made (a background copy: must stay 0)", GetMc_realCalls, NoSet},
    {"input.lp2ClipNull", nullptr, 0, T::Fn, 0, 0, false, "input", "the exe's ClipCursor(NULL) calls that reached the owner (sMouse::vfunc_06 every frame when it doesn't clip)", GetMc_lp2ClipNull, NoSet},
    {"input.lp2ClipNullSwallowed", nullptr, 0, T::Fn, 0, 0, false, "input", "of those, swallowed because we confine", GetMc_lp2ClipNullSwallowed, NoSet},
    {"input.lp2ClipNullDropped", nullptr, 0, T::Fn, 0, 0, false, "input", "of those, dropped because nobody here holds a clip (it would release another program's)", GetMc_lp2ClipNullDropped, NoSet},
    {"input.lp2ClipRect", nullptr, 0, T::Fn, 0, 0, false, "input", "the exe's ClipCursor(rect) calls that reached the owner", GetMc_lp2ClipRect, NoSet},
    {"input.lp2ClipRectRefused", nullptr, 0, T::Fn, 0, 0, false, "input", "of those, refused because we don't confine now", GetMc_lp2ClipRectRefused, NoSet},
    {"input.simClips", nullptr, 0, T::Fn, 0, 0, false, "input", "simulated: times confined", GetMc_simClips, NoSet},
    {"input.simReapplies", nullptr, 0, T::Fn, 0, 0, false, "input", "simulated: times put back", GetMc_simReapplies, NoSet},
    {"input.simReleases", nullptr, 0, T::Fn, 0, 0, false, "input", "simulated: times released", GetMc_simReleases, NoSet},
    {"input.showCalls", nullptr, 0, T::Fn, 0, 0, false, "input", "ShowCursor calls that reached Windows from the exe's import (after ui_main / bgcopy)", GetMc_showCalls, NoSet},
    {"input.showLast", nullptr, 0, T::Fn, 0, 0, false, "input", "the last one's argument (1 show, 0 hide; -1 none)", GetMc_showLast, NoSet},
    {"input.showCount", nullptr, 0, T::Fn, 0, 0, false, "input", "its result: the window thread's display count (< 0 = hidden)", GetMc_showCount, NoSet},
    {"input.showCaller", nullptr, 0, T::Fn, 0, 0, false, "input", "its exe caller (0x006933xx = sMouse::vfunc_06; 0 = our own code, e.g. ui_main's window-thread hide)", GetMc_showCaller, NoSet},
    {"input.cursorShowing", nullptr, 0, T::Fn, 0, 0, false, "input", "GetCursorInfo CURSOR_SHOWING (the desktop's cursor, where it is now)", GetMc_cursorShowing, NoSet},
    {"input.cursorInWindow", nullptr, 0, T::Fn, 0, 0, false, "input", "1 = the real cursor is inside the game window's client area", GetMc_cursorInWindow, NoSet},
    {"input.lp2CursorWanted", nullptr, 0, T::Fn, 0, 0, false, "input", "sPlanetMouse +0x28: LP2 wants its cursor (menus; set by sPlanetPad::vfunc_06 0x00861F20)", GetMc_lp2CursorWanted, NoSet},
    {"input.lp2ClipWanted", nullptr, 0, T::Fn, 0, 0, false, "input", "sPlanetMouse +0x29: LP2 would clip itself (= lp2Active && lp2LimitWindow, sPlanetMouse::vfunc_06 0x00856B30)", GetMc_lp2ClipWanted, NoSet},
    {"input.lp2Active", nullptr, 0, T::Fn, 0, 0, false, "input", "sApp +0x20: LP2's window-active byte (WM_ACTIVATEAPP)", GetMc_lp2Active, NoSet},
    {"input.lp2LimitWindow", nullptr, 0, T::Fn, 0, 0, false, "input", "sPlanetMain mIsMouseMoveLimitWindow +0x14896: 0 in aLogo / aPowerOn / aTitle / aGuide (LP2 releases the clip every frame there), 1 in gameplay areas or sRender +0x21", GetMc_lp2LimitWindow, NoSet},
};
#undef FEEL
#undef CFG

const Field* Find(const std::string& name) {
    for (auto& f : kFields) if (!_stricmp(f.name, name.c_str())) return &f;
    return nullptr;
}

const char* TypeName(T t) {
    switch (t) {
    case T::F32: return "f32";
    case T::I32: return "i32";
    case T::U32: return "u32";
    case T::U8: return "u8";
    case T::B8: return "bool";
    case T::Vec3: return "vec3";
    case T::Fn: return "number";
    }
    return "?";
}
int TypeSize(T t) {
    switch (t) {
    case T::F32: case T::I32: case T::U32: return 4;
    case T::U8: case T::B8: return 1;
    case T::Vec3: return 12;
    default: return 0;
    }
}
bool ParseType(const std::string& s, T* t) {
    std::string l = Lower(s);
    if (l == "f32" || l == "float") *t = T::F32;
    else if (l == "i32" || l == "int") *t = T::I32;
    else if (l == "u32" || l == "hex") *t = T::U32;
    else if (l == "u8" || l == "byte") *t = T::U8;
    else if (l == "bool" || l == "b8") *t = T::B8;
    else if (l == "vec3") *t = T::Vec3;
    else return false;
    return true;
}

bool ReadBytes(const void* p, void* out, int n) {
    __try { memcpy(out, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteBytes(void* p, const void* in, int n) {
    __try { memcpy(p, in, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

Json ValueJson(T t, const uint8_t* b) {
    switch (t) {
    case T::F32: return Json((double)*(const float*)b);
    case T::I32: return Json(*(const int32_t*)b);
    case T::U32: return Json((unsigned long)*(const uint32_t*)b);
    case T::U8: return Json((unsigned)b[0]);
    case T::B8: return Json(b[0] != 0);
    case T::Vec3: {
        Json a = Json::Array();
        for (int i = 0; i < 3; i++) a.push(Json((double)((const float*)b)[i]));
        return a;
    }
    default: return Json();
    }
}
std::string ValueText(T t, const uint8_t* b) {
    char s[96];
    switch (t) {
    case T::F32: _snprintf_s(s, _TRUNCATE, "%g", *(const float*)b); break;
    case T::I32: _snprintf_s(s, _TRUNCATE, "%d", *(const int32_t*)b); break;
    case T::U32: _snprintf_s(s, _TRUNCATE, "0x%08X", *(const uint32_t*)b); break;
    case T::U8: _snprintf_s(s, _TRUNCATE, "%u", b[0]); break;
    case T::B8: _snprintf_s(s, _TRUNCATE, "%d", b[0] != 0); break;
    case T::Vec3: _snprintf_s(s, _TRUNCATE, "%g,%g,%g", ((const float*)b)[0], ((const float*)b)[1], ((const float*)b)[2]); break;
    default: s[0] = 0;
    }
    return s;
}

// text -> bytes; range check unless unsafe
bool ParseValue(T t, const std::string& text, double lo, double hi, bool check, uint8_t* out, std::string* why) {
    auto num = [&](const std::string& s, double* v) {
        if (s.empty()) return false;
        std::string l = Lower(s);
        if (l == "true" || l == "on" || l == "yes") { *v = 1; return true; }
        if (l == "false" || l == "off" || l == "no") { *v = 0; return true; }
        if (l == "nan") { *v = NAN; return true; }
        char* end = nullptr;
        *v = (l.size() > 2 && l[0] == '0' && l[1] == 'x') ? (double)strtoul(l.c_str(), &end, 16) : strtod(l.c_str(), &end);
        return end && *end == 0;
    };
    auto inRange = [&](double v) {
        if (!check) return true;
        if (!std::isfinite(v)) { *why = "value is not a finite number"; return false; }
        if (v < lo || v > hi) {
            char b[128];
            _snprintf_s(b, _TRUNCATE, "value %g is outside the allowed range %g .. %g", v, lo, hi);
            *why = b;
            return false;
        }
        return true;
    };
    if (t == T::Vec3) {
        std::string s = text;
        for (auto& c : s) if (c == ',' || c == ';') c = ' ';
        std::vector<std::string> parts = Split(s);
        if (parts.size() != 3) { *why = "vec3 needs three numbers: x,y,z"; return false; }
        for (int i = 0; i < 3; i++) {
            double v;
            if (!num(parts[i], &v)) { *why = "not a number: " + parts[i]; return false; }
            if (!inRange(v)) return false;
            ((float*)out)[i] = (float)v;
        }
        return true;
    }
    double v;
    if (!num(text, &v)) { *why = "not a number: " + text; return false; }
    if (!inRange(v)) return false;
    switch (t) {
    case T::F32: *(float*)out = (float)v; break;
    case T::I32: *(int32_t*)out = (int32_t)v; break;
    case T::U32: *(uint32_t*)out = (uint32_t)(int64_t)v; break;
    case T::U8: out[0] = (uint8_t)v; break;
    case T::B8: out[0] = v != 0; break;
    default: break;
    }
    return true;
}

// "@main+0x38:f32", "@0x018D08AC:u32", "@ctrlcam+0x234" (u32 default)
bool ParseRaw(const std::string& spec, uint8_t** addr, T* t, std::string* why) {
    std::string s = spec.substr(1);
    *t = T::U32;
    size_t colon = s.find(':');
    if (colon != std::string::npos) {
        if (!ParseType(s.substr(colon + 1), t)) { *why = "unknown type " + s.substr(colon + 1) + " (f32 i32 u32 u8 bool vec3)"; return false; }
        s = s.substr(0, colon);
    }
    size_t plus = s.find('+');
    std::string base = plus == std::string::npos ? s : s.substr(0, plus);
    long long off = plus == std::string::npos ? 0 : strtoll(s.substr(plus + 1).c_str(), nullptr, 0);
    if (!base.empty() && (isdigit((unsigned char)base[0]))) {
        *addr = (uint8_t*)(uintptr_t)strtoull(base.c_str(), nullptr, 0) + off;
        return true;
    }
    uint8_t* b = Base(base.c_str());
    if (!b) { *why = "base '" + base + "' not available now (bases: ctrlcam ucam player main pad gm area camera unit mouse cfg feel, or an address)"; return false; }
    *addr = b + off;
    return true;
}

const char* ClassName(uint8_t* obj) {  // getDTI = vtable slot 4; MtDTI name at +4
    Lp2LockSnap lp2snap682;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap682, "fields.cpp:682")) { return "?"; }
}

}  // namespace

// ================================================================ bases
void* CtrlCamera() { return rb::CameraIfFresh(); }
void* PlayerUnit() {
    auto c = (uint8_t*)CtrlCamera();
    if (!c) return nullptr;
    __try { return *(void**)(c + 0x200); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

Json FieldsList() {
    Json list = Json::Array();
    for (auto& f : kFields) {
        Json j = Json::Object();
        j["name"] = f.name;
        j["type"] = TypeName(f.type);
        j["writable"] = f.writable;
        if (f.writable) { Json r = Json::Array(); r.push(f.lo); r.push(f.hi); j["range"] = r; }
        j["area"] = f.area;
        j["what"] = f.what;
        list.push(j);
    }
    return list;
}

std::string FieldArea(const std::string& name) {
    if (const Field* f = Find(name)) return f->area;
    if (!name.empty() && name[0] == '@') return "memory";
    return "";
}

bool FieldRead(const std::string& name, Json& out, std::string* why) {
    if (ProbeIsPath(name)) return ProbePathValue(name, out, why);  // Probe 2026-11-06: player.mLife, unit:u17.mPos, @g_sCamera.mPause
    if (!name.empty() && name[0] == '@') {
        uint8_t* p;
        T t;
        if (!ParseRaw(name, &p, &t, why)) return false;
        uint8_t b[16];
        if (!ReadBytes(p, b, TypeSize(t))) { *why = "address not readable"; return false; }
        out = ValueJson(t, b);
        return true;
    }
    const Field* f = Find(name);
    if (!f) { *why = "unknown field '" + name + "' (door fields lists them; raw: @base+0xOFF:type)"; return false; }
    if (f->type == T::Fn) {
        double v;
        if (!f->get(&v)) { *why = "not available now"; return false; }
        out = Json(v);
        return true;
    }
    uint8_t* b = Base(f->base);
    if (!b) { *why = std::string("not available now (needs ") + f->base + "; e.g. only in gameplay)"; return false; }
    uint8_t v[16];
    if (!ReadBytes(b + f->offset, v, TypeSize(f->type))) { *why = "not readable now"; return false; }
    out = ValueJson(f->type, v);
    return true;
}

bool FieldWriteJob(const std::string& name, const std::string& value, bool unsafe, Job& job, std::string* why) {
    if (ProbeIsPath(name)) return ProbeWriteJob(name, value, unsafe, job, why);  // Probe 2026-11-06 (needs --unsafe)
    T t;
    std::string baseName;
    int offset = 0;
    double lo = 0, hi = 0;
    bool check = !unsafe;
    const Field* f = nullptr;
    if (!name.empty() && name[0] == '@') {
        if (!unsafe) { *why = "raw memory writes need --unsafe (no range is known)"; return false; }
        uint8_t* p;
        if (!ParseRaw(name, &p, &t, why)) return false;
        offset = (int)(intptr_t)p;  // absolute, resolved now
        baseName = "";
        check = false;
    } else {
        f = Find(name);
        if (!f) { *why = "unknown field '" + name + "' (door fields lists them)"; return false; }
        if (!f->writable && !unsafe) { *why = std::string("field ") + f->name + " is read-only (" + f->what + ")"; return false; }
        t = f->type;
        baseName = f->base ? f->base : "";
        offset = f->offset;
        lo = f->lo;
        hi = f->hi;
    }
    if (t == T::Fn) {
        double v;
        char* end = nullptr;
        std::string l = Lower(value);
        v = l == "on" || l == "true" ? 1 : l == "off" || l == "false" ? 0 : strtod(value.c_str(), &end);
        if (!(l == "on" || l == "off" || l == "true" || l == "false") && (!end || *end)) { *why = "not a number: " + value; return false; }
        if (v < lo || v > hi) { *why = "out of range"; return false; }
        job.kind = "write";
        job.target = f->name;
        job.area = f->area;
        job.apply = [f, v](Applied& a, std::string* why) -> Step {
            double old = 0;
            f->get(&old);
            if (!f->set(v)) { *why = "set failed"; return Step::Failed; }
            char b[32];
            _snprintf_s(b, _TRUNCATE, "%g", old); a.oldv = b;
            _snprintf_s(b, _TRUNCATE, "%g", v); a.newv = b;
            a.undo = [f, old](std::string*) { return f->set(old); };
            return Step::Done;
        };
        return true;
    }
    uint8_t nv[16] = {};
    if (!ParseValue(t, value, lo, hi, check, nv, why)) return false;
    int size = TypeSize(t);
    std::string fieldName = name;
    bool isPos = f && !strcmp(f->name, "player.pos");
    job.kind = "write";
    job.target = fieldName;
    job.area = f ? f->area : "memory";
    std::vector<uint8_t> newBytes(nv, nv + size);
    job.apply = [baseName, offset, t, size, newBytes, isPos](Applied& a, std::string* why) -> Step {
        uint8_t* base = baseName.empty() ? nullptr : Base(baseName.c_str());
        uint8_t* p = baseName.empty() ? (uint8_t*)(intptr_t)offset : (base ? base + offset : nullptr);
        if (!p) { *why = "not available now (" + baseName + ")"; return Step::Failed; }
        std::vector<uint8_t> old(size);
        if (!ReadBytes(p, old.data(), size)) { *why = "not readable"; return Step::Failed; }
        if (!WriteBytes(p, newBytes.data(), size)) { *why = "not writable"; return Step::Failed; }
        if (isPos) DevTeleported((const float*)newBytes.data());
        a.oldv = ValueText(t, old.data());
        a.newv = ValueText(t, newBytes.data());
        a.undo = [baseName, offset, base, old, size, isPos](std::string* why) -> bool {
            uint8_t* b2 = baseName.empty() ? nullptr : Base(baseName.c_str());
            if (!baseName.empty() && b2 != base) { *why = "the object changed since (area reloaded?): not restored"; return false; }
            uint8_t* p = baseName.empty() ? (uint8_t*)(intptr_t)offset : b2 + offset;
            if (!WriteBytes(p, old.data(), size)) { *why = "not writable"; return false; }
            if (isPos) DevTeleported((const float*)old.data());
            return true;
        };
        return Step::Done;
    };
    return true;
}

// ================================================================ ini
std::string IniArea(const std::string& section) {
    std::string s = Lower(section);
    if (s == "camera") return "camera";
    if (s == "mouse" || s == "feel") return "feel";
    if (s == "lp1test" || s == "redirect") return "lp1";
    return s;
}

static bool SplitKey(const std::string& sk, std::wstring* sec, std::wstring* key, std::string* why) {
    std::string s = sk;
    if (s.rfind("ini:", 0) == 0) s = s.substr(4);
    size_t dot = s.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= s.size()) { *why = "use Section.Key, e.g. Camera.FOV"; return false; }
    *sec = std::wstring(s.begin(), s.begin() + dot);
    *key = std::wstring(s.begin() + dot + 1, s.end());
    return true;
}

static std::string IniGet(const std::wstring& sec, const std::wstring& key, bool* present) {
    wchar_t w[1024];
    DWORD n = GetPrivateProfileStringW(sec.c_str(), key.c_str(), L"\x01", w, 1024, (g_gameDir + L"\\LPC.ini").c_str());
    if (n == 1 && w[0] == 1) { *present = false; return ""; }
    *present = true;
    char a[2048];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    return a;
}

bool IniRead(const std::string& sk, Json& out, std::string* why) {
    std::wstring sec, key;
    if (!SplitKey(sk, &sec, &key, why)) return false;
    bool present;
    std::string v = IniGet(sec, key, &present);
    out = present ? Json(v) : Json();
    return true;
}

// apply a value that was just written to LPC.ini; returns how it applies
static const char* IniApplyLive(const std::wstring& sec, const std::wstring& key, const std::string& value, bool removed = false) {
    if (!_wcsicmp(sec.c_str(), L"Camera") && !_wcsicmp(key.c_str(), L"FOV")) { g_cfg.fov = (float)atof(value.c_str()); return "live"; }
    if (!_wcsicmp(sec.c_str(), L"Camera") && !_wcsicmp(key.c_str(), L"FOVVehicle")) { g_cfg.fovVehicle = (float)atof(value.c_str()); return "live (not used yet)"; }
    if (!_wcsicmp(sec.c_str(), L"Mouse") || !_wcsicmp(sec.c_str(), L"Feel")) {
        if (removed) feel::g_set = feel::Settings();  // a removed key (undo) goes back to its default (live tweaks of other keys are lost then)
        feel::LoadSettings();
        if (!_wcsicmp(key.c_str(), L"MotionBlur")) return "live if the blur hook was installed at start-up";
        return "live";
    }
    if (!_wcsicmp(sec.c_str(), L"Rebuild")) return "next start or module reload (use 'door rebuild' to switch live)";
    if (!_wcsicmp(sec.c_str(), L"UI") && (!_wcsnicmp(key.c_str(), L"Hud", 3) || !_wcsicmp(key.c_str(), L"PartnerNames"))) { ui::HudReloadSettings(); return "live"; }  // HudScale2
    if (!_wcsicmp(sec.c_str(), L"LP1Test") && !_wcsicmp(key.c_str(), L"Redirect")) return "next level load (use 'door warp table')";
    return "next start";
}

bool IniWriteJob(const std::string& sk, const std::string& value, Job& job, std::string* why) {
    std::wstring sec, key;
    if (!SplitKey(sk, &sec, &key, why)) return false;
    std::string secA(sec.begin(), sec.end()), keyA(key.begin(), key.end());
    job.kind = "ini";
    job.target = secA + "." + keyA;
    job.area = IniArea(secA);
    job.apply = [sec, key, value](Applied& a, std::string* why) -> Step {
        bool present;
        std::string old = IniGet(sec, key, &present);
        std::wstring ini = g_gameDir + L"\\LPC.ini";
        wchar_t wv[1024];
        MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, wv, 1024);
        const bool out = value == "(none)";   // Guns 2026-12-24: the log's word for a key that isn't there = take the key out
        if (!WritePrivateProfileStringW(sec.c_str(), key.c_str(), out ? nullptr : wv, ini.c_str())) { *why = "LPC.ini not writable"; return Step::Failed; }
        const char* how = IniApplyLive(sec, key, out ? "" : value, out);
        a.oldv = present ? old : "(none)";
        a.newv = value;
        a.extra["applies"] = how;
        a.undo = [sec, key, old, present](std::string*) -> bool {
            std::wstring ini = g_gameDir + L"\\LPC.ini";
            wchar_t wv[1024];
            MultiByteToWideChar(CP_UTF8, 0, old.c_str(), -1, wv, 1024);
            WritePrivateProfileStringW(sec.c_str(), key.c_str(), present ? wv : nullptr, ini.c_str());
            IniApplyLive(sec, key, old, !present);
            return true;
        };
        return Step::Done;
    };
    return true;
}

// ================================================================ composite reads
static Json Vec(const float* p) {
    Json a = Json::Array();
    for (int i = 0; i < 3; i++) a.push(Json((double)p[i]));
    return a;
}

Json ReadComposite(const std::string& what, bool* found) {
    *found = true;
    Json j = Json::Object();
    if (what == "scene") {
        j["scene"] = CurrentScene();
        j["area"] = CurrentArea();
        std::string t;
        WarpStatus(&t);
        j["warp"] = t;
        j["lp1_tables"] = Lp1CurrentTable();
        return j;
    }
    if (what == "player") {
        uint8_t* u = (uint8_t*)PlayerUnit();
        if (!u) { j["available"] = false; j["why"] = "not in gameplay (no gameplay camera this frame)"; return j; }
        j["available"] = true;
        j["class"] = ClassName(u);
        float p[3];
        uint32_t id = 0;
        if (ReadBytes(u + 0x30, p, 12)) j["pos"] = Vec(p);
        if (ReadBytes(u + 0x1C, &id, 4)) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", id); j["typeId"] = b; j["category"] = (int)(id >> 24); }
        j["fly"] = DevFly();
        j["speed_level"] = DevSpeedLevel();
        return j;
    }
    if (what == "camera") {
        uint8_t* c = (uint8_t*)CtrlCamera();
        if (!c) { j["available"] = false; j["why"] = "not in gameplay"; return j; }
        j["available"] = true;
        for (auto& f : kFields) {
            if (strncmp(f.name, "camera.", 7)) continue;
            Json v;
            std::string why;
            if (FieldRead(f.name, v, &why)) j[f.name + 7] = v;
        }
        j["cfg_fov"] = (double)g_cfg.fov;
        return j;
    }
    if (what == "fps") {
        j["render_fps"] = PresentRate();
        j["game_updates_per_s"] = SafePointRate();
        Json v;
        std::string why;
        if (FieldRead("main.fps", v, &why)) j["time_unit_fps"] = v;
        if (FieldRead("main.maxFps", v, &why)) j["max_fps"] = v;
        if (FieldRead("main.trueDelta", v, &why)) j["true_delta"] = v;
        return j;
    }
    if (what == "party") {
        PartyMember m[16];
        int n = PartyRead(m, 16);
        Json list = Json::Array();
        for (int i = 0; i < n; i++) {
            Json e = Json::Object();
            e["class"] = m[i].name;
            e["pos"] = Vec(m[i].pos);
            e["you"] = m[i].you;
            list.push(e);
        }
        j["party"] = list;
        return j;
    }
    *found = false;
    return j;
}

bool SanityCheck(std::string* what) {
    if (!std::isfinite(g_cfg.fov)) { *what = "cfg.fov is not finite"; return false; }
    uint8_t* c = (uint8_t*)CtrlCamera();
    if (!c) return true;
    __try {
        uint8_t* u = *(uint8_t**)(c + 0x50);
        if (u) {
            float fov = *(float*)(u + 0x30);
            if (!std::isfinite(fov) || fov <= 0.f || fov >= 180.f) { *what = "camera fov out of range"; return false; }
            float* cp = (float*)(u + 0x40);
            for (int i = 0; i < 3; i++) if (!std::isfinite(cp[i])) { *what = "camera position not finite"; return false; }
        }
        uint8_t* p = *(uint8_t**)(c + 0x200);
        if (p) {
            float* pos = (float*)(p + 0x30);
            for (int i = 0; i < 3; i++)
                if (!std::isfinite(pos[i]) || std::fabs(pos[i]) > 1e7f) { *what = "player position not finite"; return false; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return true;
}

}  // namespace door
