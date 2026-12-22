// Menu themes (MenuTheme2 2026-12-03; design notes\menu-theme-lp.md, implementation section there).
// A theme = colour tokens + numbers (sizes, shapes, motion) + a skin (the code that draws panels, rows, cursors).
// Data: dll\src\ui\themes\<id>.theme (compiled in), overridable at run time by nativePC\lpc\ui\themes\<id>.theme.
// "halo" is the look our menus had before themes, value for value; every other theme starts from it (Base=halo).
// The colours are read through ui::col::X (ui_internal.h): references into g_tok, so a switch applies on the next frame.
#pragma once
#include "imgui.h"

namespace ui {

enum Tok : int {
    // the col:: set the menus had before themes
    TokOrange, TokOrangeText, TokIce, TokIceDim, TokMuted, TokSteel, TokSteelEdge,
    // colours that were raw IM_COL32 literals in the screens
    TokOrangeLit, TokVeil, TokShade, TokPauseVeil, TokInterVeil, TokBackdropBase, TokRowFill, TokRowFillDark,
    TokOutline, TokStripe, TokGrid, TokDanger, TokDangerDot, TokDangerText, TokDangerGauge, TokDangerReport,
    TokSquad, TokMapTint, TokMapTintTab, TokFailTint, TokFailGrid, TokFailGlow, TokFailLine, TokFailTitle,
    TokRadioIce, TokRadioSteel,
    // Lost Planet skin tokens (in Halo they exist too, unused by its skin)
    TokThermalCore, TokThermalDeep, TokEmber, TokGlow, TokSteelTop, TokSteelBot, TokEdgeHi, TokAcc2Lp1, TokAcc2Lp2,
    TokOk, TokSelText, TokHeading, TokHeadingDim,
    // Construct (Forge1 2026-12-08): in-world marker colours per item kind
    TokConSpawn, TokConWeapon, TokConVs, TokConObject, TokConSpawner, TokConLocked, TokConPiece, TokConZone, TokConTeleport,
    TokConHeat, TokConCold,   // Forge6: heat / cold zones
    TokAcc2,  // resolved, not read from the file: Acc2Lp1 or Acc2Lp2 by the game the menu is on
    TokCount
};
extern ImU32 g_tok[TokCount];

enum Num : int {
    NumFontTitle, NumFontItem, NumFontBody, NumFontSmall,  // of the screen height (fonts are built once at start)
    NumPanelTickW, NumPanelTickH, NumAccentH,              // of the Small font size
    NumBarSpeed,                                           // selection bar ease (Approach speed, 1/s)
    // Lost Planet skin
    NumChamfer, NumBrackets, NumBands, NumGridCell, NumGridAlpha, NumScanGap, NumScanAlpha, NumVignette,
    NumOrbitX, NumOrbitY, NumOrbitR, NumRingSmall, NumRingBig,
    NumBreathe, NumArrows, NumShimmer, NumRingSpin, NumRipple, NumSlide, NumPress, NumTypeIn, NumEnter, NumHover,
    NumGlow,
    NumCount
};
extern float g_num[NumCount];

enum class Skin { Halo, LostPlanet };
Skin ThemeSkin();
inline bool ThemeLp() { return ThemeSkin() == Skin::LostPlanet; }
int ThemeIndex();                   // 0 Halo, 1 Lost Planet
const char* ThemeName(int i);       // "Halo" / "Lost Planet"
int ThemeCount();
void ThemeSelect(int i, bool save); // applies now; save = write [UI] Theme
void ThemeInit();                   // UiInstall: reads [UI] Theme and the data
void ThemeEnsureLoaded();           // UiAddFonts may run first: the font sizes are theme numbers
void ThemeFrame(float dt);          // once per UI frame: clocks, the second accent follows the game
float ThemeTime();                  // seconds, the shared clock of the skin's idle motion
int ThemeGame();                    // the game the accent and the sounds follow now (1 LP1, 2 LP2)
bool ReduceMotion();                // [UI] ReduceMotion (accessibility): no breathing / shimmer / ripples
void ThemeSetReduceMotion(bool on); // the settings row
inline float TN(Num n) { return g_num[n]; }

}  // namespace ui
