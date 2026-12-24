// LP1 real-time cut-scenes (puppet demos) played by LP2's own scheduler (Cine, 2026-11-03). Code: lp1_demo.cpp.
// Notes: notes\lp1-missions.md "LP1 cut-scenes (Cine, 2026-11-03)", notes\engine\lp1.md "Cut-scenes".
// Data: work\lp1-port\lp1_demo.py -> nativePC\lpc\demo\<name>\ (LP2 SDL v20 timeline, LCM, LMTs, soundtrack,
// demo.json) + lpc\demo\model\ (LP1 models on their own LP1 skeleton).
// Switch: LPC.ini [LP1Test] Demos=1 (default 1; 0 = skipped as before). Needs [LP1Test] Mission=1.
// Options: [LP1Test] DemoAspect=0 (full width, default) / 1 (always 16:9 with black side bars),
//          DemoIntro=1 (Mission 0's opening d22x06 + d22x00 on a fresh s223), DemoHideLines=12,13,15,23,34,38,39 (sPlanetUnit lines hidden + frozen while a demo plays: your pad controller
//          (so Start / Esc can't open the pause menu over it), your character,
//          pilots, every other character, part models, weapons), DemoSkip=1 (Esc / Enter / pad B or Start skips).
#pragma once
#include <string>

namespace door { struct Json; }

void Lp1DemoInstall();                       // Lp1MissionInstall (mission.cpp, one marked call)
void Lp1DemoFogInstall();                    // Fog 2026-11-24: lp1_demofog.cpp (Lp1MissionInstall, mission.cpp)
void Lp1DemoFogFrame();                      // Fog 2026-11-24: lp1_demofog.cpp, from Lp1DemoFrame (game thread)
void Lp1DemoFrame(float dt);                 // Lp1MissionFrame (mission.cpp): every loaded-stage frame, dead or not

// ---- for teammates (game thread)
// Start an LP1 demo by name ("d22x01" or LP1's table entry "event\d22x01\d22x01"). Fades to black, then plays it.
// false = not started (off, unknown demo, files missing, another one playing): the caller goes on at once.
bool Lp1DemoPlay(const char* name, const char* who);
bool Lp1DemoScenePlaying();                  // Break4 2026-12-22: only once the demo's scene plays (after the fade-out + load)
bool Lp1DemoPlaying();                       // true from Lp1DemoPlay until the demo's last frame (or a skip): LP1's
                                             // system flag 0x8000000 that the event op 0x1F (wait demo) waits on
void Lp1DemoSkip(const char* who);           // end the demo now (as the skip button)
int Lp1DemoSkipKeys();                       // Diff3 2026-12-22: 0 = LP1's Esc / pad Start skip, 1 = + Enter / Space / pad B
void Lp1DemoSetSkipKeys(int v);              //   ([LP1Test] DemoSkipKeys; door lp1.demoSkipKeys)
int Lp1DemoSkipTest();                       // door lp1.demoSkipTest: test keys held (1 Esc, 2 Enter, 4 Space, 8 Start, 16 B)
void Lp1DemoSetSkipTest(int bits);
int Lp1DemoShadowSoft();                     //   the soft light on people is shaded too ([LP1Test] DemoShadowSoft; door lp1.demoShadowSoft)
void Lp1DemoSetShadowSoft(int v);
int Lp1DemoShadowTwins();                    //   receive shaders with a twin (negative: some got none)
int Lp1ShadowClean();                       //   shadow passes start from LP2's default state, so cut-outs keep their shadow ([LP1Test] ShadowClean)
void Lp1SetShadowClean(int v);
int Lp1ShadowCleaned();                     //   shadow passes that had a leftover state so far
int Lp1DemoSkipCount();                      // Cine2 2026-11-08: skips so far (any thread; ui_cutscene.cpp)
bool Lp1DemoHas(const char* name);           // the converted demo exists (lpc\demo\<name>\demo.json)
bool Lp1DemoPlayList(const char* names, const char* who);   // "d22x02;d70000": one after another from black
bool Lp1DemoMissionEnd(int mission, const char* who);       // the LP1 flow's demos after a mission's last stage
                                             // (Mission 0: d22x02, d70000; Mission 1: d11x00); mission.cpp EnterClear calls it
bool Lp1DemoBusy();                          // a demo plays or is queued, or the fade back in runs (mission.cpp
                                             // holds the "cleared" status back meanwhile: the Action Report waits)
bool Lp1DemoNow(char* name, size_t n, float* frame);   // Fog 2026-11-24: the demo playing now + its scheduler frame
                                             // (lp1_demofog.cpp, game thread); false when none plays
const char* Lp1DemoLookName();               // Cine2 2026-11-07: the demo on screen (fade out .. ending) when it has
                                             // lpc\demo\<name>\lp1_look.txt (LP1's grade), else ""; lp1_interior.cpp

// ---- overlay (mission.cpp Lp1MissionOverlayWanted / Lp1MissionDraw, Present thread)
bool Lp1DemoOverlayWanted();
void Lp1DemoDraw(bool covered = false);   // Roar7 2026-12-23: covered = one of our full-screen menus is open (mission.cpp Lp1RadioCovered): nothing drawn
void Lp1DemoScreenUp();                      // Cine5 2026-11-25: the flow's next screen (InterMission) drew: a
                                             // mission end's held black can go (mission.cpp Lp1MissionDraw)
bool Lp1DemoHolding();                       // Cine5 2026-11-25: black held after a mission's closing demos
                                             // (ui_intermission: fade in from black, as LP1)

// ---- door (mission_door.cpp): mission demo [status] | demo play <name> | demo skip | demo nointro (Runner 2026-11-28:
//      the next LP1 stage load plays no opening demos; one shot, 120 s; scenarios\lib.py warp sends it by default)
door::Json Lp1DemoJson();
