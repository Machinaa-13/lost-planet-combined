#pragma once
// AttackWin 2026-12-23: LP1 attack tickets on LP1 stages (lp1_attackwin.cpp)
int Lp1AttackWinOn();
void Lp1AttackWinSetOn(int v);
long Lp1AttackWinCount(int what, int kind);   // what 0 asks, 1 granted, 2 refused, 3 refused in the pause; kind 0 / 1 / -1 both
void Lp1AttackWinInstall();
