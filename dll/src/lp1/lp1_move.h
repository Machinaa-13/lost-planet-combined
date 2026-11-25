// LP1 movement feel on LP1 stages: slopes and the wire (Ledge, 2026-11-24): lp1_move.cpp. [LP1Test] Lp1Move=1,
// host rule [Rules] Movement (LP2 = off).
#pragma once
#include <string>
void Lp1MoveInstall();            // from Lp1MissionInstall (mission.cpp)
void Lp1MoveFrame(double now);    // from Lp1MissionFrame (mission.cpp), every LP1 stage frame before the zones
std::string Lp1MoveStatus();      // one line for the door ("mission move"), any thread
