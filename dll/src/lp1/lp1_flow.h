// LP1's campaign flow between missions, and the LP1 AI partners host rule (Flow, 2026-11-24).
// Notes: notes\lp1-missions.md "Between missions: LP1's flow, our report, the InterMission screen (Flow, 2026-11-24)",
// notes\engine\lp1.md "Campaign flow between missions", notes\new-ui.md "InterMission screen (Flow, 2026-11-24)".
//
// Real LP1 (measured in game\LP1s, 2026-11-24; flow table 0x00B57D58):
//   Mission 0 (prologue, row kind 7): clear -> no result screen -> d22x02 -> d70000 -> InterMission01 -> Mission01
//   Mission 1..: clear -> result screen uIdResult00 at once, over the stage -> A -> d11x00 -> InterMission02 -> Mission02
// Ours (Chris 2026-11-24, "LP1's flow plus our report"; 2026-11-25, "an after action report after every mission, even
// LP1": Mission 0 gets the report too, Flow2):
//   Every mission, Mission 0 included: clear -> our Action Report (at LP1's result moment, 0.2 s) -> NEXT -> the
//                mission's closing demos (M0: d22x02, d70000; M1: d11x00) ->
//                our InterMission screen (next mission) -> START -> the next mission's first stage.
// Switch: [UI] Lp1Flow=1 (default; 0 = the old way: report after every mission, demos before it, no intermission).
//
// AI partners: [Rules] Lp1Partners=Off (default) | On, a host rule (Modifiers, and Settings > GAMEPLAY in the pause
// menu). Off: an LP1 stage's area set-up (aEpisodeBase::setupSessionPlayers 0x008A0C40) builds no AI partners
// (sNetRuleMediator aiSlot +0x72 = 0 while it runs), so solo you are Wayne alone as in LP1. Mission 0's scripted squad
// (uHm41 NPCs, lp1_squad.cpp) is not part of the party and stays. LP2 chapters keep their partners. Applies at every
// stage load (a mission start, a stage jump, a checkpoint restart); a change mid-stage applies at the next one.
#pragma once

void Lp1FlowInstall();                 // Lp1MissionInstall (mission.cpp, one marked call)

// ---- partners
void Lp1PartnersForget();              // Turbo3 2026-12-24: LP2's campaign menu or a start from the title has set the partner slots anew
bool Lp1PartnersRule();                // [Rules] Lp1Partners (true = AI partners on LP1 stages)
int Lp1PartnersMade();                 // AI partners the last area set-up built (-1 = none seen yet)

// ---- flow (game thread unless noted)
bool Lp1FlowOn();                      // [UI] Lp1Flow (any thread)
bool Lp1FlowDemosAtClear(int mission); // mission.cpp EnterClear: play the closing demos at the clear (only with the flow off)
bool Lp1FlowBusy();                    // ui_report.cpp: the flow owns the clear now (demos / intermission): no report
bool Lp1FlowNext(int mission);         // ui_report.cpp: NEXT LEVEL on an LP1 report: demos, intermission, next mission
void Lp1FlowFrame();                   // ui IngameGameThread (game thread): runs the steps above

// ---- restart (Flow3, 2026-11-25): LP1's "Restart the mission from the beginning" (MISSION FAILED > Restart, result 4)
// goes back to the first flow row of the mission's group (row word bits 20..23 = mission): Mission 1 -> d70000 ->
// InterMission01 -> s104, Mission 2 -> d11x00 -> InterMission02 -> s102. Mission 0's group starts with d22x06 ->
// d22x00, which a fresh s223 plays by itself (lp1_demo.cpp), so mission 0 needs no entry here.
// Call right after Lp1MissionRestartMissionNow succeeded (game thread): once the mission's first stage is in, the flow
// plays the demos and the InterMission screen over it (held: paused, no zones); START closes the screen (no load).
bool Lp1FlowRestartMission(int mission);   // false = nothing to replay for this mission (or the flow is off / busy)

// ---- the InterMission screen (ui\ui_intermission.cpp draws it; any thread)
struct Lp1Intermission {
    bool up = false;
    int mission = 0;                   // LP1 mission number shown (1..11)
    double since = 0;                  // seconds the screen has been up
    bool starting = false;             // START picked: loading the mission
};
Lp1Intermission Lp1IntermissionNow();
void Lp1IntermissionStart(const char* who);   // START MISSION picked (UI thread or door): the game thread loads it
void Lp1IntermissionSkip();                   // Sound12 2026-12-02: the text was shown at once (its sounds: one 27, then 28)
bool Lp1IntermissionTest(int mission);        // door test: show the screen for a mission now (0 = close it)
