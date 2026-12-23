#pragma once
// Diff1 2026-12-09: LP1 difficulty rules LP2 dropped (lp1_difficulty.cpp)
bool Lp1DifficultyDoorGet(const char* what, double* v);   // level, senses, factor, scaled, forced
void Lp1DifficultyInstall();
float Lp1DifficultyPartLifeScale();
long Lp1DifficultyDamageHits();   // hits scaled by it (mission tough level_hits)
bool Lp1ToughWeaponHit();          // lp1_tough.cpp: the hit being worked out comes from a held weapon
float Lp1DifficultyEnemyDamageScale();   // LP1 0x009A33C0: an enemy unit's own hits x0.8 / 1 / 1.2 / 1.5 by level (LP1 stages)   // LP1 uAk10::setup 0x0077D990: every part life x0.8 on Easy (Green Eye), else 1
