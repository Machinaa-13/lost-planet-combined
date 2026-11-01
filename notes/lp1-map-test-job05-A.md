# Job 05 track A: LP1 collision in LP2, walk test

Date: 2026-10-30. Track A of `notes\cc-prompt-05.md`. The main session merges this into `lp1-map-test.md`.

**State:** the SBC writer is done and self-tested. LP1 Stage112's walk and bullet collision are converted. A walk test on the prologue area `aArea_1_08` is staged. No new DLL hook is needed: the existing redirect hook covers everything.

**In-game result so far (main session, 2026-10-30 20:02):** `redirect_walk_visible.txt` crashed. That table uses the reduced script list from §5 plus track B's scenery.
- LPC.log: every LP1 file loaded `ok` (script list, `ataris112`, `tamas112`, InitPos, track B's model).
- About 0.1 s later: access violation in `MtHeapAllocator` free, called from `MtObject::dtor`, under `aArea_1_08::vfunc_06`.
- Most likely cause: the base `aAreaEpisodeBase::vfunc_06` (`0x00887840`) starts by deleting the area's own objects (this+0x50 ×8, +0xB4 ×16, +0x118 ×8, +0x138) and releasing its resources (+0x30 ×8). One of them is garbage when 1-08 runs without the entries my reduced list dropped.
- **Replacement tables** (§5, "keep variants"): 1-08's own list with only the minimum edits. They are queued for the main session to run.

How LP2 code was read: the main session approved a throwaway LP2 Ghidra import for this job (`-noanalysis`, its own project in the user temp folder, never `ghirdra-projects\LP2`). I decompiled only the functions named below, then deleted the project. Decompiled text stays in `work\scratch\lp1port-A\ghidra\`, which git ignores. I copied three files from Steam with copy only, into `source-files\LP2`: `nativePC\arcLp2Xml\autoArc\aArea_1_08.arc`, `aArea_1_08_scr.arc`, and `arcXmlTmpPC\aArea_1_08.arc`.

## 1. Q7 first: walking uses SBC only. Havok is not needed to walk.

Players and enemies walk on the SBC collision (`sCollision` / `sPlanetCollision`). The area's Havok world (`rHkCollision`, ScrList mType 15) is only for physics bodies: ragdolls, debris, Havok props and vehicles. **No HKX converter is needed for walking.**

Evidence:
- **The character controller is `cScrAdj`.** It is a member of every `uCharacter` at +0xE00. Its fields include `mRadius`, `mHeight`, `mFloorMaterial`, `mCollisionAttr`, `mHitPlane` and wall-stop settings.
  - Its ctor is at `0x00FAC890`. All its methods (`0x00FAA750` to `0x00FAF9F0`) call only `sCollision` code (`0x004ACE30`, `0x004B8E50`, `0x004C27C0`, `0x004C57B0`, `0x004C5D40`, `0x004B1900`, …). They make no Havok calls.
  - `0x004C57B0` and `0x004C5D40` are `sCollision` query methods: they test `this+0xB39C`, which is `sCollision::mTotalMovingScrNum`.
- **`sCollision` holds the ground and wall logic.** Its property list has a "Static Collision Detector" page (`mSlopeDegree`, `mWallDegree`, `ForceGroundAttr` / `ForceSlopeAttr` / `ForceWallAttr`) and "adjPos" settings (push-out against walls).
- **The ground checks go to `sCollision`.** `uCharacterBase` functions such as `0x009C4910`, `0x009C4B10`, `0x009C62B0` (vfunc_240) and `0x009C6870` all call `0x004C27C0` / `0x004ACE30` / `0x004B8E50`.
- **Characters touch Havok only to sync their own body.** `uCharacter` derives from `uHavokModel`. Its Havok calls go to the `sHavok` wrappers: `0x00808670` sets a body's position (calls through body+0xE0), `0x00808DC0` reads it back (body+0x1B0), and `0x00808260` removes a body. That keeps the character's Havok body in step with the character so physics objects bump into it. It is not how the character finds the ground.
- **The exe has no Havok character controller.** Only the reflection name `hkpCharacterProxyCinfo` is present; there are no `hkpCharacterProxy` / state-manager class names.
- **Load paths:**
  - Area SBC: ScrList mType 2 → `0x00879800` → `sPlanetCollision` `0x0083F290`, which calls `getResource(rCollision, path, 1)` and registers the result with `0x004BC7E0`.
  - Area Havok: ScrList mType 15 → `sPlanetHavok` `0x0084BD60`, which calls `getResource(rHkCollision, path)`. It accepts null.
  - Object Havok: `0x0084B950`, called by uOm / uWp / uVs object classes.

What LP1 maps lose without HKX: debris and ragdolls fall through the world, and Havok-only props have no floor. That is cosmetic for the walk test. It is a later job (Havok 6.6 packfile writer), or LP1 maps go without area Havok.

## 2. LP2 SBC format, fully decoded

Checked on 321 LP2 SBC files (181 distinct). Every file follows this layout exactly, with no exceptions. The rCollision property list confirms the header field names.

| Offset | Content |
|---|---|
| 0x00 | `'SBC\xFF'`, u32 version **2009052600** (0x77BFB5B8) |
| 0x08 | u16 PartsInfoNum, u16 MaterialNum, u32 PolygonNum, u32 VertexNum, u32 VertexColorNum (0), u32 PolygonColorNum (0), u32 0 |
| 0x20 | BoundingAABB: f32 min[3], 0, max[3], 0 |
| 0x40 | **parts**, 0x30 each: AABB (0x20), u32 tool pointer (leftover tool data), u32 first polygon, u32 first vertex, s32 part ID (-1 = none; otherwise a number game code uses to address the part) |
| … | **polygons**, 0x20 each: f32 normal[3]; u16 v0, v1, v2 (**part-local** vertex numbers); u16 material index; 12 bytes 0 |
| … | **vertices**, 0x10 each: f32 x, y, z, 0 |
| … | **materials**, 0x20 each: u32 attribute; u32 0; u32 0; u32 surface (0xFF in walk collision; a hit-effect number in bullet collision); u32 0; 12 bytes leftover tool data |
| … | **one BVHC block per part**, then **one BVHC block over the parts** (its leaves are part numbers) |

**BVHC block** (version 2008120100). It is a 4-wide BVH: two levels of a binary tree folded into one node.

| Offset | Content |
|---|---|
| 0x00 | `'BVHC'`, u32 2008120100, u32 1, u32 0 |
| 0x10 | AABB of the block |
| 0x30 | u32 **nodeCount**, u32 **leafCount** (= the part's polygon count), u32 0, u32 0. The job-04 counts 4764 / 9572 for `ataria101` are these two. |
| 0x40 | u16 leaf[leafCount]: the leaf values in depth-first order. No padding, even when the count is odd (896 blocks have odd counts). |
| then | nodes, 0x70 each, numbered in depth-first pre-order; node 0 is the root |

Node layout:

| Offset | Content |
|---|---|
| +00 | u8 mask, written 4 times (one copy per SIMD lane) |
| +04 | u16 child[4]. For an inner slot: a node number. For a leaf slot: a **polygon number, part-local** (one polygon per leaf). |
| +0C | u32 0 |
| +10 | f32 minX[4], minY[4], minZ[4], maxX[4], maxY[4], maxZ[4] (structure of arrays, one lane per slot) |

Mask bits:
- bit i (0x01 << i): slot i is an inner node.
- bit 4+i (0x10 << i): slot i is a leaf.
- Neither bit: the slot is empty. Its value is 0 and its bounds are leftover data.

Slots 0 and 1 hold the children of the left binary child; slots 2 and 3 hold those of the right one. When a binary child is itself a leaf, it takes slot 0 (or 2) and slot 1 (or 3) stays empty. Common masks: 0x50 (two leaves), 0x0F (four inner nodes), 0xF0 (four leaves), 0xD0, 0xA5.

**Attributes.** The LP2 plain attributes look like collision-filter masks.

| LP1 (face +0x1C) | LP2 material | Evidence |
|---|---|---|
| `0x3FFFFF00`, plain (all filter bits 8..29) | walk collision (atari): `0x19F8F6FF`, surface 0xFF<br>bullet collision (tama): `0x19F68BFF`, surface 0 | LP2's plain atari / tama values in every area |
| `0x8000xxxx`, special | `0x4000xxxx`: the special flag moves from bit 31 to bit 30, the low bits are kept | LP2 uses `0x40001000`, `0x40002000`, `0x40004000`, `0x40080000`, `0x40000800`. LP1 `0x80001000` and LP2 `0x40001000` are both on vertical walls, and the other special bit values match too. |

What each special bit means is not decoded. Walking only needs the plain attribute. Stage112 has 15 special walk faces (walls and a ceiling) and 151 special bullet faces.

## 3. Writer and self-test

`work\lp1-port\lp1_sbc.py` (Python stdlib only):
- `Sbc.read` / `Sbc.write`
- the BVH builder `build_bvh`
- `from_lp1`: LP1 SBC1 → LP2 SBC
- `verify`: the leaves are a permutation of the polygons, indices are in range, every leaf sits inside its slot bounds
- `selftest`
- automatic split into several parts when a stage has more than 65,535 polygons or vertices (tested by forcing 8 parts on tamas112)

Commands:
```
python lp1_sbc.py selftest              # every LP2 SBC under source-files\LP2
python lp1_sbc.py convert <lp1 sbc> <out.sbc> [--kind atari|tama]
python lp1_sbc.py info <file>
```

**Self-test results:**
- **Decode → encode is byte-identical on all 321 / 321 files.**
- **Rebuild from geometry alone** (recompute AABBs, normals and BVH, and zero the leftover tool data), compared section by section with Capcom's files:

| Section | Same as Capcom's file | Why not |
|---|---|---|
| vertices, materials (meaningful bytes) | 321 / 321 | — |
| header | 320 / 321 | one file stores the AABB's unused 4th float as -0.0; we write +0.0 |
| part records | 317 / 321 | the same -0.0 in 4 files |
| polygon normals | **bit-identical in 99 files, including every a601 file** (`ataria601`, `tamaa601`, `vscc`) | Formula: cross(v1−v0, v2−v0) × (1/‖n‖), float32 at every step. The other files differ by 1–3 ulp (under 1e-6), presumably an older tool build that normalised differently. |
| BVH | 0 identical; 321 / 321 valid | tree shape differs; details below |
| tool pointers, material padding | not reproduced | leftover data in Capcom's files; we write 0 |

BVH details:
- The node and leaf encoding is identical. The tree shape is different: we split at the median along the longest axis. Capcom's tool built deeper, less balanced trees (binary depth 19 for 4,826 polygons). Its splits don't follow any simple centroid rule I tested.
- The engine has a `cBVHCollision` class with a `cNodeOptimizeWork` helper (`0x0074E700`). That is probably the same builder; porting it would make the trees byte-identical too. That is optional, because any valid tree gives the same collision.
- Empty-slot bounds in Capcom's files are leftover data. Only 96k of 988k empty slots equal the block AABB; we always write the block AABB.

**Ray check:** 300 random vertical rays each through the converted `ataris112` and `tamas112`. A BVH traversal using the decoded mask rules gives exactly the same hits as checking every polygon, visiting about 17–19 of 5,461 / 18,453 nodes per ray.

**Converted** (written by `build_stage.py`):

| File | Polygons | Vertices | Parts | BVH nodes | Bytes | Materials |
|---|---|---|---|---|---|---|
| `game\LP2\nativePC\lpc\scr\stage1\s112\ataris112.sbc` | 11,827 | 5,958 | 1 | 5,461 | 1,109,528 | `19f8f6ff/ff`, `40080000/ff`, `40001000/ff` |
| `…\tamas112.sbc` | 29,376 | 14,745 | 1 | 18,453 | 3,301,858 | `19f68bff/0`, `40000800/0` |

LP1 uses the same winding as LP2: a ray at the start position (3286, −7898) hits ground at y = 136.2 with an upward normal. That matches the LP1 start height of y = 140.

## 4. Q5 and Q6

**Q6: what names the format strings receive.**
- `"Tool\ScrList\%s"`: `aAreaEpisodeBase::vfunc_06` (`0x00887840`) prints `this->vfunc_10()`. That is `cArea` slot 10 (`0x004604D0`), which returns the class's DTI name, so the string becomes **`Tool\ScrList\aArea_1_08`**. The list is then loaded with `getResource(rScrList, path, 1)` inside `0x0087E290`.
- `"tool\scheduler\%s\%s_%s_"`: built in `0x008B8C90`, called 6 times by `uGlobalScheduler::vfunc_05` (`0x008B91C0`).
  - The name argument is the string at **`sGameManager+0xAC`**, the current area name. For the prologue that is `aArea_1_08`, which matches the file names in the archives.
  - The three `%s` are: folder `Light` / `Filter` / `Scr` / `Effect` / `Obj` / `Sound`, then the area name, then the suffix `Light` / `Filter` / `Scr` / `Efc` / `Obj` / `Sound`. After that comes `windows` (`360` for Effect).
  - The load is `getResource(rScheduler, …, 1)`.
- So both redirect keys are right, for example `tool\scheduler\Scr\aArea_1_08_Scr_windows`. The DLL compares case-insensitively.
- Episode 7 (online) uses `tool\scheduler\%s\%s_%s%d_` instead.

**Q5: which ScrList mTypes an area needs.**
- The handler is `0x0087E290`. It reads **at most 256 entries**: the loop stops at 0x100, or earlier when `rScrList::getEntry` (`0x00FE5510`) fails. Unknown types and type 0 are skipped. There is no fixed array length; we keep the template's 510.
- None of the types is checked as mandatory. What matters for a walk test:
  - **2 = collision.** `mPara1` = slot (0, 1, … 15). `mPara2` = 1 walk (atari) / 2 bullet (tama) / 3 both. `mPara3 ≠ 0` = registered disabled. A slot that is already taken is ignored.
  - **24 = `rInitPosSet`.** This is where the players (and offline AI partners) are placed, from its `Pos`, `Dir` and `Kind`. Without it nobody spawns at our position.
- Other types seen in the code:

| Type | What it loads or does |
|---|---|
| 5 / 6 | start position / start angle (stored by the handler) |
| 7 / 8 | area min / max (stored as floats) |
| 12 / 25 | ObjSet: event / difficulty sets. In campaign these are loaded by other code, not by this loop. |
| 13 / 14 | AreaHit / AreaSet |
| 15 | Havok world |
| 16 | effect |
| 22 | `rSceneBox2` |
| 23 | scheduler |
| 26 | flag |
| 28 | `rAreaBarrierEdit` |
| 29 / 30 / 31 / 37 | AI navigation mesh / waypoints / AI box / `rScrCollisionArea` (handled by a first pass over the list) |
| 32 | area FSM archive |
| 33 / 38 | effect providers |
| 34 | sound stream |
| 35 | draw distances |
| 36 / 39 | archives |

- **The area runs without 32 (FSM), 13/14 (triggers) and 29–31 (AI).** `aArea_1_08`'s own code (vfunc_07 `0x00889360`) plays the prologue cutscenes by itself:
  - state +0x288 = 0 → play an event in `aEvent`, set state 1; state 1 → set state 2.
  - At state 2 it waits for a mission-complete flag (`0x14594 & 0x4000`, which the FSM sets) before cutscenes `rt_a901_b_01a…`.
  - Without the FSM, the player simply stays in free play after the opening cutscenes.

## 5. What is staged (`game\LP2\nativePC\lpc\`)

All of it is generated by `python work\lp1-port\build_stage.py`; re-running it gives the same files.
- `scr\stage1\s112\ataris112.sbc`, `tamas112.sbc`: the converted collision.
- `s112\walk_aArea_1_08\ScrList.rsl`: built from 1-08's own list. It contains:
  - 26 and 22 (SceneBox), kept from the template
  - 7 / 8 (area min / max) with y widened to ±30000, because LP1 s112 reaches y = 12114 and the template stops at 10000
  - **2 → `lpc\scr\stage1\s112\ataris112` (slot 0, walk)** and **2 → `tamas112` (slot 1, bullet)**
  - 5 = (3286, 140, −7898), 6 = (0, 0, 0)
  - 24 → `lpc\s112\walk_aArea_1_08\InitPos`
  - Everything else is dropped: a601's collision, Havok (15), the VS collision `vscc`, ObjSets, triggers, AI, FSM and effects. **So the only collision registered is LP1's.**
- `s112\walk_aArea_1_08\InitPos.ips`: 1-08's spawn set with all 5 points around the LP1 start, 150 cm apart. Each is set 10 cm above the LP1 ground under it (y = 146.2, 156.8, 175.0, 185.6), because the ground slopes there and a flat y = 140 would put three players inside the slope.
- `s112\walk_aArea_1_08\Scr_empty.sdl`: an empty `rScheduler` with only a `Root` track (53 bytes, the same shape as LP2's own empty Obj and Sound schedulers). The redirect points 1-08's Scr scheduler at it, so the a601 scenery models aren't placed. **Those models have no collision**, because walking only queries the SBCs registered by the script list. Hiding them only avoids standing in mid-air next to LP2 rocks; the line can be removed to see them.
- **`redirect_walk.txt` (main table):**
  ```
  rScrList    Tool\ScrList\aArea_1_08                    lpc\s112\walk_aArea_1_08\ScrList
  rScheduler  tool\scheduler\Scr\aArea_1_08_Scr_windows  lpc\s112\walk_aArea_1_08\Scr_empty
  ```
  It also has identity lines for the two SBCs and the InitPos, so `LPC.log` says `ok` or `FAILED (null)` for each.
- `redirect_walk_min.txt`: a fallback if the script-list redirect misbehaves. It keeps LP2's list and swaps only `ataria601` / `tamaa601` → LP1, `hava601` → a missing file (the loader accepts null) and InitPos. 1-08's objects and triggers stay, at LP2 positions, so it is not a clean test.
- `redirect_walk_visible.txt`: walk plus track B's `redirect_visible.txt`. Their scenery scheduler replaces our empty one. It is copied when `build_stage.py` runs, so re-run it after `stage_mod.py` changes theirs.
- **Keep variants (after the crash).** These use 1-08's own script list, entry for entry, built by `edit_scrlist` in `build_stage.py`. With no edits it reproduces the original list byte-for-byte, so only the listed changes differ.

  | Table | What it changes |
  |---|---|
  | `redirect_walk_keep.txt` / `_keep_visible.txt` | The two a601 mType-2 entries point at `lpc\scr\stage1\s112\ataris112` / `tamas112` (same slots 0/1, kinds 1/2). Havok (15) is blanked. The start (5) is the LP1 start. The spawn set (24) is our InitPos. Everything else of 1-08 stays: FSM, triggers, AI, ObjSets and the VS collision `vscc`. LP2 objects and enemies therefore appear at LP2 positions, and AreaHit triggers at LP2 positions can fire. |
  | `redirect_walk_keep_noobj.txt` / `_keep_noobj_visible.txt` | Same, plus the ObjSets (12, 25) and `vscc` blanked: no LP2 objects, enemies or VS, so the only collision is LP1's. |

  Order to run: `keep` first, then `keep_noobj`. If `keep` runs and `keep_noobj` crashes, 1-08's code depends on its ObjSet objects. The `_visible` tables append track B's `redirect_visible.txt` (copied when `build_stage.py` runs).
- `s112\manifest.json`: updated; the SBCs are now listed as converted.
- The `lpc\s112\ScrList.rsl` / `InitPos.ips` / `redirect_stage.txt` for 1-01 from job 04 are unchanged.

**No new DLL hook is needed:**
- The spawn comes from InitPos (mType 24).
- LP2's collision is never registered, because the script list no longer names it.
- The area starts normally.
- All redirected loads already use `getResource` flag 1; `LoadFlags()` keeps that.

## 6. How to enable it

`game\LP2\LPC.ini`, section `[LP1Test]`:
```
Redirect=lpc\redirect_walk_keep.txt
;PatternPool=...      (keep the texture-test lines commented out)
;PatternPrefix=...
LogRequests=300
LogFilter=lpc\
```
`LogRequests` / `LogFilter` are optional; the `lp1:` redirect lines are logged either way.

Variants:
- `_keep_visible` adds track B's scenery.
- `_keep_noobj` / `_keep_noobj_visible` give the clean test with LP1 collision only.
- `redirect_walk.txt` / `redirect_walk_visible.txt` use the reduced list, which crashed. Use them only for diagnosis.

Expected `LPC.log` lines:
- `lp1: N resource redirects from lpc\redirect_walk.txt`
- `lp1: rScrList Tool\ScrList\aArea_1_08 -> lpc\s112\walk_aArea_1_08\ScrList ok`
- the identity lines for `ataris112`, `tamas112` and `InitPos`, each `ok`
- `lp1: rScheduler tool\scheduler\Scr\aArea_1_08_Scr_windows -> … ok`

## 7. Checklist for Chris (walk test)

1. Set `Redirect=lpc\redirect_walk_keep_noobj.txt` in `LPC.ini` as above. If that crashes, use `redirect_walk_keep.txt`: LP2 enemies and objects then appear, floating at LP2 positions, and that's expected.
2. Start `game\LP2\LP2DX11.exe` → Campaign → Connection Type: Offline → Create Game → Episode 1, Chapter 0 (the prologue) → Start → Begin the Mission: Yes.
3. Watch the opening cutscene(s); skipping is fine. Then you are in control.
4. You should see: your character (and AI partners) standing in empty space under 1-08's sky and fog. There is no visible ground (invisible ground is expected), no enemies, no objectives.
5. Try:
   - **Walk** in all directions for 30 s. The character stays on an invisible surface that is gently uneven, without sinking or floating.
   - **Jump** a few times. You land back at the same height.
   - **Slopes.** Walk up and down. The start area is a round open basin with a corridor to the north, a loop to the south and a passage east (the shape from job 04's top-down picture). Height changes should feel like hills, not stairs or teleports.
   - **Walls.** Walk into the basin edge. You are stopped by an invisible wall or slide along it.
   - **Fall off an edge** if you find a drop. You fall and land lower, or fall for a long time. Note which.
   - Shoot the ground. Hit sparks or decals on invisible surfaces mean the bullet collision (`tamas112`) works too.
6. **Pass:** you can walk around the start area, jump and land, go up and down slopes, and get stopped by walls, for a minute without falling through.
7. **Fail:**
   - You fall forever straight from the start: the LP1 SBC isn't used.
   - You walk on a different, flat or jungle-shaped surface: LP2's a601 collision is still there, so the redirect didn't apply.
   - Crash or error box on load.

   Send `LPC.log` and say what you saw. A crash report in `game\LP2\crash\` helps a lot.
8. Put the `;` back in front of `Redirect=` afterwards.

## 8. For the main session

- **Integration:** none in `work\dll`. Just enable the table in `LPC.ini` and run the test.
- **Run order:**
  - `redirect_walk_keep(_visible).txt`, then `redirect_walk_keep_noobj(_visible).txt`.
  - If both crash, try `redirect_walk_min.txt` (LP2's own list untouched; only resources swapped).
  - If that crashes too, the cause is the LP1 SBC or the InitPos, not the list.
  - To find which pointer is garbage in the reduced-list crash, look at what 1-08's first pass stores in `this+0x30` … `+0x138` (`0x00887840`, `0x00878E50`, `0x00879640`).
- **Uncertain (no in-game check yet):**
  - mTypes 7/8 are stored as area min/max. If they are actually a kill volume, falling off an edge ends at y = −30000.
  - AI partners have no navigation mesh, so they may stand still.
  - The prologue may put the player in a VS from ObjSet / area code. With no ObjSet, I expect on foot.
- **Track B:** the walk table and their visible table both redirect the same Scr scheduler; `redirect_walk_visible.txt` is the merged one.
  - `tool\Occluder\aArea_1_08_occ` (`rOccluder`, loaded after the script list, `0x0087E290`) stays LP2's. It may hide parts of the LP1 model in the visible test.

## 9. Open questions

1. Meaning of the LP2 special attribute bits (`0x40000800` / `1000` / `2000` / `4000` / `80000`) and of the bullet surface numbers. Also the LP1 → LP2 surface (hit-effect) table: LP1 SBC1 has no surface field, so it is probably in LP1's `rHkMaterial`.
2. Port `cBVHCollision`'s builder (`0x0074E700` …) only if byte-identical trees are ever wanted. They aren't needed.
3. Havok for LP1 maps (physics props and debris): a Havok 6.6 packfile writer without MOPP, or no area Havok. It is not needed to walk. **Built since**; see §10.

## 10. Follow-up after the first in-game runs (2026-10-30)

**In game (main session):** `redirect_walk_keep_visible.txt` works. Chris spawns in s112's caves, walks on LP1 collision with LP1 scenery visible, and nothing crashes. He found three problems:
- grenades fall through the floor
- the AI partner doesn't follow him
- walking into one of 1-08's trigger zones ended the area: `aCampaignResult` → `aArea_1_14` → `E_INVALIDARG: CreateInputLayout` (the last part is track B's)

The throwaway LP2 Ghidra import was re-created for this, then deleted again.

### 10.1 Trigger zones: `redirect_walk_keep_notrig(_visible).txt` (staged)

- 1-08's `rAreaHitLayout` (`tool\AreaHit\aArea_1_08`, ScrList mType 13) has 4 zones. Each is a quad `p->mSetPos0..3` in x/z, between `p->mPosY` and `p->mPosY + p->mHeight`.
- **Zone 0's success action is `SUCCESS AREA JUMP NO 14`, the jump to 1-14 that Chris hit.**
- `build_stage.py` writes `lpc\s112\walk_aArea_1_08\AreaHit_off.ahl`: the same file with every zone moved +10 km in x/z and −10 km in y.
- The variant's script list points mType 13 at that file. The table also redirects `tool\AreaHit\aArea_1_08` there, in case anything loads it by its own name.
- The FSM and everything else of 1-08 still run; no zone can be entered.

### 10.2 Grenades: they only collide with the area Havok world

- **Grenades are Havok bodies.** `uShell01` (and its children) keep an `hkpRigidBody*` at +0xB50. Their update functions (`0x00DF91E0` and others) push to and read from Havok every frame through the `sHavok` wrappers `0x00808670` / `0x00808DC0` / `0x00808480` / `0x00808720`. `uShell01` has a `mHavokAngularDamp` field. The SBC is never queried for their flight, so there is no SBC fallback (option c is out).
- **Where the Havok world comes from:** ScrList mType 15 → `sPlanetHavok` `0x0084BD60` → `0x00809E00`. That function:
  - loads the packfile;
  - creates the `hkpWorld` from the file's `hkpWorldCinfo` if there is no world yet;
  - writes `0x0FFFFF00` into `rigidBodies[0]`'s collision filter info (+0x2C);
  - adds `systems[0]` to the world with all its bodies.
- **LP2's area files are tiny object graphs:** `hkRootLevelContainer` → `hkpPhysicsData` (`hkpWorldCinfo`, `hkpGroupFilter`) → one `hkpPhysicsSystem` → one fixed `hkpRigidBody` → `hkpMoppBvTreeShape` → `hkpMoppCode` + `hkpSimpleMeshShape`. hava601 has 17,220 triangles and 10,198 vertices, **in metres (game cm / 100)**. The world's broadphase is ±500 m.
- **The game has no MOPP compiler.** The exe has the MOPP virtual machines (query side) but no `hkpMoppCompiler` / `hkpMoppUtility`. So option (b), building a MOPP tree at runtime through the game's own Havok code, isn't possible. Building a plain mesh at runtime would need Havok constructors found by hand: about 2–4 days, with no benefit over (a).

**Option (a) is built:** `work\lp1-port\lp1_hkx.py`.
- It splits the LP1 bullet collision (`tamas112`) into spatial chunks of at most 64 triangles. Each chunk becomes **one fixed `hkpRigidBody` with a plain `hkpSimpleMeshShape`**, with no MOPP. The broadphase culls the chunks; Havok's shape-collection agent tests the few triangles of the chunks a body overlaps.
- Every object is a byte copy of hava601's (same class layouts), and its `__classnames__` / `__types__` sections are copied unchanged. Only counts, fixups (pointers) and mesh data are new. Each body gets filter info `0x0FFFFF00`, like body 0.
- `lp1_hkx.py check` walks the object graph through the fixups. It reads Capcom's hava601 correctly (1 body, 17,220 triangles) and our file: 512 bodies, 29,376 triangles, all indices in range.
- Output: `lpc\havokdata\havs112.hkx` (1.25 MB), written by `build_stage.py`.
- **Not verified in game.**
- Risks:
  - Havok must have the shape-collection agent registered for convex vs. mesh (normally yes, through registerAllAgents).
  - 512 fixed bodies in the broadphase is a lot more than 1, but normal for Havok.
- If performance or registration is a problem, the next step is a MOPP encoder: decode the MOPP VM from the exe's `hkpMoppObbVirtualMachine` and test it against hava601's MOPP code. About 3–5 days.

Table: **`redirect_walk_keep_notrig_hk(_visible).txt`**. It is `keep_notrig` with mType 15 pointing at `lpc\havokdata\havs112`, plus an identity line so the log shows `ok`.

### 10.3 Partner AI: it needs a nav mesh

- The AI partners are `cThinkPlHm*` (AI-driven player humans).
- **Paths come from the nav mesh.** `cTraceManager::vfunc_05` (`0x00FB6D90`) creates `cAINavPathTrace` / `cAINavMultiPathTrace` "PATH" tracers. They search the nav mesh that ScrList **mType 29** (`rAINavigationMeshList`, LNV v9) hands to the AI singleton at `0x018528E0` (vfunc +0x24).
- The waypoint graph (mType 30, `rAIWayPoint` WAY v16) feeds `cAIWayPathTrace` / `cAIWayGraphTrace`, which are enemy-side route tracers.
- 1-08's nav mesh lies at LP2 positions, so path searches from inside s112 fail and the partner doesn't move.
- **LP1 has nothing to convert.** s112 only has `rRouteNode`, sparse enemy routes; LP1 had no partner AI.
- **The fix is generating LNV from the walk collision.**
  - Format so far (loader `0x006E7840`): 'LNV\0', v9, u8 mesh count. Per mesh: two strings (path, name), u16, three u8, u8 n plus n bytes, u32 vertex count with vec3 vertices, then the mesh body (`0x00763230`).
  - The mesh body: name, counts, vertices, then per polygon: index list, a flag, center, radius, neighbour list, and further lists.
  - So a nav mesh is convex polygons with neighbour links. That can be built from the walkable LP1 triangles: upward-facing below a slope limit, with neighbours via shared edges.
  - Estimate: **2–3 days**. Decode the rest of the body plus a byte-identical round trip on 1-08's LNV (like the SBC self-test), then the generator.
- **Cheap experiment staged:** `redirect_walk_keep_notrig_hk_nonav(_visible).txt` drops mType 29 entirely. If the partner then steers straight at the player, that is a stopgap until the LNV generator exists. It could also crash, as the reduced list did.

### 10.4 Run order for the main session

1. `redirect_walk_keep_notrig_visible.txt`: walk around freely; trigger zones can't fire any more.
2. `redirect_walk_keep_notrig_hk_visible.txt`: throw grenades. They should bounce and roll on the LP1 floor.
3. `redirect_walk_keep_notrig_hk_nonav_visible.txt`: does the partner follow?

No DLL changes are needed for any of them.

## 11. Partner-AI nav mesh generator (LNV)

**`work\lp1-port\lp1_lnv.py`:** LNV v9 reader / writer and generator, Python stdlib only. The format is fully decoded; the layout is in the file's docstring.

**Round trip:** decode → encode of 1-08's `tool\AI\NaviMesh\Area1_08\List_1_08` (439,131 bytes) is **byte-identical**. Rebuilding its quadtree from the polygons with our rule also gives the identical cells.

**Format, in short.** After the header and names come vertices (game cm), then polygons:
- u32 id
- an attribute list (1-08: `[0]`; a few polygons have flag bits such as 0x40000 / 0x800)
- a flag
- a vec3 and an f32: in the file they are always (0,0,1) and 0, and the loader recomputes them
- vertex numbers (1-08 uses only triangles)
- edges: (neighbour polygon, 0, local edge e, distance). Edge e runs from v[e] to v[e+1]. The distance is the distance between the two polygons' centroids; checked on all 7,832 edges.

After the polygons:
- an area tree: `root` plus `area_aabb` nodes, each with a polygon range, an AABB, a parent, children and linked areas
- totals: edge count, polygon count, vertex-reference count
- a **quadtree** with 7 levels (64 × 64 leaves) over a box. Only the leaves are filled: a polygon goes into every leaf its x/z bounds touch. Leaves are numbered in Morton order with x in the low bit, and entries are sorted. This matches 1-08 on all 2,715 polygons.

**Generator** (`lp1_lnv.build`), run by `build_stage.py`:
- Input: the LP1 walk collision (`ataris112`). It keeps plain-attribute triangles with normal.y ≥ cos 50° and welds vertices at 0.1 cm.
- Neighbours come from shared edges. Boundary edges that lie collinear (within 2 cm) and overlap by at least 10 cm are linked too, to cover T-junctions; in s112 that adds almost nothing.
- Area tree: one `root` node plus one `area_aabb` node covering all polygons.
- Names and header bytes are 1-08's (`Navi_1_08` / `Area_1_08`), in case anything looks the mesh up by name.
- Quadtree box: vertex bounds widened by 1000 cm in y and slightly in x/z.

**s112 result:** `lpc\s112\walk_aArea_1_08\Navi.lnv`: 2,332 polygons, 1,793 vertices, 384 KB.
- It has 97 connected pieces. **The start position lies in the largest: 1,029 polygons covering the main cave route** (x −2816…9628, z −11229…9292, y −720…6603).
- The other big pieces are separate levels: a lower floor at y ≈ −4250…−2980, ledges at y ≈ 5100…6100, a top at y ≈ 11100…12100. They touch the main piece only at single vertices, where a steeper triangle in between was excluded.
- So the partner can follow anywhere on the main route. It can't path to the separate levels; nobody can walk there directly without a jump or a steep slope.
- Raising the slope limit to 60° grows the main piece to 1,230 polygons. To try it, change the 50.0 in `build_stage.py`.

**Table: `redirect_walk_keep_notrig_hk_nav(_visible).txt`.** It is `keep_notrig_hk` with mType 29 → `lpc\s112\walk_aArea_1_08\Navi`, plus an identity line, so the log should show `lp1: rAINavigationMeshList … Navi ok`.
- Still at LP2 positions: the waypoint graph (mType 30, enemy routes) and the IntelligenceBox (mType 31, AI area / cover data).
- If the partner paths but behaves oddly near cover, IBL is the next file to generate. Its format isn't decoded yet.

**Checks for Chris with the nav table:**
- The partner follows you along the main cave route, keeps up when you run, and goes around walls rather than into them.
- No crash on load.

Expected failure modes:
- The partner still stands still: the nav mesh isn't used, or IBL / WAY is what it needs.
- It walks into walls: the slope / connectivity choice is wrong.

## 12. Job 06, Track D, Permafrost's part (2026-10-31)

### 12.1 D.1a: three-way test for the 1-14 `CreateInputLayout` crash (staged, waiting on in-game runs)

Clearing 1-08 by hand is slow, so each test table makes 1-08 clear by itself.
- `AreaHit_clear.ahl` is 1-08's own `rAreaHitLayout` with zone 0 (`SUCCESS AREA JUMP NO 14`, the zone Chris hit) stretched to the whole world: x/z ±10 km, y −10 km to +10 km.
- Its flag check (`CHECK FLAG1 CTRL/KIND`) is removed, and the other three zones are moved away.
- The clear (aCampaignResult → aArea_1_14) should come as soon as the player has control after the opening cutscenes.

| Table | Contents |
|---|---|
| `redirect_clear_vanilla.txt` | 1 line: `tool\AreaHit\aArea_1_08` → the clearing zones. No LP1 content. |
| `redirect_clear_walk.txt` | LP1 s112 walk side (collision, spawn, Havok floor, nav mesh); no scheduler lines, so LP2 scenery, sky and lights |
| `redirect_clear_full.txt` | `redirect_env_full.txt` with its AreaHit target switched to the clearing zones |

How to read the result:
- Crash in all three: it is LP2's own 1-14, or the test setup itself.
- Crash only with walk or full: the LP1 walk side (walk) or the scenery/env side (full) is to blame.

### 12.2 D.1c: does the 0x80 → 0x01 load path leak a reference? No.

From `sResource::getResource` `0x0049FE10`, the loader `0x004A0230`, `releaseResource` `0x0049E4A0` and the `cResource` ctor `0x0049CEF0`:
- **Cache hit:** the key is a hash of (type, path); the lookup is `0x0049FFF0`, a 4096 × 4 table probed with up to 24 shifts. On a hit, the refcount at +0x44 goes up by 1, whatever the flags. A `_stricmp` of the stored path follows; its result is unused.
- **Miss with 0x80:** returns null and loads nothing. 0x80 means only "don't load on a miss".
- **Miss with 0x01:** creates the resource (refcount = 1 from the ctor) and loads it.
  - If another thread registered the same key meanwhile, it increments that one and deletes its own copy.
  - Otherwise it registers the new resource (`0x004A0500`; if the bucket is full it silently stays unregistered, which is harmless).
- **0x02** is the background load; **0x200** / **0x100** are other modes.
- **Release:** −1; at 0 it unregisters (`0x004A0560`) and deletes.

So every successful call hands the caller exactly one reference, and the caller's release balances it. Forcing `(flags & ~0x80) | 0x01` on a redirect adds nothing extra. The redirected resource is cached under the LP1 path, so a later request for the LP2 path (for example in 1-14) gets LP2's own resource.

**No fix needed.** "Try the original flags first" brings nothing either: getResource looks in the cache before it checks the flags. If the 1-14 crash does depend on LP1 content (see 12.1), the cause is something else, for example an object that 1-08 created from an LP1 resource surviving into 1-14. Scene scoping (12.3) stops all redirects outside 1-08 either way.

### 12.3 D.1b: scene-scoped redirects (DLL draft, compile-checked)

Draft: `work\lp1-port\dll\lp1_redirect.cpp`, a complete replacement for `work\dll\src\lp1_redirect.cpp`. It compiles with the project's flags (object file built in my scratchpad only; `work\dll` untouched).

**Decision: both a per-line scene column and a global default.**
- **Table line:** `class <TAB> LP2 path <TAB> new path [<TAB> scene[,scene...]]`. `*` means every scene. The same LP2 path can appear on several lines with different scenes; the first line whose scope matches wins.
- **`LPC.ini [LP1Test] RedirectScene=aArea_1_08`:** the scope for lines without a 4th column. Empty or missing = every scene, which is today's behaviour.
- **`Redirect=`** accepts several tables separated by `;`.
- **`LogScope=N`** (default 20) logs skipped redirects.
- The texture pattern pool follows `RedirectScene` too.

Why both:
- The global default fixes today's tables with one ini line: `RedirectScene=aArea_1_08`. That stops every LP1 redirect in aEvent cutscenes, aCampaignResult and 1-14.
- Per-line scenes are what several stages need, each borrowing its own area, especially once stages share an LP2 path (1-08 and 1-14 share map a601).

How scope is decided:
- The scene is `CurrentScene()` (intro.cpp). It is set when the switch `0x0083C6D0` is requested, i.e. before the new area loads its script list, schedulers and models. So a table scoped to aArea_1_08 also covers 1-08's own loading.
- The scope check uses a copy of the scene name. Background-load threads may read it while it changes; worst case one request near a scene switch uses the old scene.

**Don't add 4th columns to the tables until the draft is integrated.** Today's DLL would read `path<TAB>scene` as the target path. Until then, use `RedirectScene=` (which needs the draft too) or nothing.

### 12.4 D.2: walkable side for s211 and s113 (staged, not tested in game)

All three Mission05 stages borrow **aArea_1_08**:
- A fresh profile only reaches 1-08.
- Its shader package already renders LP1 materials.
- Whiteout's `redirect_visible_s211.txt` / `_s113.txt` target 1-08 too.

One stage per run; chaining s211 → s112 → s113 needs an area jump or our own area entries, which is later.

`build_stage.py` is now stage-generic: `python build_stage.py --stage s211` (or `s113`).
- **s112 outputs are unchanged:** the SBCs, the hkx, the `redirect_walk_*.txt` tables and the ScrLists are byte-identical before and after (checked).
- **Table names:** other stages get `redirect_<stage>_...` (for example `redirect_s211_walk_keep_notrig_hk_nav_visible.txt`). Track B's tables are found as `redirect_visible_<stage>.txt` / `redirect_env_full_<stage>.txt`.
- **Collision paths** come from the LP1 archive (s211 lives in `scr\stage2\`).
- **Area min/max (mType 7/8):** widened (only ever widened) when the stage leaves 1-08's y −10000…10000. s211's ground is at y 17756…26455, so mType 8 becomes 31455. Kept unchanged for s112, whose tested tables stay as they were.
- **Havok broadphase:** `lp1_hkx.build(..., broadphase_for=...)` widens hava601's ±500 m world when needed. s211 reaches x = −603 m, so it gets ±702 m.
  - Caveat: the game builds the hkpWorld from the first area Havok file of the session (`0x00809E00`). If anything loaded a Havok world before 1-08, the old ±500 m box stays, and grenades thrown in s211 fall through.
  - Fallback if that happens: shift s211's coordinates in every converter, which needs Whiteout too.
- **Special attributes:**
  - LP1 specials whose LP2 counterpart never occurs in LP2's 181 SBC files now fall back to the plain attribute. That covers s211's bullet-collision 0x80000100 (1,195 faces) and 0x80000200 (771). The known list is `lp1_sbc.LP2_SPECIALS`.
  - s211 walk 0x80000400 → 0x40000400 and s113 0x80080000 → 0x40080000 are kept.

| Stage | Start (LP1) | Walk SBC | Bullet SBC | Havok floor | Nav mesh (slope ≤ 50°) | Notes |
|---|---|---|---|---|---|---|
| s211 | (−48932, 18246, −51554) | 7,820 faces | 19,759 | 512 bodies, ±702 m | 2,820 polygons, 179 pieces, largest 1,077 | high snowfield: y 17k–27k, x down to −603 m |
| s113 | (14764, 3933, 189) | 10,218 | 36,965 | 1,024 bodies | 8,273 polygons, 20 pieces, largest 4,836 + 3,238 | |
| s112 | (3286, 140, −7898) | 11,827 | 29,376 | 512 | 2,332 / 97 / 1,029 | unchanged |

The spawns are snapped to the ground under each point: s211 y 18196–18236, s113 y 3937–3942.

**Tables to test** (same set as s112, with the stage in the name):
- `redirect_s211_walk_keep_notrig_hk_nav_visible.txt` (walk + Whiteout's scenery)
- `redirect_s113_walk_keep_notrig_hk_nav_visible.txt`
- without `_visible`: walk only, LP2 scenery hidden

Checklist per stage, the same as s112's: walk, jump, slopes, walls, grenades bounce, partner follows on the main route, no crash.

### 12.5 Open

- The 1-14 crash result (12.1 runs).
- Integration of the scene-scoping draft; after that, per-line scenes in the generated tables.
- The s211 Havok broadphase caveat (12.4).
- LP1 enemies, objects and mission script are still not converted; 1-08's still appear at LP2 positions.

## 13. D.1a results and the Havok unload crash (2026-10-31)

**Runs (main session):**
- **Vanilla:** zone 0 fires; aCampaignResult → aArea_1_14 → aEvent → aArea_1_14 loads with no crash.
- **Walk and full:** the identical crash, about 5 s after the clear, in aCampaignResult (1-08 teardown), before 1-14 loads. Access violation in Havok: `0x01254170` ← `0x0108C5B0` ← `0x010685F0` ← `0x01069760`.

**Cause: the game frees our Havok floor while 511 of its bodies are still in the world.**
- `0x01254170` is the 3-axis-sweep broadphase removal. `0x010685F0` removes one phantom. `0x01069760` is the hkpWorld teardown (removes phantoms, then entities).
- The broadphase write goes through an object's broadphase-handle back-pointer, which lives inside a rigid body. Ours point into memory that has already been freed.
- How the game handles area Havok files (`sPlanetHavok`, all __thiscall, ret 4):
  - Load (`0x0084BD60` / `0x0084B950` → `0x00809E00`): adds `physicsData->systems[0]` to the world with all its bodies, but remembers only `rigidBodies[0]`. Slot layout: `this + 0x64 + 16·i`: +4 body, +8 resource, +0xC second resource.
  - Unload of one slot (`0x0084BA40`) or of all 0x100 slots (`0x0084B8E0`, called from aAreaEpisodeBase::vfunc_08 `0x0087C340`): removes only that body (`0x00808260`), then releases the rHkCollision resource, which frees the packfile memory the bodies live in.
  - LP2's own area files have exactly one body (one MOPP mesh), so that is enough for them.
  - Ours have one fixed body per 64-triangle chunk (512 for s112), because the game has no MOPP compiler. Bodies 1..n−1 dangle, and the next broadphase change crashes.
- Not the object headers: ours are byte copies of hava601's (memSizeAndFlags / refcount 0, arrays flagged don't-deallocate).

**Fix (two parts):**
1. `lp1_hkx.py`: body 0 of our files is now named `lpc<n>`, and bodies are guaranteed consecutive, 0x230 apart. The build asserts it, and the checker confirms it for s112 / s211 / s113 (512 / 512 / 1,024 bodies).
2. **DLL draft `work\lp1-port\dll\lp1_havok_unload.cpp`** (new file, compile-checked):
   - Hooks `0x0084BA40` and `0x0084B8E0`.
   - Before the game unloads a slot whose body 0 carries the marker, it removes bodies 1..n−1 through the game's own `0x00808260` (world remove under the sHavok lock).
   - Each candidate body is checked for the same vtable and the name "hav". Capcom's files have no marker and are untouched.
   - Integration: `void Lp1HavokInstall();` in lpc.h, called from main.cpp.

**Until that hook is in the DLL, every table that uses our Havok floor crashes on leaving the area.** That includes `redirect_env_full.txt` and all `*_hk*` tables. Within 1-08 they play fine, which is why the earlier tests passed.

A data-only alternative (one body, so no hook) needs either a MOPP encoder (decode the MOPP VM from the exe) or an hkpListShape/hkpBvShape tree (class signatures plus layouts not in hava601). It is not needed now.

**Tables:**

| Table | Contents | Needs the hook |
|---|---|---|
| `redirect_clear_walk_nohk.txt` (new) | walk side with no area Havok at all (script list variant `keep_notrig_nav`, mType 15 removed); separates Chris's original 1-14 `CreateInputLayout` crash from the Havok one | no |
| `redirect_clear_walk.txt` | re-staged with the marked `havs112.hkx` | yes |
| `redirect_clear_full.txt` | re-staged with the marked `havs112.hkx` | yes |
| `redirect_walk_keep_notrig_nav(_visible).txt` | normal-play version without Havok, also for s211/s113 | no |

## 14. Walk side for all 37 LP1 stages (job 06, 2026-10-31)

**Done for every stage, in LP1 campaign order:** SBC walk + bullet collision, Havok floor, nav mesh, ground-snapped spawn, AreaHit_off, and `redirect_<stage>_walk_keep_notrig_hk_nav.txt`. Where Whiteout's visible table existed when the build ran, there is also a `_visible` table.
- All stages borrow aArea_1_08. Only s112, s211 and s113 are tested in game.
- The status per stage is in the shared **Stage queue** at the end of `notes\lp1-map-test-job06-B.md`. It is generated from the files by `work\scratch\lp1port-A\make_queue.py`.

**How to run it:**
- `python work\lp1-port\build_all_walk.py [stage ...]`: all 37 by default, a few seconds each. It is resumable: a stage is skipped while its manifest is newer than the tools, and it stops before the next stage if `work\STOP` exists. The log is in `work\scratch\lp1port-A\walk_all.log`.
- `python work\lp1-port\check_walk.py <stages>` checks each stage:
  - the spawn is on the ground;
  - which nav piece the spawn is on, and how big it is;
  - the Havok box;
  - the area y range (mType 7/8);
  - the collision count;
  - which tables exist.

**General fixes found on the way** (s112's outputs are byte-identical before and after, regression-checked; s211/s113 identical too):
1. **Multi-part LP1 collision.** SBC1 stores face vertex numbers per part. The part table is npart × 6 u32: (0, first face, ?, first vertex, index, part id); record 0's third field = number of further parts.
   - `lp1_geo.Lp1Collision` now makes them global. Before, multi-part files (s104 tama: 61 parts, s222, s224, s201 …) were scrambled; s222 had no ground under its start.
   - Movable parts (part id ≠ −1: lifts, doors) are already in world coordinates and stay as static collision at their start position.
2. **Several collision files per stage** (s131: 4, s224: 3). They are taken from the stage's own LP1 script list (mType 2, slot, kind).
   - The main walk/bullet pair goes into 1-08's slots 0/1; the others go into free rows with slots 2+ (never 15, the VS).
   - Havok floor, nav mesh and spawn snapping use all of them.
3. **Nav-mesh step links** (`lp1_lnv.step_links`; all stages except s112, whose tested mesh is kept). Many LP1 walkable surfaces are separated by small steps: kerbs, pads, plates.
   - Boundary edges that run side by side in plan view (≤ 25 cm apart, ≥ 30 cm overlap) with a height step of ≤ 50 cm are linked.
   - Nav piece at the spawn, before → after: s121 2 → 1,033, s204 10 → 249, s402 33 → 283, s106 444 → 1,620, s202 367 → 680, s501 213 → 885.
4. **Unknown LP1 specials** fall back to plain. That is 0x80000100 / 0x80000200 on bullet collision in most stages (LP1 surface types, probably for hit effects), plus s123's 0x80008000 (71 walk faces).

**Havok box, answered from the code.** `0x0080A560` (end of the area unload `0x0084B8E0`) releases the hkpWorld. The next area creates a new one from the first area Havok file it loads, which is ours (1-08's own Havok entry is swapped out). So the widened broadphase applies, and **no coordinate shift is needed**. 20 stages exceed 1-08's ±500 m. The largest boxes:
- s201 / s202: ±2457 m (their collision includes geometry up to 2.3 km high)
- s502: ±2270 m
- s131: ±2188 m
- s151: ±2011 m
- s132: ±2006 m
- s141: ±1939 m

Even ±2.5 km leaves about 7.5 cm broadphase resolution. Grenade test still wanted in one far stage.

**Remaining weak spots (walk side), also in the queue notes:**
- **The start isn't on solid LP1 ground** in s621 (46 m up), s622 (105 m up) and s105 (14 m up). These are Mission 11 starts on the orbital elevator, so the player probably starts on an LP1 object (the lift car) that isn't converted. The spawn is snapped to the ground below; s621 has no nav mesh there.
- **Small nav piece at the spawn** (< 100 polygons): s223 (20), s141 (10), s502 (16), s603 (21), s222 (42), s411 (60), s412 (84), s622 (95). The start sits on a raised pad or platform more than 50 cm above its surroundings. The partner can't path off it, but the player can.
- **Enemy route graph and cover data** (mType 30/31) are still 1-08's. LP1's own enemies and mission script are not converted.

**Pace:**
- About 1.5 h for all 37 stages: survey, two general fixes, step links, checks, queue.
- Builds take 4–8 s per stage.
- Per stage is in `work\scratch\lp1port-A\walk_all.log`.

## 15. Why 1-08 ends by itself, and the missing partners (job 06, 2026-10-31)

**It is a timer in 1-08's area code, not data.** No trigger zone, FSM or object is involved. Chris's run: 1-08 playable at 21:16:28, aCampaignResult at 21:20:12 (224 s).

What `aArea_1_08::vfunc_07` (`0x00889360`, the per-frame update) does on top of the base `aAreaEpisodeBase::vfunc_07` (`0x0087B8C0`):
- **State this+0x288:**
  - 0: play the opening event (switch to aEvent)
  - 1: next state
  - 2: wait for bit `0x4000` of `[0x018D08AC]+0x14594`
- **Who sets that bit:** only `aEvent::vfunc_08` (`0x008A33F0` → `0x007E59D0`, at `0x007E5B1F`). That is the end of an event, so it is set right after the opening cutscene. I scanned the whole exe for writes of 0x4000 to +0x14594; that is the only one.
- **Then the timer:** this+0x26C is loaded from the float **6540.0** at `0x01380328`, which is read only by this function (`0x008898EB`). It counts down by the frame time (`[0x018D08AC]+0x68`, 30 units/s). At < 0 it calls `0x0084DBC0(0)`, which clears the area: aCampaignResult → aArea_1_14.
- **The numbers match:** 6540 / 30 = **218 s**. The AreaHit zones are not involved, which is why AreaHit_off didn't help, and no data file holds the timer. A `keep_notrig_noend` table variant can't fix it, so I didn't make one.

**Partners.**
- The same function also handles the AI partners: for **players 1 and 3** (2 in another mode), when they ride a VS, it moves that VS to positions from a runtime table (`0x01873480`) and switches it to scripted driving (+0x5F0 = 4). 1-08's VS FSM (e001: nine `cFSMVS::MovePositionParameter` steps) then drives toward the LP2 pickup.
- That is why only one partner (player 2) stays with Chris in LP1 stages: the other two are taken away to LP2 positions.
- Their spawn points are fine. Our InitPos moves all 5 of 1-08's points (in 1-08, points 1 and 3 sit at z ≈ 1,000,000, the scripted-scene area) next to the LP1 start, on the ground.
- The partners' area FSMs (`ea001`–`ea003`, from `tool\FSM\aArea_1_08\areafsm`) only set area/sync flags and make one call request. They hold no movement goals.

**Fix: DLL draft `work\lp1-port\dll\lp1_area_script.cpp`** (compile-checked). While an LP1 redirect table is loaded, `[LP1Test] AreaScript=`:
- **1 (default):** hook `0x00889360` and run only the base update. No opening cutscene, no partner/VS step, no timed end. All three partners stay on follow behaviour where they spawned.
- **2:** keep 1-08's script, but patch the 6540.0 constant to 3.4e38, so the countdown never ends. The cutscene and the partner/VS step still run.
- **0:** unchanged.

It does nothing without an LP1 table. Integration:
- In `lp1_redirect.cpp`, add `bool Lp1TablesLoaded() { return !g_map.empty(); }` (outside the anonymous namespace) and declare it in `lpc.h`.
- Add `void Lp1AreaScriptInstall();` to `lpc.h` and call it in `main.cpp` after `Lp1RedirectInstall()`.

**Test:** idle 6 minutes in any LP1 stage with `AreaScript=1`.
- The log should say `lp1 area: aArea_1_08 script skipped`.
- There should be no opening cutscene, no aCampaignResult, and three partners around the player.
- If `AreaScript=1` causes a problem (it skips the opening cutscene), use `AreaScript=2`.

## 16. LP1 stages without 1-08's enemies; hook for Thermal's LP1 objects (job 06, 2026-10-31)

**The main recipe `redirect_<stage>_walk_keep_notrig_hk_nav(_visible).txt` changed for all 37 stages.** s112's `redirect_walk_keep_notrig_hk_nav*.txt` changed too.
- 1-08's ObjSets are removed: mType 12 `aArea_1_08_event` (6 humans, 7 VS, 151 Akrid, 27 objects, 3 weapons) and 25 `aArea_1_08_em_easy` (pickups). So is the VS collision `Model\Vs\vscc\vscc`.
- Everything else of 1-08's list stays. The reduced list that crashed in job 05 also dropped the FSM, triggers, AI and effects.
- The previous recipe stays available as **`..._keep_notrig_hk_nav_lp2obj(_visible).txt`** (1-08's objects at LP2 positions) as a fallback.
- Whiteout's `env_mod.py` builds the full tables from the `_visible` walk table, so **the `redirect_env_full_<stage>.txt` tables need a re-run of env_mod** to pick this up.

**LP1 objects from Thermal (`lp1_osf.py`).** When `lpc\<stage>\objset_manifest.json` exists, `build_stage.py` reads it:
- **`files` / `scrlist`:** `[{path or mListName, mType, mPara1..4, class, replace}]`. Entries go into free rows of the script list (rows below 256). `replace: true` (or the `replace` map `{mType: path}`) swaps 1-08's entry of that mType instead; for example LP1 route nodes for mType 30 in place of 1-08's `Way_1_08`.
- **`resources`:** `[{class, path}]`.
- Every listed file also gets an identity line in the table, so `LPC.log` shows `ok` / `FAILED` for it.
- Default classes: 12/25 rObjSet, 30 rAIWayPoint, 31 rIntelligenceBox, 36/39 rArchive.
- Parsing is unit-tested with a sample manifest. No real manifest exists yet; once Thermal's appear, re-run `build_all_walk.py`. Its freshness check doesn't look at manifests, so delete the stage's `manifest.json` first or pass the stages explicitly.
- 1-08's route graph (30) and cover data (31) stay unless the manifest replaces them. Nothing that uses them is left: 1-08's enemies are gone, and the partners use the nav mesh.

**Partners and the auto-end** (§15): the `AreaScript` DLL draft. All five InitPos points, three partners included, are already next to the LP1 start on the ground.

**First test stages:** s104, s111, s102 with `redirect_<stage>_walk_keep_notrig_hk_nav_visible.txt`, plus the AreaScript hook.
Expected:
- no prologue enemies or VS
- three partners near the player (F1 "Players and partners")
- no area end after about 3 m 45 s
