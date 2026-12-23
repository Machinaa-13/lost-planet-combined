// Loadout & Customization (Tailor, 2026-11-02). See ui_custom.h and notes\customization.md.
//
// Tabs: PARTS (soldier + 4 part slots with colours, status symbol), WEAPONS (5 weapon sets + 5 grenade families),
// EMOTES (LP2's "reactions": 8 slots, the base of the emote wheel later), ABILITIES (2 slots), TITLE (LP2's "noms de
// guerre"), PRESETS (which soldier and which of its 2 saved looks; "use my soldier in the campaign").
// Left panel: the rows of the tab. Right panel: the choices for the highlighted row (locked ones greyed with how to
// unlock them) and the description. On a screen wider than 16:9 both panels dock into the side bands, so the middle
// 16:9 stays clear (for the live soldier preview later).
//
// Item names are LP2's own text, fetched at run time from the game's message tables (0x0077B280: MsgMyPage,
// MsgCommon, MsgNickname), so no Capcom text is in our files. The id -> name mappings below are what LP2's own list
// screen (0x00F180A0) uses.
#include "ui_internal.h"
#include "ui_custom.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../lp1/lp1_bandero.h"   // Bandero 2026-12-10: Bandero's pistol in the loadout lists
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace ui {
namespace {

// ---------------------------------------------------------------- game side (addresses: notes\customization.md)
constexpr uintptr_t kGameManager = 0x018520C0;   // g_sGameManager
constexpr uintptr_t kPlanetFlash = 0x018E0860;   // g_sPlanetFlash (owner of the message tables)
constexpr uintptr_t kPlanetStorage = 0x01852F50; // g_sPlanetStorage
constexpr uintptr_t kMsgGet = 0x0077B280;        // const char* __thiscall (flash, table, id, 0x16), ret 0xC
constexpr uintptr_t kSaveRequest = 0x008646C0;   // void __thiscall (storage, mode, kind), ret 8; customize uses (3, 0)

// sGameManager offsets
enum : unsigned {
    oReact = 0x501D8,      // u8[8]   equipped emotes (reaction ids)
    oWSet = 0x501E0,       // u8[5]   chosen weapon per weapon set (0..6)
    oGren = 0x501E5,       // u8[5]   chosen grenade per family (0..4)
    oAbil = 0x501F4,       // s8[2]   ability ids (-1 none)
    oAbilOwned = 0x501FC,  // u32[2]  owned abilities, MSB-first by ability id
    oChar = 0x50790,       // u32     current soldier 0..4
    oRec = 0x50794,        // 10 x 8  looks, index soldier + 5 x preset: bytes 0-3 part ids, byte 4 status symbol
    oPreset = 0x507E4,     // u8[5]   current look per soldier (0..1)
    oNickOwned = 0x507EC,  // u32[32] 2 bits per title from id 0x30
    oNick = 0x5086C,       // u32     current title (low 15 bits) | 0x8000 = shown
    oFlags = 0x50870,      // u16     bit 3 = use your soldier in the campaign
    oSymUnlocked = 0x50880, oSymShow = 0x50881, oPartsChanged = 0x50882, oWeapChanged = 0x50883,
    oWeapOwned = 0x5088C,  // 40 bits, LSB-first per byte: set * 8 + choice
    oGrenOwned = 0x50891,  // u8[5]   bit choice per family
    oReactOwned = 0x509C8, // u32[4]  120 bits, MSB-first
    oCredits = 0x50D1C,    // u32     slot machine credits
};
const unsigned kPartOwned[4] = {0x50710, 0x50730, 0x50770, 0x50750};  // head, torso, backpack, legs
const uintptr_t kPartCodes[4] = {0x01640DA8, 0x016411B0, 0x01640FC0, 0x01641468};  // part id -> model code
const int kPartCount[4] = {0x86, 0xAD, 0x7B, 0x7B};
constexpr uintptr_t kWeaponName = 0x017FBD00;  // u32[70]: (row * 7 + choice) -> MsgCommon id
constexpr uintptr_t kWeaponDesc = 0x01633588;  // u32[70]: -> description index
constexpr uintptr_t kAbilList = 0x016336F8;    // s32[43]: list order -> ability id, -1 ends
constexpr uintptr_t kAbilCost = 0x017FBCD4;    // u8[43]: slots used, by list index
constexpr uintptr_t kReactCat = 0x016336A0;    // u32[7]: emotes per category

bool RawRead(const void* src, void* dst, size_t n) {
    __try { memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawWrite(void* dst, const void* src, size_t n) {
    __try { memcpy(dst, src, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
BYTE* GM() { BYTE* g = nullptr; RawRead((void*)kGameManager, &g, 4); return g; }

using MsgFn = const char*(__thiscall*)(void*, const char*, int, int);
const char* RawMsg(const char* table, int id) {
    __try {
        void* f = *(void**)kPlanetFlash;
        if (!f) return nullptr;
        const char* s = ((MsgFn)kMsgGet)(f, table, id, 0x16);
        if (s && !*s) return nullptr;
        return s;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
using SaveFn = void(__thiscall*)(void*, int, int);
bool RawSaveRequest() {
    __try {
        void* st = *(void**)kPlanetStorage;
        if (!st) return false;
        ((SaveFn)kSaveRequest)(st, 3, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int RawStorageBusy() {  // sPlanetStorage +0x5A08: the request in progress (0 = idle)
    __try {
        BYTE* st = *(BYTE**)kPlanetStorage;
        return st ? st[0x5A08] : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// ---- the live soldier: LP2's customize room (scene aCustomize: room s080, camera uCustomCamera, model uHmCustom)
constexpr DWORD kCustomizeDti = 0x01854DD0;     // aCustomize::DTI
constexpr DWORD kTitleDti = 0x01855294;         // aTitle::DTI
constexpr uintptr_t kChangeScene = 0x0083C6D0;  // sPlanetArea vtable +0x24: void __thiscall (pa, MtDTI*)
constexpr uintptr_t kSetPart = 0x00C3DB30;      // uHmCustom: void __thiscall (hm, slot 0..3 | 4 = status symbol, code, 1), ret 0xC
bool RawChangeScene(DWORD dti) {
    __try {
        void* pa = *(void**)0x018D0CD4;
        if (!pa) return false;
        ((void(__thiscall*)(void*, void*))kChangeScene)(pa, (void*)dti);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// the uHmCustom of the running aCustomize scene (top of sPlanetArea's scene stack +0x34 = uIdCustomize, +0x344 = model)
BYTE* RawRoomModel() {
    Lp2LockSnap lp2snap108;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* pa = *(BYTE**)0x018D0CD4;
        if (!pa) return nullptr;
        unsigned n = *(unsigned*)(pa + 0x3824);
        if (n == 0 || n > 8) return nullptr;
        BYTE* top = *(BYTE**)(pa + 0x382C + (n - 1) * 4);
        if (!top) return nullptr;
        BYTE* dti = ((BYTE*(__thiscall*)(void*))(*(void***)top)[4])(top);
        const char* name = dti ? *(const char**)(dti + 4) : nullptr;
        if (!name || strcmp(name, "aCustomize")) return nullptr;
        BYTE* ui = *(BYTE**)(top + 0x34);
        if (!ui) return nullptr;
        BYTE* hm = *(BYTE**)(ui + 0x344);
        if (!hm || (*(uint32_t*)(hm + 4) & 7) == 0) return nullptr;
        return hm;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap108, "ui_custom.cpp:108")) { return nullptr; }
}
bool RawSetPart(BYTE* hm, int slot, uint32_t code) {
    __try { ((void(__thiscall*)(void*, int, uint32_t, int))kSetPart)(hm, slot, code, 1); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RawTurn(BYTE* hm, float angle) {  // uCoord::mQuat (+0x40): a turn around the vertical axis
    __try {
        float* q = (float*)(hm + 0x40);
        q[0] = 0.f; q[1] = sinf(angle * 0.5f); q[2] = 0.f; q[3] = cosf(angle * 0.5f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// the customization fields (a copy of sGameManager's)
struct Save {
    bool ok;
    uint32_t character;
    uint8_t rec[10][8];
    uint8_t preset[5];
    uint8_t wset[5], gren[5];
    uint8_t react[8];
    int8_t abil[2];
    uint32_t nick;
    uint16_t flags;
    uint8_t symUnlocked, symShow;
    uint32_t partOwned[4][8];
    uint8_t weapOwned[5], grenOwned[5];
    uint32_t reactOwned[4];
    uint32_t abilOwned[2];
    uint32_t nickOwned[32];
    uint32_t credits;
};

bool LoadSave(Save* s) {
    memset(s, 0, sizeof(*s));
    BYTE* g = GM();
    if (!g) return false;
    bool ok = RawRead(g + oChar, &s->character, 4) && RawRead(g + oRec, s->rec, 80) && RawRead(g + oPreset, s->preset, 5) &&
              RawRead(g + oWSet, s->wset, 5) && RawRead(g + oGren, s->gren, 5) && RawRead(g + oReact, s->react, 8) &&
              RawRead(g + oAbil, s->abil, 2) && RawRead(g + oNick, &s->nick, 4) && RawRead(g + oFlags, &s->flags, 2) &&
              RawRead(g + oSymUnlocked, &s->symUnlocked, 1) && RawRead(g + oSymShow, &s->symShow, 1) &&
              RawRead(g + oWeapOwned, s->weapOwned, 5) && RawRead(g + oGrenOwned, s->grenOwned, 5) &&
              RawRead(g + oReactOwned, s->reactOwned, 16) && RawRead(g + oAbilOwned, s->abilOwned, 8) &&
              RawRead(g + oNickOwned, s->nickOwned, 128) && RawRead(g + oCredits, &s->credits, 4);
    for (int i = 0; ok && i < 4; i++) ok = RawRead(g + kPartOwned[i], s->partOwned[i], 32);
    if (s->character > 4) s->character = 0;
    for (int i = 0; i < 5; i++) if (s->preset[i] > 1) s->preset[i] = 0;
    s->ok = ok;
    return ok;
}

// writes what differs from the game's current values (game thread); mirrors the old screen's commit 0x00EE44E0
bool CommitSave(const Save& m) {
    Save cur;
    if (!m.ok || !LoadSave(&cur)) return false;
    BYTE* g = GM();
    bool parts = memcmp(cur.rec, m.rec, sizeof(m.rec)) || memcmp(cur.preset, m.preset, 5) || cur.character != m.character;
    bool weap = memcmp(cur.wset, m.wset, 5) || memcmp(cur.gren, m.gren, 5);
    bool ok = true;
    if (cur.character != m.character) ok &= RawWrite(g + oChar, &m.character, 4);
    if (memcmp(cur.rec, m.rec, 80)) ok &= RawWrite(g + oRec, m.rec, 80);
    if (memcmp(cur.preset, m.preset, 5)) ok &= RawWrite(g + oPreset, m.preset, 5);
    if (memcmp(cur.wset, m.wset, 5)) ok &= RawWrite(g + oWSet, m.wset, 5);
    if (memcmp(cur.gren, m.gren, 5)) ok &= RawWrite(g + oGren, m.gren, 5);
    if (memcmp(cur.react, m.react, 8)) ok &= RawWrite(g + oReact, m.react, 8);
    if (memcmp(cur.abil, m.abil, 2)) ok &= RawWrite(g + oAbil, m.abil, 2);
    if (cur.nick != m.nick) ok &= RawWrite(g + oNick, &m.nick, 4);
    uint16_t flags = (uint16_t)((cur.flags & ~8) | (m.flags & 8));  // only bit 3 is ours; the game owns the rest
    if (cur.flags != flags) ok &= RawWrite(g + oFlags, &flags, 2);
    if (cur.symShow != m.symShow) ok &= RawWrite(g + oSymShow, &m.symShow, 1);
    uint8_t one = 1;
    if (parts) ok &= RawWrite(g + oPartsChanged, &one, 1);  // as the old screen does when the look changed
    if (weap) ok &= RawWrite(g + oWeapChanged, &one, 1);
    return ok;
}

// game tables, read once
struct Tables {
    bool ok;
    uint32_t partCode[4][0xB0];
    uint32_t weapName[70], weapDesc[70];
    int32_t abilList[43];
    uint8_t abilCost[44];
    uint32_t reactCat[7];
};
bool LoadTables(Tables* t) {
    memset(t, 0, sizeof(*t));
    bool ok = true;
    for (int s = 0; s < 4; s++) ok &= RawRead((void*)kPartCodes[s], t->partCode[s], kPartCount[s] * 4);
    ok &= RawRead((void*)kWeaponName, t->weapName, sizeof(t->weapName)) && RawRead((void*)kWeaponDesc, t->weapDesc, sizeof(t->weapDesc)) &&
          RawRead((void*)kAbilList, t->abilList, sizeof(t->abilList)) && RawRead((void*)kAbilCost, t->abilCost, 43) &&
          RawRead((void*)kReactCat, t->reactCat, sizeof(t->reactCat));
    t->ok = ok;
    return ok;
}

// ---------------------------------------------------------------- names (LP2's own text, built on the game thread)
// heads: first part id of each style -> MsgMyPage 0x5A + i (LP2's list screen 0x00F180A0)
const uint8_t kHeadIds[40] = {0x01, 0x05, 0x09, 0x0d, 0x0e, 0x12, 0x16, 0x1a, 0x1b, 0x1f, 0x23, 0x27, 0x28, 0x29,
                              0x2d, 0x31, 0x35, 0x39, 0x3d, 0x41, 0x45, 0x49, 0x4d, 0x51, 0x55, 0x56, 0x5a, 0x5e,
                              0x5f, 0x63, 0x67, 0x6b, 0x6c, 0x6d, 0x71, 0x75, 0x79, 0x7d, 0x81, 0x82};
// torso / backpack / legs: style k (first id 1 + 4k) -> MsgMyPage id
const uint8_t kBodyNames[30] = {0x5a, 0x5b, 0x5c, 0x5e, 0x5f, 0x60, 0x62, 0x63, 0x64, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c,
                                0x6d, 0x6e, 0x6f, 0x70, 0x71, 0x73, 0x74, 0x76, 0x77, 0x78, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f};
// titles: category, sub-category -> first id offset (from 0x30) and count (uIdCustomize 0x00EE4CC0 and its callback)
const int kNickBase[5][2] = {{0x9c, 0x116}, {0x00, 0x33}, {0x5c, 0x85}, {300, 0x1b5}, {0x1dc, 0x1ea}};
const int kNickCount[5][2] = {{0x7a, 0x16}, {0x33, 0x29}, {0x29, 0x17}, {0x89, 0x27}, {9, 0xb}};

struct Style { int first = 0, count = 1; std::string name; };
struct Names {
    bool ok = false;
    std::string chars[5], slot[4], wsetName[5], grenFam[5], reactCat[7], nickCat[5], nickSub[5][2], symbol, on, off;
    std::string weapon[70], weaponDesc[70];
    std::string react[120];
    std::string abil[43], abilDesc[43];
    std::vector<std::string> nick;  // by id, 0x225 entries
    std::vector<Style> styles[4];
    std::string headStartMsg;
};
Names g_names;
Tables g_gt;

std::string M(const char* table, int id, const char* fallback) {
    const char* s = RawMsg(table, id);
    std::string r = s ? s : fallback;
    for (char& c : r) if (c == '\n' || c == '\r') c = ' ';
    return r;
}

void BuildNames() {
    Names& n = g_names;
    if (!LoadTables(&g_gt)) { Log("custom: game tables not readable"); return; }
    if (!RawMsg("MsgMyPage", 0x40) || !RawMsg("MsgCommon", 0)) return;  // tables not loaded yet: try next frame
    char fb[64];
    for (int i = 0; i < 5; i++) { sprintf_s(fb, "Soldier %d", i + 1); n.chars[i] = M("MsgMyPage", 0x40 + i, fb); }
    const int slotMsg[4] = {0x4f, 0x50, 0x52, 0x51};
    const char* slotFb[4] = {"Head", "Torso", "Backpack", "Legs"};
    for (int i = 0; i < 4; i++) n.slot[i] = M("MsgMyPage", slotMsg[i], slotFb[i]);
    for (int i = 0; i < 5; i++) { sprintf_s(fb, "Set %d", i + 1); n.wsetName[i] = M("MsgCommon", 0x6b + i, fb); }
    for (int i = 0; i < 5; i++) { sprintf_s(fb, "Grenades %d", i + 1); n.grenFam[i] = M("MsgCommon", 0x70 + i, fb); }
    for (int i = 0; i < 70; i++) {
        int r = i / 7, c = i % 7;
        if (r >= 5 && c >= 5) continue;
        sprintf_s(fb, "Weapon %d", i);
        n.weapon[i] = M("MsgCommon", (int)g_gt.weapName[i], fb);
        int d = r < 5 ? 0x205 + (int)g_gt.weapDesc[i] : 0x22a + (r - 5) * 5 + (int)g_gt.weapDesc[i];
        n.weaponDesc[i] = M("MsgMyPage", d, "");
    }
    for (int i = 0; i < 7; i++) { sprintf_s(fb, "Category %d", i + 1); n.reactCat[i] = M("MsgMyPage", 0xff + i, fb); }
    for (int i = 0; i < 120; i++) { sprintf_s(fb, "Emote %d", i); n.react[i] = M("MsgMyPage", 0x10b + i, fb); }
    for (int i = 0; i < 43; i++) {
        int id = g_gt.abilList[i];
        if (id < 0 || id > 0x29) continue;
        sprintf_s(fb, "Ability %d", id);
        n.abil[i] = M("MsgMyPage", 0xa1 + id, fb);
        n.abilDesc[i] = M("MsgMyPage", 0xd0 + id, "");
    }
    n.nick.assign(0x225, std::string());
    for (int c = 0; c < 5; c++) {
        n.nickCat[c] = M("MsgNickname", c, "Titles");
        for (int s = 0; s < 2; s++) n.nickSub[c][s] = M("MsgNickname", 8 + c * 5 + s, "");
        for (int s = 0; s < 2; s++)
            for (int i = 0; i < kNickCount[c][s]; i++) {
                int id = 0x30 + kNickBase[c][s] + i;
                sprintf_s(fb, "Title %d", id);
                if (id < (int)n.nick.size()) n.nick[id] = M("MsgNickname", id, fb);
            }
    }
    n.symbol = M("MsgMyPage", 0x54, "Status Symbol");
    n.on = M("MsgMyPage", 0x2d, "On");
    n.off = M("MsgMyPage", 0x2e, "Off");
    n.headStartMsg = M("MsgMyPage", 0x4a, "Only one Head Start grenade ability at a time.");
    // part styles: consecutive part ids with the same model (code bytes 3, 0, 2) are one style; byte 1 = colour
    for (int s = 0; s < 4; s++) {
        n.styles[s].clear();
        int prevKey = -1;
        for (int id = 0; id < kPartCount[s]; id++) {
            uint32_t c = g_gt.partCode[s][id];
            int key = (int)((c >> 24) << 16 | (c & 0xff) << 8 | ((c >> 16) & 0xff));
            if (key == prevKey && !n.styles[s].empty() && n.styles[s].back().count < 4) { n.styles[s].back().count++; continue; }
            prevKey = key;
            Style st;
            st.first = id;
            int msg = -1;
            if (s == 0) {
                for (int i = 0; i < 40; i++) if (kHeadIds[i] == id) msg = 0x5a + i;
                if (id >= 0x83 && id <= 0x85) msg = 0x85 + (id - 0x83);  // bonus-code heads (codes table 0x01635B20)
            } else {
                if (id >= 1 && id <= 0x75 && (id - 1) % 4 == 0) msg = kBodyNames[(id - 1) / 4];
                if (id == 0x79 || id == 0x7a) msg = 0x85 + (id - 0x79);
            }
            if (id == 0) st.name = "Basic";
            else if (msg >= 0) { sprintf_s(fb, "Part %02X", id); st.name = M("MsgMyPage", msg, fb); }
            else { sprintf_s(fb, "Special %02X", id); st.name = fb; }
            n.styles[s].push_back(st);
        }
    }
    n.ok = true;
    Log("custom: names ready (%zu/%zu/%zu/%zu part styles)", n.styles[0].size(), n.styles[1].size(), n.styles[2].size(), n.styles[3].size());
}

// ---------------------------------------------------------------- state
std::mutex g_mx;
Save g_m;                    // the screen's copy
bool g_active, g_needNames, g_commit, g_dirty;
int g_roomWant;              // 1 = switch to the customize room (game thread)
bool g_fromTitle;            // opened from our title menu (menu music, the room); from the action report / a level the level's music and scene stay
bool g_roomSession;          // we took the player into the room: bring them back to the title on close
uint32_t g_shownCode[5] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
float g_turn;                // model angle (radians), game frames
int g_roomFrames;            // game frames in the room (the model is left alone for the first seconds while it loads)
bool g_turnOn = true;
enum class SaveState { Idle, Requested, Waiting, Done, Failed };
SaveState g_save = SaveState::Idle;
float g_saveT;               // seconds since the request (UI clock)
int g_saveWaitFrames;        // game frames since the request
bool g_closeAfterSave;
std::string g_toast;
float g_toastT;

enum Tab { tParts, tWeapons, tEmotes, tAbilities, tTitle, tPresets, kTabs };
const char* kTabName[kTabs] = {"PARTS", "WEAPONS", "EMOTES", "ABILITIES", "TITLE", "PRESETS"};
int g_tab, g_row[kTabs], g_focus, g_cur;  // focus 0 = rows, 1 = choices
float g_scroll, g_barY = -1.f, g_t;

enum Kind { kChar, kPart, kSymbol, kWSet, kGren, kReact, kAbil, kNick, kNickShow, kPresetSlot, kPresetCopy, kCampaign,
            kLoadPrim, kLoadSec, kLoadGren };  // spawn loadout (ui_loadout.cpp): personal, in LPC.ini [Loadout]
const wchar_t* LoadoutKey(int kind) { return kind == kLoadPrim ? L"Primary" : kind == kLoadSec ? L"Secondary" : L"Grenade"; }
uint32_t LoadoutChoice(int kind) { return (uint32_t)strtoul(IniStr(L"Loadout", LoadoutKey(kind), "0").c_str(), nullptr, 0); }
std::string WeaponName(uint32_t id);  // below (needs g_names)
struct Row { Kind kind; int idx; std::string label; };
struct Entry { std::string text; int value = 0; bool owned = true, header = false, current = false; std::string desc; };

// helpers on the model
int CurLook(const Save& s) { return (int)s.character + 5 * s.preset[s.character]; }
bool BitMsb(const uint32_t* w, int i) { return (w[i >> 5] & (0x80000000u >> (i & 31))) != 0; }
bool PartOwned(const Save& s, int slot, int id) { return id == 0 || BitMsb(s.partOwned[slot], id); }
bool WeapOwned(const Save& s, int set, int c) { int b = set * 8 + c; return c == 0 || (s.weapOwned[b >> 3] & (1 << (b & 7))); }
bool GrenOwned(const Save& s, int f, int c) { return c == 0 || (s.grenOwned[f] & (1 << c)); }
bool ReactOwned(const Save& s, int id) { return BitMsb(s.reactOwned, id); }
bool AbilOwned(const Save& s, int id) { return id >= 0 && BitMsb(s.abilOwned, id); }
int NickState(const Save& s, int id) { int k = id - 0x30; return k < 0 || k >= 512 ? 0 : (s.nickOwned[k >> 4] >> ((k & 15) * 2)) & 3; }
int AbilListIndex(int id) { for (int i = 0; i < 43; i++) { if (g_gt.abilList[i] == id) return i; if (g_gt.abilList[i] < 0) break; } return -1; }
int AbilCost(int id) { int li = AbilListIndex(id); return li < 0 ? 1 : g_gt.abilCost[li]; }
// the arsenal host rule (Full / LP1 only / LP2 only) filters this later (Relay's lobby rules); every LP2 weapon is allowed now
bool ArsenalAllows(int /*weaponMsgId*/) { return true; }

int StyleOf(int slot, int id, int* colour) {
    auto& v = g_names.styles[slot];
    for (int i = 0; i < (int)v.size(); i++)
        if (id >= v[i].first && id < v[i].first + v[i].count) { if (colour) *colour = id - v[i].first; return i; }
    if (colour) *colour = 0;
    return 0;
}
std::string PartName(int slot, int id) {
    int col = 0, st = StyleOf(slot, id, &col);
    if (g_names.styles[slot].empty()) return "?";
    const Style& s = g_names.styles[slot][st];
    if (s.count <= 1) return s.name;
    char b[16];
    sprintf_s(b, "  (colour %d)", col + 1);
    return s.name + b;
}
std::string NickName(uint32_t nick) {
    int id = (int)(nick & 0x7fff);
    if (id < (int)g_names.nick.size() && !g_names.nick[id].empty()) return g_names.nick[id];
    return "-";
}

std::string WeaponName(uint32_t id) {
    int m = (id >> 16) & 0xFF, v = (int)(id & 0xFF);
    if (Lp1BanderoIsId(id)) return std::string(kBanderoName) + " (LP1)";   // Bandero 2026-12-10
    if (m >= 0x30 && m <= 0x34 && v < 7) return g_names.weapon[(m - 0x30) * 7 + v];
    if (m >= 0x15 && m <= 0x19 && v < 5) return g_names.weapon[35 + (m - 0x15) * 7 + v];
    if (m == 0x08) return "Hand Grenade (LP1)";
    char b[24];
    sprintf_s(b, "uWp%02X / %d", m, v);
    return b;
}

std::vector<Row> RowsFor(int tab) {
    std::vector<Row> r;
    Names& n = g_names;
    switch (tab) {
        case tParts:
            r.push_back({kChar, 0, "Soldier"});
            for (int s = 0; s < 4; s++) r.push_back({kPart, s, n.slot[s]});
            if (g_m.symUnlocked) r.push_back({kSymbol, 0, n.symbol});
            break;
        case tWeapons:
            r.push_back({kLoadPrim, 0, "Primary"});    // what you spawn with (ui_loadout.cpp)
            r.push_back({kLoadSec, 0, "Secondary"});
            r.push_back({kLoadGren, 0, "Grenades"});
            for (int i = 0; i < 5; i++) r.push_back({kWSet, i, n.wsetName[i]});
            for (int i = 0; i < 5; i++) r.push_back({kGren, i, n.grenFam[i] + " grenade"});
            break;
        case tEmotes:
            for (int i = 0; i < 8; i++) { char b[24]; sprintf_s(b, "Emote %d", i + 1); r.push_back({kReact, i, b}); }
            break;
        case tAbilities:
            r.push_back({kAbil, 0, "Ability 1"});
            r.push_back({kAbil, 1, "Ability 2"});
            break;
        case tTitle:
            r.push_back({kNick, 0, "Title"});
            r.push_back({kNickShow, 0, "Show title"});
            break;
        case tPresets:
            r.push_back({kChar, 0, "Soldier"});
            r.push_back({kPresetSlot, 0, "Look"});
            r.push_back({kPresetCopy, 0, "Copy to the other look"});
            break;
    }
    return r;
}

std::string RowValue(const Row& row) {
    const Save& s = g_m;
    char b[64];
    switch (row.kind) {
        case kChar: return g_names.chars[s.character];
        case kPart: return PartName(row.idx, s.rec[CurLook(s)][row.idx]);
        case kSymbol: return s.symShow ? g_names.on : g_names.off;
        case kLoadPrim: case kLoadSec: case kLoadGren: {
            if (LoadoutRule() == 0) return "The map's (host rule Off)";
            uint32_t id = LoadoutChoice(row.kind);
            return id ? WeaponName(id) : std::string("The map's");
        }
        case kWSet: return s.wset[row.idx] < 7 ? g_names.weapon[row.idx * 7 + s.wset[row.idx]] : "?";
        case kGren: return s.gren[row.idx] < 5 ? g_names.weapon[35 + row.idx * 7 + s.gren[row.idx]] : "?";
        case kReact: return s.react[row.idx] < 120 ? g_names.react[s.react[row.idx]] : "-";
        case kAbil: {
            if (row.idx == 1 && s.abil[0] >= 0 && AbilCost(s.abil[0]) == 2) return "(used by ability 1)";
            int li = AbilListIndex(s.abil[row.idx]);
            return li < 0 ? std::string("None") : g_names.abil[li];
        }
        case kNick: return NickName(s.nick);
        case kNickShow: return (s.nick & 0x8000) ? g_names.on : g_names.off;
        case kPresetSlot: sprintf_s(b, "%d of 2", s.preset[s.character] + 1); return b;
        case kPresetCopy: sprintf_s(b, "Look %d -> look %d", s.preset[s.character] + 1, 2 - s.preset[s.character]); return b;
        case kCampaign: return (s.flags & 8) ? g_names.on : g_names.off;
    }
    return "";
}

const char* LockHint(Kind k) {
    switch (k) {
        case kPart: return "Locked. Win it on LP2's slot machine (credits come from playing) or as a rank reward.";
        case kWSet: case kGren: return "Locked. Not found yet: LP2 unlocks it through its slot machine and play.";
        case kLoadPrim: case kLoadSec: case kLoadGren: return "Not found yet: pick it up once, in either campaign, and it joins your loadout (host rule LOADOUTS = Found).";
        case kReact: return "Locked. A prize from LP2's slot machine.";
        case kAbil: return "Locked. Comes with career levels or from LP2's slot machine.";
        case kNick: return "Locked. Earned by playing: LP2 tracks the record behind each title.";
        default: return "Locked.";
    }
}

// choices for a row; *cur = the entry holding the current value
void BuildEntries(const Row& row, std::vector<Entry>* out, int* cur) {
    out->clear();
    *cur = 0;
    const Save& s = g_m;
    Names& n = g_names;
    auto add = [&](const std::string& t, int v, bool owned, bool current, const std::string& d) {
        Entry e; e.text = t; e.value = v; e.owned = owned; e.current = current; e.desc = d;
        if (current) *cur = (int)out->size();
        out->push_back(e);
    };
    auto header = [&](const std::string& t) { Entry e; e.text = t; e.header = true; e.owned = false; out->push_back(e); };
    switch (row.kind) {
        case kChar:
            for (int i = 0; i < 5; i++) {
                const uint8_t* r = s.rec[i + 5 * s.preset[i]];
                std::string d = n.slot[0] + ": " + PartName(0, r[0]) + "   " + n.slot[1] + ": " + PartName(1, r[1]);
                add(n.chars[i], i, true, (int)s.character == i, d);
            }
            break;
        case kPart: {
            int slot = row.idx, id = s.rec[CurLook(s)][slot], col = 0, st = StyleOf(slot, id, &col);
            for (int i = 0; i < (int)n.styles[slot].size(); i++) {
                const Style& y = n.styles[slot][i];
                bool owned = false;
                for (int c = 0; c < y.count; c++) owned |= PartOwned(s, slot, y.first + c);
                char d[96];
                sprintf_s(d, y.count > 1 ? "%d colours. Left / right: colour." : "One colour.", y.count);
                add(y.name, i, owned, i == st, d);
            }
            break;
        }
        case kSymbol: case kNickShow: case kCampaign:
            add(n.off, 0, true, RowValue(row) == n.off, "");
            add(n.on, 1, true, RowValue(row) == n.on,
                row.kind == kCampaign ? "On: the campaign dresses you as this soldier instead of the chapter's story character." : "");
            break;
        case kLoadPrim: case kLoadSec: case kLoadGren: {
            // every weapon you can find; Found rule: only the found ones are selectable; "*" = found, not looked at yet
            bool gr = row.kind == kLoadGren;
            int rule = LoadoutRule();
            uint32_t cur = LoadoutChoice(row.kind);
            add("The map's", 0, true, cur == 0, "Keep what the level gives you in this slot.");
            std::vector<uint32_t> ids;
            for (int k = 0; k < 5; k++)
                for (int v = 0; v < (gr ? 5 : 7); v++) ids.push_back(0x04000000u | (uint32_t)((gr ? 0x15 : 0x30) + k) << 16 | (uint32_t)v);
            if (gr) ids.push_back(0x04080000u);  // LP1's hand grenade
            else ids.push_back(kBanderoId);     // Bandero 2026-12-10: Bandero's pistol (LP1), "Other weapons"
            for (uint32_t f : LoadoutFoundList())  // found weapons outside the list (shown, not givable yet)
                if (LoadoutIsGrenade(f) == gr && std::find(ids.begin(), ids.end(), f) == ids.end()) ids.push_back(f);
            int group = -1;
            for (uint32_t id : ids) {
                int m = (id >> 16) & 0xFF, g2 = gr ? (m >= 0x15 && m <= 0x19 ? m - 0x15 : 5) : (m >= 0x30 && m <= 0x34 ? m - 0x30 : 5);
                if (g2 != group) {
                    group = g2;
                    Entry h; h.header = true; h.owned = false;
                    h.text = g2 < 5 ? (gr ? n.grenFam[g2] + " grenades" : n.wsetName[g2]) : std::string(gr ? "Other grenades" : "Other weapons");
                    out->push_back(h);
                }
                int st = LoadoutFound(id);
                bool ok = LoadoutGivable(id) && (rule == 2 || st != 0) && (!Lp1BanderoIsId(id) || Lp1BanderoAllowed());
                std::string t = (st == 1 ? "* " : "") + WeaponName(id);
                int i = (m >= 0x30 && m <= 0x34) ? (m - 0x30) * 7 + (int)(id & 0xFF) : (m >= 0x15 && m <= 0x19) ? 35 + (m - 0x15) * 7 + (int)(id & 0xFF) : -1;
                std::string d = i >= 0 && i < 70 ? n.weaponDesc[i] : std::string();
                if (!LoadoutGivable(id)) d = "Found, but this weapon can't be given at spawn yet.";
                if (Lp1BanderoIsId(id)) d = Lp1BanderoAllowed() ? "Bandero's suppressed long-slide pistol from Lost Planet 1. Hits harder than the handgun, fires slower, 12-round magazine. Find it in Construct's library, or pick it with LOADOUTS = All."
                                                                 : "An LP1 weapon: the host's ARSENAL rule is LP2 only.";
                add(t, (int)id, ok, cur == id, d);
            }
            break;
        }
        case kWSet:
            for (int c = 0; c < 7; c++) {
                int i = row.idx * 7 + c;
                add(n.weapon[i], c, WeapOwned(s, row.idx, c) && ArsenalAllows((int)g_gt.weapName[i]), s.wset[row.idx] == c, n.weaponDesc[i]);
            }
            break;
        case kGren:
            for (int c = 0; c < 5; c++) {
                int i = 35 + row.idx * 7 + c;
                add(n.weapon[i], c, GrenOwned(s, row.idx, c) && ArsenalAllows((int)g_gt.weapName[i]), s.gren[row.idx] == c, n.weaponDesc[i]);
            }
            break;
        case kReact: {
            int id = 0;
            for (int c = 0; c < 7; c++) {
                header(n.reactCat[c]);
                for (unsigned k = 0; k < g_gt.reactCat[c] && id < 120; k++, id++)
                    add(n.react[id], id, ReactOwned(s, id), s.react[row.idx] == id, "");
            }
            break;
        }
        case kAbil: {
            add("None", -1, true, s.abil[row.idx] < 0, "Leave this slot empty.");
            for (int li = 0; li < 43; li++) {
                int id = g_gt.abilList[li];
                if (id < 0) break;
                std::string t = n.abil[li] + (g_gt.abilCost[li] == 2 ? "   [2 slots]" : "");
                add(t, id, AbilOwned(s, id), s.abil[row.idx] == id, n.abilDesc[li]);
            }
            break;
        }
        case kNick:
            for (int c = 0; c < 5; c++)
                for (int sb = 0; sb < 2; sb++) {
                    header(n.nickCat[c] + (n.nickSub[c][sb].empty() ? "" : "  -  " + n.nickSub[c][sb]));
                    for (int i = 0; i < kNickCount[c][sb]; i++) {
                        int id = 0x30 + kNickBase[c][sb] + i;
                        add(id < (int)n.nick.size() ? n.nick[id] : "?", id, NickState(s, id) != 0, (int)(s.nick & 0x7fff) == id, "");
                    }
                }
            break;
        case kPresetSlot:
            for (int p = 0; p < 2; p++) {
                const uint8_t* r = s.rec[s.character + 5 * p];
                std::string d;
                for (int k = 0; k < 4; k++) d += n.slot[k] + ": " + PartName(k, r[k]) + (k < 3 ? "   " : "");
                char t[32]; sprintf_s(t, "Look %d", p + 1);
                add(t, p, true, s.preset[s.character] == p, d);
            }
            break;
        case kPresetCopy:
            add("Copy now", 1, true, false, "Copies the look you wear onto this soldier's other look slot.");
            break;
    }
}

void Toast(const std::string& t) { g_toast = t; g_toastT = 4.f; }

// apply a choice to the model (UI or door), then commit it on the game thread
bool Pick(const Row& row, const Entry& e, int colourStep = 0) {
    if (e.header) return false;
    if (!e.owned) { Toast(LockHint(row.kind)); return false; }
    Save& s = g_m;
    switch (row.kind) {
        case kChar: s.character = (uint32_t)e.value; break;
        case kPart: {
            int slot = row.idx, look = CurLook(s);
            const Style& y = g_names.styles[slot][e.value];
            int col = 0;
            StyleOf(slot, s.rec[look][slot], &col);
            if (colourStep) col += colourStep;
            for (int k = 0; k < y.count; k++) {  // keep the colour when it's owned in the new style, else the next owned one
                int c = ((col % y.count) + y.count) % y.count;
                if (PartOwned(s, slot, y.first + c)) { s.rec[look][slot] = (uint8_t)(y.first + c); break; }
                col += colourStep < 0 ? -1 : 1;
            }
            break;
        }
        case kSymbol: s.symShow = (uint8_t)e.value; if (e.value) s.rec[CurLook(s)][4] = 1; break;
        case kLoadPrim: case kLoadSec: case kLoadGren: {  // personal (LPC.ini), not LP2's save
            char b[16];
            sprintf_s(b, "0x%08X", (uint32_t)e.value);
            if (e.value) LoadoutMarkSeen((uint32_t)e.value);
            IniWrite(L"Loadout", LoadoutKey(row.kind), b);
            Toast("Your next spawn uses this loadout.");
            return true;
        }
        case kWSet: s.wset[row.idx] = (uint8_t)e.value; break;
        case kGren: s.gren[row.idx] = (uint8_t)e.value; break;
        case kReact: s.react[row.idx] = (uint8_t)e.value; break;
        case kAbil: {
            int slot = row.idx, other = slot ^ 1, id = e.value;
            if (id >= 0 && AbilCost(id) == 2) { s.abil[0] = (int8_t)id; s.abil[1] = -1; break; }
            if (slot == 1 && s.abil[0] >= 0 && AbilCost(s.abil[0]) == 2) s.abil[0] = -1;
            if (id >= 0 && s.abil[other] == id) s.abil[other] = -1;
            if (id >= 0x0d && id <= 0x11 && s.abil[other] >= 0x0d && s.abil[other] <= 0x11) {
                s.abil[other] = -1;
                Toast(g_names.headStartMsg);
            }
            s.abil[slot] = (int8_t)id;
            break;
        }
        case kNick: s.nick = (s.nick & 0x8000) | ((uint32_t)e.value & 0x7fff); break;
        case kNickShow: s.nick = e.value ? (s.nick | 0x8000) : (s.nick & ~0x8000u); break;
        case kCampaign: s.flags = e.value ? (s.flags | 8) : (s.flags & ~8); break;
        case kPresetSlot: s.preset[s.character] = (uint8_t)e.value; break;
        case kPresetCopy: {
            int c = (int)s.character, p = s.preset[c];
            memcpy(s.rec[c + 5 * (p ^ 1)], s.rec[c + 5 * p], 5);
            Toast("Look copied.");
            break;
        }
    }
    g_dirty = true;
    g_commit = true;
    return true;
}

// ---------------------------------------------------------------- drawing
struct Lay { float W, H, band, lx, lw, rx, rw, top, rowH; } Y;
void Layout(float W, float H) {
    Y.W = W; Y.H = H;
    float center = H * 16.f / 9.f;
    Y.band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    Y.lx = H * 0.09f;
    Y.lw = H * 0.62f;
    Y.rw = H * 0.62f;
    if (Y.band > 0.f) {
        Y.lw = fminf(Y.lw, fmaxf(Y.band - Y.lx - H * 0.03f, H * 0.5f));
        Y.rw = fminf(Y.rw, fmaxf(Y.band - H * 0.10f, H * 0.5f));
    }
    if (g_roomSession && Y.band <= 0.f) Y.rw = H * 0.46f;  // room at 16:9: keep the soldier in the middle visible
    Y.rx = W - Y.rw - H * 0.07f;
    Y.top = H * 0.185f;  // under the LOST PLANET COMBINED logo
    Y.rowH = H * 0.056f;
}
std::string Fit(Font f, std::string s, float maxW) {
    if (maxW <= 0.f || TextWidth(f, s.c_str()) <= maxW) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > maxW) s.pop_back();
    return s + "...";
}
float Wrapped(ImDrawList* dl, Font f, ImVec2 p, ImU32 c, const char* s, float w) {
    dl->AddText(GetFont(f), FontSize(f), p, c, s, nullptr, w);
    return GetFont(f)->CalcTextSizeA(FontSize(f), FLT_MAX, w, s).y;
}
bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}

void KeyHint(ImDrawList* dl, float* x, float y, const char* key, const char* label, float a) {
    float pad = Y.H * 0.006f, fs = FontSize(Font::Small);
    float kw = TextWidth(Font::Small, key) + pad * 2.f;
    dl->AddRect(ImVec2(*x, y - pad * 0.5f), ImVec2(*x + kw, y + fs + pad * 0.5f), Alpha(col::IceDim, a * 0.8f), Y.H * 0.003f);
    Text(dl, Font::Small, ImVec2(*x + pad, y), Alpha(col::Ice, a), key);
    float lw = Text(dl, Font::Small, ImVec2(*x + kw + pad * 1.5f, y), Alpha(col::IceDim, a), label);
    *x += kw + pad * 1.5f + lw + Y.H * 0.03f;
}

std::vector<Entry> g_entries;
int g_entriesKey = -1;

void SavingPanel(ImDrawList* dl, float a) {
    float x = Y.lx, y = Y.H * 0.40f, w = Y.lw, h = Y.H * 0.14f;
    Panel(dl, ImVec2(x - Y.H * 0.02f, y), ImVec2(x + w, y + h), a);
    Text(dl, Font::Item, ImVec2(x, y + Y.H * 0.025f), Alpha(col::Ice, a), "SAVING", FontSize(Font::Item) * 0.08f);
    Text(dl, Font::Body, ImVec2(x, y + Y.H * 0.085f), Alpha(col::IceDim, a), Fit(Font::Body, "LP2 writes your loadout to its save...", w - Y.H * 0.03f).c_str());
    float p = fmodf(g_t * 0.6f, 1.f), by = y + h - Y.H * 0.02f, bw = w - Y.H * 0.03f;
    dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw, by + Y.H * 0.004f), Alpha(col::SteelEdge, a));
    dl->AddRectFilled(ImVec2(x + bw * fmaxf(0.f, p - 0.25f), by - Y.H * 0.001f), ImVec2(x + bw * p, by + Y.H * 0.005f), Alpha(col::Orange, a));
}

void Leave() {
    if (g_dirty) {
        g_commit = true;
        g_save = SaveState::Requested;
        g_saveT = 0.f;
        g_closeAfterSave = true;
        Log("custom: leaving with changes: commit + LP2 save requested");
    } else {
        g_active = false;
        Log("custom: closed (no changes)");
    }
    InputReset();
}

}  // namespace
}  // namespace ui

using namespace ui;

void CustomOpen() {
    std::lock_guard<std::mutex> lk(g_mx);
    Save s;
    if (!LoadSave(&s)) { Log("custom: sGameManager not readable, screen not opened"); Toast("Your save isn't loaded yet."); return; }
    g_m = s;
    g_active = true;
    g_dirty = false;
    g_focus = 0;
    g_cur = 0;
    g_scroll = 0.f;
    g_barY = -1.f;
    g_entriesKey = -1;
    g_save = SaveState::Idle;
    g_closeAfterSave = false;
    if (!g_names.ok) g_needNames = true;
    // live soldier: LP2's customize room under our panels ([UI] CustomRoom, default on)
    g_fromTitle = InTitle();
    g_roomWant = (g_fromTitle && IniInt(L"UI", L"CustomRoom", 1)) ? 1 : 0;
    for (auto& c : g_shownCode) c = 0xFFFFFFFF;
    Log("custom: opened (soldier %u, look %u, credits %u)", s.character, s.preset[s.character], s.credits);
    InputReset();
}

bool CustomActive() { return g_active; }

void ui::CustomEmoteNames(std::string out[8]) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_names.ok) { g_needNames = true; for (int i = 0; i < 8; i++) out[i].clear(); return; }
    uint8_t r[8] = {};
    BYTE* g = GM();
    if (!g || !RawRead(g + oReact, r, 8)) return;
    for (int i = 0; i < 8; i++) out[i] = r[i] < 120 ? g_names.react[r[i]] : std::string("-");
}
bool CustomMenuUp() { return (g_active && g_fromTitle) || g_roomSession || g_roomWant; }
bool CustomInRoom() { return g_active && !strcmp(CurrentScene(), "aCustomize"); }

void CustomRoomFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    unsigned nav = in.nav | (in.rclick ? NavBack : 0);
    {  // the same frame as our title menu (ui_menu.cpp LeftShade / Logo / version), so the room reads as our menu
        float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
        float sw = band > 0.f ? band : W * 0.45f;
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(sw, H), WithA(col::Shade, 175), WithA(col::Shade, 0),
                                    WithA(col::Shade, 0), WithA(col::Shade, 175));
        dl->AddRectFilledMultiColor(ImVec2(W - sw, 0), ImVec2(W, H), WithA(col::Shade, 0), WithA(col::Shade, 175),
                                    WithA(col::Shade, 175), WithA(col::Shade, 0));
        float lx = H * 0.09f, y = H * 0.075f, tr = FontSize(Font::Title) * 0.06f;
        Text(dl, Font::Title, ImVec2(lx, y), col::Ice, "LOST PLANET", tr);
        Text(dl, Font::Title, ImVec2(lx + TextWidth(Font::Title, "LOST PLANET ", tr), y), col::OrangeText, "COMBINED", tr);
        AccentLine(dl, ImVec2(lx, y + FontSize(Font::Title) * 1.32f), H * 0.22f, 1.f);
        const char* ver = "Lost Planet Combined " LPC_VERSION;
        Text(dl, Font::Small, ImVec2(W - H * 0.07f - TextWidth(Font::Small, ver), H * 0.93f), Alpha(col::Muted, 0.8f), ver);
    }
    CustomFrame(dl, W, H, dt, in, nav);
    if (in.showCursor) {  // our cursor (the system one is hidden while we capture)
        float s = H * 0.022f, x = in.mouseX, y = in.mouseY;
        ImVec2 p[3] = {ImVec2(x, y), ImVec2(x, y + s), ImVec2(x + s * 0.68f, y + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
        dl->AddTriangle(p[0], p[1], p[2], WithA(col::Outline, 230), H * 0.0015f);
    }
}

void CustomGameThread() {
    EmoteGameThread();  // the emote wheel's request (ui_emote.cpp)
    LoadoutGameThread();  // spawn / respawn with your loadout (ui_loadout.cpp)
    if (!g_active && g_save == SaveState::Idle && !g_commit && !g_roomSession && !g_roomWant && !g_needNames) return;
    // the room: in on open, back to the title (our main menu) on close
    if (g_roomWant == 1) {
        g_roomWant = 0;
        if (g_active && InTitle() && RawChangeScene(kCustomizeDti)) { g_roomSession = true; g_roomFrames = 0; Log("custom: entering LP2's customize room (aCustomize) for the live soldier"); }
    }
    if (g_roomSession && !g_active && g_save != SaveState::Requested && g_save != SaveState::Waiting && !g_commit) {
        g_roomSession = false;
        if (!InTitle()) { RawChangeScene(kTitleDti); Log("custom: back to the title"); }
    }
    if (g_needNames && !g_names.ok) { BuildNames(); if (g_names.ok) g_needNames = false; }
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_commit) {
        g_commit = false;
        if (!CommitSave(g_m)) Log("custom: commit FAILED (sGameManager not writable)");
    }
    if (g_active && g_roomSession && g_names.ok && !strcmp(CurrentScene(), "aCustomize")) {  // dress + turn the room's soldier
        BYTE* hm = ++g_roomFrames > 240 ? RawRoomModel() : nullptr;
        if (g_roomFrames == 241 && hm) { RawRead(hm + 0x2084, g_shownCode, 20); Log("custom: room model ready, parts %08X %08X %08X %08X", g_shownCode[0], g_shownCode[1], g_shownCode[2], g_shownCode[3]); }
        if (hm) {
            const uint8_t* r = g_m.rec[CurLook(g_m)];
            for (int s = 0; s < 4; s++) {
                uint32_t code = (r[s] < kPartCount[s] ? g_gt.partCode[s][r[s]] : 0) | 0x20;
                if (code != g_shownCode[s] && RawSetPart(hm, s, code)) { g_shownCode[s] = code; Log("custom: room model slot %d -> %08X", s, code); }
            }
            uint32_t sym = (g_m.symUnlocked && g_m.symShow) ? 1 : 0;
            if (sym != g_shownCode[4] && RawSetPart(hm, 4, sym)) g_shownCode[4] = sym;
            if (g_turnOn) { g_turn += 0.006f; RawTurn(hm, g_turn); }
        }
    }
    if (g_save == SaveState::Requested) {
        int before = RawStorageBusy();
        if (before > 0) return;  // LP2 is saving or loading something else: wait
        if (RawSaveRequest()) {
            g_save = SaveState::Waiting;
            g_saveWaitFrames = 0;
            Log("custom: LP2 save requested (sPlanetStorage 0x008646C0(3, 0)); storage busy now %d", RawStorageBusy());
        } else {
            g_save = SaveState::Failed;
            Log("custom: save request failed (sPlanetStorage missing)");
        }
    } else if (g_save == SaveState::Waiting) {
        int busy = RawStorageBusy();
        g_saveWaitFrames++;
        if ((busy == 0 && g_saveWaitFrames > 20) || g_saveWaitFrames > 60 * 30) {
            g_save = busy == 0 ? SaveState::Done : SaveState::Failed;
            g_dirty = g_save != SaveState::Done;
            Log("custom: LP2 save %s after %d frames", busy == 0 ? "finished" : "timed out", g_saveWaitFrames);
            if (g_closeAfterSave) { g_active = false; g_closeAfterSave = false; }
        }
    }
}

void CustomFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in, unsigned nav) {
    std::lock_guard<std::mutex> lk(g_mx);
    Layout(W, H);
    g_t += dt;
    float a = 1.f;
    if (!g_roomSession) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, 110));  // calmer title video behind both panels
    SkinUnderlay(dl);  // MenuTheme2
    Panel(dl, ImVec2(Y.lx - H * 0.02f, Y.top - H * 0.02f), ImVec2(Y.lx + Y.lw, Y.top + H * 0.148f), a);  // header + tabs
    // header
    float tr = FontSize(Font::Item) * 0.08f;
    std::string head = Fit(Font::Item, "LOADOUT & CUSTOMIZATION", Y.lw);
    Text(dl, Font::Item, ImVec2(Y.lx, Y.top), Alpha(col::Ice, a), head.c_str(), TextWidth(Font::Item, head.c_str(), tr) <= Y.lw ? tr : 0.f);
    AccentLine(dl, ImVec2(Y.lx, Y.top + FontSize(Font::Item) * 1.35f), Y.H * 0.22f, a);
    if (!g_names.ok) {
        Text(dl, Font::Body, ImVec2(Y.lx, Y.H * 0.2f), Alpha(col::IceDim, a), "Reading LP2's item names...");
        if (nav & NavBack) { g_active = false; InputReset(); }
        return;
    }
    if (g_save == SaveState::Requested || g_save == SaveState::Waiting) {
        SavingPanel(dl, a);
        return;
    }
    if (g_save == SaveState::Failed) { Toast("LP2 didn't confirm the save. Your choices are set for this session."); g_save = SaveState::Idle; g_active = false; return; }
    if (g_save == SaveState::Done) { g_save = SaveState::Idle; }
    char cred[64];
    sprintf_s(cred, "Credits  %u", g_m.credits);
    Text(dl, Font::Small, ImVec2(Y.lx, Y.top + FontSize(Font::Item) * 1.6f), Alpha(col::Muted, a), cred);

    // tabs
    if (nav & NavPrev) { g_tab = (g_tab + kTabs - 1) % kTabs; g_focus = 0; g_barY = -1.f; g_entriesKey = -1; }
    if (nav & NavNext) { g_tab = (g_tab + 1) % kTabs; g_focus = 0; g_barY = -1.f; g_entriesKey = -1; }
    float tx = Y.lx, ty = Y.top + H * 0.105f, gap = H * 0.022f;
    for (int i = 0; i < kTabs; i++) {
        float w = TextWidth(Font::Body, kTabName[i], FontSize(Font::Body) * 0.06f);
        if (tx + w > Y.lx + Y.lw) { tx = Y.lx; ty += FontSize(Font::Body) * 1.5f; }
        ImVec2 p0(tx - H * 0.006f, ty - H * 0.006f), p1(tx + w + H * 0.006f, ty + FontSize(Font::Body) * 1.25f);
        bool hov = Inside(in, p0, p1);
        bool sel = i == g_tab;
        Text(dl, Font::Body, ImVec2(tx, ty), Alpha(sel ? col::SelText : hov ? col::Ice : col::IceDim, a), kTabName[i], FontSize(Font::Body) * 0.06f);
        if (sel) dl->AddRectFilled(ImVec2(tx, p1.y), ImVec2(tx + w, p1.y + H * 0.003f), Alpha(col::Orange, a));
        if (hov && in.click && !sel) { g_tab = i; g_focus = 0; g_barY = -1.f; g_entriesKey = -1; }
        tx += w + gap;
    }

    // rows
    std::vector<Row> rows = RowsFor(g_tab);
    int& rsel = g_row[g_tab];
    if (rsel >= (int)rows.size()) rsel = 0;
    float ry0 = ty + H * 0.075f;
    int key = g_tab * 64 + rsel;
    if (key != g_entriesKey) {
        BuildEntries(rows[rsel], &g_entries, &g_cur);
        g_entriesKey = key;
        g_scroll = -1.f;
    }
    const Row row = rows[rsel];  // a copy: rows is rebuilt below
    bool toggle = row.kind == kSymbol || row.kind == kNickShow || row.kind == kCampaign || row.kind == kPresetCopy;

    // keyboard / controller
    if (g_focus == 0) {
        if (nav & NavUp) { rsel = (rsel + (int)rows.size() - 1) % (int)rows.size(); }
        if (nav & NavDown) { rsel = (rsel + 1) % (int)rows.size(); }
        if (nav & (NavLeft | NavRight)) {  // quick cycle to the previous / next unlocked choice
            int d = (nav & NavRight) ? 1 : -1, n = (int)g_entries.size();
            for (int k = 1; k < n; k++) {
                int i = ((g_cur + d * k) % n + n) % n;
                if (g_entries[i].owned && !g_entries[i].header) {
                    if (row.kind != kPresetCopy && Pick(row, g_entries[i])) { g_entriesKey = -1; }
                    break;
                }
            }
        }
        if (nav & NavAccept) {
            if (toggle) {
                int i = row.kind == kPresetCopy ? 0 : (g_cur + 1) % (int)g_entries.size();
                Pick(row, g_entries[i]);
                g_entriesKey = -1;
            } else { g_focus = 1; }
        }
        if (nav & NavBack) { Leave(); return; }
    } else {
        int n = (int)g_entries.size();
        auto step = [&](int d) {
            for (int k = 1; k <= n; k++) { int i = ((g_cur + d * k) % n + n) % n; if (!g_entries[i].header) { g_cur = i; break; } }
        };
        if (nav & NavUp) step(-1);
        if (nav & NavDown) step(1);
        if (row.kind == kPart && (nav & (NavLeft | NavRight))) {
            Entry e = g_entries[g_cur];
            if (e.current || e.owned) { Pick(row, e, (nav & NavRight) ? 1 : -1); int c = g_cur; BuildEntries(row, &g_entries, &g_cur); g_cur = c; }
        }
        if (nav & NavAccept) {
            Entry e = g_entries[g_cur];
            if (Pick(row, e)) { int c = g_cur; BuildEntries(row, &g_entries, &g_cur); g_cur = c; g_focus = 0; }
        }
        if (nav & NavBack) { g_focus = 0; BuildEntries(row, &g_entries, &g_cur); }
    }
    rows = RowsFor(g_tab);  // (a pick can add / remove the status symbol row)
    if (rsel >= (int)rows.size()) rsel = (int)rows.size() - 1;

    // left panel (rows shrink to fit: WEAPONS has 10)
    Y.rowH = fminf(H * 0.056f, (H * 0.80f - ry0) / (float)rows.size());
    float rowsH = rows.size() * Y.rowH;
    Panel(dl, ImVec2(Y.lx - H * 0.02f, ry0 - H * 0.02f), ImVec2(Y.lx + Y.lw, ry0 + rowsH + H * 0.015f), a);
    float by = ry0 + rsel * Y.rowH;
    if (g_barY < 0.f) g_barY = by;
    g_barY = Approach(g_barY, by, TN(NumBarSpeed), dt);
    SkinRowSel(dl, ImVec2(Y.lx - H * 0.012f, g_barY), ImVec2(Y.lx + Y.lw - H * 0.008f, g_barY + Y.rowH - H * 0.006f),
               Y.lx - H * 0.02f, Y.lx - H * 0.014f, WithA(col::Orange, g_focus == 0 ? 60 : 30), a, g_focus == 0);
    float labelW = 0.f;
    for (auto& r : rows) labelW = fmaxf(labelW, TextWidth(Font::Body, r.label.c_str()));
    labelW = fminf(fmaxf(labelW + H * 0.03f, Y.lw * 0.30f), Y.lw * 0.58f);
    for (int i = 0; i < (int)rows.size(); i++) {
        float y = ry0 + i * Y.rowH;
        float ty2 = y + (Y.rowH - H * 0.006f - FontSize(Font::Body)) * 0.5f;
        ImVec2 p0(Y.lx - H * 0.012f, y), p1(Y.lx + Y.lw, y + Y.rowH);
        bool hov = Inside(in, p0, p1);
        // Menus 2026-11-28 (Chris: "press to be in the menu, so if I hover over something else it doesn't switch my menus
        // on me"): hovering a row only glows; a click (or the keys) opens its choices on the right
        if (hov && i != rsel) SkinRowHover(dl, p0, ImVec2(p1.x - H * 0.008f, p1.y - H * 0.006f), a);
        if (hov && in.click) {
            Kind k = rows[i].kind;
            if (k == kSymbol || k == kNickShow || k == kCampaign || k == kPresetCopy) {  // toggles act on the click
                std::vector<Entry> es;
                int c = 0;
                BuildEntries(rows[i], &es, &c);
                if (!es.empty()) Pick(rows[i], es[k == kPresetCopy ? 0 : (c + 1) % (int)es.size()]);
                g_entriesKey = -1;
            } else g_focus = 1;
            rsel = i;
        }
        Text(dl, Font::Body, ImVec2(Y.lx, ty2), Alpha(col::IceDim, a), Fit(Font::Body, rows[i].label, labelW - H * 0.01f).c_str());
        std::string v = Fit(Font::Body, RowValue(rows[i]), Y.lw - labelW - H * 0.02f);
        Text(dl, Font::Body, ImVec2(Y.lx + labelW, ty2), Alpha(i == rsel ? col::SelText : col::Ice, a), v.c_str());
    }
    // row help under the panel
    float hy = ry0 + rowsH + H * 0.04f;
    std::string help;
    switch (row.kind) {
        case kChar: help = "Five soldiers, each with its own saved looks. The one you pick here is the one you play, online and in the campaign when the host's CHARACTERS rule is Own soldiers."; break;
        case kPart: help = "Pick a style on the right; left / right there changes its colour."; break;
        case kLoadPrim: case kLoadSec: case kLoadGren: help = "What you start with at every spawn and respawn. Weapons join the list when you find them; the host's LOADOUTS rule: Found / All / Off. * = new."; break;
        case kWSet: help = "The weapon this set gives you. The arsenal rule of the lobby (Full / LP1 / LP2) will filter this list later."; break;
        case kGren: help = "The grenade this family gives you."; break;
        case kReact: help = "Your 8 emotes. They will also fill the emote wheel."; break;
        case kAbil: help = "Two perk slots. Some abilities take both. Whether abilities apply is a lobby rule."; break;
        case kNick: help = "The title shown on your name plate."; break;
        case kCampaign: help = "Off: each chapter dresses you as its story character, like LP2. On: you wear your own soldier."; break;
        case kPresetSlot: help = "Each soldier keeps two looks; this picks the one you wear."; break;
        default: break;
    }
    if (!help.empty() && hy < H * 0.84f) Wrapped(dl, Font::Small, ImVec2(Y.lx, hy), Alpha(col::Muted, a), help.c_str(), Y.lw - H * 0.01f);

    // right panel: the choices
    float rx = Y.rx, ry = Y.top, rw = Y.rw;
    float listTop = ry + H * 0.06f, descH = H * 0.13f, listBottom = H * 0.86f - descH;
    float ih = H * 0.042f;
    int vis = (int)((listBottom - listTop) / ih);
    if (vis < 3) vis = 3;
    Panel(dl, ImVec2(rx - H * 0.02f, ry - H * 0.02f), ImVec2(rx + rw, H * 0.86f + H * 0.01f), a);
    Text(dl, Font::Body, ImVec2(rx, ry), Alpha(col::Ice, a), Fit(Font::Body, row.label, rw - H * 0.03f).c_str(), FontSize(Font::Body) * 0.05f);
    AccentLine(dl, ImVec2(rx, ry + FontSize(Font::Body) * 1.35f), H * 0.10f, a);
    int n = (int)g_entries.size();
    if (g_cur >= n) g_cur = n - 1;
    if (g_scroll < 0.f) g_scroll = (float)(std::max)(0, g_cur - vis / 2);
    if (g_cur < (int)g_scroll) g_scroll = (float)g_cur;
    if (g_cur >= (int)g_scroll + vis) g_scroll = (float)(g_cur - vis + 1);
    if (in.wheel != 0.f && Inside(in, ImVec2(rx - H * 0.02f, listTop), ImVec2(rx + rw, listBottom))) g_scroll -= in.wheel * 3.f;
    g_scroll = fmaxf(0.f, fminf(g_scroll, (float)(std::max)(0, n - vis)));
    int first = (int)g_scroll;
    for (int i = first; i < n && i < first + vis; i++) {
        const Entry& e = g_entries[i];
        float y = listTop + (i - first) * ih;
        ImVec2 p0(rx - H * 0.012f, y), p1(rx + rw - H * 0.01f, y + ih);
        bool hov = !e.header && Inside(in, p0, p1);
        if (hov && in.mouseMoved) { g_cur = i; g_focus = 1; }
        if (hov && in.click) {
            g_cur = i;
            g_focus = 1;
            Entry pick = e;
            if (Pick(row, pick)) { BuildEntries(row, &g_entries, &g_cur); g_cur = i; g_focus = 0; }
        }
        if (e.header) {
            Text(dl, Font::Small, ImVec2(rx, y + (ih - FontSize(Font::Small)) * 0.6f), Alpha(col::OrangeText, a * 0.9f),
                 Fit(Font::Small, e.text, rw - H * 0.03f).c_str(), FontSize(Font::Small) * 0.06f);
            continue;
        }
        if (i == g_cur) SkinRowSel(dl, p0, p1, 0.f, 0.f, WithA(col::Orange, g_focus == 1 ? 60 : 25), a, g_focus == 1);
        float tyy = y + (ih - FontSize(Font::Body)) * 0.5f;
        if (e.current) dl->AddCircleFilled(ImVec2(rx + H * 0.004f, tyy + FontSize(Font::Body) * 0.55f), H * 0.0045f, Alpha(col::Orange, a));
        ImU32 c = !e.owned ? col::Muted : e.current ? col::OrangeText : col::Ice;
        float lockW = e.owned ? 0.f : TextWidth(Font::Small, "LOCKED") + H * 0.02f;
        Text(dl, Font::Body, ImVec2(rx + H * 0.018f, tyy), Alpha(c, a), Fit(Font::Body, e.text, rw - H * 0.05f - lockW).c_str());
        if (!e.owned) Text(dl, Font::Small, ImVec2(rx + rw - H * 0.02f - lockW + H * 0.01f, y + (ih - FontSize(Font::Small)) * 0.5f), Alpha(col::Muted, a), "LOCKED");
    }
    if (n > vis) {  // scroll bar
        float sh = listBottom - listTop, th = sh * vis / n, tyb = listTop + sh * g_scroll / n;
        dl->AddRectFilled(ImVec2(rx + rw - H * 0.008f, listTop), ImVec2(rx + rw - H * 0.005f, listBottom), Alpha(col::SteelEdge, a));
        dl->AddRectFilled(ImVec2(rx + rw - H * 0.009f, tyb), ImVec2(rx + rw - H * 0.004f, tyb + th), Alpha(col::Orange, a));
    }
    // colour swatches for parts
    float dy = listBottom + H * 0.012f;
    if (row.kind == kPart && g_cur >= 0 && g_cur < n) {
        const Style& y = g_names.styles[row.idx][g_entries[g_cur].value];
        int curCol = -1;
        int st = StyleOf(row.idx, g_m.rec[CurLook(g_m)][row.idx], &curCol);
        if (st != g_entries[g_cur].value) curCol = -1;
        float sx = rx + TextWidth(Font::Small, "COLOUR") + H * 0.03f;
        Text(dl, Font::Small, ImVec2(rx, dy), Alpha(col::IceDim, a), "COLOUR");
        for (int c = 0; c < y.count; c++) {
            bool owned = PartOwned(g_m, row.idx, y.first + c);
            ImVec2 q0(sx, dy - H * 0.002f), q1(sx + H * 0.03f, dy + FontSize(Font::Small) + H * 0.002f);
            dl->AddRect(q0, q1, Alpha(c == curCol ? col::Orange : owned ? col::IceDim : col::SteelEdge, a), 0.f, 0, c == curCol ? H * 0.003f : H * 0.0015f);
            char b[4]; sprintf_s(b, "%d", c + 1);
            Text(dl, Font::Small, ImVec2(sx + (H * 0.03f - TextWidth(Font::Small, b)) * 0.5f, dy), Alpha(owned ? col::Ice : col::Muted, a), b);
            sx += H * 0.04f;
        }
        dy += FontSize(Font::Small) * 1.6f;
    }
    if (g_focus == 1 && (row.kind == kLoadPrim || row.kind == kLoadSec || row.kind == kLoadGren) && g_cur >= 0 && g_cur < n &&
        g_entries[g_cur].value && !g_entries[g_cur].header && LoadoutFound((uint32_t)g_entries[g_cur].value) == 1)
        LoadoutMarkSeen((uint32_t)g_entries[g_cur].value);  // Chris: the "*" goes once you have looked at it
    if (g_cur >= 0 && g_cur < n) {
        const Entry& e = g_entries[g_cur];
        std::string d = e.owned ? e.desc : std::string(LockHint(row.kind));
        if (!d.empty()) Wrapped(dl, Font::Small, ImVec2(rx, dy), Alpha(e.owned ? col::IceDim : col::OrangeText, a), d.c_str(), rw - H * 0.03f);
    }

    // key hints
    float kx = Y.lx, ky = H * 0.915f;
    if (in.pad) { KeyHint(dl, &kx, ky, "LB/RB", "Tabs", a); KeyHint(dl, &kx, ky, "A", g_focus ? "Pick" : "Choose", a); KeyHint(dl, &kx, ky, "B", g_focus ? "Back" : "Save & exit", a); }
    else { KeyHint(dl, &kx, ky, "Q/E", "Tabs", a); KeyHint(dl, &kx, ky, "ENTER", g_focus ? "Pick" : "Choose", a); KeyHint(dl, &kx, ky, "ESC", g_focus ? "Back" : "Save & exit", a); }
    if (g_dirty) Text(dl, Font::Small, ImVec2(kx, ky), Alpha(col::OrangeText, a), "unsaved changes");
    // toast
    if (g_toastT > 0.f) {
        g_toastT -= dt;
        float ta = fminf(1.f, g_toastT * 3.f);
        float maxW = Y.lw - H * 0.03f;
        float tw = fminf(TextWidth(Font::Body, g_toast.c_str()), maxW);
        float th = GetFont(Font::Body)->CalcTextSizeA(FontSize(Font::Body), FLT_MAX, tw + 1.f, g_toast.c_str()).y;
        float x = Y.lx - H * 0.02f, y = H * 0.875f - th - H * 0.03f;
        Panel(dl, ImVec2(x, y), ImVec2(x + tw + H * 0.05f, y + th + H * 0.03f), ta);
        Wrapped(dl, Font::Body, ImVec2(x + H * 0.025f, y + H * 0.015f), Alpha(col::Ice, ta), g_toast.c_str(), tw + 1.f);
    }
}

// ---------------------------------------------------------------- door
// custom.open, custom.tab, custom.row, custom.pick (choice index for the current row), custom.colour (+1 / -1),
// custom.char, custom.look, custom.part0..3, custom.wset0..4, custom.gren0..4, custom.react0..7, custom.abil0..1,
// custom.nick, custom.nickShow, custom.campaign, custom.save (1 = commit + LP2 save), custom.saveState,
// custom.storageBusy, custom.names, custom.dirty. Values read from the game (sGameManager) when the screen is closed.
bool CustomDoorGet(const char* w, double* v) {
    std::lock_guard<std::mutex> lk(g_mx);
    Save s;
    if (g_active) s = g_m; else if (!LoadSave(&s)) return false;
    auto is = [&](const char* k) { return strcmp(w, k) == 0; };
    int idx = -1;
    auto pre = [&](const char* p) { size_t l = strlen(p); if (strncmp(w, p, l) || !isdigit((unsigned char)w[l])) return false; idx = atoi(w + l); return true; };
    if (is("open")) *v = g_active ? 1 : 0;
    else if (is("tab")) *v = g_tab;
    else if (is("row")) *v = g_row[g_tab];
    else if (is("pick")) *v = g_cur;
    else if (is("focus")) *v = g_focus;
    else if (is("char")) *v = s.character;
    else if (is("look")) *v = s.preset[s.character];
    else if (pre("part") && idx < 4) *v = s.rec[CurLook(s)][idx];
    else if (pre("wset") && idx < 5) *v = s.wset[idx];
    else if (pre("gren") && idx < 5) *v = s.gren[idx];
    else if (pre("react") && idx < 8) *v = s.react[idx];
    else if (pre("abil") && idx < 2) *v = s.abil[idx];
    else if (is("nick")) *v = s.nick & 0x7fff;
    else if (is("nickShow")) *v = (s.nick & 0x8000) ? 1 : 0;
    else if (is("campaign")) *v = (s.flags & 8) ? 1 : 0;
    else if (is("saveState")) *v = (double)(int)g_save;
    else if (is("storageBusy")) *v = RawStorageBusy();
    else if (is("names")) *v = g_names.ok ? 1 : 0;
    else if (is("dirty")) *v = g_dirty ? 1 : 0;
    else if (is("bandero")) {   // Bandero 2026-12-10: the Primary list as the screen builds it (screen open or not):
        // -2 names still loading (read again), -1 not in it, 0 listed but locked, 1 selectable
        if (!g_names.ok) { g_needNames = true; *v = -2; return true; }
        std::vector<Entry> list;
        int cur = 0;
        BuildEntries(Row{kLoadPrim, 0, "Primary"}, &list, &cur);
        *v = -1;
        for (const Entry& e : list) if (!e.header && (uint32_t)e.value == kBanderoId) *v = e.owned ? 1 : 0;
    }
    else if (is("entries")) *v = (double)g_entries.size();
    else if (is("emote")) *v = -1;
    else if (is("wheel")) *v = ui::EmoteWheelVisible() ? 1 : 0;
    else if (is("loadout")) *v = 0;
    else return false;
    return true;
}

bool CustomDoorSet(const char* w, double v) {
    if (!strcmp(w, "emote")) return ui::EmoteDoorPlay((int)v);
    if (!strcmp(w, "wheel")) return ui::EmoteDoorWheel(v != 0);
    if (!strcmp(w, "loadout")) return v != 0 && ui::LoadoutDoorApply();  // gameplay: play emote slot 0..7 (the wheel's action)
    if (!strcmp(w, "open")) {
        if (v != 0) { CustomOpen(); return g_active; }  // title: our menu + the room; elsewhere (action report test) drawn by its host
        std::lock_guard<std::mutex> lk(g_mx);
        g_active = false;
        return true;
    }
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_active || !g_names.ok) return false;  // open the screen first (custom.open 1), and let the names load
    auto is = [&](const char* k) { return strcmp(w, k) == 0; };
    int iv = (int)v, idx = -1;
    auto pre = [&](const char* p) { size_t l = strlen(p); if (strncmp(w, p, l) || !isdigit((unsigned char)w[l])) return false; idx = atoi(w + l); return true; };
    auto pickValue = [&](Kind kind, int rowIdx, int value) {  // pick the entry with this value (refused when locked)
        Row r{kind, rowIdx, ""};
        std::vector<Entry> es;
        int cur;
        BuildEntries(r, &es, &cur);
        for (auto& e : es) if (!e.header && e.value == value) { bool ok = Pick(r, e); g_entriesKey = -1; return ok; }
        return false;
    };
    if (is("tab")) { if (iv < 0 || iv >= kTabs) return false; g_tab = iv; g_focus = 0; g_entriesKey = -1; g_barY = -1.f; return true; }
    if (is("row")) { auto rows = RowsFor(g_tab); if (iv < 0 || iv >= (int)rows.size()) return false; g_row[g_tab] = iv; g_entriesKey = -1; return true; }
    if (is("pick") || is("colour")) {
        auto rows = RowsFor(g_tab);
        const Row& r = rows[g_row[g_tab]];
        std::vector<Entry> es;
        int cur;
        BuildEntries(r, &es, &cur);
        if (is("colour")) { if (r.kind != kPart) return false; bool ok = Pick(r, es[cur], iv < 0 ? -1 : 1); g_entriesKey = -1; return ok; }
        if (iv < 0 || iv >= (int)es.size()) return false;
        bool ok = Pick(r, es[iv]);
        g_cur = iv;
        g_entriesKey = -1;
        return ok;
    }
    if (is("char")) return pickValue(kChar, 0, iv);
    if (is("look")) return pickValue(kPresetSlot, 0, iv);
    if (pre("part") && idx < 4) {  // a part id: its style, then the exact colour
        int col = 0, st = StyleOf(idx, iv, &col);
        if (!PartOwned(g_m, idx, iv) || g_names.styles[idx][st].first + col != iv) return false;
        g_m.rec[CurLook(g_m)][idx] = (uint8_t)iv;
        g_dirty = g_commit = true;
        g_entriesKey = -1;
        return true;
    }
    if (pre("wset") && idx < 5) return pickValue(kWSet, idx, iv);
    if (pre("gren") && idx < 5) return pickValue(kGren, idx, iv);
    if (pre("react") && idx < 8) return pickValue(kReact, idx, iv);
    if (pre("abil") && idx < 2) return pickValue(kAbil, idx, iv);
    if (is("nick")) return pickValue(kNick, 0, iv);
    if (is("nickShow")) return pickValue(kNickShow, 0, iv ? 1 : 0);
    if (is("campaign")) return pickValue(kCampaign, 0, iv ? 1 : 0);
    if (is("save")) {
        if (!iv) return false;
        g_commit = true;
        g_save = SaveState::Requested;
        g_closeAfterSave = false;
        return true;
    }
    return false;
}
