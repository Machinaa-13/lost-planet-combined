// Enemy display names (Obit, 2026-11-06). "What killed you" in the death notice, and the boss bar's name (Cine2).
// Notes: notes\engine\hud-flash.md "Who killed you", shared Obit.md.
//
// Order of lookup for a unit / type id:
//   1. nativePC\lpc\enemy_names.ini (generated from the player's own LP1 / LP2 text by
//      work\lp1-port\lp1_enemy_names.py; [LP1] / [LP2] / [Any] sections, key = class name, value = display name)
//   2. our built-in table (names LP1 / LP2 use for these Akrid; species LP2 itself names in its text come from the ini)
//   3. LP2's own generic label for the category, read at run time from LP2's MsgBattle table:
//      189 "Enemy Akrid", 190 "Enemy VS", 191 "Enemy Soldier" (whatever language the game runs in)
// Context: an LP1 stage (an LP1 mission / redirect table is active) uses [LP1] names, an LP2 chapter [LP2] names;
// [Any] in both. E.g. uHm43 is a Snow Pirate in LP1 stages, uAk20 hosts LP1's Green Eye in s223.
#pragma once
#include <cstdint>

// Name for a unit (a cUnit*: Akrid, human, VS, object). Never null: "" only for a null unit.
// Call from the game thread or under the caller's own __try; reads +0x1C (type id) and the class name (getDTI).
const char* EnemyDisplayName(const void* unit);
// Name by explicit type id (unit +0x1C: category << 24 | model << 16 | variant), e.g. 0x03400000 = uAk40.
// className (optional) helps when the id has no table entry ("uAk40"). Never null.
const char* EnemyDisplayNameById(uint32_t typeId, const char* className = nullptr);
// The unit's class name from its MtDTI ("uAk0B"), "" if unreadable.
const char* EnemyClassName(const void* unit);
// LP2's own generic label for a category (1 soldier, 2 VS, 3 Akrid), from MsgBattle; English fallback.
const char* EnemyGenericLabel(int category);
// True while an LP1 stage is loaded (LP1 names apply).
bool EnemyNamesLp1Context();
void EnemyNamesReload();     // re-read lpc\enemy_names.ini (door / tests)
