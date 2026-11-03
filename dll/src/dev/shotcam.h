// Chapter-shot tools (Lens, 2026-11-02; dev\shotcam.cpp): door fields shot.* for clean screenshots.
// The camera itself is the free camera (devreecam.h, door `freecam ...`).
#pragma once
#include <cstdint>
#include <string>

struct ShotCam {
    uint8_t hideHud;     // 1 = skip every uFlash draw (HUD, reticle, subtitles, menus); ui_game.cpp's Flash hook
    uint8_t hideParty;   // 1 = every other PL_CHAR unit (AI partners) is moved onto your character each frame
    uint8_t pad[2];
};
extern ShotCam g_shotCam;

void ShotCamFrame(void* ctrlCamera);   // camera update (rebuild.cpp hkUpdate), after the game's own code
bool ShotHideHud();
std::string ShotListUnits();                                      // "line: Class count ..." per sPlanetUnit move line
bool ShotHideClass(const char* cls, bool hide, std::string* why);  // game thread: skip vtable slot 9 (draw) of a class
bool ShotClassHidden(const char* cls);
bool ShotAutoHideClass(const char* cls, bool hide, std::string* why);  // Horizon: automatic hide (LP1 weather zones)
// weather (blizzard / snowfall) = class uPlanetEffectVFRWeather (sPlanetUnit line 48): door field fx.weather
