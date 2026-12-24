// Coop door (coopdoor 2026-12-23): door "coop host | join | status | cancel" (dev\coop.cpp, notes\door.md "Coop door")
#pragma once
void CoopInstall();   // main.cpp Init(), after DoorInstall(): the campaign menus' input hooks ([Dev] Door=1 only)
void CoopFrame();     // warp.cpp hkAreaMove: game thread, every frame
