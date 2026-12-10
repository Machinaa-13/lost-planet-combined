#pragma once
// Diff1 2026-12-09: LP1 difficulty rules LP2 dropped (lp1_difficulty.cpp)
bool Lp1DifficultyDoorGet(const char* what, double* v);   // level, senses, factor, scaled, forced
void Lp1DifficultyInstall();
float Lp1DifficultyPartLifeScale();   // LP1 uAk10::setup 0x0077D990: every part life x0.8 on Easy (Green Eye), else 1
