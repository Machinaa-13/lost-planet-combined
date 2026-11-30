// Flow5 2026-11-29: LP1's continue re-arm table (notes\lp1-rules\stage-scripts.md section 13).
// After a Retry LP1 restores the checkpoint's enemy-set words (cInfoGame::loadContinue 0x009A3940), then runs
// 0x0065B050: when the continue point is within 5 m of a fixed point of the stage, the enemy-set bits of up to two
// groups are cleared again, so their spawn zones wake them once more (s111 h2: the boss group 6).
#pragma once

// Groups LP1 re-arms for a continue at `pos` on `stage` ("s111"): writes up to 4 group numbers to out, returns how many.
// *dist (optional) = distance in cm to the matching table point. Our own table of LP1's numbers (the points are the
// continue zones' own positions in LP1's AreaHit data: s105 h7, s111 h2, s123 h0, s124 h5, ...).
int Lp1ContinueRearm(const char* stage, const float pos[3], int out[4], float* dist = nullptr);

// The table's point for this stage nearest to pos (for logging / the door); false when the stage has no row.
bool Lp1ContinueRearmPoint(const char* stage, const float pos[3], float point[3], float* dist);
