// LP1's marked route nodes (Squad7, 2026-12-23, job "routemarks"). Data: lp1-port\lp1_routenodes.py ->
// lpc\route\route_nodes.bin. Notes: notes\engine\ai-and-think.md "LP1's marked route nodes".
#pragma once

void Lp1RouteStage(const char* stage);   // from a stage load ("s121"); nullptr / "" = no LP1 stage
bool Lp1RouteOn();                       // [LP1Test] Lp1RouteMarks and an LP1 stage with data is loaded
// LP1 cThink::condRouteNodeExists 0x006C4080: a node with ALL the mask's bits ((attr & mask) == mask), no distance limit
bool Lp1RouteNodeExists(unsigned mask);
// LP1 cThink::pointNearestNodeMask 0x006C59A0: the nearest such node to pos (3D); false = none
bool Lp1RouteNodeNearest(unsigned mask, const float pos[3], float out[3]);
void Lp1RouteCounters(unsigned* conds, unsigned* condsYes, unsigned* points, unsigned* pointsMissed, unsigned* toPlayer);
void Lp1RouteCount(int what);            // 0 cond, 1 cond yes, 2 point set, 3 point missed, 4 path to the player
long Lp1RouteVetoes();                   // lp1_akai.cpp: LP2 foot-step (0, 0) requests dropped during a route run
bool Lp1RouteVeto(unsigned char* unit, int mode, int step);   // lp1_akreact.cpp HostSetActVeto asks it
