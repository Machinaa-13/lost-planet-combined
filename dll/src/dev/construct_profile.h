// Construct's runtime profile (Forge9m, 2026-12-22): what a level runs with when Construct (our level editor,
// construct.cpp) is its own mode. Notes: notes\construct.md "Profiles (Forge9m)", notes\engine\lp1.md,
// areas-and-loading.md, game-state.md, save.md ("Forge9m, 2026-12-22").
//
//   Off     = the campaign as always (every gate below is a no-op: nothing changes).
//   Empty   = the map with no mission: no mission scripts, radio, objectives, cut-scenes, the level's own enemies.
//             Scenery, doors (LP1 flag / lift / sink doors forced open) and collision stay. Pickups and Vital Suits
//             are separate switches (default off).
//   Mission = the level's normal play from its beginning. Its end (LP1: the clear, a stage crossing; LP2: clearArea,
//             requestGameOver, a requestArea Warp didn't make, aCampaignResult) never goes on to the next mission or
//             the Action Report: the end callback is called and you stay on the map. Deaths respawn in place.
// In both profiles (and whenever ConstructProgressBlocked()) campaign progress, unlocks, found weapons, stats, best
// ranks, the LP2 save, checkpoints and the Continue line are never written.
#pragma once

// ================================================================ contract (Forge1 codes against exactly this)
enum class CProfile { Off, Empty, Mission };   // Off = the campaign as always
struct ConstructProfile { CProfile kind = CProfile::Off; bool pickups = false, vs = false; };
void ConstructProfileSet(const ConstructProfile& p);   // any thread; applies from the NEXT area load (taken per AreaExitCount), stays until set again
ConstructProfile ConstructProfileNow();                // what the current area instance runs with
ConstructProfile ConstructProfileNext();
using ConstructEndFn = void (*)(const char* why);      // called on the game thread when a MISSION profile's level ends ("clear", "crossing", "game over", "area change")
void ConstructProfileOnEnd(ConstructEndFn fn);
void ConstructProgressBlock(bool on);                  // Forge1 turns it on for the whole Construct session (menu start .. leave)
bool ConstructProgressBlocked();
void ConstructProfileInstall();

// ================================================================ for the gates in the runtime files (not for the UI)
bool CProfileActive();         // Now().kind != Off
bool CProfileEmptyNow();       // Now().kind == Empty
bool CProfileMissionNow();     // Now().kind == Mission
bool CProfileNoProgress();     // ConstructProgressBlocked() || a profile now or for the next load: progress writers refuse
// a progress writer refused (counted for `cprofile status`; what = "stats", "unlocks", "rank", "ini", "hints" ...)
void CProfileRefused(const char* what);
// lp1\lp1_match.cpp hkSpawn: true = don't make this ObjSet record (kind 0 Hm .. 4 Wp) in an EMPTY profile
bool CProfileSpawnRefuse(int kind, const void* rec);
// a level end seen by a gate (any thread): counted, and in a MISSION profile the end callback runs on the game thread
// (once per reason per area instance)
void CProfileEnd(const char* why);
// lp1\mission.cpp: may this LP1 stage hook (Lp1StageHook::name) load / run in the current profile?
bool CProfileLp1HookAllowed(const char* hookName);
// gates on LP2 calls made from LP2's own code (fromExe = the caller's return address is inside LP2DX11.exe).
// true = drop the call.
bool CProfileGateClearArea(int bit, bool fromExe);      // lp1\lp1_lp2clear.cpp hkClearArea (0x0084DBC0)
bool CProfileGateRequestArea(unsigned episode, unsigned chapter, bool fromExe);   // lp1\lp1_flow.cpp hkRequestArea (0x0083B7A0)
bool CProfileGateScene(const char* sceneName, bool fromExe);   // intro.cpp hkChangeScene (0x0083C6D0)
// lp1_redirect.cpp: an LP2 chapter in an EMPTY profile gets inert AreaSet / AreaHit layouts (cls = DTI name)
const char* CProfileRedirect(const char* cls, const char* path);
void ConstructProfileFrame();  // dev\warp.cpp hkAreaMove (game thread, start of the area update)
