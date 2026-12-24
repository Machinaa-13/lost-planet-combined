// LP1 missions in co-op (CoopSync 2026-12-23; notes\engine\network.md "LP1 missions in a real session").
//
// Host authority. LP2's session knows only "aArea_1_08" for every LP1 stage, so our stage changes (a local warp: the
// same area with another stage's tables) never reach the others by themselves. This module carries them:
//   host:  every warp it makes in a session (stage jump s104 -> s111, next mission, checkpoint / mission restart, a
//          menu or door warp) becomes an "order": the level (tables, area) plus mission.cpp's load decision state
//          (mission number, flags, checkpoint, the jump's start point). It goes out as process environment variable
//          LPC_HOST_SYNC_OUT, which our xlive.dll publishes as lobby data "sync" (Steam lobby or the Local backend).
//          Between warps the order is the host's current stage ("kind=stage"), so guests in the lobby set the same tables
//          and the lobby's Start loads the same LP1 stage everywhere.
//   guest: xlive hands the host's order over as LPC_HOST_SYNC_IN; a newer one is applied on the game thread: the
//          mission state first, then the same warp (WarpToFromHost). A guest's own warps are refused while it is in
//          someone's session (a clear message instead of a dropped connection).
//   both:  LP2's area-start sync (cNetGameManager update 0x0100E1A0 -> 0x01007FD0: each machine says "I am there"
//          0x00FF9C40 after its load, the others wait until all are, 0x00FF9CD0) holds everyone's spawn until all are
//          loaded: the real readiness. Its limit was 3600 frames (2 min; whoever is missing then is marked "start
//          later" (+0x1F2E) and drops out with a connection error when it loads). On LP1 stages we cap it at [Coop]
//          SpawnWaitSeconds (default 120, 5..600), show the host "Waiting for <names>", and end it early when every
//          missing guest has gone silent (life signs: each guest's lobby member data "state", st/seq/beat once a second;
//          no new beat for 20 s or the peer gone). The log names who it waited for.
// LP2's own campaign co-op is untouched: orders exist only for LP1 levels, and LP2's chapter changes don't use Warp.
// Solo: no session, no role, nothing here runs (the area-sync hook passes straight through).
// Version: "lpcsync=<kSyncVersion>" in every order; a guest with another version follows nothing and says why.
// Step 3, the mission (2026-12-23): on an LP1 stage the host checks the zones for every player of the session (the
// others' characters run on its PC as net puppets) and publishes its live mission state (mission.cpp
// Lp1MissionCoopLive: flags, the zones it ran, awake groups, checkpoint, doors; always the full state) as
// LPC_HOST_LIVE_OUT -> lobby data "live" -> a guest's LPC_HOST_LIVE_IN. A guest following the host checks no zones of
// its own; it runs each zone the host ran once (messages, radio, groups), takes the host's flags and checkpoint and
// opens the doors the host opened. LP2 itself carries enemies: woken units, deaths and the guests' hits (measured).
#include "../lpc.h"
#include "../dev/warp.h"
#include "../ui/ui.h"
#include "../ui/ui_ingame.h"   // ReportLp1CloseForHost
#include "mission.h"
#include "lp1_coop.h"
#include <windows.h>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

bool Lp1TablesLoaded();   // lp1_redirect.cpp: an LP1 stage's tables are loaded (true during its area set-up)
int PostGroups(int* out);   // ui_tab.cpp: uOm7100 +0x20AC (owning group, -1 free) of each registered data post
unsigned PostsMask();       // below: this PC's captured data posts (bit per post)

namespace {

constexpr int kSyncVersion = 2;   // 2: step 3's live mission state ("live")
constexpr DWORD kAddrAreaSyncStep = 0x01007FD0;   // area-start sync step (__fastcall this = cNetGameManager, plain ret)
constexpr DWORD kAddrMemberAtPhase = 0x00FF9C60;  // bool cdecl (member, phase): that member reached the phase (true for absent ones)
BYTE** const g_ppNet = (BYTE**)0x01852144;        // g_sPlanetNetwork (members: +0x28D98, 16 x 12 bytes, +0 == 1)

std::recursive_mutex g_lock;
double g_lastPoll;
Lp1CoopRole g_role = Lp1CoopRole::None;
int g_members;
// host
unsigned g_seq;                // orders published by this host (each change its own number)
std::string g_published;       // what LPC_HOST_SYNC_OUT holds
std::string g_curTable;        // the host's tables at the last idle publish
std::string g_lastOrder;       // the last warp order, kept while the stage is the same
// guest
unsigned g_appliedSeq;         // the last host order this guest followed (or found itself already on)
bool g_seenOrder;
std::string g_inText;          // LPC_HOST_SYNC_IN as last parsed
std::string g_hostTable;       // the host's tables in its latest order
unsigned g_hostSeq;
int g_hostVersion;
bool g_versionWarned;
bool g_clearSent;   // step 2: the host sent this load's clear
int g_clears;        // step 2: host clears taken (guest)
int g_followed, g_refused, g_tablesSet;
double g_refusedNoteAt;
std::string g_lastText;        // status line
thread_local bool t_fromHost;
std::atomic<int> g_fast;       // Lp1CoopFast: 0 none, 1 host, 2 guest following a host with our sync
std::string g_livePublished;   // host: LPC_HOST_LIVE_OUT
double g_livePubAt;
std::string g_liveIn;          // guest: the host's live state last taken
double g_liveAppliedAt;
int g_liveApplies, g_liveChanges;
std::string g_liveWhat;
double g_aloneSince;           // step 4: a guest in an area whose LP2 session has nobody else (LP2 dropped it; xlive's lobby stays)
bool g_cutOff;                 // ... for 5 s: told once, follows nothing until it is a guest again
// area-start sync
float g_waitLimit = 120.f;     // lead 2026-12-23: a slow disk or a first load needs time; life signs drop a silent guest sooner
// life signs (lobby member data "state" through xlive: LPC_GUEST_STATE_OUT -> the host's LPC_NET_MEMBERS)
struct NetMember { std::string name, st; unsigned seq = 0, beat = 0, posts = 0; bool alive = true, reported = false; double beatAt = 0; };
std::vector<NetMember> g_net;   // host: the other lobby members
volatile bool g_localIn;        // this copy's own area start passed "I am there" (phase 0 sent) since its last load
double g_waitNoteAt;
int g_silentCuts;
bool g_droppedNote;             // guest: left the host's game (shown once on the game thread)
constexpr double kSilentSeconds = 20.0;   // no life sign for this long (or the peer gone): the host goes on without them
double g_waitSince;
int g_waits, g_waitTimeouts;
double g_lastWaitSeconds;
std::string g_lastWaitMissing;

double NowS() {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

int MembersNow() {   // LP2's member records (16; no 4 anywhere)
    int n = 0;
    __try {
        BYTE* net = *g_ppNet;
        if (!net) return 0;
        for (int i = 0; i < 16; i++) if (*(int*)(net + 0x28D98 + i * 12) == 1) n++;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return n;
}

bool MemberAtPhase(int i, int phase, bool* at) {
    __try { *at = ((bool(__cdecl*)(int, char))kAddrMemberAtPhase)(i, (char)phase); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::string Env(const char* name) {
    static char buf[32768];
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    return n > 0 && n < sizeof(buf) ? std::string(buf, n) : std::string();
}

std::map<std::string, std::string> Parse(const std::string& text) {
    std::map<std::string, std::string> m;
    size_t i = 0;
    while (i < text.size()) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(i, e - i);
        size_t q = line.find('=');
        if (q != std::string::npos) m[line.substr(0, q)] = line.substr(q + 1);
        i = e + 1;
    }
    return m;
}

// host: LPC_NET_MEMBERS ("name\talive\tst=..;seq=..;beat=..\n" per other member); a beat that changes = a life sign
void ReadMembers(double now) {
    std::string t = Env("LPC_NET_MEMBERS");
    std::vector<NetMember> out;
    size_t i = 0;
    while (i < t.size()) {
        size_t e = t.find('\n', i);
        if (e == std::string::npos) e = t.size();
        std::string line = t.substr(i, e - i);
        i = e + 1;
        size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        NetMember m;
        m.name = line.substr(0, a);
        m.alive = line.substr(a + 1, b - a - 1) == "1";
        std::string st = line.substr(b + 1);
        for (size_t p = 0; p < st.size();) {
            size_t q = st.find(';', p);
            if (q == std::string::npos) q = st.size();
            std::string kv = st.substr(p, q - p);
            p = q + 1;
            size_t eq = kv.find('=');
            if (eq == std::string::npos) continue;
            std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
            if (k == "st") { m.st = v; m.reported = true; }
            else if (k == "seq") m.seq = (unsigned)strtoul(v.c_str(), nullptr, 10);
            else if (k == "beat") m.beat = (unsigned)strtoul(v.c_str(), nullptr, 10);
            else if (k == "posts") m.posts = (unsigned)strtoul(v.c_str(), nullptr, 16);   // step 3: the data posts it captured
        }
        m.beatAt = now;
        for (auto& o : g_net)
            if (o.name == m.name && o.beat == m.beat) m.beatAt = o.beatAt;   // the same beat as before: no new sign
        out.push_back(m);
    }
    g_net.swap(out);
}

void Poll() {   // under g_lock: role and members, at most 10 times a second
    double now = NowS();
    if (now - g_lastPoll < 0.1) return;
    g_lastPoll = now;
    std::string r = Env("LPC_NET_ROLE");
    g_members = MembersNow();
    Lp1CoopRole role = Lp1CoopRole::None;
    if (r.rfind("host", 0) == 0) role = Lp1CoopRole::Host;
    else if (r.rfind("client", 0) == 0) role = Lp1CoopRole::Guest;
    if (role != g_role) {
        Log("coop sync: role %s -> %s (LP2 members %d)", Lp1CoopRoleName(g_role), Lp1CoopRoleName(role), g_members);
        if (g_role == Lp1CoopRole::Guest && role == Lp1CoopRole::None) g_droppedNote = true;
        g_role = role;
        if (role != Lp1CoopRole::Guest) { g_seenOrder = false; g_appliedSeq = 0; g_inText.clear(); g_hostTable.clear(); g_versionWarned = false; }
        if (role != Lp1CoopRole::Host) { g_published.clear(); SetEnvironmentVariableA("LPC_HOST_SYNC_OUT", nullptr); g_curTable.clear();
                                         g_livePublished.clear(); SetEnvironmentVariableA("LPC_HOST_LIVE_OUT", nullptr); }
        if (role != Lp1CoopRole::Guest) g_liveIn.clear();
    }
    if (g_role == Lp1CoopRole::Host) ReadMembers(now);
    else g_net.clear();
}

void Publish(const std::string& text) {   // under g_lock
    if (text == g_published) return;
    g_published = text;
    SetEnvironmentVariableA("LPC_HOST_SYNC_OUT", text.c_str());
}

std::string Header(unsigned seq, const WarpLevel& l) {
    char b[64];
    std::string s = "lpcsync=" + std::to_string(kSyncVersion) + "\n";
    s += "seq=" + std::to_string(seq) + "\n";
    s += "label=" + l.label + "\n";
    s += "table=" + l.table + "\n";
    _snprintf_s(b, _TRUNCATE, "area=%d,%d\nstage=%d\ntest=%d\n", l.episode, l.chapter, l.lp1Stage, l.test ? 1 : 0);
    s += b;
    return s;
}

bool IsLp1(const WarpLevel& l) { return !l.table.empty(); }

// on an LP1 stage now: LP2's area 1-08 (sGameManager +0x257 episode, +0x25A area) with LP1 tables loaded
bool OnLp1StageNow() {
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm || gm[0x257] != 1 || gm[0x25A] != 8) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return Lp1TablesLoaded();
}

void HostIdle() {   // under g_lock: the current stage as an order ("kind=stage") when it changed without a warp (lobby, session start)
    // in a level that isn't an LP1 stage (LP2's own co-op) the order names no tables: the redirect tables of the last
    // LP1 stage stay set after it ([LP1Test] Redirect), and a guest must never warp to them (seen 2026-12-23: the host
    // in aArea_OP_1 published s102's). In the lobby / menus they are what the host's Start will load on 1-08.
    std::string t = Lp1CoopInCampaign() && !OnLp1StageNow() ? std::string() : Lp1CurrentTable();
    if (!g_lastOrder.empty() && WarpSameTables(t, g_curTable)) { Publish(g_lastOrder); return; }
    if (!g_published.empty() && WarpSameTables(t, g_curTable)) return;
    g_curTable = t;
    g_lastOrder.clear();
    WarpLevel l;
    g_seq++;   // every change gets its own number; "kind=stage" carries no mission state (a guest just goes there)
    if (t.empty() || !WarpLevelForTable(t, &l)) { Publish("lpcsync=" + std::to_string(kSyncVersion) + "\nseq=" + std::to_string(g_seq) + "\nkind=stage\ntable=\n"); return; }
    Publish(Header(g_seq, l) + "kind=stage\n");
    Log("coop sync: host: current stage %s published (guests set the same tables)", l.label.c_str());
}

void GuestFrame() {   // under g_lock, game thread
    std::string in = Env("LPC_HOST_SYNC_IN");
    if (in.size() < 3 || in.compare(0, 3, "v1\n") != 0) return;
    std::string text = in.substr(3);
    auto m = Parse(text);
    if (text != g_inText) {
        g_inText = text;
        g_hostVersion = atoi(m["lpcsync"].c_str());
        g_hostSeq = (unsigned)strtoul(m["seq"].c_str(), nullptr, 10);
        g_hostTable = m["table"];
    }
    if (m.empty() || m["lpcsync"].empty()) return;   // a host without our sync (older build): nothing to follow
    if (g_hostVersion != kSyncVersion) {
        if (!g_versionWarned) {
            g_versionWarned = true;
            char b[160];
            _snprintf_s(b, _TRUNCATE, "The host runs another version of Lost Planet Combined (co-op %d, yours %d): update to play together", g_hostVersion, kSyncVersion);
            UiNotify(b, UiNotifyKind::Error);
            Log("coop sync: %s", b);
            g_lastText = b;
        }
        return;
    }
    if (g_hostTable.empty()) return;   // the host is on an LP2 level: LP2's own co-op
    WarpLevel l;
    if (!WarpLevelForTable(g_hostTable, &l)) {
        if (g_lastText.find("not here") == std::string::npos) {
            g_lastText = "the host's stage is not here: " + g_hostTable;
            Log("coop sync: %s", g_lastText.c_str());
            UiNotify("The host's stage isn't converted on this PC: run Setup again", UiNotifyKind::Error);
        }
        return;
    }
    bool inArea = Lp1CoopInCampaign();
    if (!inArea) {   // lobby / menus: the same tables, so the lobby's Start loads the host's stage here too
        if (!WarpSameTables(Lp1CurrentTable(), g_hostTable)) {
            if (WarpApplyLevelTables(l)) { g_tablesSet++; Log("coop sync: guest: tables set to the host's %s (for the session's start)", l.label.c_str()); }
        }
        g_appliedSeq = g_hostSeq;   // what loads next is the host's stage: nothing left to follow
        g_seenOrder = true;
        return;
    }
    if (!g_seenOrder) {   // first sight in a level: already on the host's stage = nothing to follow
        g_seenOrder = true;
        if (WarpSameTables(Lp1CurrentTable(), g_hostTable)) { g_appliedSeq = g_hostSeq; Log("coop sync: guest: on the host's stage %s already (order %u)", l.label.c_str(), g_hostSeq); return; }
    }
        if (g_hostSeq == g_appliedSeq) return;   // followed already; the reload is under way
    std::string why;
    if (m["kind"] == "clear" && WarpSameTables(Lp1CurrentTable(), g_hostTable)) {   // step 2: on the host's stage: its clear here too
        g_appliedSeq = g_hostSeq;
        if (Lp1MissionCoopClear(("mission " + m["clear.mission"] + " in " + m["clear.stage"]).c_str(), &why)) {
            g_clears++;
            g_lastText = "the host cleared mission " + m["clear.mission"] + ": cleared here too";
        } else g_lastText = "couldn't take the host's clear: " + why;
        Log("coop sync: guest: order %u: %s", g_hostSeq, g_lastText.c_str());
        return;
    }
    if (m["kind"] == "stage" && WarpSameTables(Lp1CurrentTable(), g_hostTable)) {   // the host's idle publish of where we are already
        g_appliedSeq = g_hostSeq;
        return;
    }
    if (!WarpCanStart(&why)) return;         // a load or a menu step in progress: next frame
    if (m["kind"] == "warp") Lp1MissionCoopApply(m, l.label.c_str());
    t_fromHost = true;
    bool ok = WarpTo(l, &why);
    t_fromHost = false;
    if (ok) {
        ReportLp1CloseForHost();
        g_appliedSeq = g_hostSeq;
        g_localIn = false;
        g_followed++;
        g_lastText = "followed the host to " + l.label;
        Log("coop sync: guest: order %u: following the host to %s", g_hostSeq, l.label.c_str());
    } else {
        g_lastText = "couldn't follow the host to " + l.label + ": " + why;
        Log("coop sync: guest: order %u: %s", g_hostSeq, g_lastText.c_str());
        g_appliedSeq = g_hostSeq;   // don't retry every frame; the next order tries again
    }
}

// ---------------------------------------------------------------- late join (step 4)
// LP2's host locks its session in some areas (cNetGameManager::stepLockSession 0x01006EB0: 1-08 among them, so every
// LP1 stage), and nobody can join a running LP1 stage. [Coop] LateJoin=1: on an LP1 stage (tables loaded) the host's
// session stays open instead; the joiner lands in the host's stage (its lobby tables are the host's) and takes the
// host's full live state. LP2's own areas: the original decides, unchanged.
using LockStep_t = char(__fastcall*)(BYTE*);
LockStep_t oLockStep;
int g_lateJoin;
int g_lockKept;
char __fastcall hkLockStep(BYTE* self) {
    if (g_lateJoin > 0 && self[5] == 0 && g_role == Lp1CoopRole::Host && OnLp1StageNow()) {
        __try {
            BYTE* net = *g_ppNet;
            if (!net) return oLockStep(self);
            bool locked = ((char(__thiscall*)(BYTE*))0x007DDAE0)(net) != 0;   // sGameNetwork::isSessionLocked
            if (!locked) return 1;
            self[5]++;
            ((void(__thiscall*)(BYTE*, int))0x007DDA60)(net, 0);              // sGameNetwork::requestLockSession(0), RET 4
            g_lockKept++;
            Log("coop sync: host: session left open on this LP1 stage ([Coop] LateJoin=1)");
            int a = *(int*)(net + 0xA1F8), b = *(int*)(net + 0xCC90);
            if (a == -1 || b == -1 || b == 1) { self[5] = 0; return 1; }
            return 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return oLockStep(self); }
    }
    return oLockStep(self);
}

// ---------------------------------------------------------------- area-start sync limit
using SyncStep_t = char(__fastcall*)(BYTE*);
SyncStep_t oSyncStep;

unsigned g_missingMask;   // members not at phase 0 right before the step's last call (the step clears the flags when all are in)
void SyncWaitEnded(bool timedOut) {   // the area-start sync step left its waiting state
    std::string missing;
    for (int i = 0; i < 16; i++) if (g_missingMask & (1u << i)) missing += (missing.empty() ? "" : ",") + std::to_string(i);
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_lastWaitSeconds = NowS() - g_waitSince;
    g_lastWaitMissing = missing;
    g_waitSince = 0;
    if (timedOut) g_waitTimeouts++;
    Log("coop sync: area-start sync: %s after %.1f s%s%s", timedOut ? "gave up waiting" : "everyone is in", g_lastWaitSeconds,
        missing.empty() ? "" : ", not in: member(s) ", missing.c_str());
}

// host, LP1 stage, while LP2 waits (state 3): who we wait for by our life signs. "Waiting for <names>" on the host's
// screen every 3 s; when everyone still missing has gone silent (no new beat for kSilentSeconds, or the platform lost
// the peer) the wait ends now (LP2 then marks them start-later, as at its own time-out). Returns true = end the wait.
bool HostWaitTick() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_role != Lp1CoopRole::Host) return false;
    double now = NowS(), waited = now - g_waitSince;
    std::string names;
    int waitingFor = 0, silent = 0;
    for (auto& m : g_net) {
        if (m.reported && m.st == "in" && m.seq == g_seq) continue;   // there (its area start passed, on our order)
        waitingFor++;
        names += (names.empty() ? "" : ", ") + (m.name.empty() ? std::string("a player") : m.name);
        if (!m.alive || (m.reported && now - m.beatAt >= kSilentSeconds)) silent++;
    }
    if (g_missingMask && !waitingFor) names = "a player";
    if (waited >= 1.5 && !names.empty() && now - g_waitNoteAt >= 3.0) {
        g_waitNoteAt = now;
        UiNotify(("Waiting for " + names).c_str(), UiNotifyKind::Info);
        g_lastText = "waiting for " + names;
    }
    if (waitingFor && silent == waitingFor && g_missingMask && waited >= 5.0) {
        g_silentCuts++;
        Log("coop sync: host: no life sign from %s for %.0f s: the team goes on without them", names.c_str(), kSilentSeconds);
        return true;
    }
    return false;
}

volatile DWORD g_frameThread;   // the thread Lp1CoopFrame runs on (warp's per-frame tick = the game's main loop)
void NoteThreads() {   // once: the step's thread vs the frame's (NamesM3: LP2's network timer thread updates the mediator every 21 ms)
    static volatile LONG once;
    if (InterlockedExchange(&once, 1)) return;
    DWORD me = GetCurrentThreadId();
    Log("coop sync: area-start sync step runs on thread %lu; the co-op frame on thread %lu (%s)", me, g_frameThread,
        me == g_frameThread ? "the same: no cross-thread state" : "different: shared state under g_lock");
}

char __fastcall hkSyncStep(BYTE* self) {
    BYTE st = 0, after = 0, timedOut = 0;
    if (g_role != Lp1CoopRole::None && g_frameThread) NoteThreads();
    bool track = false;
    __try { st = self[5]; } __except (EXCEPTION_EXECUTE_HANDLER) { st = 0xFF; }
    if (st == 3 && g_role != Lp1CoopRole::None) {
        track = true;
        if (!g_waitSince) { g_waitSince = NowS(); g_waits++; }
        unsigned mask = 0;
        for (int i = 0; i < 16; i++) { bool at = true; if (MemberAtPhase(i, 0, &at) && !at) mask |= 1u << i; }
        g_missingMask = mask;
        // the limit only on LP1 stages: LP2's own areas keep LP2's 2 minutes (its co-op stays exactly as it is); the
        // log line comes on both
        if (Lp1TablesLoaded()) {
            bool cut = HostWaitTick();
            __try {
                float* t = (float*)(self + 0x14);
                float lim = g_waitLimit * 30.f;   // the timer counts frames at 30 a second (3600 = LP2's 2 minutes)
                if (cut) *t = 0.f;
                else if (*t > lim) *t = lim;
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    char r = oSyncStep(self);
    __try { if (self[5] >= 3 && st <= 3 && st != 0xFF) g_localIn = true; } __except (EXCEPTION_EXECUTE_HANDLER) {}   // phase 0 sent: this copy is in
    if (track) {
        __try { after = self[5]; timedOut = self[0x182]; } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (after != 3) SyncWaitEnded(timedOut != 0);
    }
    return r;
}

}  // namespace

const char* Lp1CoopRoleName(Lp1CoopRole r) { return r == Lp1CoopRole::Host ? "host" : r == Lp1CoopRole::Guest ? "guest" : "none"; }

Lp1CoopRole Lp1CoopRoleNow() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Poll();
    return g_role;
}

bool Lp1CoopInCampaign() {
    const char* sc = CurrentScene();
    return sc && (strncmp(sc, "aArea_", 6) == 0 || strcmp(sc, "aEvent") == 0);
}

bool Lp1CoopBlocksWarp(const WarpLevel& level, std::string* why) {
    if (t_fromHost) return false;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Poll();
    if (g_role != Lp1CoopRole::Guest || g_cutOff) return false;   // cut off from the host: its own game again
    if (g_inText.empty() || Parse(g_inText)["lpcsync"].empty()) return false;   // a host without our sync: as before
    g_refused++;
    if (why) *why = "you are a guest in the host's game: the host decides where the team goes";
    double now = NowS();
    if (now - g_refusedNoteAt > 3.0) {
        g_refusedNoteAt = now;
        UiNotify("The host starts the next stage: you follow along", UiNotifyKind::Info);
    }
    Log("coop sync: guest: own warp to %s refused (the host leads)", level.label.c_str());
    return true;
}

void Lp1CoopHostWarping(const WarpLevel& level) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Poll();
    if (g_role != Lp1CoopRole::Host || !IsLp1(level)) return;
    g_seq++;
    std::string text = Header(g_seq, level) + "kind=warp\n" + Lp1MissionCoopState();
    g_lastOrder = text;
    g_curTable = level.table;
    Publish(text);
    g_lastText = "order " + std::to_string(g_seq) + ": " + level.label;
    Log("coop sync: host: order %u: %s (%d members)", g_seq, level.label.c_str(), g_members);
}

// Step 2: the host's mission clear as an order ("kind=clear"): its guests' missions clear too (their own Action Report,
// demos and InterMission as solo); the host's next mission start is the next order and takes them along (a guest's
// own START MISSION is refused like any guest warp). Sent once per clear; a new load arms it again.
void HostClear(bool cleared, int mission, const std::string& stage) {   // under g_lock
    if (!cleared) { g_clearSent = false; return; }
    if (g_clearSent) return;
    g_clearSent = true;
    WarpLevel l;
    if (!WarpLevelForTable(Lp1CurrentTable(), &l)) return;
    g_seq++;
    std::string text = Header(g_seq, l) + "kind=clear\nclear.mission=" + std::to_string(mission) + "\nclear.stage=" + stage + "\n";
    g_lastOrder = text;
    g_curTable = Lp1CurrentTable();
    Publish(text);
    g_lastText = "order " + std::to_string(g_seq) + ": mission " + std::to_string(mission) + " cleared in " + stage;
    Log("coop sync: host: order %u: mission %d cleared in %s (%d members)", g_seq, mission, stage.c_str(), g_members);
}

// guest: what it is doing, for the host's wait ("st=loading|in|menu;seq=<order>;beat=<s>"), once a second. Written on
// the game thread: a load that holds the game thread holds the beat too (the host allows kSilentSeconds).
void GuestState() {   // under g_lock
    static unsigned lastBeat;
    unsigned beat = (unsigned)NowS();
    if (beat == lastBeat) return;
    lastBeat = beat;
    bool area = Lp1CoopInCampaign();
    if (!area) g_localIn = false;
    const char* st = !area ? "menu" : g_localIn ? "in" : "loading";
    char b[96];
    _snprintf_s(b, _TRUNCATE, "st=%s;seq=%u;beat=%u;posts=%x", st, g_appliedSeq, beat, g_fast.load() == 2 ? PostsMask() : 0u);
    SetEnvironmentVariableA("LPC_GUEST_STATE_OUT", b);
}

// step 3, data posts: LP2's capture check (uOm7100 0x00878960) asks only the local player, and a capture stays on the PC
// that made it (measured: the guest's post owned, the host's free). So each PC reports what it captured (the guest in
// its member state "posts=", the host in "live") and the other side captures the same post through the post's own
// handler (ui_tab.cpp TapPost: the local player taps it until it is taken), one at a time, each at most every 15 s.
unsigned PostsMask() {
    int g[16];
    int n = PostGroups(g);
    unsigned m = 0;
    for (int i = 0; i < n; i++) if (g[i] >= 0) m |= 1u << i;
    return m;
}
double g_postAskAt[16];
int g_postFollows;
void TakePosts(unsigned want, const char* whose) {   // capture here the posts in <want> that are free here
    unsigned have = PostsMask();
    double now = NowS();
    for (int i = 0; i < 16; i++) {
        if (!(want & (1u << i)) || (have & (1u << i)) || now - g_postAskAt[i] < 15.0) continue;
        g_postAskAt[i] = now;
        if (TabPostTest(i)) { g_postFollows++; Log("coop sync: data post %d captured by %s: captured here too", i + 1, whose); }
        return;   // one tap run at a time
    }
}

// step 3: the host's live mission state, at most 5 times a second and only when it changed (under g_lock)
void HostLive(const std::string& live) {
    std::string text;
    if (!live.empty() && OnLp1StageNow()) {
        char pm[32];
        _snprintf_s(pm, _TRUNCATE, "s.posts=%x\n", PostsMask());
        text = "lpcsync=" + std::to_string(kSyncVersion) + "\nseq=" + std::to_string(g_seq) + "\n" + live + pm;
        unsigned guests = 0;
        for (auto& m : g_net) if (m.alive) guests |= m.posts;
        if (guests) TakePosts(guests, "a guest");
    }
    if (text == g_livePublished) return;
    double now = NowS();
    if (!text.empty() && now - g_livePubAt < 0.2) return;
    g_livePubAt = now;
    g_livePublished = text;
    SetEnvironmentVariableA("LPC_HOST_LIVE_OUT", text.empty() ? nullptr : text.c_str());
}
// guest: the host's live state to take now ("" = nothing): when it changed, and once a second anyway (a flag of ours that
// went its own way is put back); only while following the host (same tables, no order pending, same version)
std::string GuestLiveText() {   // under g_lock
    if (g_fast.load() != 2) return std::string();
    std::string in = Env("LPC_HOST_LIVE_IN");
    if (in.size() < 3 || in.compare(0, 3, "v1\n") != 0) return std::string();
    in = in.substr(3);
    double now = NowS();
    if (in == g_liveIn && now - g_liveAppliedAt < 1.0) return std::string();
    g_liveIn = in;
    g_liveAppliedAt = now;
    return in;
}

void Lp1CoopFrame() {
    g_frameThread = GetCurrentThreadId();
    int mission = -1;
    std::string stage, live, liveIn;
    bool cleared = false;
    if (g_role == Lp1CoopRole::Host) {   // outside g_lock (mission's own lock)
        cleared = Lp1MissionCoopCleared(&mission, &stage);
        live = Lp1MissionCoopLive();
    }
    {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Poll();
    int fast = 0;
    if (g_role == Lp1CoopRole::Guest && g_localIn && Lp1CoopInCampaign() && g_members <= 1) {   // step 4 (the drop test's resumed guest; not while loading)
        double now = NowS();
        if (!g_aloneSince) g_aloneSince = now;
        if (!g_cutOff && now - g_aloneSince > 5.0) {
            g_cutOff = true;
            g_droppedNote = true;
            Log("coop sync: guest: LP2's session has nobody else for 5 s: cut off from the host (follows nothing now)");
        }
    } else { g_aloneSince = 0; if (g_role != Lp1CoopRole::Guest || g_members > 1) g_cutOff = false; }
    if (g_role == Lp1CoopRole::Host) fast = 1;
    else if (g_role == Lp1CoopRole::Guest && !g_cutOff && g_hostVersion == kSyncVersion && !g_hostTable.empty() && g_seenOrder &&
             g_appliedSeq == g_hostSeq && WarpSameTables(Lp1CurrentTable(), g_hostTable)) fast = 2;
    g_fast.store(fast);
    if (g_role == Lp1CoopRole::Host) { HostIdle(); HostClear(cleared, mission, stage); HostLive(live); }
    else if (g_role == Lp1CoopRole::Guest && !g_cutOff) { GuestFrame(); GuestState(); liveIn = GuestLiveText(); }
    if (g_droppedNote) {
        g_droppedNote = false;
        g_lastText = "left the host's game";
        if (!g_hostTable.empty() || g_appliedSeq)
            UiNotify("You left the host's game: the connection was lost, or you were still loading when the team went on. "
                     "You can join again when the host is back in the campaign lobby", UiNotifyKind::Error);
        Log("coop sync: guest: left the host's game (role gone)");
    }
    }
    if (!liveIn.empty()) {   // outside g_lock: mission.cpp and the doors take their own locks
        auto m = Parse(liveIn);
        if (atoi(m["lpcsync"].c_str()) == kSyncVersion) {
            std::string what;
            int n = Lp1MissionCoopApplyLive(m, &what);
            std::lock_guard<std::recursive_mutex> l(g_lock);
            TakePosts((unsigned)strtoul(m["s.posts"].c_str(), nullptr, 16), "the host");
            g_liveApplies++;
            if (n) { g_liveChanges += n; g_liveWhat = what; Log("coop sync: guest: the host's mission state: %s", what.c_str()); }
        }
    }
}

int Lp1CoopFast() { return g_fast.load(); }

std::string Lp1CoopStatusJson() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Poll();
    auto q = [](const std::string& s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (c == '\n') { o += "\\n"; continue; } o += c; } return o + "\""; };
    char b[512];
    _snprintf_s(b, _TRUNCATE,
                "{\"ok\":true,\"role\":\"%s\",\"members\":%d,\"version\":%d,\"host_seq\":%u,\"applied_seq\":%u,\"published_seq\":%u,"
                "\"followed\":%d,\"clears\":%d,\"refused\":%d,\"tables_set\":%d,\"host_version\":%d,\"waits\":%d,\"wait_timeouts\":%d,"
                "\"last_wait_s\":%.1f,\"wait_limit_s\":%.0f,\"waiting\":%s,",
                Lp1CoopRoleName(g_role), g_members, kSyncVersion, g_hostSeq, g_appliedSeq, g_seq, g_followed, g_clears, g_refused, g_tablesSet,
                g_hostVersion, g_waits, g_waitTimeouts, g_lastWaitSeconds, g_waitLimit, g_waitSince ? "true" : "false");
    std::string s = b;
    s += "\"last_wait_missing\":" + q(g_lastWaitMissing) + ",\"host_table\":" + q(g_hostTable) + ",\"text\":" + q(g_lastText) +
         ",\"current_table\":" + q(Lp1CurrentTable()) + ",\"silent_cuts\":" + std::to_string(g_silentCuts) + ",\"local_in\":" + (g_localIn ? "true" : "false") +
         ",\"fast\":" + std::to_string(g_fast.load()) + ",\"live_bytes\":" + std::to_string(g_role == Lp1CoopRole::Host ? g_livePublished.size() : g_liveIn.size()) +
         ",\"live_applies\":" + std::to_string(g_liveApplies) + ",\"live_changes\":" + std::to_string(g_liveChanges) + ",\"live_last\":" + q(g_liveWhat) + ",\"post_follows\":" + std::to_string(g_postFollows) + ",\"cut_off\":" + (g_cutOff ? "true" : "false") + ",\"late_join\":" + std::to_string(g_lateJoin) + ",\"lock_kept_open\":" + std::to_string(g_lockKept);
    s += ",\"net_members\":[";
    for (size_t i = 0; i < g_net.size(); i++) {
        const NetMember& m = g_net[i];
        char e[64];
        _snprintf_s(e, _TRUNCATE, ",\"seq\":%u,\"alive\":%s,\"silent_s\":%.1f}", m.seq, m.alive ? "true" : "false", NowS() - m.beatAt);
        s += (i ? "," : "") + std::string("{\"name\":") + q(m.name) + ",\"st\":" + q(m.st) + e;
    }
    s += "]}";
    return s;
}

void Lp1CoopInstall() {
    wchar_t ini[MAX_PATH];
    GetModuleFileNameW(nullptr, ini, MAX_PATH);
    std::wstring p(ini);
    p = p.substr(0, p.find_last_of(L"\\/") + 1) + L"LPC.ini";
    int s = GetPrivateProfileIntW(L"Coop", L"SpawnWaitSeconds", 120, p.c_str());
    if (s < 5) s = 5;
    if (s > 600) s = 600;
    g_waitLimit = (float)s;
    g_lateJoin = GetPrivateProfileIntW(L"Coop", L"LateJoin", 0, p.c_str());
    HookCode((void*)0x01006EB0, (void*)hkLockStep, (void**)&oLockStep,
             "stepLockSession 0x01006EB0 (coop sync: [Coop] LateJoin=1 keeps LP1 stages open to late joiners)");
    HookCode((void*)kAddrAreaSyncStep, (void*)hkSyncStep, (void**)&oSyncStep,
             "area-start sync step 0x01007FD0 (coop sync: spawn wait limit, who it waited for)");
}
