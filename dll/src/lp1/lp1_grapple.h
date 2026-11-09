// AI grapple on LP1 stages (Squad2 2026-11-08). Notes: notes\lp1-missions.md "AI grapple (Squad2, 2026-11-08)",
// notes\engine\ai-and-think.md "Partners grapple: nav-mesh anchor links".
//
// LP2's partners grapple where their nav-mesh path crosses an anchor link (polygon attribute 0x800). Our LP1 meshes had
// none, so work\lp1-port\lp1_grapple.py adds them (lpc\<stage>\grapple\Navi.lnv) and lists each spot in
// lpc\<stage>\grapple\grapple.txt. This file:
//   * puts lpc\redirect_grapple_<stage>.txt in front of the stage's tables ([LP1Test] GrappleNav=1, mission mode), so
//     the partners' nav mesh is the one with the links (LP2's own AI then grapples: FUN_00FB6F80 aims, the anchor fires);
//   * loads the spot list for the squad (lp1_squad.cpp: a member below a higher goal runs to the spot's foot and fires
//     the anchor at the spot's rim instead of straight at the goal);
//   * watches the partners and logs their grapples (mission log / door "mission grapple").
#pragma once
#include <string>

struct Lp1GrappleSpot {
    int n;              // line number in grapple.txt
    float foot[3];      // where to stand (cm)
    float aim[3];       // where the wire goes (the rim - 10 cm, as LP2's AI aims)
    float land[3];      // on the ledge, 60 cm in from the rim
    int height;         // cm from the foot to the rim
    int top, bottom;    // nav-mesh islands (before the links)
};

std::string Lp1GrapplePrefix(const std::string& stage);  // from Lp1MissionPrefix: "lpc\redirect_grapple_s223.txt" or ""
int Lp1GrappleCount();                                    // spots of the loaded stage
bool Lp1GrappleGet(int i, Lp1GrappleSpot* out);
// The spot that takes someone at `from` up towards `goal` (goal more than 2.5 m higher): its foot on from's level,
// its landing on goal's level, the shortest run + climb + walk. false = none (then the old straight-at-the-goal shot).
bool Lp1GrappleFind(const float from[3], const float goal[3], Lp1GrappleSpot* out);
void Lp1GrappleInstall();                                 // from Lp1MissionInstall (mission.cpp)
namespace door { struct Json; }
door::Json Lp1GrappleJson();                              // door "mission grapple"
