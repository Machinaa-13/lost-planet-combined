// The current objective for the Tab scoreboard and the Start menu's OBJECTIVES page (Brief, 2026-11-07).
// Chris: "Tab when in game for the scoreboard should also tell you the objective, and also in the menu in the game".
// Notes: notes\ingame-menu.md "Current objective", notes\hud.md, notes\engine\hud-flash.md "Mission objectives".
//
// LP2 chapters: LP2's own objective, in the game's language. LP2 keeps the current objective number on the local
// player's PDA (player record +0x6C0 -> uIdPdaGFx +0x1BE4; -1 = none yet). It is written by the radio window
// uIdCall when a call ends (0x00EB01F0 / 0x00EB0ED0: call id -> objective through the table 0x0162E308, or the
// area scripts' 0x0080F040), and the PDA's mission page shows MsgGJ 0x684 + number (0x00F2BD40, < 0x46).
// LP1 stages (our mission runtime): src\lp1\lp1_objectives.* (LP1's PDA mission text + our per-stage steps).
#pragma once
#include <string>
#include <vector>
struct ImDrawList;

namespace ui {

struct ObjectiveRow { std::string text; int state = 0; bool optional = false; };   // state 0 to come, 1 current, 2 done
struct ObjectiveView {
    bool valid = false;
    bool lp1 = false;
    std::string context;       // "lp2 1-1" / "lp1 s104": a new context forgets the previous objective
    std::string title;         // "LOST PLANET 2  -  EPISODE 1  -  CHAPTER 1" / "LOST PLANET  -  A WORLD OF ICE"
    std::string current;       // the current objective ("" = none known yet)
    std::string previous;      // the one before it in this context (drawn struck through)
    double sinceChange = 1e9;  // seconds since `current` changed (the "updated" pulse)
    bool ours = false;         // LP1: the step text is ours (LP1 has no per-stage objectives)
    int lp2No = -1;            // LP2's objective number (PDA +0x1BE4)
    std::vector<ObjectiveRow> rows;          // LP1: the stage's steps shown so far
    std::string brief, destination;          // LP1: LP1's own PDA text for the mission ("Mission Objectives")
    // Brief 2026-11-08: LP1's intermission rundown (the briefing screen before the mission), in the player's language.
    // LP2 has no chapter briefing text (uIdBriefing is a cut-scene movie), so these stay empty there.
    std::string rdMission;                   // "MISSION 01  -  A World of Ice"
    std::string rdHead[3], rdText[3];        // LP1's headings + text: objectives, destination, other
};

void ObjectiveTick();                        // game thread, every frame (IngameGameThread); works every 0.25 s
ObjectiveView ObjectiveNow();                // any thread
// The OBJECTIVE block: heading, current line (+ "UPDATED" pulse), previous struck through. full = the Start menu's
// page (bigger, more lines). Returns the height used. H = screen height (sizes follow it).
float ObjectiveBlock(ImDrawList* dl, float x, float y, float w, float H, float a, bool full);
// Brief 2026-11-08: the BRIEFING block (LP1's intermission rundown). full = the Start menu (all three parts, up to
// maxH tall); else the Tab overlay's short form (two lines + destination + "more in the Start menu"). 0 = nothing to show.
float RundownBlock(ImDrawList* dl, float x, float y, float w, float H, float a, bool full, float maxH);
bool RundownAvailable();
bool ObjectiveDoorGet(const char* what, double* v);   // "objective" (LP2 number / LP1 row), "objectiveSince"
bool ObjectiveDoorSet(const char* what, double v);    // "objective": LP2 test, writes PDA +0x1BE4 (game thread)

}  // namespace ui
