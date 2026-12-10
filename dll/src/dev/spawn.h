// Developer spawning (Armory, job 08 E, Chris's wishlist): give any weapon, spawn a Vital Suit or an enemy.
// How it works: notes\engine\weapons.md / vital-suits.md "Spawning / giving (Armory, 2026-11-02)".
// Needs [Dev] Enabled=1. Offline / host only in spirit: in co-op this only touches your copy.
#pragma once
#include <string>
#include <vector>

// ---- queued API (any thread: overlay, door, our tools). The work runs at the next game-thread safe point
// (start of the sPlanetArea update, SpawnFrame). False = refused at once (reason logged to LPC.log); a later
// failure at the safe point is logged too ("spawn: ... FAILED: why").
bool SpawnWeapon(const char* clsOrId);                            // into your hands (grenades: grenade slot)
bool SpawnWeaponPickup(const char* clsOrId);                      // a pickup lying at your feet
bool SpawnUnit(const char* cls, float x, float y, float z);       // a VS (empty, ready to board), enemy, Akrid, object
bool SpawnUnitAhead(const char* cls, float metres);               // same, `metres` in front of you

void SpawnInstall();        // after DevInstall; does nothing unless [Dev] Enabled=1 (main.cpp)
void SpawnFrame();          // game thread, start of the sPlanetArea update (dev\warp.cpp hkAreaMove)
bool SpawnAvailable();      // dev tools on
struct SpawnHuman { void* unit; int line; unsigned typeId; float pos[3]; };
std::vector<SpawnHuman> SpawnHumans();   // Forge2 2026-12-08: every human character (category 1) and where it is (tests)
bool SpawnUnitInUse(void* unit);  // Forge1 2026-12-08: a character has it as its action target (+0x17A4): do not kill it now
void SpawnAllowConstruct(); // Forge1 2026-12-08: Construct may place units (SpawnUnitNow, SpawnChoices) without [Dev] Enabled

// ---- direct calls for the door (game thread, at the safe point only)
enum SpawnFlags { kSpawnManned = 1 };   // VS: keep the template's pilot / AI instead of an empty suit
bool SpawnGiveNow(const char* clsOrId, bool toHand, std::string* why, void** unit, std::string* what);
bool SpawnUnitNow(const char* cls, float x, float y, float z, float yawDeg, int flags, std::string* why,
                  void** unit, void** ctrl, std::string* what);
bool SpawnKillNow(void* unit, void* ctrl, std::string* why);     // undo: kill() the unit (and its controller)
bool SpawnAheadPos(float metres, float xyz[3], float* yawDeg);    // your position + metres forward, your heading

// What can be spawned here (refreshed at the safe point when the area changes): "kind class (count)" lines
struct SpawnChoice { std::string cls; char kind; int templates; bool resident; };
std::vector<SpawnChoice> SpawnChoices();
void SpawnPanel();          // F11 overlay "Spawn" section (overlay.cpp Cheats section)
