// The s223 squad leader's LP1 gestures (Leader, 2026-11-26): LP1's uHm04 act mode 2 with LP1's own motions.
// Notes: notes\engine\units-and-characters.md "The squad leader's gestures (Leader)", notes\lp1-missions.md.
//
// LP1 (LostPlanetDX10.exe): the leader's brain script (cThinkNpcHm04 0x00C71DF8) says CMD B n = requestAction(2, n);
// uHm04's mode-2 handler (vtable slot 61, 0x00824950) plays bank-3 motions of motion\hm\hm04\hm04 (and bank 0's
// motion 4) on layer 0, and the script waits while the act's busy bit (+0xBEC 0x100) is set:
//   (2, 0) 0x31D loop (blend 10), busy off at once     waiting for you at the grapple foot
//   (2, 1) 0x308 (blend 5, clamp; the first 5 frames slide him onto the move target), busy until it ends, then 0x315
//          (blend 5, restarted each time it ends)    kneels and works the door lock
//   (2, 2) 0x308, then 0x316 the same way             kneels and works the glass hatch
//   (2, 3) 0x308 from frame 47 at speed -1 (blend 10), busy until frame 0      stands up
//   (2, 4) bank 0 motion 4 at speed -1, loop (blend 10), busy for one cycle      backs away from the hatch
//   (2, 6) 0x317, (2, 7) 0x31A (blend 10, once), busy until they end
// LP2 still has the class (uHm04, 0x00C20C50) and a port of that handler (uHm04::vfunc_94 0x00C21610), but it plays
// LP2's bank 3 (other motions at those numbers) and LP2's 0x10F for (2, 4). Here: work\lp1-port\lp1_leadermot.py
// converts LP1's two lists into lpc\motion\lp1_hm04.lmt, we hang it on the leader's uModel as bank 0xE
// (uModel +0xAD4[0xE]; the unit owns that reference: uModel's dtor releases every bank) and our hook on
// uHm04::vfunc_94 runs LP1's steps 0-4 / 6 / 7 with those motions and LP1's blends / frames (5 / 8 and default:
// LP2's port). [LP1Test] LeaderGestures=1 (0 = LP2's port as before, timing only in lp1_events.cpp).
#pragma once

bool Lp1LeaderMotOn();                                     // switch on, the hook in, and the motion list loaded
// Start LP1 act (2, step) on the squad member's body (squad handle): its LP2 brain is paused for it. target = where
// (2, 1) slides him (LP1 +0xC80, the script's move target), nullptr = where he stands. Requesting the step that is
// already running does nothing (LP1's requestAction: the same act is not restarted).
bool Lp1LeaderGesture(int handle, int step, const float target[3], const char* who);
bool Lp1LeaderGestureBusy(int handle);                     // LP1's busy bit: the script waits while it is set
int Lp1LeaderGestureStep(int handle);                      // the running (2, n) step, -1 = none
void Lp1LeaderGestureEnd(int handle, const char* who);     // a later act (ACT 0, a move): stand, brain back
// Squad7 2026-12-09: LP1's turn act (ACT 0x1100 = (0, 0x11), 0x00830F20) on a squad body: LP1's motion 0xC..0xF by the
// turn to turnYawDeg, the unit turned along the motion + LP1's 1.4 deg / frame pull toward aim; ends on its own (stand,
// brain back). Returns the act's length (s), < 0 = not started.
float Lp1SquadTurnMotion(int handle, float turnYawDeg, const float aim[3], const char* who);
bool Lp1SquadTurnAim(int handle, const float aim[3]);       // the move target changed under the turn
bool Lp1SquadTurning(int handle);
double Lp1BodyTurnEndedAgo(const void* unit);              // Squad7 2026-12-22: game seconds since its last turn act ended (1e9 = none)
void Lp1SquadTurnCounters(unsigned* started, unsigned* ended, unsigned* late, unsigned* cut);
void Lp1LeaderMotInstall();                                // from Lp1MissionInstall (mission.cpp)
