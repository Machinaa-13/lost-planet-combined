#pragma once
// Board 2026-11-25: LP1 VS entry on LP1 stages (lp1_vsboard.cpp, [LP1Test] VsBoardLp1)
// true while your VS still plays LP2's ride-in (act mode 0x22): LP1 gives you the VS (and fires uOm8318 / 1/5) only after it
bool Lp1VsRideIn();
// ... or its act 0x0105 right after (1.25 s in both games): LP1's 1/5 hint comes when that ends
bool Lp1VsSettling();
void Lp1VsBoardInstall();
