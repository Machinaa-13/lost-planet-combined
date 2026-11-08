// Audio volumes (Volume 2026-11-07, Chris: "can you add audio volume in the settings"). Code: ui_volume.cpp.
// Notes: notes\engine\sound.md "Volume settings (Volume, 2026-11-07)".
// LPC.ini [Audio] (personal, live, re-read every 0.5 s): MasterVolume, MusicVolume, EffectsVolume, VoiceVolume,
// MenuMusicVolume = 0..100 (%, default 100); MuteWhenUnfocused = 0 (default) / 1.
#pragma once

namespace ui {

enum VolumeKind { VolMaster, VolMusic, VolEffects, VolVoice, VolMenuMusic, VolCount };

void VolumeInstall();                 // UiInstall (ui_main.cpp), before the NewMenus switch: applies with old menus too
int VolumeGet(int kind);              // 0..100
void VolumeStep(int kind, int d);     // d = -1 / +1: 5 % steps, written to LPC.ini, heard at the next sound update
bool VolumeMuteUnfocused();           // [Audio] MuteWhenUnfocused
void VolumeToggleMuteUnfocused();
bool VolumeActive();                  // the hooks are in (false: the rows say so)

}  // namespace ui
