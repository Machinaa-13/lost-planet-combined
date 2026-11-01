// Two-process test of Backend=Local without the game. Run "loopback_test host" and "loopback_test client" from a
// folder that has our xlive.dll, xlive_dummy.dll and an LPCNet.ini with Backend=Local. Calls go through our DLL's
// exports by ordinal, the way LP2 calls them. Exit code 0 = every step passed.
//   host:   XSession (System Link) + VDP socket on 3074; answers a broadcast search; echoes data;
//           hosts a Live session (lobby), then sends an invite to the other instance
//   client: broadcast search on 3074 -> answer with the host's XNADDR -> XNetXnAddrToInAddr -> unicast ping/pong;
//           XSessionSearchEx finds the Live session; XSessionCreate (join); waits for XN_LIVE_INVITE_ACCEPTED and
//           checks XInviteGetAcceptedInfo
#include "../src/xlive_types.h"
#include <cstdio>
#include <cstring>
#include <vector>

static HMODULE g_x;
template <typename F> F Ord(int o) { return (F)GetProcAddress(g_x, MAKEINTRESOURCEA(o)); }
#define FN(o, ret, ...) Ord<ret(WINAPI*)(__VA_ARGS__)>(o)
static int g_fail;
#define CHECK(c, ...) do { if (c) { printf("  ok   "); printf(__VA_ARGS__); printf("\n"); } else { printf("  FAIL "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static void Pump() { FN(5002, DWORD)(); }

int main(int argc, char** argv) {
    bool host = argc > 1 && !strcmp(argv[1], "host");
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    strcpy(strrchr(path, '\\') + 1, "xlive.dll");
    g_x = LoadLibraryA(path);
    if (!g_x) { printf("cannot load %s\n", path); return 2; }
    printf("[%s] pid %lu\n", host ? "host" : "client", GetCurrentProcessId());

    FN(51, int, const void*)(nullptr);
    WSADATA wd;
    FN(1, int, WORD, WSADATA*)(0x202, &wd);
    FN(84, int, WORD)(htons(3074));
    XNADDR me;
    DWORD xf = FN(73, DWORD, XNADDR*)(&me);
    CHECK(xf != XNET_GET_XNADDR_NONE && xf != 0, "XNetGetTitleXnAddr flags 0x%lx ip %s", xf, inet_ntoa(me.ina));
    XUSER_SIGNIN_INFO si = {};
    FN(5267, DWORD, DWORD, DWORD, XUSER_SIGNIN_INFO*)(0, 0, &si);
    CHECK(si.UserSigninState == 2, "signed in online (non-network caller keeps xuid %016llx name '%s')", si.xuid, si.szUserName);
    HANDLE ln = FN(5270, HANDLE, ULONGLONG)(XNOTIFY_SYSTEM | XNOTIFY_LIVE);
    {   // online extras: clean answers instead of the dummy's fatal "Unkown Function" boxes
        WCHAR path[128];
        DWORD cch = 128;
        DWORD r1 = FN(5344, DWORD, DWORD, DWORD, const void*, DWORD, LPCWSTR, WCHAR*, DWORD*)(0, 2, nullptr, 0, L"news.bin", path, &cch);
        BYTE buf2[64], res2[20];
        XOVERLAPPED ov2 = {};
        DWORD r2 = FN(5345, DWORD, DWORD, LPCWSTR, DWORD, BYTE*, DWORD, void*, XOVERLAPPED*)(0, path, 64, buf2, 20, res2, &ov2);
        DWORD got = 0, r3 = FN(1083, DWORD, XOVERLAPPED*, DWORD*, BOOL)(&ov2, &got, TRUE);
        DWORD r4 = FN(5308, DWORD, DWORD, LPCWSTR, XOVERLAPPED*)(0, path, nullptr);
        DWORD pct = 0;
        DWORD r5 = FN(5307, DWORD, XOVERLAPPED*, DWORD*, ULONGLONG*, ULONGLONG*)(&ov2, &pct, nullptr, nullptr);
        CHECK(r1 == 0 && r2 == ERROR_IO_PENDING && r3 == ERROR_FUNCTION_FAILED && r4 == 0 && r5 == 0,
              "storage: path '%ls', download -> not found (%lu), delete ok, progress ok", path, r3);
    }
    if (argc > 1 && !strcmp(argv[1], "steam")) {  // one-process Steam smoke test
        XSESSION_INFO live = {};
        HANDLE hl = 0;
        ULONGLONG nonce;
        DWORD r = FN(5300, DWORD, DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, XOVERLAPPED*, HANDLE*)(
            XSESSION_CREATE_HOST | XSESSION_CREATE_USES_PRESENCE | XSESSION_CREATE_USES_PEER_NETWORK, 0, 4, 0, &nonce, &live, nullptr, &hl);
        for (int i = 0; i < 500; i++) { Pump(); Sleep(10); }  // lobby create round trip
        CHECK(r == 0, "Steam: session created; see xlive.log for 'has lobby'");
        FN(5330, DWORD, HANDLE, XOVERLAPPED*)(hl, nullptr);
        for (int i = 0; i < 100; i++) { Pump(); Sleep(10); }
        printf("[steam] %s (%d failures)\n", g_fail ? "FAILED" : "PASSED", g_fail);
        return g_fail ? 1 : 0;
    }

    SOCKET s = FN(3, SOCKET, int, int, int)(AF_INET, SOCK_DGRAM, IPPROTO_VDP);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(3074);
    CHECK(FN(11, int, SOCKET, const sockaddr*, int)(s, (sockaddr*)&a, sizeof(a)) == 0, "bind VDP 3074");
    u_long nb = 1;
    FN(6, int, SOCKET, long, u_long*)(s, FIONBIO, &nb);
    BOOL on = 1;
    FN(7, int, SOCKET, int, int, const char*, int)(s, SOL_SOCKET, SO_BROADCAST, (char*)&on, 4);
    auto sendto_ = FN(24, int, SOCKET, const char*, int, int, const sockaddr*, int);
    auto recvfrom_ = FN(20, int, SOCKET, char*, int, int, sockaddr*, int*);
    auto recvWait = [&](char* buf, int cap, sockaddr_in* from, int ms) {
        for (int t = 0; t < ms; t += 10) {
            int fl = sizeof(*from);
            int n = recvfrom_(s, buf, cap, 0, (sockaddr*)from, &fl);
            if (n > 0) return n;
            Pump();
            Sleep(10);
        }
        return -1;
    };
    char buf[1500];
    sockaddr_in from;

    if (host) {
        ULONGLONG nonce;
        XSESSION_INFO sl = {};
        HANDLE hs = 0;
        DWORD r = FN(5300, DWORD, DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, XOVERLAPPED*, HANDLE*)(
            XSESSION_CREATE_HOST | XSESSION_CREATE_USES_PEER_NETWORK, 0, 4, 0, &nonce, &sl, nullptr, &hs);
        CHECK(r == 0 && (sl.sessionID.ab[0] & 0xE0) == 0, "System Link session created (kid %02x...)", sl.sessionID.ab[0]);
        // answer one search
        int n = recvWait(buf, sizeof(buf), &from, 20000);
        CHECK(n > 0 && !memcmp(buf, "SEARCH", 6), "got broadcast search from %s:%u", inet_ntoa(from.sin_addr), ntohs(from.sin_port));
        memcpy(buf, "ANSWER", 6);
        memcpy(buf + 6, &sl, sizeof(sl));
        sendto_(s, buf, 6 + sizeof(sl), 0, (sockaddr*)&from, sizeof(from));
        // VDP-style echo: [u16 gamedata len][gamedata][voice]
        n = recvWait(buf, sizeof(buf), &from, 10000);
        CHECK(n == 2 + 5 + 3 && *(WORD*)buf == 5 && !memcmp(buf + 2, "HELLO", 5), "VDP packet from client intact (%d bytes)", n);
        *(WORD*)buf = 7;
        memcpy(buf + 2, "WELCOME", 7);
        sendto_(s, buf, 9, 0, (sockaddr*)&from, sizeof(from));
        // Live session with a lobby
        FN(5277, DWORD, DWORD, DWORD, DWORD)(0, 0x8001, 3);  // a context, used as search filter
        XSESSION_INFO live = {};
        HANDLE hl = 0;
        XOVERLAPPED ov = {};
        r = FN(5300, DWORD, DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, XOVERLAPPED*, HANDLE*)(
            XSESSION_CREATE_HOST | XSESSION_CREATE_USES_PRESENCE | XSESSION_CREATE_USES_STATS |
                XSESSION_CREATE_USES_MATCHMAKING | XSESSION_CREATE_USES_PEER_NETWORK,
            0, 4, 0, &nonce, &live, &ov, &hl);
        DWORD res = 0;
        CHECK((r == 0 || r == ERROR_IO_PENDING) && FN(1083, DWORD, XOVERLAPPED*, DWORD*, BOOL)(&ov, &res, TRUE) == 0 &&
                  (live.sessionID.ab[0] & 0xE0) == 0x80, "Live session created (async)");
        DWORD me0 = 0;
        FN(5327, DWORD, HANDLE, DWORD, const DWORD*, const BOOL*, XOVERLAPPED*)(hl, 1, &me0, nullptr, nullptr);
        BYTE qos[] = {1, 2, 3, 4, 5};
        FN(69, int, const XNKID*, const BYTE*, UINT, DWORD, DWORD)(&live.sessionID, qos, 5, 0, XNET_QOS_LISTEN_ENABLE | XNET_QOS_LISTEN_SET_DATA);
        for (int i = 0; i < 30; i++) { Pump(); Sleep(10); }  // lobby created
        // tell the client the Live session is up, then wait for its "JOINED" and send the invite
        memcpy(buf, "LIVEUP", 6);
        sendto_(s, buf, 6, 0, (sockaddr*)&from, sizeof(from));
        n = recvWait(buf, sizeof(buf), &from, 20000);
        CHECK(n == 6 && !memcmp(buf, "JOINED", 6), "client joined the Live session");
        FN(5208, DWORD, DWORD, const XUID*, UINT, LPCWSTR)(0, nullptr, 0, L"");
        n = recvWait(buf, sizeof(buf), &from, 20000);
        CHECK(n == 6 && !memcmp(buf, "INVOK!", 6), "client accepted the invite");
        FN(5330, DWORD, HANDLE, XOVERLAPPED*)(hl, nullptr);
        FN(5330, DWORD, HANDLE, XOVERLAPPED*)(hs, nullptr);
    } else {
        sockaddr_in bc = {};
        bc.sin_family = AF_INET;
        bc.sin_port = htons(3074);
        bc.sin_addr.s_addr = INADDR_BROADCAST;
        int n = -1;
        for (int i = 0; i < 40 && n < 0; i++) {  // host may not be up yet: search twice a second
            sendto_(s, "SEARCH", 6, 0, (sockaddr*)&bc, sizeof(bc));
            n = recvWait(buf, sizeof(buf), &from, 500);
        }
        XSESSION_INFO sl;
        memcpy(&sl, buf + 6, sizeof(sl));
        CHECK(n == 6 + (int)sizeof(sl) && !memcmp(buf, "ANSWER", 6), "System Link answer from %s", inet_ntoa(from.sin_addr));
        IN_ADDR ina = {};
        XNKID kid = sl.sessionID;
        FN(55, int, const XNKID*, const XNKEY*)(&kid, &sl.keyExchangeKey);
        int r = FN(57, int, const XNADDR*, const XNKID*, IN_ADDR*)(&sl.hostAddress, &kid, &ina);
        CHECK(r == 0 && ina.s_addr == from.sin_addr.s_addr, "XNetXnAddrToInAddr(host) = %s = sender", inet_ntoa(ina));
        CHECK(FN(66, DWORD, IN_ADDR)(ina) == XNET_CONNECT_STATUS_CONNECTED, "connect status CONNECTED");
        sockaddr_in to = {};
        to.sin_family = AF_INET;
        to.sin_port = htons(3074);
        to.sin_addr = ina;
        *(WORD*)buf = 5;
        memcpy(buf + 2, "HELLOvox", 8);
        sendto_(s, buf, 10, 0, (sockaddr*)&to, sizeof(to));
        n = recvWait(buf, sizeof(buf), &from, 10000);
        CHECK(n == 9 && !memcmp(buf + 2, "WELCOME", 7), "VDP reply from host");
        n = recvWait(buf, sizeof(buf), &from, 20000);
        CHECK(n == 6 && !memcmp(buf, "LIVEUP", 6), "host says Live session is up");
        // search (size query, then async)
        DWORD cb = 0;
        DWORD sr = FN(5319, DWORD, DWORD, DWORD, DWORD, DWORD, WORD, WORD, const XUSER_PROPERTY*, const XUSER_CONTEXT*,
                      DWORD*, XSESSION_SEARCHRESULT_HEADER*, XOVERLAPPED*)(0, 0, 8, 1, 0, 0, nullptr, nullptr, &cb, nullptr, nullptr);
        CHECK(sr == ERROR_INSUFFICIENT_BUFFER && cb > 0, "search size query -> %lu bytes", cb);
        std::vector<BYTE> mem(cb);
        auto hdr = (XSESSION_SEARCHRESULT_HEADER*)mem.data();
        XUSER_CONTEXT c = {0x8001, 3};
        XOVERLAPPED ov = {};
        sr = FN(5319, DWORD, DWORD, DWORD, DWORD, DWORD, WORD, WORD, const XUSER_PROPERTY*, const XUSER_CONTEXT*, DWORD*,
                XSESSION_SEARCHRESULT_HEADER*, XOVERLAPPED*)(0, 0, 8, 1, 0, 1, nullptr, &c, &cb, hdr, &ov);
        DWORD res = 0, gr = ERROR_IO_INCOMPLETE;
        for (int i = 0; i < 500 && (gr = FN(1083, DWORD, XOVERLAPPED*, DWORD*, BOOL)(&ov, &res, FALSE)) == ERROR_IO_INCOMPLETE; i++) { Pump(); Sleep(10); }
        CHECK(sr == ERROR_IO_PENDING && gr == 0 && hdr->dwSearchResults == 1, "XSessionSearchEx found %lu session(s)", hdr->dwSearchResults);
        if (hdr->dwSearchResults) {
            XSESSION_SEARCHRESULT& rr = hdr->pResults[0];
            CHECK((rr.info.sessionID.ab[0] & 0xE0) == 0x80 && rr.cContexts >= 1, "result: Live kid, %lu contexts, %lu open slots", rr.cContexts, rr.dwOpenPublicSlots);
            // QoS data from the host
            const XNADDR* xa[1] = {&rr.info.hostAddress};
            const XNKID* xk[1] = {&rr.info.sessionID};
            const XNKEY* xy[1] = {&rr.info.keyExchangeKey};
            XNQOS* q = nullptr;
            FN(70, int, UINT, const XNADDR**, const XNKID**, const XNKEY**, UINT, const IN_ADDR*, const DWORD*, UINT, DWORD, DWORD, HANDLE, XNQOS**)(
                1, xa, xk, xy, 0, nullptr, nullptr, 1, 0, 0, nullptr, &q);
            for (int i = 0; q && i < 300 && q->cxnqosPending; i++) { Pump(); Sleep(10); }  // async probe, as in LP2
            CHECK(q && !q->cxnqosPending && (q->axnqosinfo[0].bFlags & XNET_XNQOSINFO_DATA_RECEIVED) &&
                      q->axnqosinfo[0].cbData == 5 && q->axnqosinfo[0].pbData[4] == 5,
                  "QoS probe returns the host's listen data (rtt %u ms)", q ? q->axnqosinfo[0].wRttMedInMsecs : 0);
            if (q) FN(72, int, XNQOS*)(q);
            XSESSION_INFO info = rr.info;
            HANDLE hj = 0;
            ULONGLONG nonce;
            DWORD jr = FN(5300, DWORD, DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, XOVERLAPPED*, HANDLE*)(
                XSESSION_CREATE_USES_PRESENCE | XSESSION_CREATE_USES_STATS | XSESSION_CREATE_USES_MATCHMAKING | XSESSION_CREATE_USES_PEER_NETWORK,
                0, 4, 0, &nonce, &info, nullptr, &hj);
            for (int i = 0; i < 20; i++) { Pump(); Sleep(10); }
            CHECK(jr == 0 && hj, "joined the host's Live session");
            sendto_(s, "JOINED", 6, 0, (sockaddr*)&to, sizeof(to));
            // invite
            DWORD id = 0;
            ULONG_PTR prm = 0;
            bool got = false;
            for (int i = 0; i < 2000 && !got; i++) {
                Pump();
                while (FN(651, BOOL, HANDLE, DWORD, DWORD*, ULONG_PTR*)(ln, 0, &id, &prm))
                    if (id == XN_LIVE_INVITE_ACCEPTED) got = true;
                Sleep(10);
            }
            XINVITE_INFO inv = {};
            DWORD ir = got ? FN(5315, DWORD, DWORD, XINVITE_INFO*)(0, &inv) : 1;
            CHECK(got && ir == 0 && !memcmp(&inv.hostInfo.sessionID, &rr.info.sessionID, 8), "XN_LIVE_INVITE_ACCEPTED + XInviteGetAcceptedInfo give the host's session");
            sendto_(s, "INVOK!", 6, 0, (sockaddr*)&to, sizeof(to));
            FN(5330, DWORD, HANDLE, XOVERLAPPED*)(hj, nullptr);
        }
    }
    for (int i = 0; i < 30; i++) { Pump(); Sleep(10); }
    FN(4, int, SOCKET)(s);
    printf("[%s] %s (%d failures)\n", host ? "host" : "client", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail ? 1 : 0;
}
