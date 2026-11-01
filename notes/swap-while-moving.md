# Swapping weapons without stopping (2026-10-31)

Chris: switching weapons (mouse wheel up) or to T-ENG stops the character. V1 "Modern feel" item. Code: `work\dll\src\feel\swapmove.cpp`.

## What the game does (measured on Chris's player while he ran and swapped; `work\scratch\unlock\swapsample.py`, `snap.py`)

- `uCharacter::mActNo` (+0xB78) is two bytes: mode, then step. `mRno` (+0x18) holds four bytes: 1 = active, mode, step, phase (+0x1B).
- Requests go through `mActReqNo` (+0xB7C), set via `uCharacter::vfunc_58/59` (vtable +0xE8/+0xEC); `uHuman::vfunc_60` applies them.
- **Running** = mode 0, step 2 (0x0200).
- **Gun swap** = mode 2, step 0x0B (put away) then 0x0C (draw), about 0.67 s; the hand slot (+0x1688) changes at the start of 0x0C.
- **T-ENG swap** = mode 2, steps 0x28/0x29, about 0.9 s.
- **Dispatch:**
  - `uCharacterBase` slot 57 (0x009B5570) switches on mode: mode 0 → vtable slot 92 (+0x170, the player's 0x00C594E0), mode 2 → slot 94 (+0x178, `uHuman::vfunc_94` 0x00C613F0).
  - Mode 2 step N → vtable 0x8A8 + 4N, i.e. slot 554 + N. 0x0B → `uHuman::vfunc_565` (0x00C4D0D0), 0x0C → `vfunc_566` (0x00C4D1C0). When `mUCharFlag2 & 0x10000` is set, slots 567/568 are used instead.
  - T-ENG 0x28 → `vfunc_594` (0x00C61BA0, a multi-phase state machine), 0x29 → `vfunc_595`.
- **The swap steps:**
  - They zero `mSpd` (+0xC30) and play motion 0x146 (0x1E4 when `mStatus` +0xCC0 has bit 0x200) on the **base** layer via vtable +0x38C `(motion, blend 10.0, start frame, mBaseMotSpd, flags)`.
  - Put-away ends at frame 4.0; draw starts at frame 4.0 and ends on the layer's "finished" flag.
  - The end call is vtable +0x114 `(0x100, 0)`.
- **Animation layers:** `uModel::mMotion[8]` at +0x2A0, 0x100 each: motion number +4, flags +8 (bit 0 = finished), control +0xA, frame +0x18.
  - A **reload while running** (`uHuman::vfunc_532/533`) keeps mode 0 and plays its motions on overlay layers 4/5 via vtable +0x390 `(layer, motion, blend, start, speed, flags)`.
  - During a swap, layers 1–3 go to 0xFFFF.

## What's in the build

- **`[Feel] SwapWhileMoving=1` (default, works):** a momentum carry. While a swap step runs and W/A/S/D is held, the horizontal velocity from the last moving frames keeps being applied, measured at 3.7–3.8 m/s. You keep moving, but the body plays the standing swap animation, so it looks like a glide ("rolling stop"). Keyboard only.
- **`[Feel] SwapUpperBody=1` (experimental, off):**
  - Hooks 565/566 for your own character when a swap starts while moving. It plays the swap on layer 4, leaves the base layer and `mSpd` alone, and each frame also runs the mode-0 handler with the action state saved and restored.
  - Result: no crash, and the swap completes, but **you still stop (0.0 m moved)**.
  - Cause, most likely: the swap sequence (request put-away → wait → attach the new weapon → request draw → hand back) is driven by the character's `cThink`, which withholds movement input while it runs. The requests come from cThink code (no constant pushes in uHuman code).
  - The first try crashed: `0x009AAF00` is `__thiscall` on the character (reads +0xD84) and was called without it.

## Next (about a day)

- Find the cThink swap sequence for the player (`cThinkPlayer`; it ends in the attach call `0x009D3F80`, which is called from `cThink::vfunc_96` / `cThinkHuman::vfunc_05`).
- For your own character while moving: keep mode 0, play the swap on layer 4 like a reload, do the attach at the halfway frame ourselves, and don't let the think block movement input.
- Then the T-ENG variant, and the controller's left stick for the momentum carry.
