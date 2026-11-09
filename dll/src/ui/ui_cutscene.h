// Cine2 2026-11-08: the HUD hides during cut-scenes, subtitles stay (Chris: "hide HUD during cutscenes except
// subtitles"). Present thread. Implementation: ui_cutscene.cpp.
#pragma once
struct ImDrawList;
namespace ui {
bool CutsceneActive();                 // an LP1 demo or an LP2 cut-scene (aEvent scene / an event camera) is on screen
float CutsceneHudAlpha();              // 1 = HUD shown .. 0 = hidden; 0.3 s fades (time based: any number of calls per
                                       // frame), back at once after an LP1 demo's skip; [UI] CutsceneHud=0 = always 1
void CutsceneFadeVerts(ImDrawList* dl, int from, float a);   // scale the alpha of dl's vertices from `from` on
bool CutsceneHideFlash(void* movie);   // ui_game.cpp's Flash draw hook: true = skip this movie (an LP2 cut-scene's HUD)
extern int g_hudSubsEnd;               // ui_hud.cpp HudFrame: where this frame's subtitle vertices end (-1 = none)
}  // namespace ui
