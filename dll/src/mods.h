// Mods1 2026-12-23: gameplay modifiers (host rules in LPC.ini [Rules], MODIFIERS screen), mods.cpp.
#pragma once
#include <cstdint>

void ModsInstall();                              // main.cpp, after Lp1TengInstall's rules are usable (Lp1MissionInstall)
void ModsFrame();                                // game thread, every frame (dev\warp.cpp hkAreaMove)
float ModsSenseRange();                          // ENEMY SENSES: factor on an enemy sensor's reach (lp1_difficulty.cpp hkRange)
float ModsSenseAngle();                          // the same for its cone angle (hkAngle)
bool ModsBottomless(const void* weapon);         // AMMO Bottomless: this weapon's shot spends nothing (lp1_bandero.cpp SpendC)
bool ModsDoorGet(const char* name, double* v);   // door mods.*
int ModsAttackAsk();                        // ENEMY AGGRESSION: 0 = the game decides, 1 = attack, -1 = wait (lp1_attackwin.cpp)
