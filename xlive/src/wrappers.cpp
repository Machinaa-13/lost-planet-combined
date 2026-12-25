// The 82 ordinals we implement: every network/session/user/UI ordinal LP2 imports. Each one logs (ordinal, name,
// key args, result) and then either calls the dummy (Backend=Dummy, or a handle that isn't ours) or our emulation.
// Prototypes follow the public XDK; the export names/ordinals come from src/xlive.def (tools/gen_def.py).
#include "common.h"
#include "emu.h"
#include <intrin.h>

#define XAPI extern "C"
static thread_local bool t_lastSockOurs;  // which side set the last socket error

static void SetErr(bool ours) { t_lastSockOurs = ours; }
#define SOCK_OURS(s) (Emulating() && emu::IsOurSocket(s))

// ============================== sockets ==============================
XAPI int WINAPI lpc_XWSAStartup(WORD ver, LPWSADATA wd) {
    int r = (int)Dummy(1, ver, wd);
    if (Emulating()) emu::NetStart();
    CALLLOG(1, r, "ver 0x%x", ver);
    return r;
}
XAPI int WINAPI lpc_XWSACleanup() {
    int r = (int)Dummy(2);
    CALLLOG(2, r, "");
    return r;
}
XAPI SOCKET WINAPI lpc_XSocketCreate(int af, int type, int proto) {
    SOCKET s;
    bool ours = Emulating() && type == SOCK_DGRAM;
    s = ours ? emu::SockCreate(af, type, proto) : (SOCKET)Dummy(3, af, type, proto);
    SetErr(ours);
    CALLLOG(3, s, "af %d type %d proto %d%s%s", af, type, proto, proto == IPPROTO_VDP ? " (VDP)" : "",
            ours ? " [emu]" : "");
    return s;
}
XAPI int WINAPI lpc_XSocketClose(SOCKET s) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockClose(s) : (int)Dummy(4, s);
    SetErr(ours);
    CALLLOG(4, r, "s 0x%x", (unsigned)s);
    return r;
}
XAPI int WINAPI lpc_XSocketIOCTLSocket(SOCKET s, long cmd, u_long* argp) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockIoctl(s, cmd, argp) : (int)Dummy(6, s, cmd, argp);
    SetErr(ours);
    CALLLOG(6, r, "s 0x%x cmd 0x%lx arg %lu", (unsigned)s, cmd, argp ? *argp : 0);
    return r;
}
XAPI int WINAPI lpc_XSocketSetSockOpt(SOCKET s, int level, int name, const char* val, int len) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockSetOpt(s, level, name, val, len) : (int)Dummy(7, s, level, name, val, len);
    SetErr(ours);
    CALLLOG(7, r, "s 0x%x level 0x%x opt 0x%x val %d len %d", (unsigned)s, level, name,
            val && len >= 4 ? *(const int*)val : -1, len);
    return r;
}
XAPI int WINAPI lpc_XSocketGetSockName(SOCKET s, sockaddr* a, int* len) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockGetName(s, a, len) : (int)Dummy(9, s, a, len);
    SetErr(ours);
    CALLLOG(9, r, "s 0x%x -> %s", (unsigned)s, r == 0 ? AddrStr(a, len ? *len : 0).c_str() : "-");
    return r;
}
XAPI int WINAPI lpc_XSocketGetPeerName(SOCKET s, sockaddr* a, int* len) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockGetPeer(s, a, len) : (int)Dummy(10, s, a, len);
    SetErr(ours);
    CALLLOG(10, r, "s 0x%x -> %s", (unsigned)s, r == 0 ? AddrStr(a, len ? *len : 0).c_str() : "-");
    return r;
}
XAPI int WINAPI lpc_XSocketBind(SOCKET s, const sockaddr* a, int len) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockBind(s, a, len) : (int)Dummy(11, s, a, len);
    SetErr(ours);
    CALLLOG(11, r, "s 0x%x %s", (unsigned)s, AddrStr(a, len).c_str());
    return r;
}
XAPI int WINAPI lpc_XSocketConnect(SOCKET s, const sockaddr* a, int len) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockConnect(s, a, len) : (int)Dummy(12, s, a, len);
    SetErr(ours);
    CALLLOG(12, r, "s 0x%x %s", (unsigned)s, AddrStr(a, len).c_str());
    return r;
}
XAPI int WINAPI lpc_XSocketListen(SOCKET s, int backlog) {
    int r = (int)Dummy(13, s, backlog);  // stream sockets are never ours
    SetErr(false);
    CALLLOG(13, r, "s 0x%x backlog %d", (unsigned)s, backlog);
    return r;
}
XAPI SOCKET WINAPI lpc_XSocketAccept(SOCKET s, sockaddr* a, int* len) {
    SOCKET r = (SOCKET)Dummy(14, s, a, len);
    SetErr(false);
    CALLLOG(14, r, "s 0x%x", (unsigned)s);
    return r;
}
XAPI int WINAPI lpc_XSocketRecv(SOCKET s, char* buf, int len, int flags) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockRecv(s, buf, len, flags) : (int)Dummy(18, s, buf, len, flags);
    SetErr(ours);
    CALLLOG(18, r, "s 0x%x cap %d", (unsigned)s, len);
    return r;
}
XAPI int WINAPI lpc_XSocketRecvFrom(SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockRecvFrom(s, buf, len, flags, from, fromlen)
                 : (int)Dummy(20, s, buf, len, flags, from, fromlen);
    SetErr(ours);
    CALLLOG(20, r, "s 0x%x cap %d from %s%s", (unsigned)s, len,
            r > 0 ? AddrStr(from, fromlen ? *fromlen : 0).c_str() : "-",
            r > 0 ? (" data " + HexBytes(buf, r <= 256 ? r : 24)).c_str() : "");  // small (management) packets in full
    return r;
}
XAPI int WINAPI lpc_XSocketSend(SOCKET s, const char* buf, int len, int flags) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockSend(s, buf, len, flags) : (int)Dummy(22, s, buf, len, flags);
    SetErr(ours);
    CALLLOG(22, r, "s 0x%x len %d", (unsigned)s, len);
    return r;
}
XAPI int WINAPI lpc_XSocketSendTo(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen) {
    bool ours = SOCK_OURS(s);
    int r = ours ? emu::SockSendTo(s, buf, len, flags, to, tolen) : (int)Dummy(24, s, buf, len, flags, to, tolen);
    SetErr(ours);
    CALLLOG(24, r, "s 0x%x len %d to %s data %s", (unsigned)s, len, AddrStr(to, tolen).c_str(),
            HexBytes(buf, len <= 256 ? len : 24).c_str());
    return r;
}
XAPI int WINAPI lpc_XWSAGetLastError() {
    int r = (Emulating() && t_lastSockOurs) ? WSAGetLastError() : (int)Dummy(27);
    CALLLOG(27, r, "");
    return r;
}

// ============================== XNet ==============================
static BYTE g_startup[13] = {13};  // XNetStartupParams as LP2 passed them (cfgSizeOfStruct = 13)
XAPI int WINAPI lpc_XNetStartup(const void* params) {
    if (params && *(const BYTE*)params >= 1) memcpy(g_startup, params, min((size_t)*(const BYTE*)params, sizeof(g_startup)));
    int r = (int)Dummy(51, params);
    if (Emulating()) emu::NetStart();
    CALLLOG(51, r, "params %s", params ? HexBytes(params, *(const BYTE*)params < 16 ? *(const BYTE*)params : 16).c_str()
                                       : "null");
    return r;
}
XAPI int WINAPI lpc_XNetRegisterKey(const XNKID* kid, const XNKEY* key) {
    int r = Emulating() ? emu::RegisterKey(kid, key) : (int)Dummy(55, kid, key);
    CALLLOG(55, r, "kid %s", KidStr(kid).c_str());
    return r;
}
XAPI int WINAPI lpc_XNetUnregisterKey(const XNKID* kid) {
    int r = Emulating() ? emu::UnregisterKey(kid) : (int)Dummy(56, kid);
    CALLLOG(56, r, "kid %s", KidStr(kid).c_str());
    return r;
}
XAPI int WINAPI lpc_XNetXnAddrToInAddr(const XNADDR* x, const XNKID* kid, IN_ADDR* ina) {
    int r = Emulating() ? emu::XnAddrToInAddr(x, kid, ina) : (int)Dummy(57, x, kid, ina);
    CALLLOG(57, r, "%s kid %s -> %s", XnStr(x).c_str(), KidStr(kid).c_str(), ina ? inet_ntoa(*ina) : "-");
    return r;
}
XAPI int WINAPI lpc_XNetUnregisterInAddr(IN_ADDR ina) {
    int r = Emulating() ? emu::UnregisterInAddr(ina) : (int)Dummy(63, ina.s_addr);
    CALLLOG(63, r, "%s", inet_ntoa(ina));
    return r;
}
XAPI int WINAPI lpc_XNetXnAddrToMachineId(const XNADDR* x, ULONGLONG* id) {
    int r = Emulating() ? emu::XnAddrToMachineId(x, id) : (int)Dummy(64, x, id);
    CALLLOG(64, r, "%s -> %016llx", XnStr(x).c_str(), id ? *id : 0ULL);
    return r;
}
XAPI int WINAPI lpc_XNetConnect(IN_ADDR ina) {
    int r = Emulating() ? emu::Connect(ina) : (int)Dummy(65, ina.s_addr);
    CALLLOG(65, r, "%s", inet_ntoa(ina));
    return r;
}
XAPI DWORD WINAPI lpc_XNetGetConnectStatus(IN_ADDR ina) {
    DWORD r = Emulating() ? emu::GetConnectStatus(ina) : Dummy(66, ina.s_addr);
    CALLLOG(66, r, "%s", inet_ntoa(ina));
    return r;
}
XAPI int WINAPI lpc_XNetDnsLookup(const char* host, HANDLE ev, void** pp) {
    int r = (int)Dummy(67, host, ev, pp);
    CALLLOG(67, r, "'%s'", host ? host : "");
    return r;
}
XAPI int WINAPI lpc_XNetDnsRelease(void* p) {
    int r = (int)Dummy(68, p);
    CALLLOG(68, r, "%p", p);
    return r;
}
XAPI int WINAPI lpc_XNetQosListen(const XNKID* kid, const BYTE* pb, UINT cb, DWORD bps, DWORD flags) {
    int r = Emulating() ? emu::QosListen(kid, pb, cb, bps, flags) : (int)Dummy(69, kid, pb, cb, bps, flags);
    CALLLOG(69, r, "kid %s cb %u bps %lu flags 0x%lx data %s", KidStr(kid).c_str(), cb, bps, flags,
            HexBytes(pb, cb < 32 ? cb : 32).c_str());
    return r;
}
XAPI int WINAPI lpc_XNetQosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[],
                                  UINT cina, const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes,
                                  DWORD bps, DWORD flags, HANDLE hEvent, XNQOS** pp) {
    int r = Emulating() ? emu::QosLookup(cxna, apxna, apxnkid, apxnkey, cina, aina, adwServiceId, cProbes, bps, flags,
                                         hEvent, pp)
                        : (int)Dummy(70, cxna, apxna, apxnkid, apxnkey, cina, aina, adwServiceId, cProbes, bps, flags,
                                     hEvent, pp);
    CALLLOG(70, r, "cxna %u first %s cina %u probes %u flags 0x%lx -> %p", cxna,
            cxna && apxna ? XnStr(apxna[0]).c_str() : "-", cina, cProbes, flags, pp ? *pp : nullptr);
    return r;
}
XAPI int WINAPI lpc_XNetQosServiceLookup(DWORD flags, HANDLE hEvent, XNQOS** pp) {
    int r = Emulating() ? emu::QosServiceLookup(flags, hEvent, pp) : (int)Dummy(71, flags, hEvent, pp);
    CALLLOG(71, r, "flags 0x%lx -> %p", flags, pp ? *pp : nullptr);
    return r;
}
XAPI int WINAPI lpc_XNetQosRelease(XNQOS* q) {
    int r = (Emulating() && emu::QosRelease(q)) ? 0 : (int)Dummy(72, q);
    CALLLOG(72, r, "%p", q);
    return r;
}
XAPI DWORD WINAPI lpc_XNetGetTitleXnAddr(XNADDR* x) {
    DWORD r = Emulating() ? emu::GetTitleXnAddr(x) : Dummy(73, x);
    CALLLOG(73, r, "-> %s", XnStr(x).c_str());
    return r;
}
XAPI DWORD WINAPI lpc_XNetGetEthernetLinkStatus() {
    DWORD r = Emulating() ? (XNET_ETHERNET_LINK_ACTIVE | XNET_ETHERNET_LINK_100MBPS | XNET_ETHERNET_LINK_FULL_DUPLEX)
                          : Dummy(75);
    CALLLOG(75, r, "");
    return r;
}
XAPI DWORD WINAPI lpc_XNetGetBroadcastVersionStatus(BOOL reset) {
    DWORD r = Emulating() ? 0 : Dummy(76, reset);
    CALLLOG(76, r, "reset %d", reset);
    return r;
}
XAPI int WINAPI lpc_XNetGetOpt(DWORD id, BYTE* pb, DWORD* pcb) {
    int r;
    if (Emulating() && id == XNET_OPTID_STARTUP_PARAMS) {  // the dummy answers WSAEINVAL; LP2 logs "XNetGetOpt() failed"
        if (!pcb) r = WSAEFAULT;
        else if (!pb || *pcb < sizeof(g_startup)) { *pcb = sizeof(g_startup); r = WSAEMSGSIZE; }
        else {
            // 0 in XNetStartupParams means "default"; report the defaults as real XLive does. LP2 checks
            // cfgQosDataLimitDiv4 before publishing its 53-byte session binary as QoS data ("size is over ... 53>0").
            static const BYTE kDef[13] = {13, 0, 8, 32, 16, 16, 8, 32, 64, 2, 3, 8, 2};
            memcpy(pb, g_startup, sizeof(g_startup));
            for (int i = 1; i < 13; i++)
                if (!pb[i]) pb[i] = kDef[i];
            pb[0] = 13;
            *pcb = sizeof(g_startup);
            r = 0;
        }
    } else {
        r = (int)Dummy(78, id, pb, pcb);
    }
    CALLLOG(78, r, "opt %lu cb %lu", id, pcb ? *pcb : 0);
    return r;
}
XAPI int WINAPI lpc_XNetGetXnAddrPlatform(const XNADDR* x, DWORD* plat) {
    int r;
    if (Emulating()) {
        if (plat) *plat = XNET_XNADDR_PLATFORM_WINPC;
        r = 0;
    } else {
        r = (int)Dummy(82, x, plat);  // the dummy declares this with 0 stack bytes; CallStd copes
    }
    CALLLOG(82, r, "%s -> %lu", XnStr(x).c_str(), plat ? *plat : 0);
    return r;
}
XAPI int WINAPI lpc_XNetGetSystemLinkPort(WORD* p) {
    int r = Emulating() ? emu::GetSystemLinkPort(p) : (int)Dummy(83, p);
    CALLLOG(83, r, "-> %u", p ? ntohs(*p) : 0);
    return r;
}
XAPI int WINAPI lpc_XNetSetSystemLinkPort(WORD p) {
    int r = Emulating() ? emu::SetSystemLinkPort(p) : (int)Dummy(84, p);
    CALLLOG(84, r, "port %u", ntohs(p));
    return r;
}

// ============================== notify / overlapped / handles ==============================
XAPI BOOL WINAPI lpc_XNotifyGetNext(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) {
    BOOL r;
    bool ours = Emulating() && emu::NotifyGetNext(h, filter, id, param);
    r = ours ? TRUE : (BOOL)Dummy(651, h, filter, id, param);
    if (r) CALLLOG(651, r, "h %p filter 0x%lx -> id 0x%08lx param 0x%lx%s", h, filter, id ? *id : 0,
                   param ? (unsigned long)*param : 0, ours ? " [emu]" : "");
    else if (g_cfg.log >= 2) CALLLOG(651, r, "h %p filter 0x%lx", h, filter);
    return r;
}
XAPI DWORD WINAPI lpc_XGetOverlappedExtendedError(XOVERLAPPED* ov) {
    DWORD r = (Emulating() && emu::IsOurOverlapped(ov)) ? emu::GetOverlappedExtendedError(ov) : Dummy(1082, ov);
    CALLLOG(1082, r, "ov %p", ov);
    return r;
}
XAPI DWORD WINAPI lpc_XGetOverlappedResult(XOVERLAPPED* ov, DWORD* res, BOOL wait) {
    bool ours = Emulating() && emu::IsOurOverlapped(ov);
    DWORD r = ours ? emu::GetOverlappedResult(ov, res, wait) : Dummy(1083, ov, res, wait);
    CALLLOG(1083, r, "ov %p wait %d -> res %lu%s", ov, wait, res ? *res : 0, ours ? " [emu]" : "");
    return r;
}
XAPI DWORD WINAPI lpc_XLiveRender() {
    if (Emulating()) emu::Frame();
    DWORD r = Dummy(5002);
    static bool once;
    if (!once) { once = true; CALLLOG(5002, r, "first frame"); }
    return r;
}
XAPI DWORD WINAPI lpc_XCloseHandle(HANDLE h) {
    bool ours = Emulating() && emu::IsOurHandle(h);
    DWORD r = ours ? emu::CloseOurHandle(h) : Dummy(5251, h);
    CALLLOG(5251, r, "h %p%s", h, ours ? " [emu]" : "");
    return r;
}
XAPI DWORD WINAPI lpc_XCancelOverlapped(XOVERLAPPED* ov) {
    DWORD r = (Emulating() && emu::IsOurOverlapped(ov)) ? emu::CancelOverlapped(ov) : Dummy(5254, ov);
    CALLLOG(5254, r, "ov %p", ov);
    return r;
}
XAPI DWORD WINAPI lpc_XEnumerate(HANDLE h, void* buf, DWORD cb, DWORD* items, XOVERLAPPED* ov) {
    if (Emulating() && ov) emu::ForgetOverlapped(ov);
    DWORD r = Dummy(5256, h, buf, cb, items, ov);  // we create no enumerators
    CALLLOG(5256, r, "h %p cb %lu -> items %lu", h, cb, items ? *items : 0);
    return r;
}

// ============================== UI ==============================
XAPI DWORD WINAPI lpc_XShowGameInviteUI(DWORD user, const XUID* xuids, UINT n, LPCWSTR text) {
    DWORD r = Emulating() ? emu::ShowGameInviteUI(user, xuids, n) : Dummy(5208, user, xuids, n, text);
    CALLLOG(5208, r, "user %lu recipients %u", user, n);
    return r;
}
XAPI DWORD WINAPI lpc_XShowMessageComposeUI(DWORD user, const XUID* xuids, UINT n, LPCWSTR text) {
    DWORD r = Dummy(5209, user, xuids, n, text);
    CALLLOG(5209, r, "user %lu recipients %u", user, n);
    return r;
}
XAPI DWORD WINAPI lpc_XShowGuideUI(DWORD user) {
    DWORD r = Emulating() ? emu::ShowGuideUI(user) : Dummy(5215, user);
    CALLLOG(5215, r, "user %lu", user);
    return r;
}
XAPI DWORD WINAPI lpc_XShowKeyboardUI(DWORD user, DWORD flags, LPCWSTR def, LPCWSTR title, LPCWSTR desc, LPWSTR out,
                                      DWORD cch, XOVERLAPPED* ov) {
    if (Emulating() && ov) emu::ForgetOverlapped(ov);
    DWORD r = Dummy(5216, user, flags, def, title, desc, out, cch, ov);
    CALLLOG(5216, r, "user %lu flags 0x%lx cch %lu", user, flags, cch);
    return r;
}
XAPI DWORD WINAPI lpc_XShowGamerCardUI(DWORD user, XUID xuid) {
    DWORD r = Emulating() ? emu::ShowGamerCardUI(user, xuid) : Dummy(5252, user, Lo(xuid), Hi(xuid));
    CALLLOG(5252, r, "user %lu xuid %016llx", user, xuid);
    return r;
}
XAPI DWORD WINAPI lpc_XShowSigninUI(DWORD panes, DWORD flags) {
    DWORD r = Dummy(5260, panes, flags);
    CALLLOG(5260, r, "panes %lu flags 0x%lx", panes, flags);
    return r;
}
XAPI DWORD WINAPI lpc_XShowMessageBoxUI(DWORD user, LPCWSTR title, LPCWSTR text, DWORD nButtons, LPCWSTR* buttons,
                                        DWORD focus, DWORD flags, void* result, XOVERLAPPED* ov) {
    // the dummy declares this with 0 stack bytes; through CallStd that's harmless, and we pop the XDK's 36
    if (Emulating() && ov) emu::ForgetOverlapped(ov);
    DWORD r = Dummy(5266, user, title, text, nButtons, buttons, focus, flags, result, ov);
    char t[128] = {};
    if (text) WideCharToMultiByte(CP_UTF8, 0, text, -1, t, sizeof(t) - 1, nullptr, nullptr);
    CALLLOG(5266, r, "user %lu buttons %lu text '%s'", user, nButtons, t);
    return r;
}
XAPI DWORD WINAPI lpc_XShowFriendsUI(DWORD user) {
    DWORD r = Emulating() ? emu::ShowFriendsUI(user) : Dummy(5275, user);
    CALLLOG(5275, r, "user %lu", user);
    return r;
}

// ============================== user ==============================
XAPI DWORD WINAPI lpc_XUserGetSigninState(DWORD user) {
    uintptr_t from = (uintptr_t)_ReturnAddress();
    DWORD r = Dummy(5262, user);
    if (Emulating()) r = emu::SigninState(user, r);
    CALLLOG(5262, r, "user %lu caller 0x%08x", user, (unsigned)from);
    return r;
}
XAPI DWORD WINAPI lpc_XUserGetName(DWORD user, char* name, DWORD cch) {
    uintptr_t from = (uintptr_t)_ReturnAddress();
    DWORD r = (Emulating() && emu::NetCaller(from)) ? emu::GetName(user, name, cch) : Dummy(5263, user, name, cch);
    // XliveSetup: an explicit [Net] ProfileName renames the game side's profile too (test copies: own save folder)
    if (r == 0 && user == 0 && name && cch && !g_cfg.profileName.empty() && !(Emulating() && emu::NetCaller(from)))
        strncpy_s(name, cch, g_cfg.profileName.c_str(), _TRUNCATE);
    CALLLOG(5263, r, "user %lu caller 0x%08x -> '%s'", user, (unsigned)from, r == 0 && name ? name : "");
    return r;
}
XAPI DWORD WINAPI lpc_XUserAreUsersFriends(DWORD user, const XUID* xuids, DWORD n, BOOL* result, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? emu::AreUsersFriends(user, xuids, n, result, ov) : Dummy(5264, user, xuids, n, result, ov);
    CALLLOG(5264, r, "user %lu n %lu first %016llx -> %d", user, n, n && xuids ? xuids[0] : 0ULL,
            result ? *result : -1);
    return r;
}
XAPI DWORD WINAPI lpc_XUserCheckPrivilege(DWORD user, DWORD priv, BOOL* result) {
    DWORD r = Emulating() ? emu::CheckPrivilege(user, priv, result) : Dummy(5265, user, priv, result);
    CALLLOG(5265, r, "user %lu priv %lu -> %d", user, priv, result ? *result : -1);
    return r;
}
XAPI DWORD WINAPI lpc_XUserGetSigninInfo(DWORD user, DWORD flags, XUSER_SIGNIN_INFO* si) {
    uintptr_t from = (uintptr_t)_ReturnAddress();
    DWORD r = Dummy(5267, user, flags, si);
    if (Emulating() && r == 0) emu::FixSigninInfo(user, flags, si, emu::NetCaller(from));
    if (r == 0 && user == 0 && si && !g_cfg.profileName.empty() && !(Emulating() && emu::NetCaller(from)))
        strncpy_s(si->szUserName, g_cfg.profileName.c_str(), _TRUNCATE);
    CALLLOG(5267, r, "user %lu flags 0x%lx caller 0x%08x -> xuid %016llx state %d flags 0x%lx name '%.16s'", user, flags,
            (unsigned)from, si ? si->xuid : 0ULL, si ? si->UserSigninState : -1, si ? si->dwInfoFlags : 0, si ? si->szUserName : "");
    return r;
}
XAPI HANDLE WINAPI lpc_XNotifyCreateListener(ULONGLONG areas) {
    HANDLE h = (HANDLE)Dummy(5270, Lo(areas), Hi(areas));
    if (Emulating()) emu::OnListenerCreated(h, areas);
    CALLLOG(5270, h, "areas 0x%llx", areas);
    return h;
}
XAPI DWORD WINAPI lpc_XUserSetProperty(DWORD user, DWORD id, DWORD cb, const void* pv) {
    DWORD r = Dummy(5276, user, id, cb, pv);
    if (Emulating()) emu::OnSetProperty(user, id, cb, pv);
    CALLLOG(5276, r, "user %lu id 0x%08lx cb %lu value %s", user, id, cb, HexBytes(pv, cb < 16 ? cb : 16).c_str());
    return r;
}
XAPI DWORD WINAPI lpc_XUserSetContext(DWORD user, DWORD id, DWORD value) {
    DWORD r = Dummy(5277, user, id, value);
    if (Emulating()) emu::OnSetContext(user, id, value);
    CALLLOG(5277, r, "user %lu id 0x%08lx value %lu", user, id, value);
    return r;
}
XAPI DWORD WINAPI lpc_XUserGetContext(DWORD user, XUSER_CONTEXT* ctx, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? emu::GetContext(user, ctx, ov) : Dummy(5289, user, ctx, ov);
    CALLLOG(5289, r, "user %lu id 0x%08lx -> %lu", user, ctx ? ctx->dwContextId : 0, ctx ? ctx->dwValue : 0);
    return r;
}
XAPI DWORD WINAPI lpc_XOnlineStartup() {
    DWORD r = Dummy(5310);
    CALLLOG(5310, r, "");
    return r;
}
XAPI DWORD WINAPI lpc_XOnlineCleanup() {
    DWORD r = Dummy(5311);
    CALLLOG(5311, r, "");
    return r;
}
XAPI DWORD WINAPI lpc_XFriendsCreateEnumerator(DWORD user, DWORD start, DWORD count, DWORD* pcb, HANDLE* ph) {
    DWORD r = Dummy(5312, user, start, count, pcb, ph);
    CALLLOG(5312, r, "user %lu start %lu count %lu -> cb %lu h %p", user, start, count, pcb ? *pcb : 0,
            ph ? *ph : nullptr);
    return r;
}
XAPI DWORD WINAPI lpc_XUserMuteListQuery(DWORD user, XUID xuid, BOOL* on) {
    DWORD r = Emulating() ? emu::MuteListQuery(user, xuid, on) : Dummy(5314, user, Lo(xuid), Hi(xuid), on);
    CALLLOG(5314, r, "user %lu xuid %016llx -> %d", user, xuid, on ? *on : -1);
    return r;
}
XAPI DWORD WINAPI lpc_XInviteGetAcceptedInfo(DWORD user, XINVITE_INFO* info) {
    DWORD r = Emulating() ? emu::InviteGetAcceptedInfo(user, info) : Dummy(5315, user, info);
    CALLLOG(5315, r, "user %lu -> inviter %016llx host %s", user, info && !r ? info->xuidInviter : 0ULL,
            info && !r ? XnStr(&info->hostInfo.hostAddress).c_str() : "-");
    return r;
}
XAPI DWORD WINAPI lpc_XOnlineGetNatType() {
    DWORD r = Emulating() ? XONLINE_NAT_OPEN : Dummy(5324);
    CALLLOG(5324, r, "");
    return r;
}

// ============================== sessions ==============================
#define H_OURS(h) (Emulating() && emu::IsOurHandle(h))
XAPI DWORD WINAPI lpc_XSessionCreate(DWORD flags, DWORD user, DWORD pub, DWORD priv, ULONGLONG* nonce,
                                     XSESSION_INFO* info, XOVERLAPPED* ov, HANDLE* ph) {
    DWORD r = Emulating() ? emu::SessionCreate(flags, user, pub, priv, nonce, info, ov, ph)
                          : Dummy(5300, flags, user, pub, priv, nonce, info, ov, ph);
    CALLLOG(5300, r, "flags 0x%lx user %lu slots %lu+%lu ov %p -> h %p kid %s host %s", flags, user, pub, priv, ov,
            ph ? *ph : nullptr, info ? KidStr(&info->sessionID).c_str() : "-",
            info ? XnStr(&info->hostAddress).c_str() : "-");
    return r;
}
XAPI DWORD WINAPI lpc_XSessionWriteStats(HANDLE h, XUID xuid, DWORD nviews, const void* views, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionWriteStats(h, ov) : Dummy(5317, h, Lo(xuid), Hi(xuid), nviews, views, ov);
    CALLLOG(5317, r, "h %p xuid %016llx views %lu", h, xuid, nviews);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionStart(HANDLE h, DWORD flags, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionStart(h, flags, ov) : Dummy(5318, h, flags, ov);
    CALLLOG(5318, r, "h %p flags 0x%lx ov %p", h, flags, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionSearchEx(DWORD proc, DWORD user, DWORD numResults, DWORD numUsers, WORD numProps,
                                       WORD numCtx, const XUSER_PROPERTY* props, const XUSER_CONTEXT* ctx, DWORD* pcb,
                                       XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? emu::SessionSearchEx(proc, user, numResults, numProps, numCtx, props, ctx, pcb, res, ov)
                          : Dummy(5319, proc, user, numResults, numUsers, numProps, numCtx, props, ctx, pcb, res, ov);
    std::string c;
    for (int i = 0; ctx && i < numCtx && i < 8; i++)
        c += " c" + std::to_string(ctx[i].dwContextId) + "=" + std::to_string(ctx[i].dwValue);
    for (int i = 0; props && i < numProps && i < 8; i++)
        c += " p" + std::to_string(props[i].dwPropertyId) + "=" + std::to_string(props[i].value.nData);
    CALLLOG(5319, r, "proc %lu user %lu max %lu users %lu%s cb %lu ov %p", proc, user, numResults, numUsers, c.c_str(),
            pcb ? *pcb : 0, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionSearchByID(XNKID kid, DWORD user, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res,
                                         XOVERLAPPED* ov) {
    const uint32_t* k = (const uint32_t*)kid.ab;
    DWORD r = Emulating() ? emu::SessionSearchByID(kid, user, pcb, res, ov) : Dummy(5320, k[0], k[1], user, pcb, res, ov);
    CALLLOG(5320, r, "kid %s user %lu cb %lu ov %p", KidStr(&kid).c_str(), user, pcb ? *pcb : 0, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionModify(HANDLE h, DWORD flags, DWORD pub, DWORD priv, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionModify(h, flags, pub, priv, ov) : Dummy(5322, h, flags, pub, priv, ov);
    CALLLOG(5322, r, "h %p flags 0x%lx slots %lu+%lu", h, flags, pub, priv);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionMigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionMigrateHost(h, user, info, ov) : Dummy(5323, h, user, info, ov);
    CALLLOG(5323, r, "h %p user 0x%lx -> host %s", h, user, info ? XnStr(&info->hostAddress).c_str() : "-");
    return r;
}
XAPI DWORD WINAPI lpc_XSessionLeaveLocal(HANDLE h, DWORD n, const DWORD* users, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionLeaveLocal(h, n, users, ov) : Dummy(5325, h, n, users, ov);
    CALLLOG(5325, r, "h %p n %lu", h, n);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionJoinRemote(HANDLE h, DWORD n, const XUID* xuids, const BOOL* priv, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionJoinRemote(h, n, xuids, priv, ov) : Dummy(5326, h, n, xuids, priv, ov);
    CALLLOG(5326, r, "h %p n %lu first %016llx", h, n, n && xuids ? xuids[0] : 0ULL);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionJoinLocal(HANDLE h, DWORD n, const DWORD* users, const BOOL* priv, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionJoinLocal(h, n, users, priv, ov) : Dummy(5327, h, n, users, priv, ov);
    CALLLOG(5327, r, "h %p n %lu", h, n);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionDelete(HANDLE h, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionDelete(h, ov) : Dummy(5330, h, ov);
    CALLLOG(5330, r, "h %p ov %p", h, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionEnd(HANDLE h, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionEnd(h, ov) : Dummy(5332, h, ov);
    CALLLOG(5332, r, "h %p ov %p", h, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionArbitrationRegister(HANDLE h, DWORD flags, ULONGLONG nonce, DWORD* pcb,
                                                  XSESSION_REGISTRATION_RESULTS* res, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionArbitrationRegister(h, flags, nonce, pcb, res, ov)
                        : Dummy(5333, h, flags, Lo(nonce), Hi(nonce), pcb, res, ov);
    CALLLOG(5333, r, "h %p flags 0x%lx nonce %016llx cb %lu", h, flags, nonce, pcb ? *pcb : 0);
    return r;
}
XAPI DWORD WINAPI lpc_XSessionLeaveRemote(HANDLE h, DWORD n, const XUID* xuids, XOVERLAPPED* ov) {
    DWORD r = H_OURS(h) ? emu::SessionLeaveRemote(h, n, xuids, ov) : Dummy(5336, h, n, xuids, ov);
    CALLLOG(5336, r, "h %p n %lu first %016llx", h, n, n && xuids ? xuids[0] : 0ULL);
    return r;
}

// ============================== online extras (storage, stats, achievements) ==============================
// Once LP2 thinks it is signed in to "Live" (Backend=Local/Steam), sPlanetNetwork starts title-storage downloads and
// ranking reads. The dummy answers four of these with a fatal "Unkown Function" message box (5304, 5307, 5308,
// 5344) and fakes success without data for the others. Ours, when emulating: a clean "file not found" for downloads
// (as Live reports a missing title-storage file), success for uploads/deletes/achievements (data discarded), empty
// enumerations, and a clean failure for stats/ranking reads. Async calls complete through the overlapped.
static DWORD Finish(XOVERLAPPED* ov, DWORD status, DWORD result = 0, DWORD ext = 0) {
    if (!ov) return status;
    emu::Complete(ov, status, result, ext);
    return ERROR_IO_PENDING;
}
static const DWORD kNotFoundHr = 0x80070002;  // HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), in dwExtendedError

XAPI DWORD WINAPI lpc_XUserWriteAchievements(DWORD n, const void* ach, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? Finish(ov, 0) : Dummy(5278, n, ach, ov);
    CALLLOG(5278, r, "n %lu ov %p", n, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XUserReadStats(DWORD title, DWORD nx, const XUID* xuids, DWORD ns, const void* specs, DWORD* pcb,
                                     void* res, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? Finish(ov, ERROR_FUNCTION_FAILED) : Dummy(5281, title, nx, xuids, ns, specs, pcb, res, ov);
    CALLLOG(5281, r, "title 0x%lx xuids %lu specs %lu cb %lu ov %p", title, nx, ns, pcb ? *pcb : 0, ov);
    return r;
}
XAPI DWORD WINAPI lpc_XUserCreateStatsEnumeratorByRank(DWORD title, DWORD start, DWORD rows, DWORD ns, const void* specs,
                                                       DWORD* pcb, HANDLE* ph) {
    DWORD r;
    if (Emulating()) { if (ph) *ph = INVALID_HANDLE_VALUE; if (pcb) *pcb = 0; r = ERROR_FUNCTION_FAILED; }
    else r = Dummy(5284, title, start, rows, ns, specs, pcb, ph);
    CALLLOG(5284, r, "title 0x%lx start %lu rows %lu", title, start, rows);
    return r;
}
XAPI DWORD WINAPI lpc_XStorageUploadFromMemoryGetProgress(XOVERLAPPED* ov, DWORD* pct, ULONGLONG* num, ULONGLONG* den) {
    DWORD r;
    if (Emulating()) { if (pct) *pct = 100; if (num) *num = 1; if (den) *den = 1; r = 0; }
    else r = Dummy(5304, ov, pct, num, den);
    CALLLOG(5304, r, "ov %p", ov);
    return r;
}
XAPI DWORD WINAPI lpc_XStorageUploadFromMemory(DWORD user, LPCWSTR path, DWORD cb, const BYTE* buf, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? Finish(ov, 0) : Dummy(5305, user, path, cb, buf, ov);
    CALLLOG(5305, r, "user %lu path '%ls' cb %lu (discarded)", user, path ? path : L"", cb);
    return r;
}
struct XSTORAGE_ENUMERATE_RESULTS_ { DWORD dwTotalNumItems, dwNumItemsReturned; void* pItems; };
XAPI DWORD WINAPI lpc_XStorageEnumerate(DWORD user, LPCWSTR folder, DWORD start, DWORD max, DWORD cb, void* res,
                                        XOVERLAPPED* ov) {
    DWORD r;
    if (Emulating()) {
        if (res && cb >= sizeof(XSTORAGE_ENUMERATE_RESULTS_)) memset(res, 0, sizeof(XSTORAGE_ENUMERATE_RESULTS_));
        r = Finish(ov, 0);
    } else {
        r = Dummy(5306, user, folder, start, max, cb, res, ov);
    }
    CALLLOG(5306, r, "user %lu folder '%ls' max %lu -> 0 items", user, folder ? folder : L"", max);
    return r;
}
XAPI DWORD WINAPI lpc_XStorageDownloadToMemoryGetProgress(XOVERLAPPED* ov, DWORD* pct, ULONGLONG* num, ULONGLONG* den) {
    DWORD r;
    if (Emulating()) { if (pct) *pct = 100; if (num) *num = 0; if (den) *den = 0; r = 0; }
    else r = Dummy(5307, ov, pct, num, den);
    CALLLOG(5307, r, "ov %p", ov);
    return r;
}
XAPI DWORD WINAPI lpc_XStorageDelete(DWORD user, LPCWSTR path, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? Finish(ov, 0) : Dummy(5308, user, path, ov);
    CALLLOG(5308, r, "user %lu path '%ls'", user, path ? path : L"");
    return r;
}
static DWORD BuildPath(LPCWSTR what, DWORD facility, LPCWSTR item, WCHAR* out, DWORD* pcch) {
    if (!pcch) return ERROR_INVALID_PARAMETER;
    WCHAR p[260];
    int n = _snwprintf_s(p, _TRUNCATE, L"lpc:/%s/%lu/%s", what, facility, item ? item : L"");
    if (n < 0) n = (int)wcslen(p);
    if (!out || *pcch < (DWORD)n + 1) { *pcch = n + 1; return ERROR_INSUFFICIENT_BUFFER; }
    wcscpy_s(out, *pcch, p);
    *pcch = n + 1;
    return 0;
}
XAPI DWORD WINAPI lpc_XStorageBuildServerPathByXuid(XUID xuid, DWORD facility, const void* info, DWORD infoSize,
                                                    LPCWSTR item, WCHAR* out, DWORD* pcch) {
    DWORD r = Emulating() ? BuildPath(L"user", facility, item, out, pcch)
                          : Dummy(5309, Lo(xuid), Hi(xuid), facility, info, infoSize, item, out, pcch);
    CALLLOG(5309, r, "xuid %016llx facility %lu item '%ls'", xuid, facility, item ? item : L"");
    return r;
}
XAPI DWORD WINAPI lpc_XStorageBuildServerPath(DWORD user, DWORD facility, const void* info, DWORD infoSize, LPCWSTR item,
                                              WCHAR* out, DWORD* pcch) {
    DWORD r = Emulating() ? BuildPath(L"title", facility, item, out, pcch)
                          : Dummy(5344, user, facility, info, infoSize, item, out, pcch);
    CALLLOG(5344, r, "user %lu facility %lu item '%ls'", user, facility, item ? item : L"");
    return r;
}
XAPI DWORD WINAPI lpc_XStorageDownloadToMemory(DWORD user, LPCWSTR path, DWORD cb, BYTE* buf, DWORD cbRes, void* res,
                                               XOVERLAPPED* ov) {
    DWORD r;
    if (Emulating()) {
        if (res && cbRes) memset(res, 0, cbRes);
        r = Finish(ov, ERROR_FUNCTION_FAILED, 0, kNotFoundHr);
    } else {
        r = Dummy(5345, user, path, cb, buf, cbRes, res, ov);
    }
    CALLLOG(5345, r, "user %lu path '%ls' cb %lu -> not found", user, path ? path : L"", cb);
    return r;
}
XAPI DWORD WINAPI lpc_XUserEstimateRankForRating(DWORD n, const void* req, DWORD cb, void* res, XOVERLAPPED* ov) {
    DWORD r = Emulating() ? Finish(ov, ERROR_FUNCTION_FAILED) : Dummy(5346, n, req, cb, res, ov);
    CALLLOG(5346, r, "n %lu", n);
    return r;
}
