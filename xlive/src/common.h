// Lost Planet Combined: our xlive.dll. Network/session ordinals are ours; everything else is a .def forwarder to
// xlive_dummy.dll (the community dummy, renamed by install.bat).
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WINSOCK_DEPRECATED_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#endif
#include "xlive_types.h"
#include <ws2tcpip.h>
#include <string>
#include <cstdint>

#define LPCNET_VERSION "0.2.0"

// ---- config (LPCNet.ini in the game folder, [Net]) ----
enum class Backend { Dummy, Local, Steam };
struct Config {
    Backend backend = Backend::Dummy;
    int log = 1;                // 0 off, 1 throttled call log, 2 every call
    bool multiInstance = false; // let a second LP2 start (renames LP2's single-instance mutex per process)
    bool signInLive = true;     // emulation: report the player as signed in to "Live" (enables LP2's online menus)
    std::string versionKey = "lpc-net-1";  // lobbies only match the same key
    std::string lobbyTag = "LostPlanetCombined";
    int localSlotHint = -1;     // Local backend: force an instance slot (default: first free)
    unsigned steamAppId = 480;  // Steam backend: Spacewar
    bool gameNetLog = true;     // route LP2's compiled-out network debug log into xlive.log
    std::string profileName;    // [Net] ProfileName set in the file: also renames the dummy's profile (save folder)
    std::wstring saveRoot;      // [Net] SaveRoot: the exe's Documents folder (capcom\LOST PLANET 2\ lives under it)
    std::string steamSimulate;  // [Net] SteamSimulate=nosteam: test only, Steam start fails without contacting Steam
};
extern Config g_cfg;
extern std::wstring g_gameDir;

// ---- log (xlive.log, or xlive.<slot>.log for later instances in Local mode) ----
void LogOpen(const std::wstring& path);
void Logf(const char* fmt, ...);
bool LogWant(int ord, uint32_t result);   // throttle for the per-call log
void LogCall(int ord, uint32_t result, const char* fmt, ...);
void LogSummary(const char* why);
// XliveSetup 2026-12-24: what our DLL (dinput8) shows in the co-op menus. Env LPC_NET_XLIVE = "<version>|<backend>",
// LPC_NET_STATUS = "<off|starting|ok|fail>|<reason>|<detail>", LPC_NET_NOTE = "<seq>|<kind>|<detail>" (one event).
void NetStatus(const char* state, const char* reason, const char* detail = "");
void NetNote(const char* kind, const char* detail = "");
extern volatile DWORD g_qmSearchTick;   // LP2 logged its matchmaking search ("MM[..]: Search"), GetTickCount
const char* OrdName(int ord);
#define CALLLOG(ord, res, ...) do { if (g_cfg.log && LogWant(ord, (uint32_t)(res))) LogCall(ord, (uint32_t)(res), __VA_ARGS__); } while (0)

// ---- calling the dummy ----
extern "C" uint32_t __cdecl CallStd(void* fn, const uint32_t* args, uint32_t n);  // restores ESP itself
void* DummyProc(int ord);
template <typename... A> inline uint32_t Dummy(int ord, A... a) {
    uint32_t v[sizeof...(a) + 1] = {(uint32_t)(uintptr_t)a...};
    void* f = DummyProc(ord);
    if (!f) return ERROR_PROC_NOT_FOUND;
    return CallStd(f, v, (uint32_t)sizeof...(a));
}
inline uint32_t Lo(uint64_t v) { return (uint32_t)v; }
inline uint32_t Hi(uint64_t v) { return (uint32_t)(v >> 32); }

// ---- formatting helpers for the log ----
std::string HexBytes(const void* p, int n);
std::string AddrStr(const sockaddr* a, int len);
std::string XnStr(const XNADDR* x);
std::string KidStr(const XNKID* k);

bool Emulating();  // Local or Steam backend active
