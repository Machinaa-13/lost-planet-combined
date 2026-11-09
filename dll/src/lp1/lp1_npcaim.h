// Wayne's squad: upper body / aim follows the way they move (Gait 2026-11-08; Chris: "the NPCs looking straight while
// moving"): lp1_npcaim.cpp. [LP1Test] NpcAim=1.
#pragma once
#include <string>
void Lp1NpcAimInstall();           // from Lp1MissionInstall (mission.cpp)
std::string Lp1NpcAimStatus();     // one line for the door ("mission npcaim"), any thread
