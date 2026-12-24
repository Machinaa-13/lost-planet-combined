// LP1's hint screens (uIdExposition00) on LP1 stages (Hint, 2026-11-24). Header: lp1_hints.h (what LP1 does, in short).
// Measured in real LP1 (game\LP1g, lp1door; work\scratch\hint\lp1_hints.jsonl): page 2 shows 3.0 s after global 1/1,
// other pages at once; while up, sUnit lines 0..24, 29, 30 are paused and system flag 0x80000 (SYS_EXPOSITION_NOW) is
// set; Space, the A key and Enter close it, Esc doesn't; 0.36..0.41 s from the key to the unpause.
//
// Here (game thread, Lp1MissionFrame): requests are queued (lp1_final.cpp's globalHints mirror, our own setters below,
// door tests) and shown one at a time when the game may stop: an LP1 stage is up, no cut-scene (Lp1DemoBusy: LP1's
// exposition waits while SYS_EVENT_NOW is set), no pause menu / Action Report / alert box. While the card is up
// (Lp1HintHolding) LP2's own pause holds the game (ui_ingame.cpp makes the call) and mission.cpp holds our LP1
// scripting; the card closes on the UI's input (ui_lp1hint.cpp) and the game goes on 0.33 s later (LP1 state 4).
//
// LP1's own setters of global[1] that our build had no mirror for (lp1_final.cpp already does the tutorial Akrid's 1/1):
//   - uOm7100::captureUpdate 0x00877DA0 (0x00878011): the local player captured a data post, single player, and
//     (mission != 0 or the post's userData[3] != 2) -> 1/0 (page 1 "Data Post Functionality"). In s223 the post at
//     (10960, 72, -55150) has userData[3] 2 (seen in game\LP1g), the other two 0.
//   - FUN_006ACFD0 (VS ride, the local player gets in, single player): by the VS model (+0xB86 = the class number,
//     uVs04 -> 4, seen in game\LP1g): 0 / 0x50 -> 1/5 (PTX-140), 1 / 0x51 -> 1/3 (GTB-22), 3 / 0x13 / 0x53 -> 1/6
//     (GAB-25M), 4 / 0x31 / 0x54 / 0x81 -> 1/2 (GTF-11), 6 / 0x56 / 0x16 / 0x66 -> 1/4 (GTF-13M), 8 -> 1/8 (PTX-140),
//     7 -> 1/7 (L-P-9999) when its userData[11] is 0. uVs05 (s104) has none.
//
// Co-op (Chris 2026-11-24: "local card, no pause"; a session with 2+ human players, or [LP1Test] HintCoop=1 / door
// lp1.hintCoop 1 to try it alone): the page shows only on the machine of the player it belongs to, never pauses, holds
// no scripting, and doesn't take the input (your character keeps moving: the safer choice in a live fight; the same
// keys close it and also reach the game). Who gets which page: player-owned triggers (your data post capture, your VS
// ride) -> only you, straight to the local queue (not through the shared hint flags, which a host sync would copy to
// everyone); world triggers (global 1/1, the tutorial Akrid) -> every player who hasn't seen it. "Seen once" in co-op =
// this player's own list, LPCStats.ini [Lp1HintsSeen] (written for every page shown, solo too).
#include "../lpc.h"
#include "mission.h"
#include "lp1_vsboard.h"   // Board 2026-11-25
#include "lp1_hints.h"
#include "lp1_demo.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct writes no hints seen
#include "../door/json.h"
#include "../ui/ui_ingame.h"
#include "../ui/ui.h"
#include "../ui/ui_intermission.h"   // Flow 2026-11-24: never over the InterMission screen
#include "lp1_flow.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr DWORD kGameManager = 0x018520C0;   // g_sGameManager: data posts mpDatapost[16] +0x52A0, count +0x52E0
constexpr DWORD kNetwork = 0x01852144;       // network object: +0x20 bit 1 = online session

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
const char* ClassName(const u8* u) {   // getDTI = vtable slot 4; MtDTI name at +4
    using GetDTI_t = u8*(__fastcall*)(const void*, void*);
    Lp2LockSnap lp2snap57;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* dti = ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
        return dti ? *(const char**)(dti + 4) : "";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap57, "lp1_hints.cpp:57")) { return ""; }
}
bool Online() {
    u8* net = nullptr;
    DWORD f = 0;
    return Rd((void*)kNetwork, &net) && net && Rd(net + 0x20, &f) && (f & 2);
}

// Sound10 2026-11-29 (s223-AU03: LP1 2 SYSTEM_00 1 per tour around page 2, ours none): LP1's uIdExposition00 update
// 0x009590D0 plays SYSTEM\SYSTEM_00 request 1 when the page is drawn (state 2), request 1 again when a close key is
// taken (state 3), request 0 when pages 7 / 8 flip (playSeByName(bank, n, 0, 0, 1): 2D). Ours: LP1's own bank, 2D,
// lpc\voice\SYSTEM_00 (work\lp1-port\lp1_doorsfx.py), through sSound's plain request 0x00577010 (RET 0x14).
BYTE* g_sysBank = nullptr;
bool g_sysTried = false;
unsigned g_sysPlayed;
std::atomic<bool> g_flipSe{false};
// LP1 pauses the sounds (state 1, 0x00958000) and plays the page's click in the next state: LP2's pause
// (uIdPdaGFx::pauseGame 0x00F29700 -> sSound::pauseAllSe) holds every SE voice playing when it comes, so a click queued
// before it would wait for the unpause. The open click waits for the pause (sPlanet2Sound +0x42AB6 bit 0, set by
// 0x0082B7C0) or 0.3 s at most (a co-op card doesn't pause: at once).
bool g_openClick;
double g_openClickAt;
bool SePaused() { BYTE* snd = nullptr; BYTE b = 0; return Rd((void*)0x0185289C, &snd) && snd && Rd(snd + 0x42AB6, &b) && (b & 1); }
void SysSe(int req) {
    using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
    using SePlay_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5);
    BYTE* const kSreqDti = (BYTE*)0x018E19F0;   // rSoundRequest::DTI
    BYTE* const kSpacDti = (BYTE*)0x018E241C;   // rSoundPackage::DTI
    const char* path = "lpc\\voice\\SYSTEM_00";
    if (!g_sysTried) {   // the package before the request (its loader asks the cache); LP2 makes a missing file fatal
        g_sysTried = true;
        auto have = [](const wchar_t* ext) {
            DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\lpc\\voice\\SYSTEM_00" + ext).c_str());
            return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
        };
        if (have(L".spc") && have(L".srq")) {
            Lp2LockSnap snap;
            __try {
                BYTE* sr = *(BYTE**)0x018D0CCC;   // g_sPlanetResource
                if (sr && ((GetResource_t)0x0049FE10)(sr, nullptr, kSpacDti, path, 1))
                    g_sysBank = ((GetResource_t)0x0049FE10)(sr, nullptr, kSreqDti, path, 1);   // held for the session
            } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_hints.cpp SysSe load")) { g_sysBank = nullptr; }
        }
        Log("lp1 hints: page sounds: bank %s %s", path, g_sysBank ? "ok" : "missing (work\\lp1-port\\lp1_doorsfx.py; relink the copy)");
    }
    if (!g_sysBank) return;
    Lp2LockSnap snap;
    __try { BYTE* snd = *(BYTE**)0x0185289C; if (snd) { ((SePlay_t)0x00577010)(snd, nullptr, g_sysBank, req, -1, 0, 0); g_sysPlayed++; } }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_hints.cpp SysSe")) {}
}

// ---------------------------------------------------------------- data (lpc\lp1_hints.json)
bool g_on = true;
bool g_loaded;
std::map<int, Lp1HintPage> g_pages;
Lp1HintText g_text;
int g_bitPage[9] = {1, 2, 3, 4, 5, 6, 7, 9, 6};
float g_delay[10] = {0, 0, 3.f, 0, 0, 0, 0, 0, 0, 1.f};

bool ReadAll(const std::wstring& path, std::string* out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

void Load() {
    std::string text;
    if (!ReadAll(g_gameDir + L"\\nativePC\\lpc\\lp1_hints.json", &text)) {
        Log("lp1 hints: no lpc\\lp1_hints.json (run work\\lp1-port\\lp1_hints.py): LP1 hint screens not drawn");
        return;
    }
    Json j;
    if (!Json::parse(text, j)) { Log("lp1 hints: lpc\\lp1_hints.json: bad JSON"); return; }
    if (const Json* b = j.get("bit_page"); b && b->type == Json::Arr)
        for (size_t i = 0; i < b->a.size() && i < 9; i++) g_bitPage[i] = (int)b->a[i].n;
    if (const Json* d = j.get("delay_seconds"); d && d->type == Json::Obj)
        for (auto& kv : d->o) { int p = atoi(kv.first.c_str()); if (p >= 0 && p < 10) g_delay[p] = (float)kv.second.n; }
    if (const Json* pp = j.get("pad_points"); pp && pp->type == Json::Obj)
        for (auto& kv : pp->o) {
            int g = atoi(kv.first.c_str());
            if (g >= 0 && g < 10 && kv.second.type == Json::Arr && kv.second.a.size() == 2) {
                g_text.padPoint[g][0] = (float)kv.second.a[0].n;
                g_text.padPoint[g][1] = (float)kv.second.a[1].n;
                g_text.havePoint[g] = true;
            }
        }
    static const char* const kMap[][2] = {{"English", "eng"}, {"French", "fra"}, {"German", "ger"}, {"Italian", "ita"},
                                          {"Spanish", "spa"}, {"Japanese", "jpn"}, {"Korean", "kra"}};
    std::string want = "eng";
    for (auto& m : kMap) if (_stricmp(g_cfg.language.c_str(), m[0]) == 0) want = m[1];
    const Json* L = j.get("languages");
    const Json* lj = L ? L->get(want) : nullptr;
    if (!lj && L) { want = "eng"; lj = L->get(want); }
    if (!lj) { Log("lp1 hints: lpc\\lp1_hints.json has no languages"); return; }
    g_text.back = lj->str("back");
    g_text.prev = lj->str("prev");
    g_text.next = lj->str("next");
    g_text.defaultSetting = lj->str("default");
    if (const Json* ps = lj->get("pages"); ps && ps->type == Json::Obj)
        for (auto& kv : ps->o) {
            Lp1HintPage p;
            p.page = atoi(kv.first.c_str());
            p.title = kv.second.str("title");
            p.art = kv.second.str("art");
            p.defaultSetting = kv.second.flag("default_setting");
            if (const Json* ls = kv.second.get("lines"); ls && ls->type == Json::Arr)
                for (auto& l : ls->a) {
                    Lp1HintLine x;
                    x.text = l.str("t");
                    x.indent = (int)l.num("i");
                    x.head = l.flag("h");
                    p.lines.push_back(x);
                }
            if (const Json* cs = kv.second.get("callouts"); cs && cs->type == Json::Arr)
                for (auto& c : cs->a) p.callouts.push_back({c.str("label"), (int)c.num("glyph", -1), (int)c.num("bar", -1)});
            g_pages[p.page] = p;
        }
    g_loaded = !g_pages.empty();
    Log("lp1 hints: %d LP1 hint pages (%s) from lpc\\lp1_hints.json", (int)g_pages.size(), want.c_str());
}

// ---------------------------------------------------------------- state
enum State { Idle, Delay, Up, Closing };
struct Req { int page; int bit; std::string why; };
std::recursive_mutex g_lock;
std::deque<Req> g_queue;
std::atomic<int> g_state{Idle};
std::atomic<int> g_page{-1};          // the page shown (Up / Closing)
Req g_cur;
double g_last;                        // last Lp1HintsFrame time
float g_delayLeft;
double g_upAt, g_closeAt;
std::atomic<bool> g_dismiss;          // the UI / door asked to close it
std::string g_dismissHow;
std::atomic<ULONGLONG> g_tick;        // GetTickCount64 of the last Lp1HintsFrame (stale -> released)
std::atomic<ULONGLONG> g_upTick, g_closeTick;
int g_shown, g_closed;
double g_lastUpSeconds = -1;          // how long the last card was up (door)
std::atomic<bool> g_curCoop;          // the page on screen is a co-op card (no pause, no hold, no input capture)
int g_coopForce = -1;                 // [LP1Test] HintCoop / door lp1.hintCoop: -1 auto, 0 never, 1 always (test)
constexpr unsigned kWorldBits = 0x40000000u;   // global[1] bits that are world triggers: 1/1 (the tutorial Akrid)

int Humans() {   // sGameManager mPlayerNum (+0x254) - sNetRuleMediator aiSlot (+0x72), as lp1_match.cpp
    u8* gm = nullptr;
    u8* rule = nullptr;
    u8 n = 1, ai = 0;
    if (!Rd((void*)kGameManager, &gm) || !gm || !Rd(gm + 0x254, &n)) return 1;
    if (Rd((void*)0x01852850, &rule) && rule) Rd(rule + 0x72, &ai);
    return (int)n - (int)ai;
}
bool Coop() { return g_coopForce >= 0 ? g_coopForce == 1 : (Online() || Humans() >= 2); }

// this player's own "seen once" list (co-op decides by it; written for every page shown)
bool SeenLocal(int page) {
    wchar_t k[16];
    swprintf_s(k, L"%d", page);
    return GetPrivateProfileIntW(L"Lp1HintsSeen", k, 0, (g_gameDir + L"\\LPCStats.ini").c_str()) != 0;
}
void MarkSeenLocal(int page) {
    if (CProfileNoProgress()) { CProfileRefused("lp1 hints seen"); return; }   // Forge9m 2026-12-22
    wchar_t k[16];
    swprintf_s(k, L"%d", page);
    WritePrivateProfileStringW(L"Lp1HintsSeen", k, L"1", (g_gameDir + L"\\LPCStats.ini").c_str());
}
int LocalPlayerIndex() { u8* rec = nullptr; signed char i = -1; return Rd((void*)0x01852078, &rec) && rec && Rd(rec + 10, &i) ? i : -1; }

bool MayShow(std::string* why) {
    if (!g_loaded) { *why = "no data"; return false; }
    if (!UiEnabled()) { *why = "[UI] NewMenus off (nothing could close it)"; return false; }
    if (Lp1MissionStage().empty()) { *why = "no LP1 stage"; return false; }
    if (Lp1DemoBusy()) { *why = "cut-scene"; return false; }
    if (IngameVisible()) { *why = "pause menu"; return false; }
    if (ReportVisible()) { *why = "action report"; return false; }
    if (IngameAlertVisible()) { *why = "alert box"; return false; }
    if (ui::IntermissionVisible() || Lp1FlowBusy()) { *why = "LP1 flow (closing demos / InterMission screen)"; return false; }
    if (!Lp1MissionPlayer()) { *why = "no player"; return false; }
    return true;
}

// Turbo3 2026-12-23: what holds a waiting page back goes into the log after 2 s, and when it changes (a page that never
// came left no trace: s223's T-ENG page, LP2c 12-22 17:16 and LP2p 12-23 20:32)
std::string g_heldWhy;
double g_heldAt;
bool g_heldLogged;
void Held(double now, const std::string& why) {
    if (why != g_heldWhy) { g_heldWhy = why; g_heldAt = now; g_heldLogged = false; }
    if (g_heldLogged || now - g_heldAt < 2.0) return;
    g_heldLogged = true;
    Lp1MissionLog("hints: LP1 hint page %d waits: %s", g_queue.empty() ? g_cur.page : g_queue.front().page, why.c_str());
}

void Show(double now) {
    g_curCoop = Coop();
    g_state = Up;
    g_page = g_cur.page;
    g_upAt = now;
    g_upTick = GetTickCount64();
    g_dismiss = false;
    g_shown++;
    if (g_cur.bit >= 0) MarkSeenLocal(g_cur.page);   // door tests (bit -1) don't count
    g_openClick = true; g_openClickAt = now;   // Sound10: LP1 state 2 (the page drawn): SysSe(1) once paused (below)
    auto it = g_pages.find(g_cur.page);
    Lp1MissionLog("hints: LP1 hint page %d \"%s\" shown (%s)%s", g_cur.page, it != g_pages.end() ? it->second.title.c_str() : "?",
                  g_cur.why.c_str(), g_curCoop ? "; co-op: local card, the game keeps running, input stays with the game"
                                               : "; game paused until A / Enter / Space / click");
}

void Release(const char* why) {   // back to idle, the game goes on
    int p = g_page.exchange(-1);
    g_state = Idle;
    g_closeTick = GetTickCount64();
    if (p >= 0) Lp1MissionLog("hints: LP1 hint page %d gone (%s)", p, why);
}

// ---------------------------------------------------------------- our setters (LP1 code we had no mirror for)
std::map<u8*, int> g_postGroup;
bool g_postsSeen;
u8* g_lastMe;
bool g_lastInVs;
bool g_vsPrimed;                      // first look after a load: a VS you already sit in (restart) is no new ride

bool Queue(int page, int bit, const char* why);
void SetWanted(int bit, const char* who) {   // a player-owned trigger of THIS player
    if (bit < 0 || bit > 8) return;
    if (Coop()) {   // co-op: only this player's card, never the shared flags (a host sync would show it to everyone)
        int page = g_bitPage[bit];
        if (SeenLocal(page)) { Lp1MissionLog("hints: co-op: %s: page %d seen before on this profile", who, page); return; }
        Queue(page, bit, who);
        return;
    }
    if (Lp1MissionTest(1, bit)) return;
    Lp1MissionFlag(1, bit, 1, who);
}

void WatchPosts(bool hints) {   // uOm7100::captureUpdate 0x00878011
    u8* gm = nullptr;
    int cnt = 0;
    if (!Rd((void*)kGameManager, &gm) || !gm || !Rd(gm + 0x52E0, &cnt)) return;
    for (int i = 0; i < cnt && i < 16; i++) {
        u8* u = nullptr; u8 cat = 0; int grp = -1;
        if (!Rd(gm + 0x52A0 + 4 * i, &u) || !u || !Rd(u + 0x1F, &cat) || cat != 6 || !Rd(u + 0x20AC, &grp)) continue;
        auto it = g_postGroup.find(u);
        int was = it == g_postGroup.end() ? (g_postsSeen ? -1 : grp) : it->second;
        g_postGroup[u] = grp;
        if (grp < 0 || was >= 0) continue;
        // HudFeel 2026-12-02: who captured it. uOm7100::vfunc_341 0x00D05630 (side byte, player index, 1) keeps the SIDE
        // in mFirstTouchPlayer (+0x20B4) / mNowOccupiesGroup (+0x20AC) and the capturing PLAYER INDEX at +0x20B0. The old
        // test compared mFirstTouchPlayer with the local index: a real solo capture is side 1 vs index 0, so every one
        // was refused ("captured by player 1, not you (0): no hint here"; LP1h showed page 1 for the same capture). Only
        // the door's ui.posttest (which passes the index as the side) ever passed it.
        // Solo (one human; LP1 has no partners on its stages) an AI partner's capture counts as yours: our partners
        // ([Rules] Lp1Partners) tap posts too and often finish them first (s104: "player 3"). Co-op: only your own.
        int who = -1;
        Rd(u + 0x20B0, &who);
        int me = LocalPlayerIndex();
        if (Coop() && who >= 0 && me >= 0 && who != me) {
            Lp1MissionLog("hints: data post %d captured by player %d, not you (%d): no hint here", i + 1, who, me);
            continue;
        }
        int ud3 = 0;
        Rd(u + 0xB94, &ud3);   // ObjSet userData[3] (LP2 userData[0] at +0xB88)
        if (Lp1MissionNumber() == 0 && ud3 == 2) {
            Lp1MissionLog("hints: data post %d captured; userData[3] 2 in mission 0: no LP1 hint (0x00877DA0)", i + 1);
            continue;
        }
        // Diff3 2026-12-22 (parity s223-FL10): the same branch of captureUpdate (0x00877DA0) then, in mission 0 (stage
        // group 0), sets mission [5] 0x10 = 13/27 (setMissionFlag(0x10, 5)). s223's real-time event kind 0 no 8 waits
        // for 13/12 (zone h0) OR 13/27 before its quake and 13/1, so capturing one of s223's two other posts first is
        // LP1's other way in. Ours never set 13/27 (the event waited for h0 only). Not a hint: set even with hints off.
        if (Lp1MissionNumber() == 0 && !Lp1MissionTest(13, 27))
            Lp1MissionFlag(13, 27, 1, "LP1 uOm7100::captureUpdate 0x00877DA0 (mission 0 data post captured: 13/27)");
        if (!hints) continue;
        SetWanted(0, "LP1 uOm7100::captureUpdate 0x00878011 (data post captured: hint 1/0)");
    }
    g_postsSeen = true;
}

int VsBit(const char* cls, u8* unit) {   // FUN_006ACFD0's switch on the VS model (+0xB86)
    if (_strnicmp(cls, "uVs", 3) != 0 || !cls[3] || !cls[4]) return -1;
    int m = (int)strtol(cls + 3, nullptr, 16);
    switch (m) {
        case 0x00: case 0x50: return 5;
        case 0x01: case 0x51: return 3;
        case 0x03: case 0x13: case 0x53: return 6;
        case 0x04: case 0x31: case 0x54: case 0x81: return 2;
        case 0x06: case 0x56: case 0x16: case 0x66: return 4;
        case 0x08: return 8;
        case 0x07: { int ud11 = 0; Rd(unit + 0xB88 + 11 * 4, &ud11); return ud11 == 0 ? 7 : -1; }
    }
    return -1;
}

void WatchVs() {   // FUN_006ACFD0: the local player gets into a VS
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    bool inVs = me && Rd(me + 0x1F, &cat) && cat == 2 && !Lp1VsSettling();   // Board 2026-11-25: LP1's 1/5 comes as the VS stands ready (act 0x0105 over)
    if (g_vsPrimed && inVs && (!g_lastInVs || me != g_lastMe)) {
        const char* cls = ClassName(me);
        int bit = VsBit(cls, me);
        if (bit >= 0) {
            char who[128];
            _snprintf_s(who, _TRUNCATE, "LP1 VS ride 0x006ACFD0 (you got into %s: hint 1/%d)", cls, bit);
            SetWanted(bit, who);
        } else Lp1MissionLog("hints: you got into %s: LP1 has no hint page for it", cls);
    }
    g_lastInVs = inVs;
    g_lastMe = me;
    g_vsPrimed = true;
}

void OnLoad(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_postGroup.clear();
    g_postsSeen = false;
    g_lastMe = nullptr;
    g_lastInVs = false;
    g_vsPrimed = false;
}
void OnFrame(const char*, double, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    WatchPosts(g_on);   // Diff3: also when hints are off (13/27 in mission 0)
    if (!g_on) return;
    WatchVs();
    if (Coop()) {   // world triggers: each player who hasn't seen the page (also when a host sync brings 1/n with 2/n)
        unsigned w = Lp1MissionWord(1) & kWorldBits;
        for (int n = 0; n < 9; n++)
            if ((w & (0x80000000u >> n)) && !SeenLocal(g_bitPage[n])) Queue(g_bitPage[n], n, "co-op: world hint 1/n set");
    }
}
// LiveUnit 2026-11-30: the VS you sat in goes with the area: forget it at the area exit (OnLoad's reset of the same three)
void AreaExit() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_lastMe = nullptr;
    g_lastInVs = false;
    g_vsPrimed = false;
}
void OnUnload(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_queue.empty()) Lp1MissionLog("hints: %d LP1 hint page(s) still queued dropped (%s goes)", (int)g_queue.size(), stage ? stage : "?");
    g_queue.clear();
    if (g_state != Idle) Release("the stage went away");
}

const Lp1StageHook kHook = {"hints: LP1 hint setters (data post 1/0, VS ride 1/n)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// ---------------------------------------------------------------- game thread
// Sound12 2026-12-02: one request of LP1's SYSTEM_00 bank (lpc\voice\SYSTEM_00, 2D; LP1 playSeByName(SYSTEM_00, req, 0,
// 0, 1)): lp1_flow.cpp's InterMission screen sounds. Game thread.
void Lp1SysSe(int req) { SysSe(req); }

void Lp1HintsInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Hints", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (g_on) Load();
    g_coopForce = GetPrivateProfileIntW(L"LP1Test", L"HintCoop", -1, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    AreaExitAddHook(&AreaExit, "lp1_hints");   // LiveUnit 2026-11-30
    Log("lp1 hints: LP1 hint screens %s ([LP1Test] Hints)", g_on ? "on" : "off");
}

namespace {
bool Queue(int page, int bit, const char* why) {
    if (!g_on) return false;
    if (!g_pages.count(page)) { Lp1MissionLog("hints: LP1 hint page %d asked for (%s): no text for it", page, why ? why : ""); return false; }
    for (auto& r : g_queue) if (r.page == page) return true;
    if (g_state != Idle && g_cur.page == page) return true;   // already on its way / on screen
    g_queue.push_back({page, bit, why ? why : ""});
    return true;
}
}  // namespace

bool Lp1HintRequest(int page, int bit, const char* why) {   // the shared hint flags (lp1_final.cpp globalHints), door tests
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (bit >= 0 && Coop()) {
        if (!((0x80000000u >> bit) & kWorldBits)) {   // player-owned: the owner's machine queued it itself (SetWanted)
            Lp1MissionLog("hints: co-op: page %d from the shared flag 1/%d skipped (a player-owned hint: its player's own card)", page, bit);
            return false;
        }
        if (SeenLocal(page)) { Lp1MissionLog("hints: co-op: page %d seen before on this profile", page); return false; }
    }
    return Queue(page, bit, why);
}

void Lp1HintsFrame(double now) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_tick = GetTickCount64();
    float dt = g_last ? (float)(now - g_last) : 0.f;
    if (dt > 0.1f) dt = 0.1f;
    g_last = now;
    if (!g_on) return;
    if (g_flipSe.exchange(false)) SysSe(0);   // Sound10 (Lp1HintFlip)
    if (g_openClick && (g_curCoop || SePaused() || now - g_openClickAt >= 0.3 || g_state != Up)) {   // Sound10
        g_openClick = false;
        SysSe(1);
    }
    std::string why;
    switch (g_state.load()) {
        case Idle:
            if (g_queue.empty()) { g_heldWhy.clear(); break; }
            if (!MayShow(&why)) { Held(now, why); break; }
            g_heldWhy.clear();
            g_cur = g_queue.front();
            g_queue.pop_front();
            g_delayLeft = g_cur.page >= 0 && g_cur.page < 10 ? g_delay[g_cur.page] : 0.f;
            if (g_delayLeft > 0.f) {
                g_state = Delay;
                Lp1MissionLog("hints: LP1 hint page %d in %.1f s (LP1 0x009590D0 delay)", g_cur.page, g_delayLeft);
            } else Show(now);
            break;
        case Delay:
            if (MayShow(&why)) { g_delayLeft -= dt; g_heldWhy.clear(); }
            else Held(now, why);   // LP1 counts game time: not during a cut-scene or the pause menu
            if (g_delayLeft <= 0.f) Show(now);
            break;
        case Up:
            if (ui::IntermissionVisible()) { Release("the InterMission screen came up (it owns the screen and the input)"); break; }
            if (g_dismiss.exchange(false)) {
                g_state = Closing;
                g_closeAt = now + 10.0 / 30.0;   // LP1 state 4: 10 frames more, then SYS_EXPOSITION_NOW clears
                g_lastUpSeconds = now - g_upAt;
                g_closed++;
                SysSe(1);   // Sound10: LP1 state 3 (a close key taken)
                Lp1MissionLog("hints: LP1 hint page %d closed by %s after %.1f s", g_page.load(), g_dismissHow.c_str(), now - g_upAt);
            }
            break;
        case Closing:
            if (now >= g_closeAt) Release("closed");
            break;
    }
}

namespace {
bool CardUp() { int s = g_state; return s == Up || s == Closing; }
}
bool Lp1HintHolding() { return CardUp() && !g_curCoop; }   // co-op cards hold nothing

// ---------------------------------------------------------------- UI side
bool Lp1HintVisible() { return CardUp() && g_page >= 0; }
bool Lp1HintModal() { return Lp1HintVisible() && !g_curCoop; }
bool Lp1HintCoopCard() { return Lp1HintVisible() && g_curCoop; }

bool Lp1HintWantsPause() {
    if (!CardUp()) return false;
    if (GetTickCount64() - g_tick > 3000) {   // our frame stopped running (stage gone, warp): never let a card hang
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (CardUp()) Release("released: the mission frame stopped");
        return false;
    }
    return !g_curCoop && !Online();
}

bool Lp1HintView(Lp1HintPage* page, float* age, bool* closing) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    int p = g_page;
    if (!CardUp() || p < 0) return false;
    auto it = g_pages.find(p);
    if (it == g_pages.end()) return false;
    *page = it->second;
    *age = (float)(GetTickCount64() - g_upTick.load()) / 1000.f;
    *closing = g_state == Closing;
    return true;
}

const Lp1HintText& Lp1HintStrings() { return g_text; }

void Lp1HintDismiss(const char* how) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_state != Up) return;
    g_dismissHow = how ? how : "?";
    g_dismiss = true;
}

bool Lp1HintFlip() {   // pages 7 <-> 8 (LP1: X / right click / the X key)
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_state != Up || (g_page != 7 && g_page != 8)) return false;
    g_page = g_page == 7 ? 8 : 7;
    g_flipSe = true;   // Sound10: LP1 plays request 0 at the flip (played from Lp1HintsFrame, the game thread)
    return true;
}

bool Lp1HintPageText(int page, Lp1HintPage* out) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    auto it = g_pages.find(page);
    if (it == g_pages.end()) return false;
    *out = it->second;
    return true;
}

// ---------------------------------------------------------------- door
bool Lp1HintDoorGet(const char* what, double* v) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!strcmp(what, "page")) { *v = Lp1HintVisible() ? g_page.load() : -1; return true; }
    if (!strcmp(what, "coop")) { *v = Coop() ? 1 : 0; return true; }           // the session counts as co-op now
    if (!strcmp(what, "coopForce")) { *v = g_coopForce; return true; }
    if (!strcmp(what, "coopCard")) { *v = Lp1HintVisible() && g_curCoop ? 1 : 0; return true; }
    if (!strcmp(what, "humans")) { *v = Humans(); return true; }
    if (!strcmp(what, "state")) { *v = g_state; return true; }
    if (!strcmp(what, "queued")) { *v = (double)g_queue.size(); return true; }
    if (!strcmp(what, "shown")) { *v = g_shown; return true; }
    if (!strcmp(what, "upSeconds")) { *v = g_lastUpSeconds; return true; }
    if (!strcmp(what, "loaded")) { *v = (double)g_pages.size(); return true; }
    return false;
}

bool Lp1HintDoorSet(const char* what, double v) {
    if (!strcmp(what, "page")) {   // show LP1 page N now (test: no flags; the normal rules for when it may show)
        int p = (int)v;
        return p >= 1 && p <= 9 && Lp1HintRequest(p, -1, "door test");
    }
    if (!strcmp(what, "coop")) {   // -1 auto (online or 2+ humans), 0 never, 1 always (test the co-op card alone)
        int c = (int)v;
        if (c < -1 || c > 1) return false;
        std::lock_guard<std::recursive_mutex> l(g_lock);
        g_coopForce = c;
        Lp1MissionLog("hints: co-op mode %s (door)", c < 0 ? "auto" : c ? "forced on" : "forced off");
        return true;
    }
    if (!strcmp(what, "close")) {
        if (v == 0 || g_state != Up) return false;
        Lp1HintDismiss("door");
        return true;
    }
    return false;
}
