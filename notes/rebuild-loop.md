# The rebuild loop: first rebuilt functions (job 04, track B)

Date: 2026-10-30. Code: `work\dll\src\rebuild\` (framework), `work\dll\src\game\` (rebuilt functions). Tracker: `work\rebuild\tracker.csv`. Results history: `work\rebuild\verify_history.csv`.

## Summary

| | Result |
|---|---|
| Workflow | Built and working: tracker, swap-in hooks switchable per class or per function in `LPC.ini`, and verification by behaviour during real play |
| Scope | `uCtrlCamera` and its parts: **121 logic functions (98 KB)** plus 28 trivial ones (getDTI / newInstance / dtor / createProperty, marked `skip`) |
| Rebuilt | **17 functions** (1.7 KB of game code) in `dll\src\game\ctrl_camera.cpp` |
| Verified | **10 functions**: 0 mismatches over ~150,000 shadow checks, each in 2–5 situations (on foot, Vital Suit; camera modes 1, 2, 14, 16) |
| Rebuilt, waiting for coverage | 7 functions: clean so far, but they rarely run (shake reset, camera hand-off start, two parameter reads, the joint copy outside a VS); they need a session where they're called |
| Failed | 0 |
| Pace | **~30 functions/hour for small leaf functions (< 250 bytes)**; verification is batched (one ~10-minute play session checked all 17). Realistic for the remaining camera code: **60–90 hours**. See "Pace" |

## How it works

**Modes** (`game\LP2\LPC.ini`, section `[Rebuild]`):
- `uCtrlCamera=1`: our C++ runs instead of the game's for every function in that class. A per-function key (`uCtrlCamera::SetCameraLook=0`) overrides the class key.
- `Verify=1`: **shadow mode.** The game's original runs for real. In the same call, our version runs on copies of everything it touches: `*this`, pointer arguments, and pointers stored inside `*this` (e.g. the driven camera at `uCtrlCamera+0x50`), copied just before the original ran. Then bytes and return values are compared with what the original produced; floats must agree within 1e-4 relative, and pointers into copied regions are translated back. Results per function and situation go to `game\LP2\rebuild-verify.csv`, and mismatches to `LPC.log`.
- Both off: nothing is hooked; zero cost.

**Situations** are taken from the live gameplay camera:
- on foot / Vital Suit (the followed unit's type-ID category, 02 = VS)
- `uCtrlCamera::mMode`

Aiming is not detected yet; the zoom fields don't change on aim. **Verified** means: zero mismatches, and at least 5 samples in each of at least 2 real situations (`py\rebuild_merge.py` applies the rule and updates the tracker).

**The loop** (resumable): `python py\rebuild_scope.py` builds/refreshes the tracker → pick the next `todo` → decompile (scratch only, never committed) → write clean C++ against our structs (`dll\src\game\types.h`) → register it with `REBUILD_THISCALL(address, name, group, impl, bytes of this, pointer args, inner pointers, signature)` → build/install → play with `Verify=1` → `python py\rebuild_merge.py`. A `work\STOP` file stops between functions like the other jobs.

## Functions

| Address | Rebuilt as | Status | Samples / situations |
|---|---|---|---|
| 0x008DE350 | `uCtrlCamera::GetControlledModel` | verified | 21,471 / 5 |
| 0x008DEB50 | `uCtrlCamera::SetCameraLook` (camera pos/target/up, lifts the eye if pos and target are vertically aligned) | verified | 21,661 / 5 |
| 0x008DE380 | `Unit::IsHumanGroup3Special` | verified | 12,661 / 5 |
| 0x008DF1C0, 0x008DF100, 0x008DF040 | `uCtrlCamera::Param::Get44/38/56` (per-player camera parameters, rule-14 override) | verified | 11,359 / 4; 7,386 / 5; 7,378 / 5 |
| 0x008DD400 | `QuakeControl::AnyActive` | verified | 7,371 / 5 |
| 0x008DEA90 | `uCtrlCamera::VsCameraTimer` | verified | 7,371 / 5 |
| 0x008E5DF0 | `uCtrlCamera::IsModelGroup20` | verified | 7,372 / 5 |
| 0x008DE0D0 | `uCtrlCamera::Blend::Set` | verified | 7,186 / 5 |
| 0x008DEC90 | `uCtrlCamera::GetModelJoint` | rebuilt | 1,021, VS only |
| 0x008DF160, 0x008DF0A0 | `Param::Get40/58` | rebuilt | 32 / 14, on foot only |
| 0x008DD2E0 | `QuakeControl::Reset` | rebuilt | 2 |
| 0x008DD170 | `ChangePos::Start` | rebuilt | 1 |
| 0x008DD100 | `Unit::IsHumanSubtype010D` | rebuilt | 0 (not called in camera play) |
| 0x008DCF10 | `MotionCameraControl::GetParentMatrix` | rebuilt | 0 (motion cameras) |

## Pace (what WC needs for the timeline)

Measured from commit times. Job 04 started ≈ 18:32, and both tracks ran side by side.

| Phase | Time | What |
|---|---|---|
| Framework + first 7 functions | ≈ 20 min (to 18:52) | Includes two of my own bugs (below) |
| Next 10 functions | ≈ 7 min (18:52–18:59) | Small getters and state updates |
| Verification | one ≈ 10 min session (Chris playing) | Covered all 17 at once |

- **Leaf functions under ~250 bytes: ~30 per hour** to write, about 2 minutes each. Verification adds little per function, because one play session verifies everything that ran.
- **What's left in camera scope is a different kind of work:** 104 functions, 96 KB, average ~930 bytes, with **26 functions over 1 KB holding 64 KB**. The update (`0x008EA630`, 1.3 KB), the position/sight solvers (2–6 KB each), and `createProperty`-sized monsters are branchy, call many helpers and touch many fields. Expect **1–1.5 KB of code per hour** there.
- **Estimate for the whole camera:** ~60–90 hours of focused work, plus play sessions for coverage. The first 1.7 KB took ~30 minutes, but that's the easiest 2%.
- **Whole-game reality check:** game code is ~12.3 MB. At these rates, rebuilding all of it function by function is thousands of hours, so that can't be the plan. The swap-in model doesn't need it, though: the original keeps running everywhere we haven't replaced it. **Recommendation: rebuild only what we must change or own** (camera, input, HUD hooks, network seam, area/LP1 loading, the systems our modifiers touch), and leave the rest running as Capcom's code.

What was easy, and what slowed it down:
- **Easy:** leaf getters and setters, flag checks, struct copies. Our recovered structs made these read like plain C++.
- **Slow, a calling-convention trap:** the decompiler shows a `__thiscall` that ignores `ecx` as a cdecl function. Hooking one that way left the stack 4 bytes off and crashed in verify mode (`0x008DE380`). **Rule now: always check the function's `ret n`.**
- **Slow, game automation:**
  - menu navigation by injected keys is brittle (arrows need the "extended key" flag)
  - window capture stalls during benchmarks
  - **aiming isn't reachable with my key injection**
  - **Chris playing is by far the best coverage source.** One session covered VS in modes 1, 14 and 16.
- **Slow, coverage:** functions that run only at transitions (shake reset, camera hand-off) need targeted situations. A "coverage list" per session would help.
- **My bugs found along the way:** the calling-convention crash above, and `SkipIntros` bypassing the logo scene, which turned out to do start-up work and left the main menu black. Fixed by jumping the logo scene's own state machine to its last step, as the game's benchmark mode does.

## Checklist for Chris (rebuilt camera on vs off)

1. In `game\LP2\LPC.ini` under `[Rebuild]`, set `uCtrlCamera=1` and `Verify=0`. The 17 rebuilt camera functions now run instead of Capcom's.
2. Start the game → Campaign → Connection Type: Offline → Create Game → Start Game → Begin the Mission: Yes. Play the prologue for a few minutes: walk, turn, jump, get into a Vital Suit.
3. Quit, set `uCtrlCamera=0`, and play the same stretch again.
4. It should feel **identical**: same camera distance, same following, same VS camera. If anything feels different, or the game crashes, send WC `LPC.log` and the newest file in `game\LP2\crash\`.
5. Optional: `Verify=1` while playing also records more coverage. Afterwards I run `py\rebuild_merge.py`.

## Track C

Not started; the time went to tracks A and B:
- **OSF questions:** `rScrList` type dispatch, `controlStatus` / `setSplit` / `setPS3`
- **`FOVVehicle`:** `VsCameraTimer` (`0x008DEA90`) shows how to tell the VS camera from the on-foot one (followed unit category 02), so a separate VS FOV is now straightforward

## What next

1. Another play session with `Verify=1` that covers aiming, cutscene hand-offs and dying/respawning, to verify the 7 `rebuilt` ones. Add aim detection (find the aiming flag in `uCtrlCamera`).
2. Next camera batch: the remaining small helpers (< 300 bytes, ~40 functions), then the update `0x008EA630`, which unlocks real camera options (distance, height, shoulder swap, shake) as our code instead of patches.
3. Decide with WC which systems are "must own", and size the timeline on those, not on the whole exe.
