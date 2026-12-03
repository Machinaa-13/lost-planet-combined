// The Green Eye's move effects and foot sounds, as LP1 (Hive4, 2026-12-02; parity s223-EN04 / EN05).
// Notes: notes\engine\lp1.md "Green Eye beam, stomp / foot effects, turn (Hive4)". Data: work\lp1-port\lp1_ak10_fx.py
// (convert_moves) -> lpc\fx\ak10\ak10_moves.txt + lpc\fx\ak10\moves\*.efl.
// Switches [LP1Test]: Ak10Fx=1 (stomp / rear / muzzle / beam effects), Ak10Feet=1 (FootEffectControl: foot snow + foot SE).
#pragma once
#include <string>
#include <vector>

void Lp1Ak10FxInstall();   // from Lp1Ak10Install (lp1_ak10.cpp)

// Any thread (queued; the game thread spawns). unit = a Green Eye host lp1_ak10.cpp runs.
void Lp1Ak10FxAt(int what, void* unit, const float pos[3], float yaw);   // what: 0 stomp (0x04000069), 1 rear (0x04000103)
void Lp1Ak10FxMuzzle(void* unit);                                        // spawnBeam's 0x0200004A on the unit
void Lp1Ak10FxBeam(void* unit, int mode, const float aim[3]);            // uShellEffectA0 mode 4 / 5: start or aim
void Lp1Ak10FxBeamEnd(void* unit);                                       // the act stopped aiming (LP1's keep bit 1 off)
// beam state for lp1_ak10.cpp's beam damage: world origin and direction of `unit`'s beam this frame (false = none)
bool Lp1Ak10FxBeamRay(void* unit, float origin[3], float dir[3]);

namespace door { struct Json; Json Ak10FxStatus(); }
