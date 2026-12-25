// xlive emulation, part 2: XSession* on platform lobbies, search, invites, QoS data, UI.
//
// Every hosted session (Live or System Link) gets a lobby, so friends can join through an invite. Lobby data:
//   tag, ver      private tag + version key (search only lists lobbies with both; set in the platform)
//   mode          "live" or "syslink"
//   info          hex XSESSION_INFO (session id, host XNADDR, key)
//   slots         "maxPublic,maxPrivate,filledPublic,filledPrivate"
//   ctx, props    the host's user contexts/properties at create time ("id:value,..."), used as search filters
//   qos           hex of the host's XNetQosListen data (LP2 can carry session details there)
//   host          host's display name
//   rules         the host's LPC.ini [Rules] ("Key=Value\n...", host rules such as THERMAL ENERGY; Thermal 2026-11-24)
//   sync          the host's co-op order for LP1 missions (CoopSync 2026-12-23: stage, mission state; dinput8.dll's
//                 lp1_coop.cpp writes it, guests follow it)
// Joining: XSessionCreate without the HOST flag (LP2 does this after a search or an invite) joins the lobby whose
// session id matches. LP2's own member protocol, host migration and drop handling run unchanged on top.
// Invites: platform JoinRequested -> join the lobby -> XN_LIVE_INVITE_ACCEPTED -> XInviteGetAcceptedInfo.
// Host rules (Thermal 2026-11-24): our dinput8.dll puts its [Rules] into the process environment variable
// LPC_HOST_RULES_OUT; a host publishes it as lobby data "rules" (WriteLobby, and again when it changes). A client
// in a session with a lobby gets LPC_HOST_RULES_IN = "v1\n" + the host's rules (removed when it isn't one), which
// dinput8.dll reads (src\lp1\lp1_teng.cpp HostRule). Environment variables: no extra exports or ordinals.
// Co-op sync (CoopSync 2026-12-23), the same way: LPC_HOST_SYNC_OUT -> lobby data "sync" -> a client's
// LPC_HOST_SYNC_IN ("v1\n" + it). LPC_NET_ROLE tells dinput8.dll what we are: "host <members>" while we host a session,
// "client <members>" in someone else's, absent otherwise. Checked every 100 ms (lobby data reads are local).
// Life signs (CoopSync 2026-12-23): a client puts LPC_GUEST_STATE_OUT into its lobby MEMBER data "state"; a host gets
// LPC_NET_MEMBERS = one "name\talive\tstate" line per other lobby member (alive = the platform still sees the peer).
// System Link over Steam: LAN broadcasts go to the other members of our lobbies, so a friend who accepted an invite
// also finds the host through LP2's System Link search.
#include "emu.h"
#include <map>
#include <mutex>
#include <vector>
#include <deque>
#include <cstdio>

namespace emu {
void Pend(XOVERLAPPED* ov);
void MarkLost(uint64_t id);
void RememberPeer(uint64_t id);
std::string LocalQosBlob(const XNKID* kid);
const std::map<DWORD, DWORD>& Contexts();
const std::map<DWORD, std::pair<DWORD, std::string>>& Props();

static std::recursive_mutex g_mx;
#define LOCK std::lock_guard<std::recursive_mutex> lk_(g_mx)

struct Session {
    HANDLE h;
    DWORD flags, pub, priv;
    XSESSION_INFO info;
    ULONGLONG nonce;
    bool host, syslink;
    uint64_t lobby = 0;
    bool wantLobby = false;  // host: waiting for LobbyCreated; client: waiting for LobbyEntered
    std::vector<XUID> members;
    std::vector<bool> memberPriv;
    int state = 0;           // 0 created, 1 started, 2 ended
    // coopdoor 2026-12-23: a client that joined from a System Link answer (no search, no invite) looks the host's lobby
    // up by session id, so it gets the lobby's data too (the host's [Rules]: LPC_HOST_RULES_IN below)
    bool findLobby = false;
    DWORD findAt = 0;
    int findTries = 0;
};
static std::map<HANDLE, Session*> g_sess;
static uint32_t g_nextHandle = 0x4C530001;

struct LobbyView {           // what we know about a lobby from its data
    bool haveInfo = false;
    XSESSION_INFO info = {};
    std::string mode, qos, host;
    DWORD pub = 0, priv = 0, filledPub = 0, filledPriv = 0;
    std::vector<XUSER_CONTEXT> ctx;
    std::vector<std::pair<DWORD, LONGLONG>> props;
};
static std::map<uint64_t, LobbyView> g_lobbies;

struct PendingSearch {
    XOVERLAPPED* ov;
    DWORD* pcb;
    XSESSION_SEARCHRESULT_HEADER* res;
    DWORD max, cap = 0;
    std::vector<XUSER_CONTEXT> ctx;
    std::vector<XUSER_PROPERTY> props;
    bool byId;
    XNKID kid;
    bool done = false;
    DWORD status = 0;
    DWORD started;
};
static std::deque<PendingSearch*> g_searches;

struct Invite { bool pending = false, ready = false; uint64_t lobby = 0, from = 0; XINVITE_INFO info = {}; };
static Invite g_invite;

// ---------------------------------------------------------------- helpers
static std::string Hex(const void* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += d[((const BYTE*)p)[i] >> 4]; s += d[((const BYTE*)p)[i] & 15]; }
    return s;
}
static std::string Unhex(const std::string& s) {
    std::string o;
    auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) o += (char)(v(s[i]) * 16 + v(s[i + 1]));
    return o;
}
static DWORD Done(XOVERLAPPED* ov, DWORD status, DWORD result = 0) {
    if (!ov) return status;
    Complete(ov, status, result);
    return ERROR_IO_PENDING;
}
static Session* S(HANDLE h) { auto it = g_sess.find(h); return it == g_sess.end() ? nullptr : it->second; }
static void RandomBytes(void* p, size_t n) {
    for (size_t i = 0; i < n; i++) ((BYTE*)p)[i] = (BYTE)(rand() ^ (GetTickCount() >> (i & 7)) ^ (i * 0x9E));
}

static void ReadLobby(uint64_t lobby) {
    IPlatform* p = P();
    if (!p) return;
    LobbyView v;
    std::string info = Unhex(p->LobbyGetData(lobby, "info"));
    if (info.size() == sizeof(XSESSION_INFO)) { memcpy(&v.info, info.data(), sizeof(v.info)); v.haveInfo = true; }
    v.mode = p->LobbyGetData(lobby, "mode");
    v.qos = Unhex(p->LobbyGetData(lobby, "qos"));
    v.host = p->LobbyGetData(lobby, "host");
    sscanf_s(p->LobbyGetData(lobby, "slots").c_str(), "%lu,%lu,%lu,%lu", &v.pub, &v.priv, &v.filledPub, &v.filledPriv);
    std::string c = p->LobbyGetData(lobby, "ctx"), pr = p->LobbyGetData(lobby, "props");
    for (const char* q = c.c_str(); *q;) {
        XUSER_CONTEXT x;
        int used = 0;
        if (sscanf_s(q, "%lx:%lu%n", &x.dwContextId, &x.dwValue, &used) != 2) break;
        v.ctx.push_back(x);
        q += used;
        if (*q == ',') q++;
    }
    for (const char* q = pr.c_str(); *q;) {
        DWORD id;
        LONGLONG val;
        int used = 0;
        if (sscanf_s(q, "%lx:%lld%n", &id, &val, &used) != 2) break;
        v.props.push_back({id, val});
        q += used;
        if (*q == ',') q++;
    }
    uint64_t hostId;
    if (v.haveInfo) PeerFromXnAddr(&v.info.hostAddress, &hostId);  // learns the host's fake IP
    LOCK;
    g_lobbies[lobby] = v;
}

static std::string HostRulesOut() {   // Thermal 2026-11-24: set by dinput8.dll
    static char buf[16384];
    DWORD n = GetEnvironmentVariableA("LPC_HOST_RULES_OUT", buf, sizeof(buf));
    return n > 0 && n < sizeof(buf) ? std::string(buf, n) : std::string();
}
static std::string g_rulesPublished;   // Thermal 2026-11-24: what our host lobbies carry
static std::string g_rulesIn = "-";    // Thermal 2026-11-24: what LPC_HOST_RULES_IN holds ("-" = never set)
static std::string EnvOut(const char* name) {   // CoopSync 2026-12-23
    static char buf[16384];
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    return n > 0 && n < sizeof(buf) ? std::string(buf, n) : std::string();
}
static std::string g_syncPublished;    // CoopSync 2026-12-23: what our host lobbies carry as "sync"
static std::string g_syncIn = "-";     // what LPC_HOST_SYNC_IN holds ("-" = never set)
static std::string g_livePublished;    // CoopSync 2026-12-23 (step 3): the host's live LP1 mission state ("live")
static std::string g_liveIn = "-";     // what LPC_HOST_LIVE_IN holds
static unsigned g_liveSets;
static std::string g_role = "-";       // what LPC_NET_ROLE holds
static std::string g_membersOut = "-"; // what LPC_NET_MEMBERS holds (host)
static std::string g_stateSent;        // our member data "state" (client)

static void WriteLobby(Session* s) {
    IPlatform* p = P();
    if (!p || !s->lobby || p->LobbyOwner(s->lobby) != p->SelfId()) return;
    char slots[64];
    DWORD fp = 0, fv = 0;
    for (size_t i = 0; i < s->members.size(); i++) (s->memberPriv[i] ? fv : fp)++;
    _snprintf_s(slots, _TRUNCATE, "%lu,%lu,%lu,%lu", s->pub, s->priv, fp, fv);
    std::string c, pr;
    for (auto& kv : Contexts()) {
        char b[32];
        _snprintf_s(b, _TRUNCATE, "%lx:%lu", kv.first, kv.second);
        c += (c.empty() ? "" : ",") + std::string(b);
    }
    for (auto& kv : Props()) {
        LONGLONG v = 0;
        const std::string& raw = kv.second.second;
        memcpy(&v, raw.data(), raw.size() < 8 ? raw.size() : 8);
        if (kv.second.first == XUSER_DATA_TYPE_INT32) v = (LONG)v;
        else if (kv.second.first != XUSER_DATA_TYPE_INT64) continue;  // only numbers are useful as filters
        char b[48];
        _snprintf_s(b, _TRUNCATE, "%lx:%lld", kv.first, v);
        pr += (pr.empty() ? "" : ",") + std::string(b);
    }
    p->LobbySetData(s->lobby, "mode", s->syslink ? "syslink" : "live");
    p->LobbySetData(s->lobby, "info", Hex(&s->info, sizeof(s->info)));
    p->LobbySetData(s->lobby, "slots", slots);
    p->LobbySetData(s->lobby, "ctx", c);
    p->LobbySetData(s->lobby, "props", pr);
    p->LobbySetData(s->lobby, "host", p->SelfName());
    g_rulesPublished = HostRulesOut();   // Thermal 2026-11-24: host rules
    p->LobbySetData(s->lobby, "rules", g_rulesPublished);
    g_syncPublished = EnvOut("LPC_HOST_SYNC_OUT");   // CoopSync 2026-12-23
    p->LobbySetData(s->lobby, "sync", g_syncPublished);
    g_livePublished = EnvOut("LPC_HOST_LIVE_OUT");   // step 3
    p->LobbySetData(s->lobby, "live", g_livePublished);
    std::string qos = LocalQosBlob(&s->info.sessionID);
    p->LobbySetData(s->lobby, "qos", Hex(qos.data(), qos.size()));
}

static Session* SessionForKid(const XNKID* kid) {
    for (auto& kv : g_sess)
        if (!memcmp(kv.second->info.sessionID.ab, kid->ab, 8)) return kv.second;
    return nullptr;
}
static uint64_t LobbyForKid(const XNKID* kid) {
    for (auto& kv : g_lobbies)
        if (kv.second.haveInfo && !memcmp(kv.second.info.sessionID.ab, kid->ab, 8)) return kv.first;
    return 0;
}

// called from emu_net.cpp
void PublishQos(const XNKID* kid, const std::string&) {
    LOCK;
    if (Session* s = SessionForKid(kid)) WriteLobby(s);
}
std::string QosBlobForKid(const XNKID* kid, uint64_t) {
    LOCK;
    uint64_t l = LobbyForKid(kid);
    return l ? g_lobbies[l].qos : std::string();
}
void CancelPendingFor(XOVERLAPPED* ov) {
    LOCK;
    for (auto* s : g_searches)
        if (s->ov == ov) s->done = true, s->status = ERROR_CANCELLED;
}

// ---------------------------------------------------------------- create / delete
DWORD SessionCreate(DWORD flags, DWORD user, DWORD pub, DWORD priv, ULONGLONG* nonce, XSESSION_INFO* info,
                    XOVERLAPPED* ov, HANDLE* ph) {
    IPlatform* p = P();
    if (!p) return Done(ov, ERROR_NETWORK_UNREACHABLE);
    if (!info || !ph) return Done(ov, ERROR_INVALID_PARAMETER);
    LOCK;
    Session* s = new Session();
    s->h = (HANDLE)(uintptr_t)g_nextHandle++;
    s->flags = flags;
    s->pub = pub;
    s->priv = priv;
    s->host = (flags & XSESSION_CREATE_HOST) != 0;
    s->syslink = (flags & (XSESSION_CREATE_USES_PRESENCE | XSESSION_CREATE_USES_STATS | XSESSION_CREATE_USES_MATCHMAKING |
                           XSESSION_CREATE_USES_ARBITRATION)) == 0;
    if (s->host) {
        RandomBytes(&s->info.sessionID, 8);
        s->info.sessionID.ab[0] = (s->info.sessionID.ab[0] & ~XNET_XNKID_MASK) |
                                  (s->syslink ? XNET_XNKID_SYSTEM_LINK : XNET_XNKID_ONLINE_PEER);
        RandomBytes(&s->info.keyExchangeKey, 16);
        SelfXnAddr(&s->info.hostAddress);
        RandomBytes(&s->nonce, 8);
        *info = s->info;
        s->wantLobby = true;
        if (g_qmSearchTick && GetTickCount() - g_qmSearchTick < 8000) {   // QmNotice: Quick Match found nothing
            g_qmSearchTick = 0;
            NetNote("qm_hosting", s->syslink ? "syslink" : "online");
            Logf("emu: Quick Match found no game; LP2 made this player the host of a new one");
        }
        p->LobbyCreate((int)(pub + priv ? pub + priv : 4));
    } else {
        s->info = *info;  // the host's session (from a search, an invite or a System Link answer)
        RandomBytes(&s->nonce, 8);
        uint64_t l = LobbyForKid(&info->sessionID);
        if (l) {
            s->lobby = l;
            uint64_t m[64];
            int n = p->LobbyMembers(l, m, 64);
            bool in = false;
            for (int i = 0; i < n; i++) in |= m[i] == p->SelfId();
            if (!in) { s->wantLobby = true; p->LobbyJoin(l); }
        } else {
            Logf("emu: joining session %s without a known lobby (System Link answer?): looking it up", KidStr(&info->sessionID).c_str());
            s->findLobby = true;   // coopdoor 2026-12-23
            s->findAt = GetTickCount();
            s->findTries = 1;
            p->LobbyRequestList();
        }
    }
    if (nonce) *nonce = s->nonce;
    g_sess[s->h] = s;
    *ph = s->h;
    Logf("emu: session %p created: %s %s slots %lu+%lu kid %s", s->h, s->host ? "host" : "client",
         s->syslink ? "syslink" : "live", pub, priv, KidStr(&s->info.sessionID).c_str());
    (void)user;
    return Done(ov, 0);
}

DWORD SessionDelete(HANDLE h, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    if (s->lobby && P()) {
        bool shared = false;  // another session of ours on the same lobby (LP2 keeps a few XSessions)
        for (auto& kv : g_sess) shared |= kv.second != s && kv.second->lobby == s->lobby;
        if (!shared) P()->LobbyLeave(s->lobby);
    }
    g_sess.erase(h);
    delete s;
    return Done(ov, 0);
}

bool IsOurHandle(HANDLE h) { LOCK; return g_sess.count(h) != 0; }
DWORD CloseOurHandle(HANDLE h) { SessionDelete(h, nullptr); return 0; }

// ---------------------------------------------------------------- state changes
DWORD SessionStart(HANDLE h, DWORD, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    s->state = 1;
    return Done(ov, 0);
}
DWORD SessionEnd(HANDLE h, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    s->state = 2;
    return Done(ov, 0);
}
DWORD SessionModify(HANDLE h, DWORD flags, DWORD pub, DWORD priv, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    s->flags = (s->flags & XSESSION_CREATE_HOST) | (flags & ~XSESSION_CREATE_HOST);
    s->pub = pub;
    s->priv = priv;
    if (s->lobby && P()) {
        P()->LobbySetJoinable(s->lobby, (flags & 0x00000400 /*JOIN_IN_PROGRESS_DISABLED*/) == 0 || s->state != 1);
        WriteLobby(s);
    }
    return Done(ov, 0);
}
DWORD SessionWriteStats(HANDLE h, XOVERLAPPED* ov) { return Done(ov, IsOurHandle(h) ? 0 : ERROR_INVALID_HANDLE); }

static void AddMember(Session* s, XUID x, bool priv) {
    for (XUID m : s->members)
        if (m == x) return;
    s->members.push_back(x);
    s->memberPriv.push_back(priv);
}
static void RemoveMember(Session* s, XUID x) {
    for (size_t i = 0; i < s->members.size(); i++)
        if (s->members[i] == x) { s->members.erase(s->members.begin() + i); s->memberPriv.erase(s->memberPriv.begin() + i); return; }
}
DWORD SessionJoinLocal(HANDLE h, DWORD n, const DWORD* users, const BOOL* priv, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s || !P()) return Done(ov, ERROR_INVALID_HANDLE);
    for (DWORD i = 0; i < n; i++)
        if (users && users[i] == 0) AddMember(s, XuidOf(P()->SelfId()), priv && priv[i]);
    WriteLobby(s);
    return Done(ov, 0);
}
DWORD SessionJoinRemote(HANDLE h, DWORD n, const XUID* xuids, const BOOL* priv, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    for (DWORD i = 0; i < n && xuids; i++) AddMember(s, xuids[i], priv && priv[i]);
    WriteLobby(s);
    return Done(ov, 0);
}
DWORD SessionLeaveLocal(HANDLE h, DWORD n, const DWORD* users, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s || !P()) return Done(ov, ERROR_INVALID_HANDLE);
    for (DWORD i = 0; i < n; i++)
        if (users && users[i] == 0) RemoveMember(s, XuidOf(P()->SelfId()));
    WriteLobby(s);
    return Done(ov, 0);
}
DWORD SessionLeaveRemote(HANDLE h, DWORD n, const XUID* xuids, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s) return Done(ov, ERROR_INVALID_HANDLE);
    for (DWORD i = 0; i < n && xuids; i++) RemoveMember(s, xuids[i]);
    WriteLobby(s);
    return Done(ov, 0);
}

DWORD SessionMigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info, XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s || !info) return Done(ov, ERROR_INVALID_HANDLE);
    if (user != XUSER_INDEX_NONE) {  // we are the new host: same session id, our address
        s->host = true;
        s->flags |= XSESSION_CREATE_HOST;
        SelfXnAddr(&s->info.hostAddress);
        *info = s->info;
        if (s->lobby && P()) {
            uint64_t owner = P()->LobbyOwner(s->lobby);
            if (owner != P()->SelfId() && !P()->PeerAlive(owner)) Logf("emu: migrate: old lobby owner gone, waiting for ownership");
            WriteLobby(s);  // only lands if we own the lobby; SessionsFrame retries when ownership arrives
        }
        Logf("emu: session %p: we are the new host", h);
    } else {
        s->host = false;
        s->flags &= ~XSESSION_CREATE_HOST;
        s->info = *info;
        Logf("emu: session %p: new host %s", h, XnStr(&info->hostAddress).c_str());
    }
    return Done(ov, 0);
}

// Co-op: arbitration always succeeds, with every member as a trustworthy registrant.
DWORD SessionArbitrationRegister(HANDLE h, DWORD, ULONGLONG, DWORD* pcb, XSESSION_REGISTRATION_RESULTS* res,
                                 XOVERLAPPED* ov) {
    LOCK;
    Session* s = S(h);
    if (!s || !pcb) return Done(ov, ERROR_INVALID_HANDLE);
    DWORD n = (DWORD)s->members.size();
    DWORD need = sizeof(XSESSION_REGISTRATION_RESULTS) + n * (sizeof(XSESSION_REGISTRANT) + sizeof(XUID));
    if (!res || *pcb < need) { *pcb = need; return ERROR_INSUFFICIENT_BUFFER; }
    auto reg = (XSESSION_REGISTRANT*)(res + 1);
    auto users = (XUID*)(reg + n);
    res->wNumRegistrants = n;
    res->rgRegistrants = reg;
    for (DWORD i = 0; i < n; i++) {
        reg[i].qwMachineID = PeerFromXuid(s->members[i]);
        reg[i].bTrustworthiness = 1;
        reg[i].bNumUsers = 1;
        reg[i].rgUsers = &users[i];
        users[i] = s->members[i];
    }
    return Done(ov, 0, need);
}

// ---------------------------------------------------------------- search
// LP2 allocates numResults * 0x1AC + 8 bytes (FUN_004077C0) and treats ERROR_INSUFFICIENT_BUFFER as an error, so the
// minimum we ask for is a header plus the bare results; contexts/properties go into whatever space is left.
static const DWORD kMinPerResult = sizeof(XSESSION_SEARCHRESULT);

static bool Matches(const LobbyView& v, const PendingSearch& q) {
    if (!v.haveInfo || v.mode != "live") return false;
    if (q.byId) return !memcmp(v.info.sessionID.ab, q.kid.ab, 8);
    for (auto& c : q.ctx)
        for (auto& lc : v.ctx)
            if (lc.dwContextId == c.dwContextId && lc.dwValue != c.dwValue) return false;
    for (auto& pr : q.props) {
        DWORD t = pr.dwPropertyId >> 28;
        if (t != XUSER_DATA_TYPE_INT32 && t != XUSER_DATA_TYPE_INT64) continue;
        LONGLONG want = t == XUSER_DATA_TYPE_INT32 ? pr.value.nData : pr.value.i64Data;
        for (auto& lp : v.props)
            if (lp.first == pr.dwPropertyId && lp.second != want) return false;
    }
    return true;
}

static DWORD FillResults(PendingSearch* q) {
    IPlatform* p = P();
    XSESSION_SEARCHRESULT_HEADER* hdr = q->res;
    auto out = (XSESSION_SEARCHRESULT*)(hdr + 1);
    std::vector<std::pair<uint64_t, const LobbyView*>> hits;
    for (auto& kv : g_lobbies) {
        if (hits.size() >= q->max) break;
        if (!Matches(kv.second, *q)) continue;
        if (p && p->LobbyOwner(kv.first) == p->SelfId()) continue;  // not our own session
        hits.push_back({kv.first, &kv.second});
    }
    BYTE* extra = (BYTE*)(out + hits.size());
    BYTE* end = (BYTE*)hdr + q->cap;
    DWORD n = 0;
    for (auto& h : hits) {
        const LobbyView& v = *h.second;
        XSESSION_SEARCHRESULT& r = out[n++];
        memset(&r, 0, sizeof(r));
        r.info = v.info;
        uint64_t hostId;
        PeerFromXnAddr(&v.info.hostAddress, &hostId);  // learns the host's fake IP
        DWORD members = p ? (DWORD)p->LobbyMembers(h.first, nullptr, 0) : 0;
        r.dwFilledPublicSlots = v.filledPub ? v.filledPub : members;
        r.dwFilledPrivateSlots = v.filledPriv;
        r.dwOpenPublicSlots = v.pub > r.dwFilledPublicSlots ? v.pub - r.dwFilledPublicSlots : 0;
        r.dwOpenPrivateSlots = v.priv > v.filledPriv ? v.priv - v.filledPriv : 0;
        DWORD nc = (DWORD)v.ctx.size();
        while (nc && extra + nc * sizeof(XUSER_CONTEXT) > end) nc--;
        r.cContexts = nc;
        r.pContexts = nc ? (XUSER_CONTEXT*)extra : nullptr;
        memcpy(extra, v.ctx.data(), nc * sizeof(XUSER_CONTEXT));
        extra += nc * sizeof(XUSER_CONTEXT);
        DWORD np = (DWORD)v.props.size();
        while (np && extra + np * sizeof(XUSER_PROPERTY) > end) np--;
        r.cProperties = np;
        r.pProperties = np ? (XUSER_PROPERTY*)extra : nullptr;
        for (DWORD i = 0; i < np; i++) {
            XUSER_PROPERTY& pp = r.pProperties[i];
            memset(&pp, 0, sizeof(pp));
            pp.dwPropertyId = v.props[i].first;
            pp.value.type = (BYTE)(pp.dwPropertyId >> 28);
            if (pp.value.type == XUSER_DATA_TYPE_INT32) pp.value.nData = (LONG)v.props[i].second;
            else pp.value.i64Data = v.props[i].second;
        }
        extra += np * sizeof(XUSER_PROPERTY);
        if (nc < v.ctx.size() || np < v.props.size())
            Logf("emu: search result %lu: %lu/%u contexts, %lu/%u properties fit LP2's buffer", n, nc,
                 (unsigned)v.ctx.size(), np, (unsigned)v.props.size());
    }
    hdr->dwSearchResults = n;
    hdr->pResults = n ? out : nullptr;
    Logf("emu: search done: %lu of %u lobbies match", n, (unsigned)g_lobbies.size());
    return 0;
}

static DWORD StartSearch(PendingSearch* q) {
    IPlatform* p = P();
    if (!p) { XOVERLAPPED* ov = q->ov; delete q; return Done(ov, ERROR_NETWORK_UNREACHABLE); }
    DWORD need = sizeof(XSESSION_SEARCHRESULT_HEADER) + q->max * kMinPerResult;
    if (!q->res || !q->pcb || *q->pcb < need) {
        // size query: ask for LP2's own per-result size, enough for 32 contexts + 16 properties
        if (q->pcb) *q->pcb = sizeof(XSESSION_SEARCHRESULT_HEADER) + q->max * 0x1AC;
        delete q;
        return ERROR_INSUFFICIENT_BUFFER;
    }
    q->cap = *q->pcb;
    memset(q->res, 0, q->cap);
    q->started = GetTickCount();
    {
        LOCK;
        g_searches.push_back(q);
    }
    p->LobbyRequestList();
    if (q->ov) { Pend(q->ov); return ERROR_IO_PENDING; }
    // synchronous: pump until the list arrives (the game thread is blocked anyway)
    for (int i = 0; i < 500 && !q->done; i++) { Frame(); Sleep(10); }
    LOCK;
    for (auto it = g_searches.begin(); it != g_searches.end(); ++it)
        if (*it == q) { g_searches.erase(it); break; }
    DWORD st = q->done ? q->status : ERROR_TIMEOUT;
    delete q;
    return st;
}

DWORD SessionSearchEx(DWORD, DWORD, DWORD numResults, WORD numProps, WORD numCtx, const XUSER_PROPERTY* props,
                      const XUSER_CONTEXT* ctx, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov) {
    auto q = new PendingSearch();
    q->ov = ov;
    q->pcb = pcb;
    q->res = res;
    q->max = numResults ? numResults : 1;
    if (ctx) q->ctx.assign(ctx, ctx + numCtx);
    if (props) q->props.assign(props, props + numProps);
    q->byId = false;
    return StartSearch(q);
}
DWORD SessionSearchByID(const XNKID& kid, DWORD, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov) {
    auto q = new PendingSearch();
    q->ov = ov;
    q->pcb = pcb;
    q->res = res;
    q->max = 1;
    q->byId = true;
    q->kid = kid;
    return StartSearch(q);
}

// ---------------------------------------------------------------- invites / UI
DWORD InviteGetAcceptedInfo(DWORD user, XINVITE_INFO* info) {
    LOCK;
    if (user != 0 || !info || !g_invite.ready) return Dummy(5315, user, info);
    *info = g_invite.info;
    return 0;
}
static uint64_t CurrentLobby() {  // the Live session's lobby if there is one, else the newest with a lobby
    uint64_t best = 0;
    for (auto& kv : g_sess)
        if (kv.second->lobby && !kv.second->syslink) return kv.second->lobby;
        else if (kv.second->lobby) best = kv.second->lobby;
    return best;
}
DWORD ShowGameInviteUI(DWORD, const XUID*, UINT) {
    LOCK;
    uint64_t l = CurrentLobby();
    if (!l || !P()) { Logf("emu: invite UI: no session lobby yet (host a game first)"); return 0; }
    P()->ShowInviteOverlay(l);
    return 0;
}
DWORD ShowFriendsUI(DWORD) { if (P()) P()->ShowOverlay("friends", 0); return 0; }
DWORD ShowGuideUI(DWORD) { if (P()) P()->ShowOverlay("friends", 0); return 0; }
DWORD ShowGamerCardUI(DWORD, XUID x) { if (P()) P()->ShowOverlay("steamid", PeerFromXuid(x)); return 0; }

static void TryFinishInvite() {
    if (!g_invite.pending || g_invite.ready) return;
    auto it = g_lobbies.find(g_invite.lobby);
    if (it == g_lobbies.end() || !it->second.haveInfo) return;
    XINVITE_INFO& i = g_invite.info;
    memset(&i, 0, sizeof(i));
    i.xuidInviter = XuidOf(g_invite.from);
    i.xuidInvitee = XuidOf(P()->SelfId());
    i.dwTitleID = 0x4D5307D6;  // LP2's GFWL title id is not known; LP2 shouldn't check it (to verify in the log)
    i.hostInfo = it->second.info;
    i.fFromGameInvite = TRUE;
    g_invite.ready = true;
    Logf("emu: invite ready: lobby %016llx host %s mode %s", g_invite.lobby, XnStr(&i.hostInfo.hostAddress).c_str(),
         it->second.mode.c_str());
    Notify(XN_LIVE_INVITE_ACCEPTED, 0);  // param = user index
}

// ---------------------------------------------------------------- platform events, per-frame work
void OnPlatformEvent(const PlatformEvent& e) {
    LOCK;
    IPlatform* p = P();
    switch (e.type) {
    case PEvt::LobbyCreated:
        for (auto& kv : g_sess) {
            Session* s = kv.second;
            if (!s->host || !s->wantLobby) continue;
            s->wantLobby = false;
            if (!e.ok) {
                Logf("emu: lobby create failed for session %p", s->h);
                NetNote("create_failed", "the Steam lobby could not be created");
                break;
            }
            s->lobby = e.lobby;
            p->LobbySetJoinable(e.lobby, true);
            WriteLobby(s);
            ReadLobby(e.lobby);
            char rp[64];
            _snprintf_s(rp, _TRUNCATE, "+connect_lobby %llu", e.lobby);
            p->SetRichPresence("connect", rp);
            Logf("emu: session %p has lobby %016llx", s->h, e.lobby);
            break;
        }
        break;
    case PEvt::LobbyEntered:
        Logf("emu: entered lobby %016llx ok %d", e.lobby, e.ok);
        if (!e.ok) { NetNote("join_failed", "the host's lobby could not be entered (full, closed or gone)"); break; }
        {   // XliveSetup: an invite into a game of another version: say so (search results never list those)
            std::string v = p->LobbyGetData(e.lobby, "ver");
            if (!v.empty() && v != g_cfg.versionKey) {
                char d[160];
                _snprintf_s(d, _TRUNCATE, "1|%s|%s", v.c_str(), g_cfg.versionKey.c_str());
                NetNote("other_version", d);
            }
        }
        ReadLobby(e.lobby);
        for (auto& kv : g_sess)
            if (kv.second->lobby == e.lobby) kv.second->wantLobby = false;
        {
            uint64_t m[64];
            int n = p->LobbyMembers(e.lobby, m, 64);
            for (int i = 0; i < n; i++) RememberPeer(m[i]);
        }
        TryFinishInvite();
        break;
    case PEvt::LobbyList:
        for (uint64_t l : e.lobbies) ReadLobby(l);
        for (auto& kv : g_sess) {   // coopdoor 2026-12-23: a System Link client's lobby, by session id
            Session* s = kv.second;
            if (!s->findLobby) continue;
            uint64_t l = LobbyForKid(&s->info.sessionID);
            if (!l) continue;
            s->findLobby = false;
            s->lobby = l;
            uint64_t m[64];
            int n = p->LobbyMembers(l, m, 64);
            bool in = false;
            for (int i = 0; i < n; i++) in |= m[i] == p->SelfId();
            if (!in) { s->wantLobby = true; p->LobbyJoin(l); }
            Logf("emu: session %p (System Link client): the host's lobby is %016llx (try %d)", s->h, l, s->findTries);
        }
        for (auto* q : g_searches)
            if (!q->done) { q->status = FillResults(q); q->done = true; }
        break;
    case PEvt::LobbyData:
        ReadLobby(e.lobby);
        TryFinishInvite();
        break;
    case PEvt::MemberJoined:
        Logf("emu: lobby %016llx: %016llx (%s) joined", e.lobby, e.user, p->PeerName(e.user).c_str());
        break;
    case PEvt::MemberLeft:
        Logf("emu: lobby %016llx: %016llx left", e.lobby, e.user);
        MarkLost(e.user);  // XNetGetConnectStatus -> LOST; LP2's own drop handling takes it from there
        break;
    case PEvt::JoinRequested:
        Logf("emu: invite/join request: lobby %016llx from %016llx", e.lobby, e.user);
        g_invite = Invite();
        g_invite.pending = true;
        g_invite.lobby = e.lobby;
        g_invite.from = e.user;
        p->LobbyJoin(e.lobby);  // join now, so System Link broadcasts reach the host too
        break;
    }
    // complete searches whose overlapped is waiting
    for (auto it = g_searches.begin(); it != g_searches.end();) {
        PendingSearch* q = *it;
        if (q->done && q->ov) {
            Complete(q->ov, q->status, q->status ? 0 : q->res->dwSearchResults);
            it = g_searches.erase(it);
            delete q;
        } else {
            ++it;
        }
    }
}

void SessionsFrame() {
    LOCK;
    IPlatform* p = P();
    DWORD now = GetTickCount();
    for (auto it = g_searches.begin(); it != g_searches.end();) {  // a lobby list that never comes: empty result
        PendingSearch* q = *it;
        if (!q->done && now - q->started > 8000) { q->status = FillResults(q); q->done = true; }
        if (q->done && q->ov) {
            Complete(q->ov, q->status, q->status ? 0 : q->res->dwSearchResults);
            it = g_searches.erase(it);
            delete q;
        } else {
            ++it;
        }
    }
    // after host migration: once we own the lobby, publish our address
    static DWORD last;
    if (p && now - last > 1000) {
        last = now;
        for (auto& kv : g_sess) {   // coopdoor 2026-12-23: ask again for a System Link client's lobby (every 3 s, 10 tries)
            Session* s = kv.second;
            if (!s->findLobby || now - s->findAt < 3000) continue;
            if (s->findTries >= 10) { s->findLobby = false; Logf("emu: session %p: no lobby for the System Link host found (no host rules)", s->h); continue; }
            s->findAt = now;
            s->findTries++;
            p->LobbyRequestList();
        }
        for (auto& kv : g_sess) {
            Session* s = kv.second;
            if (s->host && s->lobby && p->LobbyOwner(s->lobby) == p->SelfId()) {
                std::string cur = p->LobbyGetData(s->lobby, "info");
                if (cur != Hex(&s->info, sizeof(s->info))) WriteLobby(s);
                else if (HostRulesOut() != g_rulesPublished) {   // Thermal 2026-11-24: the host changed a rule
                    g_rulesPublished = HostRulesOut();
                    p->LobbySetData(s->lobby, "rules", g_rulesPublished);
                    Logf("emu: host rules republished (%u bytes)", (unsigned)g_rulesPublished.size());
                }
            }
        }
    }
    // Thermal 2026-11-24 / CoopSync 2026-12-23: every 100 ms, a host publishes its co-op order; a client hands the
    // host's rules and order to dinput8.dll; both say what they are (LPC_NET_ROLE)
    static DWORD lastSync;
    if (p && now - lastSync >= 100) {
        lastSync = now;
        std::string in, sync, live, role, members;
        bool client = false;
        for (auto& kv : g_sess) {
            Session* s = kv.second;
            if (s->host && s->lobby && p->LobbyOwner(s->lobby) == p->SelfId()) {
                std::string out = EnvOut("LPC_HOST_SYNC_OUT");
                if (out != g_syncPublished) {
                    g_syncPublished = out;
                    p->LobbySetData(s->lobby, "sync", out);
                    Logf("emu: co-op order published (%u bytes)", (unsigned)out.size());
                }
                std::string live = EnvOut("LPC_HOST_LIVE_OUT");   // step 3: changes only (flags, zones, doors: a few a minute)
                if (live != g_livePublished) {
                    g_livePublished = live;
                    p->LobbySetData(s->lobby, "live", live);
                    if (++g_liveSets == 1 || g_liveSets % 50 == 0) Logf("emu: co-op live state published (%u bytes, %u times)", (unsigned)live.size(), g_liveSets);
                }
            }
            if (role.empty()) role = (s->host ? "host " : "client ") + std::to_string(s->members.size());
            if (!s->host && s->lobby && !client) {
                client = true;
                in = "v1\n" + p->LobbyGetData(s->lobby, "rules");
                sync = "v1\n" + p->LobbyGetData(s->lobby, "sync");
                live = "v1\n" + p->LobbyGetData(s->lobby, "live");
                std::string st = EnvOut("LPC_GUEST_STATE_OUT");
                if (st != g_stateSent) { g_stateSent = st; p->LobbySetMemberData(s->lobby, "state", st); }
            }
            if (s->host && s->lobby && members.empty()) {   // the host: every other member's name, liveness, state
                uint64_t ids[16];
                int n = p->LobbyMembers(s->lobby, ids, 16);
                for (int i = 0; i < n; i++) {
                    if (ids[i] == p->SelfId()) continue;
                    members += p->PeerName(ids[i]) + "\t" + (p->PeerAlive(ids[i]) ? "1" : "0") + "\t" +
                               p->LobbyGetMemberData(s->lobby, ids[i], "state") + "\n";
                }
                if (members.empty()) members = "\n";   // a host alone: not "no session"
            }
        }
        if (members != g_membersOut) {
            SetEnvironmentVariableA("LPC_NET_MEMBERS", members.empty() ? nullptr : members.c_str());
            g_membersOut = members;
        }
        if (!client) { in.clear(); sync.clear(); live.clear(); }
        if (live != g_liveIn) {
            SetEnvironmentVariableA("LPC_HOST_LIVE_IN", client ? live.c_str() : nullptr);
            g_liveIn = live;
        }
        if (in != g_rulesIn) {
            SetEnvironmentVariableA("LPC_HOST_RULES_IN", client ? in.c_str() : nullptr);
            if (client || g_rulesIn != "-") Logf("emu: host rules for dinput8: %s (%u bytes)", client ? "the host's" : "none (not a client)", (unsigned)in.size());
            g_rulesIn = in;
        }
        if (sync != g_syncIn) {
            SetEnvironmentVariableA("LPC_HOST_SYNC_IN", client ? sync.c_str() : nullptr);
            if (client || g_syncIn != "-") Logf("emu: co-op order for dinput8: %s (%u bytes)", client ? "the host's" : "none (not a client)", (unsigned)sync.size());
            g_syncIn = sync;
        }
        if (role != g_role) {
            SetEnvironmentVariableA("LPC_NET_ROLE", role.empty() ? nullptr : role.c_str());
            Logf("emu: net role for dinput8: %s", role.empty() ? "none" : role.c_str());
            g_role = role;
        }
    }
}

}  // namespace emu
