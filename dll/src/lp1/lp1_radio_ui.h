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
void Lp1RadioDraw(const std::string& text, int speaker, const std::string& key = std::string());   // HudFeel: key = message ("kind:no"), for LP1's open / CALL timing

// HudFeel 2026-12-02 (m01-HU10): LP1's radio window is never seen over its pause / PDA, hint page, result or failure
// screen (status +0x103B4 0x200000 freezes it under a hint page and a demo). True while one of our screens covers the
// game: pause menu, hold-Tab map, Action Report, LP2 alert, MISSION FAILED, a solo hint page, the bug note box, the
// customize room. The line (and LP1's HUD prompts) is not drawn then; Lp1RadioHeld() says when its time stands still.
bool Lp1RadioCovered();
// LP2's pause is on (sPlanetMain +0x14594 bit 0x1000: our pause menu, a solo hint page, MISSION FAILED): the radio line
// keeps its remaining time and the queue doesn't move, like LP1's frozen message window (its voice is paused with LP2's sound).
bool Lp1RadioHeld();
float Lp1RadioTop();   // HudArt 2026-12-24: the window's top edge, 0..1 of the screen height (1 = no window)
