// LP1's campaign flow between missions, and the LP1 AI partners host rule (Flow, 2026-11-24).
// Notes: notes\lp1-missions.md "Between missions: LP1's flow, our report, the InterMission screen (Flow, 2026-11-24)",
// notes\engine\lp1.md "Campaign flow between missions", notes\new-ui.md "InterMission screen (Flow, 2026-11-24)".
//
// Real LP1 (measured in game\LP1s, 2026-11-24; flow table 0x00B57D58):
//   Mission 0 (prologue, row kind 7): clear -> no result screen -> d22x02 -> d70000 -> InterMission01 -> Mission01
//   Mission 1..: clear -> result screen uIdResult00 at once, over the stage -> A -> d11x00 -> InterMission02 -> Mission02
// Ours (Chris 2026-11-24, "LP1's flow plus our report"):
//   Mission 0: clear -> d22x02 -> d70000 -> our InterMission screen (mission 1) -> START -> s104. No Action Report.
//   Mission 1..: clear -> our Action Report (at LP1's result moment) -> NEXT -> the mission's closing demos ->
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
bool Lp1PartnersRule();                // [Rules] Lp1Partners (true = AI partners on LP1 stages)
int Lp1PartnersMade();                 // AI partners the last area set-up built (-1 = none seen yet)

// ---- flow (game thread unless noted)
bool Lp1FlowOn();                      // [UI] Lp1Flow (any thread)
bool Lp1FlowDemosAtClear(int mission); // mission.cpp EnterClear: play the closing demos at the clear (mission 0 only)
bool Lp1FlowReportFor(int mission);    // ui_report.cpp: our Action Report for this mission's clear (not the prologue)
bool Lp1FlowBusy();                    // ui_report.cpp: the flow owns the clear now (demos / intermission): no report
void Lp1FlowAfterClear(int mission);   // ui_report.cpp: mission 0 cleared and its demos done: on to the intermission
bool Lp1FlowNext(int mission);         // ui_report.cpp: NEXT LEVEL on an LP1 report: demos, intermission, next mission
void Lp1FlowFrame();                   // ui IngameGameThread (game thread): runs the steps above

// ---- the InterMission screen (ui\ui_intermission.cpp draws it; any thread)
struct Lp1Intermission {
    bool up = false;
    int mission = 0;                   // LP1 mission number shown (1..11)
    double since = 0;                  // seconds the screen has been up
    bool starting = false;             // START picked: loading the mission
};
Lp1Intermission Lp1IntermissionNow();
void Lp1IntermissionStart(const char* who);   // START MISSION picked (UI thread or door): the game thread loads it
bool Lp1IntermissionTest(int mission);        // door test: show the screen for a mission now (0 = close it)
