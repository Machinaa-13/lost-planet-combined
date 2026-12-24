#pragma once
// LP1 missions in co-op (CoopSync 2026-12-23): the host's stage orders and the guests following them (lp1_coop.cpp).
#include <string>
struct WarpLevel;

enum class Lp1CoopRole { None, Host, Guest };
const char* Lp1CoopRoleName(Lp1CoopRole r);
Lp1CoopRole Lp1CoopRoleNow();                                         // from our xlive.dll (LPC_NET_ROLE); None = solo / offline
bool Lp1CoopInCampaign();                                             // in a level (aArea_* / aEvent)
bool Lp1CoopBlocksWarp(const WarpLevel& level, std::string* why);     // Warp: a guest's own warp in the host's game (refused)
void Lp1CoopHostWarping(const WarpLevel& level);                      // Warp (game thread): the host is about to load a level
void Lp1CoopFrame();                                                  // Warp's game-thread tick, every frame
std::string Lp1CoopStatusJson();                                      // door "coop sync"
void Lp1CoopInstall();
