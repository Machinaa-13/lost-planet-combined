# Mouse and camera feel (job 06, track B)

Date: 2026-10-31. Teammate: Grapple. Code: `work\dll\src\feel\` (`feel.h`, `feel.cpp`, `mouse.cpp`, `quickturn.cpp`, `blur.cpp`). Decompiled output stayed in `work\scratch\grapple\`.

**State: built, not yet run.** The full DLL with `src\feel\*.cpp` added compiles and links (test build in my scratch folder). Main has to wire it in (two lines, see "Wiring"); Chris tests it with the checklist at the end.

## Summary

| Complaint / step | Cause found | Fix built | LPC.ini |
|---|---|---|---|
| Slight dead zone | **Two dead zones.** (1) The PC mouse becomes a fake right stick, and the game subtracts a dead zone of `(31 - mouse sensitivity option) x 400` stick units every frame. One mouse count is 700 units, so several counts per frame are thrown away, and more of them at higher fps, where each frame carries fewer counts. (2) The **free reticle**: `SightControl::mMargin` lets the aim point drift inside a margin before the camera follows | Raw mouse counts rotate the camera directly, with no stick, dead zone or acceleration. Locked-centre reticle (margin 0) | `[Mouse] RawMouse=1`, `[Feel] Reticle=Locked` |
| "Shake" when turning | (1) Motion blur (already seen on Chris's screenshots, `MotionBlurQuality=HIGH`). (2) **The mouse turn per count scales with frame time.** The fake stick value from each frame's delta is multiplied by `mDeltaTime` again, so 120 fps gives half the turn per count of 60 fps, and every frame-time wobble becomes an uneven turn. (3) An acceleration ramp on the mouse speed | Blur off everywhere. Raw mouse = fixed degrees per count at any frame rate | `[Feel] MotionBlur=0` |
| Quick turn spins absurdly fast | **Not frame-rate dependent.** It runs on the camera unit's own delta time (real time from QPC). It is simply very fast by design: 90° in 5 game frames, and it may snap further to a nearby enemy | Unbound on mouse/keyboard by default, kept on controller, optional duration in real seconds, every turn's real duration logged | `[Feel] QuickTurnMouseKeyboard=0`, `QuickTurnController=1`, `QuickTurnTime=0` |
| Frame-rate audit | The engine has a variable timestep: everything I checked is scaled by delta time. The mouse path was the one per-frame offender | See "Frame-rate audit" | |

## How the game turns the camera (addresses)

Per frame, in this order:

1. **`sMouse::vfunc_06` `0x00693320`** → `0x00693110` reads DirectInput with `GetDeviceState(DIMOUSESTATE2)`.
   - `sMouse +0x20/+0x24`: cursor position
   - `+0x2C/+0x30/+0x34`: lX / lY / wheel, times the scale at `+0x9C`
   - The overlay's DirectInput hook zeroes these while F1 is open.
2. **`sPlanetPad` `0x00860C60`** (called from `sPlanetPad::vfunc_06` `0x00861F20`) turns those into `mMouseMove` (+0xBD8) = `(max(1, 1280/viewport width) x 700 x lX, x 500 x -lY)`. Viewport width is `g_sCamera` viewport 0.
   - It sets `+0xB31` ("mouse moved").
   - `0x0085F090` keeps **`sPlanetPad +0xB2C` = "last input was keyboard/mouse"**. A pad press clears it.
   - The PC virtual pad is `mPad[1]` (`sPad +0x34 + 0x2C0`; Rx at +0x1A8, Ry at +0x1AC).
   - `mIsMouse2StickNative` (+0xB32) is only ever written by the constructor. Nothing reads it.
3. **`uCtrlPlayer` `0x008FE790`** copies the player's right stick into `SightControl::mPadX/mPadY` (`uCtrlCamera +0xD68/+0xD6C`).
   - Source: `cPlayer::mPad` (`cPlayer::PlPad` at +0x3B0) Rx/Ry at cPlayer +0x3E8/+0x3EC.
   - The player list is `DAT_01852080[16]`.
   - Only in hacking-enemy mode (`cPlayer +0x6BA/+0x6BB`) does it read `sPlanetPad` `mPad[1]` instead.
4. **`uCtrlCamera::vfunc_06` `0x008F82E0`** is the camera's per-frame update.
   - It calls `0x008F4E30(1)`, which sets the sight parameters for the character and the mouse options.
   - `SightControl +0x3C` = PC dead zone `(31 - cInfoConfig.mMouseSensitivity) x 400`.
   - `+0x24/+0x28` = PC speed and maximum from `mMouseSpeed`; `+0x34/+0x38` = PC acceleration and acceleration time.
   - `0x008E8A60` sets `mMargin` (+0xD4C) = `ViewControl mParamNow.SightMargin` (+0xACC) for camera types < 16, and **0 for camera types 16–31**. The game has its own no-margin camera type.
   - Then it dispatches on `mMode` (+0x234): 1/0x0B → `0x008F6DD0`, 2 → `0x008F1990` (quick turn), …
5. **`0x008F6DD0`** (mode 1, normal) calls **`SightControl` update `0x008ED960`**.
   - Signature: `__thiscall(SightControl*, basis[16], sight, p4, pivot, tgtDist, zoomScale, uCtrlCamera*)`, RET 0x1C.
   - Steps: dead zone `0x008E48C0` → response curve `0x008DE010` (off on PC) → invert (`mReversePad` +0x74) → acceleration ramp on `mSpdNow` → rate = `mSpdRateX/Y x mMoveScale x stick x zoomScale x 1.6`.
   - Rotation: **yaw about the basis up axis (row 1, or `mCameraUp` if `mIsForceAxisY`) by `-rate x sMain::mDeltaTime`, then pitch about the basis right axis (row 0) by `+rate x dt`**. That is a quaternion product and an ordinary right-handed rotation of `sight - pivot`.
   - Then distance = `tgtDist`, and the pitch limits (`0x008E3E60`, `mLimitUp/DownAngle`) apply.
   - Mode 0x0B (gunner seat) instead accumulates absolute degrees in `SightControl +0x88/+0x8C` and clamps them to `mGunnerLimitDegX/Y`.
   - Back in `0x008F6DD0`, `0x008F3E30(target, margin x marginScale)` / `0x008EA270` place the camera target relative to the sight. **Margin 0 means the camera target is the sight**, i.e. a centred reticle.
   - `mPadX/Y` are cleared at the end.
6. Time base (`sMain::vfunc_06` `0x0045BFBC`):
   - **`mDeltaTime` = QPC elapsed time x `mFps`** (+0x38; `sPlanetMain` resets it to 29.97). 1.0 = one frame at mFps.
   - The frame limiter waits until `dt >= mFps / mMaxFps` (+0x3C).
   - dt is clamped to `mDeltaTimeLimite`, then multiplied by `mGlobalSpeed`.
   - `sPlanetMain::mTrueDeltaTime` (+0x14810) = the same dt before the 2-frame clamp (`0x008535E0`).
   - Units get `cUnit::mDeltaTime` (+0x14) = `dt x move-line speed` (`sUnit::vfunc_08` `0x004A1554`).

## What's built

All hooks were checked for `ret n`, and none collide with existing hooks (FOV `0x008DE150`, camera update `0x008EA630`, the 17 rebuilt camera functions). **If the rebuild track later rebuilds `0x008ED960`, `0x008F0F30`, `0x008F1990` or `0x008FD230`, it has to merge with these hooks.**

| Hook | Address | What it does |
|---|---|---|
| SightControl update | `0x008ED960` (RET 0x1C) | **Locked reticle:** `mMargin = 0` before the camera uses it. **Raw mouse:** while the last input is keyboard/mouse, `mPadX/Y = 0` (drops the game's mouse-as-stick). Then the sight is rotated about the pivot by counts x degrees per count, with the same axes, order and signs as the game's stick code. The game's code then runs with zero stick, so pitch limits, distance and flags still apply. Gunner seats (mode 0x0B): degrees are added to the seat's yaw/pitch, and the game clamps them. Sets `mPadMoveFlag` while turning. Respects the game's own invert option (`mReversePad`). Controller input is untouched |
| Quick-turn input | `0x008FD230` (RET 4) | Returns "no turn" for keyboard/mouse (`QuickTurnMouseKeyboard=0`) or controller (`QuickTurnController=0`) |
| Quick-turn start | `0x008F0F30` (RET 0xC) | `QuickTurnTime>0`: duration in real seconds (converted with `mFps`) |
| Quick-turn step | `0x008F1990` (RET) | Measures and logs each turn's real duration (Diagnostics only) |
| Motion blur draw | `0x0046E1C0` `uMotionBlurFilter::vfunc_09` (RET 4) | Skipped. Covers `uInGameMotionBlurFilter` (gameplay) and `uEventMotionBlurFilter` (cutscenes), which both call it. This is what the game itself does at `MotionBlurQuality=NONE` (config value 8; in-game, LOW = 4 already skips it). `Config.ini` is not changed, so PC SETTINGS can't save our value back |

**Mouse source:** these are the same DirectInput counts the game reads (`sMouse +0x2C/+0x30`, divided by its scale +0x9C).
- DirectInput's mouse is built on Windows Raw Input. Its relative deltas are the raw device counts, with no Windows pointer acceleration and no "Enhance pointer precision".
- **Registering our own Raw Input for the mouse in this process would take the registration away from DirectInput** (one target window per device type per process) and kill the game's menu mouse. So the "Raw Input" requirement is met through the game's own device: 1:1 counts, no dead zone, no acceleration, no frame-time scaling.
- One-frame latency at most, the same as the game.

**Situations:**
- **Vital Suit**: followed unit category 02 (unit +0x1F).
- **Aiming**: `mZoomCtrl` zoom level ≠ 0, sniper mode, or `mZoomNow` > 1.01. **Unverified:** job 04 saw zoom fields not change, but its key injection couldn't aim. The log records each transition, so the first session shows whether aiming is detected.

### Wiring for main

1. `build.bat`: add `src\feel\*.cpp` to `SRC`.
2. `main.cpp`: `#include "feel/feel.h"`, and call `FeelInstall();` in `Init()` after `IntroInstall();` (any point after `MH_Initialize`).

No DirectInput or overlay callback is needed.

### LPC.ini keys (all optional; defaults shown)

```ini
[Mouse]
RawMouse=1            ; 1 = mouse counts straight to the camera; 0 = the game's mouse-as-stick
Sensitivity=0.05      ; degrees per mouse count, on foot
AimSensitivity=0.035  ; degrees per count while aiming / zoomed
VSSensitivity=0.05    ; degrees per count in a Vital Suit (and its gunner seats)
AimScaleWithZoom=1    ; also divide by the zoom factor (scopes)
VerticalScale=1       ; vertical / horizontal ratio
InvertY=0             ; on top of the game's own invert option
[Feel]
Reticle=Locked        ; Locked = camera turns the moment the mouse moves; Free = original drifting reticle
MotionBlur=0          ; 0 = off everywhere incl. cutscenes; 1 = the game's PC SETTINGS value
QuickTurnMouseKeyboard=0
QuickTurnController=1
QuickTurnTime=0       ; seconds per quick turn; 0 = the game's 5 game frames
Diagnostics=1         ; "feel:" lines in LPC.log
```

The default sensitivity (0.05°/count ≈ 0.022 x 2.3 in Source-engine terms) is a guess. The sight-speed tables are loaded at run time, so the game's own speed can't be read from the exe. With `RawMouse=0`, the log prints the game's measured feel ("game mouse feel … deg per count") every 10 s, so one session gives the number to match.

**Diagnostics** (in `LPC.log`, prefix `feel:`):
- the time base (mFps, mMaxFps, dt and fps)
- the PC dead zone in counts per frame
- margin values
- on foot / aiming / VS transitions
- each quick turn's angle, frames and real seconds
- the game's measured mouse speed when `RawMouse=0`

## Quick turn (step 4)

- **Input:** `0x008FD230` asks `cThinkPlayer` vfunc_177 (right, −π/2) / vfunc_176 (left, +π/2) / vfunc_175 (π, pad layouts only).
  - On keyboard/mouse these are the key-config actions `<ACT_TURN_R>` (id 6) / `<ACT_TURN_L>` (id 5), as `cPlayer::PlPad mTrg` bits 0x10000 / 0x20000 (trigger = edge, so holding doesn't repeat).
  - Pad control type 3 uses a stick flick plus a button; types 4–7 use AI commands 4/5/6.
- **Start:** `0x008F0F30(time 5.0, angle, snap)`. `0x008E8ED0` snaps the final direction to the nearest enemy within ~10°/30°/40° cones up to 500 units, so the turn can be more than 90°. Then `mRot.Rad = angle / time` (+0x2C0), `mRot.Time` (+0x2C4), mode 2.
- **Step:** `0x008F1990` turns by `mRot.Rad x cUnit::mDeltaTime` and stops when the time runs out.
- **Verdict:** the duration is real time at any frame rate. **5 game frames = 5 / mFps s**: 0.167 s if mFps is 29.97 (≈540°/s), 0.083 s if 60. The log will say which. "Absurdly fast" is the design, not a frame-rate bug. Unbinding it on M/K is the default. `QuickTurnTime=0.3` would give a calmer turn on controller.

## Frame-rate audit (step 5)

**Engine model:** variable timestep. `sMain::mDeltaTime` comes from QPC, units get `dt x line speed`, and `mTrueDeltaTime` is the same dt. Most game code multiplies by one of these. What I checked:

| System | How it advances | Above 60 fps |
|---|---|---|
| Mouse look (fake stick → SightControl) | per-frame delta x dt, plus a per-frame dead zone | **Broken:** turn per count ∝ 1/fps, jitter, a bigger dead zone. **Fixed** (raw mouse) |
| Stick look (controller) | rate x `mDeltaTime` | OK |
| Free-reticle margin | follow uses camera dt | OK (now off by default) |
| Quick turn | `cUnit::mDeltaTime` | OK, just fast |
| Camera-up smoothing `0x008E6CA0`, VS camera timer `0x008DEA90`, camera timers `0x008DD1F0`, `0x008DD500`, `0x008E51F0` | `mTrueDeltaTime` / `mDeltaTime` | OK |
| Mouse double-click timer (`sPlanetPad`) | `mTrueDeltaTime` (15 = 0.5 s) | OK |
| Mouse/key repeat (`sMouse`) | `sMain::mTimer` (ms) | OK |
| Flash HUD/menus (`uFlash::vfunc_06` `0x0077B6B0`) | unit `mDeltaTime` | OK |
| Cloth / soft body (`uSimSoftBody::vfunc_07` `0x00701B30`) | `dt / mFps` seconds, fixed sub-step `Sim TimeStep` (+0x7DA0) | OK |
| Animation, character movement | unit dt (move-line speed) | OK by design; not measured |
| Pad vibration (`sVibMgr::vfunc_06` `0x00877050`, `mVibTime` u16, FSM "Frame" counts) | not settled; counts look frame-based | **Candidate:** rumble may end sooner at high fps. Only felt on controller |
| Havok rigid bodies, effects/particles | not checked | **Candidates for a play test:** debris and ragdoll speed, effect lifetimes |
| Frame limiter (`sMain::vfunc_06`) | `Sleep(n-1)` then busy-wait to `mFps / mMaxFps` | Even pacing in principle. If the shake survives blur off + raw mouse, frame pacing is the next suspect |

**Fixed:** the one Chris notices (mouse look). **Listed, not fixed:** rumble duration, and Havok/effects (unverified).

## Checklist for Chris

Start `game\LP2\LP2DX11.exe`. Campaign → Connection Type: Offline → Create Game → a chapter where you're on foot (then one with a Vital Suit).

1. **New feel (defaults, no LPC.ini changes):**
   - Move the mouse very slowly: the camera moves at once, with no drift before it follows.
   - The reticle stays dead centre.
   - Fast and slow flicks cover the same angle for the same hand movement.
   - Turning looks clean, with no smear at the screen edges.
2. **Up/down direction:** pushing the mouse forward looks up, unless you use the game's invert option. If it's backwards, set `[Mouse] InvertY=1` and tell WC (it means my sign is wrong).
3. **Speed:** adjust `[Mouse] Sensitivity` (0.03 = slower, 0.08 = faster). Aim with the right mouse button: `AimSensitivity`. In a Vital Suit: `VSSensitivity`.
4. **Blur on/off:** `[Feel] MotionBlur=1` brings back the game's blur (PC SETTINGS value), `0` = off. Check a cutscene too: no blur with 0.
5. **Old vs new mouse:** `[Mouse] RawMouse=0` + `[Feel] Reticle=Free` = the original feel. Compare a few slow and fast turns. Leave it on for a minute, then send `LPC.log` (it measures the old speed, so the new default can match it).
6. **Quick turn:**
   - Keyboard: the quick-turn keys (PC SETTINGS key config: turn left/right) do nothing.
   - Controller: the quick turn still works.
   - `QuickTurnMouseKeyboard=1` brings it back on keyboard. `QuickTurnTime=0.3` makes it slower.
7. **Still shaking?** If turns still look jerky with blur off and raw mouse on, say whether it's the whole picture or only the character/world. That tells camera smoothing apart from frame pacing.
8. Send WC the `feel:` lines from `LPC.log`, plus any crash file.

## Pace (estimate vs actual)

Estimates were set per step at the start using the pace rule. Actuals are approximate (I didn't keep timestamps), measured in probe runs (~20–25 s each, 36 runs).

| Step | Estimate | Actual | Notes |
|---|---|---|---|
| 1+2 Find the mouse → camera path, SightMargin, build raw mouse + locked reticle | 3 h | ~2.5 h | Most of it was tracing the stick through sPlanetPad → cPlayer → SightControl and checking the quaternion convention |
| 3 Motion blur | 1 h | ~0.3 h | Config flag values + one shared draw function |
| 4 Quick turn | 1.5 h | ~1 h | Found through the key-config strings → cThinkPlayer slots 176/177 → `0x008FD230`. Verdict: already real time |
| 5 Frame-rate audit | 2 h | ~0.5 h | Static only: time base + spot checks. Havok/effects left as play-test candidates |
| 6 Notes | 0.5 h | ~0.3 h | |

## Open questions / next

- First session: confirm the yaw/pitch signs, the aiming detection, and `mFps` (29.97 vs 60) from the log.
- If Chris wants it: per-situation FOV for VS (`FOVVehicle`) can use the same VS detection.
- Camera options (distance, height, shoulder swap) live in `ViewControl` `mParamNow` (CheckDist, PosDist, TgtDist, CenterOfsX/Y, Fov at `uCtrlCamera +0xAC0…+0xAD8`). They're set every frame by `0x008E8A60`, so the same hook pattern works there.

## Chris's test (2026-10-31, evening)

Chris played LP1 s211 with the defaults (raw mouse, locked reticle, motion blur off, quick-turn off on M/K): **"it all works as intended"**. So: no dead zone, no turn shake, vertical direction correct (`InvertY=0`), and the speed is fine at `Sensitivity=0.05`. Not yet covered: aiming and Vital Suit sensitivity, and quick-turn on a controller.
