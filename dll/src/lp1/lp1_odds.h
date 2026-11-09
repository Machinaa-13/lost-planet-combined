// Odds 2026-11-08
// Mission 2 / Mission 0 leftovers (Odds, 2026-11-08). Code: lp1_odds.cpp. Notes: notes\lp1-missions.md "Leftover
// gameplay items (Odds, 2026-11-08)".
#pragma once
#include <string>
#include <vector>

void Lp1OddsInstall();   // mission.cpp Lp1MissionInstall (one marked line)

namespace door { struct Json; }
door::Json Lp1OddsJson();   // door "mission odds": rotors, damage gates, events
// door "mission odds strike lunge|stomp|catwalk" (test: an LP1 attack volume on you, next mission frame)
door::Json Lp1OddsCommand(const std::vector<std::string>& args);
