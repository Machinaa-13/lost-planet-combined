// Photo mode (dev\photo.cpp): free camera with mouse / keys, hide HUD / weather / squad, then F12.
#pragma once

void PhotoInstall();                         // after DevInstall; nothing unless [Dev] Enabled=1
bool PhotoCapturing();                       // free camera flying: the game gets no keyboard / mouse
void PhotoMouse(long dx, long dy, long dz);  // overlay.cpp: mouse counts while capturing
void PhotoPresent();                         // overlay.cpp Present hook, every frame
void PhotoGameFrame();                       // game thread (cheats.cpp CheatsFrame)
void PhotoPanel();                           // F11 overlay section
