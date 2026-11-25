// LP1's hint screens (uIdExposition00) on LP1 stages, drawn by our UI (Hint, 2026-11-24). Code: lp1_hints.cpp (game
// side), ui\ui_lp1hint.cpp (the card). Notes: notes\engine\lp1.md "Hint screens (Hint, 2026-11-24)",
// notes\lp1-missions.md "LP1 hint screens (Hint, 2026-11-24)". Data: lpc\lp1_hints.json + lpc\ui\lp1hint\*.png from
// work\lp1-port\lp1_hints.py (LP1 text and art from the player's own files). Switch: LPC.ini [LP1Test] Hints=1.
//
// LP1: global[1] bit n = hint wanted, global[2] bit n = shown (seen once, kept in the flag bank). cMissionBase::
// globalHints (lp1_final.cpp mirrors it) asks for page n -> 1..7, 7 -> 9, 8 -> 6; the page shows after LP1's delay
// (page 2 3 s, page 9 1 s, others at once), never during a cut-scene, pauses the game (sUnit lines 0..24, 29, 30 =
// LP2's own pause here) until A / Enter / Space / the A key / left click, then 0.33 s later the game goes on.
// Co-op (2+ humans, Chris 2026-11-24): a local card on the owner's machine only, no pause, no hold, input not taken;
// "seen once" per player = LPCStats.ini [Lp1HintsSeen]. [LP1Test] HintCoop=-1 auto / 0 / 1 (test), door lp1.hintCoop.
#pragma once
#include <string>
#include <vector>

namespace door { struct Json; }

void Lp1HintsInstall();                        // Lp1MissionInstall (mission.cpp)
void Lp1HintsFrame(double now);                // Lp1MissionFrame: every frame with a stage loaded, card up or not
bool Lp1HintRequest(int page, int bit, const char* why);   // game thread: LP1 requestExposition(page) (queued)
bool Lp1HintHolding();                         // the card is up or closing (LP1 SYS_EXPOSITION_NOW): mission.cpp
                                               // holds LP1's scripting, radio and hooks meanwhile (zones still fire)

// ---- UI side (any thread)
struct Lp1HintLine { std::string text; int indent = 0; bool head = false; };   // text with <Gn> button glyphs
struct Lp1HintCallout { std::string label; int glyph = -1; int bar = -1; };   // bar = LP1 sprite 010_bar_0 + n
struct Lp1HintPage {
    int page = 0;
    std::string title, art;                    // art: "pad", "post" or ""
    std::vector<Lp1HintLine> lines;
    std::vector<Lp1HintCallout> callouts;
    bool defaultSetting = false;
};
struct Lp1HintText { std::string back, prev, next, defaultSetting; float padPoint[10][2] = {}; bool havePoint[10] = {}; };
bool Lp1HintVisible();                         // the card is on screen (up or fading out)
bool Lp1HintModal();                           // solo card: takes the input, the game is paused (ui_main.cpp)
bool Lp1HintCoopCard();                        // co-op card: local, no pause, no hold, the input stays with the game
bool Lp1HintWantsPause();                      // ui_ingame.cpp IngameGameThread: LP2's pause while the card is up
bool Lp1HintView(Lp1HintPage* page, float* age, bool* closing);   // the page on screen now (copy)
const Lp1HintText& Lp1HintStrings();           // "Back to Game" etc. in the player's language (fixed after install)
void Lp1HintDismiss(const char* how);          // close it (UI thread: the input; door)
bool Lp1HintFlip();                            // pages 7 <-> 8 (GAB-25M tank / VS mode; LP1: X)
bool Lp1HintPageText(int page, Lp1HintPage* out);   // any page (door preview, the Start menu later)

// ---- door (fields.cpp lp1.hint*)
bool Lp1HintDoorGet(const char* what, double* v);
bool Lp1HintDoorSet(const char* what, double v);
