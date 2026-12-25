// In-game Start / pause menu (Atrium, 2026-11-02). Design and evidence: notes\ingame-menu.md. Public part: ui_ingame.h.
//
// LP2's own pause menu is the PDA screen uIdPdaGFx (pda\id700_PC). How the game opens and pauses it (Ghidra, read-only
// copy ghidra-copies\atrium):
//   0x008F9620  uCtrlPlayer "Start pressed -> open the PDA" (__fastcall ecx = uCtrlPlayer, no stack args, plain RET).
//               Called from uCtrlPlayer::vfunc_16 / 17. With the pad's Start trigger (character +0x3C0 bit 31) it sets
//               PDA +0x1B8C = 1 (open request), +0x1B90 / +0x84 = player number. PDA = local character +0x6C0; the
//               local character is *(0x01852078) (second local player *(0x0185207C)); 0x01852080[16] = by player index.
//   uIdPdaGFx::vfunc_06 0x00F35170 sees +0x1B8C and opens (0x00F347B0), which calls the pause 0x00F29700 first.
//   0x00F29700  pause (__cdecl, no args, RET): offline only (network +0x20 bit 1 clear): pauses sound, stops 37 move
//               lines at level STP_L_PAUSE (0x0084C5F0(line, 3) -> sPlanetMain +0x145B4 / +0x145B8; the frame ORs the
//               levels into the line flags in 0x00854280) and sets STA_PAUSE_NOW (sPlanetMain +0x14594 bit 0x1000,
//               0x007DD460(0x13); MT flags are numbered from the top bit). Camera lines, Flash and filters keep running.
//   0x00F299D0  unpause (__cdecl, no args, RET): clears STP_L_PAUSE, resumes sound, clears STA_PAUSE_NOW.
// We let 0x008F9620 run, take its open request back before the PDA sees it (+0x1B8C = 0) and open ours; the pause and
// unpause are the game's own calls, made on the game thread (IngameGameThread, the door's safe point).
// Restart: Warp (requestArea, the game's own restart call). Checkpoint = the current area (aGameOver::vfunc_07
// 0x008AB5A0 restarts the same area or its part's first area); LP1 stages with Forge's mission runtime on:
// Lp1MissionRestartNow (its continue points). Quit to menu: sPlanetArea vtable +0x24 (vfunc_09 0x0083C6D0) with
// aTitle's DTI (0x01855294), so our main menu comes back.
#include "ui_internal.h"
#include "ui_ingame.h"
#include "ui_setpages.h"  // Keys 2026-11-02: settings pages
#include "ui_objective.h"  // Brief 2026-11-07: the current objective (LP2's own / LP1 steps)
#include "../dev/warp.h"
#include "../lp1/mission.h"
#include "../lp1/lp1_marks.h"   // Results 2026-11-08: Lp1MarksResetRun
#include "../lp1/lp1_hints.h"   // LP1's hint screens hold the game with the same pause call
#include "../lp1/lp1_flow.h"    // Flow 2026-11-24: Lp1FlowFrame
#include "../door/json.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct writes no hints seen
#include "../rebuild/rebuild.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace ui {
namespace {

typedef unsigned char u8;

bool g_np;                          // [UI] NewPause
std::atomic<bool> g_open;           // our menu is up
std::atomic<bool> g_wantPause;      // the game should be paused (applied on the game thread)
std::atomic<bool> g_closing;        // closed, but the key that closed it is still held (keep it from the game)
std::atomic<int> g_action;          // 2 restart checkpoint, 3 restart mission, 4 quit (game thread)
bool g_paused;                      // game thread: we called the pause
std::string g_pauseWhy;             // Warp2 2026-12-03: game thread: who wants it this frame ("" = nobody)
bool g_needRelease;                 // ignore Accept / Back until they are let go (the key that opened us)
float g_appear;

// Menus 2026-11-28: + MODIFIERS (only while the host rule CHANGE RULES MID-GAME is On; hidden otherwise)
enum Row { RResume, RObjectives, RChallenges, RStats, RScoreboard, RHints, RSettings, RModifiers, RRestartCp, RRestartMission, RQuit, RCount };
const char* kRowName[RCount] = {"RESUME", "OBJECTIVES", "CHALLENGES", "STATS", "SCOREBOARD", "HINTS", "SETTINGS",
                                "MODIFIERS", "RESTART CHECKPOINT", "RESTART MISSION", "QUIT TO MENU"};
// mission failed (our screen over LP2's aGameOver; shares the restart / quit actions above)
std::atomic<bool> g_failed;         // aGameOver is up and ours shows
std::atomic<bool> g_failBusy;       // an action was chosen; waiting for the scene to move on
int g_failSel;                      // 0 restart checkpoint, 1 restart mission, 2 quit
float g_failT;
std::string g_failCause;
bool g_failRelease;
std::atomic<int> g_hintReq{-1};     // door ui.hint N (game thread runs it)
std::atomic<bool> g_failFake;       // door ui.failtest
bool RequestGameOver() {            // 0x007F3060 (__thiscall on sGameManager, request bit; 1 = GAME_OVER), RET 4
    Lp2LockSnap lp2snap65;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using Req_t = void(__thiscall*)(void*, int);
        ((Req_t)0x007F3060)(*(void**)0x018520C0, 1);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap65, "ui_ingame.cpp:65")) { return false; }
}
std::atomic<int> g_sel{RResume};
int g_focus;                        // 0 = the row list, 1 = the content (settings)
int g_setSel;
int g_confirm = -1;                 // row being confirmed (restart / quit), -1 none
int g_confirmSel = 1;               // 0 = confirm, 1 = cancel
bool g_statsLifetime;               // narrow screens: STATS shows one column at a time
float g_barY = -1.f;
float g_scroll;

// ---------------------------------------------------------------- game side
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* PdaOf(u8* character) { u8* p = nullptr; return character && Rd(character + 0x6C0, &p) ? p : nullptr; }
u8* LocalChar(int i) { u8* c = nullptr; Rd((void*)(0x01852078 + 4 * i), &c); return c; }
bool Online() {
    u8* net = nullptr;
    DWORD f = 0;
    return Rd((void*)0x01852144, &net) && net && Rd(net + 0x20, &f) && (f & 2);
}
bool InGameplay() {
    const char* s = CurrentScene();
    return s && !strncmp(s, "aArea_", 6) && rb::CameraIfFresh() != nullptr;
}
bool InAreaScene() {  // while we are paused the camera update stops too (its line is paused), so no camera test
    const char* s = CurrentScene();
    return s && !strncmp(s, "aArea_", 6);
}
void PadBits(u8* ctrl, DWORD* b8, DWORD* c0, int* idx) {  // diagnostics: the trigger bits 0x008F9620 tests
    *b8 = *c0 = 0; *idx = -1;
    __try {
        int i = (signed char)ctrl[0xB0];
        *idx = i;
        if (i < 0 || i >= 16) return;
        u8* c = *(u8**)(0x01852080 + 4 * i);
        if (!c) return;
        *b8 = *(DWORD*)(c + 0x3B8); *c0 = *(DWORD*)(c + 0x3C0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void GmEpArea(int* ep, int* area) {
    u8* gm = nullptr;
    u8 e = 0, a = 0;
    if (Rd((void*)0x018520C0, &gm) && gm) { Rd(gm + 0x257, &e); Rd(gm + 0x25A, &a); }
    *ep = e; *area = a;
}
bool Lp1Stage() { int e, a; GmEpArea(&e, &a); return e == 1 && a == 8 && Lp1TablesLoaded(); }

using Void_t = void(__cdecl*)();
bool CallSafe(DWORD addr) { Lp2LockSnap lp2snap119; __try { ((Void_t)addr)(); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap119, "ui_ingame.cpp:119")) { return false; } }
bool ChangeScene(DWORD dti) {  // sPlanetArea vtable +0x24 (vfunc_09 0x0083C6D0, __thiscall, 1 arg)
    Lp2LockSnap lp2snap121;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* area = *(u8**)0x018D0CD4;
        if (!area) return false;
        using F = void(__thiscall*)(void*, void*);
        ((F)(*(void***)area)[9])(area, (void*)dti);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap121, "ui_ingame.cpp:121")) { return false; }
}

void Open(const char* why) {
    if (g_open) return;
    g_open = true;
    g_closing = false;
    g_wantPause = true;
    g_needRelease = true;
    g_sel = RResume;
    g_focus = 0;
    g_confirm = -1;
    PauseRulesOpen();   // Mods1 2026-12-24: MODIFIERS starts at its category list each time the menu opens
    g_appear = 0.f;
    g_barY = -1.f;
    InputReset();
    Log("ingame: menu open (%s)%s", why, Online() ? ", online: no pause" : "");
}
void Close(const char* why, bool keepPause = false) {
    if (!g_open) return;
    g_open = false;
    g_closing = true;
    if (!keepPause) g_wantPause = false;
    g_confirm = -1;
    InputReset();
    Log("ingame: menu closed (%s)", why);
}

// The PDA opener: the game decides "Start was pressed"; we take the PDA's request and open ours instead.
using PdaOpen_t = void(__fastcall*)(u8*, void*);
PdaOpen_t oPdaOpen;
bool TakePdaRequest(u8* pda) {  // +0x1B8C open request back to 0 (before uIdPdaGFx::vfunc_06 sees it)
    __try {
        if (!pda || !pda[0x1B8C] || pda[0x1B8D]) return false;  // +0x1B8D = already open (LP2's own screen is up)
        pda[0x1B8C] = 0;
        *(int*)(pda + 0x1B90) = 0;
        pda[0x84] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool PdaRequested(u8* pda) { u8 v = 0; return pda && Rd(pda + 0x1B8C, &v) && v; }
void __fastcall hkPdaOpen(u8* ctrl, void* edx) {
    u8* p0 = PdaOf(LocalChar(0));
    bool before = PdaRequested(p0);
    oPdaOpen(ctrl, edx);
    if (!g_np || !g_enabled) return;
    u8* p = PdaOf(LocalChar(0));
    if (!p || before || !PdaRequested(p)) return;
    if (g_open || g_closing || Lp1HintModal()) { TakePdaRequest(p); return; }  // ours (or LP1's solo hint screen) is up: the PDA stays shut
    if (OverlayOpen() || !InGameplay()) return;               // let LP2 do what it does (e.g. tutorial PDA)
    static int logged;
    if (logged < 12) {
        DWORD b8, c0;
        int idx;
        PadBits(ctrl, &b8, &c0, &idx);
        Log("ingame: PDA open request from uCtrlPlayer %p (player %d, pad +0x3B8 %08X +0x3C0 %08X)", ctrl, idx, b8, c0);
        logged++;
    }
    if (TakePdaRequest(p)) Open("Start / Esc");
}

// LP2's message lookup 0x0077B280 (__thiscall on the message manager; args: table name, message id, 0x16; RET 0xC;
// returns the text). [UI] MsgLog=1 logs every distinct (table, id) the game asks for, with its text: how we find
// which messages carry the objectives (discovery aid; off by default).
using MsgGet_t = const char*(__fastcall*)(void*, void*, const char*, int, int);
MsgGet_t oMsgGet;
std::mutex g_msgLock;
std::vector<std::pair<std::string, int>> g_msgSeen;
void CopyStr(const char* s, char* b, size_t cap, size_t max) {
    size_t n = 0;
    __try { for (; s && s[n] && n < max && n < cap - 1; n++) b[n] = (s[n] == '\n' || s[n] == '\r') ? ' ' : s[n]; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    b[n] = 0;
}
std::string SafeStr(const char* s, size_t max) {
    char b[160];
    CopyStr(s, b, sizeof(b), max);
    return b;
}
void MsgSeen(const char* table, int id, const char* text) {
    std::string t = SafeStr(table, 40);
    std::lock_guard<std::mutex> l(g_msgLock);
    if (g_msgSeen.size() > 800) return;
    for (auto& p : g_msgSeen) if (p.second == id && p.first == t) return;
    g_msgSeen.emplace_back(t, id);
    Log("ingame: msg %s #%d (%s): %s", t.c_str(), id, CurrentScene(), SafeStr(text, 120).c_str());
}
const char* __fastcall hkMsgGet(void* self, void* edx, const char* table, int id, int x) {
    const char* r = oMsgGet(self, edx, table, id, x);
    MsgSeen(table, id, r);
    return r;
}

// ---------------------------------------------------------------- tutorial hints (LP2's message posts)
// LP2's tutorial "message posts" are signboards: uIdSignBoard (flash\etc\id719_PC, 0x198 bytes, one per player),
// texts in the message table MsgSignboard. 0x00F3E330 (__thiscall on the board, args: post index 0..20, a flag byte;
// RET 8) opens one: board +0x195 = index, +0x194 = 1, state +0x190 = 3, and sets STA_VIEW_SIGNBOARD (sPlanetMain
// +0x14594 bit 0x20, 0x007DD460(0x1A)), which holds the game while the teal panel is up. It is called from
// 0x00900BD0 (if +0x8460 holds the board) <- 0x009031E0. The board's update uIdSignBoard::vfunc_06 0x00F3E7C0 shows it
// (0x00F3E5F0) and closes it on decide / back / right mouse (0x00F3E6A0); its Flash "999" clears the flag (0x007D6790).
// Text 0x00F3E380: title = MsgSignboard[ids[i]], body = [ids[i] + 1] (on PC 0x70 -> MsgPC 0x92, 0x13C -> MsgPC 0x91),
// [ids[i] + 2] = a second line; ids = the int table at 0x0163E020 (21 posts). Close hint = MsgSignboard #1.
// Message lookup: 0x0077B280 on g_sPlanetFlash (0x018E0860), (table name, id, 0x16); sPlanetFlash +0x484 = 1 when
// the keyboard / mouse is the input device (the game's own glyph choice).
// With [UI] NewHints=1 (default: the NewPause value) we never call 0x00F3E330: LP2's panel doesn't open and the game
// doesn't pause; our compact card shows instead. LP2 keeps no "seen" record for posts (they can be read again, and the
// caller does no bookkeeping), so ours is LPCStats.ini [HintsSeen] (for "Only new ones").
using Sign_t = void(__fastcall*)(u8*, void*, unsigned, unsigned);
Sign_t oSign;
bool g_hintsOn;                     // [UI] NewHints
int g_hintMode;                     // 0 On, 1 Off, 2 only new ones ([UI] Hints)
float g_hintSecs = 9.f;             // [UI] HintSeconds
struct HintRec { int index = -1; std::string title, body; };
std::mutex g_hintLock;
std::vector<HintRec> g_hintLog;     // newest first (the Start menu's HINTS page)
HintRec g_hintCur;
std::atomic<bool> g_hintNew;        // a card to (re)start
float g_hintT = -1.f;               // seconds left on screen (< 0 = none)

using MsgGetT_t = const char*(__thiscall*)(void*, const char*, int, int);
bool MsgCopy(const char* table, int id, char* out, size_t cap) {  // game thread; LP2's own lookup
    out[0] = 0;
    Lp2LockSnap lp2snap248;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* fl = *(void**)0x018E0860;
        if (!fl || !table) return false;
        const char* s = ((MsgGetT_t)0x0077B280)(fl, table, id, 0x16);
        if (!s) return false;
        size_t n = 0;
        for (; s[n] && n < cap - 1; n++) out[n] = s[n];
        out[n] = 0;
        return n > 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap248, "ui_ingame.cpp:248")) { out[0] = 0; return false; }
}
bool KeyboardGlyphs() { u8* fl = nullptr; int v = 0; return Rd((void*)0x018E0860, &fl) && fl && Rd(fl + 0x484, &v) && v == 1; }

void ReplaceAll(std::string& s, const char* from, const char* to) {
    size_t p = 0, n = strlen(from);
    while ((p = s.find(from, p)) != std::string::npos) { s.replace(p, n, to); p += strlen(to); }
}
std::string RewriteText(std::string s) {  // plain text (no tags): LP2's old screens -> ours
    ReplaceAll(s, "Your PDA is a versatile piece of equipment that can also be used to change other game settings.",
               "Mouse, camera and other settings are there too, under SETTINGS.");
    ReplaceAll(s, "to bring up your PDA", "to open the Start menu");
    ReplaceAll(s, "bring up the PDA", "open the Start menu");
    ReplaceAll(s, "located in Options", "in the Start menu under SETTINGS");
    ReplaceAll(s, "your PDA", "the Start menu");
    ReplaceAll(s, "the PDA", "the Start menu");
    ReplaceAll(s, "PDA", "Start menu");
    ReplaceAll(s, "\xE3\x83\xBB", " - ");  // Japanese middle-dot bullets (not in our font)
    return s;
}
std::string RewriteHint(std::string s) {  // rewrite outside <TAGS> only, tidy the spacing around tags
    ReplaceAll(s, "\r", "");
    ReplaceAll(s, "\n", " ");
    std::string out, plain;
    for (size_t i = 0; i < s.size();) {
        size_t e = s[i] == '<' ? s.find('>', i) : std::string::npos;
        if (e != std::string::npos) {
            out += RewriteText(plain);
            plain.clear();
            if (!out.empty() && out.back() != ' ') out += ' ';
            out += s.substr(i, e - i + 1);
            i = e + 1;
            if (i < s.size() && s[i] != ' ' && s[i] != '.' && s[i] != ',' && s[i] != '+') out += ' ';
        } else plain += s[i++];
    }
    out += RewriteText(plain);
    while (out.find("  ") != std::string::npos) ReplaceAll(out, "  ", " ");
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool HintSeen(int idx) {
    wchar_t k[16];
    swprintf_s(k, L"%d", idx);
    return GetPrivateProfileIntW(L"HintsSeen", k, 0, (g_gameDir + L"\\LPCStats.ini").c_str()) != 0;
}
void HintMarkSeen(int idx) {
    if (CProfileNoProgress()) { CProfileRefused("hints seen"); return; }   // Forge9m 2026-12-22
    wchar_t k[16];
    swprintf_s(k, L"%d", idx);
    WritePrivateProfileStringW(L"HintsSeen", k, L"1", (g_gameDir + L"\\LPCStats.ini").c_str());
}

bool HintText(int idx, HintRec* h) {  // game thread
    if (idx < 0 || idx > 20) return false;
    int id = 0;
    if (!Rd((void*)(0x0163E020 + idx * 4), &id)) return false;
    const char* tb = nullptr;
    Rd((void*)0x0181FAF0, &tb);  // the game's own "MsgSignboard" pointer
    char t[1024], b1[1024], b2[1024];
    if (!MsgCopy(tb, id, t, sizeof(t))) return false;
    bool pc = KeyboardGlyphs();
    if (pc && (id + 1 == 0x70 || id + 1 == 0x13C)) MsgCopy("MsgPC", id + 1 == 0x70 ? 0x92 : 0x91, b1, sizeof(b1));
    else MsgCopy(tb, id + 1, b1, sizeof(b1));
    MsgCopy(tb, id + 2, b2, sizeof(b2));
    h->index = idx;
    h->title = RewriteHint(t);
    h->body = RewriteHint(b1);
    if (b2[0]) h->body += " " + RewriteHint(b2);
    return true;
}

void OnHint(int idx, const char* why) {  // game thread
    HintRec h;
    if (!HintText(idx, &h)) { Log("ingame: hint %d (%s): no text", idx, why); return; }
    bool seen = HintSeen(idx);
    bool show = g_hintMode == 0 || (g_hintMode == 2 && !seen);
    Log("ingame: hint %d (%s)%s: \"%s\" - %s", idx, why, show ? "" : (g_hintMode == 1 ? " (hints off)" : " (seen before)"),
        h.title.c_str(), h.body.c_str());
    if (!seen) HintMarkSeen(idx);
    {
        std::lock_guard<std::mutex> l(g_hintLock);
        for (size_t i = 0; i < g_hintLog.size(); i++) if (g_hintLog[i].index == idx) { g_hintLog.erase(g_hintLog.begin() + i); break; }
        g_hintLog.insert(g_hintLog.begin(), h);
        if (show) g_hintCur = h;
    }
    if (show) g_hintNew = true;
}
void __fastcall hkSign(u8* board, void* edx, unsigned idx, unsigned flag) {
    if (!g_hintsOn || !g_enabled) { oSign(board, edx, idx, flag); return; }
    OnHint((int)idx, "message post");  // LP2's panel never opens, the game never stops
}

// one line of hint text with <TAG> button glyphs as key boxes, wrapped to w; returns the height used
struct Glyph { const char* tag; const char* kb; const char* pad; };
const Glyph kGlyphs[] = {
    {"PD_DECIDE", "ENTER", "A"}, {"PD_CANCEL", "ESC", "B"}, {"PD_X", "X", "X"}, {"PD_Y", "Y", "Y"},
    {"PD_LB", "Q", "LB"}, {"PD_RB", "E", "RB"}, {"PD_LT", "RMB", "LT"}, {"PD_RT", "LMB", "RT"},
    {"PD_START", "ESC", "START"}, {"PD_BACK", "TAB", "BACK"}, {"PD_LS", "MOVE", "LS"}, {"PD_RS", "MOUSE", "RS"},
    {"PD_LSD", "MOVE", "LS"}, {"PD_CR", "", ""}, {"ACT_PDA", "ESC", "START"}, {"ACT_SHOT", "FIRE", "RT"},
    {"ACT_GRENADE", "GRENADE", "LB"}, {"ACT_LR", "< >", "< >"}, {"ACT_LEFT", "<", "<"}, {"ACT_RIGHT", ">", ">"},
    {"ACT_MOVE", "WASD", "LS"}, {"ACT_HOLD", "HOLD", "HOLD"}, {"KEY_HOLD", "HOLD", "HOLD"}, {"PAD_HOLD", "HOLD", "HOLD"},
    {"PC_PLUS", "+", "+"}, {"ESC", "ESC", "START"}, {"BS", "BACKSPACE", "BACK"},
    // LP2 action tags (the bound key / button is LP2's key config; shown by action name until we read the bindings)
    {"ACT_BACT", "ACTION", "ACTION"}, {"ACT_YACT", "PICK UP", "PICK UP"}, {"ACT_HARMO", "HEAL", "HEAL"},
    {"ACT_ANCHOR", "ANCHOR", "ANCHOR"}, {"ACT_CHWP_L", "SWITCH WEAPON", "SWITCH WEAPON"}, {"ACT_DASH", "DASH", "DASH"},
    {"ACT_AIM", "MOUSE", "RS"}, {"ACT_SIT", "CROUCH", "CROUCH"}, {"ACT_JUMP", "JUMP", "JUMP"},
};
std::string GlyphLabel(const std::string& tag, bool kb) {
    for (auto& g : kGlyphs) if (tag == g.tag) return kb ? g.kb : g.pad;
    size_t u = tag.find('_');
    std::string s = u != std::string::npos ? tag.substr(u + 1) : tag;  // ACT_JUMP -> JUMP
    for (auto& c : s) c = c == '_' ? ' ' : c;
    return s;
}
float FlowText(ImDrawList* dl, Font f, float x, float y, float w, ImU32 c, const std::string& text, bool kb, float a,
               int maxLines = 99) {
    ImFont* font = GetFont(f);
    float fs = FontSize(f), lh = fs * 1.25f, cx = x, cy = y, sp = font->CalcTextSizeA(fs, FLT_MAX, 0.f, " ").x;
    int line = 0;
    size_t i = 0;
    while (i < text.size()) {
        std::string tok;
        bool tag = false;
        if (text[i] == '<') {
            size_t e = text.find('>', i);
            if (e != std::string::npos) { tok = text.substr(i + 1, e - i - 1); tag = true; i = e + 1; }
        }
        if (!tag) {
            size_t e = i;
            while (e < text.size() && text[e] != ' ' && text[e] != '<') e++;
            tok = text.substr(i, e - i);
            i = e;
            while (i < text.size() && text[i] == ' ') { i++; tok += ' '; }
        }
        if (tok.empty()) continue;
        std::string label = tag ? GlyphLabel(tok, kb) : tok;
        if (tag && label.empty()) continue;
        float tw = tag ? TextWidth(Font::Small, label.c_str()) + fs * 0.5f : font->CalcTextSizeA(fs, FLT_MAX, 0.f, label.c_str()).x;
        if (cx + tw > x + w && cx > x) {
            cx = x; cy += lh;
            if (++line >= maxLines) return cy - y;
        }
        if (!dl) { cx += tw + (tag ? sp * 0.6f : 0.f); continue; }  // measure only
        if (tag) {
            float bh = FontSize(Font::Small) * 1.15f, by = cy + (fs - bh) * 0.5f;
            dl->AddRect(ImVec2(cx, by), ImVec2(cx + tw - fs * 0.1f, by + bh), Alpha(col::Orange, a), fs * 0.12f, 0, fs * 0.07f);
            Text(dl, Font::Small, ImVec2(cx + fs * 0.2f, by + (bh - FontSize(Font::Small)) * 0.5f), Alpha(col::Ice, a), label.c_str());
            cx += tw + sp * 0.6f;
        } else {
            dl->AddText(font, fs, ImVec2(floorf(cx), floorf(cy)), c, label.c_str());
            cx += tw;
        }
    }
    return cy - y + lh;
}

// ---------------------------------------------------------------- LP2's alert / confirm boxes -> ours
// LP2's box: uIdAlert00 (alert\id730, vtable 0x0162A720) shows sInfoManager's mAlertData: msgNo +0x9F30 (MsgAlert id),
// button type +0x9F34 (2 OK only, 3 any key, 4 none (closed by code), 1 / 5..12 decide + cancel), isReq +0x9F40,
// answer pressAnswer +0x9F3C (1 decide, 2 cancel). Its update 0x00E7A910 waits in state 2 for its input check
// 0x00E79F10, which answers 1 on the pad's decide trigger (sPlanetPad +0x7B8 bit 0x10000000) and 2 on cancel
// (bit 0x20000000), then closes and writes the answer (0x00E79D00). So ours shows the same text and, on a pick, sets
// that trigger bit for LP2's own check: the game's logic decides what the answer does. Boxes our set-up hides
// (Relay's WarpQuiet: hidden scenes, save notices turned into toasts) stay Relay's. [UI] NewAlerts (default NewPause).
bool g_alertsOn;
std::atomic<bool> g_alertUp;        // ours is showing
std::atomic<int> g_alertAnswer;     // 1 decide (Yes / OK), 2 cancel (No); applied on the game thread
std::atomic<bool> g_alertRelease;   // the key that answered is still held: keep it from the game
int g_alertId = -1, g_alertType, g_alertSel, g_alertFrames;
std::atomic<unsigned> g_alertSeq{0};  // XliveSetup: every LP2 alert we take over (netstatus.cpp explains co-op ones)
std::atomic<int> g_alertSeqId{-1};
float g_alertT;
double g_alertSince;
std::mutex g_alertLock;
std::string g_alertText;
struct AlertRaw { bool ok, up; int id, type; };
AlertRaw ReadAlertRaw() {
    AlertRaw r = {};
    __try {
        u8* im = *(u8**)0x01852238;
        if (!im) return r;
        r.up = im[0x9F40] != 0;
        r.id = *(int*)(im + 0x9F30);
        r.type = *(int*)(im + 0x9F34);
        r.ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return r;
}
void PadTrigger(unsigned bit) {
    __try { u8* pad = *(u8**)0x018DE7F4; if (pad) *(unsigned*)(pad + 0x7B8) |= bit; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool AlertTwoChoice(int type) { return type == 1 || (type >= 5 && type <= 12); }
std::string StripTags(std::string s) {  // LP2's <PD_...> / <ESC> tags out; line breaks to spaces
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '<') { size_t e = s.find('>', i); if (e != std::string::npos) { i = e; continue; } }
        o += (s[i] == '\n' || s[i] == '\r') ? ' ' : s[i];
    }
    while (!o.empty() && o.front() == ' ') o.erase(o.begin());
    return o;
}
std::atomic<int> g_alertTest{-1};  // door ui.alerttest <id>: raise LP2's own box (type 1, two choices)
std::atomic<bool> g_alertDump;      // door ui.alertdump 1: log MsgAlert 0..255
bool RaiseAlert(int id, int type) {  // 0x0080EAE0 (__thiscall on sInfoManager: id, type, bg, isReq), as the game raises
    __try {
        using F = int(__thiscall*)(void*, int, int, int, int);
        ((F)0x0080EAE0)(*(void**)0x01852238, id, type, 0, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// LP2's own quit question (Alt+F4 / the window's close button): not an mAlertData box but uIdGameClose (vtable
// 0x01635FC0, flash on move line 0x35). WM_CLOSE -> sPlanetMain::vfunc_08 sets sInfoManager +0x9F20 = 1 ->
// sPlanetFlash opens the screen (+0x190 = 1, cursor +0x194 = 1 = No). Its input 0x00EFFD30: YES sets sPlanetMain
// +0x14878 = 1 (the game then ends itself); NO invokes "_root.closeWindow" and +0x190 = 2, and on the movie's 999
// vfunc_06 clears +0x9F20 and +0x190. Ours does the same writes / call.
bool GameCloseAsked() { u8* im = nullptr; u8 v = 0; return Rd((void*)0x01852238, &im) && im && Rd(im + 0x9F20, &v) && v; }
u8* FindGameClose() {
    __try {
        u8* su = *(u8**)0x018D0CD0;
        for (int line = 0x34; line <= 0x36; line++) {
            u8* u = su ? *(u8**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
            for (int g = 0; u && g < 512; g++, u = *(u8**)(u + 0xC))
                if (*(DWORD*)u == 0x01635FC0) return u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}
bool GameCloseAnswer(bool yes) {  // game thread
    Lp2LockSnap lp2snap483;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        if (yes) { u8* m = *(u8**)0x018D08AC; if (!m) return false; m[0x14878] = 1; return true; }
        u8* s = FindGameClose();
        if (s && *(int*)(s + 0x190) == 1) {
            using Invoke_t = void(__thiscall*)(void*, int, const char*, void*, int);
            ((Invoke_t)0x00F4A390)(s, 0, "_root.closeWindow", nullptr, 0);
            *(int*)(s + 0x190) = 2;
            return true;
        }
        u8* im = *(u8**)0x01852238;  // no screen (not opened yet): just withdraw the request
        if (im) im[0x9F20] = 0;
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap483, "ui_ingame.cpp:483")) { return false; }
}
constexpr int kGameCloseId = 0x10000;  // our id for it (MsgAlert ids are < 0x100)

void AlertTick() {  // game thread
    if (g_alertDump.exchange(false))
        for (int i = 0; i < 256; i++) {
            char t[512];
            if (MsgCopy((const char*)0x0137332C, i, t, sizeof(t))) Log("ingame: MsgAlert %d (0x%X): %s", i, i, StripTags(t).c_str());
        }
    int tid = g_alertTest.exchange(-1);
    if (tid >= 0) Log("ingame: door alert test id 0x%X: %s", tid, RaiseAlert(tid, 1) ? "raised" : "FAILED");
    if (!g_alertsOn || !g_enabled) return;
    AlertRaw al = ReadAlertRaw();
    double now = GetTickCount64() / 1000.0;
    bool want = al.ok && al.up && al.id >= 0 && !WarpQuiet() && !InTitle() && StartStatus(nullptr) != StartState::Running;
    if (!want && GameCloseAsked()) { al.ok = al.up = true; al.id = kGameCloseId; al.type = 1; want = true; }  // any scene
    if (want && (!g_alertUp || al.id != g_alertId || al.type != g_alertType)) {
        char t[1024];
        int msg = al.id == kGameCloseId ? 0xCB : al.id;  // "Do you want to quit the game?"
        std::string text = MsgCopy((const char*)0x0137332C /* "MsgAlert" */, msg, t, sizeof(t)) ? StripTags(t) : "";
        if (text.empty() && al.id == kGameCloseId) text = "Do you want to quit the game?";
        if (text.empty()) { char b[64]; sprintf_s(b, "LP2 message %d", al.id); text = b; }
        std::string low = text;
        for (auto& c : low) c = (char)tolower((unsigned char)c);
        bool risky = low.find("quit") != std::string::npos || low.find("exit") != std::string::npos ||
                     low.find("end the") != std::string::npos || low.find("delete") != std::string::npos ||
                     low.find("overwrite") != std::string::npos || low.find("leave") != std::string::npos;
        {
            std::lock_guard<std::mutex> l(g_alertLock);
            g_alertText = text;
        }
        g_alertId = al.id;
        g_alertType = al.type;
        g_alertSeqId = al.id;
        g_alertSeq++;
        g_alertSel = AlertTwoChoice(al.type) && risky ? 1 : 0;  // No preselected for quit / delete style questions
        g_alertAnswer = 0;
        g_alertFrames = 0;
        g_alertSince = now;
        g_alertT = 0.f;
        g_alertUp = true;
        Log("ingame: LP2 alert id 0x%X type %d -> ours: \"%s\"", al.id, al.type, text.c_str());
    } else if (!want && g_alertUp) {
        g_alertUp = false;
        g_alertRelease = true;
        Log("ingame: LP2 alert id 0x%X closed (answer %d)", g_alertId, g_alertAnswer.load());
        g_alertId = -1;
    }
    int ans = g_alertAnswer;
    if (g_alertUp && ans && g_alertId == kGameCloseId) {  // the game-close question: LP2's own writes
        if (g_alertFrames++ == 0) Log("ingame: game close answered %s: %s", ans == 1 ? "YES (the game ends itself)" : "NO",
                                      GameCloseAnswer(ans == 1) ? "done" : "FAILED");
        return;
    }
    if (g_alertUp && ans && now - g_alertSince > 0.3 && g_alertFrames < 30) {  // LP2's own input check takes it
        PadTrigger(ans == 2 ? 0x20000000 : 0x10000000);
        g_alertFrames++;
    }
}

// ---------------------------------------------------------------- objectives data (game thread caches it)
std::mutex g_objLock;
struct ObjRow { std::string text; int state; };  // state 0 upcoming, 1 current, 2 done
struct ObjData { std::string title, sub, note, brief; std::vector<ObjRow> rows; };  // Brief 2026-11-07: + brief (LP1's PDA text)
ObjData g_obj;

const char* const kCutsceneOnly[] = {"aArea_2_18", "aArea_4_06", "aArea_6_22", "aArea_6_24", "aArea_6_25",
                                     "aArea_6_26", "aArea_6_23", "aArea_6_06", "aArea_6_27", "aArea_6_28"};
bool CutsceneOnly(const char* n) { for (auto* c : kCutsceneOnly) if (!strcmp(c, n)) return true; return false; }

// first playable area of the current area's episode part (LP2 "mission" start), or -1
int MissionStartArea(int ep, int area, int* partOut, std::vector<int>* areasOut) {
    int part = -1;
    for (unsigned i = 0; i < 0xC2; i++) {
        const u8* b = (const u8*)(0x017465F8 + i * 16);
        if (b[1] == ep && b[3] == area) { part = b[2]; break; }
    }
    if (partOut) *partOut = part;
    if (part < 0) return -1;
    int first = -1;
    for (unsigned i = 0; i < 0xC2; i++) {
        const u8* b = (const u8*)(0x017465F8 + i * 16);
        const char* name = *(const char* const*)(b + 12);
        if (!name || b[1] != ep || b[2] != part || strncmp(name, "aArea_", 6)) continue;
        if (strstr(name, "PROLOGUE") || strstr(name, "EPILOGUE") || CutsceneOnly(name)) continue;
        if (first < 0) first = b[3];
        if (areasOut) areasOut->push_back(b[3]);
    }
    return first;
}

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

void BuildObjectives() {  // game thread
    ObjData d;
    StatsSnapshot st = StatsNow();
    int ep, area;
    GmEpArea(&ep, &area);
    if (Lp1Stage()) {
        std::string stage = st.chapterKey.size() > 4 ? st.chapterKey.substr(4) : "";
        d.title = "LOST PLANET  -  STAGE " + stage;
        if (Lp1MissionOn()) {
            door::Json j = Lp1MissionJson("status");
            std::string mn = j.str("mission_name");
            if (!mn.empty()) d.title = "LOST PLANET  -  " + mn;
            d.sub = "Stage " + j.str("stage", stage) + "   -   mission " + j.str("mission");
            bool cleared = j.flag("cleared");
            if (const door::Json* bs = j.get("bosses"))
                for (auto& b : bs->a) {
                    bool down = b.flag("down");
                    std::string cls = b.str("class");
                    d.rows.push_back({"Defeat " + cls + (b.flag("awake") ? "" : "  (not met yet)"), down ? 2 : b.flag("awake") ? 1 : 0});
                }
            d.rows.push_back({"Clear the stage", cleared ? 2 : 1});
            const door::Json* cp = j.get("checkpoint");
            d.note = cp && cp->flag("valid") ? "Checkpoint reached: Restart Checkpoint puts you back there." : "No checkpoint reached yet in this stage.";
            std::string sub = j.str("subtitle");
            if (!sub.empty()) d.rows.push_back({"Radio: " + sub, 1});
            // Brief 2026-11-07: LP1 objective steps (lp1_objectives.*) instead of the generic rows, LP1's PDA text below
            ObjectiveView ov = ObjectiveNow();
            if (ov.lp1 && !ov.rows.empty()) {
                if (ov.title.find("STAGE") == std::string::npos) d.title = ov.title;   // LP1's mission title
                d.rows.clear();
                for (auto& r : ov.rows) d.rows.push_back({r.text, r.state});
                if (!sub.empty()) d.rows.push_back({"Radio: " + sub, 1});
            }
            if (ov.lp1 && !ov.brief.empty() && ov.rdText[0].empty())   // Brief 2026-11-08: the BRIEFING block has it
                d.brief = "LP1 MISSION OBJECTIVES:  " + ov.brief + (ov.destination.empty() ? "" : "   DESTINATION:  " + ov.destination);
        } else {
            d.sub = "Stage " + stage;
            d.rows.push_back({"Make your way through the stage", 1});
            d.note = "LP1 mission objectives come with the LP1 mission runtime ([LP1Test] Mission=1).";
        }
    } else if (ep >= 1 && ep <= 6) {
        int part = -1;
        std::vector<int> areas;
        MissionStartArea(ep, area, &part, &areas);
        char t[96];
        if (part == 0) sprintf_s(t, "LOST PLANET 2  -  EPISODE %d  -  PROLOGUE", ep);
        else sprintf_s(t, "LOST PLANET 2  -  EPISODE %d  -  CHAPTER %d", ep, part);
        d.title = t;
        int idx = 0;
        for (int i = 0; i < (int)areas.size(); i++) if (areas[i] == area) idx = i;
        char s[96];
        sprintf_s(s, "Area %d of %d   (aArea_%d_%02d)", idx + 1, (int)areas.size() ? (int)areas.size() : 1, ep, area);
        d.sub = s;
        for (int i = 0; i < (int)areas.size(); i++) {
            char r[96];
            if (i == 0) sprintf_s(r, "Start of the chapter");
            else sprintf_s(r, "Checkpoint %d", i);
            d.rows.push_back({r, i < idx ? 2 : i == idx ? 1 : 0});
        }
        d.rows.push_back({"Chapter complete", 0});
        char p[96];
        sprintf_s(p, "Data posts started this chapter: %d", st.chapter.posts);
        d.rows.push_back({p, st.chapter.posts > 0 ? 2 : 0});
        d.note = "Checkpoints are the chapter's areas: Restart Checkpoint starts this area again.";
    } else {
        d.title = "LOST PLANET 2";
        d.sub = CurrentScene();
    }
    std::lock_guard<std::mutex> l(g_objLock);
    g_obj = d;
}

// ---------------------------------------------------------------- drawing helpers
struct Lay { float W, H, colX, colW, conX, conW, top, bottom; bool wide; } L;

void ComputeLay(float W, float H) {
    L.W = W; L.H = H;
    float center = H * 16.f / 9.f;
    float band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    L.wide = band >= H * 0.62f;
    L.top = H * 0.13f;
    L.bottom = H * 0.86f;
    if (L.wide) {  // 32:9: the row list docks to the left band, the content to the right band; the middle stays clear
        L.colX = H * 0.09f;
        L.colW = fminf(H * 0.5f, band - L.colX - H * 0.04f);
        L.conW = band - H * 0.11f;
        L.conX = W - band + H * 0.04f;
    } else {
        L.colX = H * 0.08f;
        L.colW = H * 0.46f;
        L.conX = L.colX + L.colW + H * 0.05f;
        L.conW = W - L.conX - H * 0.07f;
    }
}

bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}
std::string Fit(Font f, std::string s, float maxW) {
    if (maxW <= 0.f || TextWidth(f, s.c_str()) <= maxW) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > maxW) s.pop_back();
    return s + "...";
}
float Wrapped(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float wrap) {
    dl->AddText(GetFont(f), FontSize(f), pos, c, s, nullptr, wrap);
    return GetFont(f)->CalcTextSizeA(FontSize(f), FLT_MAX, wrap, s).y;
}
void RightText(ImDrawList* dl, Font f, float right, float y, ImU32 c, const char* s) {
    Text(dl, f, ImVec2(right - TextWidth(f, s), y), c, s);
}
std::string Clock(float sec) {
    int s = (int)sec;
    char b[32];
    if (s >= 3600) sprintf_s(b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else sprintf_s(b, "%d:%02d", s / 60, s % 60);
    return b;
}
void Heading(ImDrawList* dl, float x, float y, const char* s, float a) {
    Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), s, FontSize(Font::Item) * 0.08f);
    AccentLine(dl, ImVec2(x, y + FontSize(Font::Item) * 1.25f), L.H * 0.12f, a);
}

// ---------------------------------------------------------------- content panels
void ObjectivesPanel(ImDrawList* dl, float x, float y, float w, float a) {
    ObjData d;
    { std::lock_guard<std::mutex> l(g_objLock); d = g_obj; }
    Heading(dl, x, y, "OBJECTIVES", a);
    y += L.H * 0.075f;
    y += Wrapped(dl, Font::Body, ImVec2(x, y), Alpha(col::OrangeText, a), d.title.c_str(), w) + L.H * 0.008f;
    y += Wrapped(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), d.sub.c_str(), w) + L.H * 0.025f;
    // Brief 2026-11-08: LP1's intermission rundown (BRIEFING) above the objectives, at most ~40% of the page
    float rb = RundownBlock(dl, x, y, w, L.H, a, true, (L.bottom - y) * 0.42f);
    if (rb > 0.f) y += rb + L.H * 0.016f;
    // Brief 2026-11-07: the current objective (LP2's own text / LP1 step), previous struck through, "UPDATED" pulse
    float ob = ObjectiveBlock(dl, x, y, w, L.H, a, true);
    if (ob > 0.f) y += ob + L.H * 0.022f;
    float briefH = 0.f;
    if (!d.brief.empty())
        briefH = GetFont(Font::Small)->CalcTextSizeA(FontSize(Font::Small), FLT_MAX, w, d.brief.c_str()).y + L.H * 0.015f;
    float box = FontSize(Font::Body) * 0.55f;
    for (auto& r : d.rows) {
        if (y > L.bottom - L.H * 0.09f - briefH) break;
        ImVec2 b0(x, y + FontSize(Font::Body) * 0.25f), b1(b0.x + box, b0.y + box);
        ImU32 c = r.state == 2 ? col::IceDim : r.state == 1 ? col::Ice : col::Muted;
        if (r.state == 2) dl->AddRectFilled(b0, b1, Alpha(col::Orange, a * 0.8f));
        else dl->AddRect(b0, b1, Alpha(r.state == 1 ? col::Orange : col::Muted, a), 0.f, 0, L.H * 0.002f);
        y += Wrapped(dl, Font::Body, ImVec2(x + box * 2.f, y), Alpha(c, a), r.text.c_str(), w - box * 2.f) + L.H * 0.014f;
    }
    if (!d.brief.empty())  // Brief 2026-11-07: LP1's own PDA mission text
        Wrapped(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.085f - briefH), Alpha(col::IceDim, a), d.brief.c_str(), w);
    if (!d.note.empty()) Wrapped(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.07f), Alpha(col::Muted, a), d.note.c_str(), w);
}

void ChallengesPanel(ImDrawList* dl, float x, float y, float w, float a, const InputFrame& in) {
    Heading(dl, x, y, "CHALLENGES", a);
    y += L.H * 0.08f;
    auto ch = ChallengesNow();
    if (ch.empty()) { Text(dl, Font::Body, ImVec2(x, y), Alpha(col::Muted, a), "No challenges (LPCChallenges.ini)."); return; }
    float rowH = L.H * 0.105f;
    int visible = (int)((L.bottom - L.H * 0.05f - y) / rowH);
    if (visible < 1) visible = 1;
    int maxTop = (int)ch.size() - visible;
    if (maxTop < 0) maxTop = 0;
    if (in.wheel != 0.f && Inside(in, ImVec2(x, y), ImVec2(x + w, L.bottom))) g_scroll -= in.wheel;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxTop) g_scroll = (float)maxTop;
    int top = (int)g_scroll;
    for (int i = top; i < (int)ch.size() && i < top + visible; i++) {
        const Challenge& c = ch[i];
        float ry = y + (i - top) * rowH;
        const char* state = c.doneNow ? "DONE" : c.failed ? "MISSED" : "";
        float sw = *state ? TextWidth(Font::Small, state) + L.H * 0.01f : 0.f;
        Text(dl, Font::Body, ImVec2(x, ry), Alpha(c.doneNow ? col::OrangeText : col::Ice, a), Fit(Font::Body, c.name, w - sw).c_str());
        if (*state) RightText(dl, Font::Small, x + w, ry + L.H * 0.004f, Alpha(c.doneNow ? col::Orange : col::Muted, a), state);
        Text(dl, Font::Small, ImVec2(x, ry + L.H * 0.034f), Alpha(col::IceDim, a), Fit(Font::Small, c.text, w).c_str());
        // progress bar
        float by = ry + L.H * 0.07f, bw = w * 0.6f;
        float p = 0.f;
        char pt[64];
        if (c.type == "nodeaths") { p = c.failed ? 0.f : 1.f; sprintf_s(pt, "%s", c.failed ? "died this chapter" : "no deaths so far"); }
        else if (c.type == "time") {
            p = c.failed ? 1.f : (c.value > 0 ? fminf(1.f, c.progress / (float)c.value) : 0.f);
            sprintf_s(pt, "%d of %d min", c.progress, c.value);
        } else { p = c.target > 0 ? fminf(1.f, c.progress / (float)c.target) : 0.f; sprintf_s(pt, "%d / %d", c.progress, c.target); }
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw, by + L.H * 0.006f), Alpha(col::SteelEdge, a));
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw * p, by + L.H * 0.006f), Alpha(c.failed && c.type != "time" ? col::Muted : col::Orange, a));
        Text(dl, Font::Small, ImVec2(x + bw + L.H * 0.015f, by - FontSize(Font::Small) * 0.45f), Alpha(col::IceDim, a), pt);
        char tim[48];
        sprintf_s(tim, c.timesDone == 1 ? "done once" : "done %d times", c.timesDone);
        if (c.timesDone > 0) RightText(dl, Font::Small, x + w, by - FontSize(Font::Small) * 0.45f, Alpha(col::Muted, a), tim);
    }
    if ((int)ch.size() > visible) {
        char b[48];
        sprintf_s(b, "%d-%d of %d  (wheel to scroll)", top + 1, (std::min)(top + visible, (int)ch.size()), (int)ch.size());
        Text(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.04f), Alpha(col::Muted, a), b);
    }
}

void StatsPanel(ImDrawList* dl, float x, float y, float w, float a) {
    Heading(dl, x, y, "STATS", a);
    StatsSnapshot s = StatsNow();
    y += L.H * 0.08f;
    bool both = w > L.H * 0.85f;
    float c1 = x + w * (both ? 0.72f : 0.95f), c2 = x + w;
    const StatLine* cols[2] = {&s.chapter, &s.lifetime};
    if (!both) cols[0] = g_statsLifetime ? &s.lifetime : &s.chapter;
    if (both) {
        RightText(dl, Font::Small, c1, y, Alpha(col::OrangeText, a), "THIS CHAPTER");
        RightText(dl, Font::Small, c2, y, Alpha(col::OrangeText, a), "LIFETIME");
    } else {
        RightText(dl, Font::Small, c1, y, Alpha(col::OrangeText, a), g_statsLifetime ? "< LIFETIME >" : "< THIS CHAPTER >");
    }
    y += L.H * 0.04f;
    struct R { const char* label; std::string v[2]; };
    auto num = [](int v) { char b[16]; sprintf_s(b, "%d", v); return std::string(b); };
    auto rows = [&](const StatLine& l, int k, R* r) {
        r[0].v[k] = Clock(l.seconds);
        r[1].v[k] = num(l.kills);
        r[2].v[k] = num(l.killsHm);
        r[3].v[k] = num(l.killsAk);
        r[4].v[k] = num(l.killsVs);
        r[5].v[k] = num(l.killsInVs);
        r[6].v[k] = num(l.deaths);
        r[7].v[k] = num(l.posts);
        r[8].v[k] = Clock(l.vsSeconds);
        r[9].v[k] = num((int)l.tengCollected);
        r[10].v[k] = "not tracked yet";
    };
    R r[11] = {{"Time played"}, {"Kills"}, {"   Humans"}, {"   Akrid"}, {"   Vital Suits"}, {"Kills from a Vital Suit"},
               {"Deaths"}, {"Data posts started"}, {"Time in a Vital Suit"}, {"T-ENG collected"}, {"Accuracy"}};
    rows(*cols[0], 0, r);
    if (both) rows(*cols[1], 1, r);
    float rh = L.H * 0.036f;
    for (int i = 0; i < 11; i++) {
        float ry = y + i * rh;
        if (i % 2 == 0) dl->AddRectFilled(ImVec2(x - L.H * 0.008f, ry - L.H * 0.004f), ImVec2(x + w, ry + rh - L.H * 0.004f), Alpha(WithA(col::Stripe, 10), a));
        Text(dl, Font::Small, ImVec2(x, ry), Alpha(r[i].label[0] == ' ' ? col::IceDim : col::Ice, a), r[i].label);
        RightText(dl, Font::Small, c1, ry, Alpha(col::Ice, a), r[i].v[0].c_str());
        if (both) RightText(dl, Font::Small, c2, ry, Alpha(col::IceDim, a), r[i].v[1].c_str());
    }
    y += 11 * rh + L.H * 0.025f;
    if (s.lp2.ok && y < L.bottom - L.H * 0.1f) {
        Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "LP2'S OWN COUNT (THIS AREA, YOU)");
        y += L.H * 0.035f;
        char b[256];
        sprintf_s(b, "Akrid %d + %d   Humans %d   Vital Suits %d   GJ %.0f   T-ENG got %.0f   time %s   retries %d",
                  s.lp2.killAkS, s.lp2.killAkM, s.lp2.killHm, s.lp2.killVs, s.lp2.gjPoint, s.lp2.getEnergy,
                  Clock(s.lp2.missionTimer / 30.f).c_str(), s.lp2.retry);
        Wrapped(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), b, w);
    }
    Text(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.04f), Alpha(col::Muted, a),
         Fit(Font::Small, both ? "Saved in LPCStats.ini for " + s.player + "." : "LEFT / RIGHT: this chapter / lifetime.", w).c_str());
}

void ScoreboardPanel(ImDrawList* dl, float x, float y, float w, float a) {
    Heading(dl, x, y, "SCOREBOARD", a);
    StatsSnapshot s = StatsNow();
    y += L.H * 0.08f;
    float cK = x + w * 0.50f, cD = x + w * 0.64f, cM = x + w * 0.82f, cS = x + w;  // + DAMAGE (Chris)
    Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "PLAYER");
    RightText(dl, Font::Small, cK, y, Alpha(col::OrangeText, a), "KILLS");
    RightText(dl, Font::Small, cD, y, Alpha(col::OrangeText, a), "DEATHS");
    RightText(dl, Font::Small, cM, y, Alpha(col::OrangeText, a), "DAMAGE");
    RightText(dl, Font::Small, cS, y, Alpha(col::OrangeText, a), "SCORE");
    y += L.H * 0.04f;
    auto rows = s.party;
    std::stable_sort(rows.begin(), rows.end(), [](const PartyRow& p, const PartyRow& q) { return p.score > q.score; });
    float rh = L.H * 0.06f;
    int tk = 0, td = 0, ts = 0, tm = 0;
    for (auto& r : rows) {
        if (y > L.bottom - L.H * 0.14f) break;
        ImVec2 p0(x - L.H * 0.01f, y - L.H * 0.008f), p1(x + w, y + rh - L.H * 0.014f);
        SkinTableRow(dl, p0, p1, r.you ? WithA(col::Orange, 55) : WithA(col::RowFill, 170), a, r.you, L.H * 0.005f);
        std::string n = r.name + (r.present ? "" : "  (left)");
        Text(dl, Font::Body, ImVec2(x, y), Alpha(r.you ? col::OrangeText : col::Ice, a), Fit(Font::Body, n, cK - x - w * 0.10f).c_str());
        char b[16];
        sprintf_s(b, "%d", r.kills); RightText(dl, Font::Body, cK, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.deaths); RightText(dl, Font::Body, cD, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.damage); RightText(dl, Font::Body, cM, y, Alpha(col::Ice, a), b);
        sprintf_s(b, "%d", r.score); RightText(dl, Font::Body, cS - L.H * 0.01f, y, Alpha(col::Ice, a), b);
        tk += r.kills; td += r.deaths; ts += r.score; tm += r.damage;
        y += rh;
    }
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + L.H * 0.002f), Alpha(col::SteelEdge, a));
    y += L.H * 0.012f;
    char b[16];
    Text(dl, Font::Body, ImVec2(x, y), Alpha(col::IceDim, a), "SQUAD");
    sprintf_s(b, "%d", tk); RightText(dl, Font::Body, cK, y, Alpha(col::IceDim, a), b);
    sprintf_s(b, "%d", td); RightText(dl, Font::Body, cD, y, Alpha(col::IceDim, a), b);
    sprintf_s(b, "%d", tm); RightText(dl, Font::Body, cM, y, Alpha(col::IceDim, a), b);
    sprintf_s(b, "%d", ts); RightText(dl, Font::Body, cS - L.H * 0.01f, y, Alpha(col::IceDim, a), b);
    Wrapped(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.07f), Alpha(col::Muted, a),
            "This chapter. Kills and damage count for whoever landed the hit. Score: 100 a kill, 1 per 10 damage, 300 a data post, -50 a death.", w);
}

void HintsPanel(ImDrawList* dl, float x, float y, float w, float a, const InputFrame& in) {
    Heading(dl, x, y, "HINTS", a);
    y += L.H * 0.08f;
    std::vector<HintRec> log;
    { std::lock_guard<std::mutex> l(g_hintLock); log = g_hintLog; }
    if (log.empty()) {
        Wrapped(dl, Font::Body, ImVec2(x, y), Alpha(col::Muted, a), "No hints yet. LP2's message posts show up here once you read them.", w);
        return;
    }
    bool kb = KeyboardGlyphs();
    if (in.wheel != 0.f && Inside(in, ImVec2(x, y), ImVec2(x + w, L.bottom))) g_scroll -= in.wheel;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > (float)log.size() - 1) g_scroll = (float)log.size() - 1;
    for (int i = (int)g_scroll; i < (int)log.size(); i++) {
        if (y > L.bottom - L.H * 0.08f) {
            Text(dl, Font::Small, ImVec2(x, L.bottom - L.H * 0.04f), Alpha(col::Muted, a), "More below (wheel to scroll)");
            break;
        }
        Text(dl, Font::Body, ImVec2(x, y), Alpha(i == 0 ? col::OrangeText : col::Ice, a), Fit(Font::Body, log[i].title, w).c_str());
        y += FontSize(Font::Body) * 1.3f;
        y += FlowText(dl, Font::Small, x, y, w, Alpha(col::IceDim, a), log[i].body, kb, a, 4) + L.H * 0.022f;
    }
}

// settings rows: LP2 / our shared ones (ui_menu.cpp), then TUTORIAL HINTS ([UI] Hints)
const char* kHintModes[] = {"On", "Off", "Only new ones"};
const char* RowLabel(int i) { return i < SettingsRows() ? SettingsLabel(i) : "TUTORIAL HINTS"; }
const char* RowHelp(int i) {
    return i < SettingsRows() ? SettingsHelp(i)
                              : "LP2's message posts as a small card at the side; the game keeps running. Only new ones: "
                                "posts you have read before stay quiet. Every hint is kept under HINTS in this menu.";
}
void RowValue(int i, char* v, size_t n) {
    if (i < SettingsRows()) SettingsValue(i, v, n);
    else sprintf_s(v, n, "%s", g_hintsOn ? kHintModes[g_hintMode] : "LP2's own");
}
void RowStep(int i, int d, bool accept = false) {
    if (i < SettingsRows()) { if (!accept || SettingsIsToggle(i)) SettingsStep(i, d); return; }
    if (!g_hintsOn) return;
    g_hintMode = (g_hintMode + (d < 0 ? 2 : 1)) % 3;
    IniWrite(L"UI", L"Hints", g_hintMode == 0 ? "On" : g_hintMode == 1 ? "Off" : "New");
}

// Keys 2026-11-02: the settings pages (ui_setpages.cpp, the same as the main menu's: tabs Q / E or LB / RB, KEYBINDS
// page); our TUTORIAL HINTS row moved to its GAMEPLAY page (IngameHintsRow* below).
void SettingsPanel(ImDrawList* dl, float x, float y, float w, float a, const InputFrame& in, unsigned* nav) {
    Heading(dl, x, y, "SETTINGS", a);
    bool busy = SettingsPagesBusy();
    if (SettingsPagesFrame(dl, in, nav, a, ImGui::GetIO().DeltaTime, L.H, x, y + L.H * 0.075f, w, L.bottom, -1.f, 0.f, 0.f,
                           g_focus == 1))
        g_focus = 1;
    if (busy || SettingsPagesBusy()) *nav &= ~NavBack;  // Esc / B cancelled a rebind: stay here
}
// Menus 2026-11-28: the host rules mid-game (the lobby's MODIFIERS rows; guests: the host's, read-only)
void ModifiersPagePanel(ImDrawList* dl, float x, float y, float w, float a, const InputFrame& in, unsigned* nav) {
    bool ro = false;
    PauseRulesShown(&ro);
    Heading(dl, x, y, ro ? "MODIFIERS  -  HOST'S RULES" : "MODIFIERS  -  HOST RULES", a);
    if (PauseRulesFrame(dl, in, nav, a, ImGui::GetIO().DeltaTime, x, y + L.H * 0.085f, w, L.bottom, L.H, g_focus == 1))
        g_focus = 1;
}
const char* ActionHelp(int row, bool* can, std::string* why) {
    *can = true;
    bool online = Online();
    bool lp1 = Lp1Stage();
    switch (row) {
        case RRestartCp:
            if (online) { *can = false; *why = "Only the host can restart (co-op restarts come with the Steam session work)."; }
            return lp1 ? (Lp1MissionOn() ? "Back to your last LP1 checkpoint (continue point). Your stats this chapter stay."
                                         : "Starts this LP1 stage again (LP1 checkpoints come with the mission runtime).")
                       : "Starts this area again: LP2's checkpoints are the areas of a chapter. Your stats this chapter stay.";
        case RRestartMission:
            if (online) { *can = false; *why = "Only the host can restart."; }
            return lp1 ? "Starts this LP1 stage from the beginning. This chapter's stats start over."
                       : "Starts the whole chapter again from its first area. This chapter's stats start over.";
        case RQuit:
            return "Back to the main menu. Progress since the last checkpoint is lost; your stats are kept.";
    }
    return "";
}

void ConfirmPanel(ImDrawList* dl, float x, float y, float w, float a, const InputFrame& in, unsigned nav) {
    Heading(dl, x, y, kRowName[g_confirm], a);
    y += L.H * 0.085f;
    bool can;
    std::string why;
    const char* help = ActionHelp(g_confirm, &can, &why);
    y += Wrapped(dl, Font::Body, ImVec2(x, y), Alpha(col::Ice, a), help, w) + L.H * 0.03f;
    if (!can) {
        Wrapped(dl, Font::Body, ImVec2(x, y), Alpha(col::OrangeText, a), why.c_str(), w);
        return;
    }
    const char* opts[] = {g_confirm == RQuit ? "QUIT" : "RESTART", "CANCEL"};
    if (nav & (NavLeft | NavRight)) g_confirmSel ^= 1;
    float bx = x;
    for (int i = 0; i < 2; i++) {
        float bw = fmaxf(L.H * 0.17f, TextWidth(Font::Body, opts[i]) + L.H * 0.05f), bh = L.H * 0.055f;
        ImVec2 b0(bx, y), b1(bx + bw, y + bh);
        bool hov = Inside(in, b0, b1);
        if (hov && in.mouseMoved) g_confirmSel = i;
        bool sel = g_confirmSel == i;
        SkinButton(dl, b0, b1, sel ? WithA(col::Orange, 70) : WithA(col::RowFill, 200), sel ? col::Orange : col::SteelEdge, a, sel);
        float tw = TextWidth(Font::Body, opts[i]);
        Text(dl, Font::Body, ImVec2(bx + (bw - tw) * 0.5f, y + (bh - FontSize(Font::Body)) * 0.5f), Alpha(sel ? col::SelText : col::Ice, a), opts[i]);
        if (hov && in.click) { g_confirmSel = i; nav |= NavAccept; }
        bx += bw + L.H * 0.02f;
    }
    if (nav & NavAccept) {
        if (g_confirmSel == 0) {
            int act = g_confirm == RRestartCp ? 2 : g_confirm == RRestartMission ? 3 : 4;
            g_action = act;
            Log("ingame: %s confirmed", kRowName[g_confirm]);
            Close(kRowName[g_confirm], true);  // the game thread unpauses, then restarts / quits
        } else {
            g_confirm = -1;
        }
        InputReset();
    }
}

void Hints(ImDrawList* dl, const InputFrame& in, float a) {
    struct H { const char* k; const char* l; };
    H kb[] = {{"ENTER", "Select"}, {"ESC", g_focus || g_confirm >= 0 ? "Back" : "Resume"}, {"ARROWS", "Move"}, {"CLICK", "Edit value"}, {"F", "Hold: full-screen HUD"}};
    H pd[] = {{"A", "Select"}, {"B", g_focus || g_confirm >= 0 ? "Back" : "Resume"}, {"D-PAD", "Move"}, {"Y", "Hold: full-screen HUD"}, {"", ""}};
    int nh = 3;
    // Menus 2026-11-28: value pages (SETTINGS, MODIFIERS): Left / Right change the highlighted value; a click edits a row
    // (then the wheel changes it); while editing, how to finish
    bool values = g_confirm < 0 && (g_sel == RSettings || g_sel == RModifiers);
    if (values) { kb[2].l = "Move / Change"; pd[2].l = "Move / Change"; nh = in.pad ? 3 : 4; }
    if (values && g_sel == RSettings && SettingsPagesOnHud()) nh = in.pad ? 4 : 5;   // HudScale2: the full-screen preview
    if (ValueEditingNow()) {
        kb[0] = {"ENTER", "Done"}; kb[1] = {"ESC", "Done"}; kb[2] = {"WHEEL", "Change"}; kb[3] = {"< >", "Change"};
        pd[0] = {"A", "Done"}; pd[1] = {"B", "Done"}; pd[2] = {"D-PAD", "Change"};
        nh = in.pad ? 3 : 4;
    }
    H* h = in.pad ? pd : kb;
    float x = L.colX, y = L.H * 0.92f, pad = L.H * 0.006f, fs = FontSize(Font::Small);
    for (int i = 0; i < nh; i++) {
        float kw = TextWidth(Font::Small, h[i].k) + pad * 2.f;
        dl->AddRect(ImVec2(x, y - pad * 0.5f), ImVec2(x + kw, y + fs + pad * 0.5f), Alpha(col::IceDim, a * 0.8f), L.H * 0.003f);
        Text(dl, Font::Small, ImVec2(x + pad, y), Alpha(col::Ice, a), h[i].k);
        float lw = Text(dl, Font::Small, ImVec2(x + kw + pad * 1.5f, y), Alpha(col::IceDim, a), h[i].l);
        x += kw + pad * 1.5f + lw + L.H * 0.03f;
    }
}

}  // namespace

// Keys 2026-11-02: the TUTORIAL HINTS row of the settings pages (GAMEPLAY)
bool IngameHintsRowAvailable() { return g_hintsOn; }
void IngameHintsRowValue(char* out, size_t n) { RowValue(SettingsRows(), out, n); }
void IngameHintsRowStep(int d) { RowStep(SettingsRows(), d); }

// ---------------------------------------------------------------- mission failed (Halo style, over LP2's aGameOver)
namespace {
const char* kFailRow[3] = {"RESTART CHECKPOINT", "RESTART MISSION", "QUIT TO MENU"};
void FailFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    ComputeLay(W, H);
    g_failT += dt;
    float a = fminf(1.f, g_failT * 2.5f);
    unsigned nav = in.nav;
    if (g_failRelease) {  // the fire / jump key held when you died must not pick an action
        if (in.held & (NavAccept | NavBack)) nav &= ~(NavAccept | NavBack);
        else g_failRelease = false;
    }
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::PauseVeil, (int)(170 * a)));
    float cx = W * 0.5f, y = H * 0.30f;
    const char* head = "MISSION FAILED";
    float tr = FontSize(Font::Title) * 0.16f;
    Text(dl, Font::Title, ImVec2(cx - TextWidth(Font::Title, head, tr) * 0.5f, y), Alpha(col::Ice, a), head, tr);
    y += FontSize(Font::Title) * 1.35f;
    dl->AddRectFilled(ImVec2(cx - H * 0.12f, y), ImVec2(cx + H * 0.12f, y + H * 0.004f), Alpha(col::Orange, a));
    y += H * 0.03f;
    std::string cause = Fit(Font::Body, g_failCause, H * 1.2f);
    Text(dl, Font::Body, ImVec2(cx - TextWidth(Font::Body, cause.c_str()) * 0.5f, y), Alpha(col::IceDim, a), cause.c_str());
    y += H * 0.08f;
    float bw = H * 0.46f, bh = H * 0.055f, bx = cx - bw * 0.5f;
    if (g_failBusy) {
        const char* t = g_failSel == 2 ? "LEAVING..." : "RESTARTING...";
        Text(dl, Font::Item, ImVec2(cx - TextWidth(Font::Item, t, tr * 0.5f) * 0.5f, y), Alpha(col::OrangeText, a), t, tr * 0.5f);
        float ang = g_failT * 6.f, r = H * 0.012f;
        dl->PathArcTo(ImVec2(cx, y + H * 0.09f), r, ang, ang + 4.2f, 16);
        dl->PathStroke(Alpha(col::Orange, a), 0, H * 0.003f);
        return;
    }
    bool online = Online();
    if (nav & NavUp) g_failSel = (g_failSel + 2) % 3;
    if (nav & NavDown) g_failSel = (g_failSel + 1) % 3;
    bool accept = (nav & NavAccept) != 0;
    for (int i = 0; i < 3; i++) {
        ImVec2 b0(bx, y + i * (bh + H * 0.012f)), b1(bx + bw, b0.y + bh);
        bool hov = Inside(in, b0, b1);
        if (hov && in.mouseMoved) g_failSel = i;
        if (hov && in.click) { g_failSel = i; accept = true; }
        bool sel = g_failSel == i, can = i == 2 || !online;
        SkinButton(dl, b0, b1, sel ? WithA(col::Orange, 70) : WithA(col::RowFillDark, 210), sel ? col::Orange : col::SteelEdge, a, sel, H * 0.006f);
        float tw = TextWidth(Font::Body, kFailRow[i], FontSize(Font::Body) * 0.06f);
        Text(dl, Font::Body, ImVec2(cx - tw * 0.5f, b0.y + (bh - FontSize(Font::Body)) * 0.5f),
             Alpha(!can ? col::Muted : sel ? col::SelText : col::Ice, a), kFailRow[i], FontSize(Font::Body) * 0.06f);
    }
    y += 3 * (bh + H * 0.012f) + H * 0.02f;
    const char* sub = online ? "Only the host can restart in co-op." : g_failSel == 0 ? "Back to the last checkpoint. Your stats stay."
                    : g_failSel == 1 ? "The whole mission from its start. This chapter's stats start over." : "Back to the main menu.";
    Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, sub) * 0.5f, y), Alpha(col::Muted, a), sub);
    const char* hint = in.pad ? "A  select     D-PAD  move" : "ENTER  select     ARROWS  move";
    Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, hint) * 0.5f, H * 0.9f), Alpha(col::IceDim, a), hint);
    if (accept && (g_failSel == 2 || !online)) {
        g_failBusy = true;
        g_action = g_failSel == 0 ? 2 : g_failSel == 1 ? 3 : 4;
        Log("ingame: mission failed -> %s", kFailRow[g_failSel]);
        InputReset();
    }
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
}
// ---------------------------------------------------------------- Forge9 2026-12-22: Construct's own pause menu
// In the Construct mode the pause menu is the editor's: RESUME, SAVE, LOAD, MAP SETTINGS, SETTINGS, CHANGE MAP, LEAVE
// TO MAIN MENU. Esc / Start in the editor (with nothing open) or in a play-test opens it. Leaving with unsaved changes
// asks first (save / leave without saving: they stay in the map's auto-save / stay).
enum ConRow { CResume, CSave, CSaveNew, CRename, CLoad, CMapSettings, CSettings, CChangeMap, CLeave, CCount };
const char* kConRow[CCount] = {"RESUME", "SAVE", "SAVE AS NEW", "RENAME", "LOAD", "MAP SETTINGS", "SETTINGS", "CHANGE MAP", "LEAVE TO MAIN MENU"};
int g_conNameKind;       // the name box is up for: 1 SAVE AS NEW, 2 RENAME
int g_conSel;
int g_conAsk = -1;       // the row whose unsaved-work question is up (CChangeMap / CLeave), -1 none
int g_conAskSel;
float g_conAskT;
const char* ConRowHelp(int r) {
    switch (r) {
        case CResume: return "Back to the map.";
        case CSave: return "Save this layout (Ctrl+S in the editor).";
        case CSaveNew: return "Save what you have as a new layout under a new name. The one you opened stays as it was saved.";
        case CRename: return "Give this layout another name.";
        case CLoad: return "Go back to this layout's saved version (Ctrl+O). Unsaved changes ask first.";
        case CMapSettings: return "Game speed, gravity, weather, fog, MISSION on / off, level pickups, auto-save (M in the editor).";
        case CSettings: return "Your own settings: controls, camera, display, audio.";
        case CChangeMap: return "Back to CONSTRUCT's map screen. Unsaved changes ask first.";
        case CLeave: return "Back to the main menu. Unsaved changes ask first.";
    }
    return "";
}
void ConstructPauseFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    ComputeLay(W, H);
    g_appear = Approach(g_appear, 1.f, 9.f, dt);
    float a = g_appear;
    unsigned nav = in.nav;
    if (in.rclick) nav |= NavBack;
    if (g_needRelease) {
        if (in.held & (NavBack | NavAccept | NavTab)) nav &= ~(NavBack | NavAccept | NavTab);
        else g_needRelease = false;
    }
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, (int)(110 * a)));
    {   // Forge9 12-23: a solid backing behind the list (the player and blocks showed through), then a fade
        float solid = L.colX + L.colW + H * 0.03f, sw = solid + H * 0.2f;
        ImU32 dk = WithA(col::Shade, (int)(195 * a)), cl = WithA(col::Shade, 0);
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(solid, H), dk);
        dl->AddRectFilledMultiColor(ImVec2(solid, 0), ImVec2(sw, H), dk, cl, cl, dk);
    }
    SkinUnderlay(dl);
    float x = L.colX;
    Text(dl, Font::Title, ImVec2(x, L.top - L.H * 0.02f), Alpha(col::Ice, a), "CONSTRUCT", FontSize(Font::Title) * 0.08f);
    AccentLine(dl, ImVec2(x, L.top - L.H * 0.02f + FontSize(Font::Title) * 1.3f), L.H * 0.18f, a);
    std::string sub = "\"" + ConstructModeLayoutName() + "\"  -  " + ConstructModeMapLabel() + (ConstructModeUnsaved() ? "  -  unsaved changes" : "");
    Text(dl, Font::Small, ImVec2(x, L.top + L.H * 0.06f), Alpha(ConstructModeUnsaved() ? col::OrangeText : col::Muted, a), Fit(Font::Small, sub, L.colW).c_str());
    float rowH = L.H * 0.052f, y0 = L.top + L.H * 0.12f;
    auto rowY = [&](int i) { return y0 + i * rowH + (i >= CChangeMap ? rowH * 0.45f : 0.f); };
    bool asking = g_conAsk >= 0 || NameBoxIsOpen();
    if (!asking && g_focus == 0) {
        if (nav & NavUp) g_conSel = (g_conSel + CCount - 1) % CCount;
        if (nav & NavDown) g_conSel = (g_conSel + 1) % CCount;
    }
    bool accept = !asking && g_focus == 0 && (nav & NavAccept);
    int hovRow = -1;
    for (int i = 0; i < CCount; i++) {
        float ry = rowY(i);
        ImVec2 p0(x - L.H * 0.014f, ry - L.H * 0.008f), p1(x + L.colW, ry + rowH - L.H * 0.01f);
        bool hov = !asking && Inside(in, p0, p1);
        if (hov) hovRow = i;
        HitRow(HitPause, i, p0.x, p0.y, p1.x, p1.y, 0, 0, -1, -1);
        if (hov && in.click) { g_conSel = i; g_focus = 0; accept = true; }
    }
    if (hovRow >= 0 && hovRow != g_conSel) {
        float hy = rowY(hovRow) - L.H * 0.008f;
        SkinRowHover(dl, ImVec2(x - L.H * 0.014f, hy), ImVec2(x + L.colW, hy + rowH - L.H * 0.002f), a);
    }
    if (g_barY < 0.f) g_barY = rowY(g_conSel);
    g_barY = Approach(g_barY, rowY(g_conSel), TN(NumBarSpeed), dt);
    SkinRowSel(dl, ImVec2(x - L.H * 0.014f, g_barY - L.H * 0.008f), ImVec2(x + L.colW, g_barY - L.H * 0.008f + rowH - L.H * 0.002f),
               x - L.H * 0.02f, x - L.H * 0.014f, WithA(col::Orange, g_focus ? 30 : 60), a, !g_focus);
    for (int i = 0; i < CCount; i++)
        Text(dl, Font::Body, ImVec2(x, rowY(i)), Alpha(i == g_conSel ? col::SelText : col::Ice, a), Fit(Font::Body, kConRow[i], L.colW - L.H * 0.02f).c_str(),
             FontSize(Font::Body) * 0.06f);
    if (accept) {
        nav &= ~NavAccept;
        switch (g_conSel) {
            case CResume: Close("Resume"); return;
            case CSave: ConstructModeRequest(1); Close("Construct: save"); return;
            case CSaveNew: case CRename: {
                g_conNameKind = g_conSel == CSaveNew ? 1 : 2;
                std::string cur = ConstructModeLayoutName();
                std::vector<std::string> sug;
                if (g_conNameKind == 1) sug = {cur + " 2", cur + " copy"};
                NameBoxOpen(g_conNameKind == 1 ? "SAVE AS A NEW LAYOUT" : "RENAME LAYOUT", g_conNameKind == 1 ? cur + " 2" : cur, sug, {});
                InputReset();
                break;
            }
            case CLoad: ConstructModeRequest(2); Close("Construct: load"); return;
            case CMapSettings: ConstructModeRequest(3); Close("Construct: map settings"); return;
            case CSettings: g_focus = 1; InputReset(); break;
            case CChangeMap: case CLeave:
                if (ConstructModeUnsaved()) { g_conAsk = g_conSel; g_conAskSel = 0; g_conAskT = 0.f; InputReset(); }
                else { ConstructModeLeave(false, g_conSel == CChangeMap); Close("Construct: leave", true); return; }
                break;
        }
    }
    float px = L.conX, pw = L.conW;
    PanelFocus(dl, ImVec2(px - L.H * 0.03f, L.top - L.H * 0.03f), ImVec2(px + pw + L.H * 0.02f, L.bottom + L.H * 0.01f), a, g_focus == 1);
    float cx = px, cw = pw - L.H * 0.02f, cy = L.top;
    if (g_conSel == CSettings) SettingsPanel(dl, cx, cy, cw, a, in, &nav);
    else {
        Heading(dl, cx, cy, kConRow[g_conSel], a);
        float yy = cy + L.H * 0.085f;
        yy += Wrapped(dl, Font::Body, ImVec2(cx, yy), Alpha(col::Ice, a), ConRowHelp(g_conSel), cw) + L.H * 0.02f;
        Wrapped(dl, Font::Small, ImVec2(cx, yy), Alpha(col::Muted, a), "Press ENTER / A to choose.", cw);
    }
    if (NameBoxIsOpen()) {   // SAVE AS NEW / RENAME: the name box; the game thread saves / renames (unique names there)
        std::string name;
        int r = NameBoxFrame(dl, W, H, dt, in, &name);
        if (r == 1) { ConstructModeNameOp(g_conNameKind, name); Close(g_conNameKind == 1 ? "Construct: save as new" : "Construct: rename"); return; }
        return;
    }
    if (asking) {   // Back cancels; YES saves first; NO leaves (the changes stay in the map's auto-save)
        g_conAskT += dt;
        unsigned an = nav;
        bool cancel = (an & NavBack) != 0;
        an &= ~NavBack;
        std::string q = "You have unsaved changes in \"" + ConstructModeLayoutName() + "\".\nSave them before you go?\n(NO keeps them in the layout's auto-save; ESC / B stays)";
        int ans = cancel ? 0 : ConfirmBox(dl, W, H, fminf(1.f, g_conAskT * 5.f), g_conAskT, q, 1, &g_conAskSel, in, an);
        if (cancel) { g_conAsk = -1; InputReset(); return; }
        if (ans) {
            bool toMap = g_conAsk == CChangeMap;
            g_conAsk = -1;
            ConstructModeLeave(ans == 1, toMap);
            Close("Construct: leave", true);
            return;
        }
        return;
    }
    if (nav & NavBack) {
        if (g_focus) g_focus = 0;
        else { Close("Back"); return; }
        InputReset();
    }
    Hints(dl, in, a);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
        dl->AddTriangle(p[0], p[1], p[2], WithA(col::Outline, 230), H * 0.0015f);
    }
}
}  // namespace

// ---------------------------------------------------------------- frame (Present thread)
void IngameFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    if (g_failed) { FailFrame(dl, W, H, dt, in); return; }
    if (!g_open) {  // closing: wait until the key that closed us is let go, so the game doesn't see it
        if (!(in.held & (NavBack | NavAccept | NavTab))) g_closing = false;
        return;
    }
    if (!InAreaScene() && g_action == 0) { Close("left gameplay"); return; }
    if (ConstructModeActive()) { ConstructPauseFrame(dl, W, H, dt, in); return; }   // Forge9
    ComputeLay(W, H);
    if (g_sel == RSettings && g_confirm < 0 && SettingsPagesPeek(in)) { HudPeekFrame(dl, W, H, dt, false, in); return; }   // HudScale2
    g_appear = Approach(g_appear, 1.f, 9.f, dt);
    float a = g_appear;
    unsigned nav = in.nav;
    if (in.rclick) nav |= NavBack;
    if (g_needRelease) {
        if (in.held & (NavBack | NavAccept | NavTab)) nav &= ~(NavBack | NavAccept | NavTab);
        else g_needRelease = false;
    }
    // veil over the paused scene (darker on the side the panels are on)
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, (int)(110 * a)));
    float sh = L.wide ? (W - H * 16.f / 9.f) * 0.5f : W * 0.55f;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(sh, H), WithA(col::Shade, (int)(150 * a)), WithA(col::Shade, 0),
                                WithA(col::Shade, 0), WithA(col::Shade, (int)(150 * a)));
    if (L.wide)
        dl->AddRectFilledMultiColor(ImVec2(W - sh, 0), ImVec2(W, H), WithA(col::Shade, 0), WithA(col::Shade, (int)(150 * a)),
                                    WithA(col::Shade, (int)(150 * a)), WithA(col::Shade, 0));
    SkinUnderlay(dl);  // MenuTheme2: Lost Planet's grid veil and orbit arc

    // left column: title and rows
    float x = L.colX;
    Text(dl, Font::Title, ImVec2(x, L.top - L.H * 0.02f), Alpha(col::Ice, a), "PAUSED", FontSize(Font::Title) * 0.08f);
    AccentLine(dl, ImVec2(x, L.top - L.H * 0.02f + FontSize(Font::Title) * 1.3f), L.H * 0.18f, a);
    std::string sub = Online() ? "Co-op: the game keeps running" : "Solo: the game is paused";
    Text(dl, Font::Small, ImVec2(x, L.top + L.H * 0.06f), Alpha(col::Muted, a), Fit(Font::Small, sub, L.colW).c_str());
    float rowH = L.H * 0.052f, y0 = L.top + L.H * 0.12f;
    // Menus 2026-11-28: MODIFIERS shows only while the host rule CHANGE RULES MID-GAME is On
    bool modsShown = PauseRulesShown(nullptr);
    auto shown = [&](int i) { return i != RModifiers || modsShown; };
    auto slot = [&](int i) { int k = 0; for (int j = 0; j < i; j++) k += shown(j) ? 1 : 0; return k; };
    auto rowY = [&](int i) { return y0 + slot(i) * rowH + (i >= RRestartCp ? rowH * 0.45f : 0.f); };
    int sel = g_sel;
    if (!shown(sel)) { sel = RSettings; g_focus = 0; }
    if (g_confirm < 0 && g_focus == 0) {
        if (nav & NavUp) do sel = (sel + RCount - 1) % RCount; while (!shown(sel));
        if (nav & NavDown) do sel = (sel + 1) % RCount; while (!shown(sel));
        if (sel == RStats && (nav & (NavLeft | NavRight))) g_statsLifetime = !g_statsLifetime;
    }
    bool accept = g_confirm < 0 && g_focus == 0 && (nav & NavAccept);
    int hovRow = -1;
    for (int i = 0; i < RCount; i++) {
        if (!shown(i)) continue;
        float ry = rowY(i);
        ImVec2 p0(x - L.H * 0.014f, ry - L.H * 0.008f), p1(x + L.colW, ry + rowH - L.H * 0.01f);
        bool hov = g_confirm < 0 && Inside(in, p0, p1);
        // Menus 2026-11-28 (Chris: "press to be in the menu, so if I hover over something else it doesn't switch my
        // menus on me"): hovering only glows; a click opens the page (and on the open page's row: its action)
        if (hov) hovRow = i;
        HitRow(HitPause, i, p0.x, p0.y, p1.x, p1.y, 0, 0, -1, -1);
        if (hov && in.click) { bool was = sel == i; sel = i; g_focus = 0; accept = i != RStats || was; Log("ingame: clicked %s", kRowName[i]); }
    }
    if (sel != g_sel) { g_sel = sel; g_scroll = 0; if (sel == RModifiers) PauseRulesOpen(); }
    if (hovRow >= 0 && hovRow != sel) {
        float hy = rowY(hovRow) - L.H * 0.008f;
        SkinRowHover(dl, ImVec2(x - L.H * 0.014f, hy), ImVec2(x + L.colW, hy + rowH - L.H * 0.002f), a);
    }
    if (g_barY < 0.f) g_barY = rowY(sel);
    g_barY = Approach(g_barY, rowY(sel), TN(NumBarSpeed), dt);
    {
        float y0b = g_barY - L.H * 0.008f, hb = rowH - L.H * 0.002f;
        SkinRowSel(dl, ImVec2(x - L.H * 0.014f, y0b), ImVec2(x + L.colW, y0b + hb), x - L.H * 0.02f, x - L.H * 0.014f,
                   WithA(col::Orange, g_focus ? 30 : 60), a, !g_focus);
    }
    for (int i = 0; i < RCount; i++) {
        if (!shown(i)) continue;
        bool can = true;
        std::string why;
        if (i >= RRestartCp) ActionHelp(i, &can, &why);
        ImU32 c = !can ? col::Muted : i == sel ? col::SelText : col::Ice;
        Text(dl, Font::Body, ImVec2(x, rowY(i)), Alpha(c, a), Fit(Font::Body, kRowName[i], L.colW - L.H * 0.02f).c_str(),
             FontSize(Font::Body) * 0.06f);
    }
    if (accept) {
        switch (sel) {
            case RResume: Close("Resume"); return;
            case RSettings: g_focus = 1; InputReset(); break;
            case RModifiers: g_focus = 1; InputReset(); break;  // Menus 2026-11-28
            case RStats: g_statsLifetime = !g_statsLifetime; break;
            case RRestartCp: case RRestartMission: case RQuit: g_confirm = sel; g_confirmSel = 1; InputReset(); break;
            default: break;
        }
        nav &= ~NavAccept;
    }
    // content panel
    float px = L.conX, pw = L.conW;
    PanelFocus(dl, ImVec2(px - L.H * 0.03f, L.top - L.H * 0.03f), ImVec2(px + pw + L.H * 0.02f, L.bottom + L.H * 0.01f), a, g_focus == 1);
    float cx = px, cw = pw - L.H * 0.02f, cy = L.top;
    if (g_confirm >= 0) ConfirmPanel(dl, cx, cy, cw, a, in, nav);
    else switch (sel) {
        case RResume: case RObjectives: ObjectivesPanel(dl, cx, cy, cw, a); break;
        case RChallenges: ChallengesPanel(dl, cx, cy, cw, a, in); break;
        case RStats: StatsPanel(dl, cx, cy, cw, a); break;
        case RScoreboard: ScoreboardPanel(dl, cx, cy, cw, a); break;
        case RHints: HintsPanel(dl, cx, cy, cw, a, in); break;
        case RSettings: SettingsPanel(dl, cx, cy, cw, a, in, &nav); break;
        case RModifiers: ModifiersPagePanel(dl, cx, cy, cw, a, in, &nav); break;  // Menus 2026-11-28
        default: {
            bool can;
            std::string why;
            Heading(dl, cx, cy, kRowName[sel], a);
            float yy = cy + L.H * 0.085f;
            yy += Wrapped(dl, Font::Body, ImVec2(cx, yy), Alpha(col::Ice, a), ActionHelp(sel, &can, &why), cw) + L.H * 0.02f;
            Wrapped(dl, Font::Small, ImVec2(cx, yy), Alpha(can ? col::Muted : col::OrangeText, a), can ? "Press ENTER / A to choose." : why.c_str(), cw);
        }
    }
    if (nav & NavBack) {
        if (g_confirm >= 0) g_confirm = -1;
        else if (g_focus) g_focus = 0;
        else { Close("Back"); return; }
        InputReset();
    }
    Hints(dl, in, a);
    if (in.showCursor) {  // our cursor
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
        dl->AddTriangle(p[0], p[1], p[2], WithA(col::Outline, 230), H * 0.0015f);
    }
}

bool IngameCapturing() { return g_open || g_closing || g_failed; }

}  // namespace ui

using namespace ui;

// ---------------------------------------------------------------- hint card (Present thread; the game keeps input)
void IngameHintFrame(ImDrawList* dl, float W, float H, float dt) {
    static float shown, slide;
    if (g_hintNew.exchange(false)) { g_hintT = g_hintSecs; shown = 0.f; }
    if (g_hintT <= 0.f) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid == GetCurrentProcessId() && (GetAsyncKeyState(VK_BACK) & 0x8000) && g_hintT > 0.5f) g_hintT = 0.5f;  // hide
    g_hintT -= dt;
    shown += dt;
    HintRec h;
    { std::lock_guard<std::mutex> l(g_hintLock); h = g_hintCur; }
    float a = fminf(1.f, shown * 4.f) * fminf(1.f, g_hintT * 2.f);
    if (a <= 0.f) return;
    // HudScale2 2026-12-24: the card follows the HUD size (HudScale x Radio and messages): its width, padding and text
    float k = HudGroupScale(HgRadio);
    TextScaleScope textScale(k);
    float band = (W - H * 16.f / 9.f) * 0.5f, cw = H * 0.5f * k;
    float x = band >= cw + H * 0.08f ? band - cw - H * 0.04f : H * 0.05f;  // 32:9: in the left band, near the middle
    x -= (1.f - fminf(1.f, shown * 5.f)) * H * 0.03f;
    float y = H * 0.30f, pad = H * 0.02f * k, w = cw - pad * 2.f;
    bool kb = KeyboardGlyphs();
    // measure: header + title + up to 3 body lines + footer
    float th = FontSize(Font::Small) * 1.6f + FontSize(Font::Body) * 1.35f;
    float bh = FlowText(nullptr, Font::Small, 0, 0, w, 0, h.body, kb, 1.f, 3);
    float ch = pad + th + bh + FontSize(Font::Small) * 1.8f + pad;
    Panel(dl, ImVec2(x, y), ImVec2(x + cw, y + ch), a);
    float ty = y + pad;
    Text(dl, Font::Small, ImVec2(x + pad, ty), Alpha(col::Orange, a), "HINT", FontSize(Font::Small) * 0.2f);
    ty += FontSize(Font::Small) * 1.6f;
    Text(dl, Font::Body, ImVec2(x + pad, ty), Alpha(col::Ice, a), Fit(Font::Body, h.title, w).c_str());
    ty += FontSize(Font::Body) * 1.35f;
    ty += FlowText(dl, Font::Small, x + pad, ty, w, Alpha(col::IceDim, a), h.body, kb, a, 3);
    std::string foot = std::string(kb ? "BACKSPACE hide" : "hides by itself") + "   -   all hints: Start menu > HINTS";
    Text(dl, Font::Small, ImVec2(x + pad, ty + FontSize(Font::Small) * 0.4f), Alpha(col::Muted, a), Fit(Font::Small, foot, w).c_str());
    // timer line along the bottom edge
    float p = fmaxf(0.f, g_hintT / g_hintSecs);
    dl->AddRectFilled(ImVec2(x, y + ch - H * 0.003f), ImVec2(x + cw * p, y + ch), Alpha(col::Orange, a * 0.7f));
    (void)slide;
}
bool IngameHintVisible() { return g_hintsOn && (g_hintNew || g_hintT > 0.f); }

// ---------------------------------------------------------------- alert box (Present thread)
// The box itself, shared by LP2's alerts, LP2's game-close question and our main menu's Quit (ui_menu.cpp):
// centred steel panel, the text centred, YES / NO stacked (or OK, or a spinner), key hints inside, game dimmed.
// type: 1 two choices, 2 OK, 4 none. Returns 1 YES / OK, 2 NO, 0 nothing yet. *sel: 0 YES, 1 NO.
namespace ui {
int ConfirmBox(ImDrawList* dl, float W, float H, float a, float t, const std::string& text, int type, int* sel,
               const InputFrame& in, unsigned nav) {
    bool two = type == 1, none = type == 4;
    if (in.rclick) nav |= NavBack;
    if (t < 0.25f) nav = 0;  // the key that raised it (Alt+F4, Esc ...) is not an answer
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), WithA(col::Veil, (int)(150 * a)));
    SkinUnderlay(dl);
    float pw = fminf(H * 0.78f, W * 0.9f), cx = W * 0.5f, pad = H * 0.035f;
    float wrap = pw - pad * 2.f;
    float th = GetFont(Font::Body)->CalcTextSizeA(FontSize(Font::Body), FLT_MAX, wrap, text.c_str()).y;
    float bh = H * 0.055f, gap = H * 0.012f;
    int nb = none ? 0 : two ? 2 : 1;
    float ph = pad + th + H * 0.035f + nb * (bh + gap) + (none ? H * 0.04f : H * 0.05f) + pad;  // + key hints inside
    float x0 = cx - pw * 0.5f, y0 = H * 0.5f - ph * 0.5f;
    PanelFocus(dl, ImVec2(x0, y0), ImVec2(x0 + pw, y0 + ph), a, true);  // the alert box has the focus
    float y = y0 + pad;
    {  // centred lines (AddText wraps left-aligned: draw line by line)
        ImFont* f = GetFont(Font::Body);
        float fs = FontSize(Font::Body);
        const char* s = text.c_str();
        const char* end = s + text.size();
        while (s < end) {
            const char* e = f->CalcWordWrapPositionA(fs / f->FontSize, s, end, wrap);
            if (e == s) e = s + 1;
            std::string line(s, e);
            while (!line.empty() && line.back() == ' ') line.pop_back();
            float lw = TextWidth(Font::Body, line.c_str());
            dl->AddText(f, fs, ImVec2(floorf(cx - lw * 0.5f), floorf(y)), Alpha(col::Ice, a), line.c_str());
            y += fs * 1.2f;
            s = e;
            while (s < end && *s == ' ') s++;
        }
    }
    y += H * 0.03f;
    if (none) {
        float ang = t * 6.f, r = H * 0.012f;
        dl->PathArcTo(ImVec2(cx, y + r), r, ang, ang + 4.2f, 16);
        dl->PathStroke(Alpha(col::Orange, a), 0, H * 0.003f);
        return 0;
    }
    const char* labels2[2] = {"YES", "NO"};
    const char* labels1[1] = {"OK"};
    const char** labels = two ? labels2 : labels1;
    if (two && (nav & (NavUp | NavDown))) *sel ^= 1;
    bool pick = (nav & NavAccept) != 0;
    int answer = 0;
    float bw = pw * 0.6f, bx = cx - bw * 0.5f;
    for (int i = 0; i < nb; i++) {
        ImVec2 b0(bx, y + i * (bh + gap)), b1(bx + bw, b0.y + bh);
        bool hov = Inside(in, b0, b1);
        if (hov && in.mouseMoved) *sel = i;
        if (hov && in.click) { *sel = i; pick = true; }
        bool on = (two ? *sel : 0) == i;
        SkinButton(dl, b0, b1, on ? WithA(col::Orange, 70) : WithA(col::RowFillDark, 210), on ? col::Orange : col::SteelEdge, a, on, H * 0.006f);
        float tr = FontSize(Font::Body) * 0.08f, tw = TextWidth(Font::Body, labels[i], tr);
        Text(dl, Font::Body, ImVec2(cx - tw * 0.5f, b0.y + (bh - FontSize(Font::Body)) * 0.5f), Alpha(on ? col::SelText : col::Ice, a), labels[i], tr);
    }
    if (pick) answer = two && *sel == 1 ? 2 : 1;
    if (two && (nav & NavBack)) answer = 2;  // Esc / B / right click = No, as in LP2
    const char* hint = in.pad ? (two ? "A  Select     B  Back" : "A  OK") : (two ? "ENTER  Select     ESC  Back" : "ENTER  OK");
    Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, hint) * 0.5f, y0 + ph - pad - H * 0.025f), Alpha(col::IceDim, a), hint);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
    return answer;
}
}  // namespace ui

bool IngameAlertVisible() { return g_alertsOn && g_enabled && (g_alertUp || g_alertRelease); }
void IngameAlertFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    if (!g_alertUp) {  // answered: keep the key from the game until it is let go
        if (!(in.held & (NavAccept | NavBack))) g_alertRelease = false;
        return;
    }
    g_alertT += dt;
    std::string text;
    { std::lock_guard<std::mutex> l(g_alertLock); text = g_alertText; }
    int type = g_alertType;
    int boxType = AlertTwoChoice(type) ? 1 : type == 4 ? 4 : 2;
    int answer = ConfirmBox(dl, W, H, fminf(1.f, g_alertT * 5.f), g_alertT, text, boxType, &g_alertSel, in, in.nav);
    if (answer && !g_alertAnswer) {
        g_alertAnswer = answer;
        Log("ingame: alert 0x%X answered %s", g_alertId, answer == 1 ? (boxType == 1 ? "YES" : "OK") : "NO");
        InputReset();
    }
}
bool IngameAlertDoor(const char* what, double v) {  // door: ui.alert 1 yes/ok 2 no; ui.alerttest <id>; ui.alertdump 1
    if (!strcmp(what, "alert")) { if (!g_alertUp || (v != 1 && v != 2)) return false; g_alertAnswer = (int)v; return true; }
    if (!strcmp(what, "alerttest")) { if (v < 0 || v > 0xFFFF) return false; g_alertTest = (int)v; return true; }
    if (!strcmp(what, "alertdump")) { g_alertDump = true; return true; }
    return false;
}

// ---------------------------------------------------------------- public
void IngameInstall() {
    if (IniStr(L"UI", L"NewPause", "").empty()) IniWrite(L"UI", L"NewPause", "1");  // make the switch visible
    g_np = IniInt(L"UI", L"NewPause", 1) != 0;
    g_hintsOn = IniInt(L"UI", L"NewHints", g_np ? 1 : 0) != 0;  // default: with the new pause menu
    std::string hm = IniStr(L"UI", L"Hints", "On");
    g_hintMode = !_stricmp(hm.c_str(), "Off") ? 1 : !_stricmp(hm.c_str(), "New") ? 2 : 0;
    g_hintSecs = (float)IniInt(L"UI", L"HintSeconds", 9);
    if (g_hintSecs < 2.f) g_hintSecs = 2.f;
    g_alertsOn = IniInt(L"UI", L"NewAlerts", g_np ? 1 : 0) != 0;  // LP2's alert / confirm boxes in our style
    Log("ingame: alert boxes %s ([UI] NewAlerts)", g_alertsOn ? "ours" : "LP2's");
    Log("ingame: new pause menu %s ([UI] NewPause), hint cards %s ([UI] NewHints, Hints=%s)", g_np ? "on" : "off",
        g_hintsOn ? "on" : "off", kHintModes[g_hintMode]);
    if (g_hintsOn)
        HookCode((void*)0x00F3E330, (void*)hkSign, (void**)&oSign, "uIdSignBoard open post 0x00F3E330 (hint cards)");
    if (!g_np) return;
    TabInstall();
    ReportInstall();
    HookCode((void*)0x008F9620, (void*)hkPdaOpen, (void**)&oPdaOpen, "uCtrlPlayer open PDA 0x008F9620 (in-game menu)");
    if (IniInt(L"UI", L"MsgLog", 0))
        HookCode((void*)0x0077B280, (void*)hkMsgGet, (void**)&oMsgGet, "message lookup 0x0077B280 ([UI] MsgLog)");
}

bool IngameEnabled() { return g_np; }
// Warp2 2026-12-03 (game thread): the warp watchdog (dev\warp.cpp StuckCheck) found a scene switch stuck behind LP2's
// pause: drop ours now. IngameGameThread keeps it off while the switch is pending (WarpSwitchPending).
bool IngameForceResume(const char* why) {
    if (!g_paused) return false;
    CallSafe(0x00F299D0);
    g_paused = false;
    Log("ingame: game resumed (0x00F299D0) by force: %s (wanted by: %s)", why ? why : "?", g_pauseWhy.empty() ? "nobody" : g_pauseWhy.c_str());
    return true;
}
std::string IngamePauseWhy() {
    return std::string(g_paused ? "paused" : "not paused") + (g_pauseWhy.empty() ? "" : " (wanted by: " + g_pauseWhy + ")");
}
void IngameRequestAction(int a) { if (a >= 2 && a <= 4) g_action = a; }
std::string IngameObjectiveLine() {
    { ObjectiveView ov = ObjectiveNow(); if (ov.valid && !ov.current.empty()) return ov.current; }  // Brief 2026-11-07
    std::lock_guard<std::mutex> l(g_objLock);
    for (auto& r : g_obj.rows) if (r.state == 1) return r.text;
    return g_obj.rows.empty() ? std::string() : g_obj.rows.back().text;
}
bool IngameVisible() { return g_np && g_enabled && (g_open || g_closing || g_failed); }

void IngameGameThread() {
    if (ConstructModePauseWanted() && InAreaScene()) { g_conSel = 0; g_conAsk = -1; Open("Construct: Esc / Start"); }   // Forge9
    AlertTick();  // LP2's alert / confirm boxes -> ours ([UI] NewAlerts)
    Lp1ContinueGameThread();  // Continue 2026-11-25: LP1's death -> MISSION FAILED (ui_lp1continue.cpp)
    Lp1FlowFrame();  // Flow 2026-11-24: LP1's flow between missions (demos, InterMission screen; lp1\lp1_flow.cpp)
    int hintReq = g_hintReq.exchange(-1);  // door ui.hint: the same path a message post takes
    if (hintReq >= 0) OnHint(hintReq, "door");
    if (!g_np) return;
    // mission failed: LP2's aGameOver scene is up -> ours (its Flash is hidden; the scene waits for an answer)
    {
        const char* sc = CurrentScene();
        bool go = sc && !strcmp(sc, "aGameOver");
        static int lastDeaths = -1;
        static ULONGLONG deathTick;
        int d = StatsNow().chapter.deaths;
        if (lastDeaths >= 0 && d > lastDeaths) deathTick = GetTickCount64();
        lastDeaths = d;
        if (go && !g_failed && !g_failBusy) {
            g_failCause = GetTickCount64() - deathTick < 20000 ? "You were killed and the Battle Gauge ran out."
                        : Lp1Stage() ? "The mission failed." : "The Battle Gauge ran out.";
            g_failSel = 0;
            g_failT = 0.f;
            g_failRelease = true;
            g_open = false;
            g_failed = true;
            InputReset();
            Log("ingame: mission failed screen (%s)", g_failCause.c_str());
        } else if (!go && g_failed && (g_failBusy || !sc || strcmp(sc, "aEvent"))) {
            g_failed = false;
            g_failBusy = false;
            Log("ingame: mission failed screen closed (scene %s)", sc ? sc : "?");
        }
        if (g_failFake.exchange(false))  // door ui.failtest: LP2's own game-over request (sGameManager, 0x007F3060(1))
            Log("ingame: door failtest: game over request (0x007F3060(1)) %s", RequestGameOver() ? "made" : "FAILED");
    }
    // pause / unpause: LP2's own calls (offline only; the pause itself checks the network flag too)
    bool want = g_wantPause && g_open;
    if (g_action != 0) want = false;
    g_pauseWhy = want ? "pause menu" : "";   // Warp2 2026-12-03: who wants the pause (the warp watchdog logs it)
    auto why = [](const char* w) { g_pauseWhy += (g_pauseWhy.empty() ? "" : ", "); g_pauseWhy += w; };
    if (Lp1HintWantsPause()) { want = true; why("LP1 hint screen"); }   // LP1's hint screen is up (lp1_hints.cpp): LP1 pauses the game for it
    if (Lp1ContinueWantsPause()) { want = true; why("LP1 MISSION FAILED screen"); }
    { Lp1Intermission im = Lp1IntermissionNow(); if (im.up && !im.starting) { want = true; why("LP1 InterMission screen"); } }   // Continue 2026-11-25 (s223-FL18): no stage play under the InterMission screen; START unpauses before the load   // Continue 2026-11-25: LP1's MISSION FAILED holds the stage (and LP2's respawn timer)
    // Warp2 2026-12-03: never hold the pause over a requested scene switch. sPlanetArea's update skips sArea's (where
    // the switch runs) while STA_PAUSE_NOW is set, so a warp / restart / NEXT LEVEL under any of the screens above sat
    // "loading" for ever (Turbo2's bench: the InterMission screen's pause after s111's clear, then `warp lp1 223`).
    // The new area starts unpaused; a screen that still wants the pause gets it back once the switch has run.
    {
        static bool s_lifted;
        bool pend = want && WarpSwitchPending();
        if (pend && !s_lifted) Log("ingame: pause not held: LP2 has a scene switch pending (it runs only unpaused): %s", g_pauseWhy.c_str());
        s_lifted = pend;
        if (pend) want = false;
        if (pend && g_open) { g_open = false; g_wantPause = false; Log("ingame: pause menu closed: the area it paused is being switched"); }
    }
    if (want && !g_paused && !Online() && InGameplay()) {
        if (CallSafe(0x00F29700)) { g_paused = true; Log("ingame: game paused (0x00F29700)"); }
    } else if (!want && g_paused) {
        CallSafe(0x00F299D0);
        g_paused = false;
        Log("ingame: game resumed (0x00F299D0)");
    }
    if (!want && !g_open) g_wantPause = false;
    int act = g_action.exchange(0);
    if (act) {
        std::string why;
        bool ok = true;
        int ep, area;
        GmEpArea(&ep, &area);
        bool lp1 = Lp1Stage();
        if (act == 2) {
            if (lp1 && Lp1MissionOn()) ok = Lp1MissionRestartNow(&why);
            else if (lp1) ok = WarpReload(&why);
            else ok = WarpToLp2(ep, area, &why);
            Log("ingame: restart checkpoint (%s) %s %s", lp1 ? "LP1" : "LP2", ok ? "requested" : "refused:", why.c_str());
        } else if (act == 3) {
            StatsChapterReset("restart mission");
            if (lp1) Lp1MarksResetRun("restart mission");   // Results 2026-11-08: LP1 target marks: a new run
            if (lp1 && Lp1MissionOn()) {
                int m = Lp1MissionNumber();
                ok = Lp1MissionRestartMissionNow(&why);   // Continue 2026-11-25: the mission's first stage, not a retry
                // Flow3 2026-11-25: then LP1's rows before the mission over it (Mission 1: d70000, InterMission01)
                if (ok && Lp1FlowRestartMission(m)) Log("ingame: restart mission %d: LP1's rows before it follow the load", m);
            }
            else if (lp1) ok = WarpToLp1Table(Lp1CurrentTable(), &why);
            else {
                int first = MissionStartArea(ep, area, nullptr, nullptr);
                ok = WarpToLp2(ep, first > 0 ? first : area, &why);
                Log("ingame: restart mission -> aArea_%d_%02d", ep, first > 0 ? first : area);
            }
            Log("ingame: restart mission %s %s", ok ? "requested" : "refused:", why.c_str());
        } else if (act == 4) {
            StatsSave();
            ok = ChangeScene(0x01855294);  // aTitle::DTI
            Log("ingame: quit to menu (scene -> aTitle) %s", ok ? "requested" : "FAILED");
        }
        g_open = false;
    }
    StatsTick(g_paused);
    ObjectiveTick();   // Brief 2026-11-07: the current objective (every 0.25 s)
    TabGameThread();
    ReportGameThread();
    static ULONGLONG lastSave, lastObj;
    ULONGLONG now = GetTickCount64();
    if (now - lastSave > 30000 || (g_open && now - lastSave > 3000)) { lastSave = now; StatsSave(); }
    if (InAreaScene() && now - lastObj > (g_open ? 500u : 3000u)) { lastObj = now; BuildObjectives(); }
}

bool IngameDoorGet(const char* what, double* v) {
    if (Lp1ContinueDoorGet(what, v)) return true;  // Continue 2026-11-25
    if (!strcmp(what, "pause")) { *v = g_open ? 1 : 0; return true; }
    if (!strcmp(what, "paused")) { *v = g_paused ? 1 : 0; return true; }
    if (!strcmp(what, "tab")) { *v = g_sel; return true; }
    if (ObjectiveDoorGet(what, v)) return true;  // Brief 2026-11-07: objective, objectiveSince
    StatsSnapshot s = StatsNow();
    if (!strcmp(what, "kills")) { *v = s.chapter.kills; return true; }
    if (!strcmp(what, "deaths")) { *v = s.chapter.deaths; return true; }
    if (!strcmp(what, "partnerKills")) { int k = 0; for (auto& r : s.party) if (!r.you) k += r.kills; *v = k; return true; }
    if (!strcmp(what, "action")) { *v = g_action; return true; }
    if (!strcmp(what, "failed")) { *v = g_failed ? 1 : 0; return true; }
    if (!strcmp(what, "hint")) { *v = g_hintT > 0.f ? g_hintCur.index : -1; return true; }
    return false;
}

bool IngameDoorSet(const char* what, double v) {
    if (!strncmp(what, "lp1continue", 11)) return Lp1ContinueDoorSet(what, v);  // Continue 2026-11-25
    if (!strcmp(what, "hint")) { if (!g_hintsOn || v < 0 || v > 20) return false; g_hintReq = (int)v; return true; }
    if (!g_np) return false;
    if (!strcmp(what, "pause")) {
        if (v != 0) { if (!InGameplay()) return false; Open("door"); }
        else Close("door");
        return true;
    }
    if (!strcmp(what, "tab")) { int t = (int)v; if (t < 0 || t >= RCount) return false; if (t == RModifiers && g_sel != t) PauseRulesOpen(); g_sel = t; g_focus = 0; g_confirm = -1; return true; }
    if (!strcmp(what, "hint")) { if (v < 0 || v > 20) return false; g_hintReq = (int)v; return true; }
    if (!strcmp(what, "failtest")) { if (v != 1 || !InGameplay()) return false; g_failFake = true; return true; }
    if (!strcmp(what, "objective")) return ObjectiveDoorSet(what, v);  // Brief 2026-11-07: LP2 test (PDA +0x1BE4)
    if (!strcmp(what, "failsel")) {  // pick on the mission-failed screen: 0 checkpoint, 1 mission, 2 quit
        if (!g_failed || g_failBusy || v < 0 || v > 2) return false;
        g_failSel = (int)v; g_failBusy = true; g_action = (int)v + 2;
        Log("ingame: mission failed -> %s (door)", kFailRow[g_failSel]);
        return true;
    }
    if (!strcmp(what, "action")) {  // 1 resume, 2 restart checkpoint, 3 restart mission, 4 quit to menu (no confirm)
        int a = (int)v;
        if (a == 1) { Close("door resume"); return true; }
        if (a < 2 || a > 4 || !g_open) return false;
        g_action = a;
        Close("door action", true);
        return true;
    }
    return false;
}

// XliveSetup 2026-12-24: the last LP2 alert box our UI took over ([UI] NewAlerts): count + MsgAlert id (netstatus.cpp)
unsigned UiLp2AlertSeq(int* id) { if (id) *id = ui::g_alertSeqId; return ui::g_alertSeq; }
