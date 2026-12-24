// Loadout1 2026-12-08: LP1's mission start loadout and its checkpoint / Retry / stage-change rules on LP1 stages
// (lp1_loadout.cpp; parity m01-PF15; notes\engine\weapons.md "LP1 start loadout (Loadout1)").
#pragma once

bool Lp1LoadoutOwnsSpawn();                              // true = LP1's set dresses you here (LP1 stage, [Rules] Loadout=Game):
                                                         // ui\ui_loadout.cpp's spawn loadout (Tailor picks) stays out
bool Lp1LoadoutRuleGame();                              // [Rules] Loadout = Game (host rule), on any stage
bool Lp1LoadoutDoorGet(const char* name, double* v);     // door fields lp1.loadout* (door\fields.cpp)
