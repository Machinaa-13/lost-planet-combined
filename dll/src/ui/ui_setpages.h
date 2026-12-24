// Settings pages (Keys, 2026-11-02): the one SETTINGS screen of the main menu (ui_menu.cpp) and of the in-game Start
// menu (ui_ingame.cpp), Halo / Reach style: a tab strip (Q / E, Page Up / Down, LB / RB, or click) over pages
// CONTROLS, KEYBINDS, CAMERA, GAMEPLAY, HUD, AUDIO, DISPLAY. Every row shows its live value and a help line; changes
// are written to LPC.ini at once and applied live where the module that owns them reads them live (the help line says
// "Applies now" / "Next start" / "Coming later"). Personal settings only: host rules stay in the campaign lobby's
// MODIFIERS. Notes: notes\new-ui.md "Settings pages and keybinds".
#pragma once
#include "ui_internal.h"
#include <string>

namespace ui {

enum SetPage { PControls, PKeybinds, PCamera, PGameplay, PHud, PAudio, PDisplay, PCount };

// what one row shows (filled by the page tables here, or by ui_keys.cpp for KEYBINDS)
struct SetRowView {
    std::string label, value, value2;  // value2: a second column (KEYBINDS: the controller button)
    const char* help = "";
    std::string note;                  // extra line under the help (conflicts, what LP2 calls it, ...)
    bool header = false;               // a section title, not selectable
    bool grey = false;                 // coming later / not available now
    bool keycaps = false;              // draw value / value2 as key caps (KEYBINDS)
    bool blink = false;                // waiting for a key
    bool warn = false;                 // value in orange (a shared key)
    bool arrows = true;                // < > on the selected row
    int applies = 0;                   // 0 now, 1 next start, 2 coming later, 3 action (Enter)
};

// The settings area inside (x, y) .. (x + w, bottom). helpX / helpW >= 0: the help goes into its own panel there
// (main menu, right side); < 0: under the list (pause menu). active = the list has the keyboard / controller focus
// (the pause menu's content focus). Takes the nav bits it uses out of *nav (and all of them while a key is being
// captured, so Esc / B cancel the rebind instead of leaving the screen). Returns true when the mouse used the list
// (the pause menu then gives it the focus).
bool SettingsPagesFrame(ImDrawList* dl, const InputFrame& in, unsigned* nav, float a, float dt, float H, float x, float y,
                        float w, float bottom, float helpX, float helpY, float helpW, bool active);
void SettingsPagesOpen(int page = -1);  // reset the selection (page -1 = keep the page)
int SettingsPagesPage();
bool SettingsPagesBusy();               // a rebind is waiting for its key (callers ignore Back)
int SettingsPagesSel();                 // Expo 2026-11-07: the selected row of the page showing (door keys.sel)
bool SettingsPagesSelect(int row);      // Expo 2026-11-07: select a row (headers refused), scrolls to it
// HudScale2 2026-12-24: hold F / pad Y on the HUD page = the menu goes away, the HUD with sample values at its real size
struct InputFrame;
bool SettingsPagesPeek(const InputFrame& in);   // once per menu frame; true = draw HudPeekFrame instead of the menu
void HudPeekFrame(struct ImDrawList* dl, float W, float H, float dt, bool backdrop, const InputFrame& in);   // or the layout screen
// HudScale2 2026-12-24: the HUD layout screen (ui_hudlayout.cpp), opened by the HUD page's EDIT LAYOUT row
void HudLayoutOpen();
bool HudLayoutIsOpen();
bool HudLayoutFrame(struct ImDrawList* dl, float W, float H, float dt, const InputFrame& in, bool backdrop);
bool HudLayoutDoorGet(const char* w, double* v);
bool HudLayoutDoorSet(const char* w, double v);
bool SettingsPagesOnHud();                      // the HUD page showed last frame (key hint)
bool SettingsPagesPeekShown();                  // door keys.peek
void SettingsPagesPeekForce(bool on);           // door keys.peek: test input
bool SettingsPagesStep(int d);          // Expo 2026-11-07: left (-1) / right (+1) on the selected row, as the menu does
int SettingsPagesEditRow();             // Menus 2026-11-28: the row being edited (click-to-edit), -1 none

// in-game hint mode row (ui_ingame.cpp, Atrium's [UI] Hints)
bool IngameHintsRowAvailable();
void IngameHintsRowValue(char* out, size_t n);
void IngameHintsRowStep(int d);

void HudReloadSettings();               // ui_hud.cpp: re-read the [UI] Hud* keys (live HUD options)
}  // namespace ui
