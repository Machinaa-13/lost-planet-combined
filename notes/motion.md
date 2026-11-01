# Motion (LMT) and animation layers (Kinesis, 2026-11-01)

Context: swapping weapons while running (`notes\swap-while-moving.md`, `work\dll\src\feel\swapmove.cpp`). Static analysis on a private Ghidra copy (`ghidra-copies\kinesis`, read-only). The game was not started. Probe outputs are in `work\scratch\kinesis\` (gitignored).

## Short answer

- **Hypothesis confirmed.** Layers have no joint mask. The mask is implicit: a layer only drives the joints its motion has tracks for. The swap motion 0x146 has tracks for the whole body plus a constant root-translation track. On layer 4 it replaces the run cycle's legs and drives the root motion to zero, so you stop.
- **Capcom already ships the upper-body swap: motion `0x99C`** (bank 9, `hmf8_9000`; uHuman loads it for every human).
  - It is played on layer 4 by `uHuman::vfunc_567/568`, the variants of the put-away/draw steps used when `mUCharFlag2 & 0x10000` is set.
  - It has 41 frames and bones 8–21 only. Its pose matches 0x146's upper body to within 0.16°.
- **Generated anyway** (`work\motion\upper_body.py`), for the cases Capcom doesn't cover, as new motions in bank 1:

| Motion | From | What |
|---|---|---|
| **0x1F6** (502) | 0x146 | Gun swap, upper body. Same pose as 0x99C, but keeps 0x146's cancel events (see speed). |
| **0x1F7** (503) | 0x1E4 | Gun swap when `mStatus & 0x200`. No Capcom equivalent. |
| **0x1F8** (504) | 0x1F4 | T-ENG swap, upper body. |
| **0x1F9** (505) | 0x1F5 | T-ENG swap when `mStatus & 0x200`. |

  - File: `game\LP2\nativePC\lpc\motion\hmf8_1000_lpc.lmt`, a copy of bank 1 with 4 slots appended (246 → 250).
  - Table: `game\LP2\nativePC\lpc\redirect_motion.txt`, one line, every scene:
    `rMotionList<TAB>motion\hm\hmf8\hmf8_1000\hmf8_1000<TAB>lpc\motion\hmf8_1000_lpc<TAB>*`
  - To enable it, append the table to `LPC.ini [LP1Test] Redirect=` (`…;lpc\redirect_motion.txt`). Not done here (shared install).
- **Speed is not a speed bug.**
  - Motion frames are 30 per second at speed 1. Evidence: the T-ENG swap is 27 frames and measured 0.9 s; our full 41-frame layer-4 playback was measured at 1.34 s.
  - The game's gun swap is 0.67 s because the brain cancels it at frame 20: 0x146's event bits `0xF0000000` start at frame 20.
  - The brain's movement code `FUN_00927B20` resumes movement as soon as the base layer's current event bits (unit +0x370 = layer 0 +0xD0) contain `0x80000000`.

## Where the motions live

- Humans use the shared motion set `motion\hm\hmf8\hmf8_<bank>000\hmf8_<bank>000`.
  - Banks 0–9 are in `nativePC\arcXmlTmpPC\aPowerOn.arc`. Bank A is in `ID_CORE_PC` and `aArea_6_18`; bank B is in the lobby areas.
  - `uHuman::vfunc_41` (0x00C58390 → 0x00C3FC90) registers banks 0–9 through `FUN_00F8E940(path, bank)` → `getResource(rMotionList, path, 1)`.
  - `uHmCustom` (customize screen) only registers banks 0, 1, 6, 7, 8 and B.
  - `uHm22` (the player) derives from uHuman and has no motion file of its own. `model\hm\pl00\pl00` is a 23-joint proxy skeleton that shows the bone IDs.
- **Motion number = bank << 8 | index**: `(no >> 8) & 0xF` selects `uModel+0xAD4[16]` (the rMotionList per bank), and `no & 0xFF` indexes that LMT.
  - Sources: `FUN_00522330` and the checks in `uCharacterBase::vfunc_227/228`.
  - So 0x146 = bank 1 index 0x46, and 0x99C = bank 9 index 0x9C.
- Bone IDs (`pl00`, bone ID → parent):
  - 0 centre/hips; 1 lower body; 2 → 3 → 4 right leg; 5 → 6 → 7 left leg.
  - 8 upper-body root (parent 0); 9 chest; 10 neck; 11 head.
  - 12–15 right arm and hand; 20 right weapon point; 16–19 left arm and hand; 21 left point; 100 back.
  - 26–31 (in some motions) are not in pl00 (fingers, probably).

| Motion | Frames | Rotation bones | Position bones | Root |
|---|---|---|---|---|
| 0x146 gun swap | 41 | 1, 4, 7, 8–21 | 0, 2 (IK 0x29), 4, 5 (IK 0x29), 7, 20, 21 | root_pos (constant 0) |
| 0x1E4 gun swap (mStatus 0x200) | 41 | same | same | root_pos |
| 0x176 / 0x17B / 0x17C reload | 26 | 8–21 | 20, 21 | none |
| **0x99C** Capcom upper-body swap | 41 | 8–21 | 20, 21 | none |
| 0x156 run cycle | 20 | 1, 4, 7, 8–21 | 0, 2, 4, 5, 7, 20, 21 | root_rot, root_pos (252 cm per cycle) |
| 0x1F4 / 0x1F5 T-ENG swap | 27 | 1, 4, 7, 8–21 | 0, 2, 4, 5, 7, 20, 21 | root_rot, root_pos |

## LMT v0x38 format (`work\motion\lmt.py`)

Full field list in the module docstring.

- **Layout:** header and offset table (padded to 16), then 0x150-byte motion headers, then per motion: the track array (0x24 each), each track's key buffer and bounds, and the 4 event-group run lists.
- **Track:** compression, usage (0 rot, 1 pos, 2 scale, 3 root rot, 4 root pos), joint type (0x29 = leg IK goal), bone ID (255 = root), weight, buffer size/offset, reference (= first key), bounds offset.
- **Key encodings:**
  - 1 / 2: constant vec3 / quat (reference only).
  - 3: float vec3 + u32 frames.
  - 4 / 5: u16 / u8 vec3 + frames, value = add + mult · v / max.
  - 6: quat 4 × s14 / 4096 + u8 frames (w in the low bits).
  - 7: quat 4 × u7 with bounds + u4 frames.
- **Events:** per group, runs of (u32 bits, u32 frames). Group 0 carries the action windows (`0x80000000` can move, `0x40000000` / `0x20000000` / `0x10000000` other cancels, checked by the cThink code).
- **Writer:**
  - All 12 hmf8 banks round-trip byte for byte. Across the game, 2,673 of the 2,689 unique LMTs do.
  - The 16 that don't (some ak/vs/event lists) contain unreferenced dead blocks: 13,808 bytes in `ak04`, exactly the size difference. The writer drops them, which changes nothing functionally.
  - Key data shared between motions is kept shared, as Capcom's tool does. The generated motions point at their source motion's key buffers, so the file only grows by 4 headers and 4 track arrays.

## How uModel plays layers (decomp; addresses in the LP2 exe)

- **`FUN_004F29B0`** (layer, motion, blend, start, speed, attr) is behind vtable +0x38C (layer 0) and +0x390 (layer n). It sets:
  - +4 motion, +8 state = 2 ("new").
  - +0xC blend frames, +0x14 weight.
  - +0x18 frame, +0x20 frame max, +0x28 speed, +0xA attr.
  - +0xC0.. event group pointers, +0xD0.. current event bits.
- **`FUN_004F11A0`** handles new layers. It **clears the layer's per-joint bindings** (+0xF0, 0x60 per joint: rot/pos/scale track pointer + weight) and the root bindings (+0xA0 / +0xB0).
- **`FUN_004F1850`** then binds only the tracks the motion has, each with its weight.
- **`FUN_004F2C40`** evaluates and blends:
  - Layer 0 writes every joint.
  - Layer k > 0 lerps or slerps each joint toward its own value by **track weight × layer weight (+0x14)**, so a joint without a track is untouched.
  - Root motion works the same way: layer k lerps the accumulated root delta by root-track weight × layer weight, unless attr bit 0x1 is set.
- **`FUN_004F6420`** advances the frame: frame += speed × unit `mDeltaTime` (+0x14), unless attr 0x10 is set. It also sets state bit 0 (finished) / bit 2 (wrapped or clamped) and updates the event bits.
- **attr bits seen:**
  - 0x1: layer ignored for root motion (also added automatically by vfunc_227/228 when `FUN_009AAF00()` and vfunc +0x394).
  - 0x4: no loop / clamp (automatic when loop frame < 0).
  - 0x10: frame frozen (567 sets it to end the put-away).
  - 0x40: motion has scale tracks.
  - 0x100: mirrored (uses the joints' symmetry partner and flips the rotation).
  - 0x800: integer frames.

## The game's own swap steps (for the v4 code)

- **Dispatch correction:** mode 2 is dispatched by `uHuman::vfunc_94`'s switch. Not every step is slot 554 + N.
  - Gun: 0x0B → +0x8D4 (565), 0x0C → +0x8D8 (566); with `mUCharFlag2 & 0x10000`: +0x8DC (567) / +0x8E0 (568).
  - **T-ENG: 0x28 → +0x8E4 = `uHuman::vfunc_569` (0x00C4D5B0), 0x29 → +0x8E8 = `vfunc_570` (0x00C4D6A0).**
  - `vfunc_594/595` (0x00C61BA0 / 0x00C4D9B0) are something else (a jump/landing sequence: 0x4D, 5/0x204, 0x8C, 0x53/0xC; and 0x50 / 0x1F3).
- **Gun, base layer (565/566):**
  - Put-away: 0x146 (0x1E4 if `mStatus & 0x200`), blend 10, start 0, `mBaseMotSpd`, attr 0. It ends at frame ≥ 4.0 (`DAT_016F7BEC`).
  - Draw: same motion, start 4.0, attr 4. It ends on finished, or earlier when the brain cancels at frame 20.
- **Gun, layer 4 (567/568, Capcom's upper-body variant):**
  - Plays 0x99C on layer 4 with blend 10, attr 4, and clears layers 5–7 (0xFFFF, blend 10) if they are in use.
  - Put-away ends at layer-4 frame ≥ 4.0 (then sets attr 0x10).
  - Draw restarts 0x99C at frame 5.0 (`DAT_0136AED8`). It ends on layer 4 finished, then clears layer 4 (0xFFFF, blend 10).
- **T-ENG (569/570):**
  - Motion 0x1F4 (500), or 0x1F5 if `mStatus & 0x200`.
  - Put-away until frame ≥ 10.0 (`DAT_0136EDE8`); draw from 10.0 with attr 4, ending on state & 5.
  - 27 frames, no cancel window: 0.9 s, as measured.
  - The brain (cThinkHuman::vfunc_05 case 6) attaches `mpWp[5]` to slot 1 (`FUN_009D3F80(unit; mpWp[5], 1, 0)`) and requests step 0x29.
- **Suggested for swapmove v4:**
  - Gun: 0x1F6 (or 0x1F7 when `mStatus & 0x200`), or Capcom's 0x99C, on layer 4 with attr 4. Attach at frame 4 and keep playing; there is no need to restart the motion.
  - End the swap when `*(uint32_t*)(layer4 + 0xD0) & 0x80000000` is set (0x1F6/0x1F7 only, from frame 20; with 0x99C use frame ≥ 20.0). Then fade layer 4 out with `(4, 0xFFFF, blend 10)`. That gives the game's 0.67 s.
  - T-ENG: 0x1F8 / 0x1F9, attach at frame 10, end on finished.
