// Settings pages (Keys, 2026-11-02): see ui_setpages.h. One table per page; every row reads its value live from
// where its module keeps it (feel::g_set, g_cfg, LPC.ini) and writes LPC.ini at once.
// Chris 2026-11-02: "crouch should be toggle by default (it is: [Controls] CrouchToggle=1), also that should be in the
// settings; keybinds should have their own page in the settings."
#include "ui_setpages.h"
#include "ui_keys.h"
#include "ui_hud_lp1.h"  // HudScale2 2026-12-24: LP1 CLASSIC: files there, its sizes
#include "ui_volume.h"  // Volume 2026-11-07: the AUDIO page's volume rows
#include "../feel/feel.h"
#include "../dev/construct.h"   // Forge8: Construct's auto-save row
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

void TabReloadKeys();   // ui_tab.cpp: re-read [Controls] ScoreboardKey / ScoreboardPad

namespace ui {
extern bool g_emoteOn;  // ui_emote.cpp: [UI] EmoteWheel
bool MenuBlurHooked();  // ui_menu.cpp: the motion-blur hook exists (the game started with blur off)

namespace {

// ---------------------------------------------------------------- helpers
bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}
float Wrapped(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float wrap) {
    dl->AddText(GetFont(f), FontSize(f), pos, c, s, nullptr, wrap);
    return GetFont(f)->CalcTextSizeA(FontSize(f), FLT_MAX, wrap, s).y;
}
std::string Fit(Font f, std::string s, float maxW, float tracking = 0.f) {
    if (maxW <= 0.f || TextWidth(f, s.c_str(), tracking) <= maxW) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str(), tracking) > maxW) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}
void Put(char* o, size_t n, const char* s) { sprintf_s(o, n, "%s", s); }
void OnOff(char* o, size_t n, bool v) { Put(o, n, v ? "On" : "Off"); }
void WriteF(const wchar_t* sec, const wchar_t* key, float v) { char b[32]; sprintf_s(b, "%.4g", v); IniWrite(sec, key, b); }
void WriteI(const wchar_t* sec, const wchar_t* key, int v) { char b[16]; sprintf_s(b, "%d", v); IniWrite(sec, key, b); }
float Step(float v, int d, float st, float lo, float hi) { return fmaxf(lo, fminf(hi, roundf((v + d * st) / st) * st)); }
float IniF(const wchar_t* sec, const wchar_t* key, const char* def) { return (float)atof(IniStr(sec, key, def).c_str()); }
int Cycle(int cur, int d, int n) { return ((cur + (d ? d : 1)) % n + n) % n; }
int Pick(const std::string& v, const char* const* opts, int n) {
    for (int i = 0; i < n; i++) if (!_stricmp(v.c_str(), opts[i])) return i;
    return 0;
}
void Hud(const wchar_t* key, const char* v) { IniWrite(L"UI", key, v); HudReloadSettings(); }
void HudFlag(const wchar_t* key, int def, int d) { (void)d; Hud(key, IniInt(L"UI", key, def) ? "0" : "1"); }

struct PRow {
    const char* label;
    const char* help;
    int applies;                      // 0 now, 1 next start, 2 coming later, -1 = section header
    void (*value)(char*, size_t);
    void (*step)(int);
    bool (*grey)();                   // null = never
};
#define V [](char* o, size_t n)
#define S [](int d)
#define HEADER(t) {t, "", -1, nullptr, nullptr, nullptr}
#define LATER(t, h) {t, h, 2, V { Put(o, n, "-"); }, nullptr, nullptr}

// ---------------------------------------------------------------- CONTROLS
const PRow kControls[] = {
    HEADER("MOUSE"),
    {"MOUSE SENSITIVITY", "Camera turn per mouse count on foot, as a multiple of our default (0.05 degrees per count). "
                          "Raw input: no acceleration, no dead zone.", 0,
     V { sprintf_s(o, n, "%.2fx", feel::g_set.sensFoot / 0.05f); },
     S { auto& s = feel::g_set; s.sensFoot = Step(s.sensFoot, d, 0.0025f, 0.005f, 0.25f); WriteF(L"Mouse", L"Sensitivity", s.sensFoot); }, nullptr},
    {"AIM SENSITIVITY", "The same while aiming or zoomed (default 0.035 degrees per count, divided by the zoom).", 0,
     V { sprintf_s(o, n, "%.2fx", feel::g_set.sensAim / 0.035f); },
     S { auto& s = feel::g_set; s.sensAim = Step(s.sensAim, d, 0.0025f, 0.005f, 0.25f); WriteF(L"Mouse", L"AimSensitivity", s.sensAim); }, nullptr},
    {"VITAL SUIT SENSITIVITY", "Camera turn in a Vital Suit and its gunner seats (default 0.05 degrees per count).", 0,
     V { sprintf_s(o, n, "%.2fx", feel::g_set.sensVS / 0.05f); },
     S { auto& s = feel::g_set; s.sensVS = Step(s.sensVS, d, 0.0025f, 0.005f, 0.25f); WriteF(L"Mouse", L"VSSensitivity", s.sensVS); }, nullptr},
    {"VERTICAL SENSITIVITY", "Up / down turn speed as a share of left / right.", 0,
     V { sprintf_s(o, n, "%.2fx", feel::g_set.yScale); },
     S { auto& s = feel::g_set; s.yScale = Step(s.yScale, d, 0.05f, 0.25f, 4.f); WriteF(L"Mouse", L"VerticalScale", s.yScale); }, nullptr},
    {"INVERT MOUSE Y", "Push the mouse forward to look down.", 0, V { OnOff(o, n, feel::g_set.invertY); },
     S { (void)d; auto& s = feel::g_set; s.invertY = !s.invertY; IniWrite(L"Mouse", L"InvertY", s.invertY ? "1" : "0"); }, nullptr},
    {"AIM SLOWS WITH ZOOM", "While zoomed, the aim sensitivity is divided by the zoom, so the reticle moves the same "
                            "distance on screen at every zoom.", 0, V { OnOff(o, n, feel::g_set.aimScaleWithZoom); },
     S { (void)d; auto& s = feel::g_set; s.aimScaleWithZoom = !s.aimScaleWithZoom; IniWrite(L"Mouse", L"AimScaleWithZoom", s.aimScaleWithZoom ? "1" : "0"); }, nullptr},
    {"RAW MOUSE INPUT", "On: mouse counts go straight to the camera, the same at any frame rate. Off: LP2's original "
                        "mouse-as-stick (frame-rate dependent, with a dead zone).", 0, V { OnOff(o, n, feel::g_set.rawMouse); },
     S { (void)d; auto& s = feel::g_set; s.rawMouse = !s.rawMouse; IniWrite(L"Mouse", L"RawMouse", s.rawMouse ? "1" : "0"); }, nullptr},
    {"RETICLE", "Locked: the camera turns the moment the mouse moves, reticle stays centered. "
                "Free: LP2's original drifting reticle.", 0, V { Put(o, n, feel::g_set.lockedReticle ? "Locked" : "Free"); },
     S { (void)d; auto& s = feel::g_set; s.lockedReticle = !s.lockedReticle; IniWrite(L"Feel", L"Reticle", s.lockedReticle ? "Locked" : "Free"); }, nullptr},
    HEADER("MOVEMENT"),
    {"CROUCH", "Toggle: press the crouch key to crouch, press again to stand. Hold: crouch while the key is held. "
               "Pressed while moving it rolls. The key itself is on the KEYBINDS page.", 0,
     V { Put(o, n, feel::g_set.crouchKey == 0 ? "LP2's own (hold)" : feel::g_set.crouchToggle ? "Toggle" : "Hold"); },
     S { (void)d; auto& s = feel::g_set; if (!s.crouchKey) return; s.crouchToggle = !s.crouchToggle; IniWrite(L"Controls", L"CrouchToggle", s.crouchToggle ? "1" : "0"); },
     [] { return feel::g_set.crouchKey == 0; }},
    {"QUICK TURN (MOUSE / KEYBOARD)", "LP2's quarter-turn keys on mouse and keyboard (QUICK TURN LEFT / RIGHT on the "
                                      "KEYBINDS page). Off by default: the mouse turns.", 0, V { OnOff(o, n, feel::g_set.quickTurnMK); },
     S { (void)d; auto& s = feel::g_set; s.quickTurnMK = !s.quickTurnMK; IniWrite(L"Feel", L"QuickTurnMouseKeyboard", s.quickTurnMK ? "1" : "0"); }, nullptr},
    {"EMOTE WHEEL", "Ours: tap the emote key for your last emote, hold it for the wheel (key on the KEYBINDS page). Off: "
                    "the key goes to LP2 (its emote 1).", 0, V { OnOff(o, n, g_emoteOn); },
     S { (void)d; g_emoteOn = !g_emoteOn; IniWrite(L"UI", L"EmoteWheel", g_emoteOn ? "1" : "0"); }, nullptr},
    HEADER("CONTROLLER"),
    {"SPRINT ON STICK CLICK", "Hold the left stick in while moving forward to sprint.", 0, V { OnOff(o, n, feel::g_set.sprintPad); },
     S { (void)d; auto& s = feel::g_set; s.sprintPad = !s.sprintPad; IniWrite(L"Controls", L"SprintPad", s.sprintPad ? "1" : "0"); }, nullptr},
    {"QUICK TURN (CONTROLLER)", "LP2's quick turn on the controller.", 0, V { OnOff(o, n, feel::g_set.quickTurnPad); },
     S { (void)d; auto& s = feel::g_set; s.quickTurnPad = !s.quickTurnPad; IniWrite(L"Feel", L"QuickTurnController", s.quickTurnPad ? "1" : "0"); }, nullptr},
    {"SCOREBOARD ON BACK", "Hold the controller's Back for the scoreboard and map in gameplay (the new pause menu). Off: "
                           "Back goes to LP2.", 0,
     V { std::string p = IniStr(L"Controls", L"ScoreboardPad", "Back"); OnOff(o, n, !_stricmp(p.c_str(), "Back") || !_stricmp(p.c_str(), "View")); },
     S { (void)d; std::string p = IniStr(L"Controls", L"ScoreboardPad", "Back");
         bool on = !_stricmp(p.c_str(), "Back") || !_stricmp(p.c_str(), "View"); IniWrite(L"Controls", L"ScoreboardPad", on ? "None" : "Back"); TabReloadKeys(); }, nullptr},
    LATER("CONTROLLER BUTTON LAYOUT", "Remapping the controller's buttons (LP2's own control types) comes later."),
};

// ---------------------------------------------------------------- CAMERA
const PRow kCamera[] = {
    {"FIELD OF VIEW", "Field of view on foot in third person, in degrees (vertical). Game default is 45. Cutscenes keep "
                      "their framing.", 0,  // Visor2 2026-11-06: help names the mode
     V { if (g_cfg.fov <= 0.f) Put(o, n, "Game default"); else sprintf_s(o, n, "%.0f", g_cfg.fov); },
     S { float f = g_cfg.fov; if (f <= 0.f) f = d > 0 ? 46.f : 0.f; else { f += d; if (f < 30.f) f = 0.f; if (f > 110.f) f = 110.f; }
         g_cfg.fov = f; WriteF(L"Camera", L"FOV", f); }, nullptr},
    // Visor2 2026-11-06: the Vital Suit FOV is real now (camera.cpp ModeFov); keep it at index 1 (MOTION BLUR = 2 below)
    {"FIELD OF VIEW IN A VITAL SUIT", "Field of view in Vital Suits and gunner seats, in degrees. LP2's own is 32 (a "
                                      "closer view than on foot). Scaled = LP2's, widened as much as on foot. Eases over "
                                      "when you get in or out.", 0,
     V { if (feel::g_set.fovVS <= 0.f) sprintf_s(o, n, "Scaled (%.0f)", (g_cfg.fov > 0.f ? g_cfg.fov : 45.f) * 32.f / 45.f);
         else sprintf_s(o, n, "%.0f", feel::g_set.fovVS); },
     S { auto& s = feel::g_set; float f = s.fovVS;
         if (f <= 0.f) f = d > 0 ? roundf((g_cfg.fov > 0.f ? g_cfg.fov : 45.f) * 32.f / 45.f) + 1.f : 0.f;
         else { f += d; if (f < 30.f) f = 0.f; if (f > 110.f) f = 110.f; }
         s.fovVS = f; WriteF(L"Camera", L"FOVVitalSuit", f); }, nullptr},
    {"MOTION BLUR", "Camera motion blur, everywhere including cutscenes.", 0, V { OnOff(o, n, !feel::g_set.blurOff); },
     S { (void)d; auto& s = feel::g_set; s.blurOff = !s.blurOff; IniWrite(L"Feel", L"MotionBlur", s.blurOff ? "0" : "1"); }, nullptr},
    {"QUICK TURN SPEED", "Seconds per quick turn. LP2's own is 5 game frames.", 0,
     V { if (feel::g_set.quickTurnTime <= 0.f) Put(o, n, "LP2's"); else sprintf_s(o, n, "%.2f s", feel::g_set.quickTurnTime); },
     S { auto& s = feel::g_set; s.quickTurnTime = Step(s.quickTurnTime, d, 0.05f, 0.f, 1.f); WriteF(L"Feel", L"QuickTurnTime", s.quickTurnTime); }, nullptr},
    LATER("CAMERA DISTANCE", "How far the camera sits behind your character."),
    LATER("CAMERA HEIGHT", "How high the camera sits."),
    LATER("SHOULDER SWAP", "Camera over the left or right shoulder."),
    LATER("CAMERA SHAKE", "Shake from explosions, landings and Vital Suit steps."),
    // Stride2 2026-11-03: LP2's only automatic camera turn is its dash swinging the camera behind you ([Feel] CameraFree)
    {"AUTO-CENTER", "LP2's dash swings the camera behind you. Off = only you turn the camera.", 0,
     V { OnOff(o, n, !feel::g_set.cameraFree); },
     S { (void)d; auto& s = feel::g_set; s.cameraFree = !s.cameraFree; IniWrite(L"Feel", L"CameraFree", s.cameraFree ? "1" : "0"); }, nullptr},
    // Optic 2026-11-08: Chris "give LP1 stages LP1's camera - as an option" (feel\lp1camera.cpp)
    {"LP1 CAMERA STYLE", "On LP1 stages. Combined: LP2's over-the-shoulder camera everywhere. LP1: LP1's own camera "
                         "(centered behind you, level, further back, LP1's Vital Suit views, aim narrows the view "
                         "without moving the camera). Its field of view is LP1's 50 unless you set FIELD OF VIEW.", 0,
     V { Put(o, n, feel::g_set.lp1CamStyle ? "LP1" : "Combined"); },
     S { (void)d; auto& s = feel::g_set; s.lp1CamStyle = s.lp1CamStyle ? 0 : 1; IniWrite(L"Camera", L"Lp1CameraStyle", s.lp1CamStyle ? "1" : "0"); }, nullptr},
    // Visor 2026-11-05: first-person camera prototype (feel\firstperson.cpp)
    {"FIRST PERSON", "View from your character's eyes on foot. Rolls, grapple, Vital Suits, knockdowns and cutscenes switch "
                     "to third person by themselves. Toggle in game: KEYBINDS > FIRST PERSON (B).", 0,
     V { OnOff(o, n, feel::g_set.firstPerson); },
     S { (void)d; auto& s = feel::g_set; s.firstPerson = !s.firstPerson; IniWrite(L"Feel", L"FirstPerson", s.firstPerson ? "1" : "0"); }, nullptr},
    {"FIRST-PERSON FIELD OF VIEW", "Field of view in first person, in degrees (vertical, like FIELD OF VIEW). "
                                   "Aiming still zooms from it.", 0,
     V { if (feel::g_set.fpFov <= 0.f) Put(o, n, "Same as on foot"); else sprintf_s(o, n, "%.0f", feel::g_set.fpFov); },
     S { auto& s = feel::g_set; float f = s.fpFov;
         if (f <= 0.f) f = d > 0 ? (g_cfg.fov > 0.f ? g_cfg.fov : 45.f) + 1.f : 0.f;
         else { f += d; if (f < 30.f) f = 0.f; if (f > 110.f) f = 110.f; }
         s.fpFov = f; WriteF(L"Camera", L"FOVFirstPerson", f); }, nullptr},
    // Visor2 2026-11-06: Chris "a lot of bobbing ... adjust the viewmodel" (feel\firstperson.cpp)
    {"FIRST-PERSON HEAD BOB", "How much of your character's step motion the view follows. 0% = steady (like a PC "
                              "shooter), 100% = the head's full motion. Crouch and jumps always show.", 0,
     V { sprintf_s(o, n, "%.0f%%", feel::g_set.fpBob * 100.f); },
     S { auto& s = feel::g_set; s.fpBob = Step(s.fpBob, d, 0.05f, 0.f, 1.f); WriteF(L"Feel", L"FirstPersonBob", s.fpBob); }, nullptr},
    {"WEAPON POSITION: SIDE", "Moves your arms and gun left / right in first person, in cm (the view moves the other "
                              "way: LP2 draws one body). Aim stays on the reticle.", 0,
     V { sprintf_s(o, n, "%+.0f cm", feel::g_set.fpViewX); },
     S { auto& s = feel::g_set; s.fpViewX = Step(s.fpViewX, d, 1.f, -15.f, 15.f); WriteF(L"Feel", L"FirstPersonViewX", s.fpViewX); }, nullptr},
    {"WEAPON POSITION: HEIGHT", "Moves your arms and gun up / down in first person, in cm.", 0,
     V { sprintf_s(o, n, "%+.0f cm", feel::g_set.fpViewY); },
     S { auto& s = feel::g_set; s.fpViewY = Step(s.fpViewY, d, 1.f, -15.f, 15.f); WriteF(L"Feel", L"FirstPersonViewY", s.fpViewY); }, nullptr},
    {"WEAPON POSITION: DISTANCE", "Moves your arms and gun further away (+) or closer (-) in first person, in cm.", 0,
     V { sprintf_s(o, n, "%+.0f cm", feel::g_set.fpViewZ); },
     S { auto& s = feel::g_set; s.fpViewZ = Step(s.fpViewZ, d, 1.f, -15.f, 20.f); WriteF(L"Feel", L"FirstPersonViewZ", s.fpViewZ); }, nullptr},
};

// ---------------------------------------------------------------- GAMEPLAY (personal feel; host rules are MODIFIERS)
const PRow kGameplay[] = {
    HEADER("FEEL"),
    // Menus 2026-11-28 (Chris: host modifiers are set in the campaign lobby ONLY): the [Rules] rows that were here
    // (swap while moving / sprinting, reload canceling / through a jump, grapple in the air / range / chain, shoot while
    // grappling, sprint any direction, LP1 AI partners, squad weapon drops, T-ENG supplier) live only in MODIFIERS now.
    {"SWAP IN THE AIR", "Swap weapons mid-jump (and in other moves), on the upper body.", 0, V { OnOff(o, n, feel::g_set.swapInAir); },
     S { (void)d; auto& s = feel::g_set; s.swapInAir = !s.swapInAir; IniWrite(L"Feel", L"SwapInAir", s.swapInAir ? "1" : "0"); }, nullptr},
    // Post2 2026-11-06: data posts (feel\datapost.cpp), personal
    {"DATA POST: HOLD TO ACTIVATE", "Holding the action key or button at a data post captures it as fast as tapping quickly. "
                                    "Off: LP2's own (a held key counts once, so you have to tap).", 0,
     V { OnOff(o, n, feel::g_set.dataPostHold); },
     S { (void)d; auto& s = feel::g_set; s.dataPostHold = !s.dataPostHold; IniWrite(L"Feel", L"DataPostHold", s.dataPostHold ? "1" : "0"); }, nullptr},
    // Mods1 2026-12-23: no button mashing (feel\holdmash.cpp), personal
    {"HOLD INSTEAD OF MASHING", "Accessibility: hold the key or button instead of tapping it fast when you repair a Vital Suit, "
                                "and hold any direction when something has caught you. Off: LP2's own (tap).", 0,
     V { OnOff(o, n, feel::g_set.holdToMash); },
     S { (void)d; auto& s = feel::g_set; s.holdToMash = !s.holdToMash; IniWrite(L"Feel", L"HoldToMash", s.holdToMash ? "1" : "0"); }, nullptr},
    HEADER("PARTNERS AND HINTS"),
    {"PARTNER CATCH-UP", "AI partners left far behind are moved up to you (offline).", 1,
     V { OnOff(o, n, IniInt(L"Coop", L"PartnerCatchUp", 1) != 0); },
     S { (void)d; IniWrite(L"Coop", L"PartnerCatchUp", IniInt(L"Coop", L"PartnerCatchUp", 1) ? "0" : "1"); }, nullptr},
    {"TUTORIAL HINTS", "LP2's message posts as a small card at the side; the game keeps running. Only new ones: posts you "
                       "have read before stay quiet. Every hint is kept under HINTS in the pause menu.", 0,
     V { IngameHintsRowValue(o, n); }, S { IngameHintsRowStep(d); }, [] { return !IngameHintsRowAvailable(); }},
    {"START COUNTDOWN", "Seconds of the Halo-style countdown before a campaign start (tap Esc / B to cancel).", 0,
     V { int c = IniInt(L"UI", L"Countdown", 5); if (c <= 0) Put(o, n, "Off"); else sprintf_s(o, n, "%d s", c); },
     S { int c = IniInt(L"UI", L"Countdown", 5) + d; if (c < 0) c = 0; if (c > 10) c = 10; WriteI(L"UI", L"Countdown", c); }, nullptr},
    // Forge8 2026-12-22 (ForgeCheck 9): Construct's auto-save ([Construct] AutoSaveMinutes; live). Its copy is
    // lpc\construct\<map>.autosave.json, offered when you open Construct on that map and it is newer than the save
    HEADER("CONSTRUCT"),
    {"AUTO-SAVE", "Construct (the map editor): a copy of unsaved work every few minutes, kept apart from your saved layout. "
                  "Opening Construct on that map offers it when it is newer than the save.", 0,
     V { int m = ConstructAutoSaveMinutes(); if (m <= 0) Put(o, n, "Off"); else sprintf_s(o, n, "every %d min", m); },
     S { static const int k[] = {0, 1, 2, 3, 5, 10, 15, 30}; int m = ConstructAutoSaveMinutes(), at = 0;
         for (int i = 0; i < 8; i++) if (abs(k[i] - m) < abs(k[at] - m)) at = i;
         at = at + (d < 0 ? -1 : 1); at = at < 0 ? 0 : at > 7 ? 7 : at; ConstructSetAutoSave(k[at]); },
     [] { return !ConstructEnabled(); }},
};

// ---------------------------------------------------------------- HUD ([UI] Hud*, read live by ui_hud.cpp)
const char* kRet[] = {"Cross", "Dot", "Circle", "Off"};
const char* kRetLp1[] = {"LP1", "Cross", "Dot", "Circle", "Off"};   // HudScale2: [UI] HudReticleLp1 (the LP1 look; LP1 = its own)
const char* kStyle[] = {"Combined", "LP1 Classic", "LP2 Classic"};   // HudScale2: [UI] HudStyle
const char* kNames[] = {"Always", "Aimed", "Off"};  // Nameplates 2026-11-28: [UI] PartnerNames
// HudScale2 2026-12-24: one size row per HUD group (50..200 %, steps of 5)
#define GROUP_SIZE(label, help, g) {label, help, 0, V { sprintf_s(o, n, "%d%%", IniInt(L"UI", HudGroupKey(g), 100)); }, \
     S { int v = IniInt(L"UI", HudGroupKey(g), 100) + d * 5; v = v < 50 ? 50 : v > 200 ? 200 : v; char b[8]; sprintf_s(b, "%d", v); \
         Hud(HudGroupKey(g), b); }, nullptr}
// HudScale2 2026-12-24: the HUD group a HUD page row belongs to (the preview frames it), -1 = the whole HUD
int HudRowGroup(const char* label) {
    static const struct { const char* l; int g; } k[] = {
        {"LIFE AND T-ENG", HgVitals}, {"WEAPON", HgWeapon}, {"RADAR AND COMPASS", HgRadar}, {"RETICLE", HgReticle},
        {"RADIO AND MESSAGES", HgRadio}, {"NAMES AND MARKERS", HgNames}, {"RETICLE STYLE", HgReticle},
        {"DAMAGE DIRECTION", HgReticle}, {"COMPASS", HgRadar}, {"DATA POST NOTICE", HgRadar}, {"PARTNER NAMES", HgNames},
        {"BUTTON PROMPTS", HgNames}, {"DAMAGE NUMBERS", HgNames}, {"SUBTITLES", HgRadio}, {"SUBTITLE SIZE", HgRadio}};
    for (auto& e : k) if (label && !strcmp(label, e.l)) return e.g;
    return -1;
}
// HudScale2 2026-12-24: why a HUD page row does nothing in the chosen HUD STYLE (null = it works)
const char* HudRowOff(const char* label) {
    int st = HudStyle();
    if (st == 2) return "LP2 CLASSIC: LP2's own HUD; this row is for COMBINED and LP1 CLASSIC.";
    if (st == 1 && label && (!strcmp(label, "ALWAYS SHOW") || !strcmp(label, "FADED OPACITY")) && Lp1HudReady()) return "LP1's HUD doesn't fade.";
    return nullptr;
}
// a size row whose size can't be reached (the part would meet another one): say so, so nobody moves a slider for nothing
void HudRowLimitNote(const char* label, SetRowView* v) {
    int g = -1;
    static const struct { const char* l; int g; } k[] = {{"LIFE AND T-ENG", HgVitals}, {"WEAPON", HgWeapon}, {"RADAR AND COMPASS", HgRadar},
                                                         {"RETICLE", HgReticle}, {"RADIO AND MESSAGES", HgRadio}, {"NAMES AND MARKERS", HgNames}};
    for (auto& e : k) if (label && !strcmp(label, e.l)) g = e.g;
    bool scale = label && !strcmp(label, "HUD SCALE");
    if (g < 0 && !scale) return;
    char b[128] = "";
    for (int q = 0; q < HgCount; q++) {
        if (!scale && q != g) continue;
        float want = HudGroupScale(q), got = HudStyle() == 1 && Lp1HudReady() ? Lp1HudSizeReached(q) : HudSizeReached(q);
        if (got <= 0.f || got >= want - 0.005f) continue;
        if (scale) { sprintf_s(b, "Size limit reached for some parts: they would meet another part."); break; }
        sprintf_s(b, "Size limit reached: shows at %d%% here (it would meet another part).", (int)floorf(got / fmaxf(0.01f, HudGroupScale(q) / HudGroupSize(q)) * 100.f + 0.5f));
    }
    if (b[0]) { v->note = b; v->warn = true; }
}
const PRow kHud[] = {
    // HudScale2 2026-12-24 (Chris: "switch them right to lp2, lp1 or my hud"): replaces NEW HUD (NewHud=0 = LP2 CLASSIC,
    // 1 = COMBINED); live, no restart
    {"HUD STYLE", "COMBINED: our HUD with every option below. LP1 CLASSIC: Lost Planet 1's own HUD, drawn from your LP1 "
                  "files. LP2 CLASSIC: Lost Planet 2's own HUD.", 0,
     V { Put(o, n, kStyle[HudStyle()]); }, S { HudSetStyle(Cycle(HudStyle(), d, 3)); }, nullptr},
    HEADER("LAYOUT"),
    // HudScale2 2026-12-24 (Chris: "show them how it would look if you change position of this or that")
    {"EDIT LAYOUT", "Move and size each part of the HUD on the real screen, with sample values. Click or Tab picks a part, "
                    "drag or arrows move it, the wheel sizes it. Enter saves.", 0,
     V { Put(o, n, "Open"); }, S { if (d > 0) HudLayoutOpen(); }, nullptr},
    {"HUD SCALE", "Size of the whole HUD. The sizes below are on top of it.", 0, V { sprintf_s(o, n, "%.2fx", IniF(L"UI", L"HudScale", "1.0")); },
     S { char b[16]; sprintf_s(b, "%.2f", Step(IniF(L"UI", L"HudScale", "1.0"), d, 0.05f, 0.5f, 2.5f)); Hud(L"HudScale", b); }, nullptr},
    {"HUD OPACITY", "How solid the HUD is.", 0, V { sprintf_s(o, n, "%.0f%%", IniF(L"UI", L"HudOpacity", "0.95") * 100.f); },
     S { char b[16]; sprintf_s(b, "%.2f", Step(IniF(L"UI", L"HudOpacity", "0.95"), d, 0.05f, 0.5f, 1.f)); Hud(L"HudOpacity", b); }, nullptr},
    {"HUD LAYOUT", "Center: inside the middle 16:9 at any aspect. Edge: out to the screen's corners on wide screens.", 0,
     V { Put(o, n, _stricmp(IniStr(L"UI", L"HudLayout", "Center").c_str(), "Edge") ? "Center" : "Edge"); },
     S { (void)d; Hud(L"HudLayout", _stricmp(IniStr(L"UI", L"HudLayout", "Center").c_str(), "Edge") ? "Edge" : "Center"); }, nullptr},
    {"ALWAYS SHOW", "Off: the HUD fades while nothing happens. On: always full.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudAlways", 0) != 0); },
     S { HudFlag(L"HudAlways", 0, d); }, nullptr},
    {"FADED OPACITY", "How visible the faded HUD stays.", 0, V { sprintf_s(o, n, "%d%%", IniInt(L"UI", L"HudIdlePercent", 60)); },
     S { int v = IniInt(L"UI", L"HudIdlePercent", 60) + d * 10; v = v < 0 ? 0 : v > 100 ? 100 : v; char b[8]; sprintf_s(b, "%d", v); Hud(L"HudIdlePercent", b); }, nullptr},
    HEADER("SIZES"),
    // HudScale2 2026-12-24 (Chris: HUD scaling): a size per part of the HUD, [UI] HudSize<Group> percent, live
    GROUP_SIZE("LIFE AND T-ENG", "Size of the health and thermal energy bars.", HgVitals),
    GROUP_SIZE("WEAPON", "Size of the weapon panel: guns, ammo and grenades.", HgWeapon),
    GROUP_SIZE("RADAR AND COMPASS", "Size of the compass, the data post arrow and the boss bar.", HgRadar),
    GROUP_SIZE("RETICLE", "Size of the reticle, the hit direction marks and the reload bar.", HgReticle),
    GROUP_SIZE("RADIO AND MESSAGES", "Size of radio calls, subtitles, notices and hint cards.", HgRadio),
    GROUP_SIZE("NAMES AND MARKERS", "Size of partner names and the squad list, button prompts, data post markers and damage numbers.", HgNames),
    HEADER("ELEMENTS"),
    {"RETICLE STYLE", "Our reticle. Off: LP2's own. (LP1 CLASSIC: LP1's own reticle first; its own setting.)", 0,
     V { if (HudStyle() == 1) Put(o, n, kRetLp1[Pick(IniStr(L"UI", L"HudReticleLp1", "LP1"), kRetLp1, 5)]);
         else Put(o, n, kRet[Pick(IniStr(L"UI", L"HudReticle", "Cross"), kRet, 4)]); },
     S { if (HudStyle() == 1) Hud(L"HudReticleLp1", kRetLp1[Cycle(Pick(IniStr(L"UI", L"HudReticleLp1", "LP1"), kRetLp1, 5), d, 5)]);
         else Hud(L"HudReticle", kRet[Cycle(Pick(IniStr(L"UI", L"HudReticle", "Cross"), kRet, 4), d, 4)]); }, nullptr},
    {"DAMAGE NUMBERS", "Numbers over enemies you hit.", 0, V { OnOff(o, n, IniInt(L"UI", L"DamageNumbers", 0) != 0); },
     S { HudFlag(L"DamageNumbers", 0, d); }, nullptr},
    {"DAMAGE DIRECTION", "Marks on the screen's edge toward whoever hits you.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudDamage", 1) != 0); },
     S { HudFlag(L"HudDamage", 1, d); }, nullptr},
    {"LOW HEALTH VIGNETTE", "The screen's edges darken at low health.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudVignette", 1) != 0); },
     S { HudFlag(L"HudVignette", 1, d); }, nullptr},
    {"COMPASS", "Compass strip with objectives and data posts. Off: LP2's radar.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudCompass", 1) != 0); },
     S { HudFlag(L"HudCompass", 1, d); }, nullptr},
    {"DATA POST NOTICE", "A small DATA POST SECURED under the compass when your side takes a post (the post always glows).", 0,  // Brief 2026-11-08
     V { OnOff(o, n, IniInt(L"UI", L"ObjectiveNotice", 1) != 0); }, S { HudFlag(L"ObjectiveNotice", 1, d); }, nullptr},
    // Nameplates 2026-11-28: names over partners (ui_hud.cpp DrawNameplates); LP2's own name tags are hidden with the new HUD
    {"PARTNER NAMES", "Names over your partners (AI and co-op) with their colour mark, and a life bar when they are hurt. "
                      "Always: whenever they are in view (dimmer far away and behind walls). Aimed: only while your "
                      "reticle is on them, or when they need help. Off: none.", 0,
     V { Put(o, n, kNames[Pick(IniStr(L"UI", L"PartnerNames", "Always"), kNames, 3)]); },
     S { Hud(L"PartnerNames", kNames[Cycle(Pick(IniStr(L"UI", L"PartnerNames", "Always"), kNames, 3), d, 3)]); }, nullptr},
    {"BUTTON PROMPTS", "Our prompt cards on objects (with your keys). Off: LP2's.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudPrompts", 1) != 0); },
     S { HudFlag(L"HudPrompts", 1, d); }, nullptr},
    HEADER("TEXT AND ACCESSIBILITY"),
    {"SUBTITLES", "Radio and cutscene lines as our subtitles.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudSubtitles", 1) != 0); },
     S { HudFlag(L"HudSubtitles", 1, d); }, nullptr},
    {"SUBTITLE SIZE", "Size of the subtitles.", 0, V { sprintf_s(o, n, "%.1fx", IniF(L"UI", L"HudSubtitleSize", "1.0")); },
     S { char b[16]; sprintf_s(b, "%.1f", Step(IniF(L"UI", L"HudSubtitleSize", "1.0"), d, 0.1f, 0.6f, 2.f)); Hud(L"HudSubtitleSize", b); }, nullptr},
    {"COLOUR-BLIND MODE", "Colours that stay apart for red / green colour blindness.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudColorBlind", 0) != 0); },
     S { HudFlag(L"HudColorBlind", 0, d); }, nullptr},
    {"HIGH CONTRAST", "Dark outlines behind HUD text and marks.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudContrast", 0) != 0); },
     S { HudFlag(L"HudContrast", 0, d); }, nullptr},
    {"REDUCE FLASHING", "No blinking or flashing HUD warnings.", 0, V { OnOff(o, n, IniInt(L"UI", L"HudReduceFlashing", 0) != 0); },
     S { HudFlag(L"HudReduceFlashing", 0, d); }, nullptr},
};

// ---------------------------------------------------------------- AUDIO
const char* kMusic[] = {"Random", "LP1", "LP2", "All"};
const PRow kAudio[] = {
    // Volume 2026-11-07: the volumes (ui_volume.cpp): LP2's own mixer categories, heard at the next sound update
    HEADER("VOLUME"),
    {"MASTER VOLUME", "Everything the game plays: sounds, music, voices and cut-scenes of both campaigns, and the menu "
                      "music.", 0,
     V { sprintf_s(o, n, "%d%%", VolumeGet(VolMaster)); }, S { VolumeStep(VolMaster, d); }, [] { return !VolumeActive(); }},
    {"MUSIC VOLUME", "Music in both campaigns: LP2's and LP1's stage music, boss themes, the results theme.", 0,
     V { sprintf_s(o, n, "%d%%", VolumeGet(VolMusic)); }, S { VolumeStep(VolMusic, d); }, [] { return !VolumeActive(); }},
    {"EFFECTS VOLUME", "Sound effects: weapons, explosions, Akrid, Vital Suits, footsteps, ambience (wind, rain), menus.", 0,
     V { sprintf_s(o, n, "%d%%", VolumeGet(VolEffects)); }, S { VolumeStep(VolEffects, d); }, [] { return !VolumeActive(); }},
    {"VOICE VOLUME", "Radio, characters' voices and cut-scenes. A cut-scene's sound (LP2's and LP1's) is one mix of "
                     "voices and music, so it follows this row.", 0,
     V { sprintf_s(o, n, "%d%%", VolumeGet(VolVoice)); }, S { VolumeStep(VolVoice, d); }, [] { return !VolumeActive(); }},
    {"MENU MUSIC VOLUME", "Our title menu's music (also on the loadout screen), apart from MUSIC VOLUME.", 0,
     V { sprintf_s(o, n, "%d%%", VolumeGet(VolMenuMusic)); }, S { VolumeStep(VolMenuMusic, d); }, [] { return !VolumeActive(); }},
    {"MUTE WHEN UNFOCUSED", "On: silent while another window is in front (LP2's own behaviour). Off: the game keeps "
                            "playing its sound in the background.", 0,
     V { OnOff(o, n, VolumeMuteUnfocused()); }, S { (void)d; VolumeToggleMuteUnfocused(); }, [] { return !VolumeActive(); }},
    HEADER("TITLE MENU"),
    {"MENU MUSIC", "Our title menu's music. Random: the menu themes of both games. LP1 / LP2: one game's. All: every "
                   "track we know.", 0,
     V { Put(o, n, kMusic[Pick(IniStr(L"Audio", L"MenuMusic", "Random"), kMusic, 4)]); },
     S { IniWrite(L"Audio", L"MenuMusic", kMusic[Cycle(Pick(IniStr(L"Audio", L"MenuMusic", "Random"), kMusic, 4), d, 4)]); }, nullptr},
    {"NOW PLAYING NOTICE", "A small corner notice with the track's name when one starts.", 0,
     V { OnOff(o, n, IniInt(L"Audio", L"MenuMusicToast", 1) != 0); },
     S { (void)d; IniWrite(L"Audio", L"MenuMusicToast", IniInt(L"Audio", L"MenuMusicToast", 1) ? "0" : "1"); }, nullptr},
    HEADER("ACCESSIBILITY"),  // Volume 2026-11-07
    LATER("SOUND CAPTIONS", "Captions for important sounds (accessibility)."),
};

// ---------------------------------------------------------------- DISPLAY
const char* kMode[] = {"Borderless", "Windowed", "Fullscreen"};
const char* kRes[] = {"Desktop", "1280x720", "1600x900", "1920x1080", "2560x1080", "2560x1440", "3440x1440", "3840x1080",
                      "3840x2160", "5120x1440", "Game"};
constexpr int kResN = sizeof(kRes) / sizeof(kRes[0]);
const char* kVideo[] = {"Auto", "LP1", "LP2"};  // Reel 2026-11-05: MENU VIDEOS
const PRow kDisplay[] = {
    {"DISPLAY MODE", "Borderless (recommended: alt-tab safe), a window, or LP2's exclusive fullscreen.", 1,
     V { Put(o, n, kMode[Pick(IniStr(L"Display", L"Mode", "Borderless"), kMode, 3)]); },
     S { IniWrite(L"Display", L"Mode", kMode[Cycle(Pick(IniStr(L"Display", L"Mode", "Borderless"), kMode, 3), d, 3)]); }, nullptr},
    {"RESOLUTION", "Desktop: your screen's own. Game: LP2's Config.ini. Any aspect works, 32:9 included.", 1,
     V { std::string r = IniStr(L"Display", L"Resolution", "Desktop"); Put(o, n, r.c_str()); },
     S { std::string r = IniStr(L"Display", L"Resolution", "Desktop"); int i = 0;
         for (int k = 0; k < kResN; k++) if (!_stricmp(r.c_str(), kRes[k])) i = k;
         IniWrite(L"Display", L"Resolution", kRes[Cycle(i, d, kResN)]); }, nullptr},
    {"NEW MENUS", "Off brings LP2's original title and main menu back.", 1, V { OnOff(o, n, IniInt(L"UI", L"NewMenus", 1) != 0); },
     S { (void)d; IniWrite(L"UI", L"NewMenus", IniInt(L"UI", L"NewMenus", 1) ? "0" : "1"); }, nullptr},
    // Reel 2026-11-05: the main menu's background video ([UI] TitleVideo, ui_titlevideo.cpp reads it every second)
    {"MENU VIDEOS", "The main menu's background video. Auto: the game the menu is on (Campaign's game switch). "
                    "LP1: LP1's own menu videos, one after another. LP2: LP2's title video.", 0,
     V { Put(o, n, kVideo[Pick(IniStr(L"UI", L"TitleVideo", "Auto"), kVideo, 3)]); },
     S { IniWrite(L"UI", L"TitleVideo", kVideo[Cycle(Pick(IniStr(L"UI", L"TitleVideo", "Auto"), kVideo, 3), d, 3)]); }, nullptr},
    // MenuTheme2 2026-12-03: the menu theme ([UI] Theme, ui_theme.cpp), applied at once (the menu around you is the
    // preview); the gameplay HUD stays as it is in both
    {"MENU THEME", "The look of the menus and their overlays (pause, dialogs, Action Report, radio window, hints). Halo: "
                   "clean flat panels. Lost Planet: LP1's thermal steel on LP2's orbit, glowing buttons, accent per game. "
                   "Applies now; the gameplay HUD stays as it is.", 0,
     V { Put(o, n, ThemeName(ThemeIndex())); },
     S { ThemeSelect((ThemeIndex() + (d < 0 ? ThemeCount() - 1 : 1)) % ThemeCount(), true); }, nullptr},
    {"REDUCE MENU MOTION", "Accessibility: no breathing glow, shimmer or ripples in the menus, and the cursor jumps "
                           "instead of sliding.", 0,
     V { OnOff(o, n, ReduceMotion()); },
     S { (void)d; ThemeSetReduceMotion(!ReduceMotion()); }, nullptr},
    {"NEW PAUSE MENU", "Our Start / pause menu in gameplay in place of LP2's PDA pages.", 1,
     V { OnOff(o, n, IniInt(L"UI", L"NewPause", 0) != 0); },
     S { (void)d; IniWrite(L"UI", L"NewPause", IniInt(L"UI", L"NewPause", 0) ? "0" : "1"); }, nullptr},
    // Expo 2026-11-07: picture per game (Chris: "LP1 and LP2 should have different exposure settings", "and brightness
    // too"): [Display] ExposureLP1/LP2, BrightnessLP1/LP2, Gamma (src\exposure.cpp), live in the game on screen. The old
    // LP1 BRIGHTNESS row ([LP1Look] Brightness, an exposure multiplier) is migrated once into EXPOSURE (LP1).
    {"SKIP INTROS", "Straight to the title (no logos).", 1, V { OnOff(o, n, IniInt(L"General", L"SkipIntros", 1) != 0); },
     S { (void)d; IniWrite(L"General", L"SkipIntros", IniInt(L"General", L"SkipIntros", 1) ? "0" : "1"); }, nullptr},
    LATER("GRAPHICS QUALITY", "LP2's own PC settings (shadows, anti-aliasing, effects, frame rate) in this menu."),
    LATER("VSYNC", "Vertical sync."),
    {"GAMMA", "Both campaigns: mid-tone gamma of the 3D picture. Higher = brighter shadows and mid greys; black and white "
              "stay. 1.00 = off. Menus and HUD stay as they are.", 0,
     V { sprintf_s(o, n, "%.2f", DisplayGamma()); },
     S { float v = Step(DisplayGamma(), d, 0.05f, 0.5f, 2.f); WriteF(L"Display", L"Gamma", v); DisplaySetGamma(v); }, nullptr},
    HEADER("LP1"),
    {"EXPOSURE (LP1)", "LP1 campaign and its cut-scenes: scene exposure before tone mapping, in camera stops (EV), like a "
                       "camera: +1.0 = twice the light, highlights and bloom grow with it. 0.0 = matched to the original game.", 0,
     V { sprintf_s(o, n, "%+.1f EV", ExposureEV(0)); },
     S { float v = Step(ExposureEV(0), d, 0.1f, -2.f, 2.f); if (fabsf(v) < 0.05f) v = 0.f; WriteF(L"Display", L"ExposureLP1", v); ExposureSetEV(0, v); }, nullptr},
    {"BRIGHTNESS (LP1)", "LP1 campaign and its cut-scenes: output black level after tone mapping, like a monitor's "
                         "brightness. Higher lifts the shadows, lower deepens them; white and highlights stay. 1.00 = off.", 0,
     V { sprintf_s(o, n, "%.2f", ExposureBrightness(0)); },
     S { float v = Step(ExposureBrightness(0), d, 0.05f, 0.5f, 1.5f); WriteF(L"Display", L"BrightnessLP1", v); ExposureSetBrightness(0, v); }, nullptr},
    // Lumen3 2026-11-07: LP1's look ([LP1Look] LP1Filter / FilterGamma / FilterSaturation, src\lp1\lp1_interior.cpp), live
    {"LP1 FILTER", "LP1's own colour look on LP1 stages, matched to the original game. Off: the neutral look.", 1,
     V { OnOff(o, n, Lp1LookFilterValue(0) != 0.f); },
     S { (void)d; float v = Lp1LookFilterValue(0) != 0.f ? 0.f : 1.f; IniWrite(L"LP1Look", L"LP1Filter", v != 0.f ? "1" : "0"); Lp1LookFilterSet(0, v); }, nullptr},
    {"LP1 FILTER CONTRAST", "How much of LP1's tone (gamma) shift the filter uses. 1.00 = all of LP1's, 0.50 = half.", 0,
     V { sprintf_s(o, n, "%.2f", Lp1LookFilterValue(1)); },
     S { float v = Step(Lp1LookFilterValue(1), d, 0.05f, 0.f, 1.f); WriteF(L"LP1Look", L"FilterGamma", v); Lp1LookFilterSet(1, v); }, nullptr},
    {"LP1 FILTER COLOUR", "How much of LP1's colour (saturation / tint) change the filter uses. 1.00 = all, 0.50 = half.", 0,
     V { sprintf_s(o, n, "%.2f", Lp1LookFilterValue(2)); },
     S { float v = Step(Lp1LookFilterValue(2), d, 0.05f, 0.f, 1.f); WriteF(L"LP1Look", L"FilterSaturation", v); Lp1LookFilterSet(2, v); }, nullptr},
    // Flake 2026-11-25 (Chris: "Those snow particles, just make them small and unobtrusive. They clip with enemies and
    // block line of sight."): [Display] WeatherParticles / WeatherOpacity, src\lp1\lp1_fx.cpp, live
    {"WEATHER PARTICLES", "LP1 campaign snow flakes. Small: small at any screen shape and field of view, and none right in "
                          "front of the camera. LP1: the original game's size (they grow on wide screens).", 0,
     V { Put(o, n, Lp1FxWeatherValue(0) == 1 ? "LP1" : "Small"); },
     S { (void)d; int v = Lp1FxWeatherValue(0) == 1 ? 2 : 1; IniWrite(L"Display", L"WeatherParticles", v == 1 ? "LP1" : "Small"); Lp1FxWeatherSet(0, v); }, nullptr},
    {"WEATHER PARTICLE OPACITY", "How strongly the LP1 campaign's snow flakes show. 100% = full.", 0,
     V { sprintf_s(o, n, "%d%%", Lp1FxWeatherValue(1)); },
     S { int v = Lp1FxWeatherValue(1) + d * 10; v = v < 10 ? 10 : v > 100 ? 100 : v; WriteI(L"Display", L"WeatherOpacity", v); Lp1FxWeatherSet(1, v); }, nullptr},
    // Expo 2026-11-07: LP2's own picture rows (src\exposure.cpp)
    HEADER("LP2"),
    {"EXPOSURE (LP2)", "LP2 campaign and its cut-scenes: scene exposure before tone mapping, in camera stops (EV), like a "
                       "camera: +1.0 = twice the light, highlights and bloom grow with it. 0.0 = the game's own.", 0,
     V { sprintf_s(o, n, "%+.1f EV", ExposureEV(1)); },
     S { float v = Step(ExposureEV(1), d, 0.1f, -2.f, 2.f); if (fabsf(v) < 0.05f) v = 0.f; WriteF(L"Display", L"ExposureLP2", v); ExposureSetEV(1, v); }, nullptr},
    {"BRIGHTNESS (LP2)", "LP2 campaign and its cut-scenes: output black level after tone mapping, like a monitor's "
                         "brightness. Higher lifts the shadows, lower deepens them; white and highlights stay. 1.00 = off.", 0,
     V { sprintf_s(o, n, "%.2f", ExposureBrightness(1)); },
     S { float v = Step(ExposureBrightness(1), d, 0.05f, 0.5f, 1.5f); WriteF(L"Display", L"BrightnessLP2", v); ExposureSetBrightness(1, v); }, nullptr},
};
#undef V
#undef S
#undef HEADER
#undef LATER

struct PageDef { const char* name; const PRow* rows; int n; };
const PageDef kPages[PCount] = {
    {"CONTROLS", kControls, (int)(sizeof(kControls) / sizeof(PRow))},
    {"KEYBINDS", nullptr, 0},
    {"CAMERA", kCamera, (int)(sizeof(kCamera) / sizeof(PRow))},
    {"GAMEPLAY", kGameplay, (int)(sizeof(kGameplay) / sizeof(PRow))},
    {"HUD", kHud, (int)(sizeof(kHud) / sizeof(PRow))},
    {"AUDIO", kAudio, (int)(sizeof(kAudio) / sizeof(PRow))},
    {"DISPLAY", kDisplay, (int)(sizeof(kDisplay) / sizeof(PRow))},
};

int g_page = 0;
int g_sel[PCount] = {1, 1, 0, 1, 0, 0, 0};
int g_top[PCount];
bool g_swallow;     // a rebind just ended: no navigation until every key is let go
int g_lastPage = -1;
int g_edit = -1, g_editPage = -1;  // Menus 2026-11-28: the row being edited (click-to-edit) and its page

int RowCount(int p) { return p == PKeybinds ? KeysRowCount() : kPages[p].n; }
void View(int p, int i, SetRowView* v) {
    if (p == PKeybinds) { KeysRowView(i, v); return; }
    const PRow& r = kPages[p].rows[i];
    v->label = r.label;
    v->help = r.help;
    if (r.applies < 0) { v->header = true; return; }
    v->applies = r.applies;
    char b[96] = "";
    if (r.value) r.value(b, sizeof(b));
    v->value = b;
    v->grey = r.applies == 2 || (r.grey && r.grey());
    v->arrows = r.step && !v->grey;
    if (p == PCamera && i == 2 && !MenuBlurHooked() && feel::g_set.blurOff)
        v->note = "Off takes effect the next time the game starts (it started with blur on).";
    if (p == PHud && i == 0 && HudStyle() == 1 && !Lp1HudReady())   // HudScale2: LP1 CLASSIC needs LP1's HUD pictures
        { v->note = "LP1's HUD files are missing (lpc\\ui\\hud1): our HUD is drawn instead. The shell sets them up from your LP1 copy."; v->warn = true; }
    if (p == PHud && i > 0) {   // HudScale2 2026-12-24: rows the chosen HUD STYLE doesn't use, and sizes it can't reach
        const char* off = HudRowOff(r.label);
        if (off) { v->grey = true; v->arrows = false; v->note = off; }
        else HudRowLimitNote(r.label, v);
    }
    if (p == PDisplay && strstr(r.label, "(LP1)") && ExposureGame() != 0)   // Expo 2026-11-07
        v->note = "The scene on screen now is LP2: this applies (and previews) in the LP1 campaign.";
    if (p == PDisplay && strstr(r.label, "(LP2)") && ExposureGame() != 1)   // Expo 2026-11-07
        v->note = "The scene on screen now is LP1: this applies (and previews) in the LP2 campaign.";
}
bool Selectable(int p, int i) {
    SetRowView v;
    View(p, i, &v);
    return !v.header;
}
void DoStep(int p, int i, int d) {
    if (p == PKeybinds) return;
    const PRow& r = kPages[p].rows[i];
    if (!r.step || r.applies == 2 || (r.grey && r.grey())) return;
    if (p == PHud && i > 0 && HudRowOff(r.label)) return;   // HudScale2: greyed by the HUD STYLE
    r.step(d);
    ValueChanged();  // Menus 2026-11-28: door menu.changes
    char b[96] = "";
    if (r.value) r.value(b, sizeof(b));
    Log("settings: %s = %s", r.label, b);
}
void DoAccept(int p, int i) {
    if (p == PKeybinds) { KeysAccept(i); return; }
    DoStep(p, i, 1);
}
void FixSel(int p, int dir) {
    int n = RowCount(p);
    if (n <= 0) return;
    int& s = g_sel[p];
    if (s < 0) s = 0;
    if (s >= n) s = n - 1;
    for (int k = 0; k < n && !Selectable(p, s); k++) s = ((s + (dir ? dir : 1)) % n + n) % n;
}

}  // namespace

void SettingsPagesOpen(int page) {
    if (page >= 0 && page < PCount) g_page = page;
    g_lastPage = -1;
    g_swallow = false;
}
int SettingsPagesPage() { return g_page; }
// Expo 2026-11-07: door keys.sel / keys.step (tests and screenshots of a page's lower rows without real input)
int SettingsPagesSel() { return g_sel[g_page]; }
bool SettingsPagesSelect(int row) {
    if (g_page == PKeybinds || row < 0 || row >= RowCount(g_page) || !Selectable(g_page, row)) return false;
    g_sel[g_page] = row;
    g_top[g_page] = row > 3 ? row - 3 : 0;   // the frame clamps it to the list
    return true;
}
bool SettingsPagesStep(int d) {
    if (g_page == PKeybinds || (d != -1 && d != 1)) return false;
    DoStep(g_page, g_sel[g_page], d);
    return true;
}
bool SettingsPagesBusy() { return KeysCapturing(); }
int SettingsPagesEditRow() { return g_editPage == g_page ? g_edit : -1; }

// HudScale2 2026-12-24 (lead: "what a player really wants to see"): hold F / pad Y while the HUD page shows = the menu
// goes away and the HUD with the sample values stands over the paused game (main menu: over a dark picture) at its real
// size, the selected row's part framed. Let go = back to the menu.
static int g_hudPageFrame = -100, g_peekGroup = -1, g_peekShownFrame = -100;
static bool g_peeking, g_peekForce;
bool SettingsPagesOnHud() { return ImGui::GetFrameCount() - g_hudPageFrame <= 2; }
bool SettingsPagesPeekShown() { return ImGui::GetFrameCount() - g_peekShownFrame <= 2; }
void SettingsPagesPeekForce(bool on) { g_peekForce = on; }
bool SettingsPagesPeek(const InputFrame& in) {
    if (HudLayoutIsOpen()) { g_peeking = false; return true; }   // the layout screen (EDIT LAYOUT) owns the screen
    bool held = (in.held & NavPeek) || g_peekForce;
    g_peeking = held && g_page == PHud && g_edit < 0 && (g_peeking || SettingsPagesOnHud());
    return g_peeking;
}
void HudPeekFrame(ImDrawList* dl, float W, float H, float dt, bool backdrop, const InputFrame& in) {
    SkinUnmark();   // the real HUD's look: no menu vignette, scanlines or bands over it
    if (HudLayoutIsOpen()) { HudLayoutFrame(dl, W, H, dt, in, backdrop); g_hudPageFrame = ImGui::GetFrameCount(); return; }
    bool pad = in.pad;
    g_peekShownFrame = ImGui::GetFrameCount();
    g_hudPageFrame = g_peekShownFrame;   // still on the HUD page
    if (backdrop)   // the main menu: a calm dark picture (no game picture in the DLL)
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H), IM_COL32(30, 38, 46, 255), IM_COL32(30, 38, 46, 255),
                                    IM_COL32(9, 12, 16, 255), IM_COL32(9, 12, 16, 255));
    HudPreview(dl, ImVec2(0, 0), ImVec2(W, H), W, H, dt, g_peekGroup);
    const char* t = pad ? "Let go of Y to return" : "Let go of F to return";
    float fs = FontSize(Font::Small), tw = TextWidth(Font::Small, t), pd = H * 0.008f;
    ImVec2 p0(floorf((W - tw) * 0.5f - pd * 2.f), floorf(H * 0.30f)), p1(floorf((W + tw) * 0.5f + pd * 2.f), floorf(H * 0.30f + fs + pd * 2.f));
    dl->AddRectFilled(p0, p1, IM_COL32(6, 10, 16, 170), H * 0.003f);
    Text(dl, Font::Small, ImVec2(p0.x + pd * 2.f, p0.y + pd), col::Ice, t);
}

// HudScale2: on screens wider than 2:1 the pause menu's panel is narrow; the HUD preview then goes under the help text
static bool PreviewBelowHelp(bool compact) {
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    return compact && ds.x > 2.f * ds.y;
}
bool SettingsPagesFrame(ImDrawList* dl, const InputFrame& in, unsigned* nav, float a, float dt, float H, float x, float y,
                        float w, float bottom, float helpX, float helpY, float helpW, bool active) {
    (void)dt;
    bool used = false;
    bool capturing = KeysCapturing();
    if (capturing) { KeysCaptureFrame(in); *nav = 0; g_swallow = true; }
    else if (g_swallow) { if (in.held || in.click) *nav = 0; else g_swallow = false; }
    unsigned nv = *nav;
    if (!capturing) {
        if (nv & NavPrev) { g_page = (g_page + PCount - 1) % PCount; *nav &= ~NavPrev; }
        if (nv & NavNext) { g_page = (g_page + 1) % PCount; *nav &= ~NavNext; }
    }
    if (g_page != g_lastPage) {
        g_lastPage = g_page;
        if (g_page == PKeybinds) KeysPageOpened();
        FixSel(g_page, 1);
    }
    bool compact = helpX < 0.f;
    Font rf = compact || g_page == PKeybinds ? Font::Small : Font::Body;
    float fs = FontSize(rf);

    // ---- tab strip: [Q] CONTROLS  KEYBINDS ... [E]
    const char* capL = in.pad ? "LB" : "Q";
    const char* capR = in.pad ? "RB" : "E";
    float pad = H * 0.006f;
    float capW = fmaxf(TextWidth(Font::Small, capL), TextWidth(Font::Small, capR)) + pad * 2.f;
    Font tf = Font::Body;
    float tr = FontSize(Font::Body) * 0.05f, gap = H * 0.024f;
    float avail = w - 2.f * (capW + H * 0.015f);
    auto stripW = [&](Font f, float t) { float s = 0; for (auto& p : kPages) s += TextWidth(f, p.name, t) + gap; return s - gap; };
    if (stripW(tf, tr) > avail) { tf = Font::Small; tr = FontSize(Font::Small) * 0.05f; gap = H * 0.018f; }
    float th = FontSize(tf);
    float ty = y, lineH = th * 1.6f;
    // the caps (clickable)
    auto cap = [&](float cx, const char* t, unsigned bit) {
        ImVec2 c0(cx, ty + (th - FontSize(Font::Small)) * 0.5f - pad * 0.5f), c1(cx + capW, c0.y + FontSize(Font::Small) + pad);
        bool hov = Inside(in, c0, c1);
        dl->AddRect(c0, c1, Alpha(hov ? col::Orange : col::IceDim, a * 0.8f), H * 0.003f);
        Text(dl, Font::Small, ImVec2(cx + (capW - TextWidth(Font::Small, t)) * 0.5f, c0.y + pad * 0.5f), Alpha(col::Ice, a), t);
        if (hov && in.click && !capturing) { g_page = bit == NavPrev ? (g_page + PCount - 1) % PCount : (g_page + 1) % PCount; used = true; }
    };
    cap(x, capL, NavPrev);
    cap(x + w - capW, capR, NavNext);
    // one line; when the names don't fit (narrow panels, 32:9 side bands) the strip scrolls to keep the page in view,
    // faded at the cut edges
    float s0 = x + capW + H * 0.015f, s1 = x + w - capW - H * 0.015f;
    float total = stripW(tf, tr), off = 0.f;
    if (total > s1 - s0) {
        float before = 0.f;
        for (int p = 0; p < g_page; p++) before += TextWidth(tf, kPages[p].name, tr) + gap;
        float mid = before + TextWidth(tf, kPages[g_page].name, tr) * 0.5f;
        off = fminf(fmaxf(mid - (s1 - s0) * 0.5f, 0.f), total - (s1 - s0));
    }
    dl->PushClipRect(ImVec2(s0 - pad, ty - pad), ImVec2(s1 + pad, ty + lineH), true);
    float tx = s0 - off;
    for (int p = 0; p < PCount; p++) {
        float tw = TextWidth(tf, kPages[p].name, tr);
        ImVec2 p0(fmaxf(tx - pad, s0), ty - pad), p1(fminf(tx + tw + pad, s1), ty + th * 1.25f);
        bool hov = p1.x > p0.x && Inside(in, p0, p1), sel = p == g_page;
        float vis = tw > 0.f ? fmaxf(0.f, fminf(tx + tw, s1) - fmaxf(tx, s0)) / tw : 1.f;  // cut at an end: fainter
        float ta = a * (vis >= 0.999f ? 1.f : 0.35f * vis);
        Text(dl, tf, ImVec2(tx, ty), Alpha(sel ? col::SelText : hov ? col::Ice : col::IceDim, ta), kPages[p].name, tr);
        if (sel) dl->AddRectFilled(ImVec2(tx, ty + th * 1.25f), ImVec2(tx + tw, ty + th * 1.25f + H * 0.003f), Alpha(col::Orange, a));
        if (hov && in.click && !capturing && !sel) { g_page = p; used = true; }
        tx += tw + gap;
    }
    dl->PopClipRect();
    float stripBottom = ty + lineH;
    dl->AddRectFilled(ImVec2(x, stripBottom), ImVec2(x + w, stripBottom + H * 0.0015f), Alpha(col::SteelEdge, a));
    if (g_page != g_lastPage) {  // a click on a tab or a cap: the page shows next frame with its own selection
        g_lastPage = g_page;
        if (g_page == PKeybinds) KeysPageOpened();
        FixSel(g_page, 1);
    }

    // ---- the list
    int page = g_page, n = RowCount(page);
    float helpH = compact ? (page == PHud ? H * 0.26f : H * 0.17f) : 0.f;   // HudScale2: room for the HUD preview (7+ rows stay visible)
    float y0 = stripBottom + (page == PKeybinds ? H * 0.045f : H * 0.02f), listBottom = bottom - helpH;
    float rowH = compact || page == PKeybinds ? H * 0.043f : H * 0.054f;
    int visible = (int)((listBottom - y0) / rowH);
    if (visible < 3) visible = 3;
    int& sel = g_sel[page];
    int& top = g_top[page];
    int delta = 0;
    bool accept = false;
    // Menus 2026-11-28: click-to-edit (ui_internal.h). The wheel over the list moves the highlight; a click on a value
    // row edits it (lit value box), then the wheel / Left / Right change it; < > clicks step once; Left / Right on the
    // keyboard / pad change the highlighted row directly. Rows without arrows (KEYBINDS, actions) act on a click.
    if (g_editPage != page) { g_edit = -1; g_editPage = page; }
    auto move = [&](int d) { int s = sel; for (int k = 0; k < n; k++) { s = (s + n + d) % n; if (Selectable(page, s)) break; } sel = s; };
    bool follow = false;
    if (active && !capturing && n > 0) {
        if (nv & NavUp) { move(-1); follow = true; }
        if (nv & NavDown) { move(1); follow = true; }
        delta = (nv & NavLeft) ? -1 : (nv & NavRight) ? 1 : 0;
        accept = (nv & NavAccept) != 0;
        *nav &= ~(NavUp | NavDown | NavLeft | NavRight | NavAccept);
    }
    if (g_edit >= 0 && (g_edit != sel || capturing || !active))
        g_edit = -1;   // moved to another row (or the pause menu's focus went elsewhere)
    if (g_edit >= 0 && (accept || (nv & NavBack))) {   // Enter / A, Esc / B / right click: done editing (Back stays here)
        Log("settings: editing done (%s)", accept ? "enter" : "back");
        g_edit = -1;
        accept = false;
        *nav &= ~NavBack;
    }
    bool overList = Inside(in, ImVec2(x - H * 0.02f, y0), ImVec2(x + w, listBottom));
    int ws = capturing ? 0 : WheelSteps(in.wheel);
    if (ws && g_edit >= 0) delta = ws > 0 ? 1 : -1;                     // editing: the wheel changes the value
    else if (ws && overList && n > 0) {                                 // else it moves the highlight
        for (int k = 0; k < abs(ws); k++) move(ws > 0 ? -1 : 1);
        follow = true;
        used = true;
    }
    if (follow) {
        if (sel < top + 1) top = sel - 1;
        if (sel >= top + visible - 1) top = sel - visible + 2;
    }
    if (top > n - visible) top = n - visible;
    if (top < 0) top = 0;
    float right = x + w - H * 0.02f;
    float col2 = page == PKeybinds ? H * 0.15f : 0.f;  // controller column
    SetRowView selView;
    bool clickUsed = false;
    for (int i = top; i < n && i < top + visible; i++) {
        SetRowView v;
        View(page, i, &v);
        float ry = y0 + (i - top) * rowH;
        if (v.header) {
            Text(dl, Font::Small, ImVec2(x, ry + rowH - FontSize(Font::Small) * 1.35f), Alpha(col::HeadingDim, a), v.label.c_str(), FontSize(Font::Small) * 0.12f);
            dl->AddRectFilled(ImVec2(x, ry + rowH - H * 0.006f), ImVec2(x + w * 0.35f, ry + rowH - H * 0.0045f), Alpha(col::SteelEdge, a));
            continue;
        }
        ImVec2 p0(x - H * 0.012f, ry - H * 0.004f), p1(x + w, ry + rowH - H * 0.006f);
        bool hov = !capturing && Inside(in, p0, p1);
        if (hov && in.mouseMoved && g_edit < 0) { sel = i; used = true; }   // hover highlights (not while editing)
        bool isSel = (active || used) && i == sel;
        if (isSel) {
            selView = v;
            SkinRowSel(dl, p0, p1, p0.x - H * 0.005f, p0.x, WithA(col::Orange, 55), a);
        } else if (hov) {
            SkinRowHover(dl, p0, p1, a);   // hover glow
        }
        float ty2 = ry + (rowH - H * 0.006f - fs) * 0.5f - H * 0.002f;
        ImU32 lc = v.grey ? col::Muted : isSel ? col::SelText : col::Ice;
        float aw = TextWidth(rf, ">");
        // value (and controller column)
        float vRight = right - col2;
        std::string val = v.value;
        float vmax = (w - col2) * 0.48f;
        val = TextWidth(rf, val.c_str()) > vmax ? val.substr(0, 14) + "..." : val;
        float vw = TextWidth(rf, val.c_str());
        float vx = v.keycaps ? vRight - vw - pad * 2.f : vRight - (v.arrows ? aw * 2.f : 0.f) - vw;
        bool editing = g_edit == i;
        float lxA = -1.f, rxA = -1.f;
        if (v.keycaps) {
            bool blinkOn = !v.blink || fmodf((float)ImGui::GetTime(), 0.8f) < 0.5f;
            if (val != "-" && !v.blink) {
                ImVec2 k0(vx, ty2 - pad * 0.6f), k1(vx + vw + pad * 2.f, ty2 + fs + pad * 0.6f);
                dl->AddRectFilled(k0, k1, Alpha(WithA(col::RowFill, 200), a), H * 0.003f);
                dl->AddRect(k0, k1, Alpha(v.warn ? col::Orange : isSel ? col::IceDim : col::SteelEdge, a), H * 0.003f);
            }
            if (blinkOn) Text(dl, rf, ImVec2(vx + pad, ty2), Alpha(v.blink ? col::Orange : v.grey ? col::Muted : v.warn ? col::OrangeText : col::Ice, a), val.c_str());
            if (!v.value2.empty()) {
                float w2 = TextWidth(Font::Small, v.value2.c_str());
                Text(dl, Font::Small, ImVec2(right - w2, ty2 + (fs - FontSize(Font::Small)) * 0.5f), Alpha(v.grey ? col::Muted : col::IceDim, a), v.value2.c_str());
            }
        } else if (!val.empty()) {
            ImVec2 l0(vx - aw * 2.f, ty2), r0(vRight - aw, ty2);
            ImU32 ac = Alpha(col::Orange, a);
            if (isSel && v.arrows) ac = ValueBox(dl, ImVec2(l0.x - aw * 0.6f, p0.y + H * 0.003f), ImVec2(vRight + aw * 0.6f, p1.y - H * 0.003f), a, editing, H);
            Text(dl, rf, ImVec2(vx, ty2), Alpha(v.grey ? col::Muted : isSel ? col::Ice : v.warn ? col::OrangeText : col::IceDim, a), val.c_str());
            if (v.arrows) { lxA = l0.x + aw * 0.5f; rxA = r0.x + aw * 0.5f; }
            if (isSel && v.arrows) {
                Text(dl, rf, l0, ac, "<");
                Text(dl, rf, r0, ac, ">");
                if (in.click && Inside(in, ImVec2(l0.x - aw, l0.y), ImVec2(l0.x + aw * 2.f, l0.y + fs))) { delta = -1; hov = false; clickUsed = true; }
                if (in.click && Inside(in, ImVec2(r0.x - aw, r0.y), ImVec2(r0.x + aw * 2.f, r0.y + fs))) { delta = 1; hov = false; clickUsed = true; }
            }
        }
        HitRow(HitSettings, i, p0.x, p0.y, p1.x, p1.y, v.keycaps || val.empty() ? 0.f : vx, v.keycaps || val.empty() ? 0.f : vx + vw, lxA, rxA);
        float lmax = vx - x - H * 0.02f - (v.arrows && isSel ? aw * 2.f : 0.f);
        std::string lab = v.label;
        while (lab.size() > 3 && TextWidth(rf, lab.c_str(), fs * 0.04f) > lmax) lab.pop_back();
        if (lab.size() < v.label.size()) lab += "...";
        float lw = Text(dl, rf, ImVec2(x, ty2), Alpha(lc, a), lab.c_str(), fs * 0.04f);
        if (v.grey && !v.header) SkinStrike(dl, ImVec2(x, ty2), lw, rf, a);  // MenuTheme2: LATER rows
        if (hov && in.click) {
            clickUsed = true;
            sel = i;
            used = true;
            if (v.arrows && !v.keycaps) {   // a value row: start (or end) editing; nothing changes yet
                g_edit = editing ? -1 : i;
                Log("settings: %s %s", v.label.c_str(), g_edit >= 0 ? "editing" : "editing done (click)");
            } else {
                accept = true;              // KEYBINDS rebind, actions
            }
        }
    }
    if (in.click && !clickUsed && g_edit >= 0) { g_edit = -1; Log("settings: editing done (click elsewhere)"); }
    if (g_edit >= 0) ValueEditMark();
    if (page == PKeybinds && n > 0) {  // column titles over the keybinds
        float hy = stripBottom + H * 0.018f;
        const char* t1 = "KEY";
        const char* t2 = "CONTROLLER";
        Text(dl, Font::Small, ImVec2(right - col2 - TextWidth(Font::Small, t1) - pad, hy - FontSize(Font::Small) * 0.4f), Alpha(col::Muted, a), t1);
        Text(dl, Font::Small, ImVec2(right - TextWidth(Font::Small, t2), hy - FontSize(Font::Small) * 0.4f), Alpha(col::Muted, a), t2);
    }
    if (n > visible) {  // scroll bar
        float bx = x + w + H * 0.008f, hgt = visible * rowH;
        dl->AddRectFilled(ImVec2(bx, y0), ImVec2(bx + H * 0.003f, y0 + hgt), Alpha(col::SteelEdge, a));
        float t0 = y0 + hgt * top / n, t1 = y0 + hgt * (top + visible) / n;
        dl->AddRectFilled(ImVec2(bx - H * 0.001f, t0), ImVec2(bx + H * 0.004f, t1), Alpha(col::Orange, a));
    }
    if (!capturing && n > 0 && sel >= 0 && sel < n) {
        if (delta) DoStep(page, sel, delta);
        else if (accept) DoAccept(page, sel);
    }
    if (selView.label.empty() && sel >= 0 && sel < n) View(page, sel, &selView);

    // HudScale2 2026-12-24 (Chris: "for HUD we can show them how it would look"): the HUD page shows the whole HUD in a
    // small screen of the player's own shape, drawn by the HUD's own code with sample values; the selected row's part
    // is framed. Main menu: under the help panel; pause menu: under the list, right of the help text.
    if (page == PHud) {   // the full-screen preview (above): this page showed, and the part it frames
        g_hudPageFrame = ImGui::GetFrameCount();
        g_peekGroup = active || !compact ? HudRowGroup(selView.label.c_str()) : -1;
    }
    auto hudPreview = [&]() {
        if (page != PHud || a <= 0.05f) return;
        ImVec2 ds = ImGui::GetIO().DisplaySize;
        float pw, px, py;
        if (!compact) { pw = helpW; px = helpX - H * 0.02f; py = helpY + H * 0.36f; }
        else if (!PreviewBelowHelp(compact)) { pw = w * 0.64f; px = x + w - pw; py = listBottom + H * 0.015f; }
        else {   // very wide screens (pause menu): the panel is narrow; the preview stands left of it, its bottom on the panel's
            pw = fminf(ds.x * 0.40f, x - ds.x * 0.18f - H * 0.03f);
            px = x - H * 0.03f - pw;
            py = bottom - H * 0.03f - pw * ds.y / fmaxf(1.f, ds.x);
        }
        float ph = pw * ds.y / fmaxf(1.f, ds.x);
        float maxH = compact && !PreviewBelowHelp(compact) ? (bottom - py - H * 0.03f) : compact ? H * 0.5f : H * 0.30f;
        if (ph > maxH) { ph = maxH; pw = ph * ds.x / fmaxf(1.f, ds.y); if (compact && !PreviewBelowHelp(compact)) px = x + w - pw; }
        if (ph <= H * 0.05f) return;
        ImVec2 p0(floorf(px), floorf(py)), p1(floorf(px + pw), floorf(py + ph));
        dl->AddRectFilledMultiColor(p0, p1, IM_COL32(28, 36, 44, 255), IM_COL32(28, 36, 44, 255), IM_COL32(10, 13, 17, 255),
                                    IM_COL32(10, 13, 17, 255));
        HudPreview(dl, p0, p1, ds.x, ds.y, dt, active || !compact ? HudRowGroup(selView.label.c_str()) : -1);
        dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), Alpha(col::SteelEdge, a), 0.f, 0, 1.f);
        Text(dl, Font::Small, ImVec2(p0.x, p1.y + H * 0.006f), Alpha(col::Muted, a), "PREVIEW (sample values)");
    };

    // ---- help
    if (!active && !used && compact) {
        Wrapped(dl, Font::Small, ImVec2(x, listBottom + H * 0.02f), Alpha(col::Muted, a),
                "ENTER / A or a click on a row to change settings (click, then the wheel or < >). Q / E (LB / RB): pages.",
                page == PHud && !PreviewBelowHelp(compact) ? w * 0.33f : w);
        hudPreview();
        return used;
    }
    float hx = compact ? x : helpX, hy = compact ? listBottom + H * 0.015f : helpY, hw = compact ? w : helpW;
    if (compact && page == PHud && !PreviewBelowHelp(compact)) hw = w * 0.33f;   // HudScale2: the preview sits right of the help text
    if (!compact) {
        Panel(dl, ImVec2(hx - H * 0.02f, hy), ImVec2(hx + hw, hy + H * 0.34f), a);
        hy += H * 0.022f;
        hw -= H * 0.03f;
        Text(dl, Font::Body, ImVec2(hx, hy), Alpha(col::Ice, a), Fit(Font::Body, selView.label, hw, FontSize(Font::Body) * 0.05f).c_str(),
             FontSize(Font::Body) * 0.05f);
        hy += H * 0.05f;
    }
    if (selView.help && selView.help[0]) hy += Wrapped(dl, Font::Small, ImVec2(hx, hy), Alpha(col::IceDim, a), selView.help, hw) + H * 0.008f;
    if (!selView.note.empty())
        hy += Wrapped(dl, Font::Small, ImVec2(hx, hy), Alpha(selView.warn ? col::OrangeText : col::IceDim, a), selView.note.c_str(), hw) + H * 0.008f;
    const char* when = "";
    if (page == PKeybinds) {
        if (capturing) when = "Press the new key or mouse button.  ESC cancels, BACKSPACE unbinds.";
        else if (selView.keycaps) {
            bool ours = selView.help && (!strncmp(selView.help, "Ours", 4) || !strncmp(selView.help, "Developer", 9));
            when = ours ? "ENTER to change. Applies now. Saved to LPC.ini."
                        : "ENTER to change. Applies now; kept in LP2's save, like LP2's own key config.";
        }
        std::string st = KeysStatus();
        if (!st.empty()) hy += Wrapped(dl, Font::Small, ImVec2(hx, hy), Alpha(col::OrangeText, a), st.c_str(), hw) + H * 0.008f;
    } else {
        when = selView.applies == 0 ? "Applies now. Saved to LPC.ini."
             : selView.applies == 1 ? "Applies the next time the game starts. Saved to LPC.ini."
             : selView.applies == 2 ? "Coming later: shown so the plan is visible; it has no effect yet." : "";
    }
    if (when[0]) hy += Wrapped(dl, Font::Small, ImVec2(hx, hy), Alpha(capturing ? col::Orange : col::Muted, a), when, hw);
    hudPreview();
    return used;
}

}  // namespace ui
