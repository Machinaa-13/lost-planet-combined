// LP1 objectives for our Tab scoreboard and Start menu (Brief, 2026-11-07). Notes: notes\ingame-menu.md
// "Current objective", notes\engine\lp1.md "Objectives". Data: lpc\lp1_objectives.json from
// work\lp1-port\lp1_objectives.py (LP1's own PDA mission text + our per-stage steps, generated from the player's files).
//
// LP1 itself shows a fixed text per MISSION in its PDA ("Mission Objectives" / "Destination" / "Other") and never
// advances it. The per-stage steps are ours (marked "ours" in the data); they advance on LP1's own flags, zones,
// boss deaths and the mission clear, read from the mission runtime (mission.h).
#pragma once
#include <string>
#include <vector>

struct Lp1ObjRow {
    std::string text;     // our step text
    std::string radio;    // the LP1 radio line it is based on (context; may be empty)
    bool done = false, optional = false, ours = true;
};
struct Lp1ObjState {
    bool valid = false;               // an LP1 stage with objective data is loaded
    std::string stage;                // "s104"
    int mission = -1;
    std::string title;                // LP1 mission title ("A World of Ice")
    std::string objective, destination, other;   // LP1's PDA text for the mission ("" for mission 0)
    std::vector<Lp1ObjRow> rows;      // the rows shown so far, in order
    int current = -1;                 // index into rows of the current objective (-1: all done)
    // Brief 2026-11-08: LP1's intermission rundown for this mission (uIdInterMission00: the same 9 lines as the PDA page,
    // in the player's language as LP1 ships it; [General] Language -> msg_<lang>_00). Empty for mission 0 (no intermission).
    std::string rdLang;                                  // "eng", "ger" ...
    std::string rdHeadObjectives, rdHeadDestination, rdHeadOther;   // LP1's own headings ("Mission Objectives" ...)
    std::string rdTitle, rdObjective, rdDestination, rdOther;        // mission title + the three blocks
};

void Lp1ObjectivesInstall();          // Lp1MissionInstall (marked): reads the data, registers the stage hook
void Lp1ObjectivesTick();             // game thread, every frame (ui IngameGameThread); evaluates every 0.25 s
bool Lp1ObjectivesNow(Lp1ObjState* out);   // any thread: copy of the last evaluation
bool Lp1RundownFor(int mission, Lp1ObjState* out);   // Flow 2026-11-24: mission N's intermission rundown (rd* fields)
bool Lp1ObjectivesReload(std::string* why);
// Menus 2026-11-28: LP1's own title of mission 0..11 ("Prologue", "A World of Ice" ...; LP1's mission select, msg_eng_00
// #359 + m), "" when the data has none. The campaign lobby names LP1 stages with it.
std::string Lp1MissionTitle(int mission);   // re-read lpc\lp1_objectives.json (door / tests)
