#pragma once
// Diff1 2026-12-09: LP1 difficulty rules LP2 dropped (lp1_difficulty.cpp)
bool Lp1DifficultyDoorGet(const char* what, double* v);   // level, senses, factor, scaled, forced
void Lp1DifficultyInstall();
