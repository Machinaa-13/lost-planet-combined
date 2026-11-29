// LP1 break / collapse sequences (Crumble, 2026-11-24; WP-Q). See lp1_crumble.cpp and notes\lp1-missions.md
// "Break and collapse sequences as LP1 (Crumble, 2026-11-24)". Data: lpc\<stage>\crumble.txt + frames and
// lpc\crumble\*.efl (work\lp1-port\lp1_crumble.py).
#pragma once
#include <string>
#include <vector>

void Lp1CrumbleInstall();   // Lp1MissionInstall (mission.cpp, one call)
// lp1_break.cpp's Break(): door n (LP1 class cls, LP1 record position pos, yaw deg) breaks now. true = a sequence plays
// (flipbook + LP1's effects; the door hides itself at the end), false = no sequence: the old instant hide.
bool Lp1CrumbleBreak(int n, const char* cls, const float pos[3], float yawDeg, bool quiet);
void Lp1CrumbleReset(int n);   // "mission break <n> reset": the door's own model back
namespace door { struct Json; Json CrumbleCommand(const std::vector<std::string>& args, const std::string& agent); }
// Crumble2 2026-11-24: LP1's break pieces live in LP2's Havok (lp1_crumble_live.cpp; [LP1Test] CrumbleLive=1).
// Lp1CrumbleBreak tries it first for uOm863f / uOm8604; false (+ why) = the flipbook / approximate bake as before.
void Lp1CrumbleLiveInstall();
bool Lp1CrumbleLiveOn();
bool Lp1CrumbleLiveBreak(int n, const char* cls, const float pos[3], float yawDeg, std::string* why);
void Lp1CrumbleLiveReset(int n);
// Crumble5 2026-11-28: where the hit that breaks door n landed (LP1 uses its damage info position as the break centre;
// uOm8637's collapse spreads from it). Call right before the break; without it the object's own position is used.
void Lp1CrumbleHitAt(int n, const float p[3]);
void Lp1CrumbleLiveJson(door::Json& j);
