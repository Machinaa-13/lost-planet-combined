// Warp: load a level now (developer tool + API). Notes: notes\warp.md. Header: warp.h.
//
// What a jump is (checked in the exe, notes\warp.md "How the game changes areas"):
//   sPlanetArea::requestArea(ep, ch) 0x0083B7A0 (__thiscall on g_sPlanetArea, ret 8) finds (ep, ch) in the area table
//   0x017465F8, raises mCampaignProgressNo if it's further, and calls the scene switch (vtable +0x24 = 0x0083C6D0),
//   which sets mEpisodeNo / mAreaNo / the current area index (+0xFC) and stores the requested DTI in sArea +0x3828.
//   Nothing is torn down there: the switch itself runs at the end of the next sArea update (sArea::vfunc_06
//   0x004A1F10 -> 0x004A20A0), which exits and deletes the old area (aAreaEpisodeBase::vfunc_08 0x0087C340 releases
//   its resources, Havok slots, collision, area sets, sounds) before the new one is created. A request for the area
//   that is already running recreates it too (0x004A20A0 always rebuilds the top of the stack), which is exactly how
//   the game's own pause-menu restart works: aAreaEpisodeBase::vfunc_07 0x0087BB52 calls
//   requestArea(mEpisodeNo, mAreaNo). aCampaignResult (0x0089FF30 state 2) uses the same call for the next chapter.
//   So a warp from gameplay = the game's own restart / next-chapter call, made from our hook at the start of the
//   sPlanetArea update (0x0083C610, __thiscall, no args, plain ret) on the game thread.
#include "warp.h"
#include "coop.h"   // coopdoor 2026-12-23: CoopFrame in hkAreaMove
#include "quickstart.h"
#include "../lp1/lp1_flow.h"
#include "../lpc.h"
#include "../door/door.h"
#include "../rebuild/rebuild.h"   // rb::NoteFrame
#include "spawn.h"  // Armory 2026-11-02
#include "devroom.h"  // Lab 2026-11-03
#include "../lp1/mission.h"  // Forge 2026-11-02: LP1 mission runtime
#include "../lp1/lp1_coop.h"  // CoopSync 2026-12-23: the host's stage orders, guests follow
#include "../lp1/lp1_bandero.h"  // Bandero 2026-12-22: Lp1BanderoFrame
#include "debugkit.h"  // DebugKit 2026-11-29: DK_SCOPE per-frame cost scopes (spike watch)
#include "../ui/ui_ingame.h"  // Atrium 2026-11-02: in-game pause menu
#include "../ui/ui_custom.h"  // Tailor 2026-11-02: loadout screen (CustomGameThread)
#include "../ui/ui_keys.h"    // Keys 2026-11-02: KeysGameThread
#include "imgui.h"
#include "../ui/ui.h"  // Relay 2026-11-02: UiNotify (corner toasts for the profile load and saves)
#include <cctype>
#include <intrin.h>  // _ReturnAddress
#include <cstdio>
#include <cstring>
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSettle after our frame work
#include "../teng_supplier.h"  // Supplier 2026-11-26: T-ENG SUPPLIER rule, mid-game changes
#include "../mods.h"   // Mods1 2026-12-23
#include "construct.h"  // Forge1 2026-12-08
#include "construct_profile.h"  // Forge9m 2026-12-22

bool Lp1SetTable(const std::string& tables);  // lp1_redirect.cpp
std::string Lp1CurrentTable();

extern volatile LONG g_lpcAreaMoveOn;   // hooks.cpp [Dev] HookThreads: hooks on other threads while this runs (team/locks)
namespace {

// ---------------------------------------------------------------- game addresses
constexpr DWORD kAreaTable = 0x017465F8;  // 16-byte entries: flags, episode, part, chapter, link[4], info[4], class name*
constexpr int kAreaCount = 0xC2;
BYTE** const g_ppPlanetArea = (BYTE**)0x018D0CD4;
BYTE** const g_ppGameManager = (BYTE**)0x018520C0;
using RequestArea_t = void(__thiscall*)(void* self, unsigned episode, unsigned chapter);
const RequestArea_t RequestArea = (RequestArea_t)0x0083B7A0;
using AreaMove_t = void(__fastcall*)(BYTE* self, void* edx);
AreaMove_t oAreaMove;
AreaMove_t oAreaExit;          // aAreaEpisodeBase::vfunc_08 0x0087C340 (__thiscall, no args, plain ret): area exit
volatile LONG g_exits;         // how many campaign areas have exited
LONG g_exitsAtRequest;         // g_exits when the current warp was requested
int g_retries;
bool g_fromArea;               // the warp was requested inside a campaign area (its exit is what we wait for)

const char* AreaName(int i) {
    if (i < 0 || i >= kAreaCount) return nullptr;
    return *(const char**)(kAreaTable + i * 16 + 12);
}
int FindArea(int ep, int ch) {
    for (int i = 1; i < kAreaCount; i++) {
        const BYTE* e = (const BYTE*)(kAreaTable + i * 16);
        if (e[1] == ep && e[3] == ch && AreaName(i)) return i;
    }
    return -1;
}

// ---------------------------------------------------------------- state
CRITICAL_SECTION g_lock;
bool g_have;          // a request is queued for the game thread
bool g_force;         // experiment (LPC.warp "direct"): requestArea in any scene, no menu macro
// A "direct" taken before the title is up (aInit / aPowerOn / aLogo, or aGuide's first profile load) loads 1-08 before
// LP2's boot archives are in: the area then asks for resources that only exist inside those archives as loose files
// ("Failed open file ... aArea_1_08.tde / Icon_PC.arc / areafsm.arc / rader_map_1_07.arc", LP2's fatal box). Every
// copy start writes "direct 1 8" 10 s after the process start, and a busy PC (10 copies) or a long DLL start (big LP1
// tables in [LP1Test] Redirect) puts that before the title. So a direct waits until the boot is done (g_bootDone).
// [Debug] DirectAnyScene=1 = the old behaviour (used to provoke LP2's fatal on purpose).
bool g_bootDone;        // the title is up (profile load finished) or a campaign area runs
bool g_directAnyScene;  // [Debug] DirectAnyScene
double g_titleFirst;    // when aTitle was first seen (0 = not yet)
double g_heldSince;     // when the waiting direct was first held (0 = none held)
// WarpSafe 2026-11-30: a request taken while LP2 is changing area (Lp2ChangingArea) waits until LP2 has been settled for
// kSettleSeconds (held, logged "warp: held ..."); [Debug] WarpAnyTime=1 = the old behaviour (to provoke the fatal).
constexpr double kSettleSeconds = 0.5;
constexpr double kHoldMaxSeconds = 120.0;
bool g_held;            // the queued request is held for LP2's area change
double g_heldAt;
bool g_lp2Busy;         // this frame: LP2 is changing area
double g_settledSince;  // since when LP2 has not been changing area (0 = it is now)
std::string g_lp2Why;   // what LP2 is doing (under g_lock)
bool g_warpAnyTime;     // [Debug] WarpAnyTime
// Warp2 2026-12-03: the stuck-switch watchdog. A requested switch (+0x3828) runs at the end of sArea's next update,
// i.e. within a frame or two, or after the top scene has started (a load: a few s, LP1 stages < 10 s). One pending for
// kStuckSeconds is stuck: logged loudly with the scene stack and the pause state, then recovered (see StuckCheck).
double g_stuckSeconds = 30.0;   // [Debug] WarpStuckSeconds
constexpr double kPauseGrace = 2.0;   // a pending switch behind LP2's pause is resumed after this (s)
double g_pendSince;             // since when +0x3828 has been set without a switch (0 = not pending)
double g_stuckNextAt;           // next watchdog check
int g_stuckN;                   // checks that found it stuck since the last switch ran
int g_stuckTotal;               // all such checks since the start (door warp status stuck_total)
int g_pauseRescues;             // pending switches the watchdog freed from LP2's pause (door pause_rescues)
bool g_pausedNow;               // STA_PAUSE_NOW this frame
volatile LONG g_requests;       // accepted requests (WarpRequests)
WarpLevel g_req;      // the queued request
WarpLevel g_target;   // what we're loading / last loaded
bool g_haveLast;
WarpLevel g_last;
WarpState g_state = WarpState::Idle;
std::string g_text = "idle";
double g_since, g_sceneSince;
bool g_sawMacro;
std::string g_lastScene;

// Relay 2026-11-02: direct start from the title (no menu macro) and the start options
enum class TitleMode { None, Direct, Macro };
TitleMode g_titleMode = TitleMode::None;
WarpStartOptions g_opts;       // set by WarpSetStartOptions, taken by the next request
WarpStartOptions g_runOpts;    // the options of the start in progress
bool g_fallback;               // the direct start gave up and the macro took over
bool g_backToTitle;            // cancelled during the direct set-up: go back to the title when LP2's menu comes up
double g_startedAt;            // when the current request was taken (for WarpProgress)
bool g_skipGuide;              // this start goes straight from aTitle (the profile was loaded at the title already)
// Profile (save) load at the title (Chris 2026-11-02: no dialogs ever): at boot, while our title menu shows, aGuide's
// sign-in + save load runs once (title START by its result, then back to aTitle from aMainMenu), quietly.
WarpProfile g_profile = WarpProfile::None;
bool g_profileWanted;
double g_profileSince;
volatile bool g_quiet;         // LP2's menu sounds and its alert box are suppressed (our set-up drives hidden scenes)
volatile bool g_hideAlert;     // the alert box is showing a notice we turned into a toast

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

void SetState(WarpState s, const std::string& text) {  // under g_lock
    g_state = s;
    g_text = text;
    Log("warp: %s", text.c_str());
}

std::wstring Wide(const std::string& s) {
    wchar_t w[1024];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 1024);
    return w;
}

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// a campaign area (incl. its cutscenes and the results / game-over screens): a warp goes straight through requestArea
bool InCampaign() {
    std::string scene = CurrentScene(), area = CurrentArea();
    auto campaignArea = [](const std::string& a) {
        return StartsWith(a, "aArea_") && !StartsWith(a, "aArea_ONLINE") && !StartsWith(a, "aArea_BLOODY") &&
               !StartsWith(a, "aArea_TUTOREAL");
    };
    if (campaignArea(scene)) return true;
    // CurrentArea() keeps the area only through aEvent; the results / game-over screens are their own scenes
    return scene == "aCampaignResult" || scene == "aGameOver" || (scene == "aEvent" && campaignArea(area));
}

bool IsLp1Area(const WarpLevel& l) { return l.episode == 1 && l.chapter == 8; }  // the area LP1 stages borrow

// ---------------------------------------------------------------- campaign progress (same as overlay.cpp's unlock)
bool ReadProgress(unsigned* out) {
    __try {
        BYTE* gm = *g_ppGameManager;
        if (!gm) return false;
        *out = *(unsigned*)(gm + 0xF4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void WriteProgress(unsigned index) {
    __try {
        BYTE* gm = *g_ppGameManager;
        if (!gm) return;
        ((void(__thiscall*)(void*, unsigned))0x007DDEB0)(gm, index);  // mCampaignProgressNo setter
        BYTE* rule = *(BYTE**)0x01852850;                               // sNetRuleMediator: the lobby record copy
        void* net = *(void**)0x01852144;
        if (rule && net) {
            unsigned slot = ((unsigned(__fastcall*)(void*))0x008029C0)(net);
            if (slot < 16) *(WORD*)(rule + 0x1A8 + slot * 0x7C) = (WORD)index;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// The area on top of sPlanetArea's scene stack is `want`, it has finished loading (cArea +0x20, set by
// sArea::vfunc_06 0x004A1F10 once the area's ready check passes and it has started) and no switch is pending (+0x3828).
// Stack: mpArea[8] at +0x382C, mAreaPt at +0x3824. An aEvent cutscene on top counts as not there yet.
bool TopAreaReady(BYTE* pa, const char* want) {
    Lp2LockSnap lp2snap169;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        if (*(void**)(pa + 0x3828)) return false;
        unsigned n = *(unsigned*)(pa + 0x3824);
        if (n == 0 || n > 8) return false;
        BYTE* top = *(BYTE**)(pa + 0x382C + (n - 1) * 4);
        if (!top || !*(top + 0x20)) return false;
        using GetDti_t = BYTE*(__thiscall*)(void*);
        BYTE* dti = ((GetDti_t)(*(void***)top)[4])(top);  // vtable slot 4 = getDTI
        const char* name = dti ? *(const char**)(dti + 4) : nullptr;
        return name && !strcmp(name, want);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap169, "warp.cpp:169")) { return false; }
}

bool SwitchPending(BYTE* pa) {  // a scene switch is requested and hasn't run yet (sArea +0x3828)
    __try { return *(void**)(pa + 0x3828) != nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// WarpSafe 2026-11-30: is LP2 in the middle of changing area? sArea::vfunc_06 0x004A1F10 polls every stack entry whose
// +0x20 ("started") is still 0 through its ready check (vtable +0x14) and starts it (+0x18) once ready; the switch
// requested in +0x3828 runs only after the top entry has started. So LP2 is changing area while +0x3828 is set or an
// entry of mpArea[] (+0x382C, mAreaPt entries at +0x3824) hasn't started.
// A requestArea in that window is unsafe: 0x0083C6D0 sets sGameManager mEpisodeNo / mAreaNo to the NEW area at once,
// and the area still loading builds its cockpit HUD with them when it starts (uIdCockpitGFx radar set-up 0x00ED8510:
// area key -> radar table 0x017E3D10 -> "flash\cockpit\radermap\<name>" requested from file). 1-08's map is
// rader_map_6_01, which exists only inside aArea_1_08.arc / aArea_1_14.arc, so a warp to an LP1 stage while 1-07 loaded
// died on LP2's fatal "Failed open file ... rader_map_6_01.arc" (EndFlow, LP2f 2026-11-30). Our LP1 table switch would
// also redirect the old area's remaining loads. `why` gets a short reason. Returns 0 settled, 1 busy, -1 unreadable.
int Lp2ChangingArea(BYTE* pa, char* why, size_t whySize) {
    Lp2LockSnap lp2snap;
    __try {
        if (*(void**)(pa + 0x3828)) { strcpy_s(why, whySize, "a scene switch is pending"); return 1; }
        unsigned n = *(unsigned*)(pa + 0x3824);
        if (n > 8) return -1;
        for (unsigned i = 0; i < n; i++) {
            BYTE* e = *(BYTE**)(pa + 0x382C + i * 4);
            if (!e || *(e + 0x20)) continue;
            BYTE* dti = ((BYTE*(__thiscall*)(void*))(*(void***)e)[4])(e);  // vtable slot 4 = getDTI
            const char* name = dti ? *(const char**)(dti + 4) : nullptr;
            sprintf_s(why, whySize, "%s is still loading", name ? name : "a scene");
            return 1;
        }
        return 0;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap, "warp.cpp:Lp2ChangingArea")) { return -1; }
}

bool CallRequestArea(BYTE* planetArea, int ep, int ch) {
    __try {
        RequestArea(planetArea, (unsigned)ep, (unsigned)ch);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- Warp2 2026-12-03: stuck scene switch watchdog
// sPlanetArea::vfunc_06 0x0083C610 calls sArea::vfunc_06 0x004A1F10 (which polls / starts the stack entries and, at
// its end, runs the switch in +0x3828 once the top entry has started) ONLY while sPlanetMain mStatusFlag (+0x14594) has
// no 0x1000 (STA_PAUSE_NOW); paused, it only calls each aAreaEpisodeBase's vtable +0x2C. So a requested switch waits
// for (a) the pause to end, or (b) the top entry's ready check (vtable +0x14) to pass. On 2026-12-03 (Turbo2's bench,
// LP2l) LP1's InterMission screen kept our pause on (ui_ingame.cpp) after a door `ui.intermission 0` that closed
// nothing, and `warp lp1 223` from s111 sat "loading" for ever at 119 fps; every later warp was held 120 s and dropped.
constexpr DWORD kStaPauseNow = 0x1000;
bool LoadPaused() {   // STA_PAUSE_NOW
    __try {
        BYTE* m = *(BYTE**)0x018D08AC;   // g_sMain (sPlanetMain)
        return m && (*(DWORD*)(m + 0x14594) & kStaPauseNow);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// the stack as plain data (no C++ objects under __try), then as text
struct StackRead { const char* req = nullptr; bool reqSet = false; unsigned n = 0; const char* name[8] = {}; bool started[8] = {}; bool fault = false; };
void ReadStack(BYTE* pa, StackRead* r) {
    Lp2LockSnap lp2snap;
    __try {
        BYTE* dti = *(BYTE**)(pa + 0x3828);
        r->reqSet = dti != nullptr;
        r->req = dti ? *(const char**)(dti + 4) : nullptr;
        r->n = *(unsigned*)(pa + 0x3824);
        if (r->n > 8) return;
        for (unsigned i = 0; i < r->n; i++) {
            BYTE* e = *(BYTE**)(pa + 0x382C + i * 4);
            if (!e) continue;
            BYTE* d = ((BYTE*(__thiscall*)(void*))(*(void***)e)[4])(e);  // vtable slot 4 = getDTI
            r->name[i] = d ? *(const char**)(d + 4) : nullptr;
            r->started[i] = *(e + 0x20) != 0;
        }
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap, "warp.cpp:ReadStack")) { r->fault = true; }
}
// "aArea_1_08 started, aEvent NOT started (loading)", the requested DTI and whether the top entry has started
std::string SceneStack(BYTE* pa, std::string* req, bool* topStarted) {
    StackRead r;
    ReadStack(pa, &r);
    *req = r.req ? r.req : (r.reqSet ? "?" : "(none)");
    *topStarted = r.n == 0;   // 0x004A1F10: an empty stack switches at once
    if (r.n > 8) return "(unreadable: mAreaPt " + std::to_string(r.n) + ")";
    std::string out;
    for (unsigned i = 0; i < r.n; i++) {
        if (i == r.n - 1) *topStarted = r.started[i];
        out += (out.empty() ? "" : ", ") + std::string(r.name[i] ? r.name[i] : "?") + (r.started[i] ? " started" : " NOT started (loading)");
    }
    if (r.n == 0) out = "(empty)";
    if (r.fault) out += " (fault reading the stack)";
    return out;
}
bool CallUnpause() { __try { ((void(__cdecl*)())0x00F299D0)(); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

// Game thread, every frame, outside g_lock. Returns true when the in-flight warp should fail now (pending 2x the limit).
bool StuckCheck(BYTE* pa, double now) {
    bool pend = SwitchPending(pa);
    g_pausedNow = LoadPaused();
    if (!pend) {
        if (g_pendSince && g_stuckN)
            Log("warp: watchdog: the stuck scene switch ran after %.1f s pending (%d check(s))", now - g_pendSince, g_stuckN);
        g_pendSince = g_stuckNextAt = 0;
        g_stuckN = 0;
        return false;
    }
    if (!g_pendSince) { g_pendSince = now; g_stuckNextAt = now + g_stuckSeconds; }
    // the known cause first, without waiting for the loud check: a switch can't run under LP2's pause. Ours is lifted
    // by ui_ingame while a switch is pending; anything else that holds it (LP2's PDA, the door's `dev time pause`, a
    // screen of ours that missed the rule) is ended after kPauseGrace, as LP2's own pause-menu restart unpauses.
    static double s_pausedPendSince;
    if (!g_pausedNow) s_pausedPendSince = 0;
    else if (!s_pausedPendSince) s_pausedPendSince = now;
    else if (now - s_pausedPendSince >= kPauseGrace) {
        s_pausedPendSince = 0;
        g_pauseRescues++;
        std::string req, st;
        bool topStarted = false;
        st = SceneStack(pa, &req, &topStarted);
        Log("warp: watchdog: the scene switch to %s has waited %.1f s behind LP2's pause (STA_PAUSE_NOW; sPlanetArea "
            "skips sArea's update while paused); ours: %s; stack [%s]: resuming", req.c_str(), now - g_pendSince,
            IngamePauseWhy().c_str(), st.c_str());
        bool ours = IngameForceResume("warp watchdog: a scene switch is pending behind the pause");
        if (LoadPaused()) { CallUnpause(); Log("warp: watchdog: LP2's unpause 0x00F299D0 called (the pause was %s)", ours ? "ours and LP2's" : "not ours"); }
        g_pausedNow = LoadPaused();
    }
    if (now < g_stuckNextAt) return false;
    g_stuckNextAt = now + g_stuckSeconds;
    g_stuckN++;
    g_stuckTotal++;
    std::string req, st;
    bool topStarted = false;
    st = SceneStack(pa, &req, &topStarted);
    std::string warpText;
    WarpStatus(&warpText);
    Log("warp: WARNING STUCK: LP2's scene switch to %s has been pending %.1f s (check %d): scene stack [%s]; LP2 pause "
        "(STA_PAUSE_NOW) %s%s; ours: %s; warp '%s'", req.c_str(), now - g_pendSince, g_stuckN, st.c_str(),
        g_pausedNow ? "ON" : "off", g_pausedNow ? " (sPlanetArea skips sArea's update while paused: the switch can't run)" : "",
        IngamePauseWhy().c_str(), warpText.c_str());
    if (g_pausedNow) {
        // recovery: end the pause. Ours first (ui_ingame keeps it off while a switch is pending), then LP2's own
        // (the PDA, the door's `dev time pause`), so the switch runs in the next update.
        bool ours = IngameForceResume("warp watchdog: a scene switch is stuck behind the pause");
        if (LoadPaused()) {
            CallUnpause();
            Log("warp: watchdog: recovery: LP2's unpause 0x00F299D0 called (the pause was %s)", ours ? "ours and LP2's" : "not ours");
        } else Log("warp: watchdog: recovery: our pause lifted (ui_ingame); the switch runs in the next sArea update");
        return false;
    }
    if (topStarted) {
        // not paused and the top entry has started: sArea's update would have run the switch. Nothing we know of
        // does this; ask again once (the game's own restart path) and let the second check decide.
        if (g_stuckN == 1) {
            EnterCriticalSection(&g_lock);
            bool loading = g_state == WarpState::Loading && !g_held;
            WarpLevel t = g_target;
            LeaveCriticalSection(&g_lock);
            if (loading) { Log("warp: watchdog: recovery: requestArea(%d, %d) again", t.episode, t.chapter); CallRequestArea(pa, t.episode, t.chapter); }
        }
    } else {
        Log("warp: watchdog: the top scene never finished loading (its ready check fails): nothing to resume; a warp in "
            "flight fails at %.0f s", 2 * g_stuckSeconds);
    }
    return g_stuckN >= 2;
}

// ---------------------------------------------------------------- direct start from the title (Relay 2026-11-02)
// What LP2's own title -> lobby path sets up, and how we do it without the menus (notes\engine\areas-and-loading.md
// "Direct start from the title", network.md, input.md, game-state.md):
//  - Who plays: the title's START press (aTitle state 1 calls 0x00861A20 every frame) stores the pad that pressed it
//    in sPlanetPad +0x7E4 (player 1) and the other one in +0x7E8; sPlanetPad::vfunc_06 copies that pad into the
//    player's slot each frame. Pad 0 = XInput controller, pad 1 = the keyboard/mouse virtual pad. The ctor's default is
//    0 / 1, so a requestArea from the title alone gave the keyboard nothing to drive (warp.md "no control").
//  - The save: aGuide (after START) resets the game data (0x00864DC0) and loads the save through sPlanetStorage
//    (0x008646C0(4,2), then (1,0)), sets the default customisation (0x008652C0) and goes to aMainMenu or aColorBar.
//    At aTitle the save is NOT loaded yet (mCampaignProgressNo = the reset value 77). So we let aGuide run.
//  - The session: offline campaign = sGameManager mGameMode (+0x256) 0 (setter 0x00872B50, set by uIdCampaign) and
//    mRuleNo (+0x8174) 13 (setter 0x0084A6C0, set by aCampaignLobbySplit before its requestArea); 14 = split screen.
//    The partners (sNetRuleMediator aiSlot +0x72, default 3) and the member records are built by the area itself
//    (aEpisodeBase::vfunc_06 -> 0x008A0C40 for rule 13/14). Both are already 0 / 13 at the title.
//  - Difficulty: see ApplyDifficulty.
// So: press START by setting the title screen's result (uIdTitle +0x190 = 3 "decided", +0x194 = 0 "start"), with the
// pad chosen; aTitle state 2 then does its own START work and switches to aGuide; when aMainMenu / aColorBar comes up we
// set the session and difficulty and call requestArea, exactly like the lobby's Start does.
BYTE** const g_ppSNetRule = (BYTE**)0x01852850;   // sNetRuleMediator
BYTE** const g_ppInfo = (BYTE**)0x01852238;       // sInfoManager (cInfoGame at +0x3E0)
BYTE** const g_ppPad = (BYTE**)0x018DE7F4;        // sPlanetPad
constexpr DWORD kTitleDti = 0x01855294;           // aTitle::DTI

int MenuPad(int pad) { return pad == 0 ? 0 : 1; }  // -1 (unknown) = keyboard + mouse

bool ApplyPad(int pad) {
    __try {
        BYTE* p = *g_ppPad;
        if (!p) return false;
        int first = MenuPad(pad);
        *(int*)(p + 0x7E4) = first;      // player 1's pad (what 0x00861A20 stores for the pad that pressed START)
        *(int*)(p + 0x7E8) = 1 - first;  // the other one
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Difficulty lives in three places; LP2's value: 3 Easy, 0 Normal (the reset default), 1 Hard, 2 Extreme
// (uIdCampaign's tables 0x017EA712 / 0x017EA717 put 3 first in the menu; the score table 0x007FD2A0 ranks 2 > 1 > 0).
//  - sNetRuleMediator.difficulty +0x76: the host rule; the lobby shows it (DIFF row, table 0x017EAD6C) and on entry
//    copies it to the two below (uIdCampaignLobbySplit 0x00EBFC20 state 2)
//  - sGameManager +0x25C (setter 0x007DDF50): points per kill (0x007FD2A0), the save record (0x007DFF90)
//  - cInfoGame mSingleWork.mDifficulty = sInfoManager +0x5E0 (setter 0x00EB9710): what gameplay reads.
//    0x007E8000 "is Easy" (== 3) is called from uCharacterBase::vfunc_151 (damage), uWeapon, several Akrid.
bool ApplyDifficulty(int d) {
    if (d < 0 || d > 3) return false;
    __try {
        BYTE* rule = *g_ppSNetRule;
        BYTE* gm = *g_ppGameManager;
        BYTE* info = *g_ppInfo;
        if (!rule || !gm || !info) return false;
        rule[0x76] = (BYTE)d;
        ((void(__thiscall*)(void*, unsigned))0x007DDF50)(gm, (unsigned)d);    // sGameManager +0x25C, ret 4
        ((void(__thiscall*)(void*, unsigned))0x00EB9710)(info, (unsigned)d);  // sInfoManager +0x5E0, ret 4
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ApplyRules(const WarpStartOptions& o) {  // friendly fire and own / story character (warp.h)
    __try {
        BYTE* gm = *g_ppGameManager;
        BYTE* rule = *g_ppSNetRule;
        if (!gm || !rule) return false;
        if (o.friendlyFire >= 0 && o.friendlyFire <= 2) {
            *(unsigned*)(rule + 0x64) = (unsigned)o.friendlyFire;                                   // the lobby's FF row
            ((void(__thiscall*)(void*, unsigned))0x007DDFA0)(gm, (unsigned)o.friendlyFire);       // sGameManager +0x25D
        }
        if (o.character == 0) gm[0x50870] &= ~0x08;
        else if (o.character == 1) gm[0x50870] |= 0x08;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

volatile LONG g_keepPartners = -1;
volatile LONG g_lobbyDrops = -1;

bool ApplySession(const WarpLevel& l) {  // offline solo campaign, as uIdCampaign + aCampaignLobbySplit leave it
    bool keep = WarpKeepPartners();
    if (keep) Lp1PartnersForget();
    __try {
        BYTE* gm = *g_ppGameManager;
        BYTE* rule = *g_ppSNetRule;
        if (!gm || !rule) return false;
        ((void(__thiscall*)(void*, unsigned))0x00872B50)(gm, 0);     // mGameMode 0 = campaign (uIdCampaign entry)
        ((void(__thiscall*)(void*, unsigned))0x0084A6C0)(gm, 0xD);   // mRuleNo 13 = offline campaign (lobby split Start)
        rule[0x78] = (BYTE)l.episode;                                 // rule episodeNo / areaNo, as the lobby shows them
        rule[0x79] = (BYTE)l.chapter;
        if (keep) rule[0x72] = 3;                                     // aiSlot: what LP2's Create Game page starts with (0x00EB3790)
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

BYTE* TopOfStack(BYTE* pa, const char* want) {  // the scene on top of sPlanetArea's stack if it is `want`
    Lp2LockSnap lp2snap279;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        unsigned n = *(unsigned*)(pa + 0x3824);
        if (n == 0 || n > 8) return nullptr;
        BYTE* top = *(BYTE**)(pa + 0x382C + (n - 1) * 4);
        if (!top) return nullptr;
        BYTE* dti = ((BYTE*(__thiscall*)(void*))(*(void***)top)[4])(top);
        const char* name = dti ? *(const char**)(dti + 4) : nullptr;
        return name && !strcmp(name, want) ? top : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap279, "warp.cpp:279")) { return nullptr; }
}

// aTitle +0x44 = its uIdTitle. +0x190 = the screen's state (3 = decided), +0x194 = the choice (0 = start the game,
// 1 = benchmark, 2 = PC settings, 3 = quit). aTitle::vfunc_07 (0x008AF5A0) state 1 / sub-state 2 reads them.
bool SetTitleResult(BYTE* pa, bool start) {
    BYTE* title = TopOfStack(pa, "aTitle");
    if (!title) return false;
    __try {
        BYTE* ui = *(BYTE**)(title + 0x44);
        if (!ui) return false;
        *(int*)(ui + 0x194) = 0;
        *(int*)(ui + 0x190) = start ? 3 : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void SceneSwitch(BYTE* pa, DWORD dti) {  // sPlanetArea vtable +0x24 = 0x0083C6D0 (thiscall, the scene's MtDTI)
    __try { ((void(__thiscall*)(void*, void*))0x0083C6D0)(pa, (void*)dti); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void LogSession(const char* when) {  // the fields a direct start sets, for the log and the evidence in the notes
    __try {
        BYTE* gm = *g_ppGameManager; BYTE* rule = *g_ppSNetRule; BYTE* info = *g_ppInfo; BYTE* pad = *g_ppPad;
        if (!gm || !rule || !info || !pad) return;
        Log("warp: session %s: pad %d/%d, gameMode %u, ruleNo %d, playerNum %u, difficulty rule %u gm %u info %u, aiSlot %u, "
            "FF rule %u gm %u, own character %u, progress %u", when, *(int*)(pad + 0x7E4), *(int*)(pad + 0x7E8), gm[0x256],
            *(int*)(gm + 0x8174), gm[0x254], rule[0x76], gm[0x25C], info[0x5E0], rule[0x72], *(unsigned*)(rule + 0x64),
            gm[0x25D], (gm[0x50870] >> 3) & 1, *(unsigned*)(gm + 0xF4));
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// aGuide's progress, logged when it changes: its state bytes (+4 state, +5 / +6 sub-states), an alert waiting for an
// answer (sInfoManager mAlertData.isReq +0x9F40), sPlanetStorage busy (+0x5A14), sPlanetGuide +0x2C / +0x2D
void LogGuide(BYTE* pa) {
    static unsigned last = 0xFFFFFFFF;
    BYTE* g = TopOfStack(pa, "aGuide");
    if (!g) return;
    __try {
        BYTE* info = *g_ppInfo;
        BYTE* storage = *(BYTE**)0x01852F50;
        BYTE* guide = *(BYTE**)0x01852168;
        unsigned v = g[4] | g[5] << 8 | g[6] << 16 | (info && info[0x9F40] ? 1u << 24 : 0) |
                     (storage && *(int*)(storage + 0x5A14) ? 1u << 25 : 0) | (guide && guide[0x2C] ? 1u << 26 : 0) |
                     (guide && guide[0x2D] ? 1u << 27 : 0);
        if (v == last) return;
        last = v;
        Log("warp: aGuide state %u/%u/%u, alert %u, storage busy %u, guide 2c %u 2d %u", g[4], g[5], g[6], (v >> 24) & 1,
            (v >> 25) & 1, (v >> 26) & 1, (v >> 27) & 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// LP2's alert box (sInfoManager: id +0x9F30, button type +0x9F34, isReq +0x9F40, answer pressAnswer +0x9F3C; raised by
// 0x0080EAE0, shown by the alert screen 0x00E7A910, whose input check 0x00E79F10 answers 1 = decide, 2 = cancel).
// Type 2 has only an OK button. While aGuide loads the save, sPlanetStorage raises such an OK-only notice (id 0x11)
// and stays busy until it is acknowledged; the title macro's Enter did that. During a direct start we acknowledge
// OK-only notices the way a press does: the pad's decide trigger bit (sPlanetPad +0x7B8 bit 0x10000000, which the
// alert screen reads) for one frame. Questions (other types) are never answered: the 20 s fallback handles them.
int NewSaveYes() {   // Kit 2026-12-04: [UI] NewSaveYes (default 1); outside AnswerOkAlert's __try (C2712)
    static int v = -1;
    if (v < 0) v = GetPrivateProfileIntW(L"UI", L"NewSaveYes", 1, (g_gameDir + L"\\LPC.ini").c_str());
    return v;
}
void AnswerOkAlert(double now) {
    static double upSince;
    static int lastId = -2;
    __try {
        BYTE* info = *g_ppInfo;
        BYTE* pad = *g_ppPad;
        if (!info || !pad) return;
        int id = *(int*)(info + 0x9F30), type = *(int*)(info + 0x9F34);
        if (!info[0x9F40]) { lastId = -2; return; }
        if (id != lastId) { lastId = id; upSince = now; Log("warp: aGuide alert id 0x%X type %d", id, type); return; }
        // Kit 2026-12-04: a new profile (a tester's first start: no save yet) gets LP2's question 0x2D "Save new game?"
        // (type 1). Unanswered, the profile never loads and the box later shows over gameplay. Decide = its default
        // button, Yes: the save is created as a press would. [UI] NewSaveYes=0 leaves the question to the player.
        bool newSave = type == 1 && id == 0x2D && NewSaveYes();
        if ((type != 2 && !newSave) || now - upSince < 0.3) return;
        *(unsigned*)(pad + 0x7B8) |= 0x10000000;
        static double lastLog;
        if (now - lastLog > 1.0) {
            lastLog = now;
            Log("warp: %s alert id 0x%X (decide pressed for it)", newSave ? "answered Yes to the new-save" : "acknowledged OK-only", id);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// LP2's save / load notices outside our set-up (chapter-end saves, customisation): with [UI] QuietSaveDialogs=1
// (default) the "please wait" box (type 4, closed by the game itself) becomes a corner toast "Saving..." -> "Saved",
// and OK-only notices whose id is in [UI] QuietAlertIds (hex, default 11 = "Load successful") are toasted and
// acknowledged. Every alert seen is logged (id, type, scene) so more ids can be added once seen. Questions (yes / no)
// always stay LP2's own box.
struct AlertNow { bool ok, up; int id, type; };
AlertNow ReadAlert() {  // __try only here: no C++ objects (C2712)
    AlertNow r = {};
    __try {
        BYTE* info = *g_ppInfo;
        if (!info) return r;
        r.up = info[0x9F40] != 0;
        r.id = *(int*)(info + 0x9F30);
        r.type = *(int*)(info + 0x9F34);
        r.ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { r.ok = false; }
    return r;
}
void PressDecide() {  // the pad's decide trigger for this frame (what the alert screen reads)
    __try {
        BYTE* pad = *g_ppPad;
        if (pad) *(unsigned*)(pad + 0x7B8) |= 0x10000000;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void AlertWatch(double now, const std::string& scene) {
    static int quietAlerts = -1;
    static std::vector<int> okIds;
    if (quietAlerts < 0) {
        wchar_t buf[256];
        quietAlerts = GetPrivateProfileIntW(L"UI", L"QuietSaveDialogs", 1, (g_gameDir + L"\\LPC.ini").c_str());
        GetPrivateProfileStringW(L"UI", L"QuietAlertIds", L"11", buf, 256, (g_gameDir + L"\\LPC.ini").c_str());
        for (wchar_t* t = buf; *t;) {
            wchar_t* e;
            long v = wcstol(t, &e, 16);
            if (e == t) { t++; continue; }
            okIds.push_back((int)v);
            t = e;
        }
    }
    static int lastId = -2, lastType;
    static double since;
    static bool busyToast;
    AlertNow al = ReadAlert();
    if (!al.ok) return;
    if (!al.up) {
        if (lastId != -2 && busyToast) UiNotify(g_profile == WarpProfile::Loading ? "Profile loaded" : "Saved", UiNotifyKind::Done);
        lastId = -2;
        busyToast = false;
        g_hideAlert = false;
        return;
    }
    if (al.id != lastId || al.type != lastType) {
        lastId = al.id;
        lastType = al.type;
        since = now;
        Log("warp: LP2 alert id 0x%X type %d in %s%s", al.id, al.type, scene.c_str(), g_quiet ? " (during our set-up)" : "");
        bool known = false;
        for (int k : okIds) known |= k == al.id;
        g_hideAlert = g_quiet || (quietAlerts && (al.type == 4 || (al.type == 2 && known)));
        if (g_hideAlert && al.type == 4 && !g_quiet) {
            busyToast = true;
            UiNotify(scene == "aTitle" || scene == "aGuide" ? "Loading profile..." : "Saving...", UiNotifyKind::Busy);
        }
        if (g_hideAlert && al.type == 2 && !g_quiet && al.id == 0x11) UiNotify("Profile loaded", UiNotifyKind::Done);
    }
    if (g_hideAlert && al.type == 2 && now - since > 0.3) PressDecide();  // acknowledge, as a press would
}

// SE requests (0x00832F00, __thiscall, 4 stack args, RET 0x10; the Flash screens' cursor / decide / alert sounds and
// many game sounds go through it): dropped while our set-up drives LP2's hidden menu scenes (g_quiet).
using PlaySe_t = int(__fastcall*)(void* self, void* edx, int a, int b, int c, int d);
PlaySe_t oPlaySe;
int __fastcall hkPlaySe(void* self, void* edx, int a, int b, int c, int d) {
    if (g_quiet) return 0;
    return oPlaySe(self, edx, a, b, c, d);
}

// aTitle::vfunc_06 (0x008AF260, the title's set-up) resets the save data in memory: it calls 0x00864DC0 (sPlanetStorage
// data cleared, sGameManager back to defaults via 0x007FB500: progress 77, difficulty 0 ...), the "signed out" state.
// So after our quiet profile load we return to the title without that reset: only the call from aTitle (return
// address 0x008AF2B6) is skipped, and only once a profile is loaded. aGuide's own reset before a load still runs.
using StorageReset_t = void(__fastcall*)(void* self, void* edx);
StorageReset_t oStorageReset;
void __fastcall hkStorageReset(void* self, void* edx) {
    if (_ReturnAddress() == (void*)0x008AF2B6 && g_profile == WarpProfile::Loaded) {
        Log("warp: title set-up: kept the loaded profile (skipped the save-data reset 0x00864DC0)");
        return;
    }
    oStorageReset(self, edx);
}

void ProfileTick(BYTE* pa, double now, const std::string& scene) {  // under g_lock
    if (g_profile == WarpProfile::None && g_profileWanted && g_state != WarpState::Menus && g_state != WarpState::Loading) {
        if (scene != "aTitle") return;
        ApplyPad(0);  // aGuide signs in and loads for user 0 (see the title start below)
        if (!SetTitleResult(pa, true)) return;  // the title screen isn't up yet: next frame
        g_profileWanted = false;
        g_profile = WarpProfile::Loading;
        g_profileSince = now;
        g_quiet = true;
        Log("warp: loading the profile at the title (title START, aGuide, back to aTitle)");
        UiNotify("Loading profile...", UiNotifyKind::Busy);
        return;
    }
    if (g_profile != WarpProfile::Loading) return;
    auto finish = [&](bool ok, const char* why) {
        g_profile = ok ? WarpProfile::Loaded : WarpProfile::Failed;
        g_quiet = false;
        unsigned prog = 0;
        ReadProgress(&prog);
        Log("warp: profile %s (%s, %.1f s, campaign progress %u)", ok ? "loaded" : "NOT loaded", why, now - g_profileSince, prog);
        UiNotify(ok ? "Profile loaded" : "Profile not loaded (starting will load it)", ok ? UiNotifyKind::Done : UiNotifyKind::Error);
    };
    if (scene == "aTitle") {
        if (now - g_profileSince > 6.0) { SetTitleResult(pa, false); finish(false, "the title didn't take START"); }
    } else if (scene == "aGuide") {
        LogGuide(pa);
        AnswerOkAlert(now);
        if (now - g_sceneSince > 20.0) { SceneSwitch(pa, kTitleDti); finish(false, "aGuide waited for an answer"); }
    } else if (scene == "aMainMenu" || scene == "aColorBar") {
        SceneSwitch(pa, kTitleDti);  // the game's own way back (aMainMenu result 6)
        finish(true, scene.c_str());
    } else {
        finish(false, ("went to " + scene).c_str());
    }
}

// ---------------------------------------------------------------- game thread
// Point the LP1 redirect at the level's tables (LP2 targets: none) and remember it in LPC.ini, so a restart and the
// screenshot names (shot.cpp) agree with what is loaded.
bool SameTables(const std::string& x, const std::string& y);  // below: same table set, file names compared
// Forge8 (ForgeCheck 20): Construct's play-test nav table (lpc\construct\bake\..., construct_bake_<map>_<n>.txt) is
// only for the reload Construct asks for: never kept in LPC.ini (the next start would path around blocks that aren't
// there) and dropped from any other warp (a pause-menu restart; Construct bakes again when you play-test)
std::string DropBakeTables(const std::string& tables) {
    std::string out, cur;
    for (size_t k = 0; k <= tables.size(); k++) {
        if (k == tables.size() || tables[k] == ';') {
            size_t sl = cur.find_last_of("\\/");
            std::string name = sl == std::string::npos ? cur : cur.substr(sl + 1);
            for (auto& c : name) c = (char)tolower((unsigned char)c);
            if (!cur.empty() && name.rfind("construct_bake_", 0) != 0) out += (out.empty() ? "" : ";") + cur;
            cur.clear();
        } else cur += tables[k];
    }
    return out;
}
bool ApplyTables(const WarpLevel& l) {
    std::string want = IsLp1Area(l) ? l.table : std::string();
    if (!ConstructBakeTables()) want = DropBakeTables(want);   // Forge8 (ForgeCheck 20)
    // Forge9m 2026-12-22: with a Construct profile (now or next) the tables are loaded again even when they are the
    // same, so the mission prefix (lp1\mission.cpp Lp1MissionPrefix) is rebuilt for the load
    const bool profile = ConstructProfileNext().kind != CProfile::Off || ConstructProfileNow().kind != CProfile::Off;
    if ((profile || !SameTables(Lp1CurrentTable(), want)) && !Lp1SetTable(want)) return false;  // every ";"-separated table, extras added by lp1_redirect
    // Forge9m 2026-12-22: Construct never writes the Continue state; what counts is the profile of the load this warp makes
    if (ConstructProgressBlocked() || ConstructProfileNext().kind != CProfile::Off) CProfileRefused("ini [LP1Test] Redirect");
    else WritePrivateProfileStringW(L"LP1Test", L"Redirect", Wide(DropBakeTables(want)).c_str(), (g_gameDir + L"\\LPC.ini").c_str());   // Forge8 (ForgeCheck 20)
    return true;
}

bool g_leavesLp1 = false;   // Mods1 2026-12-24 (WarpLeavesLp1)
void Direct(BYTE* planetArea, const WarpLevel& l) {  // under g_lock
    g_leavesLp1 = !IsLp1Area(l) && !Lp1CurrentTable().empty();
    if (!ApplyTables(l)) { SetState(WarpState::Failed, "failed: LP1 table not found: " + l.table); return; }
    unsigned before = 0;
    bool havePro = ReadProgress(&before);
    g_exitsAtRequest = g_exits;
    g_fromArea = StartsWith(CurrentScene(), "aArea_") || CurrentScene() == std::string("aEvent");
    if (!CallRequestArea(planetArea, l.episode, l.chapter)) {
        SetState(WarpState::Failed, "failed: requestArea raised an exception");
        return;
    }
    unsigned after = 0;
    if (havePro && ReadProgress(&after) && after != before) {
        WriteProgress(before);  // a warp is not progress: keep the save's furthest chapter as it was
        Log("warp: campaign progress put back %u -> %u", after, before);
    }
    g_target = l;
    g_last = l;
    g_haveLast = true;
    g_since = Now();
    g_retries = 0;
    char buf[200];
    sprintf_s(buf, "loading %s (%s)", l.label.c_str(), AreaName(FindArea(l.episode, l.chapter)));
    SetState(WarpState::Loading, buf);
}

// Turbo3 2026-12-24: a lost mission nobody answers (36 s) ends in LP2's own campaign menu. After an LP1 mission its tables
// were still loaded there, so an LP2 chapter started from that menu took LP1's files (chapter 1-0 is the area LP1 borrows).
// Solo only: in co-op the host's stage order rules the tables. LPC.ini keeps [LP1Test] Redirect as it is.
void LobbyDropStage(const std::string& from, const std::string& to) {
    if (to != "aCampaign" || (from != "aGameOver" && from != "aCampaignResult") || !WarpLobbyDrops()) return;
    std::string t = Lp1CurrentTable();
    if (t.empty() || Lp1CoopRoleNow() != Lp1CoopRole::None) return;
    bool ok = Lp1SetTable("");
    Log("warp: LP2's campaign menu after %s: LP1's tables %s (%s)", from.c_str(), ok ? "dropped" : "NOT dropped", t.c_str());
}

void Tick(BYTE* planetArea) {
    Lp1CoopFrame();   // CoopSync 2026-12-23: host publishes its stage, a guest follows the host's order (outside g_lock)
    { void NetStatusFrame(); NetStatusFrame(); }   // XliveSetup 2026-12-24: why co-op can't work, in one sentence (netstatus.cpp)
    double now = Now();
    std::string scene = CurrentScene();
    if (scene != g_lastScene) { LobbyDropStage(g_lastScene, scene); g_lastScene = scene; g_sceneSince = now; }
    char busyWhy[128] = "";
    int busy = Lp2ChangingArea(planetArea, busyWhy, sizeof(busyWhy));  // WarpSafe 2026-11-30
    bool stuckFail = StuckCheck(planetArea, now);  // Warp2 2026-12-03
    EnterCriticalSection(&g_lock);
    if (stuckFail) {
        // Warp2: a switch pending 2x the watchdog's limit that its recovery couldn't free: the warp in flight (or a
        // held one) fails now with the reason, instead of "loading" for 300 s / held for 120 s
        char buf[200];
        sprintf_s(buf, "the scene switch has been stuck for %.0f s (watchdog: see 'WARNING STUCK' in LPC.log)", now - g_pendSince);
        if (g_state == WarpState::Loading && !g_held) SetState(WarpState::Failed, std::string("failed: ") + buf + ": " + g_target.label);
        else if (g_held) { g_have = g_held = false; SetState(WarpState::Failed, std::string("failed: ") + buf + ": " + g_req.label + " dropped"); }
    }
    g_lp2Busy = busy == 1;
    if (g_lp2Busy) { g_settledSince = 0; g_lp2Why = busyWhy; }
    else if (!g_settledSince) g_settledSince = now;
    bool settling = g_lp2Busy || now - g_settledSince < kSettleSeconds;
    ProfileTick(planetArea, now, scene);  // Relay 2026-11-02
    AlertWatch(now, scene);
    if (!g_bootDone) {
        if (scene == "aTitle" && !g_titleFirst) g_titleFirst = now;
        bool profileBusy = g_profileWanted || g_profile == WarpProfile::Loading;
        if (InCampaign() ||
            (scene == "aTitle" && now - g_sceneSince >= 0.5 && (!profileBusy || now - g_titleFirst > 60.0))) {
            g_bootDone = true;
            if (g_heldSince) Log("warp: boot done (scene %s, %.1f s): the held direct runs now", scene.c_str(), now - g_heldSince);
        }
    }
    if (g_have && g_force && !g_bootDone && !g_directAnyScene) {
        if (!g_heldSince) {
            g_heldSince = now;
            Log("warp: %s held: the game is still starting (scene %s); it runs once the title is up", g_req.label.c_str(),
                scene.empty() ? "(start-up)" : scene.c_str());
        }
    } else if (g_have && settling && !g_warpAnyTime) {
        // WarpSafe 2026-11-30: LP2 is changing area (a chapter end's NEXT LEVEL, a restart, our own previous warp):
        // a requestArea now would load the new area's numbers into the one still loading (Lp2ChangingArea). Hold it.
        if (!g_held) {
            g_held = true;
            g_heldAt = now;
            SetState(WarpState::Loading, "held: LP2 is still changing area (" + g_lp2Why + " in " + scene + "): " +
                                             g_req.label + " runs when it is done");
        } else if (now - g_heldAt > kHoldMaxSeconds) {
            g_have = g_held = false;
            SetState(WarpState::Failed, "failed: LP2 was still changing area after 120 s (" + g_lp2Why + "): " + g_req.label + " dropped");
        }
    } else if (g_have) {
        if (g_held) {
            Log("warp: LP2 settled after %.1f s (scene %s): %s runs now", now - g_heldAt, scene.c_str(), g_req.label.c_str());
            g_held = false;
        }
        g_heldSince = 0;
        g_have = false;
        WarpLevel l = g_req;
        bool force = g_force;
        g_force = false;
        if (InCampaign() || force) {
            g_opts = WarpStartOptions();  // Relay: start options are for title starts only
            Lp1CoopHostWarping(l);   // CoopSync 2026-12-23: in a session the host's guests load along
            Direct(planetArea, l);
        } else if (scene == "aTitle") {
            // Relay 2026-11-02: direct (title START by its result, aGuide loads the save, then requestArea) unless the
            // options ask for the menu macro, which plays LP2's menus with the new table on
            g_runOpts = g_opts;
            g_opts = WarpStartOptions();
            g_fallback = g_backToTitle = false;
            g_startedAt = now;
            if (!ApplyTables(l)) {
                SetState(WarpState::Failed, "failed: LP1 table not found: " + l.table);
            } else {
                g_target = l;
                g_last = l;
                g_haveLast = true;
                g_since = now;
                g_sawMacro = false;
                // aGuide signs in and loads the save for the GFWL user = player 1's pad index (sPlanetGuide +0x20, set
                // by 0x00805470 from sPlanetPad +0x7E4). Only user 0 is signed in (xlive: "Player1", the save folder);
                // with user 1 aGuide opens the sign-in UI and waits for a notification that never comes in the
                // background (tested). So aGuide runs with pad 0; the chosen device is set right before requestArea.
                g_skipGuide = g_runOpts.direct && g_profile == WarpProfile::Loaded;
                if (!g_skipGuide) ApplyPad(0);
                if (g_skipGuide) {  // the profile is loaded already: straight from aTitle (below)
                    g_titleMode = TitleMode::Direct;
                    g_quiet = true;
                    SetState(WarpState::Menus, "direct start from the title: " + l.label);
                } else if (g_runOpts.direct && SetTitleResult(planetArea, true)) {
                    g_quiet = true;
                    g_titleMode = TitleMode::Direct;
                    LogSession("at the title");
                    SetState(WarpState::Menus, "direct start from the title: " + l.label + " (title START, then aGuide loads the save)");
                } else {
                    if (g_runOpts.direct) { g_fallback = true; Log("warp: direct start: no aTitle / uIdTitle on the scene stack, using the menu macro"); }
                    g_titleMode = TitleMode::Macro;
                    QuickStartRequest(true);
                    SetState(WarpState::Menus, "starting from the title: " + l.label);
                }
            }
        } else {
            SetState(WarpState::Failed, "failed: not in gameplay or on the title screen (scene " + scene + ")");
        }
    }
    if (g_state == WarpState::Idle && g_backToTitle && (scene == "aMainMenu" || scene == "aColorBar")) {
        g_backToTitle = false;  // a direct start cancelled during its set-up: back to the title, where our menu is
        Log("warp: cancelled direct start: %s -> aTitle", scene.c_str());
        SceneSwitch(planetArea, kTitleDti);
    } else if (g_backToTitle && now - g_since > 30.0) g_backToTitle = false;
    if (g_state == WarpState::Menus && g_titleMode == TitleMode::Direct) {
        double inScene = now - g_sceneSince;
        auto proceed = [&](const char* how) {
            ApplyPad(g_runOpts.pad);
            ApplyDifficulty(g_runOpts.difficulty);
            ApplyRules(g_runOpts);
            ApplySession(g_target);
            LogSession(how);
            g_titleMode = TitleMode::None;
            g_quiet = false;
            Direct(planetArea, g_target);
        };
        if (scene == "aTitle" && g_skipGuide) {
            proceed("from aTitle (profile loaded at the title)");
        } else if (scene == "aTitle") {
            if (now - g_since > 6.0) {
                g_quiet = false;  // the title didn't take the START result: undo it, let the macro play the menus
                SetTitleResult(planetArea, false);
                g_fallback = true;
                g_titleMode = TitleMode::Macro;
                g_since = now;
                g_sawMacro = false;
                QuickStartRequest(true);
                SetState(WarpState::Menus, "direct start: the title didn't move on in 6 s; playing LP2's menus instead");
            }
        } else if (scene == "aGuide") {
            LogGuide(planetArea);
            AnswerOkAlert(now);
            if (inScene > 20.0) {  // a save prompt or sign-in alert waits for input we don't give: go on without it
                Log("warp: direct start: aGuide still busy after 20 s (a prompt?), loading the level from aGuide");
                proceed("from aGuide (save step not finished)");
            }
        } else if (scene == "aMainMenu" || scene == "aColorBar") {
            proceed(scene == "aMainMenu" ? "from aMainMenu" : "from aColorBar");
        } else {
            g_titleMode = TitleMode::None;
            g_quiet = false;
            SetState(WarpState::Failed, "failed: direct start went to " + scene + " instead of aGuide / aMainMenu");
        }
    } else if (g_state == WarpState::Menus) {
        // Relay 2026-11-02: the macro path: our difficulty on LP2's campaign screens, before Create Game and the
        // lobby read it (the lobby's DIFF row then shows it)
        if (g_runOpts.difficulty >= 0 && (scene == "aCampaign" || scene == "aCampaignLobby" || scene == "aCampaignLobbySplit"))
            ApplyDifficulty(g_runOpts.difficulty), ApplyRules(g_runOpts);
        if (QuickStartActive()) g_sawMacro = true;
        if (g_sawMacro && QuickStartFinished()) {
            const char* want = AreaName(FindArea(g_target.episode, g_target.chapter));
            if (want && CurrentArea() != std::string(want)) Direct(planetArea, g_target);  // e.g. an LP2 chapter: one more hop
            else SetState(WarpState::Done, "in " + g_target.label + " (via the menus)");
        } else if (g_sawMacro && !QuickStartActive()) {
            char st[160];
            QuickStartStatusText(st, sizeof(st));
            SetState(WarpState::Failed, std::string("failed: quick start ") + st);
        } else if (!g_sawMacro && now - g_since > 10.0) {
            SetState(WarpState::Failed, "failed: the menu macro didn't start (game window in the background?)");
        }
    } else if (g_state == WarpState::Loading && !g_held) {  // WarpSafe: a held request is not loading yet
        const char* want = AreaName(FindArea(g_target.episode, g_target.chapter));
        // the old area really went (a reload of the same area included); from the results / title screens there is
        // no campaign area to exit, so only the new area's readiness counts
        bool exited = g_exits != g_exitsAtRequest || !g_fromArea;
        bool pending = SwitchPending(planetArea);
        if (!exited && !pending && now - g_since > 0.5 && g_retries < 3 && !g_lp2Busy) {  // never ask mid-change
            // something replaced our request before the switch ran (an area script starting an event, say): ask again
            g_retries++;
            Log("warp: the switch didn't happen (scene %s), requesting again (%d)", scene.c_str(), g_retries);
            CallRequestArea(planetArea, g_target.episode, g_target.chapter);
            g_since = now;
        } else if (want && exited && TopAreaReady(planetArea, want)) {
            char buf[200];
            sprintf_s(buf, "in %s after %.1f s", g_target.label.c_str(), now - g_since);
            SetState(WarpState::Done, buf);
            LogSession("in the level");
        } else if (now - g_since > 300.0) {  // long enough for an unskipped opening cutscene
            SetState(WarpState::Failed, "failed: the area didn't load within 300 s (scene " + scene + ")");
        }
    }
    LeaveCriticalSection(&g_lock);
}

// Scripted tests: a text file game\LP2\LPC.warp with one command ("lp1 104", "lp2 2 1", "table redirect_x.txt",
// "reload") is run and deleted (checked twice a second, [Dev] Enabled=1 only). Lets test scripts and other sessions
// warp without clicking through the picker.
void PollCommandFile() {
    static double next;
    double now = Now();
    if (now < next) return;
    next = now + 0.5;
    if (!DevEnabled()) return;
    std::wstring path = g_gameDir + L"\\LPC.warp";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    char line[256] = {};
    if (FILE* f = _wfopen(path.c_str(), L"rb")) { fgets(line, sizeof(line), f); fclose(f); }
    DeleteFileW(path.c_str());
    if (DoorEnabled() && _strnicmp(line, "direct", 6)) {  // dev door on ("direct" stays here: an experiment): the line goes through the door's queue (logged, claim-checked, one at a time)
        std::string l(line), why;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && !DoorSubmitText("warp " + l, "LPC.warp", &why)) Log("warp: LPC.warp '%s' refused: %s", l.c_str(), why.c_str());
        return;
    }
    char cmd[32] = {}, arg[200] = {};
    int a = 0, b = 0;
    sscanf_s(line, "%31s", cmd, (unsigned)sizeof(cmd));
    std::string why;
    bool ok = false;
    if (!_stricmp(cmd, "lp1") && sscanf_s(line, "%*s %d", &a) == 1) ok = WarpToLp1(a, &why);
    else if (!_stricmp(cmd, "lp2") && sscanf_s(line, "%*s %d %d", &a, &b) == 2) ok = WarpToLp2(a, b, &why);
    else if (!_stricmp(cmd, "table") && sscanf_s(line, "%*s %199s", arg, (unsigned)sizeof(arg)) == 1) ok = WarpToLp1Table(arg, &why);
    else if (!_stricmp(cmd, "reload")) ok = WarpReload(&why);
    else if (!_stricmp(cmd, "direct") && sscanf_s(line, "%*s %d %d", &a, &b) == 2 && FindArea(a, b) >= 0) {
        // experiment: requestArea from any scene (e.g. the title), skipping the menus' session set-up
        WarpLevel l;
        l.label = "direct " + std::to_string(a) + "-" + std::to_string(b);
        l.episode = a;
        l.chapter = b;
        if (a == 1 && b == 8) l.table = Lp1CurrentTable();
        EnterCriticalSection(&g_lock);
        g_req = l;
        g_have = g_force = ok = true;
        InterlockedIncrement(&g_requests);   // Warp2
        LeaveCriticalSection(&g_lock);
    }
    else why = "unknown command";
    Log("warp: LPC.warp '%s': %s%s", cmd, ok ? "queued" : "refused: ", ok ? "" : why.c_str());
}

// LiveUnit 2026-11-30: area-exit hooks (AreaExitAddHook, lpc.h): our modules forget their raw unit pointers here, on
// the game thread, before LP2 frees the old area's units (the tracer's stale-pointer sweep: notes\engine\areas-and-loading.md)
struct ExitHook { void (*fn)(); const char* name; };
ExitHook g_exitHooks[64];
volatile LONG g_exitHookN;
bool RunExitHook(const ExitHook& h) {   // our own code (no LP2 calls): a plain __try
    __try { h.fn(); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void __fastcall hkAreaExit(BYTE* self, void* edx) {
    LONG n = InterlockedIncrement(&g_exits);
    if (g_state == WarpState::Loading) Log("warp: area exit %ld (old area going)", n);
    for (LONG i = 0; i < g_exitHookN && i < 64; i++)
        if (!RunExitHook(g_exitHooks[i])) Log("warp: ERROR area-exit hook '%s' faulted", g_exitHooks[i].name);
    Log("warp: area exit %ld: %ld area-exit hook(s) ran (thread %lu)", n, (long)g_exitHookN, GetCurrentThreadId());
    oAreaExit(self, edx);
}

void __fastcall hkAreaMove(BYTE* self, void* edx) {
    struct On { On() { g_lpcAreaMoveOn = 1; } ~On() { g_lpcAreaMoveOn = 0; } } on;
    Lp2LockSnap lockSnap;   // Hang 2026-11-25: a lock our frame work leaks is given back before LP2's update
    rb::NoteFrame();   // Turbo3 2026-12-23: how old the camera is, in frames (rb::CameraIfFresh)
    DkGameThread();   // DebugKit 2026-11-29: the spike watch samples this thread in late frames
    { DK_SCOPE("ours: debugkit test spike (door)"); SpikeSafePoint(); }  // DebugKit 2026-11-29: door spikes test <ms>
    { DK_SCOPE("ours: SpawnFrame"); SpawnFrame(); }     // Armory 2026-11-02: queued spawn / give-weapon requests (dev\spawn.cpp)
    { DK_SCOPE("ours: Lp1BanderoFrame"); Lp1BanderoFrame(); }   // Bandero 2026-12-22: Bandero's pistol in the cPlayer record (lp1\lp1_bandero.cpp)
    { DK_SCOPE("ours: DevRoomFrame"); DevRoomFrame(); }
    { DK_SCOPE("ours: CoopFrame"); CoopFrame(); }   // coopdoor 2026-12-23: door coop host / join drives LP2's campaign menus (dev\coop.cpp)   // Lab 2026-11-03: dev room party off / light switch (dev\devroom.cpp)
    { DK_SCOPE("ours: door safe point (all)"); DoorSafePoint(); }  // dev door: queued changes are applied here, one per frame, before the area update
    { DK_SCOPE("ours: ConstructProfileFrame"); ConstructProfileFrame(); }  // Forge9m 2026-12-22: Construct profile ends, LP2 EMPTY sweep, progress guard (dev\construct_profile.cpp)
    { DK_SCOPE("ours: Lp1MissionFrame"); Lp1MissionFrame(); }  // Forge 2026-11-02: LP1 mission runtime (src\lp1\mission.cpp), [LP1Test] Mission=1
    { DK_SCOPE("ours: Lp1VoiceFrame"); Lp1VoiceFrame(); }    // Chime 2026-11-02: LP1 radio voices + audio cues (src\lp1\lp1_voice.cpp), [LP1Test] Voices=1
    { DK_SCOPE("ours: Lp1WeatherFrame"); Lp1WeatherFrame(); }  // Horizon 2026-11-02: LP1 per-zone weather (src\lp1_weather.cpp), [LP1Test] Weather=1
    { DK_SCOPE("ours: Lp1SceneryFrame"); Lp1SceneryFrame(); }  // Horizon 2026-11-02: LP1 scripted scenery (src\lp1_scenery.cpp), [LP1Test] SceneryRules=1
    { DK_SCOPE("ours: Lp1LightsFrame"); Lp1LightsFrame(); }   // Lumen2 2026-11-04: [LP1Look] Brightness (src\lp1\lp1_lights.cpp)
    { DK_SCOPE("ours: Lp1InteriorFrame"); Lp1InteriorFrame(); }  // Lumen3 2026-11-06: LP1 filter inside interiors (src\lp1\lp1_interior.cpp), [LP1Look] InteriorFilter=1
    { DK_SCOPE("ours: Lp1SnowMoundFrame"); Lp1SnowMoundFrame(); }  // Cache 2026-11-02: snow-coloured dig mounds in LP1 stages (src\lp1_snowmound.cpp), [LP1Test] SnowMounds=1
    { DK_SCOPE("ours: CustomGameThread"); CustomGameThread(); }  // Tailor 2026-11-02: loadout screen commits + LP2 save request (ui\ui_custom.cpp)
    { DK_SCOPE("ours: ModsFrame"); ModsFrame(); }  // Mods1 2026-12-23: gameplay modifiers (src\mods.cpp)
    { DK_SCOPE("ours: TengSupplierFrame"); TengSupplierFrame(); }  // Supplier 2026-11-26: [Rules] TEngSupplier changed mid-game (src\teng_supplier.cpp)
    { DK_SCOPE("ours: IngameGameThread"); IngameGameThread(); }  // Atrium 2026-11-02: in-game pause menu: pause/unpause, restarts, quit, stats (ui\ui_ingame.cpp)
    { DK_SCOPE("ours: MusicGameThread"); MusicGameThread(); }   // Chorus 2026-11-02: menu music (ui\ui_music.cpp)
    { DK_SCOPE("ours: ui::KeysGameThread"); ui::KeysGameThread(); }  // Keys 2026-11-02: LP2 key binds -> LP2's config, live map and save (ui\ui_keys.cpp)
    { DK_SCOPE("ours: UiHudGameThread"); UiHudGameThread(); }     // Nameplates 2026-11-28: partners' line of sight for the HUD nameplates (ui\ui_hud.cpp)
    { DK_SCOPE("ours: ConstructFrame"); ConstructFrame(); }   // Forge1 2026-12-08: Construct edit / play (dev/construct.cpp), [Construct] Enabled=1
    { DK_SCOPE("ours: LPC.warp poll"); PollCommandFile(); }
    { DK_SCOPE("ours: warp tick"); Tick(self); }
    Lp2LockSettle(lockSnap, "our frame work (warp hkAreaMove)");
    { DK_SCOPE("lp2: area update"); oAreaMove(self, edx); }  // DebugKit 2026-11-29: LP2's sPlanetArea update
}

// ---------------------------------------------------------------- level list
CRITICAL_SECTION g_listLock;
bool g_built;
std::vector<WarpLevel> g_levels, g_levelsTests;

// Kit 2026-12-04: nativePC\lpc\ready.txt (warp.h "LP1 stages still converting")
SRWLOCK g_readyLock = SRWLOCK_INIT;
struct ReadyList { bool checked = false, exists = false, building = false; ULONGLONG at = 0; FILETIME wt{}; std::vector<int> ids; };
ReadyList g_ready;

void ReadyRefresh() {  // caller holds g_readyLock exclusive
    ULONGLONG now = GetTickCount64();
    if (g_ready.checked && now - g_ready.at < 1000) return;
    g_ready.checked = true;
    g_ready.at = now;
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\ready.txt";
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) {
        if (g_ready.exists) Log("lp1: ready.txt gone: every LP1 stage counts as ready");
        g_ready.exists = g_ready.building = false;
        g_ready.ids.clear();
        return;
    }
    if (g_ready.exists && CompareFileTime(&a.ftLastWriteTime, &g_ready.wt) == 0) return;
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return;  // being replaced right now: keep what we had, look again in a second
    std::vector<int> ids;
    bool building = false;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') { if (strstr(line, "building")) building = true; continue; }
        if ((line[0] == 's' || line[0] == 'S') && isdigit((unsigned char)line[1])) ids.push_back(atoi(line + 1));
    }
    fclose(f);
    g_ready.exists = true;
    g_ready.wt = a.ftLastWriteTime;
    if (ids.size() != g_ready.ids.size() || building != g_ready.building)
        Log("lp1: ready.txt: %s, %u LP1 stages ready", building ? "still converting" : "done", (unsigned)ids.size());
    g_ready.ids.swap(ids);
    g_ready.building = building;
}

std::string GameDirA() {
    char buf[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, g_gameDir.c_str(), -1, buf, MAX_PATH, nullptr, nullptr);
    return buf;
}

std::string FileOf(const std::string& t) {
    size_t s = t.find_last_of("\\/");
    return s == std::string::npos ? t : t.substr(s + 1);
}

// A table set as in stages.txt / [LP1Test] Redirect ("lpc\\a.txt;lpc\\b.txt": since 2026-11-01 a stage can carry its
// scenery table plus its LP1 sound table) as lower-case file names, in order.
std::vector<std::string> Files(const std::string& tables) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= tables.size();) {
        size_t b = tables.find(';', a);
        if (b == std::string::npos) b = tables.size();
        std::string t = tables.substr(a, b - a);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
        if (!t.empty()) {
            t = FileOf(t);
            for (auto& c : t) c = (char)tolower((unsigned char)c);
            out.push_back(t);
        }
        a = b + 1;
    }
    return out;
}
bool SameTables(const std::string& x, const std::string& y) { return Files(x) == Files(y); }

int StageFrom(const std::string& label, const std::string& file) {  // "(s104)" in the label, else "_s104.txt"
    size_t p = label.find("(s");
    if (p != std::string::npos && p + 5 < label.size() && isdigit((unsigned char)label[p + 2])) return atoi(label.c_str() + p + 2);
    p = file.rfind("_s");
    if (p != std::string::npos && p + 2 < file.size() && isdigit((unsigned char)file[p + 2])) return atoi(file.c_str() + p + 2);
    return 0;
}

void Build() {
    std::string dir = GameDirA() + "\\nativePC\\lpc\\";
    std::vector<std::string> files;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "redirect_*.txt").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do files.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    auto exists = [&](const std::string& f) {
        for (auto& a : files) if (!_stricmp(a.c_str(), f.c_str())) return true;
        return false;
    };
    // nativePC\lpc\stages.txt: "label <TAB> table <TAB> description", campaign order; empty table = plain LP2 prologue
    if (FILE* f = fopen((dir + "stages.txt").c_str(), "rb")) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s.empty() || s[0] == '#') continue;
            size_t t1 = s.find('\t'), t2 = t1 == std::string::npos ? t1 : s.find('\t', t1 + 1);
            WarpLevel l;
            l.label = s.substr(0, t1);
            // the table column may hold several tables ("lpc\a.txt;lpc\b.txt"): keep them all, in order (first match wins)
            std::vector<std::string> set = Files(t1 == std::string::npos ? "" : s.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1));
            l.what = t2 == std::string::npos ? "" : s.substr(t2 + 1);
            bool missing = false;
            for (auto& f : set) {
                if (!exists(f)) { missing = true; Log("warp: stages.txt: %s: table %s not found, row skipped", l.label.c_str(), f.c_str()); }
                l.table += (l.table.empty() ? "lpc\\" : ";lpc\\") + f;
            }
            if (missing && !Lp1StagesBuilding()) continue;  // Kit 2026-12-04: still converting = listed, WarpTo refuses it
            if (!set.empty()) l.lp1Stage = StageFrom(l.label, set[0]);
            g_levels.push_back(l);
        }
        fclose(f);
    }
    bool havePrologue = false;
    for (auto& l : g_levels) if (l.table.empty()) havePrologue = true;
    if (!havePrologue) g_levels.insert(g_levels.begin(), WarpLevel{"LP2 - Prologue (aArea_1_08)", "LP2's own first area.", "", 1, 8, 0, false});
    // Lab 2026-11-03: the dev room (work\lp1-port\dev_room.py, notes\dev-room.md), neutral light
    if (exists("redirect_dev.txt") && exists("redirect_devlight_neutral.txt"))
        g_levels.push_back(WarpLevel{"Dev room (our test level)", "Lab's test level: grid floor, ledges 2-20 m, ramps, snow, firing range, VS bay, arena. notes\\dev-room.md",
                                     "lpc\\redirect_devlight_neutral.txt;lpc\\redirect_dev.txt", 1, 8, 0, false});
    // LP2 chapters from the area table (episodes 1-6, without the prologue / epilogue cutscene entries)
    static const char* kCutsceneOnly[] = {"aArea_2_18", "aArea_4_06", "aArea_6_22", "aArea_6_24", "aArea_6_25",
                                          "aArea_6_26", "aArea_6_23", "aArea_6_06", "aArea_6_27", "aArea_6_28"};
    for (int i = 1; i < kAreaCount; i++) {
        const BYTE* e = (const BYTE*)(kAreaTable + i * 16);
        const char* nm = AreaName(i);
        if (!nm || e[1] < 1 || e[1] > 6 || e[3] == 0 || e[3] == 99) continue;
        if (e[1] == 1 && e[3] == 8 && havePrologue) continue;  // listed above as "LP2 - Prologue"
        bool dup = false;
        for (auto& l : g_levels) dup |= l.lp1Stage == 0 && l.episode == e[1] && l.chapter == e[3] && l.table.empty() && !(e[1] == 1 && e[3] == 8);
        if (dup) continue;  // the table's last row repeats aArea_1_01 as a fallback
        bool cut = false;
        for (auto* c : kCutsceneOnly) cut |= !strcmp(c, nm);
        char label[160];
        sprintf_s(label, "LP2 - Episode %d, part %d - %s%s", e[1], e[2], nm, cut ? " (cutscene)" : "");
        WarpLevel l;
        l.label = label;
        l.what = cut ? "LP2 chapter that is mostly a cutscene." : "LP2's own chapter, unchanged.";
        l.episode = e[1];
        l.chapter = e[3];
        g_levels.push_back(l);
    }
    g_levelsTests = g_levels;
    for (auto& f : files) {
        bool known = false;
        for (auto& l : g_levels)
            for (auto& x : Files(l.table)) known |= !_stricmp(x.c_str(), f.c_str());
        if (known) continue;
        WarpLevel l;
        l.label = "test: " + f;
        l.what = "Developer test table (notes\\lp1-map-test*.md).";
        l.table = "lpc\\" + f;
        l.lp1Stage = StageFrom("", f);
        l.test = true;
        g_levelsTests.push_back(l);
    }
    g_built = true;
    Log("warp: %u levels (%u with test tables)", (unsigned)g_levels.size(), (unsigned)g_levelsTests.size());
}

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

// ---------------------------------------------------------------- picker (the overlay's Quick start section)
int g_pick = -1;
bool g_showTests;

void Preselect(const std::vector<WarpLevel>& list) {
    if (g_pick >= 0 && g_pick < (int)list.size()) return;
    g_pick = 0;
    EnterCriticalSection(&g_lock);
    bool haveLast = g_haveLast;
    WarpLevel last = g_last;
    LeaveCriticalSection(&g_lock);
    std::string cur = Lp1CurrentTable();
    for (int i = 0; i < (int)list.size(); i++) {
        if (haveLast ? (list[i].label == last.label) : (!cur.empty() && SameTables(list[i].table, cur))) { g_pick = i; break; }
    }
}

void LoadPick(const std::vector<WarpLevel>& list) {
    if (g_pick < 0 || g_pick >= (int)list.size()) return;
    std::string why;
    if (WarpTo(list[g_pick], &why)) {
        OverlaySetOpen(false);  // close the overlay so the level starts with the game's input
    } else {
        EnterCriticalSection(&g_lock);
        SetState(WarpState::Failed, "not started: " + why);
        LeaveCriticalSection(&g_lock);
    }
}

}  // namespace

// ================================================================ API
unsigned AreaExitCount() { return (unsigned)g_exits; }  // lp1_area_script.cpp: re-decide per area instance

void AreaExitAddHook(void (*fn)(), const char* name) {   // LiveUnit 2026-11-30 (install time, before gameplay)
    if (!fn) return;
    for (LONG i = 0; i < g_exitHookN; i++) if (g_exitHooks[i].fn == fn) return;
    if (g_exitHookN >= 64) { Log("warp: ERROR too many area-exit hooks (%s)", name ? name : "?"); return; }
    g_exitHooks[g_exitHookN] = {fn, name ? name : "?"};
    InterlockedIncrement(&g_exitHookN);
}

const std::vector<WarpLevel>& WarpLevels(bool withTests) {
    EnterCriticalSection(&g_listLock);
    if (!g_built) Build();
    LeaveCriticalSection(&g_listLock);
    return withTests ? g_levelsTests : g_levels;
}

bool WarpCanStart(std::string* why) {
    std::string scene = CurrentScene();
    if (g_profile == WarpProfile::Loading) { if (why) *why = "loading your profile (a second)"; return false; }  // Relay
    if (InCampaign() || scene == "aTitle") {
        if (scene == "aTitle" && QuickStartActive()) { if (why) *why = "the menu macro is already running"; return false; }
        return true;
    }
    if (why) *why = "only from gameplay (a campaign area) or the title screen; now in " + scene;
    return false;
}

static bool SceneToTitle() {   // sPlanetArea vtable +0x24 (0x0083C6D0, __thiscall, MtDTI*): the pause menu's quit uses it too
    __try {
        void* pa = *(void**)0x018D0CD4;
        if (!pa) return false;
        ((void(__thiscall*)(void*, void*))0x0083C6D0)(pa, (void*)0x01855294);   // aTitle::DTI
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// LP2's campaign menu leaves its own rules behind: no AI partners (sNetRuleMediator aiSlot +0x72 = 0, so 1 player instead
// of 4) and friendly fire 2 (+0x64). A game just started has 3 and 0 (initWork 0x00821D80); compared +0x20..+0x140.
static void FreshRules() {
    __try {
        BYTE* rule = *g_ppSNetRule;
        if (rule) { rule[0x72] = 3; *(unsigned*)(rule + 0x64) = 0; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// Turbo3 2026-12-24: out of LP2's campaign menus (a lost mission ends there) back to the title, where warps work again.
// For the test runner (door "warp title"); game thread.
bool WarpTitle(std::string* why) {
    std::string scene = CurrentScene();
    if (scene == "aTitle") return true;
    static const char* from[] = {"aCampaign", "aCampaignList", "aCampaignLobby", "aCampaignLobbySplit", "aMainMenu"};
    for (auto* f : from)
        if (scene == f) {
            bool ok = SceneToTitle();
            if (ok) FreshRules();
            Log("warp: %s -> title %s (door)", f, ok ? "requested" : "FAILED");
            if (!ok) *why = "the scene change failed";
            return ok;
        }
    *why = "warp title: only from the campaign menus; now in " + scene;
    return false;
}

bool Lp1StageReady(int stage) {
    AcquireSRWLockExclusive(&g_readyLock);
    ReadyRefresh();
    bool ok = !g_ready.exists;
    for (int id : g_ready.ids) if (id == stage) ok = true;
    ReleaseSRWLockExclusive(&g_readyLock);
    return ok;
}
bool Lp1StagesBuilding() {
    AcquireSRWLockExclusive(&g_readyLock);
    ReadyRefresh();
    bool b = g_ready.exists && g_ready.building;
    ReleaseSRWLockExclusive(&g_readyLock);
    return b;
}
bool Lp1ReadyListed() {
    AcquireSRWLockExclusive(&g_readyLock);
    ReadyRefresh();
    bool b = g_ready.exists;
    ReleaseSRWLockExclusive(&g_readyLock);
    return b;
}

bool WarpTo(const WarpLevel& level, std::string* why) {
    if (level.lp1Stage > 0 && !Lp1StageReady(level.lp1Stage)) {  // Kit 2026-12-04: its files aren't all there yet
        bool building = Lp1StagesBuilding();
        char b[200];
        if (building) sprintf_s(b, "s%d is still being converted by setup; it can be played once that is done", level.lp1Stage);
        else sprintf_s(b, "s%d wasn't converted (see the setup log); run Setup.bat again", level.lp1Stage);
        if (why) *why = b;
        char t[96];
        sprintf_s(t, building ? "Stage s%d is still converting" : "Stage s%d isn't converted", level.lp1Stage);
        UiNotify(t, UiNotifyKind::Error);
        Log("warp: refused %s: %s", level.label.c_str(), b);
        return false;
    }
    if (FindArea(level.episode, level.chapter) < 0) { if (why) *why = "no such area"; return false; }
    if (!oAreaMove) { if (why) *why = "warp not installed"; return false; }
    if (Lp1CoopBlocksWarp(level, why)) return false;   // CoopSync 2026-12-23: a guest follows the host's orders only
    if (!WarpCanStart(why)) return false;
    EnterCriticalSection(&g_lock);
    g_req = level;
    g_have = true;
    g_text = "queued: " + level.label;
    InterlockedIncrement(&g_requests);   // Warp2
    LeaveCriticalSection(&g_lock);
    Log("warp: request %s (ep %d ch %d, table '%s') in scene %s", level.label.c_str(), level.episode, level.chapter,
        level.table.c_str(), CurrentScene());
    return true;
}

bool WarpLeavesLp1() { return g_leavesLp1 && g_state == WarpState::Loading; }
bool WarpToLp2(int episode, int chapter, std::string* why) {
    for (auto& l : WarpLevels(false))
        if (l.lp1Stage == 0 && l.table.empty() && l.episode == episode && l.chapter == chapter) return WarpTo(l, why);
    WarpLevel l;  // not in the list (e.g. a cutscene entry): still allowed if the area table has it
    char label[64];
    const char* nm = AreaName(FindArea(episode, chapter));
    sprintf_s(label, "LP2 - %s", nm ? nm : "?");
    l.label = label;
    l.episode = episode;
    l.chapter = chapter;
    return WarpTo(l, why);
}

bool WarpToLp1(int stage, std::string* why) {
    for (auto& l : WarpLevels(true))
        if (l.lp1Stage == stage && !l.test) return WarpTo(l, why);
    for (auto& l : WarpLevels(true))
        if (l.lp1Stage == stage) return WarpTo(l, why);
    if (why) { char b[64]; sprintf_s(b, "no LP1 stage s%d in stages.txt", stage); *why = b; }
    return false;
}

bool WarpToLp1Table(const std::string& table, std::string* why) {
    // a whole set ("lpc\a.txt;lpc\b.txt", e.g. Lp1CurrentTable()) matches the level with exactly that set; a single
    // file also matches the level whose set contains it (e.g. the scenery table of a stage that also has a sound table)
    std::vector<std::string> want = Files(table);
    if (want.empty()) { if (why) *why = "no table given"; return false; }
    for (auto& l : WarpLevels(true))
        if (!l.table.empty() && Files(l.table) == want) return WarpTo(l, why);
    if (want.size() == 1)
        for (auto& l : WarpLevels(true))
            for (auto& x : Files(l.table))
                if (x == want[0]) return WarpTo(l, why);
    // Tester 2026-11-02: any other set whose files all exist under nativePC\lpc loads as an ad-hoc LP1 level
    // (e.g. "table redirect_x.txt;redirect_env_full_s131.txt;redirect_sound_s131.txt" from LPC.warp)
    WarpLevel l;
    for (auto& f : want) {
        if (GetFileAttributesW((g_gameDir + L"\\nativePC\\lpc\\" + Wide(f)).c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (why) *why = "table not found under nativePC\\lpc: " + f;
            return false;
        }
        l.table += (l.table.empty() ? "lpc\\" : ";lpc\\") + f;
    }
    l.label = "LP1 tables " + l.table;
    l.lp1Stage = StageFrom(l.label, want[0]);
    l.test = true;
    return WarpTo(l, why);
}

bool WarpReload(std::string* why) {
    EnterCriticalSection(&g_lock);
    bool have = g_haveLast;
    WarpLevel l = g_last;
    LeaveCriticalSection(&g_lock);
    if (!have) {  // nothing warped yet: reload what is loaded
        std::string t = Lp1CurrentTable();
        if (!t.empty()) return WarpToLp1Table(t, why);
        return WarpToLp2(1, 8, why);
    }
    return WarpTo(l, why);
}

WarpState WarpStatus(std::string* text) {
    EnterCriticalSection(&g_lock);
    WarpState s = g_state;
    if (text) *text = g_text;
    LeaveCriticalSection(&g_lock);
    return s;
}

void WarpCancel() {
    EnterCriticalSection(&g_lock);
    g_have = false;
    g_held = false;  // WarpSafe
    if (g_state == WarpState::Menus && g_titleMode == TitleMode::Direct) g_backToTitle = true;  // Relay: see Tick
    else if (g_state == WarpState::Menus) QuickStartRequest(false);
    g_titleMode = TitleMode::None;
    g_quiet = false;
    if (g_state == WarpState::Menus || g_state == WarpState::Loading) SetState(WarpState::Idle, "cancelled");
    LeaveCriticalSection(&g_lock);
}

bool WarpKeepPartners() {
    int v = g_keepPartners;
    if (v < 0) g_keepPartners = v = (int)GetPrivateProfileIntW(L"Rules", L"KeepPartners", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return v != 0;
}
void WarpKeepPartnersSet(bool on) { g_keepPartners = on; }
bool WarpLobbyDrops() {
    int v = g_lobbyDrops;
    if (v < 0) g_lobbyDrops = v = (int)GetPrivateProfileIntW(L"LP1Test", L"LobbyDropsStage", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return v != 0;
}
void WarpLobbyDropsSet(bool on) { g_lobbyDrops = on; }
void WarpSetStartOptions(const WarpStartOptions& o) {  // Relay 2026-11-02
    EnterCriticalSection(&g_lock);
    g_opts = o;
    LeaveCriticalSection(&g_lock);
}

bool WarpApplyDifficulty(int d) { return ApplyDifficulty(d); }   // Diff1 2026-12-09
int WarpDifficultyNow() {
    __try { BYTE* info = *g_ppInfo; return info ? info[0x5E0] : -1; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int WarpDifficultyFromMenu(int i) {  // Easy, Normal, Hard, Extreme -> LP2's 3, 0, 1, 2
    static const int k[] = {3, 0, 1, 2};
    return i >= 0 && i < 4 ? k[i] : -1;
}

WarpProgressInfo WarpProgress() {
    WarpProgressInfo p;
    EnterCriticalSection(&g_lock);
    p.state = g_state;
    p.scene = CurrentScene();
    p.seconds = g_startedAt > 0 ? Now() - g_startedAt : 0;
    p.direct = g_titleMode == TitleMode::Direct || (g_runOpts.direct && !g_fallback);
    p.fallback = g_fallback;
    const char* area = AreaName(FindArea(g_target.episode, g_target.chapter));
    if (g_state == WarpState::Menus && g_titleMode == TitleMode::Direct) {
        p.step = 1;
        p.stepText = p.scene == "aTitle" ? "Starting from the title" : p.scene == "aGuide" ? "Loading your save" : "Setting up the session";
    } else if (g_state == WarpState::Menus) {
        p.step = 1;
        p.stepText = std::string(g_fallback ? "Going through LP2's menus (fallback): " : "Going through LP2's menus: ") + p.scene;
    } else if (g_state == WarpState::Loading) {
        p.step = 2;
        p.stepText = std::string("Loading ") + (area ? area : "the level");
        if (p.scene == "aEvent") p.stepText += " (cutscene)";
    } else if (g_state == WarpState::Done) {
        p.step = 3;
        p.stepText = "Ready";
    } else {
        p.stepText = g_text;
    }
    LeaveCriticalSection(&g_lock);
    return p;
}

void WarpProfileLoad() {  // Relay 2026-11-02
    EnterCriticalSection(&g_lock);
    if (g_profile == WarpProfile::None) g_profileWanted = true;
    LeaveCriticalSection(&g_lock);
}
WarpProfile WarpProfileState() { return g_profile; }

WarpLp2Info WarpLp2() {  // WarpSafe 2026-11-30
    WarpLp2Info r;
    double now = Now();
    EnterCriticalSection(&g_lock);
    r.busy = g_lp2Busy;
    r.settling = !g_lp2Busy && now - g_settledSince < kSettleSeconds;
    r.held = g_held;
    r.queued = g_have;
    r.heldSeconds = g_held ? now - g_heldAt : 0;
    r.why = g_lp2Busy ? g_lp2Why : r.settling ? "settling after " + g_lp2Why : "settled";
    r.paused = g_pausedNow;                                   // Warp2 2026-12-03
    r.pendingSeconds = g_pendSince ? now - g_pendSince : 0;
    r.stuck = g_stuckN;
    r.stuckTotal = g_stuckTotal;
    r.pauseRescues = g_pauseRescues;
    LeaveCriticalSection(&g_lock);
    return r;
}
bool WarpSwitchPending() {   // Warp2 2026-12-03 (any thread: one pointer read)
    BYTE* pa = *g_ppPlanetArea;
    return pa && SwitchPending(pa);
}
unsigned WarpRequests() { return (unsigned)g_requests; }
bool WarpQuiet() { return g_quiet || g_hideAlert; }

void WarpInstall() {
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_listLock);
    g_directAnyScene = GetPrivateProfileIntW(L"Debug", L"DirectAnyScene", 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (g_directAnyScene) Log("warp: [Debug] DirectAnyScene=1: LPC.warp 'direct' runs in any scene, even before the title");
    g_warpAnyTime = GetPrivateProfileIntW(L"Debug", L"WarpAnyTime", 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;  // WarpSafe
    if (g_warpAnyTime) Log("warp: [Debug] WarpAnyTime=1: warps are NOT held while LP2 changes area (LP2's fatal on purpose)");
    {   // Warp2 2026-12-03: the stuck-switch watchdog's limit (s)
        int st = GetPrivateProfileIntW(L"Debug", L"WarpStuckSeconds", 30, (g_gameDir + L"\\LPC.ini").c_str());
        g_stuckSeconds = st >= 5 ? (double)st : 30.0;
    }
    HookCode((void*)0x0083C610, (void*)hkAreaMove, (void**)&oAreaMove, "sPlanetArea update 0x0083C610 (warp)");
    HookCode((void*)0x0087C340, (void*)hkAreaExit, (void**)&oAreaExit, "aAreaEpisodeBase exit 0x0087C340 (warp)");
    HookCode((void*)0x00864DC0, (void*)hkStorageReset, (void**)&oStorageReset, "save-data reset 0x00864DC0 (warp: keep the profile at the title)");  // Relay
    HookCode((void*)0x00832F00, (void*)hkPlaySe, (void**)&oPlaySe, "SE request 0x00832F00 (warp: quiet set-up)");  // Relay
    Log("warp: installed");
}

// ================================================================ UI
static void StatusLine() {
    std::string t;
    WarpState s = WarpStatus(&t);
    ImVec4 col = s == WarpState::Failed ? ImVec4(1.f, 0.45f, 0.35f, 1.f)
               : s == WarpState::Done ? ImVec4(0.6f, 0.9f, 0.6f, 1.f) : ImVec4(0.85f, 0.85f, 0.85f, 1.f);
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextColored(col, "Load: %s", t.c_str());
    ImGui::PopTextWrapPos();
}

void WarpPanel() {
    ImGui::NewLine();  // the Quick start buttons above end with SameLine
    ImGui::SeparatorText("Load a level");
    const auto& list = WarpLevels(g_showTests);
    if (list.empty()) { ImGui::TextDisabled("(no levels: nativePC\\lpc\\stages.txt missing?)"); return; }
    Preselect(list);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##level", list[g_pick].label.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)list.size(); i++) {
            if (i > 0 && list[i].table.empty() && !list[i - 1].table.empty()) ImGui::Separator();  // LP1 stages | LP2 chapters
            if (ImGui::Selectable(list[i].label.c_str(), i == g_pick)) g_pick = i;
            if (i == g_pick && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(0.5f);
            if (ImGui::IsItemHovered() && !list[i].what.empty()) ImGui::SetTooltip("%s", list[i].what.c_str());
        }
        ImGui::EndCombo();
    }
    const WarpLevel& l = list[g_pick];
    std::string why;
    bool can = WarpCanStart(&why);
    if (!can) ImGui::BeginDisabled();
    if (ImGui::Button("Load now")) LoadPick(list);
    if (!can) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", can ? "In gameplay: loads at once. On the title screen: plays the menus, then loads." : why.c_str());
    ImGui::SameLine();
    if (!can) ImGui::BeginDisabled();
    if (ImGui::Button("Reload level")) {  // the last level loaded (or what is loaded now)
        std::string r;
        if (WarpReload(&r)) OverlaySetOpen(false);
        else { EnterCriticalSection(&g_lock); SetState(WarpState::Failed, "not started: " + r); LeaveCriticalSection(&g_lock); }
    }
    if (!can) ImGui::EndDisabled();
    ImGui::SameLine();
    bool restartable = IsLp1Area(l);
    if (!restartable) ImGui::BeginDisabled();
    if (ImGui::Button("Restart into it")) QuickStartRestartInto(Wide(l.table).c_str());
    if (!restartable) ImGui::EndDisabled();
    ImGui::SameLine();
    bool tests = g_showTests;
    if (ImGui::Checkbox("Test tables", &tests)) { g_showTests = tests; g_pick = -1; }
    if (!l.what.empty()) ImGui::TextWrapped("%s", l.what.c_str());
    StatusLine();
}

// ================================================================ coop door (coopdoor 2026-12-23)
// The title / aGuide steps of the direct start, for dev\coop.cpp (door "coop host|join"): the same calls, no state of
// their own here. Game thread only.
bool WarpTitleStart() {
    BYTE* pa = *g_ppPlanetArea;
    if (!pa) return false;
    ApplyPad(0);
    return SetTitleResult(pa, true);
}
void WarpGuideStep() { AnswerOkAlert(Now()); }
void WarpPressDecide() { PressDecide(); }
void WarpSceneSwitch(unsigned long dti) {
    BYTE* pa = *g_ppPlanetArea;
    if (pa) SceneSwitch(pa, (DWORD)dti);
}
bool WarpSetLp1Stage(int stage, int* episode, int* chapter, std::string* why) {
    for (const WarpLevel& l : WarpLevels(true)) {
        if (l.lp1Stage != stage || l.table.empty()) continue;
        if (!Lp1StageReady(stage)) { if (why) *why = "stage not converted"; return false; }
        if (!ApplyTables(l)) { if (why) *why = "LP1 table not found: " + l.table; return false; }
        if (episode) *episode = l.episode;
        if (chapter) *chapter = l.chapter;
        return true;
    }
    if (why) *why = "no LP1 stage " + std::to_string(stage) + " in stages.txt";
    return false;
}

// CoopSync 2026-12-23 (lp1\lp1_coop.cpp): the level a table set belongs to, and setting a level's tables without loading
bool WarpLevelForTable(const std::string& table, WarpLevel* out) {
    std::vector<std::string> want = Files(table);
    if (want.empty()) return false;
    for (auto& l : WarpLevels(true))
        if (!l.table.empty() && Files(l.table) == want) { *out = l; return true; }
    return false;
}
bool WarpApplyLevelTables(const WarpLevel& l) { return ApplyTables(l); }
bool WarpSameTables(const std::string& a, const std::string& b) { return SameTables(a, b); }
