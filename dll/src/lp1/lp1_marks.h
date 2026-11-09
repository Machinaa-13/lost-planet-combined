// LP1 target marks ("coins") and the LP1 mission run they belong to (Results, 2026-11-08). Code: lp1_marks.cpp.
// Notes: notes\lp1-missions.md "Target marks and the LP1 rank (Results, 2026-11-08)".
#pragma once
#include <string>

struct Lp1MarksRun {
    bool ok = false;           // an LP1 mission with data (lpc\lp1_marks.json) is loaded
    int mission = -1;          // LP1 mission number (0..11)
    int level = -1;            // LP1 difficulty level now (0 Easy, 1 Normal, 2 Hard, 3 Extreme; from LP2's difficulty)
    std::string word;          // the mission's word, one letter per mark ("EARTH")
    unsigned runBits = 0;      // letters found in this run of the mission (bit n = letter n, 1-based, as LP1)
    int potential = 0;         // our LP1 rank formula's score for a perfect run of this mission on this level (json)
    unsigned placed = 0;       // letters our stages place on this level (json; 0 = the mission has no marks, e.g. s223)
    int runId = 0;             // changes when a new run of a mission starts (its first stage loaded, or another mission)
    std::string firstStage;    // the mission's first stage ("s104")
    std::string stages;        // the mission's stages, space separated ("s104 s111")
};

void Lp1MarksInstall();        // from Lp1MissionInstall
Lp1MarksRun Lp1MarksNow();     // any thread
void Lp1MarksResetRun(const char* why);   // a restart of the whole mission (the report's / pause menu's RESTART MISSION)
int Lp1MarkLetterCount(unsigned bits);    // letters set in bits
