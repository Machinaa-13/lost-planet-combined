// Internal declarations of the ui\ module (see ui.h for what the rest of the DLL sees).
#pragma once
#include "ui.h"
#include "../lpc.h"
#include "imgui.h"
#include "ui_theme.h"  // MenuTheme2 2026-12-03: theme tokens, numbers, skin
#include "../dev/construct.h"  // Forge9 2026-12-22: ConstructMapChoice (CONSTRUCT's map screen)
#include <string>
#include <vector>
struct ID3D11Device;
struct ID3D11ShaderResourceView;

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace ui {

// ---------------------------------------------------------------- style (ui_style.cpp)
// Lost Planet colours: thermal-energy orange highlight, dark steel panels, ice-white text.
// MenuTheme2 2026-12-03: the colours come from the menu theme (ui_theme.h). Each name is a reference into the
// theme's token table, so call sites read the current theme's value; the Halo theme has the old values.
namespace col {
inline const ImU32& Orange = g_tok[TokOrange];
inline const ImU32& OrangeText = g_tok[TokOrangeText];
inline const ImU32& Ice = g_tok[TokIce];
inline const ImU32& IceDim = g_tok[TokIceDim];
inline const ImU32& Muted = g_tok[TokMuted];
inline const ImU32& Steel = g_tok[TokSteel];
inline const ImU32& SteelEdge = g_tok[TokSteelEdge];
inline const ImU32& OrangeLit = g_tok[TokOrangeLit];
inline const ImU32& Veil = g_tok[TokVeil];
inline const ImU32& Shade = g_tok[TokShade];
inline const ImU32& PauseVeil = g_tok[TokPauseVeil];
inline const ImU32& InterVeil = g_tok[TokInterVeil];
inline const ImU32& BackdropBase = g_tok[TokBackdropBase];
inline const ImU32& RowFill = g_tok[TokRowFill];
inline const ImU32& RowFillDark = g_tok[TokRowFillDark];
inline const ImU32& Outline = g_tok[TokOutline];
inline const ImU32& Stripe = g_tok[TokStripe];
inline const ImU32& Grid = g_tok[TokGrid];
inline const ImU32& Danger = g_tok[TokDanger];
inline const ImU32& DangerDot = g_tok[TokDangerDot];
inline const ImU32& DangerText = g_tok[TokDangerText];
inline const ImU32& DangerGauge = g_tok[TokDangerGauge];
inline const ImU32& DangerReport = g_tok[TokDangerReport];
inline const ImU32& Squad = g_tok[TokSquad];
inline const ImU32& MapTint = g_tok[TokMapTint];
inline const ImU32& MapTintTab = g_tok[TokMapTintTab];
inline const ImU32& FailTint = g_tok[TokFailTint];
inline const ImU32& FailGrid = g_tok[TokFailGrid];
inline const ImU32& FailGlow = g_tok[TokFailGlow];
inline const ImU32& FailLine = g_tok[TokFailLine];
inline const ImU32& FailTitle = g_tok[TokFailTitle];
inline const ImU32& RadioIce = g_tok[TokRadioIce];
inline const ImU32& RadioSteel = g_tok[TokRadioSteel];
inline const ImU32& ThermalCore = g_tok[TokThermalCore];
inline const ImU32& ThermalDeep = g_tok[TokThermalDeep];
inline const ImU32& Ember = g_tok[TokEmber];
inline const ImU32& Glow = g_tok[TokGlow];
inline const ImU32& SteelTop = g_tok[TokSteelTop];
inline const ImU32& SteelBot = g_tok[TokSteelBot];
inline const ImU32& EdgeHi = g_tok[TokEdgeHi];
inline const ImU32& Acc2Lp1 = g_tok[TokAcc2Lp1];
inline const ImU32& Acc2Lp2 = g_tok[TokAcc2Lp2];
inline const ImU32& Ok = g_tok[TokOk];
inline const ImU32& SelText = g_tok[TokSelText];  // the selected row's label
inline const ImU32& Heading = g_tok[TokHeading];  // section headings in lists (Lost Planet: the second accent)
inline const ImU32& HeadingDim = g_tok[TokHeadingDim];
inline const ImU32& Acc2 = g_tok[TokAcc2];
inline const ImU32& ConSpawn = g_tok[TokConSpawn];      // Construct markers (Forge1 2026-12-08)
inline const ImU32& ConWeapon = g_tok[TokConWeapon];
inline const ImU32& ConVs = g_tok[TokConVs];
inline const ImU32& ConObject = g_tok[TokConObject];
inline const ImU32& ConSpawner = g_tok[TokConSpawner];
inline const ImU32& ConLocked = g_tok[TokConLocked];
inline const ImU32& ConPiece = g_tok[TokConPiece];
inline const ImU32& ConZone = g_tok[TokConZone];           // Forge4: kill zones
inline const ImU32& ConTeleport = g_tok[TokConTeleport];   // Forge4: teleporters
inline const ImU32& ConHeat = g_tok[TokConHeat];           // Forge6: heat zones (T-ENG in)
inline const ImU32& ConCold = g_tok[TokConCold];           // Forge6: cold zones (T-ENG out)
}  // namespace col
// the gameplay HUD keeps its look in every theme (Chris 2026-12-03: menus + menu-like overlays only)
namespace colHud {
constexpr ImU32 Orange = IM_COL32(255, 122, 26, 255);
constexpr ImU32 OrangeText = IM_COL32(255, 176, 112, 255);
constexpr ImU32 Ice = IM_COL32(232, 240, 248, 255);
constexpr ImU32 IceDim = IM_COL32(176, 192, 206, 255);
constexpr ImU32 Muted = IM_COL32(120, 136, 150, 255);
constexpr ImU32 Steel = IM_COL32(9, 13, 19, 200);
constexpr ImU32 SteelEdge = IM_COL32(70, 86, 102, 120);
}  // namespace colHud
inline ImU32 WithA(ImU32 c, int a) { return (c & ~IM_COL32_A_MASK) | ((ImU32)(a & 255) << IM_COL32_A_SHIFT); }  // set the alpha byte

ImU32 Alpha(ImU32 c, float a);  // multiply a colour's alpha
enum class Font { Title, Item, Body, Small };
ImFont* GetFont(Font f);
float FontSize(Font f);
// text helpers on a draw list; return the advance width
float Text(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float tracking = 0.f);
float TextWidth(Font f, const char* s, float tracking = 0.f);
// HudScale2 2026-12-24: text size factor for the HUD (1 = the fonts as built). FontSize / GetFont / Text / TextWidth
// follow it; GetFont then hands out the built font nearest above the size, so scaled text stays sharp.
void SetTextScale(float k);
float TextScale();
struct TextScaleScope {
    float old;
    explicit TextScaleScope(float k) : old(TextScale()) { SetTextScale(k); }
    ~TextScaleScope() { SetTextScale(old); }
};
// HUD groups: each has its own size ([UI] HudSize<Name>, percent, 100 = today) on top of [UI] HudScale.
enum HudGroup { HgVitals, HgWeapon, HgRadar, HgReticle, HgRadio, HgNames, HgCount };
float HudGroupScale(int g);        // HudScale x the group's size
const wchar_t* HudGroupKey(int g); // its LPC.ini key: [UI] HudSizeVitals / Weapon / Radar / Reticle / Radio / Names
// the HUD drawn with sample values at screen size W x H, shrunk into a..b; hl = a group to frame (-1 none) (ui_hud.cpp)
void HudPreview(ImDrawList* dl, ImVec2 a, ImVec2 b, float W, float H, float dt, int hl);
// HudScale2 2026-12-24: positions per piece ([UI] HudPos<Piece>=dx,dy in 1/1000 of the screen height; layout screen)
int HudStyle();                // HudScale2: 0 Combined (ours), 1 LP1 classic, 2 LP2 classic ([UI] HudStyle, live)
void HudSetStyle(int st);      // writes HudStyle (+ NewHud) and applies at once
float HudSizeReached(int g);   // the size the group really draws at in the preview (0 = not drawn yet)
int HudPieceCount();
const char* HudPieceName(int p);
const wchar_t* HudPieceKey(int p);
int HudPieceGroup(int p);
void HudPiecePos(int p, float* dx, float* dy);
void HudSetPiecePos(int p, float dx, float dy);   // live, not saved (HudReloadSettings goes back to LPC.ini)
void HudSetGroupSize(int g, float k);              // live, not saved
float HudGroupSize(int g);
void HudPieceSetBox(int p, bool preview, ImVec2 lo, ImVec2 hi);   // another look (LP1 classic): where its piece drew this frame
bool HudPieceBox(int p, bool preview, ImVec2* lo, ImVec2* hi);   // where it drew last frame (preview: in the preview's own pixels)
void SetHudText(bool on);          // the HUD draws now (its text keeps Bahnschrift, also in a menu's preview)
void Panel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha);           // floating steel panel
void AccentLine(ImDrawList* dl, ImVec2 a, float w, float alpha);        // orange line under headings
float Approach(float cur, float target, float speed, float dt);         // exponential ease for transitions
// MenuTheme2 2026-12-03: skin functions. Every theme draws the shared widgets through these; the Halo skin is the
// code the screens had before themes, moved here unchanged (ui_style.cpp). The Lost Planet skin: ui_skin_lp.cpp.
// A selected row: the fill p0..p1 and the solid edge bar bx0..bx1 at the same height (bx1 <= bx0: no bar).
void SkinRowSel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float bx0, float bx1, ImU32 fill, float a, bool focus = true);
void SkinRowHover(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a);     // the mouse over an unselected row
// the big lists' bar (main menu, lobby): x..x+w at y0 (eased by the caller), height h; edge bar left of x
void SkinListBar(ImDrawList* dl, float x, float y0, float w, float h, float H, float a);
void SkinKeycap(ImDrawList* dl, ImVec2 k0, ImVec2 k1, bool hov, float a, float H);  // key hint caps
// the Lost Planet skin's pieces (ui_skin_lp.cpp)
void LpRowSel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float bx0, float bx1, float a, bool focus, bool big = false);
void LpRowHover(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a);
void LpKeycap(ImDrawList* dl, ImVec2 k0, ImVec2 k1, bool hov, float a, float H);
void LpPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool focus);
void LpAccentLine(ImDrawList* dl, ImVec2 a, float w, float alpha, float t);
ImU32 LpValueBox(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool editing, float H);
void LpButton(ImDrawList* dl, ImVec2 b0, ImVec2 b1, float a, bool sel);
void LpStrike(ImDrawList* dl, ImVec2 pos, float w, float fontSize, float a);
// a panel that can have the focus (Lost Planet: its corner brackets light up); Panel() = no focus
void PanelFocus(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool focus);
// a button plate: Halo = the fill, its 1 px edge and (sel, barW > 0) the solid bar left of it, as the screens drew them
void SkinButton(ImDrawList* dl, ImVec2 b0, ImVec2 b1, ImU32 fill, ImU32 edge, float a, bool sel, float barW = 0.f);
void SkinStrike(ImDrawList* dl, ImVec2 pos, float w, Font f, float a);   // disabled label (Lost Planet only)
// a table row (scoreboards): Halo = the fill and, for your row, the solid bar barW left of it
void SkinTableRow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 fill, float a, bool you, float barW);
void LpTableRow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float a, bool you);
// per-frame skin state (ui_skin_lp.cpp): kinds of screen drawn this frame, the backdrop layers under / over them
enum SkinKind { SkinFull = 1, SkinGrid = 2 };
void SkinSetDevice(::ID3D11Device* dev);
struct InputFrame;
void SkinNoteInput(const InputFrame& in);  // InputBegin: press flash / cursor move clocks
// menu sounds (ui_sound.cpp): Lost Planet theme only, from the game the menu is on (LP1 / LP2 bank, else ours)
enum Snd { SndMove, SndDecide, SndBack, SndChange, SndCount };
void UiSound(Snd s);
void SkinSoundInput(const InputFrame& in);  // from SkinNoteInput
void SkinSoundMouseOnRow();                  // the mouse is over a row (a click there = decide)
void ThemeSoundGameThread();                 // MusicGameThread (game thread): plays what the UI asked for
bool ThemeSoundDoorGet(const char* w, double* v);
void SkinUnmark();                         // HudScale2: this frame is not a menu after all (the full-screen HUD preview)
void SkinMark(int kind);                   // a screen of this kind is drawn this frame
void SkinFrameBegin(ImDrawList* dl, float W, float H, float dt);
void SkinUnderlay(ImDrawList* dl);         // a screen, right after its backdrop / veil: grid and orbit arc
void SkinFrameEnd(ImDrawList* dl, float W, float H);  // over everything: vignette, scanlines, letterbox bands
bool SkinMenuFrame();                      // a menu-like screen draws this frame (not a HUD-only frame)
// the Lost Planet theme's display fonts (ui_fontlp.cpp): LP2's 3rdPlanet / Signa from the player's install
void ThemeFontsSetDevice(::ID3D11Device* dev);
ImFont* LpDisplayFont(Font f);             // null = the normal font
ImFont* LpLabelFont();                     // LP2's Signa (orbit labels), null if not there
bool ThemeFontDoorGet(const char* w, double* v);

// ---------------------------------------------------------------- input (ui_input.cpp)
enum Nav : unsigned {
    NavUp = 1, NavDown = 2, NavLeft = 4, NavRight = 8, NavAccept = 16, NavBack = 32, NavTab = 64,
    NavPrev = 128, NavNext = 256,  // Tailor 2026-11-02: previous / next tab (Q / E, Page Up / Down, LB / RB)
    NavPeek = 512,                 // HudScale2: F / pad Y held = the full-screen HUD preview (settings, HUD page)
    NavX = 1024, NavY = 2048,      // HudScale2: R / pad X, Delete / pad Y (the HUD layout screen: reset piece, reset all)
    NavTrigL = 4096, NavTrigR = 8192,   // HudScale2: pad triggers (the HUD layout screen: size)
};
struct InputFrame {
    unsigned nav = 0;          // pressed this frame (with key repeat for the arrows)
    unsigned held = 0;         // held now (keyboard or controller), for hold-to-confirm
    float mouseX = 0, mouseY = 0;
    bool mouseMoved = false;   // the cursor moved this frame
    bool click = false;        // left button went down
    bool mouseDown = false;    // HudScale2: left button held (dragging)
    bool rclick = false;       // right button went down (= back)
    float wheel = 0.f;         // notches, + = up
    bool pad = false;          // the last input came from a controller (for key hints)
    bool showCursor = false;
};
void InputInstall();                       // XInput hook
void InputBegin(float w, float h, float dt, InputFrame* out);  // gather everything since the last frame
void InputReset();                         // forget held keys (on screen switches)
void SetCapture(bool on);                  // keep keyboard / mouse / pad away from the game

// Menus 2026-11-28 (Chris: "Scrolling while hovering causes it to change - you should be pressing it, then you would
// be allowed to scroll or change it with direction keys"). Every "< value >" row list (campaign lobby, MODIFIERS,
// the settings pages of the main and the pause menu) follows one rule:
//   - the mouse wheel over a list moves the highlight (the view follows); it never changes a value ...
//   - ... except on the row being EDITED: a click on a value row starts editing it (the value box lights up, the
//     arrows turn bright); then the wheel and Left / Right change it. A click on it again, Enter / A, Esc / B / right
//     click, a click elsewhere or moving to another row ends editing.
//   - a click on the < or > arrow steps the value once (a deliberate press), without editing.
//   - keyboard Left / Right and the D-pad / stick change the highlighted row's value directly, as before.
int WheelSteps(float wheel);               // notches -> whole steps (+ = up; a part notch counts as one)
void ValueEditMark();                      // a list has a row in the editing state this frame (key hints read it)
bool ValueEditingNow();
void ValueChanged();                       // a value row changed (door menu.changes counts them)
// value box behind a row's value: lit while editing; returns the arrow colour to use
ImU32 ValueBox(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha, bool editing, float H);
// door menu.hit*: where the lists drew their rows last frame (tests click / wheel at real row positions)
enum HitList { HitCampaign = 1, HitModifiers = 2, HitSettings = 3, HitPause = 4, HitModCats = 5 };  // HitPause: the pause menu's left list
// HitModCats (Roar6 2026-12-22): modifier categories 0..8, 99 BACK, 100 RESET ALL, 101 a category's RESET, 200 + c its tab
void HitRow(int list, int row, float x0, float y0, float x1, float y1, float vx0, float vx1, float lx, float rx);

// ---------------------------------------------------------------- video backdrop (ui_backdrop.cpp)
// Copies the title video from the back buffer each frame and draws it with the fill rule: same aspect = as is,
// otherwise centered at 16:9 with blurred, stretched copies of itself filling the sides.
void BackdropCapture(IDXGISwapChain* sc, bool update);
void BackdropDraw(ImDrawList* dl, float w, float h, float dim);
bool BackdropReady();
// Reel 2026-11-05: the title video per game (ui_titlevideo.cpp, [UI] TitleVideo): LP1's titlemenu1-3 or LP2's own
void TitleVideoInstall();
bool TitleVideoHold();                     // a clip is opening: keep the backdrop's last frame
int MenuGameNow();                         // ui_menu.cpp: the game the menu is on (1 LP1, 2 LP2)

// ---------------------------------------------------------------- game side (ui_game.cpp)
void GameInstall();                        // Flash draw hook, title timer hook
void GameInit();                           // reads which LP1 table this launch loaded
void SetHideFlash(bool on);                // hide every Flash screen (uFlash draw) while ours are up
bool InTitle();                            // the current scene is aTitle (or the profile is loading there, Relay)
bool InTitleScene();                       // the current scene is aTitle itself
bool ProfileLoading();                     // the profile (save) load at the title is running (Relay)
void GameKeyboardPoll();                   // game thread, once per keyboard poll

struct StageEntry {
    std::string label;     // shown in the list
    std::string shortName; // Menus 2026-11-28: the lobby's STAGE value ("Mission 1: A World of Ice - part 2"); "" = label
    std::string stageId;   // LP1: "s104" (matches a [UI] LastStage written before the names changed)
    std::string detail;    // description line
    int game = 2;          // 1 = Lost Planet (LP1 stage in LP2), 2 = Lost Planet 2
    int episode = 1, area = 8;  // LP2 area to load (LP1 stages: the area they borrow)
    int tableIndex = -1;   // LP2: area table index (for the unlock check)
    std::string lp1Table;  // LP1: redirect table file name under nativePC\lpc ("" for LP2)
    bool locked = false;
};
void BuildStageLists(std::vector<StageEntry>* lp1, std::vector<StageEntry>* lp2);
// Kit 2026-12-04: false while setup still converts this LP1 stage (nativePC\lpc\ready.txt; dev\warp.h); LP2 = true
bool Lp1EntryReady(const StageEntry& st);
// ui_pictures.cpp: chapter preview pictures (lpc\ui\chapters\<key>.png), null when there is none
void PicturesSetDevice(::ID3D11Device* dev);
::ID3D11ShaderResourceView* ChapterPicture(const StageEntry& st);
std::string PictureKey(const StageEntry& st);   // Forge10: "lp1_s104", "lp2_2_01", "dev"
void PicturesForgetMissing();                   // Forge10
float PictureAspect(::ID3D11ShaderResourceView* pic);  // width / height (16:9 if unknown)
const std::string& LoadedLp1Table();       // the LP1 table this launch runs with ("" = none)
unsigned CampaignProgress();               // sGameManager mCampaignProgressNo (furthest area index), 0 if unknown

// The single "start this stage" call (Warp: direct from the title, LP2's menus by macro as the fallback).
// difficulty = our menu's index (0 Easy .. 3 Extreme); pad = the player uses a controller (else keyboard + mouse).
// Returns false with a reason when it can't start that stage now.
bool StartCampaign(const StageEntry& st, int difficulty, bool pad, std::string* why);
struct StartProgress {     // Relay 2026-11-02: what the loading panel shows
    int step = 0, steps = 3;   // 1 session set-up, 2 loading the area, 3 ready
    std::string text, scene;
    float seconds = 0.f;
    bool direct = false, fallback = false;
};
StartProgress StartProgressNow();
void StartLoadProfile();                   // load the profile (save) at the title, no dialogs (Warp)
enum class StartState { Idle, Running, Done, Failed };
StartState StartStatus(std::string* text);
void StartCancel();
bool CanStart(std::string* why);           // Warp would take a start now (title screen or gameplay); else why not
// Forge9 2026-12-22: CONSTRUCT's map screen starts the editor's session (ui_game.cpp; the loading panel follows it)
bool StartConstruct(const ConstructMapChoice& m, const std::string& stem, const std::string& name, bool cont, int mission, bool pad, std::string* why);

// ---------------------------------------------------------------- settings (ui_settings.cpp)
std::wstring Ini();
int IniInt(const wchar_t* sec, const wchar_t* key, int def);
std::string IniStr(const wchar_t* sec, const wchar_t* key, const char* def);
void IniWrite(const wchar_t* sec, const wchar_t* key, const char* value);

// ---------------------------------------------------------------- screens (ui_menu.cpp)
void MenuFrame(ImDrawList* dl, float w, float h, float dt, const InputFrame& in);
bool MenuWantsFrame();
void MenuSetBlurHooked(bool on);           // the motion-blur hook exists (the game started with blur off)
// Atrium 2026-11-02: the settings rows, shared with the in-game pause menu (ui_ingame.cpp)
int SettingsRows();
const char* SettingsLabel(int i);
const char* SettingsHelp(int i);
bool SettingsLive(int i);
bool SettingsIsToggle(int i);              // Enter / click toggles it
void SettingsValue(int i, char* out, size_t n);
void SettingsStep(int i, int d);
// Atrium 2026-11-02: in-game pause menu (ui_ingame.cpp; public part in ui_ingame.h)
void IngameFrame(ImDrawList* dl, float w, float h, float dt, const InputFrame& in);
bool IngameCapturing();
// Menus 2026-11-28: the pause menu's MODIFIERS page (ui_menu.cpp's rule list; the host rule CHANGE RULES MID-GAME = On)
bool PauseRulesShown(bool* readOnly);      // the page exists now; *readOnly = we are a guest (the host's rules)
bool PauseRulesFrame(ImDrawList* dl, const InputFrame& in, unsigned* nav, float a, float dt, float x, float y, float w,
                     float bottom, float H, bool active);   // true = the mouse used the list
void PauseRulesOpen();
}  // namespace ui
void IngameAlertFrame(ImDrawList* dl, float w, float h, float dt, const ui::InputFrame& in);  // Atrium 2026-11-02
void ReportFrame(ImDrawList* dl, float w, float h, float dt, const ui::InputFrame& in);       // Atrium 2026-11-02 (ui_report.cpp)
bool Lp1HintCardVisible();                                                                     // LP1's hint screens (ui_lp1hint.cpp)
bool Lp1HintCardModal();                                                                       // solo: modal (co-op: an overlay, input to the game)
void Lp1HintFrame(ImDrawList* dl, float w, float h, float dt, const ui::InputFrame& in);      // (modal: pauses, takes the input)
// Continue 2026-11-25: LP1's death -> MISSION FAILED -> Retry / Restart / Quit on LP1 stages (ui_lp1continue.cpp)
bool Lp1ContinueCapturing();                                                                   // from the death until the reload: input held
bool Lp1ContinueWantsPause();                                                                  // the screen is up: the stage holds (LP1: no play behind it)
bool Lp1ContinueVisible();                                                                     // the screen or its fades are drawn
void Lp1ContinueFrame(ImDrawList* dl, float w, float h, float dt, const ui::InputFrame& in);
void Lp1ContinueGameThread();                                                                  // IngameGameThread
bool Lp1ContinueDoorGet(const char* what, double* v);                                          // ui.lp1continue*
bool Lp1ContinueDoorSet(const char* what, double v);
namespace ui {
::ID3D11ShaderResourceView* UiPicture(const std::string& rel);  // Atrium 2026-11-02: lpc\ui\<rel>.png, cached (ui_pictures.cpp)
// PostArrow 2026-12-23 (ui_postarrow.cpp): LP1's arrow to the next data post. Once per HUD frame with your position (cm);
// true while visible: the target's world yaw (atan2(x, z)) and the alpha (0..0.88, fades by time).
bool PostArrowUpdate(const float me[3], bool on, float* targetYaw, float* alpha);
const char* PostArrowPicture();   // lpc\ui\ relative path of LP1's arrow sprite
int ConfirmBox(ImDrawList* dl, float W, float H, float a, float t, const std::string& text, int type, int* sel,
               const InputFrame& in, unsigned nav);  // Atrium 2026-11-02: the shared quit / alert box (ui_ingame.cpp)
// Forge9 2026-12-22: the name box (ui_namebox.cpp): typing, our on-screen keys (controller / mouse), suggested names.
// Open it, then call NameBoxFrame every frame while NameBoxIsOpen(): 1 done (*out = the text), 2 cancelled, 0 not yet.
void NameBoxOpen(const std::string& title, const std::string& initial, const std::vector<std::string>& suggestions,
                 const std::vector<std::string>& taken, size_t maxLen = 40);
bool NameBoxIsOpen();
int NameBoxFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in, std::string* out);
std::string NameBoxText();
bool NameBoxInject(const char* text, int action);   // door: typed text; action 1 Enter, 2 Esc, 3 clear
bool PadBackHeld();                        // Atrium 2026-11-02: controller Back held now (ui_input.cpp; the Tab overlay)

// ---------------------------------------------------------------- in-game HUD (ui_hud.cpp, Vista 2026-11-02)
void HudInstall();                         // UiInstall: reads [UI] NewHud / Hud*, hooks the cockpit
bool HudFlashDraw(void* movie);            // ui_game.cpp Flash draw hook: true = skip (a cockpit movie we replace)
bool HudWantsFrame();                      // gameplay with our HUD on
void HudLifeChanged(BYTE* unit, float before, float after);  // damage numbers (UiHudLifeChanged)
void HudFrame(ImDrawList* dl, float W, float H, float dt);
void ReloadBarFrame(ImDrawList* dl, float W, float H, float dt);  // ui_reload.cpp (Snap 2026-11-02): active reload bar
bool ReloadBarWanted();

extern bool g_enabled;  // [UI] NewMenus

}  // namespace ui
