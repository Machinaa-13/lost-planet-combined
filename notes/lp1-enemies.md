# LP1 enemies and objects in LP2 (Thermal, job 07, 2026-10-31)

LP1's placement data (Akrid, humans, VS, weapon pickups, data posts, props) is converted to LP2's format for all 37 stages. For each stage, LP2's own resources for those units are packed into one archive the borrowed area loads. **Nothing is tested in game yet.** No game start, no git, no edits to `work\dll`, `LPC.ini`, `xlive`, or Whiteout's and Permafrost's converters. One read-only LP2 Ghidra probe ran (two command files, one after the other).

Tool: `work\lp1-port\lp1_osf.py [stage ...] [--dry] [--no-arc]`. It is resumable and idempotent, stops between stages on `work\STOP`, and takes ~5 s per stage (~4 min for all 37).

## Short answer

- **Staged for all 37 stages** in `game\LP2\nativePC\lpc\<stage>\`:
  - `ObjSet_lp1.osf`
  - `AreaSet_lp1.asl`
  - `lp1_units.arc`
  - `objset_manifest.json`

  Totals: **3,615 records** (Akrid 464, humans 386 incl. pilot templates, VS 275, objects 1,886, weapons 604). **320 skipped** (§3).
- **The manifest matches Permafrost's §16 format.** I checked it with `build_stage.objset_manifest()`:
  - `files`: `ObjSet_lp1` as mType 12
  - `replace`: `{"14": AreaSet_lp1, "39": lp1_units}`
- **No DLL change is needed**, as long as rArchive redirects load like every other class (they go through the same `getResource` hook; LPC.log already shows rArchive requests there).
- **To pick it up:**
  1. Run `python work\lp1-port\build_all_walk.py s104 s111 s102` (Permafrost's tool, not run by me). Delete the stages' `manifest.json` first or pass them explicitly.
  2. Re-run `env_mod.py --stage <s>` for the full tables.
  3. Test with `redirect_<stage>_walk_keep_notrig_hk_nav_visible.txt`.
- **Biggest caveat: some LP2 classes look different from LP1.** The class names are the same, but LP2 draws some units with its own model: `uAk0D` / `uAk0E` → `ak65`, `uAk40` (the s111 boss) → `ak15`, `uHm42` → `hmba`, `uHm43` → `hma0`. They behave as those LP2 units do. The VS, weapons and most props are LP1's own models (LP2 ships them).

## 1. LP1 OSF format (decoded)

`OSF\0`, version `0x20060626`. The header is the same as LP2's (0x30 bytes: u16 counts Hm/Vs/Ak/Om/Wp, u16 poolWords, u16 unitCount). Then the records, the group table and the unit list, both as in LP2.

Record sizes are **Hm 0xA0, Vs 0xB0, Ak/Om/Wp 0x90**. They were solved from all 21 packs with no remainder, and every record's kind field matches its array.

| LP1 off | Field | LP2 off | Evidence |
|---|---|---|---|
| +00 | kind | +00 | always the array index |
| +04 | group | +04 | 0..127. Two records have 255; written as 127 (never triggered) |
| +08 | controlStatus | +08 | 3 Hm/Ak, 5 Om, 0 Wp: same as LP2 |
| +0C / +0D | ctrl enable / ctrl (08 uCtrlEnemy, 20 uCtrlOm) | +0C / +0D | same values |
| +10 | think (explicit ID) | +10 | all but 2 resolve in LP2's table (`cThinkEmAk0D` …) |
| +14 | boss (byte) | +14 | |
| +18..1C | unit enable, class (3 bytes), variant | +18..1C | same explicit-ID scheme (`uAk0D` = 0x030D0000) |
| +20 | position (vec4; w is stale memory) | +40 | |
| +30 | angle, degrees (vec4) | +50 | |
| +40 | userData[16] | +74 | **same meaning as LP2**: uOm7100 `[1000,…]`, uOm860f `[50,…]`, uAk0D `[0,8,8,…]` in both games |
| +80 | id (editor slot) | +110 | rising within each kind in all 21 files |
| +84..8F | unused (stale memory) | — | |
| Hm +90..9F | rightArm, leftArm, reserve (5 bytes each), crossNo | +120..12F | byte patterns identical to LP2's |
| Vs +90..A3 | rightArm, leftArm, rightShoulder, leftShoulder | +120..133 | identical |
| Vs +A4 | riderParam: index into the file's Hm list | +134 | points at a **pilot template**: an Hm at the origin, group 98/99, id 250/251/255/511 |

LP1 has no parent, outline, scale or userPos fields. They are written as LP2's neutral values (off, 1/1/1, zero). akRiderParam is −1.

**Spawning.** Group 0 is spawned at area start. The other groups are spawned by AreaSet or AreaHit zones with SUCCESS 0x80 and `OBJ SET NO`. This is the same in LP2: in all twelve LP2 areas checked, group 0 is the only group never named by a zone. Pilot templates sit in groups no zone names, so they never spawn on their own.

## 2. How LP2 loads unit resources (found in the exe)

- Area load (`0x007D50D0` → `0x007D4420` for aAreaEpisodeBase) walks a **hard-coded per-area list** in the exe:
  - table at `0x01730FE0`: 186 entries of (list pointer, episode, chapter)
  - each list holds names; each name is loaded as `arcLp2Xml\autoArc\<name>.arc`
  - names with flag 1 load as `arcXmlTmpPC\customParts\<name>`
- 55 classes on a **global list** at `0x017315B8` are skipped. Examples: `uOm7100` data post, `uWp41/43/44`, `uOm860e`, `uOm8639`, `uWp08`, `uAk31`. Their autoArc files are 8-byte empty archives, and their models live in `arcXmlTmpPC\aPowerOn`, which is always resident.
- **The OSF unit list is not used for loading.** So a borrowed 1-08 has only 1-08's units: `uAk0E`, `uAk0B`, `uAk01`, `uHmDa`, `uVsA2` …
- **Our fix is data only.** ScrList mType 39 (handler `0x0087E290` case 0x27) does `getResource(rArchive, path, 1)` and keeps the archive referenced until the area unloads.
  - Our `lp1_units.arc` (ARC v8) holds every entry of LP2's `autoArc\<class>.arc` for each unit and arm-weapon class placed in the stage, de-duplicated.
  - It also holds 1-08's own mType 39 resource, `event_lp2\arcList\aArea_1_08`, an `ARCS` reference list that keeps 1-08's event resources resident. It goes in as an entry, so nothing of 1-08's is lost.
  - Size: 1–51 MB per stage, 973 MB for all 37 (game folder only).
- **If the archive doesn't take** (LPC.log shows no `ok` for `lpc\<s>\lp1_units`, or units are invisible or crash on spawn), the fallback is a DLL patch. While an LP1 stage is active, point 1-08's entry at `0x01731028` (list pointer) at our own name list. About 1 h.

## 3. What was skipped (320 records)

A record is kept when its class exists in LP2's exe and LP2 has resources for it (non-empty autoArc, or the global list).

| Skipped | Records | Why |
|---|---|---|
| `uAk31` | 56 (s151 41, s102, s131, s141, s211, s603) | on LP2's global list, but LP2 never places it and ships no resources |
| LP1-only doors / lifts / gimmicks (83xx) | 85 (`uOm830e` 34 in s501, `uOm8305` 27 in s112/s113, `uOm8304` 6, `uOm8300` 8 …) | no LP2 class |
| LP1-only debris and props (82xx, 86xx) | 170 (`uOm8668` 20, `uOm8604` 19, `uOm8200` 16, `uOm8620` 15, `uOm864a` 15 …) | no LP2 class |
| `uAk10` (s224 boss + 3 in s223), `uVs08` (s223), `uHm04` (s223) | 6 | no LP2 resources |
| pilot templates `uHm05` / `uHm08` / `uHm09` | 4 | their VS keep riderParam −1 (no pilot) |

Other adjustments:
- Two think IDs unknown to LP2:
  - `uOm865a` gets LP2's own `cThinkOm865a`.
  - `uOm8220` gets controller off.
- Arms whose weapon class has no LP2 resources are disabled. None occurred in the first three stages.

## 4. Spawn zones and what will not spawn yet

- `AreaSet_lp1.asl` is LP2's own 1-08 AreaSet (template header) with LP1's zones of the stage.
  - Kept from LP1: shape, angles, height, corners, OBJ SET NO 1–4 and ctrl.
  - SUCCESS = 0x80. CHECK and the flag checks are cleared, because LP1's mission flags mean nothing to LP2: a zone fires when you walk in.
  - **It replaces 1-08's AreaSet (mType 14).** Otherwise 1-08's zones would spawn our LP1 group numbers at 1-08's positions.
- LP1 AreaHit zones with the obj-set bit would be added too, but **no stage has any**.
- **306 records sit in groups no zone names.** LP1's `cStage` code or events spawn them, so they won't appear until mission flow is ported. Biggest cases:

  | Stage | Groups never spawned |
  |---|---|
  | s124 | group 40: 109 records |
  | s413 | group 80: 84 |
  | s123 | groups 20, 50, 60: 63 (no AreaSet at all; the fortress boss arena) |
  | s105 | group 50: 9 |

- First test stages: **s104 and s111 have no such groups.** In s102 only 9 records are affected.

## 5. Not done (listed)

- **Enemy routes (mType 30).** LP1 `rRouteNode` is an XFS list of boxes with links and costs. LP2 `rAIWayPoint` is a binary `WAY` v0x10 format, not decoded yet. Estimate 0.5–1 day. Many LP1 stages carry only a dummy route: s111 has 1 node, s104 12, s102 128. 1-08's `Way_1_08` stays in the meantime. If LP2 Akrid or soldiers path badly, this is why.
- **Area AI (mType 31, rIntelligenceBox)** stays 1-08's.
- **Mission flow** (objectives, stage changes, checkpoints, the 306 code-spawned records): the cStage port (QA note §4 #2).
- **Partners riding VS:** unchanged (AreaScript hook).

## 6. Per stage

`start` = records spawned at area start (group 0); `zone` = spawned by our zones; `never` = in groups nothing we carry triggers.

| Stage | Mission | Kept | start | zone | never | Skipped | units.arc MB |
|---|---|---|---|---|---|---|---|
| s223 | Mission00 | Hm 13 Vs 2 Ak 5 Om 10 | 10 | 20 | 0 | uAk10 3, uHm04 2, uOm8318 1, uOm8604 12, uOm8637 2, uOm863f 1, uVs08 1 | 20.2 |
| s104 | Mission01 | Vs 3 Ak 24 Om 90 Wp 19 | 108 | 28 | 0 | uOm8200 5, uOm8653 2 | 22.2 |
| s111 | Mission01 | Vs 6 Ak 21 Om 53 Wp 9 | 68 | 21 | 0 | uOm8300 2 | 17.5 |
| s102 | Mission02 | Hm 28 Vs 7 Ak 18 Om 161 Wp 32 | 199 | 37 | 9 | uAk31 4, uOm8200 4, uOm8300 2, uOm861b 2, uOm861c 2, uOm861d 2, uOm861e 2, uOm8620 14, uOm8621 1, uOm8623 1, uOm8624 2, uOm8625 1, uOm8626 1, uOm8627 1, uOm8628 3, uOm8629 1 | 40.5 |
| s105 | Mission02 | Hm 22 Vs 2 Ak 6 Om 41 Wp 5 | 45 | 20 | 10 | uOm8620 1, uOm8622 1 | 32.9 |
| s106 | Mission02 | Hm 9 Vs 2 Om 19 Wp 2 | 22 | 4 | 5 | - | 12.8 |
| s121 | Mission02 | Hm 30 Vs 1 Om 66 Wp 5 | 66 | 36 | 0 | - | 14.9 |
| s124 | Mission02 | Hm 49 Vs 6 Om 96 Wp 19 | 20 | 40 | 109 | uOm8303 1, uOm864a 15, uOm864b 7, uOm864c 4 | 21.0 |
| s123 | Mission02 | Hm 17 Vs 10 Om 32 Wp 11 | 5 | 0 | 63 | uOm8207 2 | 19.6 |
| s131 | Mission03 | Vs 18 Ak 13 Om 61 Wp 66 | 146 | 12 | 0 | uAk31 2, uHm05 (pilot) 1 | 22.8 |
| s201 | Mission04 | Hm 2 Ak 27 Om 33 Wp 16 | 43 | 32 | 3 | uOm8200 3, uOm8312 1 | 19.2 |
| s202 | Mission04 | Hm 21 Vs 1 Ak 3 Om 35 Wp 7 | 42 | 24 | 0 | - | 20.9 |
| s204 | Mission04 | Hm 9 Vs 3 Ak 21 Om 31 Wp 17 | 49 | 28 | 3 | uOm8306 1, uOm831d 4 | 31.0 |
| s205 | Mission04 | Vs 2 Ak 5 Om 3 Wp 11 | 16 | 4 | 1 | - | 15.9 |
| s211 | Mission05 | Ak 15 Om 48 Wp 10 | 43 | 30 | 0 | uAk31 3 | 8.9 |
| s112 | Mission05 | Vs 4 Ak 31 Om 78 Wp 16 | 98 | 31 | 0 | uOm8305 21 | 20.8 |
| s113 | Mission05 | Vs 4 Ak 4 Om 54 Wp 17 | 75 | 2 | 2 | uOm8200 4, uOm8300 1, uOm8304 6, uOm8305 6 | 32.1 |
| s221 | Mission06_0 | Hm 26 Vs 7 Om 54 Wp 8 | 59 | 35 | 0 | uOm8222 1, uOm8642 1 | 34.8 |
| s222 | Mission06_1 | Ak 4 Om 5 Wp 2 | 8 | 0 | 3 | uOm8219 1 | 7.6 |
| s224 | Mission06_1 | Om 4 Wp 8 | 12 | 0 | 0 | uAk10 1, uOm821c 1, uOm8604 7, uOm8642 1 | 1.1 |
| s132 | Mission07_0 | Hm 27 Vs 30 Om 73 Wp 29 | 150 | 8 | 0 | - | 30.2 |
| s151 | Mission07_1 | Hm 3 Vs 22 Om 90 Wp 39 | 148 | 4 | 1 | uAk31 41, uOm8216 4 | 34.6 |
| s141 | Mission07_1 | Hm 18 Vs 6 Ak 34 Om 32 Wp 25 | 60 | 54 | 0 | uAk31 4, uOm820b 3, uOm820c 3, uOm830c 1 | 28.3 |
| s401 | Mission08_0 | Vs 2 Ak 24 Om 102 Wp 19 | 123 | 23 | 1 | uOm8211 2, uOm8668 1 | 31.4 |
| s402 | Mission08_0 | Vs 6 Ak 29 Om 68 Wp 33 | 107 | 28 | 1 | uOm8668 3 | 48.5 |
| s501 | Mission08_1 | Hm 29 Vs 19 Ak 7 Om 88 Wp 31 | 128 | 45 | 0 | uOm830e 34, uOm863b 6, uOm8668 7 | 43.5 |
| s502 | Mission08_1 | Hm 2 Vs 14 Om 31 Wp 19 | 53 | 10 | 1 | uOm830d 1, uOm8319 1 | 34.5 |
| s413 | Mission09 | Hm 51 Vs 16 Ak 12 Om 97 Wp 16 | 28 | 79 | 84 | uOm8221 4, uOm8668 5 | 33.4 |
| s411 | Mission09 | Vs 5 Ak 39 Om 66 Wp 18 | 89 | 38 | 1 | uOm8212 1, uOm8221 3, uOm8300 1, uOm865e 6 | 41.8 |
| s412 | Mission09 | Vs 4 Ak 15 Om 47 Wp 12 | 49 | 29 | 0 | uOm8300 2 | 31.4 |
| s601 | Mission10_0 | Vs 2 Ak 31 Om 39 Wp 17 | 57 | 31 | 1 | uOm8632 6 | 26.4 |
| s602 | Mission10_0 | Vs 3 Ak 26 Om 34 Wp 15 | 53 | 24 | 1 | - | 35.2 |
| s603 | Mission10_0 | Vs 3 Ak 3 Wp 12 | 15 | 0 | 3 | uAk31 2, uOm821b 1 | 18.2 |
| s611 | Mission10_1 | Hm 24 Vs 7 Ak 14 Om 67 Wp 15 | 38 | 88 | 0 | uHm08 (pilot) 1, uOm8668 2 | 44.5 |
| s612 | Mission10_1 | Hm 5 Vs 46 Ak 4 Om 48 Wp 24 | 23 | 100 | 3 | uHm08 (pilot) 1, uOm8668 2 | 50.8 |
| s621 | Mission11_0 | Hm 1 Vs 11 Ak 29 Om 26 | 26 | 40 | 0 | - | 21.0 |
| s622 | Mission11_1 | Vs 1 Om 4 | 4 | 0 | 1 | uHm09 (pilot) 1 | 2.2 |

## 7. For Permafrost (relay via main)

- `lpc\<stage>\objset_manifest.json` exists for all 37 stages, in your §16 format:
  - `files`: `[{path: lpc\<s>\ObjSet_lp1, mType: 12, class: rObjSet}]`
  - `replace`: `{"14": lpc\<s>\AreaSet_lp1, "39": lpc\<s>\lp1_units}` (classes from your `CLASS_FOR_MTYPE`: rAreaSetLayout, rArchive)
  - `resources`: `[]`
  - Extra keys `report` and `notes` are informational; your reader ignores them.
- Please re-run `build_all_walk.py` for the stages (first: s104, s111, s102), then Whiteout's `env_mod.py` for the full tables.
- **Row order:** our mType 12 row is appended, while the replaced 39 row sits at the end of 1-08's list. The ScrList handler only loads the rObjSet at that point. Units are created later, at area start, so the order shouldn't matter. If units come up without models, move the 39 row before the 12 row.
- mType 30/31 stay 1-08's (no LP1 route converter yet). The manifest will add `"30": …` once there is one.

## 8. What to check in game (s104, s111, s102)

- **LPC.log:**
  - `lp1: rObjSet lpc\<s>\ObjSet_lp1 ok`
  - `rAreaSetLayout … AreaSet_lp1 ok`
  - `rArchive … lp1_units ok`
  - no FAILED
- **s104** (Mission 1 part 1, snow town):
  - Akrid near the start: uAk0E ×10, uAk09 ×6, uAk00 / 0B ×3 each, uAk0D ×2
  - 3 empty VS, 19 weapon pickups, 2 data posts
- **s111** (hive caves):
  - 21 Akrid
  - boss `uAk40` (flagged boss; LP2 model ak15) in the hive chamber at (−222, 3134, −30680)
  - 6 empty VS, 2 data posts
- **s102** (Mission 2 city): 28 humans (uHm43 pirates with uWp01 machine guns) and VS with pilots.
- **Crash on spawn or invisible units:** check the 39 archive first (§2 fallback).

## 9. Pace log

| Work | Estimate | Actual |
|---|---|---|
| LP1 OSF layout (fields, sizes, riders, userData match) | 2–3 h | ~5 min |
| How LP2 preloads units (exe table, global list, mType 39 path): 1 Ghidra probe pair | 2–4 h | ~8 min |
| `lp1_osf.py` (OSF writer via osf.py, AreaSet, unit archive, manifest, checks) | 0.5 day | ~8 min |
| All 37 stages staged | — | ~6 min machine |

Total about 25 min of wall clock (21:20 → 21:45, notes included) against "writer 0.5 day + loading 0.5 day" in the QA note; the per-row times above are rough splits.

## 10. Follow-up 1: uWp05 pickups hang the area (in game, s104)

**Symptom (main session):** the area never finishes loading, and players and partners hang under the ground. Five uWp05 pickups alone cause it, with or without `lp1_units.arc`, and no missing-file lines are logged.

**What I checked (LP2 Ghidra, read only):**
- **The resources are complete.** The uWp05 class readiness check (`uWp05::vfunc_41` `0x00C8E970` → `0x00C8E870`) asks for:
  - model, motion, hit and button-action files: in `lp1_units.arc`
  - vibration `Vibration\wp\wp_Shortrange`
  - sound `WP\WP_11\WP_11`
  - weapon base
  - shell groups 9 / 0x0F / 0x15 → `effect\prov\sh\sh31\sh31` + `SH_COMMON`
  - its effect provider

  Everything outside the archive sits in `aPowerOn` and is kept loaded by LP2's own global shotgun **uWp31**. uWp31 needs exactly WP_11 and wp_Shortrange, and its effect provider even carries LP1's `sht_wp05_ikd_shotgun_muzl`.
- **A check across the board finds no gap.** I collected the readiness dependencies for all 155 classes (ours, 1-08's list, the global list) to 3 call levels: no placed class needs a resource that is neither in its own archive nor held by a global or 1-08 class. So the "resources not in the preload lists" theory doesn't explain it.
- **LP2 never places uWp05.** It isn't in any of LP2's 243 sets, not as a pickup and not as an arm. It only appears on area 6_06's preload list. Same for uWp01–06 as pickups. uWp05 is the only one of those with the slot set 360–365 / 375 / 400 / 420 apart from uWp02. The hang is in code I didn't trace further.

**Fix in `lp1_osf.py`:** `REMAP = {"uWp05": "uWp31"}`, applied to pickups and to weapons carried by humans and VS (`--remap` replaces the table for experiments).
- uWp31 is LP2's shotgun. It is global (always resident) and LP2 places it as a pickup 241 times.
- userData is set to 0, which matches LP2's uWp31 pickups.
- Affected: 36 pickups and 24 held weapons in 23 stages.

**Same situation elsewhere (task 3):**
- **By the criterion asked about, no class:** every kept class is either global or carried by `lp1_units.arc` (by construction).
- **By the real risk, 42 placed classes are never placed by LP2 itself.** Of those, 8 already stood fine in s104: uAk00, uOm7003, uOm8601, uOm8602, uOm8613, uOm862e, uVsE3, uWp04.
- **Closest relatives of uWp05:** **uWp02** (29 placements in 12 stages) and **uWp06** (80 in 12 stages). Both are LP1 hand weapons LP2 never places, with their own effect providers. uWp03 is placed by LP2 only as a VS arm.
- The full list is in `work\scratch\thermal\osf\proven.json`.

**Probe files for bisecting.** `lpc\<stage>\probe\ObjSet_<class>.osf` holds one file per class per stage, with only that class (VS without pilots). To test a single class, point the table's `rObjSet lpc\<s>\ObjSet_lp1` line at `lpc\<s>\probe\ObjSet_<class>` (keep `.osf` off the path).

## 11. Follow-up 2: data posts can't be activated; snow mounds ("Q Dig") do nothing

**Data posts: found, fixed.** The cause is **`userData[15]`**, not the kind:
- **Kind is not the cause.** LP2's own posts are kind 1 (165 of 178), the same as ours.
- **How LP2 reads `userData[15]`.** `uOm7100::vfunc_52` (`0x00CFFF50`) reads it as `mUserWork_15`, "appear later":
  - when non-zero, it sets `mBtnAct.mSleep = true` (no activation) and `mUserWork_8 = 1`
  - `mAppearlateScaleY` is set to a small value, so the post is drawn squashed: **the knee-high canister in Chris's shot** (`work\scratch\shots\chris_look5_full.png`)
  - LP2 raises such posts later from a script
- **LP1 sets it to 7 on 73 of its 79 posts** (LP1 meaning unknown). LP2 leaves it 0 on every record of its 243 sets, except 5 posts that appear late on purpose.

Changes in `lp1_osf.py` (`lp2_fixups()`, all 37 stages re-staged):
1. **`userData[15]` is cleared on every record** (35 stages). LP1 also uses it on Akrid/VS (3–12) and uOm7003 (1/2/4/8). LP2 never uses it there, so clearing is the safe reading.
2. **Data posts are numbered like LP2's.** `userData[1]`, `[2]` and `[7]` = 0..n−1 per stage:
   - LP2 uses [1] as the post number and [2] as `mRespornIdx`, the index into the respawn table (`0x007E2130`).
   - LP1 had e.g. 34 there, which would index outside the table.
3. **`userPos[0]`** = the respawn point after capturing a post. LP2 posts carry one 14–170 m away; LP1 has none. I use the **nearest LP1 continue point** (AreaHit CONTINUE POS) or the stage start.

- **Activation doesn't depend on 1-08's script.** The post reads only its own fields (`mNowOccupiesLevel`, `mExecFlag` from `vfunc_27`) and the game mode. AreaScript=2 is not needed for posts.

**Snow mounds: not pinned yet.** No class in s104 has a button-action resource except the data post, so the "Q Dig" prompt comes from code. The best candidate is **uOm7003** (13 in s104, 286 overall), LP1's buried pickup:
- LP2 never places uOm7003.
- `uOm7003::vfunc_96` (`0x00D49E90`) runs a timer, then calls `0x00D48E20(userData[1])`. That only sets bit `userData[1]` in a 16-bit mask of a game manager, then removes the object. LP1's userData[1] is 1–4.
- So in LP2 "digging" one probably reveals nothing visible. LP2 has no item-drop path for this class (LP2's other 70xx pickups use other classes).
- The other s104 candidate is uOm860e. Its action is gated by a bit `0x80000000 >> userData[2]` in `g_sMain+0x14648`, a global progress mask, and LP2's own 860e records also have [2] = 0.
- **Next step:** identify the class with the probe files (`probe\ObjSet_uOm7003` vs `ObjSet_uOm860e` vs `ObjSet_uOm8601`). If it's uOm7003, the clean fix is a remap to an LP2 pickup that drops T-ENG, or a small DLL hook on `0x00D48E20` that spawns LP1's item. I'll do that once the class is confirmed.

**Kind check for every shared class.** `unit.kind` is kept when LP2 uses that value for the class; otherwise it becomes LP2's most common kind for the class. Changes over all 37 stages:
- uWp08 0→1 (12 stages)
- uVs32 0/3/4/5→1
- uHm43 3/4/16/32/48/64→5
- uAk09 3→2
- uAk18 1/2/8→10
- uOm860e 1→0
- uOm8220 1→0
- uVs00/01/03/05 2→0
- uAk05 1→0
- uAk11 3/16→0
- uOm860f/862f/8636 0→1
- uOm8643/8645 1→0

For classes LP2 never places there is no reference, so LP1's kind stays. The exception is humans with kind ≥ 16 (LP1 bit flags), which become `kind & 0x0F`. The per-class table (ours vs LP2, kind and userData[15]) is in `work\scratch\thermal\osf\kinds.json`.

## 12. What to test (no table rebuild needed)

The ScrList paths are unchanged; only `ObjSet_lp1.osf` and `lp1_units.arc` were rewritten for all 37 stages. **This overwrote the uWp05-stripped `ObjSet_lp1.osf` in s104/s111/s102.** Your copies `ObjSet_lp1.thermal.osf` are untouched.

1. **s104, normal table, AreaScript=1.**
   - The area loads (uWp05 is now uWp31 shotgun pickups).
   - The **2 data posts stand full height and activate**. After capturing, a respawn should put you at the nearest LP1 continue point.
2. **s102:** loads with uWp02 pickups (first test of uWp02).
3. **Snow mounds:** in s104, load `probe\ObjSet_uOm7003` alone, then `probe\ObjSet_uOm860e`, then `probe\ObjSet_uOm8601`. Note which shows "Q Dig", and what digging does (object disappears? anything on screen?).
4. **uWp06** first appears in s132/s141/s151 (Mission 7). Test with `probe\ObjSet_uWp06` there when convenient.
5. If anything hangs, bisect with the per-class probe files.

**Pace (follow-ups):**

| Work | Actual |
|---|---|
| uWp05 hang analysis, dependency closure for 155 classes, remap | ~45 min |
| Data post cause (userData[15] / respawn index / respawn point), mound analysis, kind table, re-stage | ~40 min |

## 13. Follow-up 3: see-through car in s104 (uOm8607); buried props

**Finding: it's not a broken / parts-hidden state; the car is buried.**
- **Our records match LP2's own uOm8607 placements exactly:** kind 1, controlStatus 5, `cThinkOm8607`, userData `[5,0,…]`, no parent. LP2 places 23 of these, and 9 of them also have setPS3 0.
- **The model is the same car.** LP1's om8607 and LP2's autoArc om8607 have the same bounding box. LP2's version is a lighter port: 81 meshes and 13 bones against LP1's 99 meshes and 25 bones, and one fewer material.
- **LP1 placed the two s104 cars 0.9 m and 1.5 m below the snow, tilted 16° and 14–18°.** The walkable surface there is −17592 / −17544, and the visible snow mesh −17568 / −17505. Only the roof pillars and window frames stick out: exactly the "dark edges and window frames" in the shot.
- **It's systematic across LP1.** Of 50 uOm8607 placements, 35 sit more than 50 cm under the walkable surface (median 94 cm). Others like it:

  | Class | Median depth | Placements under (of total) |
  |---|---|---|
  | uOm860c | 71 cm | 39 of 72 |
  | uOm863a | 94 cm | 18 of 29 |
  | uOm8649 | 67 cm | 16 of 29 |
  | uOm862f | — | 22 of 93 |
  | uOm8658 / 8659 / 8657 / 865a | ~1 m | — |

  Either LP1 drops these physics props onto the ground at spawn, or LP1's version carries snow that hides the burial. Either way they look wrong in LP2. Table: `work\scratch\thermal\osf\buried.json`.

**General rule added to `lp1_osf.py` (`lp2_fixups`, "lift"):**
- **When a placement is lifted:** it's an Om, Vs or Wp record, there is nothing walkable within 50 cm below its origin, and there is a walkable surface (LP1 up-facing collision) 30–250 cm above. It is then lifted onto that surface; its tilt is kept.
- **Exception:** models that reach more than 30 cm below their origin (hanging or lying parts such as uOm8601, 862e, 863c, 8635, 8644) are never lifted.
- **Result over all 37 stages:** 250 placements lifted, mostly uOm862f 45, uOm8607 44, uOm860c 42, uOm863a 19, uOm7003 16, uOm8643/8636 10 each. That includes 6 weapon pickups that could not have been picked up from under the snow, and 1 data post.

**Other shared object classes checked for a "drawn broken / hidden" symptom:**
- **None had record fields that differ from LP2's own placements.** Kind and userData[15] were already aligned (§11).
- **LP2 ships lighter or different models for 12 classes:** uOm7100, 8607, 865c, 860e, 860f, 8614, 8636, 8639, 863a, 8643, 8645, 8646. Fewer meshes, bones or materials; e.g. uOm860e has 38 meshes in LP1 vs 4 in LP2, uOm8639 88 vs 2. So these will look simpler than in LP1, but they are complete LP2 models, not hidden parts. The comparison is in `work\scratch\thermal\osf\modcmp.json`.

**"The pit is missing" (s104):** waiting for the screenshot. Possibly an LP1 object we skip (uOm8200 ×5 and uOm8653 ×2 are the only skipped classes in s104), or LP1 effects/scenery.

**Test:** re-staged all 37 stages; only `ObjSet_lp1.osf` changed, no table rebuild needed. In s104 from (−5558, −17573, 8660) looking W/SW, the two cars should now sit on the snow, tilted, with their bodies visible.

| Work | Actual |
|---|---|
| Car analysis, burial survey (37 stages), lift rule, model comparison, re-stage | ~35 min |

## 14. Follow-up 4: `--lift` switch (not re-staged)

- **"The pit"** is LP1's OceanWater plane (s100env). Whiteout is adding it as scenery; nothing to change here.
- **Buried cars are probably LP1's intended look** (half-buried wrecks). So `lp1_osf.py` now has `--lift interactive|all|none`:
  - **interactive (new default):** lifts only what the player has to reach: weapon pickups (Wp), VS, and data posts (uOm7100). Props and wrecks stay where LP1 put them.
  - **all:** the §13 behaviour (every Om/Vs/Wp record).
  - **none:** no lifting.
- **The staged files are still from the §13 run (= `all`).** Re-stage after Chris decides:
  ```
  python work\lp1-port\lp1_osf.py --lift interactive --probe all
  ```
  That's about 5 min for all 37 stages, and only `ObjSet_lp1.osf` changes.
- **Dry run, `--lift interactive`:**
  - s104: nothing lifted (its 4 cars and 10 uOm862f stay buried, as in LP1)
  - s102: 1 data post, 2 uWp01, 1 uWp08, 2 uWp31
- **Note:** the program prints only the first 10 log lines per stage; the full list is in each stage's `objset_manifest.json` → `report.log`.

**Re-staged 2026-11-01 with `--lift interactive` (Chris's decision).**
- **New `--osf-only` flag**, used for this run: it rewrites only `lpc\<stage>\ObjSet_lp1.osf`. All 37 were rewritten and re-read byte for byte through `osf.py`. The AreaSet, unit archive, manifest and probe files are untouched; the other files that changed during the run are Whiteout's parallel env/Scr rebuild.
- **12 placements lifted in total:**
  - weapon pickups: uWp01 ×6, uWp08 ×2, uWp31 ×2, uWp04 ×1
  - 1 data post (s102)
  - no VS

  Cars and props stay where LP1 put them.
- **Correction to §13:** the 250 "lifted" figure was summed from the program's console output, which shows only 10 log lines per stage, so it undercounts the `all` mode.

## 15. Follow-up 5: the s104 car still looks "transparent" (snow-white body)

Comparison image: `work\scratch\thermal\car\car_compare.png` (single textures in the same folder; decoder `work\lp1-port\qa_tex_png.py`).
- top left: LP1 `om8607_BM-00` (s104's pack)
- top right: LP2 autoArc `om8607_BM-00`
- middle left: LP1 `om8607_BM-01` (only in the volcano pack m80_s400)
- middle right: LP2 `om865c_BM-00`
- bottom: LP1 `om8607_MM-00`

My software renderer can't draw the skinned car models (different vertex formats), so the comparison is texture by texture.

1. **LP2 has no snowy-vs-rusty kind for this car.** All 23 of LP2's own uOm8607 placements are kind 1, and the class has a single texture. Its areas are 1-01, 1-03, 1-05, 1-06, **1-08 (4 in its own event set)**, 1-09, 1-10, 1-14, 2-01, 4-03 and 4-10. The only variant is the separate class **uOm865c**: the same mesh with its own half-resolution texture that has no snow strips. LP2 places it once, in 2-13.
2. **LP1's s104 car uses the same texture LP2 uses.** It's rusty olive panels with snow only on the top edges (top-left vs top-right in the image: identical). LP1's second variant `BM-01` (no snow edges = LP2's om865c) only exists in the volcano pack.
   - **So the white body doesn't come from texture choice.** The mesh is the same car too (identical bounding box).
   - **Difference 1, the mask (`_MM`).** LP1 ships a real 256×128 mask for the car (bottom of the image). LP2 ships a flat-white 8×8 placeholder, as it does for 610 of its 833 object masks.
   - **Difference 2, the model.** LP2's model has 13 bones and 2 materials; LP1's has 25 bones and 3 materials.
3. **What makes it white is still unknown.** Not the snow-area flag: `sGameManager.mIsSnowArea` (+0x2EE) is only read for footstep/effect variants (`0x00C6D7A0`, `0x009B8690`) and character setup, not rendering. Two candidates remain:
   - (a) LP2's object shader paints up-facing surfaces with snow wherever the mask allows, and LP2's flat-white mask allows it everywhere;
   - (b) the body texture isn't bound and a white default is drawn.

   **One test separates them** (no data change): load s104 with `redirect_s104_walk_keep_notrig_hk_nav_lp2obj_visible.txt`. That recipe keeps 1-08's own four uOm8607 cars (LP2's records, LP2 positions). If they also look white under LP1's environment, it's (a), a shader/environment effect. If they look rusty, it's something about our records or placement.
4. **Options, cheapest first** (none applied; nothing re-staged):
   - **Remap uOm8607 → uOm865c** (same car, no-snow texture; one table line in `REMAP`, re-stage ~5 min). This only helps if the cause is the texture binding. Under (a) the half-res rust will be painted white too.
   - **Ship LP1's own mask:** convert LP1 `om8607_MM-00` with `lp1_tex`, plus one texture redirect line for `model\om\om8607\om8607_MM-00` in the stage table. That's about 30 min. If (a) is right, snow then only sits where LP1's mask is white (the top edges), which is LP1's look.
   - **Ship LP1's whole car model through `lp1_units.arc`: not recommended.** It needs a skinned-model MOD converter (Whiteout's converter handles static scenery only), which is days of work, and the texture is the same anyway.

## 16. Follow-up 6: LP1's real object masks (option 2), staged as a separate table

**Tool:** `work\lp1-port\qa_objmask.py` (new). It finds LP2 mask textures (`_MM`) that are flat-white 8×8 placeholders, for every unit class we place (units and held weapons, all 37 stages), and swaps in LP1's real mask when it fits:
1. LP1 has a mask of the same name that is real: more than 512 bytes and not one repeated block. LP1's 112–244-byte masks are placeholders too.
2. The model is LP1's: every LP2 colour texture (`_BM`) in that model folder exists in LP1 under the same name and size, so LP1's mask fits the UVs. This excludes LP2's remodelled units.

Those masks are converted with `lp1_tex.convert` (BC1, LP2 format 25, the same format as LP2's placeholder) to `lpc\objmask\<LP2 path>.tex`, and the redirect lines go to **`lpc\redirect_lp1_objmasks.txt`**.

**How many classes this affects:**

| Step | Count |
|---|---|
| Classes we place | 96 |
| LP2 mask textures checked | 354 |
| Classes with a flat-white placeholder | 96 placeholders |
| Classes with a real LP1 mask on the same model | **14 classes, 15 textures** |

The 14 classes:
- Akrid: uAk09, uAk89 (share ak09's mask), uAk21
- Objects: **uOm8607** (and uOm865c, which uses the same `om8607_MM-00` path), uOm8639
- VS: uVs34
- Weapons: uWp42, uWp43 (3 masks), uWp44, uWp45, uWp46, uWp47, uWp4E, uWp50

The other placeholders have no usable LP1 mask (LP1's is a placeholder too, or LP2 remodelled the unit). They stay as they are.

**Staging is a pure table addition.** Nothing else changed: no ObjSet, archive or manifest. Use it in every LP1 stage by appending it to the redirect list:
```
[LP1Test]
Redirect=lpc\redirect_env_full_s104.txt;lpc\redirect_lp1_objmasks.txt
```
The scope is `RedirectScene=aArea_1_08`, like the other tables. For other stages, swap the first table only; the mask table is the same.

**Limits:**
- **The swap only applies to models loaded while an LP1 stage loads.** That covers everything from area preload lists and our `lp1_units.arc`, including uOm8607, which is on 1-08's own list.
- **The always-resident classes are loaded at boot,** before any LP1 scope: uOm8639, uWp43 and uWp44 keep LP2's placeholder. The other 11 classes get LP1's mask.
- **If the car still looks white with LP1's mask,** the mask isn't what drives it. The fallbacks are the uOm865c remap (one `REMAP` line, not applied) and your A/B with the lp2obj table.

**Update (Warp's test, LPC.log 2026-11-01 10:55):**
- **The scene-scoped masks work.** `om8607_MM-00` and `ak09_MM-00` are requested again in aArea_1_08 and redirect `ok`, so the car gets LP1's mask with the normal scope.
- **The five masks of the always-resident classes are only requested at boot** (scene aLogo, "out of scope"): `wp43_MM-00/01/02`, `wp44_MM-00`, `om8639-00_MM`.
- **Fix:** only those 5 lines now carry the every-scene column `*`. The other 10 stay scoped to aArea_1_08.
- **Consequence:** the `*` lines also apply in LP2's own maps. uWp43, uWp44 and uOm8639 then show LP1's mask there too. That's fine, because the rule only swaps masks where the model is LP1's own.
- The table takes effect at the next game start, since these are boot loads.
