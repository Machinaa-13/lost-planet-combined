/* Lumen2 2026-11-03: stand-ins for Steam's old Steam.dll (Steam2) and steam_api.dll so a reference copy of LP1
   (game\LP1run, mirrored from game\LP1ref) runs offline without loading anything from the Steam install.
   Built as two DLLs from this file (STEAM2 / STEAMAPI). Single player only. */
#include <windows.h>
#include <string.h>
typedef struct { int e; int dt; int dc; char desc[255]; } TSteamError;
#ifdef STEAM2
extern "C" __declspec(dllexport) int __cdecl SteamStartup(unsigned mask, TSteamError *e) { if (e) memset(e, 0, sizeof *e); return 1; }
extern "C" __declspec(dllexport) int __cdecl SteamIsAppSubscribed(unsigned app, int *sub, int *pend, TSteamError *e)
{ if (sub) *sub = 1; if (pend) *pend = 0; if (e) memset(e, 0, sizeof *e); return 1; }
#endif
#ifdef STEAMAPI
/* every interface accessor returns NULL and SteamAPI_Init fails: the game takes its "no Steam" path */
extern "C" __declspec(dllexport) int __cdecl SteamAPI_Init(void) { return 0; }
extern "C" __declspec(dllexport) void __cdecl SteamAPI_Shutdown(void) {}
extern "C" __declspec(dllexport) void __cdecl SteamAPI_RunCallbacks(void) {}
extern "C" __declspec(dllexport) void __cdecl SteamAPI_RegisterCallback(void *c, int i) {}
extern "C" __declspec(dllexport) void __cdecl SteamAPI_UnregisterCallback(void *c) {}
extern "C" __declspec(dllexport) void *__cdecl SteamFriends(void) { return 0; }
extern "C" __declspec(dllexport) void *__cdecl SteamMatchmaking(void) { return 0; }
extern "C" __declspec(dllexport) void *__cdecl SteamMatchmakingServers(void) { return 0; }
extern "C" __declspec(dllexport) void *__cdecl SteamUser(void) { return 0; }
extern "C" __declspec(dllexport) void *__cdecl SteamMasterServerUpdater(void) { return 0; }
extern "C" __declspec(dllexport) void *__cdecl SteamGameServer(void) { return 0; }
extern "C" __declspec(dllexport) int __cdecl SteamGameServer_BSecure(void) { return 0; }
extern "C" __declspec(dllexport) int __cdecl SteamGameServer_Init(unsigned ip, unsigned short p1, unsigned short p2, unsigned short p3, int m, const char *v) { return 0; }
extern "C" __declspec(dllexport) void __cdecl SteamGameServer_Shutdown(void) {}
extern "C" __declspec(dllexport) void __cdecl SteamGameServer_RunCallbacks(void) {}
#endif
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) { return TRUE; }
