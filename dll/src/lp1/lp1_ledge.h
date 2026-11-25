// LP1 ledge rappel: the wire catches on the rim (Ledge, 2026-11-24): lp1_ledge.cpp. [LP1Test] LedgeRim=1.
#pragma once
#include <string>
void Lp1LedgeInstall();            // from Lp1MissionInstall (mission.cpp)
std::string Lp1LedgeStatus();      // one line for the door ("mission ledge"), any thread
// the rim corner the current ledge hang's wire bends over (anchor = where the anchor sits now); false when none
bool Lp1LedgeRimCorner(const float anchor[3], float corner[3]);
