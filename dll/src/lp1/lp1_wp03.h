// Wp03 2026-12-02: LP1's Energy Gun on LP1 stages (lp1_wp03.cpp).
#pragma once

bool Lp1Wp03Pin();   // Roar6 2026-12-23: keep uWp03's archive resident now (lp1_loadout.cpp gives a kept energy gun on any stage); true = resident
bool Lp1Wp03DoorGet(const char* name, double* v);   // "on" / "patched" / counters, see lp1_wp03.cpp
