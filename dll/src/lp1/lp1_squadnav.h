// Walk paths for Wayne's squad on LP1 stages (Squad3 2026-11-24). Data: lpc\<stage>\squad\nav.txt
// (work\lp1-port\lp1_squadnav.py, from the stage's nav mesh with Squad2's grapple links). A* over the mesh triangles
// (directed neighbour edges, so the one-way drop joins work), then the funnel through the portals: the squad's scripted
// moves follow the floor around walls instead of a straight line that ended in a teleport (s223-SQ08).
#pragma once
#include <vector>

struct Lp1NavPoint { float p[3]; int jump = 0; };   // jump 1: a take-off point (jump on to the next point)

void Lp1SquadNavLoad(const char* stage);   // from lp1_squad.cpp's stage load ("" = clear)
bool Lp1SquadNavReady();
// a walkable path from -> to (both on the mesh, same floor or below; grapple links are not crossed: such a path ends at
// the link's foot and reports *needsUp). out: corner points after `from`, the last is `to` (or the link foot).
bool Lp1SquadNavPath(const float from[3], const float to[3], std::vector<Lp1NavPoint>* out, bool* needsUp);
void Lp1SquadNavBlocked(const float p[3], const float ahead[3]);   // a member got blocked running from p toward ahead
const char* Lp1SquadNavStatus();
