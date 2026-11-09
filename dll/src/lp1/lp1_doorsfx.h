// LP1 door sounds in s223 (Gait 2026-11-08): lp1_doorsfx.cpp. LP2's uOm8317 runs LP1's door logic without LP1's
// sound calls; we play LP1's OM_8317 requests 12 (motor) / 13 (end clunk) around its motions, and OM_8318's on the
// end gate's 13/8. Data: work\lp1-port\lp1_doorsfx.py -> lpc\voice\OM_8317 / OM_8318. [LP1Test] DoorSfx=1,
// DoorSfxRange=40 (m).
#pragma once
#include <string>
void Lp1DoorSfxInstall();          // from Lp1MissionInstall (mission.cpp)
std::string Lp1DoorSfxStatus();    // one line for the door ("mission doorsfx"), any thread
