// Coop door (coopdoor, 2026-12-23): door "coop host | join | status | sync | cancel" (notes\door.md "Coop door").
// Two hidden copies host and join a System Link session over our xlive.dll (LPCNet.ini Backend=Local, this PC only)
// without anyone pressing keys. It goes the way a player does: title START, aGuide, main menu "Campaign", then
// LP2's own campaign menus, driven the way their Flash layer drives them:
//   uIdCampaign      (aCampaign)      input handler 0x00EB43A0: Connection Type -> System Link, Create Game / Quick Match
//   uIdCampaignList  (aCampaignList)  input handler 0x00EB8BF0: the first session found, decide (join)
//   uIdCampaignLobby (aCampaignLobby) input handler 0x00EBB650: host decide (Start), then "Begin the mission?" Yes
// Each handler reads the screen's command bits at +0x190, which the unit's update clears and its Flash callbacks set
// every frame. We OR our command into +0x190 (and set the cursor field the Flash cursor would have set) right before
// the handler runs, so everything after it - the network requests, the session, the lobby, the mission start - is
// LP2's own code. The "Begin the mission?" box (uIdCutIn, yes/no type 2) is answered with its own decide writes.
// Dev builds only: the hooks are installed only with [Dev] Door=1.
// Host target: FUN_010034E0 (System Link create request, RET 0x18) maps the menu's episode / part through
// findByEpisodePart unless its 6th argument is set; with "coop host lp1 <stage>" we pass (1, 8) = aArea_1_08 directly
// (the borrowed area every LP1 stage loads into), so the lobby's Start loads the LP1 stage on every machine whose
// redirect table is that stage. The guest's table is set by "coop join lp1 <stage>": LP2's session carries no LP1 stage.
#include "../lpc.h"
#include "warp.h"
#include "../lp1/lp1_coop.h"   // CoopSync 2026-12-23: coop sync status
#include "../door/door_internal.h"
#include <string>

namespace {

// ---------------------------------------------------------------- LP2 addresses
constexpr DWORD kAddrCampaignInput = 0x00EB43A0;   // uIdCampaign input handler (__fastcall this, plain ret)
constexpr DWORD kAddrListInput = 0x00EB8BF0;       // uIdCampaignList input handler (__fastcall this, plain ret)
constexpr DWORD kAddrLobbyInput = 0x00EBB650;      // uIdCampaignLobby input handler (__fastcall this, plain ret)
constexpr DWORD kAddrSysLinkCreate = 0x010034E0;   // System Link create request (6 stack args, RET 0x18)
constexpr DWORD kCampaignDti = 0x01854CF0;         // aCampaign::DTI
BYTE** const g_ppNet = (BYTE**)0x01852144;         // g_sPlanetNetwork
BYTE** const g_ppInfoMgr = (BYTE**)0x01852238;     // g_sInfoManager
BYTE** const g_ppGuide = (BYTE**)0x01852168;       // g_sPlanetGuide
BYTE** const g_ppArea = (BYTE**)0x018D0CD4;        // g_sPlanetArea

enum class Role { None, Host, Guest };
enum class Phase { Idle, Title, Menus, Campaign, List, Lobby, Starting, Loading, InMission, Failed };
const char* PhaseName(Phase p) {
    static const char* n[] = {"idle", "title", "menus", "campaign", "list", "lobby", "starting", "loading", "in_mission", "failed"};
    return n[(int)p];
}

struct Request { bool have = false, cancel = false; Role role = Role::None; int lp1 = 0, ep = -1, ch = -1, players = 2; };
struct State {
    Role role = Role::None;
    Phase phase = Phase::Idle;
    std::string text, scene, lastScene, error;
    int lp1 = 0, ep = -1, ch = -1, players = 2;
    double started = 0, sceneSince = 0, lastAct = 0, idleSince = 0, alertSince = 0, listSince = 0, fullSince = 0;
    int alertId = -2, lastAlertId = -1, alerts = 0, acts = 0, searches = 0, starts = 0, answers = 0;
    int members = 0, conn = -1, page = -1, lobbyHost = -1, lobbyReady = -1;
    bool createForced = false;
};

CRITICAL_SECTION g_lock;
bool g_installed = false;
Request g_req;
State g_s;

double NowS() { return door::Now(); }

struct Lock {
    Lock() { EnterCriticalSection(&g_lock); }
    ~Lock() { LeaveCriticalSection(&g_lock); }
};

void SetPhase(Phase p, const std::string& text) {   // under g_lock
    if (g_s.phase != p || g_s.text != text) Log("coop: %s: %s (%.1f s)", PhaseName(p), text.c_str(), NowS() - g_s.started);
    g_s.phase = p;
    g_s.text = text;
}
void Fail(const std::string& why) {   // under g_lock
    g_s.error = why;
    SetPhase(Phase::Failed, why);
}
bool Driving() { return g_s.role != Role::None && g_s.phase != Phase::Failed && g_s.phase != Phase::InMission && g_s.phase != Phase::Idle; }

int Members() {   // sPlanetNetwork +0x28D98: 16 member records of 12 bytes, +0 == 1 = in the session (lobby start code)
    __try {
        BYTE* net = *g_ppNet;
        if (!net) return 0;
        int n = 0;
        for (int i = 0; i < 16; i++) n += *(int*)(net + 0x28D98 + i * 12) == 1;
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int AlertUp() {   // sInfoManager mAlertData: isReq +0x9F40, id +0x9F30; -2 = none
    __try {
        BYTE* info = *g_ppInfoMgr;
        if (!info || !info[0x9F40]) return -2;
        return *(int*)(info + 0x9F30);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}

// raw reads / writes of LP2 objects (SEH here, so the callers can use C++ objects)
bool Rd32(const BYTE* p, int* v) { __try { *v = *(const int*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Rd8(const BYTE* p, BYTE* v) { __try { *v = *p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool RdP(const BYTE* p, BYTE** v) { __try { *v = *(BYTE* const*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Wr32(BYTE* p, int v) { __try { *(int*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Wr8(BYTE* p, BYTE v) { __try { *p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Or32(BYTE* p, unsigned bits) { __try { *(unsigned*)p |= bits; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
int I32(const BYTE* p, int def = -1) { int v; return p && Rd32(p, &v) ? v : def; }
int U8(const BYTE* p, int def = -1) { BYTE v; return p && Rd8(p, &v) ? v : def; }
BYTE* Ptr(const BYTE* p) { BYTE* v; return p && RdP(p, &v) ? v : nullptr; }

// ---------------------------------------------------------------- the menus' input handlers
using Input_t = void(__fastcall*)(BYTE* self);
Input_t oCampaignInput, oListInput, oLobbyInput;

// uIdCampaign: +0x18 mRno / +0x19 sub (idle = 1 / 0), +0x3C0 page (0 top, 3 searching, 4 custom, 5 create, 6 connection
// type), +0x3BC cursor, +0x3FC connection type (0/3 Live, 1 System Link, 2 Offline), +0x400 connection-page selection.
// +0x190 bits: 0x1 decide, 0x2 cancel, 0x4 cursor moved, 0x8 Quick Match, 0x10 custom page, 0x20 create page,
// 0x40 connection type page.
void __fastcall hkCampaignInput(BYTE* self) {
    if (g_installed) {
        Lock l;
        double now = NowS();
        g_s.conn = I32(self + 0x3FC);
        g_s.page = I32(self + 0x3C0);
        bool idle = U8(self + 0x18) == 1 && U8(self + 0x19) == 0 && AlertUp() == -2;
        if (!idle) g_s.idleSince = 0;
        else if (!g_s.idleSince) g_s.idleSince = now;
        if (Driving() && idle && now - g_s.idleSince > 0.5 && now - g_s.lastAct > 0.6) {
            unsigned bits = 0;
            const char* what = nullptr;
            if (g_s.conn != 1) {
                if (g_s.page != 6) { bits = 0x40; what = "Connection Type"; }
                else { Wr32(self + 0x400, 1); bits = 0x1; what = "System Link (decide)"; }
            } else if (g_s.role == Role::Host) {
                if (g_s.page != 5) { bits = 0x20; what = "Create Game page"; }
                else { Wr32(self + 0x3BC, 0); bits = 0x1; what = "Create Game (decide)"; g_s.starts++; }
            } else {
                bits = 0x8;
                what = "Quick Match";
                g_s.searches++;
            }
            Or32(self + 0x190, bits);
            g_s.lastAct = now;
            g_s.acts++;
            SetPhase(Phase::Campaign, what);
        }
    }
    oCampaignInput(self);
}

// uIdCampaignList: idle = 1 / 0 with page +0x3C4 == 0; the session rows at +0x404 + row * 0x3C (+0 = result index,
// -1 = empty), selection +0x3C8 + scroll +0x3CC. Decide on a valid row = FUN_00EB6860 (join); cancel = back to aCampaign.
void __fastcall hkListInput(BYTE* self) {
    if (g_installed) {
        Lock l;
        double now = NowS();
        if (Driving() && g_s.role == Role::Guest && U8(self + 0x18) == 1 && U8(self + 0x19) == 0 && I32(self + 0x3C4) == 0 &&
            AlertUp() == -2 && now - g_s.lastAct > 0.8) {
            if (!g_s.listSince) g_s.listSince = now;
            if (I32(self + 0x404) != -1) {
                Wr32(self + 0x3C8, 0);
                Wr32(self + 0x3CC, 0);
                Or32(self + 0x190, 0x1);
                g_s.lastAct = now;
                g_s.acts++;
                SetPhase(Phase::List, "join the first session (decide)");
            } else if (now - g_s.listSince > 6.0) {
                Or32(self + 0x190, 0x2);
                g_s.lastAct = now;
                g_s.listSince = 0;
                SetPhase(Phase::List, "no session listed: back, search again");
            } else SetPhase(Phase::List, "waiting for the session list");
        }
    }
    oListInput(self);
}

// uIdCampaignLobby: host lobby = mRno 1; sub 1 = waiting (decide needs +0x3CC == 0, +0x60 == 1, +0x3D6 == 1),
// sub 2 = the start check: FUN_01005000 then the "Begin the mission?" yes/no box (+0x444 = the uIdCutIn; answered:
// +0x4E8 == 1 and +0x194 == 0 = Yes), sub 4 = countdown, then the mission loads on every member.
// uIdCutIn yes/no (+0x4F4 == 2) in its input state (+0x18 == 2): Yes = +0x194 0, +0x4E4 1, +0x18 3, +0x19 0
// (FUN_00EF5EB0's decide, minus the sound).
void __fastcall hkLobbyInput(BYTE* self) {
    if (g_installed) {
        Lock l;
        double now = NowS();
        g_s.members = Members();
        g_s.lobbyHost = U8(self + 0x3D6);
        int mrno = U8(self + 0x18), sub = U8(self + 0x19);
        if (Driving() && g_s.role == Role::Host && mrno == 1) {
            if (sub == 1 && I32(self + 0x3CC) == 0 && U8(self + 0x60) == 1) {
                // the start closes the session (CloseSession): a guest still joining then leaves again (seen at once
                // after the member count rose), so the room has to be full for a few seconds first
                if (g_s.members < g_s.players) g_s.fullSince = 0;
                else if (!g_s.fullSince) g_s.fullSince = now;
                if (g_s.members < g_s.players || now - g_s.fullSince < 4.0)
                    SetPhase(Phase::Lobby, "waiting for players (" + std::to_string(g_s.members) + "/" + std::to_string(g_s.players) + ")");
                else if (g_s.lobbyHost == 1 && now - g_s.lastAct > 1.5 && AlertUp() == -2) {
                    Or32(self + 0x190, 0x1);
                    g_s.lastAct = now;
                    g_s.acts++;
                    SetPhase(Phase::Lobby, "Start (decide), " + std::to_string(g_s.members) + " players");
                }
            } else if (sub == 2 && U8(self + 0x1A) == 2) {
                BYTE* win = Ptr(self + 0x444);
                if (win && U8(win + 0x18) == 2 && I32(win + 0x4F4) == 2) {
                    Wr32(win + 0x194, 0);
                    Wr32(win + 0x4E4, 1);
                    Wr8(win + 0x18, 3);
                    Wr8(win + 0x19, 0);
                    g_s.answers++;
                    g_s.lastAct = now;
                    SetPhase(Phase::Starting, "Begin the mission? Yes");
                }
            } else if (sub == 4 || sub == 5) SetPhase(Phase::Starting, "countdown");
        } else if (Driving() && g_s.role == Role::Guest) {
            // a Quick Match that finds no session makes LP2 host one itself (host lobby state 1 with the host flag)
            if (mrno == 1 && g_s.lobbyHost == 1 && g_s.members <= 1 && now - g_s.sceneSince > 2.0) {
                Fail("Quick Match found no session, so LP2 made this copy a host: send coop join once the host's lobby is up");
            } else if (sub >= 4 && mrno == 1) SetPhase(Phase::Starting, "countdown (host started)");
            else SetPhase(Phase::Lobby, "in the lobby (mRno " + std::to_string(mrno) + "/" + std::to_string(sub) + "), waiting for the host's Start, " +
                                         std::to_string(g_s.members) + " players");
        }
    }
    oLobbyInput(self);
}

using Create_t = void(__fastcall*)(void* ecx, void* edx, unsigned ep, unsigned part, unsigned a3, unsigned a4, unsigned a5, unsigned direct);
Create_t oCreate;
void __fastcall hkCreate(void* ecx, void* edx, unsigned ep, unsigned part, unsigned a3, unsigned a4, unsigned a5, unsigned direct) {
    if (g_installed) {
        Lock l;
        if (g_s.role == Role::Host && Driving() && g_s.ep >= 0) {
            Log("coop: System Link create: episode/part %u/%u from the menu -> area %d/%d (direct)", ep, part, g_s.ep, g_s.ch);
            ep = (unsigned)g_s.ep;
            part = (unsigned)g_s.ch;
            direct = 1;
            g_s.createForced = true;
        }
    }
    oCreate(ecx, edx, ep, part, a3, a4, a5, direct);
}

// ---------------------------------------------------------------- game thread, every frame (warp hkAreaMove)
void Frame() {
    Lock l;
    double now = NowS();
    if (g_req.cancel) {
        g_req = Request();
        if (g_s.role != Role::None) Log("coop: cancelled in %s", PhaseName(g_s.phase));
        g_s = State();
        return;
    }
    if (g_req.have) {
        Request r = g_req;
        g_req = Request();
        g_s = State();
        g_s.role = r.role;
        g_s.players = r.players;
        g_s.started = now;
        g_s.ep = r.ep;
        g_s.ch = r.ch;
        g_s.lp1 = r.lp1;
        if (r.lp1) {
            std::string why;
            int ep = 1, ch = 8;
            if (!WarpSetLp1Stage(r.lp1, &ep, &ch, &why)) { Fail("LP1 stage " + std::to_string(r.lp1) + ": " + why); return; }
            if (r.role == Role::Host) { g_s.ep = ep; g_s.ch = ch; }
        }
        Log("coop: %s, lp1 %d, area %d/%d, players %d", r.role == Role::Host ? "host" : "join", r.lp1, g_s.ep, g_s.ch, r.players);
        SetPhase(Phase::Title, "starting");
    }
    if (g_s.role == Role::None) return;
    std::string scene = CurrentScene();
    if (scene != g_s.scene) {
        Log("coop: scene %s -> %s", g_s.scene.c_str(), scene.c_str());
        g_s.lastScene = g_s.scene;
        g_s.scene = scene;
        g_s.sceneSince = now;
        g_s.idleSince = 0;
        g_s.listSince = 0;
    }
    if (!Driving()) return;
    // stuck = no new scene for 3 min; a host waiting in its lobby for the players waits up to 15 min (a second copy
    // can take minutes to start on a busy PC)
    double limit = g_s.role == Role::Host && scene == "aCampaignLobby" ? 900.0 : 180.0;
    if (now - g_s.sceneSince > limit) { Fail("timed out in " + scene + " (" + g_s.text + ")"); return; }

    // LP2's alert box (a network error, "no session found", sign-in ...): log it, answer it as a press would
    int al = AlertUp();
    if (al != g_s.alertId) {
        g_s.alertId = al;
        g_s.alertSince = now;
        if (al != -2) { g_s.alerts++; g_s.lastAlertId = al; Log("coop: LP2 alert 0x%X in %s", al, scene.c_str()); }
    }
    bool menus = scene == "aCampaign" || scene == "aCampaignList" || scene == "aCampaignLobby";
    if (al != -2 && menus && now - g_s.alertSince > 1.0 && now - g_s.lastAct > 1.0) {
        WarpPressDecide();
        g_s.lastAct = now;
    }

    if (scene == "aTitle") {
        if (WarpProfileState() == WarpProfile::Loading) { SetPhase(Phase::Title, "the profile is loading"); return; }
        if (now - g_s.lastAct > 1.5 && WarpTitleStart()) { g_s.lastAct = now; SetPhase(Phase::Title, "title START"); }
    } else if (scene == "aGuide") {
        WarpGuideStep();
        SetPhase(Phase::Menus, "aGuide (profile)");
    } else if (scene == "aMainMenu" || scene == "aColorBar") {
        // aMainMenu::vfunc_07 (0x008AD370): uIdMainMenu (+0x30) +0x190 == 1 = decided, +0x194 = the choice
        // (0 = Campaign -> sPlanetGuide +0x5A6 = 1, sPlanetArea +0x3868 = 0, scene aCampaign). aColorBar (first
        // start) gets that last step directly; so does aMainMenu if its own result isn't taken in 3 s.
        BYTE* pa = *g_ppArea;
        BYTE* top = nullptr;
        int n = pa ? I32(pa + 0x3824, 0) : 0;
        if (n >= 1 && n <= 8) top = Ptr(pa + 0x382C + (n - 1) * 4);
        if (scene == "aMainMenu" && now - g_s.sceneSince < 3.0) {
            BYTE* ui = top ? Ptr(top + 0x30) : nullptr;
            if (ui && now - g_s.sceneSince > 0.5 && now - g_s.lastAct > 0.5) {
                Wr32(ui + 0x194, 0);
                Wr32(ui + 0x190, 1);
                g_s.lastAct = now;
                SetPhase(Phase::Menus, "main menu: Campaign");
            }
        } else if (now - g_s.lastAct > 1.0 && pa) {
            BYTE* guide = *g_ppGuide;
            if (guide) Wr8(guide + 0x5A6, 1);
            Wr32(pa + 0x3868, 0);
            WarpSceneSwitch(kCampaignDti);
            g_s.lastAct = now;
            SetPhase(Phase::Menus, scene + ": to aCampaign");
        }
    } else if (menus) {
        // the input hooks drive these
    } else if (scene.rfind("aArea_", 0) == 0 || scene == "aEvent" || scene == "aArea") {
        SetPhase(Phase::InMission, "in " + std::string(CurrentArea()) + (g_s.lp1 ? " (LP1 s" + std::to_string(g_s.lp1) + ")" : ""));
    } else if (scene == "aCampaignLobbySplit" || scene == "aCampaignResult") {
        SetPhase(Phase::Loading, scene);
    }
}

}  // namespace

void CoopFrame() {
    if (g_installed) Frame();
}

void CoopInstall() {
    InitializeCriticalSection(&g_lock);
    if (!DoorEnabled()) return;   // dev builds with the door only
    bool ok = HookCode((void*)kAddrCampaignInput, (void*)hkCampaignInput, (void**)&oCampaignInput, "uIdCampaign input 0x00EB43A0 (coop door)") &&
              HookCode((void*)kAddrListInput, (void*)hkListInput, (void**)&oListInput, "uIdCampaignList input 0x00EB8BF0 (coop door)") &&
              HookCode((void*)kAddrLobbyInput, (void*)hkLobbyInput, (void**)&oLobbyInput, "uIdCampaignLobby input 0x00EBB650 (coop door)") &&
              HookCode((void*)kAddrSysLinkCreate, (void*)hkCreate, (void**)&oCreate, "System Link create 0x010034E0 (coop door)");
    g_installed = ok;
    Log("coop: door commands %s", ok ? "ready (coop host | join | status | cancel)" : "NOT installed (a hook failed)");
}

namespace door {

namespace {
Json Ok() { Json j = Json::Object(); j["ok"] = true; return j; }
Json Err(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }
}  // namespace

// coop host [lp1 <stage> | lp2 <ep> <ch>] [players <n>]  |  coop join [lp1 <stage>]  |  coop status  |  coop cancel
Json CoopCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? Lower(args[i]) : std::string(); };
    std::string sub = arg(0);
    if (!g_installed) return Err("coop door not installed ([Dev] Door=1 needed; see LPC.log)");
    if (sub.empty() || sub == "status") {
        Lock l;
        Json j = Ok();
        j["role"] = g_s.role == Role::Host ? "host" : g_s.role == Role::Guest ? "guest" : "none";
        j["phase"] = PhaseName(g_s.phase);
        j["text"] = g_s.text;
        j["error"] = g_s.error;
        j["scene"] = CurrentScene();
        j["area"] = CurrentArea();
        j["in_mission"] = g_s.phase == Phase::InMission;
        j["seconds"] = g_s.role != Role::None ? NowS() - g_s.started : 0.0;
        j["members"] = Members();
        j["connection_type"] = g_s.conn;
        j["page"] = g_s.page;
        j["lp1"] = g_s.lp1;
        j["target_episode"] = g_s.ep;
        j["target_chapter"] = g_s.ch;
        j["create_forced"] = g_s.createForced;
        j["alerts"] = g_s.alerts;
        j["last_alert"] = g_s.lastAlertId;
        j["actions"] = g_s.acts;
        j["searches"] = g_s.searches;
        j["start_answers"] = g_s.answers;
        j["lobby_host_flag"] = g_s.lobbyHost;
        return j;
    }
    if (sub == "cancel") {
        Lock l;
        g_req.cancel = true;
        return Ok();
    }
    if (sub == "sync") {   // CoopSync 2026-12-23: the LP1 co-op sync (lp1\lp1_coop.cpp): role, orders, area-start waits
        Json j;
        if (!Json::parse(Lp1CoopStatusJson(), j)) return Err("coop sync: status didn't parse");
        return j;
    }
    if (sub != "host" && sub != "join") return Err("coop host [lp1 <stage> | lp2 <ep> <ch>] [players <n>] | coop join [lp1 <stage>] | coop status | coop cancel");
    Request r;
    r.have = true;
    r.role = sub == "host" ? Role::Host : Role::Guest;
    for (size_t i = 1; i < args.size(); i++) {
        std::string k = arg(i);
        if (k == "lp1" && i + 1 < args.size()) r.lp1 = atoi(args[++i].c_str());
        else if (k == "lp2" && i + 2 < args.size()) { r.ep = atoi(args[i + 1].c_str()); r.ch = atoi(args[i + 2].c_str()); i += 2; }
        else if (k == "players" && i + 1 < args.size()) r.players = atoi(args[++i].c_str());
        else return Err("unknown argument '" + args[i] + "'");
    }
    if (r.players < 1 || r.players > 16) return Err("players 1..16");
    if (r.role == Role::Guest && r.ep >= 0) return Err("the guest loads what the host's session says (lp2 is a host option)");
    Log("coop: door request from %s: %s", agent.c_str(), sub.c_str());
    Lock l;
    g_req = r;
    Json j = Ok();
    j["note"] = "started: poll 'coop status' (phase in_mission = done)";
    return j;
}

}  // namespace door
