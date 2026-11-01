// Probes what the community xlive dummy returns for the network/session/user calls LP2 makes.
// Usage: probe_dummy.exe <path to a COPY of the dummy xlive.dll>. Run it from a scratch folder (the dummy may create
// files relative to the current directory). Calls go through CallStd, which restores ESP, because the dummy declares
// some functions with fewer stack bytes than the XDK.
#include "../src/xlive_types.h"
#include <cstdio>

extern "C" uint32_t __cdecl CallStd(void* fn, const uint32_t* args, uint32_t n);
__declspec(naked) uint32_t __cdecl CallStd(void*, const uint32_t*, uint32_t) {
    __asm {
        push ebp
        mov ebp, esp
        push esi
        push edi
        mov ecx, [ebp + 16]
        mov esi, [ebp + 12]
    L1:
        test ecx, ecx
        jz L2
        dec ecx
        push dword ptr [esi + ecx * 4]
        jmp L1
    L2:
        call dword ptr [ebp + 8]
        lea esp, [ebp - 8]
        pop edi
        pop esi
        pop ebp
        ret
    }
}

static HMODULE g_d;
template <typename... A> static uint32_t D(int ord, A... a) {
    uint32_t v[sizeof...(a) + 1] = {(uint32_t)(uintptr_t)a...};
    void* f = GetProcAddress(g_d, MAKEINTRESOURCEA(ord));
    if (!f) { printf("  ordinal %d missing\n", ord); return 0xDEADBEEF; }
    return CallStd(f, v, sizeof...(a));
}
static void Hex(const char* what, const void* p, int n) {
    printf("  %s:", what);
    for (int i = 0; i < n; i++) printf(" %02x", ((const BYTE*)p)[i]);
    printf("\n");
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: probe_dummy <xlive.dll copy>\n"); return 1; }
    g_d = LoadLibraryA(argv[1]);
    if (!g_d) { printf("LoadLibrary failed %lu\n", GetLastError()); return 1; }
    BYTE initInfo[64] = {}; *(DWORD*)initInfo = sizeof(initInfo);
    printf("XLiveInitializeEx -> 0x%x\n", D(5297, initInfo, 0x00030000u));
    printf("XNetStartup(NULL) -> %d\n", D(51, 0));
    WSADATA wd; printf("XWSAStartup -> %d\n", D(1, 0x202, &wd));
    printf("XOnlineStartup -> 0x%x\n", D(5310));
    XNADDR xa = {};
    printf("XNetGetTitleXnAddr -> 0x%x\n", D(73, &xa));
    Hex("XNADDR", &xa, 36);
    printf("XNetGetEthernetLinkStatus -> 0x%x\n", D(75));
    WORD port = 0; printf("XNetGetSystemLinkPort -> 0x%x port %u\n", D(83, &port), port);
    printf("XNetSetSystemLinkPort(htons 3074) -> 0x%x\n", D(84, (uint32_t)htons(3074)));
    port = 0; printf("XNetGetSystemLinkPort -> 0x%x port %u (raw 0x%04x)\n", D(83, &port), ntohs(port), port);
    printf("XNetGetBroadcastVersionStatus(0) -> %u\n", D(76, 0));
    printf("XOnlineGetNatType -> %u\n", D(5324));
    for (DWORD u = 0; u < 2; u++) {
        printf("XUserGetSigninState(%lu) -> %u\n", u, D(5262, u));
        XUSER_SIGNIN_INFO si = {};
        printf("XUserGetSigninInfo(%lu,0) -> 0x%x xuid %016llx flags 0x%lx state %d name '%.16s'\n", u,
               D(5267, u, 0, &si), si.xuid, si.dwInfoFlags, si.UserSigninState, si.szUserName);
        XUSER_SIGNIN_INFO s2 = {};
        printf("XUserGetSigninInfo(%lu,ONLINE) -> 0x%x xuid %016llx\n", u, D(5267, u, 2, &s2), s2.xuid);
        char nm[32] = {};
        printf("XUserGetName(%lu) -> 0x%x '%s'\n", u, D(5263, u, nm, 16), nm);
        XUID x = 0; printf("XUserGetXUID(%lu) -> 0x%x %016llx\n", u, D(5261, u, &x), x);
        BOOL b = 7; printf("XUserCheckPrivilege(%lu, 254 multiplayer) -> 0x%x result %d\n", u, D(5265, u, 254, &b), b);
    }
    // sockets
    uint32_t s = D(3, AF_INET, SOCK_DGRAM, IPPROTO_VDP);
    printf("XSocketCreate(VDP) -> 0x%x\n", s);
    sockaddr_in sa = {}; sa.sin_family = AF_INET; sa.sin_port = htons(3074);
    printf("XSocketBind(3074) -> %d err %d\n", D(11, s, &sa, sizeof(sa)), D(27));
    sockaddr_in me = {}; int ml = sizeof(me);
    printf("XSocketGetSockName -> %d %s:%u\n", D(9, s, &me, &ml), inet_ntoa(me.sin_addr), ntohs(me.sin_port));
    BOOL on = 1; printf("XSocketSetSockOpt(SO_BROADCAST) -> %d\n", D(7, s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)));
    u_long nb = 1; printf("XSocketIOCTLSocket(FIONBIO) -> %d\n", D(6, s, FIONBIO, &nb));
    char buf[64]; sockaddr_in from = {}; int fl = sizeof(from);
    printf("XSocketRecvFrom (nothing queued) -> %d err %d\n", (int)D(20, s, buf, 64, 0, &from, &fl), D(27));
    // addressing
    XNKID kid = {}; XNKEY key = {};
    IN_ADDR ina = {};
    printf("XNetXnAddrToInAddr(self) -> 0x%x ina %s\n", D(57, &xa, &kid, &ina), inet_ntoa(ina));
    printf("XNetGetConnectStatus -> %u\n", D(66, ina.s_addr));
    // session
    ULONGLONG nonce = 0; XSESSION_INFO info = {}; HANDLE h = 0;
    printf("XSessionCreate(HOST|PEER_NETWORK, 4 slots) -> 0x%x handle %p nonce %016llx\n",
           D(5300, XSESSION_CREATE_HOST | XSESSION_CREATE_USES_PEER_NETWORK, 0, 4, 0, &nonce, &info, 0, &h), h, nonce);
    Hex("XSESSION_INFO", &info, 60);
    printf("XNetRegisterKey -> 0x%x\n", D(55, &info.sessionID, &info.keyExchangeKey));
    XOVERLAPPED ov = {};
    printf("XSessionStart(ov) -> 0x%x ov.low %lu high %lu\n", D(5318, h, 0, &ov), ov.InternalLow, ov.InternalHigh);
    DWORD res = 0;
    printf("XGetOverlappedResult -> 0x%x res %lu\n", D(1083, &ov, &res, 0), res);
    printf("XSessionDelete(sync) -> 0x%x\n", D(5330, h, 0));
    DWORD cb = 0;
    printf("XSessionSearchEx(size query) -> 0x%x cb %lu\n", D(5319, 0, 0, 10, 1, 0, 0, 0, 0, &cb, 0, 0), cb);
    // notifications
    HANDLE hn = (HANDLE)D(5270, 0xFFFFFFFFu, 0xFFFFFFFFu);
    printf("XNotifyCreateListener(all) -> %p\n", hn);
    for (int i = 0; i < 6; i++) {
        DWORD id = 0; ULONG_PTR p = 0;
        uint32_t r = D(651, hn, 0, &id, &p);
        printf("XNotifyGetNext -> %u id 0x%08lx param 0x%lx\n", r, id, p);
        if (!r) break;
    }
    XINVITE_INFO inv = {};
    printf("XInviteGetAcceptedInfo -> 0x%x\n", D(5315, 0, &inv));
    printf("XShowGameInviteUI -> 0x%x\n", D(5208, 0, 0, 0, L"x"));
    printf("XSocketClose -> %d\n", D(4, s));
    return 0;
}
