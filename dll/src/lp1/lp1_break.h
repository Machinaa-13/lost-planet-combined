// The "LP1 breakable" (Props2, 2026-11-08): LP1-only objects that LP1 breaks (uOm86XX family: s104's warehouse door
// panels uOm8653, s223's structures uOm8604, bridge pieces uOm8637, the glass hatch uOm863f, Mission 2's windows
// uOm864a/b/c) take damage and break in our build. Notes: notes\lp1-missions.md "LP1 breakables (Props2, 2026-11-08)",
// notes\engine\lp1.md "LP1 breakables, shells as hits (Props2)".
//
// The objects themselves are Hatch's doors / Stage2's props (lp1_doors.cpp: our own uScr per object, LP1's model baked
// at its LP1 place). work\lp1-port\lp1_doors.py writes breakable=1 + life= / se= / fx= / breakflag= / breakzone= on
// their lines in lpc\<stage>\doors.txt. This module reads those lines and, every frame of an LP1 stage:
//   * hits: every LP2 shell unit (sPlanetUnit move line 0x2A: bullets, rockets, grenades, plasma) whose step this frame
//     (uCharacter mOldPos +0xC20 -> mPos +0x30; the first step from uShellBase mStartPos +0x13E0) crosses the object's
//     box takes [LP1Test] BreakBullet life (default 10, LP1 points); the step a shell died on is tested too (the bullet
//     that hit the wall behind the door). Explosions = LP2's attack volume uShellA3 (type 0x05A30000: from +0x30, to
//     +0x1430, radius = attack data (+0xD54) +0x44): BreakExplosion (300) once per object inside the radius. Melee:
//     your character in action mode 1 (+0xB78), a 1.8 m sphere 1.2 m in front of you, BreakMelee (50) once per swing.
//   * breaks when life <= 0 (life > 0 lines), when its LP1 flag is set (breakflag k:n, e.g. uOm8637 13:24), or when you
//     stand in its LP1 zone (breakzone x0,x1,z0,z1: uOm8604 userData[1] 19). A break = LP1's SE (Chime's bank cue
//     "se <bank> <request>"), an LP2 resident effect at the box centre, then Lp1DoorCommandNow(n, "open"): hidden, no
//     collision, like LP1's removal after its Havok pieces fade.
//   * LP1's 3 m rule for LP2's own uOm862e (s104's cliff rocks): LP1 0x008DD3F0 breaks one when your unit comes within
//     3 m; LP2's 0x00D56230 only has the flag rule (Hatch's mirror now copies 12/n for them: lp1_doors.py).
// Switches (LPC.ini [LP1Test]): Breakables=1 (0 = off: nothing takes damage), BreakBullet=10, BreakExplosion=300,
// BreakMelee=50, BreakRockNear=1 (the uOm862e 3 m rule), BreakLog=1.
// Door: "mission break" (read: objects, life, hits, last events), "mission break <n> hit <dmg>|break|reset".
#pragma once
#include <string>
#include <vector>

void Lp1BreakInstall();                                     // Lp1MissionInstall (mission.cpp, one marked call)
// Crumble2 2026-11-26: an Akrid's LP1 hit shape (capsule a..b, radius r cm) armed this frame with LP1 attack data (damage,
// target word, hit id): breakables inside it take the damage when the target word has bit 31, once per hit id (game thread)
int Lp1BreakShape(const float* a, const float* b, float r, float dmg, unsigned mask, unsigned key, const char* what);
// Roar4 2026-12-22: switch the walk collision of stage ScrList slot n (0..15) on / off (game thread); false when the slot
// has no collision (no row / not registered). id = its sCollision id.
bool Lp1WalkSlot(int slot, bool on, int* id);
namespace door { struct Json; Json BreakCommand(const std::vector<std::string>& args, const std::string& agent); }
