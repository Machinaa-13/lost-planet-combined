// Drops 2026-11-26: the SQUAD WEAPON DROPS host rule ([Rules] SquadDrops = On | LP1), lp1_squaddrop.cpp.
#pragma once

bool Lp1SquadDropsRule();                               // true = On (dead squad soldiers drop pickups), false = LP1
bool Lp1SquadDropsDoorGet(const char* name, double* v); // "dropped" / "removed" / "hidden" counters (since start)
