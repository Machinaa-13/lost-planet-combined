// Settings > KEYBINDS (Keys, 2026-11-02; Chris: "keybinds should have their own page in the settings").
// Every action with its keyboard key / mouse button and controller button; select a row (Enter / click), press the
// new key. Esc cancels, Backspace unbinds (as in LP2's own key config), a key that another action has is swapped
// over, RESET TO DEFAULTS at the end.
//
// LP2's own actions are rebound the way LP2's PC key-config screen (uIdKeyboardConfig, flash\option\id501) does it:
//   - the bindings are 45 dwords in cInfoConfig mTmpData[0] +0x34 = sInfoManager +0x68 (VK code; bit 31 set = LP2
//     mouse button id: 3 left, 4 right, 5 middle, 0xC wheel up, 0xD wheel down; 0xFFFFFFFF = none);
//   - LP2's 0x0085F200 (sPlanetPad, thiscall, no args) rebuilds the live map at sPlanetPad +0xF58 (16 bytes each:
//     pad bits low / high, key, mouse) and the HUD's key icons (0x00848110 on sPlanetFlash);
//   - the save request LP2's options menu makes, sPlanetStorage 0x008646C0(3, 0), writes it into the save
//     (section writer 0x008670B0 copies mTmpData[0] into the save body).
// All of that runs on the game thread (KeysGameThread, from warp.cpp's hkAreaMove). Our own actions are LPC.ini keys
// ([Controls] SprintKey / CrouchKey / EmoteWheelKey / ScoreboardKey, [Dev] PhotoKey / ShotKey / OverlayKey), written
// here and handed to their modules at once.
#include "ui_keys.h"
#include "ui_setpages.h"
#include "ui_ingame.h"
#include "../feel/feel.h"
#include "../dev/warp.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

// dev keys (shot.cpp, dev\photo.cpp, overlay.cpp; Keys 2026-11-02 setters)
void ShotSetKey(int vk);
void PhotoSetKey(int vk);
void OverlaySetKey(int vk);
void BugReportSetKey(int vk);  // Report 2026-11-29: dev\bugreport.cpp ([Dev] ReportKey, default F9)
void TabReloadKeys();  // ui_tab.cpp: re-read [Controls] ScoreboardKey / ScoreboardPad

namespace ui {
extern int g_emoteKey;   // ui_emote.cpp: [Controls] EmoteWheelKey (VK), read every frame
extern bool g_emoteOn;   // [UI] EmoteWheel

namespace {

// ---------------------------------------------------------------- game side
constexpr uintptr_t kInfoManager = 0x01852238;   // g_sInfoManager; key config at +0x68 (cInfoConfig mTmpData[0] +0x34)
constexpr uintptr_t kPlanetPad = 0x018DE7F4;     // g_sPlanetPad; live map at +0xF58
constexpr uintptr_t kApplyKeys = 0x0085F200;     // sPlanetPad: config -> live map + HUD icons, thiscall, RET
constexpr uintptr_t kPlanetStorage = 0x01852F50; // g_sPlanetStorage
constexpr uintptr_t kSaveRequest = 0x008646C0;   // thiscall (storage, mode, kind), RET 8; LP2's options menu: (3, 0)
constexpr uintptr_t kPlanetFlash = 0x018E0860;   // g_sPlanetFlash (message tables)
constexpr uintptr_t kMsgGet = 0x0077B280;        // const char* thiscall (flash, table, id, 0x16), RET 0xC
constexpr int kN = 45;                           // config entries

bool RawReadCfg(uint32_t* out) {
    __try {
        BYTE* im = *(BYTE**)kInfoManager;
        if (!im) return false;
        memcpy(out, im + 0x68, kN * 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawWriteCfg(const uint32_t* in) {
    __try {
        BYTE* im = *(BYTE**)kInfoManager;
        if (!im) return false;
        memcpy(im + 0x68, in, kN * 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawApply() {
    __try {
        void* pad = *(void**)kPlanetPad;
        if (!pad) return false;
        ((void(__thiscall*)(void*))kApplyKeys)(pad);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawReadLive(int32_t* key, int32_t* mouse) {  // sPlanetPad +0xF58 + 16 i: +8 key, +0xC mouse
    __try {
        BYTE* pad = *(BYTE**)kPlanetPad;
        if (!pad) return false;
        for (int i = 0; i < kN; i++) { key[i] = *(int32_t*)(pad + 0xF58 + 16 * i + 8); mouse[i] = *(int32_t*)(pad + 0xF58 + 16 * i + 12); }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawSaveRequest() {
    __try {
        void* st = *(void**)kPlanetStorage;
        if (!st) return false;
        ((void(__thiscall*)(void*, int, int))kSaveRequest)(st, 3, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int RawStorageBusy() {  // sPlanetStorage +0x5A08 (byte; the bytes above it are other fields): request in progress, 0 idle
    __try {
        BYTE* st = *(BYTE**)kPlanetStorage;
        return st ? st[0x5A08] : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
const char* RawMsg(const char* table, int id) {
    __try {
        void* f = *(void**)kPlanetFlash;
        if (!f || id < 0) return nullptr;
        const char* s = ((const char*(__thiscall*)(void*, const char*, int, int))kMsgGet)(f, table, id, 0x16);
        return s && *s ? s : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool RawU32(uintptr_t a, uint32_t* v) { __try { *v = *(uint32_t*)a; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

// LP2's default bindings (its default table 0x01645040, +8 key / +0xC mouse of each entry), as our key ids
const int kLp2Default[kN] = {
    'W', 'S', 'A', 'D', 'H', '1', '4', 1 /*LMB*/, 2 /*RMB*/, VK_LSHIFT, 'F', 'E', kKeyWheelUp, 'Q', 4 /*MMB*/, 'X', '3', '2',
    kKeyWheelDown, VK_SPACE, VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, 'R', 'Z', 0, '6', '5', VK_LCONTROL,
    VK_ESCAPE, 'G', 'C', 'V', 'K', 'J', 'T', 'Y', 'U', 'I', VK_RETURN};
// keys LP2 can show and read (its icon table 0x01372D78, VK order; the HUD's icon frame = 36 + index)
const uint8_t kLp2Vk[96] = {
    0x08, 0x09, 0x0D, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0x1B, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2D,
    0x2E, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x60, 0x61, 0x62,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6D, 0x6E, 0x6F, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77,
    0x78, 0x79, 0x7A, 0x7B, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC0, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF};
bool Lp2CanTake(int key) {
    if (key == 1 || key == 2 || key == 4 || key == kKeyWheelUp || key == kKeyWheelDown) return true;
    if (key == VK_ESCAPE) return false;
    for (uint8_t v : kLp2Vk) if (v == key) return true;
    return false;
}

int CfgToKey(uint32_t c) {
    if (c == 0xFFFFFFFFu) return 0;
    if (c & 0x80000000u) {
        switch (c & 0x7FFFFFFF) {
            case 0: case 3: return 1;
            case 1: case 4: return 2;
            case 2: case 5: return 4;
            case 0xC: return kKeyWheelUp;
            case 0xD: return kKeyWheelDown;
            default: return 0;
        }
    }
    return c < 256 ? (int)c : 0;
}
uint32_t KeyToCfg(int k) {
    switch (k) {
        case 0: return 0xFFFFFFFFu;
        case 1: return 0x80000003u;
        case 2: return 0x80000004u;
        case 4: return 0x80000005u;
        case kKeyWheelUp: return 0x8000000Cu;
        case kKeyWheelDown: return 0x8000000Du;
        default: return (uint32_t)k;
    }
}

// ---------------------------------------------------------------- the actions
enum Ours { ONone = -1, OSprint, OCrouch, OEmote, OScore, OShot, OPhoto, OOverlay, OFirstPerson, OReport, OCount };  // OFirstPerson: Visor 2026-11-05; OReport: Report 2026-11-29
const int kOurDefault[OCount] = {VK_LSHIFT, 'C', VK_F1, VK_TAB, VK_F12, VK_F8, VK_F11, 'B', VK_F9};

enum class RK { Header, Lp2, Ours, Reset };
struct Row {
    RK kind;
    int id;              // LP2 config index, or Ours
    const char* label;
    const char* pad;     // controller ("" = none / not known)
    const char* help;
};
// Controller column: LP2's own controller layout as its prompts show it (not remappable here yet).
const Row kRows[] = {
    {RK::Header, 0, "ON FOOT", "", ""},
    {RK::Lp2, 0, "MOVE FORWARD", "L-STICK", "LP2's move keys. The controller's left stick."},
    {RK::Lp2, 1, "MOVE BACK", "L-STICK", "LP2's move keys. The controller's left stick."},
    {RK::Lp2, 2, "MOVE LEFT", "L-STICK", "LP2's move keys. The controller's left stick."},
    {RK::Lp2, 3, "MOVE RIGHT", "L-STICK", "LP2's move keys. The controller's left stick."},
    {RK::Lp2, 4, "WALK", "", "Hold to walk instead of run (LP2)."},
    {RK::Lp2, 19, "JUMP", "A", "LP2's jump."},
    {RK::Ours, OSprint, "SPRINT", "", "Ours: hold while moving forward to sprint like the AI soldiers (the host's SPRINT rule "
                                      "must be on). Controller: clicking the left stick (CONTROLS page)."},
    {RK::Ours, OCrouch, "CROUCH", "", "Ours: crouch on / off (toggle) or held: CONTROLS > CROUCH. Pressed while moving it rolls "
                                      "(LP2's roll), so it can share its key with ROLL. Unbound = LP2's own crouch below."},
    {RK::Lp2, 9, "CROUCH (LP2'S OWN)", "", "LP2's held crouch. Only used while our CROUCH key is unbound."},
    {RK::Lp2, 36, "ROLL", "", "LP2's evade: a roll on foot, the dodge in a Vital Suit."},
    {RK::Lp2, 37, "VS DASH", "", "Dash in a Vital Suit. On foot, use SPRINT (LP2's short on-foot dash is replaced by it)."},
    {RK::Lp2, 5, "QUICK TURN LEFT", "", "LP2's 90-degree turn. Off on mouse and keyboard unless CONTROLS > QUICK TURN "
                                        "(MOUSE / KEYBOARD) is on."},
    {RK::Lp2, 6, "QUICK TURN RIGHT", "", "LP2's 90-degree turn. Off on mouse and keyboard unless CONTROLS > QUICK TURN "
                                         "(MOUSE / KEYBOARD) is on."},
    {RK::Header, 0, "WEAPONS", "", ""},
    {RK::Lp2, 7, "FIRE", "RT", "LP2's fire."},
    {RK::Lp2, 8, "GRENADE", "LT", "LP2's grenade throw."},
    {RK::Lp2, 28, "RELOAD", "X", "LP2's reload. Press again halfway for the active reload when the host's ACTIVE RELOAD "
                                 "rule is on."},
    {RK::Lp2, 12, "CHANGE WEAPON", "RB", "LP2's weapon change."},
    {RK::Lp2, 29, "ZOOM IN", "", "LP2's scope / zoom."},
    {RK::Lp2, 30, "ZOOM OUT", "", "LP2's zoom-out slot: unbound by default and not in LP2's own key list."},
    {RK::Header, 0, "ACTIONS", "", ""},
    {RK::Lp2, 11, "MELEE", "", "LP2's melee attack."},
    {RK::Lp2, 10, "GRAPPLE", "LB", "LP2's anchor (grappling hook)."},
    {RK::Lp2, 13, "ACTION 1", "B", "LP2's context action on this button (the prompts show which: pick up, enter, data post ...)."},
    {RK::Lp2, 14, "ACTION 2", "Y", "LP2's context action on this button (the prompts show which)."},
    {RK::Lp2, 15, "ACTION 3", "X", "LP2's context action on this button (the prompts show which)."},
    {RK::Lp2, 35, "MERGED / SUPPORT ATTACK", "", "LP2's team attack with the partner next to you."},
    {RK::Lp2, 33, "HARMONIZER", "", "LP2's harmonizer: share your thermal energy with the team."},
    {RK::Lp2, 32, "NIGHT VISION", "", "LP2's night vision."},
    {RK::Lp2, 31, "FOCUS CAMERA", "BACK", "LP2's look-at-the-event camera."},
    {RK::Header, 0, "EMOTES", "", ""},
    {RK::Ours, OEmote, "EMOTE WHEEL", "", "Ours: tap = your last emote, hold = the wheel. The key is hidden from LP2 while the "
                                          "wheel is on (CONTROLS > EMOTE WHEEL)."},
    {RK::Lp2, 20, "EMOTE 1", "START+UP", "LP2's emote slot 1 (your loadout's emotes)."},
    {RK::Lp2, 21, "EMOTE 2", "START+DOWN", "LP2's emote slot 2."},
    {RK::Lp2, 22, "EMOTE 3", "START+LEFT", "LP2's emote slot 3."},
    {RK::Lp2, 23, "EMOTE 4", "START+RIGHT", "LP2's emote slot 4."},
    {RK::Lp2, 24, "EMOTE 5", "START+LB", "LP2's emote slot 5."},
    {RK::Lp2, 25, "EMOTE 6", "START+RB", "LP2's emote slot 6."},
    {RK::Lp2, 26, "EMOTE 7", "START+LT", "LP2's emote slot 7."},
    {RK::Lp2, 27, "EMOTE 8", "START+RT", "LP2's emote slot 8."},
    {RK::Header, 0, "VITAL SUIT", "", ""},
    {RK::Lp2, 38, "RELOAD VS RIGHT WEAPON", "", "LP2's reload of the suit's right-arm weapon."},
    {RK::Lp2, 39, "RELOAD VS LEFT WEAPON", "", "LP2's reload of the suit's left-arm weapon."},
    {RK::Lp2, 16, "DROP VS RIGHT WEAPON", "", "LP2's drop of the suit's right-arm weapon."},
    {RK::Lp2, 17, "DROP VS LEFT WEAPON", "", "LP2's drop of the suit's left-arm weapon."},
    {RK::Lp2, 18, "T-ENG SUPPLIER", "", "LP2's thermal-energy supplier in a Vital Suit."},
    {RK::Lp2, 40, "VS SPECIAL MOVE 1", "", "LP2's Vital Suit special movement 1 (depends on the suit)."},
    {RK::Lp2, 41, "VS SPECIAL MOVE 2", "", "LP2's Vital Suit special movement 2."},
    {RK::Lp2, 42, "VS SPECIAL MOVE 3", "", "LP2's Vital Suit special movement 3."},
    {RK::Lp2, 43, "VS SPECIAL MOVE 4", "", "LP2's Vital Suit special movement 4."},
    {RK::Header, 0, "LOST PLANET COMBINED", "", ""},
    {RK::Ours, OFirstPerson, "FIRST PERSON", "", "Ours: first-person view on / off in gameplay (also SETTINGS > CAMERA > "
                                                "FIRST PERSON). Visor 2026-11-05."},
    {RK::Ours, OScore, "SCOREBOARD & MAP", "", "Ours: hold for the scoreboard and map in gameplay (needs the new pause menu). "
                                              "Controller: hold BACK (CONTROLS page)."},
    {RK::Ours, OShot, "SCREENSHOT", "", "Ours: saves the game's frame to the shots folder."},
    {RK::Ours, OReport, "BUG REPORT", "", "Ours: saves screenshots (with and without the HUD), where you are and what the game "
                                          "is doing to the reports folder, with a one-line note. Report 2026-11-29."},
    {RK::Ours, OPhoto, "PHOTO MODE (DEV)", "", "Developer: free camera for photos ([Dev] Enabled=1)."},
    {RK::Ours, OOverlay, "DEVELOPER MENU (DEV)", "", "Developer: the F11 dev overlay ([Dev] Enabled=1)."},
    {RK::Reset, 0, "RESET TO DEFAULTS", "", "Every key back to LP2's and our defaults. Press twice."},
};
constexpr int kRowN = sizeof(kRows) / sizeof(kRows[0]);

// ---------------------------------------------------------------- state
std::mutex g_mx;
uint32_t g_cfg[kN];          // LP2's config as last read (game thread)
bool g_cfgOk;
int g_ed[kN];                // what the page shows / the user wants (key ids)
bool g_edInit, g_edDirty;    // g_ed has edits the game hasn't confirmed (or saved) yet
bool g_touched[kN];          // entries the player changed since the last save (a profile load keeps the others)
int32_t g_liveKey[kN], g_liveMouse[kN];
bool g_liveOk;
int g_our[OCount];           // our actions' keys
std::atomic<bool> g_apply{false};
enum class SaveSt { Idle, Wanted, Waiting, Done, Failed, Deferred } g_save = SaveSt::Idle;
int g_saveFrames;
std::string g_status;
double g_statusT;
std::string g_lp2Name[kN];   // LP2's own names for its rows (MsgPC), read on the game thread
std::atomic<bool> g_wantNames{true};
std::atomic<bool> g_dumpReq{false};
std::atomic<bool> g_resetReq{false};

// capture
std::atomic<int> g_capRow{-1};  // row being rebound
int g_capSkip;               // frames before keys count (the press that started the rebind)
BYTE g_capPrev[256];
bool g_scorePad = true;      // [Controls] ScoreboardPad (cached when the page opens)
std::atomic<int> g_inject{0};      // door keys.next: "the next key pressed"
bool g_resetArmed;
double g_resetT;

double NowS() { return GetTickCount64() / 1000.0; }
void Status(const std::string& s) { g_status = s; g_statusT = NowS(); Log("keys: %s", s.c_str()); }

bool ShowRow(const Row& r) {
    if (r.kind != RK::Ours && r.kind != RK::Lp2) return true;
    if (r.kind == RK::Ours && (r.id == OPhoto || r.id == OOverlay)) return DevEnabled();
    if (r.kind == RK::Lp2 && r.id == 9) return feel::g_set.crouchKey == 0;  // LP2's crouch only while ours is unbound
    return true;
}
// rows as shown (indices into kRows); a fixed array, rebuilt in place every frame (the door thread reads it too)
int g_vis[kRowN];
volatile int g_visN;
void BuildVis() {
    int n = 0;
    for (int i = 0; i < kRowN; i++) if (ShowRow(kRows[i])) g_vis[n++] = i;
    g_visN = n;
}

// ---------------------------------------------------------------- key names
struct KN { int k; const char* show; const char* ini; };
const KN kNames[] = {
    {1, "LMB", "Mouse1"}, {2, "RMB", "Mouse2"}, {4, "MMB", "Mouse3"}, {5, "MOUSE 4", "Mouse4"}, {6, "MOUSE 5", "Mouse5"},
    {kKeyWheelUp, "WHEEL UP", ""}, {kKeyWheelDown, "WHEEL DN", ""},
    {0x08, "BACKSPACE", ""}, {0x09, "TAB", "Tab"}, {0x0D, "ENTER", ""}, {0x10, "SHIFT", "Shift"}, {0x11, "CTRL", "Ctrl"},
    {0x12, "ALT", "Alt"}, {0x13, "PAUSE", ""}, {0x14, "CAPS LOCK", "CapsLock"}, {0x1B, "ESC", ""}, {0x20, "SPACE", "Space"},
    {0x21, "PG UP", ""}, {0x22, "PG DN", ""}, {0x23, "END", ""}, {0x24, "HOME", ""}, {0x25, "LEFT", ""}, {0x26, "UP", ""},
    {0x27, "RIGHT", ""}, {0x28, "DOWN", ""}, {0x2D, "INS", ""}, {0x2E, "DEL", ""}, {0x6A, "NUM *", ""}, {0x6B, "NUM +", ""},
    {0x6D, "NUM -", ""}, {0x6E, "NUM .", ""}, {0x6F, "NUM /", ""}, {0xA0, "L-SHIFT", "LShift"}, {0xA1, "R-SHIFT", "RShift"},
    {0xA2, "L-CTRL", "LCtrl"}, {0xA3, "R-CTRL", "RCtrl"}, {0xA4, "L-ALT", "LAlt"}, {0xA5, "R-ALT", "RAlt"}, {0xBA, ";", ""},
    {0xBB, "=", ""}, {0xBC, ",", ""}, {0xBD, "-", ""}, {0xBE, ".", ""}, {0xBF, "/", ""}, {0xC0, "`", ""}, {0xDB, "[", ""},
    {0xDC, "\\", ""}, {0xDD, "]", ""}, {0xDE, "'", ""}, {0xDF, "OEM 8", ""},
};
// LPC.ini form: what feel::ParseKeyName (and ui_emote.cpp's parser, for the forms it knows) reads back
std::string IniName(int k, bool emoteParser) {
    if (k == 0) return "None";
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) return std::string(1, (char)k);
    if (k >= VK_F1 && k <= VK_F24) { char b[8]; sprintf_s(b, "F%d", k - VK_F1 + 1); return b; }
    if (!emoteParser || k == 5 || k == 6)
        for (auto& n : kNames) if (n.k == k && n.ini[0] && strcmp(n.ini, "Mouse1") && strcmp(n.ini, "Mouse2")) return n.ini;
    char b[8];
    sprintf_s(b, "0x%02X", k);
    return b;
}

// ---------------------------------------------------------------- our actions
int ReadOurKey(int o) {
    switch (o) {
        case OSprint: return feel::g_set.sprintKey;
        case OCrouch: return feel::g_set.crouchKey;
        case OEmote: return g_emoteKey;
        case OScore: {
            std::string k = IniStr(L"Controls", L"ScoreboardKey", "Tab");
            if (!_stricmp(k.c_str(), "Backquote") || k == "`") return VK_OEM_3;
            return feel::ParseKeyName(k, VK_TAB);
        }
        case OShot: return IniInt(L"Dev", L"ShotKey", VK_F12);
        case OPhoto: return IniInt(L"Dev", L"PhotoKey", VK_F8);
        case OOverlay: return IniInt(L"Dev", L"OverlayKey", VK_F11);
        case OFirstPerson: return feel::g_set.fpKey;  // Visor 2026-11-05
        case OReport: return IniInt(L"Dev", L"ReportKey", VK_F9);  // Report 2026-11-29
    }
    return 0;
}
void WriteOurKey(int o, int k) {
    char b[16];
    g_our[o] = k;
    switch (o) {
        case OSprint: feel::g_set.sprintKey = k; IniWrite(L"Controls", L"SprintKey", IniName(k, false).c_str()); break;
        case OCrouch: feel::g_set.crouchKey = k; IniWrite(L"Controls", L"CrouchKey", IniName(k, false).c_str()); break;
        case OEmote: g_emoteKey = k; IniWrite(L"Controls", L"EmoteWheelKey", IniName(k, true).c_str()); break;
        case OScore: IniWrite(L"Controls", L"ScoreboardKey", IniName(k, false).c_str()); TabReloadKeys(); break;  // re-reads the key
        case OShot: sprintf_s(b, "%d", k); IniWrite(L"Dev", L"ShotKey", b); ShotSetKey(k); break;
        case OPhoto: sprintf_s(b, "%d", k); IniWrite(L"Dev", L"PhotoKey", b); PhotoSetKey(k); break;
        case OOverlay: sprintf_s(b, "%d", k); IniWrite(L"Dev", L"OverlayKey", b); OverlaySetKey(k); break;
        case OFirstPerson: feel::g_set.fpKey = k; IniWrite(L"Controls", L"FirstPersonKey", IniName(k, false).c_str()); break;  // Visor 2026-11-05
        case OReport: sprintf_s(b, "%d", k); IniWrite(L"Dev", L"ReportKey", b); BugReportSetKey(k); break;  // Report 2026-11-29
    }
    Log("keys: %s = %s (LPC.ini)", o == OSprint ? "SprintKey" : o == OCrouch ? "CrouchKey" : o == OEmote ? "EmoteWheelKey"
        : o == OScore ? "ScoreboardKey" : o == OShot ? "ShotKey" : o == OPhoto ? "PhotoKey" : o == OFirstPerson ? "FirstPersonKey"
        : o == OReport ? "ReportKey" : "OverlayKey", KeyDisplayName(k).c_str());
}
bool OurCanTake(int o, int k) {
    if (k == 0) return true;
    if (k == 1 || k == 2 || k == kKeyWheelUp || k == kKeyWheelDown || k == VK_ESCAPE) return false;  // menus / LP2's fire and grenade
    if (k == 0x10 || k == 0x11 || k == 0x12) return false;  // the generic modifier codes (use the left / right ones)
    if (o == OScore && (k == 4 || k == 5 || k == 6)) return false;  // the overlay hides a keyboard key only
    return k > 0 && k < 256;
}

// ---------------------------------------------------------------- bindings model (g_mx held)
int KeyOf(const Row& r) { return r.kind == RK::Lp2 ? g_ed[r.id] : r.kind == RK::Ours ? g_our[r.id] : 0; }
bool CanTake(const Row& r, int k) {
    if (r.kind == RK::Lp2) return k == 0 || Lp2CanTake(k);
    return OurCanTake(r.id, k);
}
// two actions may share a key on purpose
bool SharedOk(const Row& a, const Row& b) {
    auto is = [](const Row& r, RK k, int id) { return r.kind == k && r.id == id; };
    auto pair = [&](RK k1, int i1, RK k2, int i2) { return (is(a, k1, i1) && is(b, k2, i2)) || (is(b, k1, i1) && is(a, k2, i2)); };
    if (pair(RK::Ours, OCrouch, RK::Lp2, 36)) return true;   // our crouch key rolls while moving (LP2's roll)
    if ((a.kind == RK::Lp2 && a.id == 9) || (b.kind == RK::Lp2 && b.id == 9)) return feel::g_set.crouchKey != 0;  // LP2's crouch replaced
    if ((a.kind == RK::Lp2 && a.id == 44) || (b.kind == RK::Lp2 && b.id == 44)) return true;  // LP2's menu confirm (Enter)
    if ((a.kind == RK::Lp2 && a.id == 34) || (b.kind == RK::Lp2 && b.id == 34)) return false; // Esc stays LP2's menu
    auto dev = [](const Row& r) { return r.kind == RK::Ours && (r.id == OPhoto || r.id == OOverlay || r.id == OShot || r.id == OReport); };  // Report 2026-11-29: + OReport
    if ((dev(a) && b.kind == RK::Lp2) || (dev(b) && a.kind == RK::Lp2)) return true;   // dev keys: LP2 still gets the key
    if ((is(a, RK::Ours, OEmote) && b.kind == RK::Lp2 && b.id >= 20 && b.id <= 27) ||
        (is(b, RK::Ours, OEmote) && a.kind == RK::Lp2 && a.id >= 20 && a.id <= 27)) return true;  // the wheel hides it from LP2
    return false;
}
void SetKey(const Row& r, int k) {
    if (r.kind == RK::Lp2) { g_ed[r.id] = k; g_edDirty = true; g_touched[r.id] = true; }
    else if (r.kind == RK::Ours) WriteOurKey(r.id, k);
}
// every row (also the hidden ones: LP2's menu keys) that holds key k, except `self`
std::vector<const Row*> Holders(int k, const Row* self) {
    std::vector<const Row*> v;
    if (!k) return v;
    for (auto& r : kRows)
        if (&r != self && (r.kind == RK::Lp2 || r.kind == RK::Ours) && ShowRow(r) && KeyOf(r) == k) v.push_back(&r);
    static const Row menu = {RK::Lp2, 34, "MENU", "", ""}, confirm = {RK::Lp2, 44, "CONFIRM", "", ""};
    if (g_ed[34] == k) v.push_back(&menu);
    if (g_ed[44] == k) v.push_back(&confirm);
    return v;
}
std::string Assign(const Row& r, int k) {  // returns what happened
    int old = KeyOf(r);
    if (k == old) return std::string(r.label) + " stays on " + KeyDisplayName(k) + ".";
    if (!CanTake(r, k)) {
        if (r.kind == RK::Lp2) return KeyDisplayName(k) + " can't be read by LP2 for " + r.label + ".";
        return KeyDisplayName(k) + " can't be used for " + r.label + ".";
    }
    std::string msg = std::string(r.label) + " = " + KeyDisplayName(k) + ".";
    for (const Row* o : Holders(k, &r)) {
        if (SharedOk(r, *o)) { msg += std::string("  Shared with ") + o->label + " (works as designed)."; continue; }
        // swap: the other action gets this one's old key, if it can take it and nobody else needs it
        bool ok = old && CanTake(*o, old);
        for (const Row* p : Holders(old, o)) if (p != &r && !SharedOk(*o, *p)) ok = false;
        SetKey(*o, ok ? old : 0);
        msg += std::string("  ") + o->label + (ok ? " moved to " + KeyDisplayName(old) + " (swapped)." : " is now unbound.");
    }
    SetKey(r, k);
    if (r.kind == RK::Lp2) g_apply = true;
    return msg;
}

void ReadOurs() { for (int o = 0; o < OCount; o++) g_our[o] = ReadOurKey(o); }

void ResetAll() {
    for (int i = 0; i < kN; i++) { g_ed[i] = kLp2Default[i]; g_touched[i] = true; }
    g_edDirty = true;
    g_apply = true;
    for (int o = 0; o < OCount; o++) WriteOurKey(o, kOurDefault[o]);
}

const Row* VisRow(int i) { return i >= 0 && i < g_visN ? &kRows[g_vis[i]] : nullptr; }

void FinishCapture(int key, bool clear) {
    const Row* r = VisRow(g_capRow);
    g_capRow = -1;
    InputReset();
    if (!r) return;
    std::lock_guard<std::mutex> l(g_mx);
    if (clear) {
        if (r->kind == RK::Lp2 && (r->id == 0 || r->id == 1 || r->id == 2 || r->id == 3)) { Status("The move keys can't be unbound."); return; }
        SetKey(*r, 0);
        if (r->kind == RK::Lp2) g_apply = true;
        Status(std::string(r->label) + " is now unbound.");
        return;
    }
    Status(Assign(*r, key));
}

}  // namespace

// ---------------------------------------------------------------- public: names
std::string KeyDisplayName(int k) {
    if (k <= 0) return "-";
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) return std::string(1, (char)k);
    if (k >= 0x60 && k <= 0x69) { char b[8]; sprintf_s(b, "NUM %d", k - 0x60); return b; }
    if (k >= VK_F1 && k <= VK_F24) { char b[8]; sprintf_s(b, "F%d", k - VK_F1 + 1); return b; }
    for (auto& n : kNames) if (n.k == k) return n.show;
    char b[8];
    sprintf_s(b, "KEY %02X", k);
    return b;
}
const char* KeysIconFrameName(int frame) {  // LP2's icon frames: 36 + index into its VK table, 132.. mouse, 141 none
    static std::string s[96];
    if (frame >= 36 && frame < 36 + 96) {
        if (s[frame - 36].empty()) s[frame - 36] = KeyDisplayName(kLp2Vk[frame - 36]);
        return s[frame - 36].c_str();
    }
    switch (frame) {
        case 132: return "LMB";
        case 133: return "RMB";
        case 134: return "MMB";
        case 135: return "WHEEL UP";
        case 136: return "WHEEL DN";
    }
    return "";
}

// ---------------------------------------------------------------- public: the page
void KeysPageOpened() {
    std::lock_guard<std::mutex> l(g_mx);
    ReadOurs();
    std::string sp = IniStr(L"Controls", L"ScoreboardPad", "Back");
    g_scorePad = !_stricmp(sp.c_str(), "Back") || !_stricmp(sp.c_str(), "View");
    if (!g_edDirty && g_cfgOk) for (int i = 0; i < kN; i++) g_ed[i] = CfgToKey(g_cfg[i]);
    if (!g_edInit && !g_cfgOk) for (int i = 0; i < kN; i++) g_ed[i] = kLp2Default[i];
    g_edInit = true;
    g_resetArmed = false;
    BuildVis();
}

int KeysRowCount() {
    if (g_capRow < 0) BuildVis();  // (not while a rebind holds a row index)
    return g_visN;
}

void KeysRowView(int i, SetRowView* v) {
    const Row* r = VisRow(i);
    if (!r) return;
    std::lock_guard<std::mutex> l(g_mx);
    v->label = r->label;
    v->help = r->help;
    v->arrows = false;
    if (r->kind == RK::Header) { v->header = true; return; }
    if (r->kind == RK::Reset) {
        v->applies = 3;
        v->value = g_resetArmed ? "PRESS AGAIN" : "";
        v->warn = g_resetArmed;
        return;
    }
    v->keycaps = true;
    int k = KeyOf(*r);
    v->value = k ? KeyDisplayName(k) : "-";
    v->value2 = r->pad;
    if (r->kind == RK::Ours) {
        if (r->id == OSprint) v->value2 = feel::g_set.sprintPad ? "L-STICK" : "";
        if (r->id == OScore) v->value2 = g_scorePad ? "BACK" : "";
        if (r->id == OEmote && !g_emoteOn) { v->grey = true; v->note = "The emote wheel is off (CONTROLS > EMOTE WHEEL)."; }
    }
    if (g_capRow == i) { v->value = "PRESS A KEY"; v->blink = true; }
    // shared keys
    if (k && g_capRow != i) {
        for (const Row* o : Holders(k, r)) {
            if (!v->note.empty()) v->note += "  ";
            v->note += std::string("Also on ") + o->label + (SharedOk(*r, *o) ? " (by design)." : ".");
            if (!SharedOk(*r, *o)) v->warn = true;
        }
    }
    if (r->kind == RK::Lp2 && !g_lp2Name[r->id].empty()) {
        if (!v->note.empty()) v->note += "  ";
        v->note += "LP2 calls it \"" + g_lp2Name[r->id] + "\".";
    }
    if (r->kind == RK::Lp2 && g_liveOk && !g_edDirty) {  // what LP2's live map says (should agree)
        int live = g_liveKey[r->id] != -1 ? g_liveKey[r->id] : CfgToKey(0x80000000u | (uint32_t)g_liveMouse[r->id]);
        if (live != k) { if (!v->note.empty()) v->note += "  "; v->note += "LP2's live map has " + KeyDisplayName(live) + "."; }
    }
}

void KeysAccept(int i) {
    const Row* r = VisRow(i);
    if (!r || r->kind == RK::Header) return;
    if (r->kind == RK::Reset) {
        if (g_resetArmed && NowS() - g_resetT < 5.0) {
            std::lock_guard<std::mutex> l(g_mx);
            g_resetArmed = false;
            ResetAll();
            Status("All keys are back to the defaults.");
        } else { g_resetArmed = true; g_resetT = NowS(); }
        return;
    }
    if (r->kind == RK::Lp2 && ProfileLoading()) { Status("Your profile is still loading: try again in a second."); return; }
    g_resetArmed = false;
    for (int k = 0; k < 256; k++) g_capPrev[k] = (GetAsyncKeyState(k) & 0x8000) ? 1 : 0;  // keys held now don't count
    g_inject = 0;
    g_capSkip = 2;
    g_capRow = i;
    Log("keys: rebinding %s (now %s)", r->label, KeyDisplayName(KeyOf(*r)).c_str());
}

bool KeysCapturing() { return g_capRow >= 0; }

void KeysCaptureFrame(const InputFrame& in) {
    if (g_capRow < 0) return;
    int inj = g_inject.exchange(0);
    if (inj) {  // door keys.next
        if (inj == VK_ESCAPE) { g_capRow = -1; Status("Rebind cancelled."); InputReset(); return; }
        if (inj == VK_BACK) { FinishCapture(0, true); return; }
        FinishCapture(inj, false);
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool focus = pid == GetCurrentProcessId();
    if (g_capSkip > 0) {  // the frame that started the rebind: only note what is held
        g_capSkip--;
        for (int k = 1; k < 256; k++) g_capPrev[k] = g_capPrev[k] || (focus && (GetAsyncKeyState(k) & 0x8000));
        return;
    }
    if (in.pad && (in.nav & NavBack)) { g_capRow = -1; Status("Rebind cancelled."); InputReset(); return; }
    if (in.wheel > 0.f) { FinishCapture(kKeyWheelUp, false); return; }
    if (in.wheel < 0.f) { FinishCapture(kKeyWheelDown, false); return; }
    for (int k = 1; k < 256; k++) {
        bool down = focus && (GetAsyncKeyState(k) & 0x8000);
        bool edge = down && !g_capPrev[k];
        g_capPrev[k] = down ? 1 : 0;
        if (!edge || k == 0x10 || k == 0x11 || k == 0x12) continue;  // the generic shift / ctrl / alt come with L / R
        if (k == VK_ESCAPE) { g_capRow = -1; Status("Rebind cancelled."); InputReset(); return; }
        if (k == VK_BACK) { FinishCapture(0, true); return; }
        FinishCapture(k, false);
        return;
    }
    if (in.click) { FinishCapture(1, false); return; }    // DirectInput hand-off (GetAsyncKeyState may miss them)
    if (in.rclick) { FinishCapture(2, false); return; }
}

std::string KeysStatus() {
    std::string s;
    {
        std::lock_guard<std::mutex> l(g_mx);
        switch (g_save) {
            case SaveSt::Wanted: case SaveSt::Waiting: s = "Saving to LP2's save..."; break;
            case SaveSt::Deferred: s = "LP2's keys apply now; they are saved once your profile has loaded."; break;
            case SaveSt::Failed: s = "LP2 didn't confirm the save: the keys apply for this session."; break;
            default: break;
        }
        if (NowS() - g_statusT < 8.0 && !g_status.empty()) s = g_status + (s.empty() ? "" : "  " + s);
    }
    return s;
}

// ---------------------------------------------------------------- game thread
void KeysGameThread() {
    uint32_t cfg[kN];
    bool ok = RawReadCfg(cfg);
    int32_t lk[kN], lm[kN];
    bool live = RawReadLive(lk, lm);
    bool loading = ProfileLoading();
    bool canSave = !loading && (WarpProfileState() == WarpProfile::Loaded || !InTitle());
    if (g_wantNames && ok) {  // LP2's own names for its key-config rows (MsgPC), once the message tables are there
        uint32_t nameTbl[45];
        bool any = false;
        if (RawU32(0x01636DD0, &nameTbl[0])) {
            for (int i = 0; i < 45; i++) RawU32(0x01636DD0 + 4 * i, &nameTbl[i]);
            std::string names[kN];
            auto take = [&](uintptr_t rows, int n) {  // {name index, config index} pairs, as uIdKeyboardConfig lists them
                for (int r = 0; r < n; r++) {
                    uint32_t ni = 0, ci = 0;
                    if (!RawU32(rows + 8 * r, &ni) || !RawU32(rows + 8 * r + 4, &ci) || ci >= kN || ni >= 45) continue;
                    const char* s = RawMsg("MsgPC", (int)nameTbl[ni]);
                    if (s) { if (!names[ci].empty()) names[ci] += " / "; names[ci] += s; any = true; }
                }
            };
            take(0x01636C70, 35);  // on foot (rows 0 / 1: mouse speed / sensitivity, config 0x2E / 0x2F: skipped)
            take(0x01636D88, 9);   // Vital Suit
            if (any) {
                std::lock_guard<std::mutex> l(g_mx);
                for (int i = 0; i < kN; i++) {
                    std::string s = names[i];
                    for (auto& c : s) if (c == '\n' || c == '\r') c = ' ';
                    g_lp2Name[i] = s;
                }
                g_wantNames = false;
            }
        }
    }
    std::lock_guard<std::mutex> l(g_mx);
    if (ok) {
        memcpy(g_cfg, cfg, sizeof(cfg));
        g_cfgOk = true;
        // no edits of ours pending: the page shows LP2's config as it is (the profile loads after the title shows)
        if (!g_edDirty && !g_apply && g_capRow < 0) { for (int i = 0; i < kN; i++) g_ed[i] = CfgToKey(cfg[i]); g_edInit = true; }
    }
    if (live) { memcpy(g_liveKey, lk, sizeof(lk)); memcpy(g_liveMouse, lm, sizeof(lm)); g_liveOk = true; }
    if (g_dumpReq.exchange(false)) {
        for (int i = 0; i < kN; i++)
            Log("keys: LP2 %2d cfg %08X (%s) live key %d mouse %d  \"%s\"", i, g_cfg[i], KeyDisplayName(CfgToKey(g_cfg[i])).c_str(),
                g_liveKey[i], g_liveMouse[i], g_lp2Name[i].c_str());
        for (int o = 0; o < OCount; o++) Log("keys: ours %d = %s", o, KeyDisplayName(g_our[o]).c_str());
    }
    if (g_resetReq.exchange(false)) { ResetAll(); Status("All keys are back to the defaults (door)."); }
    if (!ok) return;
    // a profile load (aGuide / our title load) replaces the config: unsaved edits are put back on top
    if (g_edDirty && !g_apply && g_save != SaveSt::Waiting) {
        bool same = true;
        for (int i = 0; i < kN; i++) if (KeyToCfg(g_ed[i]) != cfg[i]) same = false;
        if (!same && !loading) {  // keep the loaded keys, put the player's changed ones on top
            for (int i = 0; i < kN; i++) if (!g_touched[i]) g_ed[i] = CfgToKey(cfg[i]);
            g_apply = true;
            Log("keys: LP2's config changed under our edits (profile load): applying the changed keys again");
        }
    }
    if (g_apply && !loading) {
        uint32_t want[kN];
        for (int i = 0; i < kN; i++) want[i] = KeyToCfg(g_ed[i]);
        if (RawWriteCfg(want) && RawApply()) {
            g_apply = false;
            memcpy(g_cfg, want, sizeof(want));
            g_save = SaveSt::Wanted;
            Log("keys: LP2 key config written (sInfoManager +0x68) and applied (0x0085F200)");
        }
    }
    if (g_save == SaveSt::Wanted || g_save == SaveSt::Deferred) {
        if (!IniInt(L"Controls", L"SaveLp2Keys", 1)) {  // tests: don't touch the save (the keys stay for this session)
            g_save = SaveSt::Idle; g_edDirty = false; memset(g_touched, 0, sizeof(g_touched));
        }
        else if (!canSave) g_save = SaveSt::Deferred;
        else if (RawStorageBusy() == 0) {
            if (RawSaveRequest()) { g_save = SaveSt::Waiting; g_saveFrames = 0; Log("keys: LP2 save requested (0x008646C0(3, 0))"); }
            else g_save = SaveSt::Failed;
        }
    } else if (g_save == SaveSt::Waiting) {
        int busy = RawStorageBusy();
        if ((busy == 0 && ++g_saveFrames > 20) || ++g_saveFrames > 60 * 30) {
            g_save = busy == 0 ? SaveSt::Done : SaveSt::Failed;
            if (g_save == SaveSt::Done) {
                g_edDirty = false; memset(g_touched, 0, sizeof(g_touched));
                g_status = "Saved to LP2's save."; g_statusT = NowS();
            }
            Log("keys: LP2 save %s after %d frames", busy == 0 ? "finished" : "timed out", g_saveFrames);
        }
    }
}

// ---------------------------------------------------------------- door (fields.cpp keys.*)
// keys.idx (LP2 entry 0..44, or 100 + our action) selects what keys.cfg / keys.live / keys.ed read and what keys.row
// rebinds; keys.next = "the next key pressed" (key id: VK, 1 / 2 / 4 mouse, 256 / 257 wheel, 27 cancels, 8 unbinds).
namespace { std::atomic<int> g_doorIdx{0}; }
bool KeysDoorGet(const char* what, double* v) {
    if (!strcmp(what, "page")) { *v = SettingsPagesPage(); return true; }
    if (!strcmp(what, "row")) { *v = g_capRow; return true; }
    if (!strcmp(what, "sel")) { *v = SettingsPagesSel(); return true; }   // Expo 2026-11-07
    if (!strcmp(what, "peek")) { *v = SettingsPagesPeekShown() ? 1 : 0; return true; }   // HudScale2
    if (HudLayoutDoorGet(what, v)) return true;   // HudScale2: layout screen
    if (!strcmp(what, "step")) { *v = 0; return true; }                    // Expo 2026-11-07
    if (!strcmp(what, "idx")) { *v = g_doorIdx; return true; }
    std::lock_guard<std::mutex> l(g_mx);
    int i = g_doorIdx;
    if (!strcmp(what, "save")) { *v = (double)(int)g_save; return true; }  // 0 idle 1 wanted 2 waiting 3 done 4 failed 5 deferred
    if (i >= 100 && i < 100 + OCount) {
        if (!strcmp(what, "ed") || !strcmp(what, "cfg") || !strcmp(what, "live")) { *v = ReadOurKey(i - 100); return true; }
        return false;
    }
    if (i < 0 || i >= kN) return false;
    if (!strcmp(what, "cfg")) { *v = (double)CfgToKey(g_cfg[i]); return g_cfgOk; }  // LP2's config (sInfoManager +0x68)
    if (!strcmp(what, "live")) {                                                   // LP2's live map (sPlanetPad +0xF58)
        *v = g_liveKey[i] != -1 ? g_liveKey[i] : CfgToKey(0x80000000u | (uint32_t)g_liveMouse[i]);
        return g_liveOk;
    }
    if (!strcmp(what, "ed")) { *v = g_ed[i]; return true; }  // what the page shows
    return false;
}
bool KeysDoorSet(const char* what, double v) {
    if (!strcmp(what, "page")) { if (v < 0 || v >= PCount || KeysCapturing()) return false; SettingsPagesOpen((int)v); return true; }
    if (!strcmp(what, "sel")) return SettingsPagesSelect((int)v);   // Expo 2026-11-07: select a settings row
    if (!strcmp(what, "peek")) { SettingsPagesPeekForce(v != 0); return true; }   // HudScale2
    if (!strcmp(what, "layout") || !strcmp(what, "lpick") || !strcmp(what, "lmove") || !strcmp(what, "lsize") || !strcmp(what, "lreset")) return HudLayoutDoorSet(what, v);   // HudScale2: layout screen
    if (!strcmp(what, "step")) return SettingsPagesStep((int)v);    // Expo 2026-11-07: left / right on it
    if (!strcmp(what, "idx")) { int n = (int)v; if ((n < 0 || n >= kN) && (n < 100 || n >= 100 + OCount)) return false; g_doorIdx = n; return true; }
    if (!strcmp(what, "row")) {  // 1 = start rebinding the keys.idx action (the KEYBINDS page must be showing)
        if (v != 1 || SettingsPagesPage() != PKeybinds) return false;
        KeysPageOpened();
        int want = g_doorIdx, row = -1;
        for (int i = 0; i < g_visN; i++) {
            const Row& r = kRows[g_vis[i]];
            if ((r.kind == RK::Lp2 && r.id == want) || (r.kind == RK::Ours && r.id + 100 == want)) row = i;
        }
        if (row < 0) return false;
        KeysAccept(row);
        return g_capRow == row;
    }
    if (!strcmp(what, "next")) { if (g_capRow < 0) return false; g_inject = (int)v; return true; }
    if (!strcmp(what, "reset")) { if (v != 1) return false; g_resetReq = true; return true; }
    if (!strcmp(what, "dump")) { g_wantNames = true; g_dumpReq = true; return true; }
    return false;
}

}  // namespace ui
