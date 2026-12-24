// LP1's hand grenade counts on LP1 stages (lp1_nades.cpp, Nades 2026-12-23)
#pragma once
void Lp1NadesInstall();
void Lp1NadesAdopt(void* weapon);    // your uWp15 made before the stage was up: LP1's row, units -> throws
void Lp1NadesToLp2(void* weapon);    // leaving the LP1 stages: LP2's row, throws -> units
int Lp1NadesThrows(void* weapon);    // throws left, -1 = not a hand grenade
