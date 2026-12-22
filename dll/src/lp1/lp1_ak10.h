// LP1's uAk10 (Green Eye, Mission 0's giant Akrid) in s223 on LP2's engine (Ak10, 2026-11-03).
// Notes: notes\lp1-missions.md "The real uAk10 (Ak10, 2026-11-03)", notes\engine\lp1.md "uAk10".
// Data: work\lp1-port\lp1_ak10_model.py (model + motions -> lpc\ak10\), work\lp1-port\lp1_ak10.py (s223 ObjSet with the
// three uAk10 records hosted in LP2's uAk20, unit archive, redirect table, lpc\s223\ak10\ak10_s223.json = LP1's
// cThinkEmAk10 script + tables).
// Switch: LPC.ini [LP1Test] Ak10=1 (default 1; 0 = no uAk10, Script's timed stand-in S223Ak10Seconds sets 13/13).
// Also: Ak10Log=1 (act / script lines in LPC.log), Ak10Pause=1 (pause the host's LP2 brain; keep 1).
#pragma once
#include <string>
#include <vector>

void Lp1Ak10Install();                                       // Lp1MissionInstall (mission.cpp, one marked call)
// lpc\redirect_ak10[_nosquad]_<stage>.txt when Ak10 is on and the stage has one (mission.cpp Lp1MissionPrefix): it goes
// in front of the squad's / the stage's tables. "" = none.
std::string Lp1Ak10Prefix(const std::string& stage, bool squadOn);
// true while the real uAk10 runs in this s223 load (its LP1 script sets 13/13): stage_s223.cpp's stand-in stays off
bool Lp1Ak10Active();
// Hive4 2026-12-02: the Green Eye hosts this frame (game thread; lp1_ak10fx.cpp's feet / beams), up to max; count
int Lp1Ak10Units(void** out, int max);
// Crumble2 2026-11-26: data = one of our LP1 Green Eye attack data blocks? *mask = its LP1 target word (bit 31 = it
// damages a structure)
bool Lp1Ak10DataMask(const void* data, unsigned* mask);
// Squad12 2026-12-02: the Green Eye's stomp / landing volume (LP1 data 0x00CA4188): count so far and where the last was
bool Lp1Ak10LastStomp(unsigned* seq, float pos[3]);
// Break3 2026-12-10 (s223-WC04): LP1 uAk10's two keyframed Havok spheres (lp1_ak10_body.cpp; [LP1Test] Ak10Spheres=1):
// made at a unit's set-up (one pair, as LP1's sPlanetMain +0x315160 / +0x315164), keyframed to each unit's joints 0 / 0x33
// every unit step, removed at the carcass switch / unit delete / area exit (worldAlive = false: only forget them)
void Lp1Ak10BodyMake(void* unit);
void Lp1Ak10BodyKey(void* unit);
void Lp1Ak10BodyDrop(bool worldAlive);
bool Lp1Ak10BodyState(void* out[2], long* made, long* keys);
bool Lp1Ak10BodyPos(int i, float out[3]);   // body i's centre (cm)

namespace door { struct Json; Json Ak10Command(const std::vector<std::string>& args, const std::string& agent); }
