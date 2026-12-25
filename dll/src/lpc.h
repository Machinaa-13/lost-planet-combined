// Lost Planet Combined: shared declarations for the in-game DLL (dinput8.dll proxy).
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

#define LPC_VERSION "0.1.0"

// The only exe we hook: the Steamless-unwrapped LP2DX11.exe built 2010-08-03.
constexpr DWORD kExeTimestamp = 0x4C57AB89;
constexpr DWORD kExeSizeOfImage = 0x01623000;

// ---- log.cpp
void LogOpen(const std::wstring& dir);
void Log(const char* fmt, ...);

// ---- config.cpp
enum class DisplayMode { Borderless, Windowed, Fullscreen };
struct Config {
    std::string language = "English";  // "Auto" = let the game decide
    DisplayMode mode = DisplayMode::Borderless;
    int resW = 0, resH = 0;            // 0 = desktop (borderless) or the game's own setting
    bool resGame = false;              // Resolution=Game: don't override
    float fov = 0.f;                   // 0 = game default
    float fovVehicle = 0.f;            // reserved, not applied yet
};
extern Config g_cfg;
extern std::wstring g_gameDir;
void ConfigLoad();

// ---- door\clock.cpp (Turbo 2026-11-29): the clock our gameplay timers use. Wall seconds (QPC) normally; while the
// door's test-only `time speed <x>` runs (fixed game step, 2-4x for fast tests) it follows game time instead, so the
// LP1 mission runtime, squad, voice and T-ENG timers keep pace with the units. Monotonic, continuous across mode changes.
extern "C" double LpcTestNow();

// ---- hooks.cpp
bool HookIat(HMODULE mod, const char* dll, const char* func, void* replacement, void** original);
bool HookCode(void* target, void* detour, void** original, const char* what);
// Starthang 2026-12-24 (hooks.cpp): hooking vs. suspending threads. MinHook's enable / disable / apply / remove suspend
// every other thread (Freeze); our samplers suspend threads too, and two threads suspending each other at once hang for
// ever. MinHook calls go through hooklock.h (LpcMhEnable ...: they wait for the lock); code that suspends threads takes
// it with LpcSuspendTry / LpcSuspendTryFor (never an open wait), skips if it can't, and calls LpcSuspendDone after the
// last ResumeThread. Never suspend a thread while holding nothing: always the try first.
bool LpcSuspendTry();
bool LpcSuspendTryFor(DWORD ms);
void LpcSuspendDone();
void HookStressFrame();   // [Dev] HookStress test (hooks.cpp)

// ---- symbols.cpp
void SymbolsLoad(const std::wstring& path);
const char* SymbolNear(DWORD addr, DWORD* offset);
DWORD SymbolFind(const char* name);  // address of a function by its LPC.sym name (0 = not found); dev door watch

// ---- feature modules
void CrashInstall();
void LanguageInstall();
void WindowInstall();
void CameraInstall();
void CameraSample();
void FilesInstall();
void IntroInstall();
void MouseClipFrame(HWND w);   // mouseclip.cpp: confine the mouse to the game window while it is in front ([Mouse] ConfineCursor)
void MouseClipRelease();       // crash handler, process exit
void MouseClipInstall();       // Mouse 2026-11-07: main.cpp, before BgCopyInstall (the exe's ClipCursor / ShowCursor imports)
bool FpsSafeDoorGet(const char* name, double* v);  // Turbo3 2026-12-23: fpssafe.cpp, door fps.safe / factor / sites
bool FpsSafeDoorSet(double v);
bool Lp1ScriptRateDoorSet(double v);
bool AreaExitDoorGet(const char* name, double* v);  // Cine14 2026-12-23: areaexit.cpp, door area.exitSafe / exits / exitStale / exitReused
bool AreaExitDoorSet(double v);
bool AreaExitPoisonSet(double v);
bool MouseClipDoorGet(const char* name, double* v);  // Mouse 2026-11-07: door input.clip* / show* / cursor* / lp2* fields
bool MouseClipDoorSet(const char* name, double v);   // Mouse 2026-11-07: input.confine / simulateActive / simulateLoss / clipTest
void SaveBackupInstall();   // savebak.cpp: rolling backups of Documents\CAPCOM\LOST PLANET 2 at start ([General] SaveBackups=10)
void Lp1RedirectInstall();  // LPC.ini [LP1Test] Redirect=<table under nativePC>: LP1 map test
void Lp1HavokInstall();     // removes the extra bodies of our generated Havok floors on area unload
void Lp1AreaScriptInstall();  // [LP1Test] AreaScript: aArea_1_08's own script (end timer, partner VS) off for LP1 stages
void Lp1CharsInstall();     // Kin 2026-11-02: src/lp1/lp1_chars.cpp, [LP1Test] Characters=1: one LP1 model set per human in LP1 stages
bool Lp1TablesLoaded();       // lp1_redirect.cpp: an LP1 redirect table is loaded
bool Lp1SetTable(const std::string& tables);  // Warp: switch the LP1 tables at runtime ("lpc\a.txt;..." or "" = none)
std::string Lp1CurrentTable();                // Warp: the tables now loaded (Redirect format)
void Lp1WeatherFrame();  // lp1_weather.cpp (Horizon): LP1 per-zone weather on/off, game thread (dev\warp.cpp hkAreaMove)
void Lp1SceneryFrame();  // lp1_scenery.cpp (Horizon): LP1 scripted scenery (Draw flag by mission flag / position), game thread
void Lp1LightsFrame();   // lp1\lp1_lights.cpp (Lumen2 2026-11-04): [LP1Look] Brightness on LP1 stages, game thread
float Lp1LookBrightness();             // Lumen2 2026-11-04: [LP1Look] Brightness (1.0 = matched to real LP1)
void Lp1LookSetBrightness(float b);    // Lumen2 2026-11-04: live, from Settings > DISPLAY
void Lp1InteriorFrame();  // Lumen3 2026-11-06: lp1\lp1_interior.cpp, LP1 filter inside interiors ([LP1Look] InteriorFilter), game thread
float Lp1LookFilterValue(int which);           // Lumen3 2026-11-07: 0 LP1Filter, 1 FilterGamma, 2 FilterSaturation
void Lp1LookFilterSet(int which, float v);     // Lumen3 2026-11-07: live, from Settings > DISPLAY
int Lp1FxWeatherValue(int which);              // Flake 2026-11-25: 0 [Display] WeatherParticles (0 off, 1 LP1, 2 Small), 1 WeatherOpacity %
void Lp1FxWeatherSet(int which, int v);        // Flake 2026-11-25: live, from Settings > DISPLAY
void Lp1FxDemoUnits(const char* demo, void* const* units, int n);   // Cine4 2026-11-25: a cut-scene's effect units (LP1 GPU flake size)
void ExposureInstall();             // Expo 2026-11-07: src\exposure.cpp, [Display] ExposureLP1/LP2, BrightnessLP1/LP2, Gamma
float ExposureEV(int game);                  // Expo 2026-11-07: game 0 = LP1, 1 = LP2; EV -2 .. +2 (0 = the game's own)
void ExposureSetEV(int game, float ev);      // Expo 2026-11-07: live, from Settings > DISPLAY
float ExposureBrightness(int game);          // Expo 2026-11-07: output black level, 0.5 .. 1.5 (1 = off)
void ExposureSetBrightness(int game, float b);  // Expo 2026-11-07: live, from Settings > DISPLAY
float DisplayGamma();                        // Expo 2026-11-07: [Display] Gamma, 0.5 .. 2.0 (1 = off), scene only
void DisplaySetGamma(float g);               // Expo 2026-11-07: live, from Settings > DISPLAY
int ExposureGame();                          // Expo 2026-11-07: the game on screen now (0 LP1 tables loaded, 1 LP2)
void ExposureCounts(long* tm, long* cc, long* bloom, long* ccApplied);  // Expo 2026-11-07: hook call counts
void Lp1SnowMoundFrame();  // lp1_snowmound.cpp (Cache): snow colour maps for the dig mounds in LP1 stages, game thread
void Lp1VoiceFrame();  // src\lp1\lp1_voice.cpp (Chime 2026-11-02): LP1 radio voices + audio cues, game thread (dev\warp.cpp hkAreaMove)
void Lp1SceneryMissionWords(const unsigned* words, int n);  // lp1_scenery.cpp: src\lp1\mission.cpp hands over its 16 mission words
bool RedirectAlways(const char* cls, const char* path);  // lp1_redirect.cpp: [Redirect] Always has a line for this resource
unsigned AreaExitCount();                     // dev\warp.cpp: campaign areas exited so far (aAreaEpisodeBase::vfunc_08)
// LiveUnit 2026-11-30 (dev\warp.cpp, host side only): fn() runs on the game thread when a campaign area exits, before
// LP2 frees the old area's units: forget raw unit pointers there (or keep them in a LiveUnit, liveunit.h). Static fn.
void AreaExitAddHook(void (*fn)(), const char* name);
// LiveUnit 2026-11-30 (dev\tracer.cpp, host side): the stale-pointer sweep leaves this data out (snapshots / RNG state
// whose words only look like unit pointers; never pointers kept to use). Up to 32 ranges.
void TracerSweepIgnore(const void* lo, unsigned bytes, const char* why);
void LogGameState();  // called a few seconds after start from a worker thread
void DevInstall();    // LPC.ini [Dev] Enabled=1: F5 fly, F6 speed (dev.cpp)
bool DevEnabled();
void DevFrame(void* ctrlCamera);  // called from the camera update hook (rebuild.cpp)
bool DevFly();
void DevSetFly(bool on);
int DevSpeedLevel();
void DevSetSpeedLevel(int level);
bool DevPosition(float out[3]);   // player position from the last camera update; false outside gameplay
void DevTeleported(const float pos[3]);  // dev door: the player was moved (keeps fly mode at the new spot)
struct PartyMember { char name[32]; float pos[3]; bool you; };
void PartyInstall();              // party.cpp: [Coop] PartnerCatchUp
void PartyFrame(void* ctrlCamera);  // called from the camera update hook (rebuild.cpp)
int PartyRead(PartyMember* out, int max);  // you and the AI partners (sPlanetUnit line PL_CHAR)
// Roar4 2026-12-22: partners (offline, not frozen) in the corridor behind o (up to `back` cm against n, within
// `halfWidth` cm of the axis through o along n; x / z only) go `ahead` cm in front of you along n (0.6 m apart);
// returns how many moved. lp1_final.cpp: s111's dome hull shuts the hive entrance.
int PartyGatherAcross(const float o[3], const float n[3], float back, float halfWidth, float ahead, const char* why);
float PartyEngageGet();           // [Coop] PartnerEngageRange multiplier (party.cpp, Squad 2026-11-02)
bool PartyEngageSet(float m);     // 0.25..5, applied to the partners on the next frame
void SwapMoveFrame(void* ctrlCamera);  // feel\swapmove.cpp: keep momentum through weapon swaps (camera update)
void GrappleCameraFrame(void* ctrlCamera);  // feel\grapple.cpp (Stride2 2026-11-03): camera aim for the wire aim, after the camera update
void SprintFrame(void* ctrlCamera);    // feel\sprint.cpp: sprint input and state (camera update; Stride 2026-11-02)
const char* CurrentScene();       // intro.cpp: class name of the current scene
const char* CurrentArea();        // intro.cpp: same, but aEvent cutscenes keep the scene they play in
long SceneSwitchCount();          // intro.cpp: scene switches so far (Tailor 2026-11-02: loads / restarts)
struct IDXGISwapChain;
void OverlayAttach(IDXGISwapChain* sc);  // overlay.cpp: F1 developer overlay, hooked on Present
void OverlayWrapDirectInput(void* di);   // overlay.cpp: learns the game's mouse/keyboard devices
bool OverlayOpen();
void OverlaySetOpen(bool on);            // Warp: close the overlay after "Load now"
void ShotInstall();                        // shot.cpp: [Dev] ShotKey (F12) screenshot to game\LP2\shots\ + LPC.log
void ShotPresent(IDXGISwapChain* sc);      // called from the overlay's Present hook, before the overlay draws
void ShotAfterOverlay(IDXGISwapChain* sc); // Vista 2026-11-02: after it drew; LPC.shotui request = shot with our UI
