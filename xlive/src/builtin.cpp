// Built-in offline layer (Kit, 2026-12-04): what xlive_dummy.dll answered, done by us, for a game folder WITHOUT the
// community dummy (the tester kit: the dummy is third-party with no licence, so it is never shipped).
//
// DummyProc(ord) (main.cpp) returns these when xlive_dummy.dll is not in the game folder; the forwarded ordinals
// (forwards.inc thunks) and the wrappers' Dummy(...) calls then land here. Behaviour = the dummy's, checked against
// its exports (offline profile "signed in locally", sockets straight to Winsock, sessions / Live / marketplace calls
// answer "nothing there"), written from the public XDK prototypes. Stack sizes follow the XDK (gen_def.TABLE), which
// is what LP2 pushes. Two differences on purpose:
//   - the four storage calls the dummy answers with a fatal "Unkown Function" message box fail cleanly here;
//   - the profile name is [Net] ProfileName (default "LPC"), not "Player1": LP2 keeps its save in
//     Documents\CAPCOM\LOST PLANET 2\<name>\, so a tester's own LP2 save (any other xlive) is never touched.
#include "common.h"
#include <mutex>
#include <vector>
#include <cstdio>

namespace {

// ---- constant answers: K<n>(R) pops n dwords and returns R ----
template <DWORD R> DWORD WINAPI K0() { return R; }
template <DWORD R> DWORD WINAPI K1(DWORD) { return R; }
template <DWORD R> DWORD WINAPI K2(DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K3(DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K4(DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K5(DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K6(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K7(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K8(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K9(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K10(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K11(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K12(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }
template <DWORD R> DWORD WINAPI K15(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return R; }

const DWORD kIoPendingHr = 0x800703E5;
const DWORD kInvalidHandle = 0xFFFFFFFF;

void CompleteOv(XOVERLAPPED* ov, DWORD status, DWORD result) {
    if (!ov) return;
    ov->InternalLow = status;
    ov->InternalHigh = result;
    ov->dwExtendedError = status;
    if (ov->hEvent) SetEvent(ov->hEvent);
    if (ov->pCompletionRoutine) ov->pCompletionRoutine(status, result, ov);
}

// ---- the offline user ----
XUSER_SIGNIN_INFO g_user;
bool g_userReady;
void UserInit() {
    if (g_userReady) return;
    g_userReady = true;
    memset(&g_user, 0, sizeof(g_user));
    g_user.xuid = 0xE000000014DA14DAull;          // the dummy's offline XUID
    g_user.UserSigninState = eXUserSigninState_SignedInLocally;
    g_user.dwSponsorUserIndex = XUSER_INDEX_NONE;
    wchar_t w[64];
    GetPrivateProfileStringW(L"Net", L"ProfileName", L"LPC", w, 64, (g_gameDir + L"\\LPCNet.ini").c_str());
    WideCharToMultiByte(CP_ACP, 0, w, -1, g_user.szUserName, XUSER_NAME_SIZE, nullptr, nullptr);
    g_user.szUserName[XUSER_NAME_SIZE - 1] = 0;
    if (!g_user.szUserName[0]) strcpy_s(g_user.szUserName, "LPC");
}

// ---- notifications: one queue, listeners are manual-reset events with an area mask ----
struct Notif { DWORD id; ULONG_PTR param; ULONGLONG area; };
struct Listener { HANDLE ev; ULONGLONG areas; };
std::mutex g_nm;
std::vector<Notif> g_notifs;
std::vector<Listener> g_listeners;
ULONGLONG AreaOf(DWORD id) { return 1ull << ((id >> 25) & 0x3F); }   // XNID: area in bits 25..
void Post(DWORD id, ULONG_PTR param) {
    std::lock_guard<std::mutex> l(g_nm);
    g_notifs.push_back({id, param, AreaOf(id)});
    for (auto& li : g_listeners) if (li.areas & AreaOf(id)) SetEvent(li.ev);
}

// ---- 1..84: Winsock, as the dummy (VDP = plain UDP) ----
int WINAPI bWSAStartup(WORD v, LPWSADATA d) { return WSAStartup(v, d); }
int WINAPI bWSACleanup() { return WSACleanup(); }
SOCKET WINAPI bSocketCreate(int af, int type, int proto) {
    if (type == 0) type = proto == 0 || proto == IPPROTO_TCP ? SOCK_STREAM : SOCK_DGRAM;
    if (proto == 0) proto = type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP;
    if (proto == 254) proto = IPPROTO_UDP;  // IPPROTO_VDP
    return socket(af, type, proto);
}
int WINAPI bSocketClose(SOCKET s) { return closesocket(s); }
int WINAPI bSocketShutdown(SOCKET s, int how) { return shutdown(s, how); }
int WINAPI bSocketIoctl(SOCKET s, long c, u_long* a) { return ioctlsocket(s, c, a); }
int WINAPI bSetSockOpt(SOCKET s, int l, int n, const char* v, int len) { return setsockopt(s, l, n, v, len); }
int WINAPI bGetSockOpt(SOCKET s, int l, int n, char* v, int* len) { return getsockopt(s, l, n, v, len); }
int WINAPI bGetSockName(SOCKET s, sockaddr* a, int* l) { return getsockname(s, a, l); }
int WINAPI bGetPeerName(SOCKET s, sockaddr* a, int* l) { return getpeername(s, a, l); }
int WINAPI bBind(SOCKET s, const sockaddr* a, int l) { return bind(s, a, l); }
int WINAPI bConnect(SOCKET s, const sockaddr* a, int l) { return connect(s, a, l); }
int WINAPI bListen(SOCKET s, int b) { return listen(s, b); }
SOCKET WINAPI bAccept(SOCKET s, sockaddr* a, int* l) { return accept(s, a, l); }
int WINAPI bSelect(int n, fd_set* r, fd_set* w, fd_set* e, const timeval* t) { return select(n, r, w, e, t); }
int WINAPI bRecv(SOCKET s, char* b, int l, int f) { return recv(s, b, l, f); }
int WINAPI bRecvFrom(SOCKET s, char* b, int l, int f, sockaddr* a, int* al) { return recvfrom(s, b, l, f, a, al); }
int WINAPI bSend(SOCKET s, const char* b, int l, int f) { return send(s, b, l, f); }
int WINAPI bSendTo(SOCKET s, const char* b, int l, int f, const sockaddr* a, int al) { return sendto(s, b, l, f, a, al); }
int WINAPI bWSASendTo(SOCKET s, LPWSABUF b, DWORD n, LPDWORD sent, DWORD f, const sockaddr* a, int al,
                      LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr) { return WSASendTo(s, b, n, sent, f, a, al, ov, cr); }
ULONG WINAPI bInetAddr(const char* s) { return inet_addr(s); }
int WINAPI bWSAGetLastError() { return WSAGetLastError(); }
int WINAPI bFDIsSet(SOCKET s, fd_set* set) { return __WSAFDIsSet(s, set); }
WORD WINAPI bSwap16(WORD v) { return (WORD)((v >> 8) | (v << 8)); }
int WINAPI bNetRandom(BYTE* p, UINT n) { for (UINT i = 0; i < n; i++) p[i] = (BYTE)rand(); return 0; }
int WINAPI bXnAddrToInAddr(const XNADDR*, const XNKID*, IN_ADDR* ina) { if (ina) ina->s_addr = 0; return 0; }
int WINAPI bInAddrToXnAddr(IN_ADDR, XNADDR* x, XNKID* k) { if (x) memset(x, 0, sizeof(*x)); if (k) memset(k, 0, sizeof(*k)); return 0; }
int WINAPI bInAddrToString(IN_ADDR ina, char* s, int n) { if (s && n > 0) { const char* t = inet_ntoa(ina); strncpy_s(s, n, t ? t : "", _TRUNCATE); } return 0; }
int WINAPI bDnsLookup(const char*, HANDLE, void** pp) { if (pp) *pp = nullptr; return 1; }
DWORD WINAPI bGetTitleXnAddr(XNADDR* x) {   // the dummy's placeholder address; "none" = no network identity
    if (x) {
        memset(x, 0, sizeof(*x));
        x->ina.s_addr = htonl(0x00EDBEEF);
        x->inaOnline.s_addr = htonl(0x00EDBEEF);
        x->wPortOnline = htons(0xFFFF);
        BYTE mac[6] = {0xEF, 0xBE, 0xED, 0x00, 0x12, 0x15};
        memcpy(x->abEnet, mac, 6);
        x->abOnline[0] = 0xEF; x->abOnline[1] = 0xBE; x->abOnline[2] = 0xED;
    }
    return XNET_GET_XNADDR_NONE;
}
int WINAPI bGetSystemLinkPort(WORD* p) { if (p) *p = 0x0C02; return 0; }
DWORD WINAPI bGetOpt(DWORD, BYTE*, DWORD*) { return WSAEINVAL; }

// ---- 651, 1082, 1083: notifications and overlapped ----
BOOL WINAPI bNotifyGetNext(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) {
    if (!h || h == INVALID_HANDLE_VALUE || !id) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *id = 0;
    if (param) *param = 0;
    std::lock_guard<std::mutex> l(g_nm);
    ULONGLONG areas = 0;
    for (auto& li : g_listeners) if (li.ev == h) areas = li.areas;
    for (size_t i = 0; i < g_notifs.size(); i++) {
        if (!(g_notifs[i].area & areas) || (filter && g_notifs[i].id != filter)) continue;
        *id = g_notifs[i].id;
        if (param) *param = g_notifs[i].param;
        g_notifs.erase(g_notifs.begin() + i);
        return TRUE;
    }
    ResetEvent(h);
    return FALSE;
}
HANDLE WINAPI bNotifyCreateListener(ULONGLONG areas) {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::lock_guard<std::mutex> l(g_nm);
    g_listeners.push_back({ev, areas});
    for (auto& n : g_notifs) if (n.area & areas) { SetEvent(ev); break; }
    return ev;
}
DWORD WINAPI bGetOverlappedExtendedError(XOVERLAPPED* ov) {
    if (!ov) return GetLastError();
    if (ov->InternalLow == ERROR_IO_PENDING || ov->InternalLow == ERROR_IO_INCOMPLETE) return ERROR_IO_INCOMPLETE;
    return ov->dwExtendedError;
}
DWORD WINAPI bGetOverlappedResult(XOVERLAPPED* ov, DWORD* res, BOOL wait) {
    if (!ov) return ERROR_INVALID_PARAMETER;
    if (wait && ov->hEvent) WaitForSingleObject(ov->hEvent, INFINITE);
    else if (ov->InternalLow == ERROR_IO_PENDING || ov->InternalLow == ERROR_IO_INCOMPLETE) return ERROR_IO_INCOMPLETE;
    if (res) *res = (DWORD)ov->InternalHigh;
    return (DWORD)ov->InternalLow;
}

// ---- 5000..: XLive core ----
DWORD WINAPI bLiveInitialize(void*) {
    UserInit();
    Post(0x0000000A, 1);   // XN_SYS_SIGNINCHANGED, user 0 signed in (the dummy queues the same)
    Logf("built-in offline layer: no xlive_dummy.dll, profile '%s' signed in locally", g_user.szUserName);
    return 0;
}
DWORD WINAPI bLiveInitializeEx(void* p, DWORD) { return bLiveInitialize(p); }
DWORD WINAPI bLiveUninitialize() { return 0; }

struct PBuf { DWORD size; BYTE data[1]; };
DWORD WINAPI bPBufAlloc(DWORD n, PBuf** pp) {
    PBuf* b = (PBuf*)malloc(n + 16);
    if (pp) *pp = b;
    if (!b) return ERROR_NOT_ENOUGH_MEMORY;
    b->size = n;
    return 0;
}
DWORD WINAPI bPBufFree(PBuf* b) { free(b); return 0; }
DWORD WINAPI bPBufGetByte(PBuf* b, DWORD o, BYTE* v) { if (!b || !v || b->size < o + 1) return ERROR_INVALID_PARAMETER; *v = b->data[o]; return 0; }
DWORD WINAPI bPBufSetByte(PBuf* b, DWORD o, BYTE v) { if (!b || b->size < o + 1) return ERROR_INVALID_PARAMETER; b->data[o] = v; return 0; }
DWORD WINAPI bPBufGetDword(PBuf* b, DWORD o, DWORD* v) { if (!b || !v || b->size < o + 4) return ERROR_INVALID_PARAMETER; memcpy(v, b->data + o, 4); return 0; }
DWORD WINAPI bPBufSetDword(PBuf* b, DWORD o, DWORD v) { if (!b || b->size < o + 4) return ERROR_INVALID_PARAMETER; memcpy(b->data + o, &v, 4); return 0; }
DWORD WINAPI bPBufGetArray(PBuf* b, DWORD o, BYTE* v, DWORD n) { if (!b || !v || o + n > b->size) return ERROR_INVALID_PARAMETER; memcpy(v, b->data + o, n); return 0; }
DWORD WINAPI bPBufSetArray(PBuf* b, DWORD o, const BYTE* v, DWORD n) { if (!b || !v || o + n > b->size) return ERROR_INVALID_PARAMETER; memcpy(b->data + o, v, n); return 0; }
DWORD WINAPI bSetDebugLevel(DWORD, DWORD* old) { if (old) *old = 0; return 0; }
DWORD WINAPI bProtectData(const BYTE* in, DWORD n, BYTE* out, DWORD* outLen, HANDLE) {   // no protection, a copy
    if (!outLen) return E_INVALIDARG;
    if (!out || *outLen < n) { *outLen = n; return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER); }
    memcpy(out, in, n);
    *outLen = n;
    return 0;
}
DWORD WINAPI bCreateProtectedDataContext(DWORD*, HANDLE* h) { if (h) *h = (HANDLE)1; return 0; }
DWORD WINAPI bProtectedCreateFile(HANDLE, const wchar_t*, DWORD, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD,
                                  HANDLE* out) { if (out) *out = INVALID_HANDLE_VALUE; return 1; }
DWORD WINAPI bContentCreateAccessHandle(DWORD, void*, DWORD, HANDLE, DWORD, HANDLE* out, void*) {
    if (out) *out = INVALID_HANDLE_VALUE;
    return E_OUTOFMEMORY;
}
DWORD WINAPI bContentGetPath(DWORD, void*, wchar_t* path, DWORD* len) { if (len) *len = 0; if (path) *path = 0; return 0; }
DWORD WINAPI bContentCreateEnumerator(DWORD, void*, DWORD*, HANDLE* out) { if (out) *out = INVALID_HANDLE_VALUE; return 1; }
DWORD WINAPI bEnumerate(HANDLE, void*, DWORD, DWORD* items, XOVERLAPPED*) { if (items) *items = 0; return ERROR_NO_MORE_FILES; }

// ---- voice: an engine with no headsets ----
struct Xhv;
typedef void* VT;
struct Xhv { VT* vt; LONG refs; };
ULONG WINAPI hvAddRef(Xhv* t) { return InterlockedIncrement(&t->refs); }
ULONG WINAPI hvRelease(Xhv* t) { LONG n = InterlockedDecrement(&t->refs); if (!n) delete t; return n; }
HRESULT WINAPI hvLock(Xhv*, DWORD) { return 0; }
HRESULT WINAPI hvModes(Xhv*, DWORD, const DWORD*, DWORD) { return 0; }
HRESULT WINAPI hvRemoteModes(Xhv*, ULONGLONG, const DWORD*, DWORD) { return 0; }
HRESULT WINAPI hvOne(Xhv*, DWORD) { return 0; }
HRESULT WINAPI hvRegRemote(Xhv*, ULONGLONG, void*, void*, void*) { return 0; }
HRESULT WINAPI hvUnregRemote(Xhv*, ULONGLONG) { return 0; }
HRESULT WINAPI hvGetRemote(Xhv*, DWORD* n, ULONGLONG*) { if (n) *n = 0; return 0; }
BOOL WINAPI hvIs(Xhv*, DWORD) { return FALSE; }
BOOL WINAPI hvIsRemote(Xhv*, ULONGLONG) { return FALSE; }
DWORD WINAPI hvReady(Xhv*) { return 0; }
HRESULT WINAPI hvGetLocal(Xhv*, DWORD, BYTE*, DWORD* size, DWORD* packets) {
    if (size) *size = 0;
    if (packets) *packets = 0;
    return E_PENDING;
}
HRESULT WINAPI hvPriority(Xhv*, ULONGLONG, DWORD, DWORD) { return 0; }
HRESULT WINAPI hvSubmit(Xhv*, ULONGLONG, const BYTE*, DWORD*) { return 0; }
VT g_hvVt[] = {(VT)hvAddRef, (VT)hvRelease, (VT)hvLock, (VT)hvModes, (VT)hvModes, (VT)hvRemoteModes, (VT)hvRemoteModes,
               (VT)hvOne, (VT)hvOne, (VT)hvOne, (VT)hvRegRemote, (VT)hvUnregRemote, (VT)hvGetRemote, (VT)hvIs, (VT)hvIs,
               (VT)hvIsRemote, (VT)hvReady, (VT)hvGetLocal, (VT)hvPriority, (VT)hvSubmit};   // IXHV2Engine order
HRESULT WINAPI bHvCreateEngine(void*, HANDLE*, Xhv** out) {
    if (!out) return E_INVALIDARG;
    *out = new Xhv{g_hvVt, 1};
    return 0;
}

// ---- 5206..: UI ----
DWORD WINAPI bKeyboardUI(DWORD, DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR out, DWORD cch, XOVERLAPPED* ov) {
    if (!ov) return ERROR_INVALID_PARAMETER;
    if (out && cch) memset(out, 0, cch * sizeof(wchar_t));
    CompleteOv(ov, 0, 0);
    return ERROR_IO_PENDING;
}

// ---- 5230..: locator (server lists): nothing there ----
DWORD WINAPI bLocatorAdvertise(DWORD, DWORD, XNKID, XNKEY, DWORD, DWORD, DWORD, DWORD, DWORD, XUSER_PROPERTY*,
                               XOVERLAPPED* ov) { if (!ov) return 0; CompleteOv(ov, 0, 0); return kIoPendingHr; }
DWORD WINAPI bLocatorUnAdvertise(DWORD, XOVERLAPPED* ov) { if (!ov) return 0; CompleteOv(ov, 0, 0); return kIoPendingHr; }
DWORD WINAPI bLocatorInit(void*, HANDLE* h) { if (h) *h = nullptr; return 0; }
DWORD WINAPI bLocatorCreateKey(XNKID* kid, XNKEY* key) {
    if (kid) memset(kid->ab, 'K', 8);
    if (key) memset(key->ab, 0xBB, 16);
    return 0;
}

// ---- 5260..: users ----
DWORD WINAPI bUserGetXuid(DWORD, XUID* x) { UserInit(); if (x) *x = g_user.xuid; return 0; }
DWORD WINAPI bUserGetSigninState(DWORD user) { return user == 0 ? eXUserSigninState_SignedInLocally : eXUserSigninState_NotSignedIn; }
DWORD WINAPI bUserGetName(DWORD, char* name, DWORD cch) {
    UserInit();
    if (name && cch) strncpy_s(name, cch, g_user.szUserName, _TRUNCATE);
    return 0;
}
DWORD WINAPI bUserCheckPrivilege(DWORD, DWORD, BOOL* r) { if (r) *r = FALSE; return ERROR_NOT_LOGGED_ON; }
DWORD WINAPI bUserGetSigninInfo(DWORD, DWORD flags, XUSER_SIGNIN_INFO* si) {
    UserInit();
    if (!si) return ERROR_INVALID_PARAMETER;
    *si = g_user;
    if (flags == XUSER_GET_SIGNIN_INFO_ONLINE_XUID_ONLY) si->xuid = 0;
    return 0;
}
DWORD WINAPI bUserReadStats(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD* size, void** res, XOVERLAPPED*) {
    if (size) *size = 4;
    if (res) *res = nullptr;
    return 0;
}
DWORD WINAPI bEnumNone2(DWORD* size, HANDLE* h) { if (size) *size = 0; if (h) *h = INVALID_HANDLE_VALUE; return 1; }
DWORD WINAPI bAchEnum(DWORD, DWORD, XUID, DWORD, DWORD, DWORD, DWORD* size, HANDLE* h) { return bEnumNone2(size, h); }
DWORD WINAPI bStatsByRank(DWORD, DWORD, DWORD, DWORD, void*, DWORD* size, HANDLE* h) { return bEnumNone2(size, h); }
DWORD WINAPI bStatsByXuid(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD* size, HANDLE* h) { if (h) *h = INVALID_HANDLE_VALUE; if (size) *size = 0; return 1; }
DWORD WINAPI bUserGetContext(DWORD, void*, XOVERLAPPED*) { return ERROR_INVALID_PARAMETER; }
DWORD WINAPI bStringVerify(DWORD, DWORD, DWORD, DWORD, DWORD, WORD* res, XOVERLAPPED*) { if (res) *res = 0; return 0; }
DWORD WINAPI bFriendsEnum(DWORD, DWORD, DWORD, DWORD* size, HANDLE* h) { if (size) *size = 0; if (h) *h = INVALID_HANDLE_VALUE; return 0; }
DWORD WINAPI bMuteListQuery(DWORD, XUID, BOOL* muted) { if (muted) *muted = FALSE; return 0; }
DWORD WINAPI bSearchByID(XNKID, DWORD, DWORD* size, void*, XOVERLAPPED*) { if (size) *size = 0; return 0; }
DWORD WINAPI bStorageFail16(DWORD, DWORD, DWORD, DWORD) { return ERROR_FUNCTION_FAILED; }
DWORD WINAPI bStorageFail12(DWORD, DWORD, DWORD) { return ERROR_FUNCTION_FAILED; }
DWORD WINAPI bStorageFail28(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return ERROR_FUNCTION_FAILED; }

// ---- profile settings: only the three title-specific blobs are stored, as files (the dummy's layout) ----
struct XUSER_PROFILE_SETTING { DWORD source; DWORD pad; union { DWORD dwUserIndex; XUID xuid; } user; DWORD dwSettingId;
                               DWORD pad2; XUSER_DATA data; };
static_assert(sizeof(XUSER_PROFILE_SETTING) == 40, "XUSER_PROFILE_SETTING");
struct XUSER_READ_PROFILE_SETTING_RESULT { DWORD dwSettingsLen; XUSER_PROFILE_SETTING* pSettings; };
bool TitleSpecific(DWORD id) { return (id & 0x3FFF) >= 0x3FFD; }
std::wstring TitleFile(DWORD id) {   // "ProflieSetting" (sic) = the dummy's folder name, in the game folder
    wchar_t b[64];
    swprintf_s(b, L"\\ProflieSetting\\title_specific%u.bin", 0x4000 - (id & 0x3FFF));
    return g_gameDir + b;
}
DWORD WINAPI bReadProfile(DWORD, DWORD user, DWORD n, const DWORD* ids, DWORD* size, XUSER_READ_PROFILE_SETTING_RESULT* res,
                          XOVERLAPPED*) {
    if (!size || (n && !ids)) return ERROR_INVALID_PARAMETER;
    DWORD extra = 0;
    for (DWORD i = 0; i < n; i++) {
        BYTE t = (BYTE)(ids[i] >> 28);
        if (t == XUSER_DATA_TYPE_UNICODE || t == XUSER_DATA_TYPE_BINARY) extra += (ids[i] >> 16) & 0xFFF;
    }
    DWORD need = sizeof(XUSER_READ_PROFILE_SETTING_RESULT) + n * sizeof(XUSER_PROFILE_SETTING) + extra;
    if (!res || *size < need) { *size = need; return ERROR_INSUFFICIENT_BUFFER; }
    *size = need;
    memset(res, 0, need);
    res->dwSettingsLen = n;
    res->pSettings = (XUSER_PROFILE_SETTING*)(res + 1);
    BYTE* data = (BYTE*)(res->pSettings + n);
    for (DWORD i = 0; i < n; i++) {
        XUSER_PROFILE_SETTING& s = res->pSettings[i];
        DWORD id = ids[i], cb = (id >> 16) & 0xFFF;
        BYTE t = (BYTE)(id >> 28);
        if (t == 0xF) t = XUSER_DATA_TYPE_NULL;
        s.user.dwUserIndex = user;
        s.dwSettingId = id;
        if (!TitleSpecific(id)) {
            s.source = 1;   // XSOURCE_DEFAULT, value 0
            s.data.type = t;
            if (t == XUSER_DATA_TYPE_UNICODE) { s.data.string.cbData = 2; s.data.string.pwszData = (LPWSTR)data; data += cb; }
            if (t == XUSER_DATA_TYPE_BINARY) { s.data.binary.cbData = cb; s.data.binary.pbData = data; data += cb; }
            continue;
        }
        s.data.type = XUSER_DATA_TYPE_NULL;
        HANDLE f = CreateFileW(TitleFile(id).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;   // XSOURCE_NO_VALUE
        DWORD got = 0;
        ReadFile(f, data, cb, &got, nullptr);
        CloseHandle(f);
        s.source = 2;   // XSOURCE_TITLE
        s.data.type = t;
        s.data.binary.cbData = got;
        s.data.binary.pbData = data;
        data += cb;
    }
    return 0;
}
DWORD WINAPI bWriteProfile(DWORD, DWORD n, const XUSER_PROFILE_SETTING* s, XOVERLAPPED*) {
    for (DWORD i = 0; i < n; i++) {
        if (!TitleSpecific(s[i].dwSettingId)) continue;
        std::wstring p = TitleFile(s[i].dwSettingId);
        CreateDirectoryW(p.substr(0, p.find_last_of(L'\\')).c_str(), nullptr);
        HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return ERROR_ACCESS_DENIED;
        DWORD put = 0;
        if (s[i].data.binary.pbData && s[i].data.binary.cbData) WriteFile(f, s[i].data.binary.pbData, s[i].data.binary.cbData, &put, nullptr);
        CloseHandle(f);
    }
    return 0;
}

struct Entry { int ord; void* fn; };
const Entry kTable[] = {
    {1, (void*)bWSAStartup}, {2, (void*)bWSACleanup}, {3, (void*)bSocketCreate}, {4, (void*)bSocketClose},
    {5, (void*)bSocketShutdown}, {6, (void*)bSocketIoctl}, {7, (void*)bSetSockOpt}, {8, (void*)bGetSockOpt},
    {9, (void*)bGetSockName}, {10, (void*)bGetPeerName}, {11, (void*)bBind}, {12, (void*)bConnect},
    {13, (void*)bListen}, {14, (void*)bAccept}, {15, (void*)bSelect}, {18, (void*)bRecv}, {20, (void*)bRecvFrom},
    {22, (void*)bSend}, {24, (void*)bSendTo}, {25, (void*)bWSASendTo}, {26, (void*)bInetAddr},
    {27, (void*)bWSAGetLastError}, {34, (void*)bFDIsSet}, {38, (void*)bSwap16}, {40, (void*)bSwap16},
    {51, (void*)K1<0>}, {52, (void*)K0<0>}, {53, (void*)bNetRandom}, {55, (void*)K2<0>}, {56, (void*)K1<0>},
    {57, (void*)bXnAddrToInAddr}, {60, (void*)bInAddrToXnAddr}, {62, (void*)bInAddrToString}, {63, (void*)K1<0>},
    {64, (void*)K2<kInvalidHandle>}, {65, (void*)K1<0>}, {66, (void*)K1<0>}, {67, (void*)bDnsLookup},
    {68, (void*)K1<0>}, {69, (void*)K5<0>}, {70, (void*)K12<0>}, {71, (void*)K3<0>}, {72, (void*)K1<0>},
    {73, (void*)bGetTitleXnAddr}, {75, (void*)K0<0>}, {76, (void*)K1<0>}, {78, (void*)bGetOpt}, {82, (void*)K2<0>},
    {83, (void*)bGetSystemLinkPort}, {84, (void*)K1<0>},
    {651, (void*)bNotifyGetNext}, {1082, (void*)bGetOverlappedExtendedError}, {1083, (void*)bGetOverlappedResult},
    {5000, (void*)bLiveInitialize}, {5001, (void*)K1<0>}, {5002, (void*)K0<0>}, {5003, (void*)bLiveUninitialize},
    {5006, (void*)K0<0>}, {5007, (void*)K1<0>}, {5008, (void*)bHvCreateEngine},
    {5016, (void*)bPBufAlloc}, {5017, (void*)bPBufFree}, {5018, (void*)bPBufGetByte}, {5019, (void*)bPBufSetByte},
    {5020, (void*)bPBufGetDword}, {5021, (void*)bPBufSetDword}, {5022, (void*)K1<E_FAIL>}, {5024, (void*)K1<E_FAIL>},
    {5030, (void*)K1<0>}, {5031, (void*)bSetDebugLevel}, {5034, (void*)bProtectData}, {5035, (void*)bProtectData},
    {5036, (void*)bCreateProtectedDataContext}, {5037, (void*)K2<0>}, {5038, (void*)K1<0>},
    {5206, (void*)K1<1>}, {5208, (void*)K4<1>}, {5209, (void*)K4<1>}, {5210, (void*)K3<1>}, {5214, (void*)K3<1>},
    {5215, (void*)K1<0>}, {5216, (void*)bKeyboardUI},
    {5230, (void*)bLocatorAdvertise}, {5231, (void*)bLocatorUnAdvertise}, {5233, (void*)K4<0x80500025>},
    {5234, (void*)K10<0x8CA>}, {5235, (void*)K8<0x8CA>}, {5236, (void*)bLocatorInit}, {5237, (void*)K1<0>},
    {5238, (void*)bLocatorCreateKey},
    {5250, (void*)K1<0>}, {5251, (void*)K1<0>}, {5252, (void*)K3<0>}, {5254, (void*)K1<0>}, {5256, (void*)bEnumerate},
    {5260, (void*)K2<0>}, {5261, (void*)bUserGetXuid}, {5262, (void*)bUserGetSigninState}, {5263, (void*)bUserGetName},
    {5264, (void*)K5<ERROR_NOT_LOGGED_ON>}, {5265, (void*)bUserCheckPrivilege}, {5266, (void*)K9<0>},
    {5267, (void*)bUserGetSigninInfo}, {5270, (void*)bNotifyCreateListener}, {5275, (void*)K1<0>},
    {5276, (void*)K4<0>}, {5277, (void*)K3<0>}, {5278, (void*)K3<0>}, {5280, (void*)bAchEnum},
    {5281, (void*)bUserReadStats}, {5284, (void*)bStatsByRank}, {5286, (void*)bStatsByXuid},
    {5289, (void*)bUserGetContext}, {5293, (void*)K5<0>}, {5294, (void*)bPBufGetArray}, {5295, (void*)bPBufSetArray},
    {5297, (void*)bLiveInitializeEx},
    {5300, (void*)K8<kInvalidHandle>}, {5303, (void*)bStringVerify}, {5304, (void*)bStorageFail16},
    {5305, (void*)K5<0>}, {5306, (void*)K7<0>}, {5307, (void*)bStorageFail16}, {5308, (void*)bStorageFail12},
    {5309, (void*)K8<0>}, {5310, (void*)K0<0>}, {5311, (void*)K0<0>}, {5312, (void*)bFriendsEnum},
    {5314, (void*)bMuteListQuery}, {5315, (void*)K2<1>}, {5316, (void*)K5<0>}, {5317, (void*)K6<0>},
    {5318, (void*)K3<0>}, {5319, (void*)K11<0>}, {5320, (void*)bSearchByID}, {5321, (void*)K10<0>},
    {5322, (void*)K5<0>}, {5323, (void*)K4<0>}, {5324, (void*)K0<1>}, {5325, (void*)K4<0>}, {5326, (void*)K5<0>},
    {5327, (void*)K5<0>}, {5328, (void*)K4<0>}, {5330, (void*)K2<0>}, {5331, (void*)bReadProfile}, {5332, (void*)K2<0>},
    {5333, (void*)K7<0>}, {5336, (void*)K4<0>}, {5337, (void*)bWriteProfile}, {5339, (void*)K9<ERROR_NOT_LOGGED_ON>},
    {5344, (void*)bStorageFail28}, {5345, (void*)K7<0>}, {5346, (void*)K5<0>}, {5348, (void*)bProtectedCreateFile},
    {5349, (void*)K3<0>}, {5350, (void*)bContentCreateAccessHandle}, {5355, (void*)bContentGetPath},
    {5360, (void*)bContentCreateEnumerator}, {5365, (void*)K5<1>}, {5367, (void*)K5<1>}, {5372, (void*)K6<1>},
    {5376, (void*)K9<0>}, {5377, (void*)K7<0>},
};

}  // namespace

void* BuiltinProc(int ord) {
    for (const Entry& e : kTable)
        if (e.ord == ord) return e.fn;
    return nullptr;
}

// Every ordinal the dummy exports must have a built-in with the XDK stack size; checked once (log) on first use.
void BuiltinSelfCheck() {
    int missing = 0;
#define ORD(o, n, b, w) if (!BuiltinProc(o)) { Logf("built-in offline layer: MISSING ordinal %d (%s)", o, n); missing++; }
#include "ordinals.inc"
#undef ORD
    Logf("built-in offline layer: %s", missing ? "incomplete (see above)" : "all ordinals present");
}
