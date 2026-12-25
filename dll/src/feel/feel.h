// Mouse / camera feel (job 06 track B): raw mouse to the camera, locked-centre reticle, motion blur off,
// quick-turn binding and timing. Entry point FeelInstall(); settings in LPC.ini [Mouse] and [Feel].
// Findings and addresses: notes\mouse-camera-feel.md.
#pragma once
#include "../lpc.h"
#include <cstdint>

void FeelInstall();  // call once from Init() after MH_Initialize (main.cpp)

namespace feel {

struct Settings {
    // [Mouse]
    bool rawMouse = true;          // RawMouse: mouse counts straight into the camera (no stick conversion)
    float sensFoot = 0.05f;        // Sensitivity: degrees per mouse count, on foot
    float sensAim = 0.035f;        // AimSensitivity: degrees per count while aiming / zoomed
    float sensVS = 0.05f;          // VSSensitivity: degrees per count in a Vital Suit (incl. its gunner seats)
    bool aimScaleWithZoom = true;  // AimScaleWithZoom: divide aim sensitivity by the zoom factor
    float yScale = 1.0f;           // VerticalScale: vertical / horizontal ratio
    bool invertY = false;          // InvertY: on top of the game's own invert option
    // [Feel]
    bool lockedReticle = true;     // Reticle=Locked (camera turns the moment the mouse moves) | Free (original)
    bool blurOff = true;           // MotionBlur=0 off everywhere incl. cutscenes, 1 = the game's own setting
    bool quickTurnMK = false;      // QuickTurnMouseKeyboard
    bool quickTurnPad = true;      // QuickTurnController
    float quickTurnTime = 0.f;     // QuickTurnTime: seconds per quick turn, 0 = the game's (5 game frames)
    bool swapWhileMoving = true;   // SwapWhileMoving: keep your momentum through weapon / T-ENG swaps (swapmove.cpp)
    bool vsTurnSound = true;       // VsTurnSound: a Vital Suit's turning sound with the mouse too (vsturnse.cpp, Mods1 2026-12-24)
    float vsTurnSpeed = 0.f;       // read-only: degrees a second the mouse turns the view
    uint32_t vsTurnStarts = 0, vsTurnEnds = 0;   // read-only: the sound's starts and ends (every input)
    uint32_t vsTurnLp1 = 0;        // read-only: LP1's own turning loops started / ended on LP1 stages (lp1_unitsfx.cpp)
    uint32_t vsTurnLp1End = 0;
    int32_t devMouseHw = 0;        // door dev.mouseHw: mouse x counts a frame as LP2 reads them
    bool swapUpperAnim = true;     // SwapUpperAnim: play the swap motion on layer 4 (0 = instant change, an experiment)
    bool swapUpperBody = true;     // SwapUpperBody: gun swap on the upper body while moving (swapmove.cpp v3)
    bool swapUpperTeng = true;     // SwapUpperTeng: T-ENG swap on the upper body too (needs [Redirect] Always=lpc\redirect_motion.txt)
    bool swapInAir = true;         // SwapInAir: swap mid-jump (and in other moves without the "free to act" bit), upper body
    bool diagnostics = true;       // Diagnostics: time base, sight parameters, measured feel in LPC.log
    // Stride 2026-11-02: sprint (sprint.cpp). [Rules] Sprint=On/Off (host rule), [Controls] SprintKey / SprintPad
    bool sprint = true;            // [Rules] Sprint: hold the sprint input while moving forward = LP2's own dash, unlimited
    int sprintKey = 0xA0;          // [Controls] SprintKey: VK code (default LShift = VK_LSHIFT)
    bool sprintPad = true;         // [Controls] SprintPad: hold the left stick click on the controller
    uint8_t sprintForce = 0;       // dev door dev.sprint (not in LPC.ini): 1 sprint input forced, 2 left stick
                                   // forward, 3 both
    float sprintSpeed = 1.12f;     // [Feel] SprintSpeed: dash loop motion speed x this (1.0 = LP2's dash, 5.7 m/s)
    int crouchKey = 'C';           // [Controls] CrouchKey: VK code (0 = LP2's own crouch: hold Left Shift)
    bool crouchToggle = true;      // [Controls] CrouchToggle: press = crouch on/off (0 = hold); pressed while moving = roll
    uint8_t crouchForce = 0;       // dev door dev.crouch (not in LPC.ini): 1 = a crouch-key press (one shot)
    float devTurn = 0.f;           // dev door dev.turn: fake mouse yaw in degrees per second (tests; sprint.cpp)
    float devMouseDx = 0.f;        // fake mouse counts for the next MouseCounts() (sprint.cpp fills it from devTurn)
    uint8_t devKeys = 0;           // dev door dev.keys: keys held for LP2's own key map (1 W, 2 LShift, 4 A, 8 D, 16 C)
    uint8_t sprintTrace = 0;       // dev door dev.sprintTrace: 1 = record the camera every frame (sprint_camera.csv)
    // Snap 2026-11-02: reload canceling, grapple mid-air, active reload (reloadcancel.cpp, notes\swap-while-moving.md)
    bool reloadCancel = true;      // [Feel] ReloadCancel: swap / T-ENG / melee / roll / grapple cancel a reload at once
    float reloadCancelPoint = 0.6f;  // [Feel] ReloadCancelPoint: share of the reload motion after which a cancel keeps the new magazine
    bool reloadThroughJump = true; // [Feel] ReloadThroughJump: a jump doesn't stop the reload (upper body keeps reloading)
    bool grappleInAir = true;      // [Feel] GrappleInAir: fire the grapple mid-jump when the reticle is on a grapple point
    bool activeReload = true;      // [Rules] ActiveReload: Gears-style second reload press (host rule)
    uint8_t rcPress = 0;           // dev door rc.press (not in LPC.ini): 1 gun swap 2 T-ENG 3 melee 4 roll 5 jump 6 grapple 7 reload 8 reload key again
    uint8_t rcState = 0;           // read-only (door rc.state): 1 = your character is reloading
    uint8_t rcLast = 0;            // read-only (door rc.last): last cancel 1 swap 2 melee 3 roll 4 grapple 5 other 6 jump; +0x10 = magazine kept
    uint32_t rcCancels = 0;        // read-only (door rc.cancels): cancels so far
    float rcProgress = 0.f;        // read-only (door rc.progress): reload motion progress 0..1
    // active reload bar (written by reloadcancel.cpp in the module, drawn by ui_reload.cpp in the host)
    uint8_t arShow = 0;            // 1 = bar visible
    uint8_t arResult = 0;          // 0 pending, 1 perfect, 2 good, 3 miss
    float arPos = 0.f;             // marker 0..1
    float arGoodA = 0.f, arGoodB = 0.f, arPerfA = 0.f, arPerfB = 0.f;  // zones 0..1
    float arFlash = 0.f;           // seconds since the result (for the flash)
    float arBonusLeft = 0.f;       // perfect-reload damage bonus: seconds left (0 = none)
    float arEnergy = 50.f;       // [Rules] ActiveReloadEnergy: T-ENG a perfect reload gives (0 = off; read at each reload)
    float arEnergyGain = 0.f;      // T-ENG the last perfect reload actually gave (the bar's "+N T-ENG" label)
    // Stride2 2026-11-03: omnidirectional sprint, free camera, grapple range and chain (sprint.cpp, grapple.cpp;
    // notes\sprint.md "Round 5")
    bool sprintOmni = true;        // [Feel] SprintOmni: sprint in any WASD / stick direction (0 = forward only)
    bool cameraFree = true;        // [Feel] CameraFree: LP2 never turns the camera behind you during a dash / sprint
    float grappleRange = 1.75f;    // [Feel] GrappleRange: <= 10 = times LP2's 1100 cm, > 10 = cm (1 = LP2)
    bool grappleChain = true;      // [Feel] GrappleChain: fire the grapple again after a grapple jump / from a hang jump
    float devTurnY = 0.f;          // dev door dev.turnY: fake mouse pitch, degrees per second (tests)
    int32_t devRStick = 0;         // VsMove 2026-11-26: dev door dev.rstick: fake right stick x (+-32767) through the pad path (tests)
    bool vsStickLp1 = true;        // VsMove 2026-11-26: [Feel] VsStickLp1: LP1's VS stick yaw curve / full-tilt ramp on LP1 stages (mouse.cpp)
    float devMouseDy = 0.f;        // fake mouse counts (y) for the next MouseCounts()
    uint32_t camTurnsBlocked = 0;  // read-only (door feel.camTurnsBlocked): LP2 camera turns CameraFree stopped
    float grappleRangeCm = 1100.f; // read-only (door feel.grappleRangeCm): the range in use, cm
    uint32_t grappleChains = 0;    // read-only (door feel.grappleChains): grapples fired by GrappleChain
    // Stride2 2026-11-03 (round 6): swap while sprinting, shoot while grappling
    bool sprintSwap = true;        // [Feel] SprintSwap: weapon / T-ENG swap during a sprint, on the upper body, sprint goes on
    bool grappleShoot = false;     // [Feel] GrappleShoot: aim and fire in every grapple state (reel, hop, hang); off by
                                   // default since 2026-11-03 (Chris: "it doesn't look right"), LP2's own grapple shot instead
    uint8_t devFire = 0;           // dev door dev.fire: 1 = fire button held (test input)
    uint32_t grappleShots = 0;     // read-only (door feel.grappleShots): shot requests GrappleShoot let through
    // Visor 2026-11-05: first-person camera prototype (firstperson.cpp; notes\engine\camera.md "First person")
    bool firstPerson = false;      // [Feel] FirstPerson: first-person view on foot (auto third person for rolls, grapple, VS ...)
    int fpKey = 'B';               // [Controls] FirstPersonKey: toggles FirstPerson in gameplay (VK code, 0 = unbound)
    float fpFov = 0.f;             // [Camera] FOVFirstPerson: vertical degrees in first person (0 = same as FOV)
    float fpUp = 7.f;              // [Feel] FirstPersonUp: eye height above the head joint, cm
    float fpForward = 12.f;        // [Feel] FirstPersonForward: eye ahead of the head joint (look direction), cm
    float fpBlend = 0.25f;         // [Feel] FirstPersonBlend: seconds for the switch to / from third person
    float fpSmooth = 0.03f;        // [Feel] FirstPersonSmooth: head-motion smoothing time constant, seconds (0 = none)
    float fpNear = 0.f;            // [Feel] FirstPersonNear: near plane in first person, cm (Visor2 2026-11-06: 0 = auto: the game's, down to 5 cm when looking up; -1 = always the game's)
    uint8_t fpBody = 1;            // [Feel] FirstPersonBody: 1 = your body drawn solid, 0 = LP2's near-camera fade
    uint8_t fpHideBack = 1;        // [Feel] FirstPersonHideBack: also hide your backpack (T-ENG canister) in first person
    uint8_t fpState = 0;           // read-only (door fp.state): 0 off, 1 first person, 2 automatic third person
    uint8_t fpPad = 0;
    float fpCfgFov = 0.f;          // [Camera] FOV mirrored by camera.cpp (the module has no g_cfg)
    float fpWeight = 0.f;          // read-only (door fp.weight): 0 third person .. 1 first person
    uint32_t fpAct = 0;            // read-only (door fp.act): your character's act (mode | step << 8)
    char fpReason[24] = {};        // read-only: why third person ("roll", "grapple", "vital suit" ...)
    // Stride2 2026-11-05 (round 7): movement host rules ([Rules], with the old [Feel] keys as fallback; feelules.h)
    bool grappleAfterFlip = true;  // [Rules] GrappleAfterFlip: grapple again during / right after LP2's flip off a pull (0, 0x29)
    bool doubleRoll = true;        // [Rules] DoubleRoll: a roll pressed in the last part of a roll rolls again right away
    bool lp2Dash = false;          // [Rules] LP2Dash: LP2's own 5 s on-foot dash (V / its pad input); off = only our sprint
    float sprintTeng = 0.f;        // [Rules] SprintTeng: T-ENG per second a sprint costs (0 = free, default: Chris 2026-11-06 'revert the sprint cost'); no sprint at 0 T-ENG when > 0
    uint32_t rollsChained = 0;     // read-only (door feel.rollsChained): rolls started by DoubleRoll
    float sprintTengUsed = 0.f;    // read-only (door feel.sprintTengUsed): T-ENG the sprint has cost so far
    // Post2 2026-11-06: data posts (datapost.cpp; notes\engine\game-state.md "Data posts"). Personal settings.
    bool dataPostHold = true;      // [Feel] DataPostHold: holding the action key / button = tapping it at DataPostHoldRate
    bool dataPostStandFirm = true; // [Feel] DataPostStandFirm: no sliding down a slope while activating a data post
    float dataPostHoldRate = 10.f; // [Feel] DataPostHoldRate: presses per second a held key gives (1..15; 10 = a fast tapper)
    bool holdToMash = false;       // [Feel] HoldToMash: a held key counts as fast tapping everywhere else LP2 wants mashing (holdmash.cpp, Mods1 2026-12-23)
    uint32_t mashPresses = 0;      // read-only (door feel.mashPresses): presses HoldToMash gave so far
    uint32_t dpPresses = 0;        // read-only (door dp.presses): presses the hold gave in the current / last activation
    float dpPinCm = 0.f;           // read-only (door dp.pinCm): cm of sliding StandFirm undid in the current / last activation
    uint8_t dpState = 0;           // read-only (door dp.state): your character at a data post: 0 no, 1 start, 2 loop, 3 end
    uint8_t dpPad[3] = {};
    // Visor2 2026-11-06: first person follow-up (Chris: "a lot of bobbing", viewmodel, FOV per mode; firstperson.cpp,
    // camera.cpp; notes\engine\camera.md "First person"). Personal settings.
    float fpBob = 0.15f;           // [Feel] FirstPersonBob: share of the head's walk / run motion the eye follows (0 none .. 1 = all, Visor's)
    float fpSteady = 0.18f;        // [Feel] FirstPersonSteady: time constant of the steady eye point, game seconds (crouch / jump still follow)
    float fpViewX = 0.f;           // [Feel] FirstPersonViewX: arms + gun this many cm to the right in view (the eye moves left)
    float fpViewY = 0.f;           // [Feel] FirstPersonViewY: arms + gun higher in view, cm (the eye moves down)
    float fpViewZ = 0.f;           // [Feel] FirstPersonViewZ: arms + gun further away, cm (the eye moves back)
    float fovVS = 0.f;             // [Camera] FOVVitalSuit (FOVVehicle as fallback): vertical degrees in a Vital Suit (0 = LP2's VS view, 32, scaled by FOV / 45)
    float fovSwitch = 0.3f;        // [Camera] FOVSwitchTime: seconds a mode change (on foot / Vital Suit) takes to reach the new FOV
    uint8_t fovMode = 0;           // read-only (door fov.mode): 0 third person on foot, 1 first person, 2 Vital Suit
    uint8_t fpPad2[3] = {};
    float fovNow = 0.f;            // read-only (door fov.now): the mode's FOV in use (degrees, before aim zoom)
    float fpEyeRel[3] = {};        // read-only (door fp.eyeRel): steady eye - your character's position, body frame (right, up, forward), cm
    float fpHeadRel[3] = {};       // read-only (door fp.headRel): head joint - position, body frame (what Visor's eye followed)
    float fpNearNow = 0.f;         // read-only (door fp.near): the near plane in use in first person, cm
    // Optic 2026-11-08 (Chris: "give LP1 stages LP1's camera - as an option"; feel\lp1camera.cpp, camera.cpp;
    // notes\engine\camera.md "LP1 camera style"). Personal setting.
    uint8_t lp1CamStyle = 0;       // [Camera] Lp1CameraStyle: 0 Combined (LP2's camera everywhere), 1 LP1 (LP1's camera on LP1 stages)
    uint8_t lp1Stage = 0;          // set by camera.cpp (host) every gameplay frame: an LP1 stage table is loaded
    uint8_t lp1CamOn = 0;          // read-only (door lp1cam.on): 1 = the LP1 camera is applied this frame (on foot), 2 = in a VS
    uint8_t devKeys2 = 0;          // dev door dev.keys2: more test keys for LP2's key map (1 = Z, LP2's zoom in / aim)
    float lp1CamParam[7] = {};     // read-only (door lp1cam.param*): the ViewControl parameters we set last
    float lp1CamFov = 0.f;         // read-only (door lp1cam.fov): the FOV the LP1 style showed last (0 = not applied)
    float lp1CamFovWant = 0.f;     // set by camera.cpp: the mode's FOV for the LP1 style (0 = LP1 style not in use)
    uint8_t lp1CamDbg = 0;         // door lp1cam.dbg (tests): 1 no FOV write, 2 no parameters, 4 no pitch limits, 8 no sight move, 16 game's blends run
    float lp1CamFovBase = 0.f;     // set by camera.cpp: the game's FOV without zoom (45 on foot, the VS block's normal Fov)
    // VsMove2 2026-11-26: mouse path test input + counters (door dev.mouseRaw, feel.sight* / feel.turn*; mouse.cpp)
    int32_t devMouseRaw = 0;       // dev door dev.mouseRaw: raw counts added to sMouse's lX in every camera update (tests; feel.cpp MouseCounts)
    uint32_t mouseReads = 0;       // read-only: camera updates that got dev.mouseRaw counts
    uint32_t sightCalls = 0;       // read-only: SightControl updates seen by hkSight
    float sightCounts = 0.f;       // read-only: mouse x counts the raw path turned the camera by (sum, signed)
    float sightYaw = 0.f;          // read-only: yaw degrees the raw path applied (sum, signed)
    float turnCounts = 0.f;        // read-only: counts dev.turn asked for (sum, signed)
    float turnLost = 0.f;          // read-only: dev.turn counts dropped before a camera update used them
    float zoomBase = 1.f;          // read-only: the follow mode's unzoomed zoomNow the mouse sensitivity is relative to (mouse.cpp)
    // Roll 2026-11-28 (Chris: a swap during a roll contorts the body; crouched + W + C rolls at once): swapmove.cpp,
    // sprint.cpp; notes\mouse-camera-feel.md "Swap during a roll, roll out of crouch"
    bool swapAfterRoll = true;     // [Feel] SwapAfterRoll: a swap pressed during a roll (or a double roll) waits and starts right after it
    float crouchRollDelay = 0.18f; // [Controls] CrouchRollDelay: crouched, the crouch key rolls only after moving this long (s); else it stands you up (0 = roll at once)
    uint32_t swapsBuffered = 0;    // read-only: swap presses held back during a roll
    uint32_t swapsAfterRoll = 0;   // read-only: held-back swaps started after the roll
    uint32_t swapsDropped = 0;     // read-only: held-back swaps that never got a chance to start (0.5 s after the roll)
    uint32_t swapRollFrames = 0;   // read-only: camera updates with an upper-body swap motion on layer 4 during a roll (should stay 0)
    uint32_t crouchStands = 0;     // read-only: crouch-key presses from crouch while moving that stood you up (moved < CrouchRollDelay)
    uint32_t crouchRolls = 0;      // read-only: crouch-key presses that rolled
    float crouchMoveHeld = 0.f;    // read-only: seconds the move keys had been held at the last crouch-key press
};
#ifdef LPC_MODULE  // Keel (job 08): in lpc_game.dll the settings live in the host, so the menus and the module share them
Settings& SharedSettings();
#define g_set SharedSettings()
#else
extern Settings g_set;
#endif
void LoadSettings();

void MouseInstall();      // mouse.cpp
void QuickTurnInstall();  // quickturn.cpp
void BlurInstall();       // blur.cpp
void SwapMoveInstall();   // swapmove.cpp (per-frame part: SwapMoveFrame in lpc.h)
void SprintInstall();     // sprint.cpp (Stride 2026-11-02; per-frame part: SprintFrame in lpc.h)
void GrappleInstall();    // grapple.cpp (Stride2 2026-11-03): range patch + chain; called from SprintInstall
void GrappleFrame(uint8_t* model);  // grapple.cpp: camera update (from SprintFrame)
void GrappleCamera(uint8_t* ctrlCamera);  // grapple.cpp (round 6b): the camera's aim direction, camera update
float GrappleRangeCm();   // grapple.cpp: [Feel] GrappleRange in cm
bool SprintSwapActive();  // swapmove.cpp (Stride2 2026-11-03): our upper-body swap runs and [Feel] SprintSwap is on
bool GrappleShootState(uint8_t* unit);  // grapple.cpp: your character in a grapple step where GrappleShoot lets you fire
bool DoubleRollPending();  // grapple.cpp (Roll 2026-11-28): a DoubleRoll press is kept and the next roll hasn't started yet
// reloadcancel.cpp (Snap 2026-11-02), driven from swapmove.cpp
void ReloadCancelInstall();
void ReloadCancelFrame(uint8_t* model);            // camera update, after SwapUpperFrame
bool RcGateBegin(uint8_t* unit);                   // before the brain's action step: lets it run during a reload
void RcGateEnd(uint8_t* unit, int ret, bool swapStarted);  // after it: cancel the reload if an action started
void RcNoteRequest(uint8_t* unit, int mode, int step);    // the brain's request helpers (0x00901C60 / 0x00901CC0)
void FirstPersonInstall();  // firstperson.cpp (Visor 2026-11-05); per-frame part: FirstPersonBefore/After (rebuild.cpp)
void HoldMashInstall();     // holdmash.cpp (Mods1 2026-12-23): no button mashing
uint64_t HoldMashBrain(uint8_t* think, uint8_t* unit);   // sprint.cpp, around cThinkHuman::vfunc_05
void HoldMashBrainEnd(uint64_t added);

void DataPostInstall();     // datapost.cpp (Post2 2026-11-06): hold = tap speed, stand firm on slopes
void Lp1CameraInstall();    // lp1camera.cpp (Optic 2026-11-08): LP1 camera style; per-frame part in rebuild.cpp / firstperson.cpp
int ParseKeyName(const std::string& s, int def);  // feel.cpp: "LShift", "F1", "X", "Mouse4", "0xA0" -> VK code

// ---- game addresses (LP2DX11.exe 2010-08-03, unwrapped)
constexpr uintptr_t kSightUpdate = 0x008ED960;     // uCtrlCamera::SightControl update, __thiscall, 7 args, RET 0x1C
constexpr uintptr_t kQuickTurnCheck = 0x008FD230;  // uCtrlPlayer: quick-turn input -> start, __thiscall, 1 arg, RET 4
constexpr uintptr_t kQuickTurnStart = 0x008F0F30;  // uCtrlCamera: start turn (camera mode 2), __thiscall, 3 args, RET 0xC
constexpr uintptr_t kQuickTurnStep = 0x008F1990;   // uCtrlCamera: mode 2 per-frame step, __thiscall, no args, RET
constexpr uintptr_t kMotionBlurDraw = 0x0046E1C0;  // uMotionBlurFilter::vfunc_09 (draw), __thiscall, 1 arg, RET 4

// ---- game globals and the fields we touch (offsets from work\structure\class_fields.csv and the code)
inline uint8_t* Main() { return *(uint8_t**)0x018D08AC; }         // g_sMain (sPlanetMain)
inline uint8_t* PlanetPad() { return *(uint8_t**)0x018DE7F4; }    // g_sPlanetPad
inline uint8_t* PlanetMouse() { return *(uint8_t**)0x018DE828; }  // g_sPlanetMouse

// sMain time base: mDeltaTime = real elapsed time x mFps (so 1.0 = one frame at mFps), from QPC
inline float MainFps() { return *(float*)(Main() + 0x38); }        // sMain::mFps (time unit)
inline float MainMaxFps() { return *(float*)(Main() + 0x3C); }     // sMain::mMaxFps (frame limiter)
inline float MainDelta() { return *(float*)(Main() + 0x68); }      // sMain::mDeltaTime (x mGlobalSpeed)
inline float MainTrueDelta() { return *(float*)(Main() + 0x14810); }  // sPlanetMain::mTrueDeltaTime

// sPlanetPad +0xB2C: the last input came from keyboard/mouse (kept by the game's 0x0085F090)
inline bool LastInputWasPc() { uint8_t* p = PlanetPad(); return p && p[0xB2C] != 0; }

// sMouse (g_sPlanetMouse): +0x2C / +0x30 = this frame's DirectInput lX / lY times +0x9C (scale)
bool MouseCounts(float* dx, float* dy);

// uCtrlCamera::SightControl (at uCtrlCamera + 0xCF0); only the fields we use
struct SightControl {
    uint8_t pad00[0x3C];
    float pcMargin;        // +0x3C dead zone for mouse-as-stick, = (31 - mouse sensitivity option) x 400 stick units
    uint8_t pad40[0x1C];
    float margin;          // +0x5C mMargin: free-reticle margin (= ViewControl mParamNow.SightMargin)
    float marginScale;     // +0x60 mMarginScale
    uint8_t pad64[0x10];
    uint32_t reversePad;   // +0x74 mReversePad: bit 0 = invert Y, bit 1 = invert X
    int32_t padX, padY;    // +0x78 / +0x7C mPadX / mPadY: right stick this frame (+-32767)
    uint8_t pad80[0x08];
    float gunYawDeg;       // +0x88 gunner-seat yaw (camera mode 0x0B), degrees
    float gunPitchDeg;     // +0x8C gunner-seat pitch, degrees
    uint8_t accelFlag;     // +0x90 mAccelFlag
    uint8_t padMoveFlag;   // +0x91 mPadMoveFlag: the player is turning the camera this frame
    uint8_t tgtLimitMove;  // +0x92 mIsTgtLimitMove
    uint8_t forceAxisY;    // +0x93 mIsForceAxisY: yaw about uCtrlCamera::mCameraUp
};
static_assert(sizeof(SightControl) == 0x94, "SightControl layout");

// uCtrlCamera fields used here (see also game\types.h CtrlCamera)
constexpr int kCamMode = 0x234;        // uCtrlCamera::mMode (1 normal, 2 quick turn, 0x0B gunner seat, ...)
constexpr int kCamModel = 0x200;       // mpModel: followed unit (+0x1F = type category, 02 = Vital Suit)
constexpr int kCamUp = 0x160;          // mCameraUp
constexpr int kCamSight = 0xCF0;       // mSightCtrl
constexpr int kZoomLevel = 0xDA4 + 0x08;   // mZoomCtrl.mZoomLevel (u8)
constexpr int kZoomNow = 0xDA4 + 0x18;     // mZoomCtrl.mZoomNow (f32, 1 = no zoom)
constexpr int kZoomSniper = 0xDA4 + 0x24;  // mZoomCtrl.mIsSniperMode
constexpr int kRotRate = 0x2C0;        // mRot.Rad: quick-turn angular rate (rad per game frame)
constexpr int kRotTime = 0x2C4;        // mRot.Time: quick-turn time left (game frames)

double Now();  // seconds (QPC)

void VsTurnNote(float deg);   // vsturnse.cpp: the mouse turned the view this far (mouse.cpp)
void VsTurnInstall();

}  // namespace feel
