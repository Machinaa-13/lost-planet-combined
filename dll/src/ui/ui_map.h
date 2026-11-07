// Mission map (Atlas3, 2026-11-06; Chris: "LP2 has some sort of map that shows where each mission was at ... show that
// level with the rank like it has in LP2, but in our theme style"). Notes: notes\new-ui.md "Mission map".
//
// LP2's own version is the CAMPAIGN page of its main menu (flash\mainmenu\id011): the world map of E.D.N. III with one
// marker per episode and, next to it, the best rank of each of the episode's chapters (LP2's "parts"). We draw ours
// with ImGui draw lists in our colours: the map steel-tinted, markers ice-white, the focused one thermal orange.
// Map art + marker positions come from the player's own files (work\ui-assets\mission_map.py ->
// nativePC\lpc\ui\map\lp2_worldmap.png + lp2_map.txt). Without them the component draws a plain panel with a note.
//
// Best rank per chapter: LP2's save keeps it (cInfoGame +0x20F0, see MapRank). LP1 stages: our own record in
// LPCStats.ini [BestRank.<player>] (MapRecordRank / MapLp1Rank), LP2 has nothing for them.
#pragma once
#include "imgui.h"
#include <string>

struct ID3D11ShaderResourceView;

namespace ui {

struct InputFrame;
struct StageEntry;

// ---------------------------------------------------------------- ranks
// LP2 rank values as the save stores them: 0 = no rank (not cleared on that difficulty), 1 D, 2 C, 3 B, 4 A, 5 S.
// LP2's difficulty values (sGameManager / cInfoGame): 0 Normal, 1 Hard, 2 Extreme, 3 Easy.
int MapRank(int episode, int part, int lp2Difficulty);         // one difficulty; 0 when unknown / not loaded
int MapBestRank(int episode, int part, int* lp2DifficultyOut = nullptr);  // best over the 4 difficulties
int MapClearedMask(int episode, int part);                    // bit per menu difficulty (bit 0 Easy .. bit 3 Extreme)
const char* MapRankLetter(int rank);                          // "S" "A" "B" "C" "D", "" for 0
int MapPartsOf(int episode);                                  // chapters (parts) per episode: 3 3 3 5 3 4
int StagePart(const StageEntry& st);                          // LP2: the entry's part (area table byte 2), 0 = prologue
int StageBestRank(const StageEntry& st);                      // LP2 from the save, LP1 from LPCStats.ini; 0 = none
// LP1 (and anything else LP2 doesn't record): our own best rank, kept in LPCStats.ini [BestRank.<player>],
// key = "lp1_s104" style (StageRankKey). MapRecordRank keeps the better of the stored and the new one.
std::string StageRankKey(const StageEntry& st);
int MapLp1Rank(const std::string& key);
void MapRecordRank(const std::string& key, int rank);

// ---------------------------------------------------------------- drawing
struct MapFocus {
    int game = 2;            // 1 Lost Planet (no LP1 locations yet: map + note), 2 Lost Planet 2
    int episode = 0;         // LP2 episode 1..6 (0 = none focused)
    int part = 0;            // chapter (part) inside it, 1.. (0 = prologue / none)
    const char* title = nullptr;    // card heading, e.g. "Episode 2  -  Chapter 1" (default "EPISODE n")
    ID3D11ShaderResourceView* picture = nullptr;  // optional chapter picture for the focus card (full view only)
};
struct MapResult {
    int hoveredEpisode = 0;  // marker under the mouse (needs `in`)
    int clickedEpisode = 0;  // marker clicked this frame
};
// Draws the map into [p0, p1]: a steel panel, the map scaled to the rect height and panned (wrapping east-west) so
// the focused episode sits in the middle, the six episode markers with their chapters' best ranks, the focused one
// orange with its card. compact = the small version (Action Report): focus marker + its card only, no other cards,
// no legend. `in` (optional) enables hover / click on markers. Call from the Present hook (UI thread).
MapResult DrawMissionMap(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const MapFocus& focus, float alpha,
                         const InputFrame* in = nullptr, bool compact = false);
bool MapAvailable();         // the converter's files are there (else DrawMissionMap shows "run mission_map.py")

}  // namespace ui
