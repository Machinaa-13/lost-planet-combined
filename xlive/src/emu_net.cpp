// xlive emulation, part 1: platform, addressing (XNADDR <-> peer id), VDP/UDP sockets over platform datagrams,
// XNet, QoS, overlapped/handles, notifications, user identity.
//
// Addressing: every peer has a 64-bit id (Steam: SteamID64; Local: same shape, 0x01100001_00A000xx).
//   fake IPv4 = 10.a.b.c from the low 24 bits of the id (deterministic, so every process agrees)
//   XNADDR    = ina/inaOnline = fake IP, port 3074, abEnet = 02 4C + id, abOnline = id (8 bytes) + "LPC1"
//   XUID      = 0x0009000000000000 | low 32 bits of the id (looks like an online XUID; stable per player)
// Wire format of one datagram: 'L' 1 dstPort(2) srcPort(2) + payload. The VDP payload (2-byte game-data length,
// game data, voice) is passed through untouched, so packet boundaries and the VDP header stay as LP2 wrote them.
#include "emu.h"
#include <map>
#include <set>
#include <deque>
#include <vector>
#include <mutex>

namespace emu {

static std::recursive_mutex g_mx;
#define LOCK std::lock_guard<std::recursive_mutex> lk_(g_mx)

// ---------------------------------------------------------------- platform
static IPlatform* g_plat;
static bool g_platTried;
static HANDLE g_rxThread;

IPlatform* P() {
    LOCK;
    if (g_platTried) return g_plat;
    g_platTried = true;
    IPlatform* p = g_cfg.backend == Backend::Local ? CreateLocalPlatform()
                 : g_cfg.backend == Backend::Steam ? CreateSteamPlatform() : nullptr;
    if (!p) {
        Logf("emu: backend %s not available in this build", g_cfg.backend == Backend::Steam ? "Steam" : "?");
        NetStatus("fail", "no_steam_build", "this xlive.dll was built without the Steamworks SDK");
        return nullptr;
    }
    if (!p->Init()) {
        Logf("emu: %s platform failed to start; network features report 'no network'", p->Name());
        char st[256] = {};   // GetEnvironmentVariableA writes nothing into a buffer that is too small
        GetEnvironmentVariableA("LPC_NET_STATUS", st, sizeof(st));   // the platform's Init names its own reason
        if (strncmp(st, "fail|", 5)) NetStatus("fail", "start", p->Name());
        delete p;
        return nullptr;
    }
    g_plat = p;
    NetStatus("ok", p->Name(), p->SelfName().c_str());
    XNADDR x;
    SelfXnAddr(&x);
    Logf("emu: %s platform up. self id %016llx name '%s' xnaddr %s xuid %016llx", p->Name(), p->SelfId(),
         p->SelfName().c_str(), XnStr(&x).c_str(), XuidOf(p->SelfId()));
    return g_plat;
}

// ---------------------------------------------------------------- addressing
static std::map<uint32_t, uint64_t> g_ipToPeer;  // fake IP (network order) -> id
static std::set<uint64_t> g_lost;                // peers that left (connect status LOST)

static uint32_t Low24(uint64_t id) {
    uint32_t a = (uint32_t)id & 0xFFFFFF;
    if ((a & 0xFF) == 0 || (a & 0xFF) == 0xFF) a ^= 0x01;  // never x.y.z.0 / .255
    return a;
}
IN_ADDR PeerIp(uint64_t id) {
    uint32_t a = Low24(id);
    IN_ADDR r;
    r.S_un.S_un_b.s_b1 = 10;
    r.S_un.S_un_b.s_b2 = (BYTE)(a >> 16);
    r.S_un.S_un_b.s_b3 = (BYTE)(a >> 8);
    r.S_un.S_un_b.s_b4 = (BYTE)a;
    return r;
}
static void Remember(uint64_t id) {
    LOCK;
    uint32_t ip = PeerIp(id).s_addr;
    auto it = g_ipToPeer.find(ip);
    if (it == g_ipToPeer.end()) {
        g_ipToPeer[ip] = id;
        Logf("emu: peer %016llx is %s", id, inet_ntoa(PeerIp(id)));
    } else if (it->second != id) {
        Logf("emu: WARNING fake IP clash: %016llx and %016llx both map to %s", it->second, id, inet_ntoa(PeerIp(id)));
    }
}
void RememberPeer(uint64_t id) { Remember(id); }
bool PeerFromIp(IN_ADDR ip, uint64_t* id) {
    LOCK;
    if (g_plat && ip.s_addr == PeerIp(g_plat->SelfId()).s_addr) { *id = g_plat->SelfId(); return true; }
    auto it = g_ipToPeer.find(ip.s_addr);
    if (it == g_ipToPeer.end()) return false;
    *id = it->second;
    return true;
}
void MakeXnAddr(uint64_t id, XNADDR* x) {
    memset(x, 0, sizeof(*x));
    x->ina = x->inaOnline = PeerIp(id);
    x->wPortOnline = htons(3074);
    x->abEnet[0] = 0x02;  // locally administered MAC
    x->abEnet[1] = 0x4C;
    memcpy(x->abEnet + 2, &id, 4);
    memcpy(x->abOnline, &id, 8);
    memcpy(x->abOnline + 8, "LPC1", 4);
}
void SelfXnAddr(XNADDR* x) {
    if (P()) MakeXnAddr(P()->SelfId(), x);
    else memset(x, 0, sizeof(*x));
}
bool PeerFromXnAddr(const XNADDR* x, uint64_t* id) {
    if (!x || memcmp(x->abOnline + 8, "LPC1", 4)) return false;
    memcpy(id, x->abOnline, 8);
    Remember(*id);
    return true;
}
XUID XuidOf(uint64_t id) { return 0x0009000000000000ULL | (id & 0xFFFFFFFFULL); }
uint64_t PeerFromXuid(XUID x) { return 0x0110000100000000ULL | (x & 0xFFFFFFFFULL); }

// ---------------------------------------------------------------- sockets
struct Pkt { uint64_t from; uint16_t fromPort; std::string data; };
struct Sock {
    SOCKET id;
    int type, proto;
    uint16_t port = 0;  // host order
    bool nonblock = false, broadcast = false, closed = false;
    uint64_t peer = 0;
    uint16_t peerPort = 0;
    std::deque<Pkt> q;
    HANDLE ev;
};
static std::map<SOCKET, Sock*> g_socks;
static std::map<uint16_t, Sock*> g_ports;
static SOCKET g_nextSock = 0x4C500000;
static uint16_t g_nextEphemeral = 49152;
static const size_t kMaxQueue = 512;

#pragma pack(push, 1)
struct WireHdr { uint8_t magic, ver; uint16_t dst, src; };
#pragma pack(pop)

bool IsOurSocket(SOCKET s) { LOCK; return g_socks.count(s) != 0; }
static Sock* Get(SOCKET s) { auto it = g_socks.find(s); return it == g_socks.end() ? nullptr : it->second; }
static int Fail(int err) { WSASetLastError(err); return SOCKET_ERROR; }

static void Deliver(uint64_t from, uint16_t dst, uint16_t src, const char* data, int len) {
    LOCK;
    auto it = g_ports.find(dst);
    if (it == g_ports.end()) return;  // nobody bound: dropped, like UDP
    Sock* s = it->second;
    if (s->q.size() >= kMaxQueue) s->q.pop_front();
    s->q.push_back(Pkt{from, src, std::string(data, len)});
    SetEvent(s->ev);
}

static const uint16_t kQosPortFwd = 0xFFFE;  // QoS probe control port (see the QoS section)
static void QosOnPacket(uint64_t from, const char* data, int len);
static void QosTick();
static DWORD WINAPI RxThread(void*) {
    std::vector<char> buf(65536);
    for (;;) {
        IPlatform* p = g_plat;
        if (!p) { Sleep(50); continue; }
        uint64_t from = 0;
        int n = p->Recv(&from, buf.data(), (int)buf.size(), 20);
        QosTick();
        if (n < (int)sizeof(WireHdr)) continue;
        auto h = (const WireHdr*)buf.data();
        if (h->magic != 'L' || h->ver != 1) continue;
        Remember(from);
        { LOCK; g_lost.erase(from); }
        if (h->dst == kQosPortFwd) QosOnPacket(from, buf.data() + sizeof(WireHdr), n - (int)sizeof(WireHdr));
        else Deliver(from, h->dst, h->src, buf.data() + sizeof(WireHdr), n - (int)sizeof(WireHdr));
    }
}

static void SendRaw(uint64_t to, uint16_t dport, uint16_t sport, const void* data, int len) {
    if (!P()) return;
    std::vector<char> pkt(sizeof(WireHdr) + len);
    WireHdr h = {'L', 1, dport, sport};
    memcpy(pkt.data(), &h, sizeof(h));
    memcpy(pkt.data() + sizeof(h), data, len);
    P()->Send(to, pkt.data(), (int)pkt.size());
}

void NetStart() {
    LOCK;
    if (!P() || g_rxThread) return;
    g_rxThread = CreateThread(nullptr, 0, RxThread, nullptr, 0, nullptr);
}

SOCKET SockCreate(int af, int type, int proto) {
    LOCK;
    NetStart();
    if (af != AF_INET || type != SOCK_DGRAM) return (SOCKET)Fail(WSAEAFNOSUPPORT);
    Sock* s = new Sock();
    s->id = g_nextSock++;
    s->type = type;
    s->proto = proto;
    s->ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_socks[s->id] = s;
    return s->id;
}

int SockClose(SOCKET id) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (s->port && g_ports[s->port] == s) g_ports.erase(s->port);
    g_socks.erase(id);
    s->closed = true;
    SetEvent(s->ev);
    // a thread blocked in recvfrom may still hold the pointer: keep the object (sockets are few and long-lived)
    return 0;
}
int SockShutdown(SOCKET id, int) { LOCK; return Get(id) ? 0 : Fail(WSAENOTSOCK); }

int SockIoctl(SOCKET id, long cmd, u_long* argp) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (cmd == FIONBIO) { s->nonblock = argp && *argp; return 0; }
    if (cmd == FIONREAD) { if (argp) *argp = s->q.empty() ? 0 : (u_long)s->q.front().data.size(); return 0; }
    return 0;
}

int SockSetOpt(SOCKET id, int level, int name, const char* val, int len) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (level == SOL_SOCKET && name == SO_BROADCAST && val && len >= 1) s->broadcast = *val != 0;
    return 0;  // buffer sizes, reuse-address etc.: accepted
}

static void FillAddr(sockaddr* a, int* len, uint64_t id, uint16_t port) {
    if (!a || !len || *len < (int)sizeof(sockaddr_in)) return;
    auto in = (sockaddr_in*)a;
    memset(in, 0, sizeof(*in));
    in->sin_family = AF_INET;
    in->sin_port = htons(port);
    in->sin_addr = PeerIp(id);
    *len = sizeof(sockaddr_in);
}

int SockGetName(SOCKET id, sockaddr* a, int* len) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (!a || !len || *len < (int)sizeof(sockaddr_in)) return Fail(WSAEFAULT);
    FillAddr(a, len, P() ? P()->SelfId() : 0, s->port);
    return 0;
}
int SockGetPeer(SOCKET id, sockaddr* a, int* len) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (!s->peerPort) return Fail(WSAENOTCONN);
    FillAddr(a, len, s->peer, s->peerPort);
    return 0;
}

int SockBind(SOCKET id, const sockaddr* a, int len) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (!a || len < (int)sizeof(sockaddr_in)) return Fail(WSAEFAULT);
    if (s->port) return Fail(WSAEINVAL);
    uint16_t port = ntohs(((const sockaddr_in*)a)->sin_port);
    if (!port) {
        while (g_ports.count(g_nextEphemeral)) g_nextEphemeral = g_nextEphemeral >= 65000 ? 49152 : g_nextEphemeral + 1;
        port = g_nextEphemeral++;
    }
    if (g_ports.count(port)) return Fail(WSAEADDRINUSE);
    s->port = port;
    g_ports[port] = s;
    return 0;
}

static bool IsBroadcast(IN_ADDR ip) {
    return ip.s_addr == INADDR_BROADCAST || ip.S_un.S_un_b.s_b4 == 255;
}

int SockConnect(SOCKET id, const sockaddr* a, int len) {
    LOCK;
    Sock* s = Get(id);
    if (!s) return Fail(WSAENOTSOCK);
    if (!a || len < (int)sizeof(sockaddr_in)) return Fail(WSAEFAULT);
    auto in = (const sockaddr_in*)a;
    uint64_t peer;
    if (!PeerFromIp(in->sin_addr, &peer)) return Fail(WSAEHOSTUNREACH);
    s->peer = peer;
    s->peerPort = ntohs(in->sin_port);
    return 0;
}

int SockSendTo(SOCKET id, const char* buf, int len, int, const sockaddr* to, int tolen) {
    uint16_t src, dport;
    std::vector<uint64_t> dests;
    bool self = false;
    {
        LOCK;
        Sock* s = Get(id);
        if (!s) return Fail(WSAENOTSOCK);
        if (!P()) return Fail(WSAENETDOWN);
        if (!to || tolen < (int)sizeof(sockaddr_in)) return Fail(WSAEFAULT);
        if (len < 0 || len > 65000) return Fail(WSAEMSGSIZE);
        if (!s->port) {  // implicit bind, as Winsock does
            sockaddr_in any = {};
            any.sin_family = AF_INET;
            SockBind(id, (sockaddr*)&any, sizeof(any));
        }
        src = s->port;
        auto in = (const sockaddr_in*)to;
        dport = ntohs(in->sin_port);
        if (IsBroadcast(in->sin_addr)) {
            uint64_t ids[64];
            int n = P()->BroadcastPeers(ids, 64);
            dests.assign(ids, ids + n);
        } else {
            uint64_t peer;
            if (!PeerFromIp(in->sin_addr, &peer)) {
                static int warned;
                if (warned++ < 20) Logf("emu: sendto unknown address %s (dropped)", AddrStr(to, tolen).c_str());
                return len;  // UDP: silently lost
            }
            if (peer == P()->SelfId()) self = true;
            else dests.push_back(peer);
        }
    }
    if (self) Deliver(P()->SelfId(), dport, src, buf, len);
    std::vector<char> pkt(sizeof(WireHdr) + len);
    WireHdr h = {'L', 1, dport, src};
    memcpy(pkt.data(), &h, sizeof(h));
    memcpy(pkt.data() + sizeof(h), buf, len);
    for (uint64_t d : dests) P()->Send(d, pkt.data(), (int)pkt.size());
    return len;
}

int SockSend(SOCKET id, const char* buf, int len, int flags) {
    sockaddr_in to = {};
    {
        LOCK;
        Sock* s = Get(id);
        if (!s) return Fail(WSAENOTSOCK);
        if (!s->peerPort) return Fail(WSAENOTCONN);
        to.sin_family = AF_INET;
        to.sin_port = htons(s->peerPort);
        to.sin_addr = PeerIp(s->peer);
    }
    return SockSendTo(id, buf, len, flags, (sockaddr*)&to, sizeof(to));
}

int SockRecvFrom(SOCKET id, char* buf, int len, int, sockaddr* from, int* fromlen) {
    for (;;) {
        HANDLE ev;
        {
            LOCK;
            Sock* s = Get(id);
            if (!s) return Fail(WSAENOTSOCK);
            if (!s->q.empty()) {
                Pkt p = std::move(s->q.front());
                s->q.pop_front();
                if (from && fromlen) FillAddr(from, fromlen, p.from, p.fromPort);
                int n = (int)p.data.size();
                memcpy(buf, p.data.data(), n < len ? n : len);
                if (n > len) return Fail(WSAEMSGSIZE);  // datagram truncated, rest discarded (Winsock semantics)
                return n;
            }
            if (s->nonblock) return Fail(WSAEWOULDBLOCK);
            ev = s->ev;
        }
        WaitForSingleObject(ev, 100);
    }
}
int SockRecv(SOCKET id, char* buf, int len, int flags) { return SockRecvFrom(id, buf, len, flags, nullptr, nullptr); }

// ---------------------------------------------------------------- XNet
static std::set<std::string> g_keys;
static WORD g_sysLinkPort = 0x020C;  // htons(3074) until LP2 sets it

DWORD GetTitleXnAddr(XNADDR* x) {
    if (!x) return XNET_GET_XNADDR_NONE;
    if (!P()) { memset(x, 0, sizeof(*x)); return XNET_GET_XNADDR_NONE; }
    SelfXnAddr(x);
    return XNET_GET_XNADDR_ETHERNET | XNET_GET_XNADDR_DHCP | XNET_GET_XNADDR_GATEWAY | XNET_GET_XNADDR_DNS |
           (g_cfg.signInLive ? XNET_GET_XNADDR_ONLINE : 0);
}
int RegisterKey(const XNKID* kid, const XNKEY*) {
    if (!kid) return WSAEFAULT;
    LOCK;
    g_keys.insert(std::string((const char*)kid->ab, 8));
    return 0;
}
int UnregisterKey(const XNKID* kid) {
    if (!kid) return WSAEFAULT;
    LOCK;
    g_keys.erase(std::string((const char*)kid->ab, 8));
    return 0;
}
int XnAddrToInAddr(const XNADDR* x, const XNKID*, IN_ADDR* ina) {
    uint64_t id;
    if (!ina) return WSAEFAULT;
    if (!PeerFromXnAddr(x, &id)) { ina->s_addr = 0; return WSAEINVAL; }
    *ina = PeerIp(id);
    return 0;
}
int UnregisterInAddr(IN_ADDR) { return 0; }
int XnAddrToMachineId(const XNADDR* x, ULONGLONG* mid) {
    uint64_t id;
    if (!mid) return WSAEFAULT;
    if (!PeerFromXnAddr(x, &id)) return WSAEINVAL;
    *mid = id;
    return 0;
}
int Connect(IN_ADDR ina) {
    uint64_t id;
    return PeerFromIp(ina, &id) ? 0 : WSAEINVAL;
}
DWORD GetConnectStatus(IN_ADDR ina) {
    uint64_t id;
    if (!PeerFromIp(ina, &id)) return XNET_CONNECT_STATUS_IDLE;
    if (P() && id == P()->SelfId()) return XNET_CONNECT_STATUS_CONNECTED;
    LOCK;
    if (g_lost.count(id) || (P() && !P()->PeerAlive(id))) return XNET_CONNECT_STATUS_LOST;
    return XNET_CONNECT_STATUS_CONNECTED;
}
void MarkLost(uint64_t id) { LOCK; g_lost.insert(id); }
int GetSystemLinkPort(WORD* p) { if (!p) return WSAEFAULT; *p = g_sysLinkPort; return 0; }
int SetSystemLinkPort(WORD p) { g_sysLinkPort = p; return 0; }

// ---------------------------------------------------------------- QoS
// Like real XLive, QoS is an asynchronous probe: XNetQosLookup sends a probe datagram to each target peer on our
// control port; the target answers with the data it set through XNetQosListen for that session id (LP2's 53-byte
// "session binary"). The entry fills in (COMPLETE | TARGET_CONTACTED | DATA_RECEIVED, measured RTT) and
// cxnqosPending counts down. LP2's moveInquireSession (0x409B50) hands each entry's data to the game as event 9, and
// the game only offers sessions it got data for. Probes nobody answers time out after 2 s (COMPLETE, not CONTACTED).
static const uint16_t kQosPort = 0xFFFE;
static const DWORD kQosTimeout = 2000, kQosMaxData = 256;  // 256 = default cfgQosDataLimitDiv4 (64) * 4
struct QosListenState { bool enabled = false; std::string data; };
static std::map<std::string, QosListenState> g_qosListen;  // kid -> what we answer probes with
struct QosPending { XNQOS* q; UINT index; DWORD sent; HANDLE ev; };
static std::map<uint32_t, QosPending> g_qosPending;          // request id -> entry waiting for an answer
static uint32_t g_qosNextId = 1;
static std::set<XNQOS*> g_qos;
void PublishQos(const XNKID* kid, const std::string& blob);  // emu_session.cpp: also into our lobby data

#pragma pack(push, 1)
struct QosMsg { uint8_t type; uint32_t id; uint8_t kid[8]; uint16_t len; };  // type 1 probe, 2 answer (+ data)
#pragma pack(pop)

int QosListen(const XNKID* kid, const BYTE* pb, UINT cb, DWORD, DWORD flags) {
    if (!kid) return WSAEFAULT;
    std::string k((const char*)kid->ab, 8);
    std::string publish;
    bool doPublish = false;
    {
        LOCK;
        if (flags & XNET_QOS_LISTEN_RELEASE) { g_qosListen.erase(k); return 0; }
        QosListenState& st = g_qosListen[k];
        if (flags & XNET_QOS_LISTEN_ENABLE) st.enabled = true;
        if (flags & XNET_QOS_LISTEN_DISABLE) st.enabled = false;
        if (flags & XNET_QOS_LISTEN_SET_DATA) {
            st.data.assign((const char*)pb, pb ? (cb < kQosMaxData ? cb : kQosMaxData) : 0);
            publish = st.data;
            doPublish = true;
        }
    }
    // CoopSync 2026-12-23: outside our lock. PublishQos takes the session lock and WriteLobby (session lock held) asks
    // LocalQosBlob (our lock): LP2's network thread here and the game thread there deadlocked at a System Link create
    // (game\LP2d hang 20261223-203415: game thread in WriteLobby -> LocalQosBlob, net thread in QosListen -> PublishQos)
    if (doPublish) PublishQos(kid, publish);
    return 0;
}
std::string LocalQosBlob(const XNKID* kid) {
    LOCK;
    auto it = g_qosListen.find(std::string((const char*)kid->ab, 8));
    return it == g_qosListen.end() ? std::string() : it->second.data;
}

// one block: XNQOS + n entries + a kQosMaxData data area per entry
static XNQOS* AllocQos(UINT n) {
    size_t head = sizeof(XNQOS) + (n ? n - 1 : 0) * sizeof(XNQOSINFO);
    BYTE* mem = (BYTE*)calloc(1, head + (size_t)n * kQosMaxData);
    XNQOS* q = (XNQOS*)mem;
    q->cxnqos = n;
    LOCK;
    g_qos.insert(q);
    return q;
}
static BYTE* QosDataArea(XNQOS* q, UINT i) {
    return (BYTE*)q + sizeof(XNQOS) + (q->cxnqos ? q->cxnqos - 1 : 0) * sizeof(XNQOSINFO) + (size_t)i * kQosMaxData;
}
static void QosFill(XNQOS* q, UINT i, bool contacted, const std::string& data, DWORD rtt) {  // with LOCK held
    XNQOSINFO& qi = q->axnqosinfo[i];
    if (!data.empty()) {
        memcpy(QosDataArea(q, i), data.data(), data.size());
        qi.pbData = QosDataArea(q, i);
        qi.cbData = (WORD)data.size();
    }
    qi.cProbesXmit = 1;
    qi.cProbesRecv = contacted ? 1 : 0;
    qi.wRttMinInMsecs = qi.wRttMedInMsecs = (WORD)(rtt ? rtt : 1);
    qi.dwUpBitsPerSec = qi.dwDnBitsPerSec = contacted ? 10000000 : 0;
    MemoryBarrier();  // data before flags: LP2 reads the entry from its own thread
    qi.bFlags = XNET_XNQOSINFO_COMPLETE | (contacted ? XNET_XNQOSINFO_TARGET_CONTACTED : 0) |
                (data.empty() ? 0 : XNET_XNQOSINFO_DATA_RECEIVED);
}
static void QosDone(const QosPending& pd) {  // with LOCK held
    MemoryBarrier();
    if (pd.q->cxnqosPending) pd.q->cxnqosPending--;
    if (!pd.q->cxnqosPending && pd.ev) SetEvent(pd.ev);
}

int QosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY*[], UINT cina, const IN_ADDR[],
              const DWORD[], UINT, DWORD, DWORD, HANDLE hEvent, XNQOS** pp) {
    if (!pp) return WSAEFAULT;
    UINT n = cxna + cina;
    XNQOS* q = AllocQos(n);
    std::vector<std::pair<uint64_t, std::string>> probes;  // (peer, probe packet)
    {
        LOCK;
        for (UINT i = 0; i < n; i++) {
            uint64_t id;
            const XNKID* kid = (i < cxna && apxnkid) ? apxnkid[i] : nullptr;
            if (i >= cxna || !apxna || !PeerFromXnAddr(apxna[i], &id) || !P()) {
                QosFill(q, i, i >= cxna, std::string(), 20);  // service targets (cina) are answered locally
                continue;
            }
            if (id == P()->SelfId()) { QosFill(q, i, true, kid ? LocalQosBlob(kid) : std::string(), 1); continue; }
            QosMsg m = {1, g_qosNextId++, {}, 0};
            if (kid) memcpy(m.kid, kid->ab, 8);
            g_qosPending[m.id] = QosPending{q, i, GetTickCount(), hEvent};
            q->cxnqosPending++;
            probes.push_back({id, std::string((const char*)&m, sizeof(m))});
        }
        if (!q->cxnqosPending && hEvent) SetEvent(hEvent);
    }
    *pp = q;
    for (auto& pr : probes) SendRaw(pr.first, kQosPort, kQosPort, pr.second.data(), (int)pr.second.size());
    return 0;
}

static void QosOnPacket(uint64_t from, const char* data, int len) {  // rx thread
    if (len < (int)sizeof(QosMsg)) return;
    QosMsg m;
    memcpy(&m, data, sizeof(m));
    if (m.type == 1) {  // probe: answer with our listen data for that session id, if we listen for it
        std::string reply;
        {
            LOCK;
            auto it = g_qosListen.find(std::string((const char*)m.kid, 8));
            if (it == g_qosListen.end() || !it->second.enabled) return;  // not listening: the prober times out
            QosMsg r = {2, m.id, {}, (uint16_t)it->second.data.size()};
            memcpy(r.kid, m.kid, 8);
            reply.assign((const char*)&r, sizeof(r));
            reply += it->second.data;
        }
        SendRaw(from, kQosPort, kQosPort, reply.data(), (int)reply.size());
    } else if (m.type == 2) {
        LOCK;
        auto it = g_qosPending.find(m.id);
        if (it == g_qosPending.end()) return;
        QosPending pd = it->second;
        g_qosPending.erase(it);
        int dl = len - (int)sizeof(QosMsg);
        if (dl > m.len) dl = m.len;
        if (dl > (int)kQosMaxData) dl = (int)kQosMaxData;
        QosFill(pd.q, pd.index, true, std::string(data + sizeof(QosMsg), dl > 0 ? dl : 0), GetTickCount() - pd.sent);
        QosDone(pd);
    }
}

static void QosTick() {  // rx thread, every <= 20 ms: probes nobody answered
    LOCK;
    DWORD now = GetTickCount();
    for (auto it = g_qosPending.begin(); it != g_qosPending.end();) {
        if (now - it->second.sent < kQosTimeout) { ++it; continue; }
        QosFill(it->second.q, it->second.index, false, std::string(), kQosTimeout);
        QosDone(it->second);
        it = g_qosPending.erase(it);
    }
}

int QosServiceLookup(DWORD, HANDLE hEvent, XNQOS** pp) {
    if (!pp) return WSAEFAULT;
    XNQOS* q = AllocQos(1);
    { LOCK; QosFill(q, 0, true, std::string(), 20); }
    *pp = q;
    if (hEvent) SetEvent(hEvent);
    return 0;
}

bool QosRelease(XNQOS* q) {
    LOCK;
    if (!g_qos.erase(q)) return false;
    for (auto it = g_qosPending.begin(); it != g_qosPending.end();)
        it = it->second.q == q ? g_qosPending.erase(it) : std::next(it);
    free(q);
    return true;
}

// ---------------------------------------------------------------- overlapped / handles
static std::set<XOVERLAPPED*> g_ovs;
static std::deque<XOVERLAPPED*> g_routines;  // completion routines run on the game thread in Frame()

void Pend(XOVERLAPPED* ov) {
    if (!ov) return;
    LOCK;
    ov->InternalLow = ERROR_IO_PENDING;
    ov->InternalHigh = 0;
    ov->dwExtendedError = 0;
    if (ov->hEvent) ResetEvent(ov->hEvent);
    g_ovs.insert(ov);
}
void Complete(XOVERLAPPED* ov, DWORD status, DWORD result, DWORD ext) {
    if (!ov) return;
    LOCK;
    g_ovs.insert(ov);
    ov->InternalHigh = result;
    ov->dwExtendedError = ext ? ext : (status ? HRESULT_FROM_WIN32(status) : 0);
    ov->InternalLow = status;
    if (ov->hEvent) SetEvent(ov->hEvent);
    if (ov->pCompletionRoutine) g_routines.push_back(ov);
}
bool IsOurOverlapped(XOVERLAPPED* ov) { LOCK; return ov && g_ovs.count(ov); }
void ForgetOverlapped(XOVERLAPPED* ov) { LOCK; g_ovs.erase(ov); }
DWORD GetOverlappedResult(XOVERLAPPED* ov, DWORD* res, BOOL wait) {
    if (ov->InternalLow == ERROR_IO_PENDING) {
        if (!wait) return ERROR_IO_INCOMPLETE;
        for (int i = 0; i < 1000 && ov->InternalLow == ERROR_IO_PENDING; i++) {  // up to ~10 s
            Frame();
            Sleep(10);
        }
        if (ov->InternalLow == ERROR_IO_PENDING) return ERROR_IO_INCOMPLETE;
    }
    if (res) *res = (DWORD)ov->InternalHigh;
    return (DWORD)ov->InternalLow;
}
DWORD GetOverlappedExtendedError(XOVERLAPPED* ov) {
    return ov->InternalLow == ERROR_IO_PENDING ? (DWORD)HRESULT_FROM_WIN32(ERROR_IO_INCOMPLETE) : ov->dwExtendedError;
}
void CancelPendingFor(XOVERLAPPED* ov);  // emu_session.cpp
DWORD CancelOverlapped(XOVERLAPPED* ov) {
    CancelPendingFor(ov);
    if (ov->InternalLow == ERROR_IO_PENDING) Complete(ov, ERROR_CANCELLED, 0);
    return 0;
}

// ---------------------------------------------------------------- notifications
struct Listener { ULONGLONG areas; std::deque<std::pair<DWORD, ULONG_PTR>> q; };
static std::map<HANDLE, Listener> g_listeners;
static bool g_liveAnnounced;

void Notify(DWORD id, ULONG_PTR param) {
    LOCK;
    for (auto& l : g_listeners)
        if (l.second.areas & (1ULL << XNID_AREA(id))) l.second.q.push_back({id, param});
    Logf("emu: notify 0x%08lx param 0x%lx", id, (unsigned long)param);
}
void OnListenerCreated(HANDLE h, ULONGLONG areas) {
    LOCK;
    g_listeners[h].areas = areas;
    if (g_cfg.signInLive && (areas & XNOTIFY_LIVE) && P()) {
        // tell LP2 the "Live" connection is up: XONLINE_S_LOGON_CONNECTION_ESTABLISHED, link up
        g_listeners[h].q.push_back({XN_LIVE_CONNECTIONCHANGED, 0x001510F0});
        g_listeners[h].q.push_back({XN_LIVE_LINK_STATE_CHANGED, TRUE});
        g_liveAnnounced = true;
    }
}
bool NotifyGetNext(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) {
    LOCK;
    auto it = g_listeners.find(h);
    if (it == g_listeners.end()) return false;
    auto& q = it->second.q;
    for (auto e = q.begin(); e != q.end(); ++e) {
        if (filter && e->first != filter) continue;
        if (id) *id = e->first;
        if (param) *param = e->second;
        q.erase(e);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- user
static std::map<DWORD, DWORD> g_contexts;                  // user 0 contexts (session properties)
static std::map<DWORD, DWORD> g_ctxUser[XUSER_MAX_COUNT];  // every user's contexts, for XUserGetContext
static std::map<DWORD, std::pair<DWORD, std::string>> g_props;  // id -> (type, raw bytes)
const std::map<DWORD, DWORD>& Contexts() { return g_contexts; }
const std::map<DWORD, std::pair<DWORD, std::string>>& Props() { return g_props; }

DWORD SigninState(DWORD user, DWORD dummyState) {
    if (user == 0 && P()) return g_cfg.signInLive ? eXUserSigninState_SignedInToLive : eXUserSigninState_SignedInLocally;
    return dummyState;
}
bool NetCaller(uintptr_t r) { return r >= 0x00401000 && r < 0x00460000; }
void FixSigninInfo(DWORD user, DWORD flags, XUSER_SIGNIN_INFO* si, bool netCaller) {
    if (user != 0 || !si || !P()) return;
    si->UserSigninState = g_cfg.signInLive ? eXUserSigninState_SignedInToLive : eXUserSigninState_SignedInLocally;
    if (g_cfg.signInLive) si->dwInfoFlags |= XUSER_INFO_FLAG_LIVE_ENABLED;
    if (!netCaller) return;  // game side: the dummy's XUID + name (the save folder is named after the gamer name)
    // network layer: XUIDs unique per player. Online = 0x0009..., offline = 0xE000... (both from the peer id)
    si->xuid = (flags & XUSER_GET_SIGNIN_INFO_OFFLINE_XUID_ONLY) ? (0xE000000000000000ULL | (P()->SelfId() & 0xFFFFFFFFULL))
                                                                  : XuidOf(P()->SelfId());
    strncpy_s(si->szUserName, P()->SelfName().c_str(), _TRUNCATE);
}
DWORD GetName(DWORD user, char* name, DWORD cch) {
    if (user != 0 || !P()) return Dummy(5263, user, name, cch);
    if (!name || !cch) return ERROR_INVALID_PARAMETER;
    strncpy_s(name, cch, P()->SelfName().c_str(), _TRUNCATE);
    return 0;
}
DWORD CheckPrivilege(DWORD, DWORD, BOOL* result) {
    if (result) *result = TRUE;
    return 0;
}
DWORD AreUsersFriends(DWORD, const XUID* xuids, DWORD n, BOOL* result, XOVERLAPPED* ov) {
    BOOL all = TRUE;
    for (DWORD i = 0; i < n; i++)
        if (!P() || !P()->IsFriend(PeerFromXuid(xuids[i]))) all = FALSE;
    if (result) *result = all;
    if (ov) { Complete(ov, 0, 0); return ERROR_IO_PENDING; }
    return 0;
}
void OnSetContext(DWORD user, DWORD id, DWORD value) {
    LOCK;
    if (user < XUSER_MAX_COUNT) g_ctxUser[user][id] = value;
    if (user == 0) g_contexts[id] = value;
}
// The dummy answers XUserGetContext with ERROR_INVALID_PARAMETER, so LP2 can't read back X_CONTEXT_GAME_MODE/TYPE
// and its System Link match check fails (it then hosts its own session). Ours returns what LP2 set.
DWORD GetContext(DWORD user, XUSER_CONTEXT* ctx, XOVERLAPPED* ov) {
    if (user >= XUSER_MAX_COUNT || !ctx) return ERROR_INVALID_PARAMETER;
    {
        LOCK;
        auto& m = g_ctxUser[user];
        auto it = m.find(ctx->dwContextId);
        ctx->dwValue = it != m.end() ? it->second : ctx->dwContextId == X_CONTEXT_GAME_TYPE ? X_CONTEXT_GAME_TYPE_STANDARD : 0;
    }
    if (ov) { Complete(ov, 0, 0); return ERROR_IO_PENDING; }
    return 0;
}
void OnSetProperty(DWORD user, DWORD id, DWORD cb, const void* pv) {
    if (user != 0 || !pv) return;
    LOCK;
    g_props[id] = {id >> 28, std::string((const char*)pv, cb)};  // type is the top nibble of the property id
}
DWORD MuteListQuery(DWORD, XUID, BOOL* on) {
    if (on) *on = FALSE;
    return 0;
}

// ---------------------------------------------------------------- frame
void Frame() {
    if (!P()) return;
    P()->Frame();
    PlatformEvent e;
    while (P()->PollEvent(&e)) OnPlatformEvent(e);
    SessionsFrame();
    for (;;) {
        XOVERLAPPED* ov;
        {
            LOCK;
            if (g_routines.empty()) break;
            ov = g_routines.front();
            g_routines.pop_front();
        }
        ov->pCompletionRoutine((DWORD)ov->InternalLow, (DWORD)ov->InternalHigh, ov);
    }
}

}  // namespace emu

int EmuEarlyInit() {
    int slot = LocalClaimSlot(g_cfg.localSlotHint);
    return slot < 0 ? 0 : slot;
}
