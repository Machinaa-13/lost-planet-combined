// Link stub for a Dummy-only build (build.bat step1). Emulating() is false there, so none of this runs.
#include "emu.h"
int EmuEarlyInit() { return 0; }
namespace emu {
IPlatform* P() { return nullptr; }
void Frame() {}
IN_ADDR PeerIp(uint64_t id) { IN_ADDR a{}; return a; }
bool PeerFromIp(IN_ADDR ip, uint64_t* id) { return false; }
void SelfXnAddr(XNADDR* out) {}
void MakeXnAddr(uint64_t id, XNADDR* out) {}
bool PeerFromXnAddr(const XNADDR* x, uint64_t* id) { return false; }
XUID XuidOf(uint64_t id) { return 0; }
uint64_t PeerFromXuid(XUID x) { return 0; }
bool IsOurSocket(SOCKET s) { return false; }
SOCKET SockCreate(int af, int type, int proto) { return 0; }
int SockClose(SOCKET s) { return 0; }
int SockShutdown(SOCKET s, int how) { return 0; }
int SockIoctl(SOCKET s, long cmd, u_long* argp) { return 0; }
int SockSetOpt(SOCKET s, int level, int name, const char* val, int len) { return 0; }
int SockGetName(SOCKET s, sockaddr* a, int* len) { return 0; }
int SockGetPeer(SOCKET s, sockaddr* a, int* len) { return 0; }
int SockBind(SOCKET s, const sockaddr* a, int len) { return 0; }
int SockConnect(SOCKET s, const sockaddr* a, int len) { return 0; }
int SockRecv(SOCKET s, char* buf, int len, int flags) { return 0; }
int SockRecvFrom(SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen) { return 0; }
int SockSend(SOCKET s, const char* buf, int len, int flags) { return 0; }
int SockSendTo(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen) { return 0; }
void NetStart() {}
DWORD GetTitleXnAddr(XNADDR* x) { return 0; }
int RegisterKey(const XNKID* kid, const XNKEY* key) { return 0; }
int UnregisterKey(const XNKID* kid) { return 0; }
int XnAddrToInAddr(const XNADDR* x, const XNKID* kid, IN_ADDR* ina) { return 0; }
int UnregisterInAddr(IN_ADDR ina) { return 0; }
int XnAddrToMachineId(const XNADDR* x, ULONGLONG* id) { return 0; }
int Connect(IN_ADDR ina) { return 0; }
DWORD GetConnectStatus(IN_ADDR ina) { return 0; }
int GetSystemLinkPort(WORD* p) { return 0; }
int SetSystemLinkPort(WORD p) { return 0; }
int QosListen(const XNKID* kid, const BYTE* pb, UINT cb, DWORD bps, DWORD flags) { return 0; }
int QosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], UINT cina, const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes, DWORD bps, DWORD flags, HANDLE hEvent, XNQOS** pp) { return 0; }
int QosServiceLookup(DWORD flags, HANDLE hEvent, XNQOS** pp) { return 0; }
bool QosRelease(XNQOS* q) { return false; }
void Complete(XOVERLAPPED* ov, DWORD status, DWORD result, DWORD ext) {}
bool IsOurOverlapped(XOVERLAPPED* ov) { return false; }
void ForgetOverlapped(XOVERLAPPED* ov) {}
DWORD GetOverlappedResult(XOVERLAPPED* ov, DWORD* res, BOOL wait) { return 0; }
DWORD GetOverlappedExtendedError(XOVERLAPPED* ov) { return 0; }
DWORD CancelOverlapped(XOVERLAPPED* ov) { return 0; }
bool IsOurHandle(HANDLE h) { return false; }
DWORD CloseOurHandle(HANDLE h) { return 0; }
void OnListenerCreated(HANDLE h, ULONGLONG areas) {}
bool NotifyGetNext(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) { return false; }
void Notify(DWORD id, ULONG_PTR param) {}
DWORD SigninState(DWORD user, DWORD dummyState) { return 0; }
bool NetCaller(uintptr_t returnAddress) { return false; }
void FixSigninInfo(DWORD user, DWORD flags, XUSER_SIGNIN_INFO* si, bool netCaller) {}
DWORD GetName(DWORD user, char* name, DWORD cch) { return 0; }
DWORD CheckPrivilege(DWORD user, DWORD priv, BOOL* result) { return 0; }
DWORD AreUsersFriends(DWORD user, const XUID* xuids, DWORD n, BOOL* result, XOVERLAPPED* ov) { return 0; }
void OnSetContext(DWORD user, DWORD id, DWORD value) {}
void OnSetProperty(DWORD user, DWORD id, DWORD cb, const void* pv) {}
DWORD MuteListQuery(DWORD user, XUID xuid, BOOL* onList) { return 0; }
DWORD SessionCreate(DWORD flags, DWORD user, DWORD pub, DWORD priv, ULONGLONG* nonce, XSESSION_INFO* info, XOVERLAPPED* ov, HANDLE* ph) { return 0; }
DWORD SessionDelete(HANDLE h, XOVERLAPPED* ov) { return 0; }
DWORD SessionStart(HANDLE h, DWORD flags, XOVERLAPPED* ov) { return 0; }
DWORD SessionEnd(HANDLE h, XOVERLAPPED* ov) { return 0; }
DWORD SessionModify(HANDLE h, DWORD flags, DWORD pub, DWORD priv, XOVERLAPPED* ov) { return 0; }
DWORD SessionJoinLocal(HANDLE h, DWORD n, const DWORD* users, const BOOL* priv, XOVERLAPPED* ov) { return 0; }
DWORD SessionJoinRemote(HANDLE h, DWORD n, const XUID* xuids, const BOOL* priv, XOVERLAPPED* ov) { return 0; }
DWORD SessionLeaveLocal(HANDLE h, DWORD n, const DWORD* users, XOVERLAPPED* ov) { return 0; }
DWORD SessionLeaveRemote(HANDLE h, DWORD n, const XUID* xuids, XOVERLAPPED* ov) { return 0; }
DWORD SessionMigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info, XOVERLAPPED* ov) { return 0; }
DWORD SessionArbitrationRegister(HANDLE h, DWORD flags, ULONGLONG nonce, DWORD* pcb, XSESSION_REGISTRATION_RESULTS* res, XOVERLAPPED* ov) { return 0; }
DWORD SessionWriteStats(HANDLE h, XOVERLAPPED* ov) { return 0; }
DWORD SessionSearchEx(DWORD proc, DWORD user, DWORD numResults, WORD numProps, WORD numCtx, const XUSER_PROPERTY* props, const XUSER_CONTEXT* ctx, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov) { return 0; }
DWORD SessionSearchByID(const XNKID& kid, DWORD user, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov) { return 0; }
DWORD InviteGetAcceptedInfo(DWORD user, XINVITE_INFO* info) { return 0; }
DWORD ShowGameInviteUI(DWORD user, const XUID* xuids, UINT n) { return 0; }
DWORD ShowFriendsUI(DWORD user) { return 0; }
DWORD ShowGamerCardUI(DWORD user, XUID xuid) { return 0; }
DWORD ShowGuideUI(DWORD user) { return 0; }
void SessionsFrame() {}
void OnPlatformEvent(const PlatformEvent& e) {}
}
