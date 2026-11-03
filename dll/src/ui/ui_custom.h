// Loadout & Customization screen (Tailor, 2026-11-02). Notes: notes\customization.md.
// Our own Halo-style screen replacing LP2's aCustomize / uIdCustomize (mypage\id410). Every choice is a save field in
// sGameManager (+0x501D8 .. +0x50D24); this screen reads them when it opens, writes them back on the game thread as
// you pick, and on leaving asks LP2's own save routine to persist them (sPlanetStorage 0x008646C0(3, 0), the same
// call the old screen makes). It never writes the save file itself.
//
// Wiring (each call site is marked "Tailor" there):
//   ui_menu.cpp      main menu entry LOADOUT (CustomOpen), MenuFrame draws CustomFrame while CustomActive()
//   dev\warp.cpp     CustomGameThread() in hkAreaMove (game thread, the door's safe point)
//   door\fields.cpp  custom.* fields (open the screen, pick items, read back, save)
//   ui_internal.h / ui_input.cpp  NavPrev / NavNext (Q / E, Page Up / Down, LB / RB) for the tab strip
#pragma once
#include "imgui.h"
#include <string>
#include <vector>
#include <cstdint>

namespace ui { struct InputFrame; }

void CustomOpen();             // main menu: open the screen (reads the save fields)
bool CustomActive();           // the screen is up (MenuFrame draws it instead of the main menu)
void SideArtInstall();         // ui_report.cpp: hide LP2's 32:9 side art under our panels (UiInstall calls it)
bool CustomMenuUp();           // the screen is up or its room scene is coming / going (menu music, side art)
bool CustomInRoom();           // ... and LP2's customize room (live soldier) is the scene: ui_main.cpp draws us there
void CustomRoomFrame(ImDrawList* dl, float W, float H, float dt, const ui::InputFrame& in);
void CustomFrame(ImDrawList* dl, float W, float H, float dt, const ui::InputFrame& in, unsigned nav);
void CustomGameThread();       // dev\warp.cpp hkAreaMove: names, commits, the save request

// emote wheel (ui_emote.cpp; Tailor 2026-11-02): [UI] EmoteWheel, [Controls] EmoteWheelKey / EmoteWheelPad / LastEmote
namespace ui {
void EmoteInit();              // ui_main.cpp UiInstall
bool EmoteEnabled();
bool EmoteWheelVisible();      // the wheel is up: input is ours
void EmoteFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in);  // ui_main.cpp, gameplay frames
void EmoteGameThread();        // CustomGameThread: plays the requested emote
bool EmoteDoorPlay(int slot);  // door custom.emote 0..7 (works with the wheel off too)
void LoadoutGameThread();      // ui_loadout.cpp: spawn / respawn with your loadout ([Rules] Loadouts)
int LoadoutRule();             // [Rules] Loadouts: 0 Off, 1 Found (default), 2 All
int LoadoutFound(uint32_t id); // weapon type id: 0 not found, 1 found (new, "*"), 2 found and seen (LPCUnlocks.ini)
void LoadoutMarkSeen(uint32_t id);
bool LoadoutGivable(uint32_t id);   // resident class: can be given at spawn
bool LoadoutIsGrenade(uint32_t id);
std::vector<uint32_t> LoadoutFoundList();
bool LoadoutDoorApply();       // door custom.loadout 1: give the loadout now
bool EmoteDoorWheel(bool on);  // door custom.wheel 1/0: as if the emote key were held / released
void CustomEmoteNames(std::string out[8]);  // names of the 8 equipped emotes (LP2's text; "" until loaded)
}

// door (game thread at the safe point for writes; reads from any thread)
bool CustomDoorGet(const char* what, double* v);
bool CustomDoorSet(const char* what, double v);
