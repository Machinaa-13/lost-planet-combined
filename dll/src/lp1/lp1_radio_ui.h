// LP1 radio line: who is calling (Callsign, 2026-11-05). Code: lp1_radio_ui.cpp.
// Notes: notes\engine\lp1.md "Messages" (radio window name plates), notes\lp1-missions.md "Radio caller (Callsign, 2026-11-05)".
// Switch: LPC.ini [LP1Test] RadioCaller=1 (default; 0 = the old "RADIO" label).
#pragma once
#include <string>

// The caller's name for an LP1 radio message's speaker (MSG1 control 0x12B param, mission.json "speaker"), as LP1's
// radio window shows it ("LUKA", "YURI", ...); nullptr for no speaker / one LP1 has no name plate for.
const char* Lp1RadioCaller(int speaker);

// Draws the LP1 radio / zone message line (low centre, our HUD style) with the caller's name above the text
// ("RADIO" when the speaker is unknown). ImGui foreground draw list; Present thread (Lp1MissionDraw).
void Lp1RadioDraw(const std::string& text, int speaker);
