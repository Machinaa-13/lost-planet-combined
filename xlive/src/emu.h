// xlive emulation on top of an IPlatform (Backend=Local or Steam). The wrappers call these only when Emulating().
#pragma once
#include "common.h"
#include "platform.h"

int EmuEarlyInit();  // DllMain, Backend=Local: claims the instance slot; returns it (0 = first instance)

namespace emu {
IPlatform* P();      // the platform, created on first use (nullptr if it failed)
void Frame();        // from XLiveRender: platform callbacks, async completions, notifications

// ---- addressing: fake IPv4 per peer, XNADDR <-> peer id ----
IN_ADDR PeerIp(uint64_t id);                 // 10.x.y.z, deterministic from the id
bool PeerFromIp(IN_ADDR ip, uint64_t* id);   // only for peers we have seen
void SelfXnAddr(XNADDR* out);
void MakeXnAddr(uint64_t id, XNADDR* out);
bool PeerFromXnAddr(const XNADDR* x, uint64_t* id);
XUID XuidOf(uint64_t id);                    // online-looking XUID derived from the peer id
uint64_t PeerFromXuid(XUID x);

// ---- sockets (VDP/UDP over platform datagrams) ----
bool IsOurSocket(SOCKET s);
SOCKET SockCreate(int af, int type, int proto);
int SockClose(SOCKET s);
int SockShutdown(SOCKET s, int how);
int SockIoctl(SOCKET s, long cmd, u_long* argp);
int SockSetOpt(SOCKET s, int level, int name, const char* val, int len);
int SockGetName(SOCKET s, sockaddr* a, int* len);
int SockGetPeer(SOCKET s, sockaddr* a, int* len);
int SockBind(SOCKET s, const sockaddr* a, int len);
int SockConnect(SOCKET s, const sockaddr* a, int len);
int SockRecv(SOCKET s, char* buf, int len, int flags);
int SockRecvFrom(SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen);
int SockSend(SOCKET s, const char* buf, int len, int flags);
int SockSendTo(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen);
void NetStart();

// ---- XNet ----
DWORD GetTitleXnAddr(XNADDR* x);
int RegisterKey(const XNKID* kid, const XNKEY* key);
int UnregisterKey(const XNKID* kid);
int XnAddrToInAddr(const XNADDR* x, const XNKID* kid, IN_ADDR* ina);
int UnregisterInAddr(IN_ADDR ina);
int XnAddrToMachineId(const XNADDR* x, ULONGLONG* id);
int Connect(IN_ADDR ina);
DWORD GetConnectStatus(IN_ADDR ina);
int GetSystemLinkPort(WORD* p);
int SetSystemLinkPort(WORD p);
int QosListen(const XNKID* kid, const BYTE* pb, UINT cb, DWORD bps, DWORD flags);
int QosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], UINT cina,
              const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes, DWORD bps, DWORD flags, HANDLE hEvent,
              XNQOS** pp);
int QosServiceLookup(DWORD flags, HANDLE hEvent, XNQOS** pp);
bool QosRelease(XNQOS* q);  // false = not ours

// ---- overlapped and handles ----
void Complete(XOVERLAPPED* ov, DWORD status, DWORD result, DWORD ext = 0);  // or sync if ov is null
bool IsOurOverlapped(XOVERLAPPED* ov);
void ForgetOverlapped(XOVERLAPPED* ov);  // an overlapped LP2 now hands to the dummy
DWORD GetOverlappedResult(XOVERLAPPED* ov, DWORD* res, BOOL wait);
DWORD GetOverlappedExtendedError(XOVERLAPPED* ov);
DWORD CancelOverlapped(XOVERLAPPED* ov);
bool IsOurHandle(HANDLE h);
DWORD CloseOurHandle(HANDLE h);

// ---- notifications ----
void OnListenerCreated(HANDLE h, ULONGLONG areas);
bool NotifyGetNext(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param);  // false = nothing of ours queued
void Notify(DWORD id, ULONG_PTR param);

// ---- user ----
DWORD SigninState(DWORD user, DWORD dummyState);
// Our name/XUID go only to LP2's network layer (callers in 0x401000-0x460000). Game-side callers (the save folder
// is Documents\CAPCOM\LOST PLANET 2\<gamer name>) keep the dummy's name and offline XUID, so saves stay where they are.
bool NetCaller(uintptr_t returnAddress);
void FixSigninInfo(DWORD user, DWORD flags, XUSER_SIGNIN_INFO* si, bool netCaller);
DWORD GetName(DWORD user, char* name, DWORD cch);
DWORD CheckPrivilege(DWORD user, DWORD priv, BOOL* result);
DWORD AreUsersFriends(DWORD user, const XUID* xuids, DWORD n, BOOL* result, XOVERLAPPED* ov);
void OnSetContext(DWORD user, DWORD id, DWORD value);
DWORD GetContext(DWORD user, XUSER_CONTEXT* ctx, XOVERLAPPED* ov);
void OnSetProperty(DWORD user, DWORD id, DWORD cb, const void* pv);
DWORD MuteListQuery(DWORD user, XUID xuid, BOOL* onList);

// ---- sessions (XSession on platform lobbies) ----
DWORD SessionCreate(DWORD flags, DWORD user, DWORD pub, DWORD priv, ULONGLONG* nonce, XSESSION_INFO* info,
                    XOVERLAPPED* ov, HANDLE* ph);
DWORD SessionDelete(HANDLE h, XOVERLAPPED* ov);
DWORD SessionStart(HANDLE h, DWORD flags, XOVERLAPPED* ov);
DWORD SessionEnd(HANDLE h, XOVERLAPPED* ov);
DWORD SessionModify(HANDLE h, DWORD flags, DWORD pub, DWORD priv, XOVERLAPPED* ov);
DWORD SessionJoinLocal(HANDLE h, DWORD n, const DWORD* users, const BOOL* priv, XOVERLAPPED* ov);
DWORD SessionJoinRemote(HANDLE h, DWORD n, const XUID* xuids, const BOOL* priv, XOVERLAPPED* ov);
DWORD SessionLeaveLocal(HANDLE h, DWORD n, const DWORD* users, XOVERLAPPED* ov);
DWORD SessionLeaveRemote(HANDLE h, DWORD n, const XUID* xuids, XOVERLAPPED* ov);
DWORD SessionMigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info, XOVERLAPPED* ov);
DWORD SessionArbitrationRegister(HANDLE h, DWORD flags, ULONGLONG nonce, DWORD* pcb,
                                 XSESSION_REGISTRATION_RESULTS* res, XOVERLAPPED* ov);
DWORD SessionWriteStats(HANDLE h, XOVERLAPPED* ov);
DWORD SessionSearchEx(DWORD proc, DWORD user, DWORD numResults, WORD numProps, WORD numCtx,
                      const XUSER_PROPERTY* props, const XUSER_CONTEXT* ctx, DWORD* pcb,
                      XSESSION_SEARCHRESULT_HEADER* res, XOVERLAPPED* ov);
DWORD SessionSearchByID(const XNKID& kid, DWORD user, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER* res,
                        XOVERLAPPED* ov);
DWORD InviteGetAcceptedInfo(DWORD user, XINVITE_INFO* info);
DWORD ShowGameInviteUI(DWORD user, const XUID* xuids, UINT n);
DWORD ShowFriendsUI(DWORD user);
DWORD ShowGamerCardUI(DWORD user, XUID xuid);
DWORD ShowGuideUI(DWORD user);
void SessionsFrame();
void OnPlatformEvent(const PlatformEvent& e);
}  // namespace emu
