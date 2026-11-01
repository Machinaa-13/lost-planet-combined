# LP1 stages, round two: visible side (track D, Whiteout, job 06)

Date: 2026-10-31. Section for the main session to merge into `notes\lp1-map-test.md`. The walkable side of the new stages, the 1-14 crash and redirect scoping are Permafrost's (D.1).

Tools: `work\lp1-port\stage_mod.py`, `lp1_mod.py`, `env_mod.py` and `lp1_tex.py` (changed); `survey_mod.py` (new).
Copied from Steam with copy only into `source-files\LP1\`:
- `s211.arc`, `s113.arc`, `m50_s210.arc`
- for D.4: every other `sNNN.arc` and mission pack (`m*.arc`), 3.2 GB

No game start, no git, no `LPC.ini` / dll edits. LP1 Ghidra was used read-only (`probe_lp1.py`). No LP2 Ghidra.

## Short answer

- **D.2: all of Mission05 (s211 → s112 → s113) is converted: scenery, lightmaps and environment.**
  - Each stage has a visible + environment table that borrows aArea_1_08 like s112.
  - **Not checked in game yet.** s113 and s211 have no walk tables yet; those are Permafrost's.
- **The s112 leftovers are done.**
  - LP1's 14 point lights are added to the Light scheduler as LP2 `uPointLight` objects.
  - The extra hemisphere light (`s112scr08`, group 0x100) turns out to be the particle/effect light. It goes into LP2's Effect-scheduler hemisphere.
- **D.4: every scenery model of all 37 LP1 stages now converts and passes the self-checks** (dry run, nothing written):
  - 202 models, 5.9 M triangles, 9,838 textures.
  - The environment inputs read for every stage.
  - The survey found and fixed two real converter bugs (below).
  - The estimate is in §4.
- **Full test tables** for s211 and s113 exist: `lpc\redirect_env_full_s211.txt` and `lpc\redirect_env_full_s113.txt` = Permafrost's walk/visible table + my env table.
- **D.3 (radar map): not quick, parked at analysis** (main session's decision).
  - 1-08 has *no* radar map in LP2 itself: its entry in LP2's radar table has no name. That's why it was blank.
  - Showing LP1's map needs a DLL table patch plus the world→map transform. Decompile requested; estimate 0.5–1 day plus in-game calibration.

## 1. D.2: Mission05 stages

| Stage | Borrowed area | Scenery | Environment | Table to test (no walk table yet) |
|---|---|---|---|---|
| s211 (outdoor snowfield) | aArea_1_08 | 55 meshes, 40.0 k triangles, 27 materials. **LP1's own sky dome** `s211sky` (uncompressed 2048×512 texture) replaces 1-08's two sky domes | m50_s210 fog 3000–30000, colour (0.93, 0.87, 0.90, 0.4); sun and hemisphere from the stage's own `s211obj` (s210envobj is empty); frame 0 | `lpc\redirect_env_vis_s211.txt` |
| s112 (ice caves) | aArea_1_08 | unchanged (byte-identical) | as job 05, **plus 14 LP1 point lights**, the effect hemisphere, and the sun-direction fix | `lpc\redirect_env_full.txt` (walk + visible + env, as before) |
| s113 (caves) | aArea_1_08 | 83 meshes, 61.0 k triangles, 22 materials, one alpha-test material | m50_s110 at **frame 120** (s113's start zone has FILETR SET 2/2): fog 6250–23000, grey-violet; 13 point lights | `lpc\redirect_env_vis_s113.txt` |

Per stage, the generated files are:
- `lpc\redirect_visible_<stage>.txt`, `redirect_visible_min_<stage>.txt` (scenery and Scr scheduler)
- `lpc\redirect_env_<stage>.txt`, `redirect_env_nosky_<stage>.txt` (Light, Filter, Efc)
- `lpc\redirect_env_vis_<stage>.txt` (visible + env, no walk table)

s112 keeps its job-05 names.

**Ready-made full tables** (walk + visible + env) are generated from Permafrost's `lpc\redirect_<stage>_walk_keep_notrig_hk_nav_visible.txt`:
- `lpc\redirect_env_full_s211.txt`
- `lpc\redirect_env_full_s113.txt` (also `…_full_nosky_s113.txt`)

For s112 the full table is `lpc\redirect_env_full.txt`, as before. Re-run `env_mod.py --stage <stage>` after Permafrost rebuilds a walk table.

How to rebuild one stage:
```
python work\lp1-port\stage_mod.py --stage s211
python work\lp1-port\env_mod.py --stage s211
```
Both take `--area`. They are idempotent and cached. The textures are now converted by `stage_mod` itself, giving the same files as `build_stage.py`.

### New formats and material types found (all handled)

| Found in | What | Handling |
|---|---|---|
| s211 sky (+ 17 more in other stages) | uncompressed LP1 texture, FourCC field 21 = D3DFMT_A8R8G8B8 | `lp1_tex.py`: LP2 format **39** (DXGI B8G8R8A8; LP2's own table has it). One-mip textures now get size shift 0, like LP2's `_NOMIP` sky textures |
| s211, s204, s205, s221, s104… | **LP1 sky models** placed by a `uModelSky` in the stage's scr scheduler; material bits 0x00000080, BM only | new material kind **unlit** = LP2 0x80000043 / 0x00140080, vertex format 0x207D6030 (P N uv C, colour 7f7f7fff), copied from a601_01. The Scr scheduler shows it on the first LP2 sky-dome object and drops the other domes |
| s113, s211 and 137 materials overall | alpha test (LP1 render flag 0x100) | new kind **lightmap_test** = LP2 0x80000103 / 0x00044440 (a601_03's `_NUKI` material) |
| s211 | alpha test **and** an `_AM` layer (0x9100c103) | mapped to the blended `_AM` kind. LP2's scenery never combines the two |
| s211 and ~2,400 materials | slot 8 = an `_OM` texture | dropped (LP2 has no user of slot 8). Probably an occlusion map; could be baked into the lightmap later |
| s211 and 4,220 materials | no `_CM` cube map | the **borrowed area's own cube** (a601 `field_CM-00`, copied as `lpc_area_CM.tex`). Its SH block is the scenery shader's ambient light. **First build used a black cube with zero SH, and s211 rendered pure black in game** (2026-10-31); fixed, re-test pending |
| s211 sky | uncompressed sky texture | written as BC1 (format 19, one mip), like LP2's own sky textures |
| s211 sky, second in-game pass: the terrain was fixed, the sky was still black | (1) LP1's sky shows the `uModelSky.mpBaseMap` of the stage's scr scheduler (`s211sky`, bright 2048×512), not its material's `_BM` (`S211_BM-16`, a dark one; mLerp 0 means base map only). (2) Our sky mesh had the terrain pass mask 0xFDF7; LP2's sky domes use **0xFCE3**. (3) The texture name had no `_BM`, so LP2's loader didn't treat it as a colour map | the sky material now uses `mpBaseMap`, copied as `s211sky_BM.tex`; unlit (sky) meshes use mask 0xFCE3. Which of the three made it black isn't known; all three are fixed. Re-test pending |
| s211 and others | LP1 vertex format 0 (besides 4) | same 32-byte layout; the UV-slot rule from job 05 applies |
| render flags | 0x00c00000, 0x01000000, 0x00010000… (3,742 materials) | not in LP2's combinations: the template's flags are used, and the dropped bits are listed in each stage's `manifest_mod.json` |
| s104, s124, s501… | **stages made of several models** (`rScrList` mType 1 lists up to 15) plus `uModel` objects in the scr schedulers (lava, lights, signs; LP1 animates some) | all placed: each extra model gets a copy of the Scr scheduler's `uScr` object. Animated ones are static for now |
| **Converter bug 1** (s102 and many others) | more than 65,536 lightmapped vertices in one model | vertex runs split per 65,536 (LP2 meshes carry their own run offset) |
| **Converter bug 2** (s204, s211, s411, s412, s602…) | **LP1 mesh +0x14 = vertex-buffer byte offset, +0x24 = base vertex.** Big stages use them to get past 65,536 vertices; s112 never did | used now. Before the fix, those meshes came out as stretched garbage. s211 was affected and is rebuilt; s112 and s113 are byte-identical. Winding now agrees with the normals on every mesh except one 36-triangle mesh in s124 (modelled inside-out) |

### Environment, generalized (`env_mod.py`)

- **Mission and pack:** mission from `structure\lp1\mission_tables.csv`; pack `m<mission>0_s<area>.arc`. These are LP1's own format strings (`0x009CA740`).
- **Lights:** taken from `s<area>envobj`. When that is empty (s210 and 9 stages overall), they come from the stage's own `toolPC\mission<m>0\s<stage>obj`.
- **Frame:** automatic. It is 60 × FILETR SET2 of the `rAreaHitLayout` filter zone that contains LP1's start position, so s112 = 60, s113 = 120, s211 = 0.
- **Direction conventions corrected:** LP1's `uInfiniteLight.mDir` points toward the light like LP2's (s211's sun has y > 0). Only `uShadow.mInfiniteLightDir` points along the light. Job 05 negated the sun as well; in s112 this hardly shows, because the sun's diffuse factor is 0.001.
- **Hemisphere direction** is copied now (s211's points down).
- **Weather:** auto = LP1's most specific `rSceneBoxLayout` zone at the start position. The report also lists the share of the walkable floor that has weather on: s112 56 %, s113 0 %, s211 43 %. LP2's emitters are global, so a per-zone result needs an `rSceneBox2` writer. All three Mission05 stages start in weather-off zones, so there is no blizzard. `--weather keep` turns it back on.
- **Point lights:** LP1 `uPointLight` (group, colour, position, start/end radius) becomes LP2 `uPointLight`. The objects are copied from aArea_4_10's Light scheduler (56 of them there).
- **Effect hemisphere:** LP1 `s<stage>scr08` (group 0x100) is copied into the hemisphere light of the Effect scheduler. LP2 uses that light for particles.
- **`stage_mod.Sdl` additions:** records can be copied from another scheduler (with a string-pool merge) and resource references can be added. The 18 LP2 schedulers still round-trip byte for byte.

### What Chris should see (once a walk table exists, or with F5 fly from 1-08)

- **s211:**
  - LP1's snowfield with LP1's own sky (no jungle sky), light pinkish distance fog, and a warm low sun from the side.
  - No per-polygon patches or stretched triangles, nothing pink.
  - The start is at (−48932, 18246, −51554), far from 1-08's spawn. Use the walk table, or fly a long way.
- **s113:** caves like s112, with greyer fog, some lights tinted blue or violet from the point lights, and no blowing snow.
- **s112 re-check:** small lights in the caves light characters near them, and particles are a bit darker grey.
  - If anything looks worse than yesterday: `env_mod.py --stage s112 --no-point-lights`.
- **Log:** `lp1: … ok` for the Scr/Light/Filter/Efc schedulers, the models and all textures; no FAILED.

### In-game results (main session, 2026-10-31)

- **s113:** looks right. LP1 ice cave, textures and lightmaps good, the partner AI follows, no crash. Screenshot (outside git): `work\scratch\shots\s113_c.png`.
- **s211, first build:** everything was pure black: terrain and sky; only the characters and the HUD were drawn. All redirects reported ok.
  - **Cause (most likely):** the black cube map (zero ambient), see the table above.
  - **Fix staged** in `lpc\redirect_env_full_s211.txt`.
  - **Isolation tables** if it is still black:
    - `lpc\redirect_env_test_s211_noenv.txt` (no env lines)
    - `lpc\redirect_env_test_s211_lp2sky.txt` (1-08's sky domes instead of LP1's sky)
    - `lpc\redirect_env_test_s211_noenv_lp2sky.txt` (both)
- **Full tables list every key once (first line wins).** The scene-scoping DLL (integrated 2026-10-31) takes the first line whose scope matches. `env_mod.merge_tables` writes the lines in priority order:
  1. our env lines (and the no-sky Scr line);
  2. the current `redirect_visible_<stage>.txt`;
  3. Permafrost's walk table, which embeds an older copy of the visible lines.
  Overridden lines are dropped and counted in the `# ---` headers. The s211 test variants are built the same way.
- **If you combine tables by hand,** put `redirect_env_<stage>.txt` / `redirect_env_nosky*.txt` **before** the visible and walk tables.

## 2. D.3: radar map (analysis only, parked)

Parked at this analysis, ready for when LP1 stages get their own areas.

- LP2's radar map table is at `0x017E3B00`–`0x017E4728`. Each entry is 0x18 bytes:

| Offset | Type | Field |
|---|---|---|
| +00 | char* | map name `rader_map_<ep>_<ch>` (NULL = no radar map) |
| +04 | f32 | angle in degrees (−140, 0, 10, 180…) |
| +08 | u32 | area id = episode << 8 \| chapter |
| +0C | f32 | scale x (2.0) |
| +10 | f32 | scale y (2.0; 0.48 in one 6_01 entry) |
| +14 | u32 | flag (0/1) |

- Several areas can share one map. Examples:
  - `0x017E3D20`: `rader_map_6_01`, −140°, area 0x10E (1-14)
  - `0x017E3D38`: `rader_map_6_01`, −140°, area 0x101, scale y 0.48
  - `0x017E3D50`: `rader_map_1_01`, 10°, area 0x102
- The name strings live at `0x0161F778`…`0x0161FB0C`.
- Code that reads the table:
  - `0x00881A37`, `0x00881A60`, `0x00881A76`. The function formats `flash\cockpit\radermap\%s` (string at `0x0137FC44`).
  - `0x00ED8676`, `0x00ED869C`, `0x00ED86D1`
  - `0x00E736EA`, `0x00E743CB`
  - The DLL patch and the world→map transform need these decompiled.
- **Area 0x108 (1-08), at `0x017E3D08`, has a NULL name, so 1-08 shows no radar map in LP2 itself.** 1-14 (0x10E) uses `rader_map_6_01` at −140°, scale 2.
- A map is a Scaleform movie: `flash\cockpit\radermap\rader_map_6_01`, as rFlash `.gnd`, rFlashDef `.grd` and an `arcs`. It imports the texture `flash\cockpit\mapdds\RADER_MAP_6_01_A601_1_ID_HQ` (TEX format 42).
- LP1's maps are one texture per stage: `etc\pda\map\map_110_BM` (in s112.arc, 97 KB) and `map_211_BM` (s211). They are listed in the stage's `rScrList` (mType 11, with no transform parameters).

**Plan (not done):**
1. A DLL patch gives the 0x108 entry a name (for example reuse `rader_map_6_01`) plus the angle and scale.
2. Redirect `RADER_MAP_6_01_A601_1_ID_HQ` to the converted LP1 map.
3. Find the world→map offset. That needs the LP2 code that reads the table (`0x00881A37`, `0x00ED8676`, `0x00E736EA`, `0x00E743CB`; decompile requested from the main session) and LP1's PDA code.
4. Calibrate once in game.

Estimate: 0.5–1 day plus one calibration session.

## 3. Survey of all 37 stages (`survey_mod.py`)

`python work\lp1-port\survey_mod.py [stage …] [--csv out.csv]` does a dry run: everything in memory, nothing written. It is resumable, with a cache per stage in `work\scratch\lp1port-B\survey\`, and checks `work\STOP` between stages. The full run takes about 2 minutes.

| | Result |
|---|---|
| Scenery models (rScrList mType 1 + sky + scr `uModel`) | **202, all convert, all pass the self-checks** (re-encode identical, derived data consistent) |
| Triangles | 5,905,288 |
| Winding vs normals | ≥ 0.90 on every model except one 36-triangle mesh in s124 (inside-out in LP1) |
| Material kinds | lightmap 3,774 · lightmap + alpha-mask layer 379 · alpha test 137 · unlit (sky) 13 |
| LP1 feature bits seen | 15 combinations (00084440 2,663 · 00040040 870 · 00484440 344 · 00084040 191 · …); all map to the four kinds |
| Textures | 9,838, all convert: BC1 colour 1,242 · BC1 masks 4,780 · BC3 colour 525 · BC3 normals 1,000 · BC3 lightmaps/cubes 2,273 · uncompressed 18 |
| Stages with an LP1 sky model | 5 (others: LP2's sky domes, or none) |
| Environment | readable for all 37: 11 env packs; lights from envobj (28 stages) or the stage's own obj scheduler (9) |
| Not scenery, skipped | skinned models inside stage archives (objects, actors, weapons, VS: 39), effect models |

Approximations that are still open (fidelity, not blockers):
- LP1 `_SM` (3,333 references) and slot-8 `_OM` (about 2,400) are dropped. Baking them into the lightmap would bring them back.
- Animated scenery (lava, propellers, neon in s4xx/s5xx) is static.
- LP1 sky rotation: `uModelSky.mAngle`, s211 0.192 (units not confirmed), is not applied.
- Render-flag bits outside LP2's templates (3,742 materials).

## 4. D.4: estimate for all 37 stages (pace rule)

| Work | Estimate | Notes |
|---|---|---|
| Visible + environment for the remaining 34 stages | **1–2 h machine time + 1–2 h fixes** | conversion and lightmap baking about 0.5–2 min per stage. The survey already shows no format left unhandled |
| Per-stage in-game check (Chris / main session) | ~15 min per stage, **≈ 9 h in total** | the slow part; can run alongside other work |
| `_SM` / `_OM` baked into lightmaps | 2–4 h | after LP1's shader use is confirmed (LP1 Ghidra) |
| Animated scenery (UV scroll, rotation) | 0.5–1 day | LP1 scr `uModel` tracks → LP2 `uScr` (needs an LP2 field check) |
| `rSceneBox2` writer (per-zone fog, weather and particle colour, as LP1's SceneBox zones) | 0.5–1 day | LP2 'SBL' v259 binary |
| Radar maps (D.3) | 0.5–1 day + calibration | |
| Own area per stage instead of borrowing 1-08; stage-to-stage flow | Permafrost / D.1 | |

**Scenery and environment for all 37 stages: about 2–3 days of format work, plus Chris's test sessions.** The previous estimate was 2–3 weeks.

## 5. Pace log (track D, Whiteout)

| Work | Estimate | Actual |
|---|---|---|
| s211 + s113 scenery, incl. new kinds (sky, alpha test, A8R8G8B8) | (part of "2–3 weeks for 36 stages") | ~10 min (copy 18:52 → converted 18:57; fixes until 19:05) |
| Environment generalized (mission lookup, stage-obj lights, start-zone frame, weather rule) | – | ~15 min |
| s112 leftovers: point lights + effect hemisphere | "if cheap" | ~10 min |
| All-37-stage dry-run survey, incl. 2 converter fixes found by it | – | ~25 min |
| Radar map analysis (no implementation) | "if quick" | ~10 min; implementation estimated at 0.5–1 day |

Total from go-ahead to all three Mission05 stages staged plus the all-stage survey: **about 1.5 h**.

| Work (all 37 stages, go-ahead about 20:05) | Estimate (§4) | Actual |
|---|---|---|
| Batch script, stage list, LP1 mission titles from the message file | – | ~25 min |
| Visible + environment for the remaining 34 stages | 1–2 h machine + 1–2 h fixes | ~15 min machine; 1 fix (DXT1 lightmaps), ~5 min |
| Per-stage in-game check | ~15 min per stage | pending (23 stages ready) |

## 6. All 37 stages: stage queue (Whiteout and Permafrost both update this)

How a stage gets done:
1. **Whiteout** runs `work\lp1-port\batch_mod.py`. Per stage, in campaign order, it runs `stage_mod.py` and `env_mod.py` on aArea_1_08. It writes `lpc\redirect_visible_<stage>.txt` and `lpc\redirect_env_<stage>.txt`; progress goes to `work\scratch\lp1port-B\batch_progress.json`.
2. **Permafrost** runs `build_stage.py --stage <stage>` for the walk side and writes `lpc\redirect_<stage>_walk_keep_notrig_hk_nav_visible.txt`. Permafrost marks the walk column below when done.
3. **Whiteout** re-runs `batch_mod.py`. For every stage whose walk table now exists, it builds `lpc\redirect_env_full_<stage>.txt` (first-wins merge) and rewrites `lpc\stages.txt`.

Main session: a stage is ready for an in-game check once its full table exists and it is listed in `stages.txt`.

Campaign order is LP1's flow table, `0x00B57D58`, via `structure\lp1\mission_tables.csv`. **All 37 stages are in the flow table, so there are no "extra" stages.** The earlier figure of 30 was wrong.

| # | Stage | Mission | Scenery (Whiteout) | Environment (Whiteout) | Batch time | Walk (Permafrost) | Full table |
|---|---|---|---|---|---|---|---|
| 1 | s223 | Mission 0, part 1 | 5 models, 207k tris; lightmap 123, lightmap_test 3 | fog -5000-9830, frame 0, lights stage obj, 33 point lights, weather off | 39 s | done | **yes** |
| 2 | s104 | Mission 1, part 1 | 16 models, 240k tris; lightmap 110, lightmap_am 29, lightmap_test 21, unlit 1; LP1 sky | fog 2500-17500, frame 0, lights envobj, 0 point lights, weather off | 30 s | done | **yes** |
| 3 | s111 | Mission 1, part 2 | 3 models, 74k tris; lightmap 22, lightmap_am 8, lightmap_test 8 | fog 8000-30000, frame 60, lights stage obj, 3 point lights, weather off | 10 s | done | **yes** |
| 4 | s102 | Mission 2, part 1 | 9 models, 202k tris; lightmap 188, lightmap_am 61, lightmap_test 18, unlit 1 | fog 2500-17500, frame 0, lights envobj, 0 point lights, weather off | 15 s | done | **yes** |
| 5 | s105 | Mission 2, part 2 | 6 models, 164k tris; lightmap 137, lightmap_am 48 | fog 2500-17500, frame 0, lights envobj, 0 point lights, weather off | 31 s | done | **yes** |
| 6 | s106 | Mission 2, part 3 | 5 models, 200k tris; lightmap 212, lightmap_am 18, lightmap_test 11 | fog 2000-10000, frame 120, lights envobj, 0 point lights, weather on | 42 s | done | **yes** |
| 7 | s121 | Mission 2, part 4 | 2 models, 236k tris; lightmap 73, lightmap_am 8 | fog 4000-17000, frame 0, lights envobj, 33 point lights, weather on | 25 s | done | **yes** |
| 8 | s124 | Mission 2, part 5 | 6 models, 137k tris; lightmap 172, lightmap_am 23, lightmap_test 4, unlit 1; LP1 sky | fog 2500-17500, frame 60, lights envobj, 0 point lights, weather off | 36 s | done | **yes** |
| 9 | s123 | Mission 2, part 6 | 1 models, 76k tris; lightmap 49, lightmap_am 17 | fog 2500-17500, frame 120, lights envobj, 0 point lights, weather off | 12 s | done | **yes** |
| 10 | s131 | Mission 3, part 1 | 10 models, 244k tris; lightmap 120, lightmap_am 30, lightmap_test 5 | fog 3000-15000, frame 0, lights stage obj, 1 point lights, weather off | 34 s | done | **yes** |
| 11 | s201 | Mission 4, part 1 | 1 models, 66k tris; lightmap 43, lightmap_am 6, lightmap_test 1, unlit 1 | fog 3000-50000, frame 0, lights envobj, 0 point lights, weather off | 13 s | done | **yes** |
| 12 | s202 | Mission 4, part 2 | 1 models, 56k tris; lightmap 53, lightmap_am 6, lightmap_test 2 | fog 1000-30000, frame 60, lights envobj, 10 point lights, weather off | 17 s | done | **yes** |
| 13 | s204 | Mission 4, part 3 | 4 models, 43k tris; lightmap 54, lightmap_am 3, lightmap_test 1, unlit 1 | fog 3000-30000, frame 120, lights envobj, 2 point lights, weather off | 10 s | done | **yes** |
| 14 | s205 | Mission 4, part 4 | 2 models, 68k tris; lightmap 19, lightmap_am 2, unlit 1; LP1 sky | fog 3000-30000, frame 240, lights envobj, 2 point lights, weather on | 12 s | done | **yes** |
| 15 | s211 | Mission 5, part 1 | 2 models, 40k tris; lightmap 20, lightmap_am 7, unlit 1; LP1 sky | fog 3000-30000, frame 0, lights stage obj, 0 point lights, weather off | 6 s | done | **yes** |
| 16 | s112 | Mission 5, part 2 | 1 models, 44k tris; lightmap 11, lightmap_am 2 | fog 4500-16000, frame 60, lights envobj, 14 point lights, weather off | 13 s | done | **yes** |
| 17 | s113 | Mission 5, part 3 | 1 models, 61k tris; lightmap 17, lightmap_am 4, lightmap_test 1 | fog 6250-23000, frame 120, lights envobj, 13 point lights, weather off | 3 s | done | **yes** |
| 18 | s221 | Mission 6 A, part 1 | 9 models, 190k tris; lightmap 141, lightmap_am 5, lightmap_test 4; LP1 sky | fog 1500-17000, frame 0, lights envobj, 1 point lights, weather off | 31 s | done | **yes** |
| 19 | s222 | Mission 6 B, part 1 | 6 models, 50k tris; lightmap 125, lightmap_am 3, lightmap_test 4 | fog 1500-10000, frame 120, lights envobj, 7 point lights, weather on | 10 s | done | **yes** |
| 20 | s224 | Mission 6 B, part 2 | 4 models, 192k tris; lightmap 170, lightmap_test 3 | fog -5000-9966, frame 180, lights envobj, 28 point lights, weather off | 20 s | done | **yes** |
| 21 | s132 | Mission 7 A, part 1 | 10 models, 234k tris; lightmap 112, lightmap_am 28, lightmap_test 5 | fog 5000-30000, frame 0, lights stage obj, 10 point lights, weather off | 24 s | done | **yes** |
| 22 | s151 | Mission 7 B, part 1 | 10 models, 234k tris; lightmap 112, lightmap_am 28, lightmap_test 5 | fog 5000-30000, frame 0, lights stage obj, 1 point lights, weather off | 15 s | done | **yes** |
| 23 | s141 | Mission 7 B, part 2 | 4 models, 234k tris; lightmap 77, lightmap_am 10 | fog 1000-30000, frame 0, lights stage obj, 35 point lights, weather off | 47 s | done | **yes** |
| 24 | s401 | Mission 8 A, part 1 | 7 models, 251k tris; lightmap 94, lightmap_am 7, lightmap_test 2, unlit 2 | fog 5000-60000, frame 0, lights envobj, 32 point lights, weather on | 50 s | done |  |
| 25 | s402 | Mission 8 A, part 2 | 5 models, 195k tris; lightmap 67, lightmap_am 1, lightmap_test 2 | fog 5000-60000, frame 60, lights envobj, 6 point lights, weather off | 24 s | done |  |
| 26 | s501 | Mission 8 B, part 1 | 14 models, 213k tris; lightmap 87, lightmap_test 5 | fog 5000-40000, frame 0, lights envobj, 48 point lights, weather off | 22 s | done |  |
| 27 | s502 | Mission 8 B, part 2 | 18 models, 215k tris; lightmap 98, lightmap_test 8 | fog 5000-40000, frame 0, lights envobj, 48 point lights, weather off | 18 s | done |  |
| 28 | s413 | Mission 9, part 1 | 5 models, 197k tris; lightmap 68, lightmap_am 1, lightmap_test 2 | fog 5000-60000, frame 120, lights envobj, 6 point lights, weather off | 38 s | done |  |
| 29 | s411 | Mission 9, part 2 | 3 models, 163k tris; lightmap 103, lightmap_am 10, lightmap_test 1 | fog 1500-7000, frame 0, lights envobj, 55 point lights, weather off | 48 s | done |  |
| 30 | s412 | Mission 9, part 3 | 6 models, 302k tris; lightmap 369, lightmap_am 4, lightmap_test 8 | fog 3000-30000, frame 60, lights envobj, 44 point lights, weather off | 29 s | done |  |
| 31 | s601 | Mission 10 A, part 1 | 1 models, 114k tris; lightmap 109, lightmap_am 5, lightmap_test 2 | fog 5000-20000, frame 0, lights envobj, 4 point lights, weather off | 35 s | done |  |
| 32 | s602 | Mission 10 A, part 2 | 1 models, 158k tris; lightmap 89, lightmap_am 2, lightmap_test 1 | fog 5000-20000, frame 60, lights envobj, 1 point lights, weather off | 22 s | done |  |
| 33 | s603 | Mission 10 A, part 3 | 3 models, 129k tris; lightmap 84, lightmap_am 2, lightmap_test 1 | fog 5000-20000, frame 120, lights envobj, 1 point lights, weather off | 24 s | done |  |
| 34 | s611 | Mission 10 B, part 1 | 2 models, 103k tris; lightmap 95, lightmap_test 3 | fog 1000-10000, frame 180, lights envobj, 46 point lights, weather off | 20 s | done |  |
| 35 | s612 | Mission 10 B, part 2 | 2 models, 214k tris; lightmap 211, lightmap_test 6, unlit 2 | fog 2000-20000, frame 240, lights envobj, 29 point lights, weather off | 21 s | done |  |
| 36 | s621 | Mission 11 A, part 1 | 5 models, 259k tris; lightmap 84, unlit 1 | fog 500-10000, frame 0, lights stage obj, 11 point lights, weather on | 39 s |  |  |
| 37 | s622 | Mission 11 B, part 1 | 12 models, 100k tris; lightmap 56, lightmap_am 1, unlit 1 | fog 10000-100000, frame 60, lights stage obj, 8 point lights, weather on | 46 s |  |  |

Status 2026-10-31: visible + environment done for **all 37** (batch about 15 min machine time). Full tables exist for **23** (all stages whose walk table Permafrost has built so far); `batch_mod.py` picks up new walk tables on every run and rewrites `stages.txt`. In game OK so far: s211, s112, s113.

Issues found by the batch:
- **LP1 lightmaps stored as DXT1** (s106, s124: LP2 format 19/25 instead of LP1's DXT5 HDR): the bake now also takes BC1 (rgb x the header's range).
- **Negative LP1 fog start** (s223, s224: -5000): copied as is; 1-08 also uses one (-1500).
- **Stages whose start zone has weather on** (s106, s121, s205, s222, s401, s621, s622): LP2's blizzard is kept.
- **Animated scenery placed static**: s401, s402, s413 (yogan = lava), s501, s502 (lava, neon, propeller, lights).

In-game spot-check (main session, 2026-10-31): s223, s104, s102, s106 and s124 all load, are lit, and have no garbage triangles. Two problems:
- **s102 washed out by pale haze. Fixed.**
  - Cause: 1-08's Filter layout 2 has *height fog* below y = −1000, full at −10000 with density 0.8. Most LP1 stages lie far lower (s102 at y ≈ −15,700), so they sat inside full height fog.
  - LP1 has no height fog, so `env_mod` now sets the height-fog density to 0 in all layouts.
  - All 37 stages regenerated (21:15).
- **s106 overexposed band on a wall. Open.**
  - s106 is an outdoor stage. Many of its baked lightmaps saturate: p90 = 255, with LP1 ranges up to 2.1.
  - 1-08's own lightmaps peak around 170; 1-01's do reach 255.
  - LP1's lightmaps are copied at LP1's brightness (gain 1.0), the value s112 was judged right with.
  - Whether outdoor stages need a lower gain or a soft knee is best decided against Thermal's LP1 reference frames.
  - A/B test: `python work\lp1-port\stage_mod.py --stage s106 --lm-gain 0.6`, then `env_mod.py --stage s106`. The table names don't change.

Second look at s102 (Chris's screenshots `work\scratch\shots\chris_sky.png`, `chris_look2.png`, `chris_look3.png`). Three problems; all fixes are general and all 37 stages were rebuilt (2026-10-31, late evening):
- **Zenith: dark blurred disc with a wedge, flat pale sky. Fixed (not yet seen in game).**
  - Cause: s102 has no uModelSky, so the converter kept LP2's domes. But LP1 *does* have a sky for s102: a 389k-wide dome inside the scenery model `s102_2` (`K_BM-05` plus a 16×16 lightmap). It went through LP2's lit scenery shader, which fogged it to a flat colour and shaded its pole into the dark disc.
  - LP1 keeps such domes in ordinary scenery models in 10 stages: s102, s132/s151, s141, s201, s202, s204, s401, s402/s413, s621, s622. Rule (`lp1_mod.lp1_sky_materials`): base map + lightmap only (bits `0x00040040`), render flags without `0x00C00000` (set on all fogged scenery), meshes at least 300k across.
  - These meshes now become unlit sky meshes (pass mask `0xFCE3`, base map only), like the uModelSky domes.
  - `stage_mod` now picks one of three sky modes per stage (in `manifest_mod.json` under `sky_mode`):
    - `lp1_sky_model`: the uModelSky takes the first LP2 dome's place, as before.
    - `lp1_sky_in_scenery`: LP2's domes are dropped.
    - `fog_dome`: no LP1 sky at all. LP2's domes stay, but both their textures are redirected to one plain texture in LP1's fog colour (`lpc\scr\...\<stage>\lpc_fogsky_BM`). a601_01's pole cap (UV −0.34…1.34, radial texture) is what drew the disc in stages without fog to hide it.
  - Unverified: whether LP2's sky pass is fogged, and the exact brightness of the unlit shader. The fog-dome texture is LP1's fog colour, sRGB-encoded.
  - Sky mode per stage after the rebuild:
    - `lp1_sky_model`: s104, s124, s205, s211, s221.
    - `lp1_sky_in_scenery`: s102, s105, s106, s132, s141, s151, s201, s202, s204, s401, s402, s413, s501, s502, s621, s622. s105 and s106 have their `sora` models among the static scenery; s501 and s502 have their lava backdrops.
    - `fog_dome`: s111, s112, s113, s121, s123, s131, s222, s223, s224, s411, s412, s601, s602, s603, s611, s612. Most of these are indoors or in caves.
- **Building windows solid white. Fixed (two causes, both LP1-faithful; not yet seen in game).**
  - The white is driven by the mask map. On s102's facades the glass texels have `_MM` ≈ 210, the walls ≈ 65. Lightmap (1.2–1.4× wall) and base map are about the same on both.
  - (a) LP1 materials without a `_CM` have no environment reflection, but we gave them the borrowed area's cube, so glass reflected 1-08's sky at full mask strength. `lpc_area_CM` now has black faces with its SH block (the scenery ambient) unchanged (`stage_mod.noreflect_cube_tex`). `--cube-reflect` restores the old cube.
  - (b) `env_mod` picked the wrong LP1 lights. LP1 light groups, surveyed in all stages: 0x2000 = objects/characters, 2 = scenery (specular-only suns; diffuse is in the lightmaps), 0x4000 = effects (white 1.5–2.0 hemisphere).
    - For s100's environment (s102, s104, s105…) the old code took the specular-only sun (colour 8–10, diffuse 0.02) and the effects hemisphere (1.5).
    - Now it takes the strongest diffuse 0x2000 sun and the 0x2000 / scenery hemisphere. s102 now gets sun 1.2–1.5 (diffuse 1.0) and hemisphere 0.77 / reverse 0.64–0.79.
    - Picks for every stage: `work\scratch\lp1port-B\j6\envpick.py`.
  - If the windows are still white, the next suspects are LP2's material constants (we copy a601_00's) and the LP2 sun reaching scenery. The diagnostics are in `j6\winlm.py` and `j6\meshlm.py`.
- **Dark chunks floating in the sky: not ours.**
  - LP2's domes are smooth hemispheres 349k across (a601_04 is a copy 1,000,000 units away), so they cannot draw small chunks.
  - No LP1 scenery mesh is small and high: the highest non-sky meshes are mountain snow caps that sit on their mountains.
  - That leaves objects. Since Permafrost's 2026-10-31 walk recipe, the full tables drop 1-08's ObjSets and add Thermal's LP1 objects (`lpc\s102\ObjSet_lp1`). The rebuilt `redirect_env_full_s102.txt` uses that recipe.
  - If the chunks are still there, they come from the LP1 object placement (Thermal/Permafrost), not the scenery.
- Also seen: one s102_8 material has its LM and SM slots swapped in LP1's own data (`S102-96_SM` in the lightmap slot). Since the s104 round below, `fix_slots` re-sorts it.

First look at s104 after those changes (Chris at x −7343, y −17761, z 2402; `chris_look2.png`, `chris_look3_full.png`, `chris_look4_full.png`). Diagnostics: `j6\nearmesh.py`, `j6\backface.py`, `j6\slotsurvey.py`, `j6\flagsurvey.py`, `j6\cullbit.py`, `j6\dryconv.py`.
- **(1) Culling / winding.**
  - Winding: every converted mesh in all 37 stages agrees with its vertex normals (manifest `winding` = 1.0). The only exception is s124 `s122_bilding` mesh 107: 36 triangles, fully reversed, left as is. So no mesh has reversed winding.
  - Culling: LP1's low render bits are only 0x043 (opaque), 0x083 (alpha-mask blend) and 0x103 (alpha test), in all stages, the same values as LP2's templates.
  - LP1's render-state bits 0x0003F000 were dropped by the converter until now. LP2's scenery uses the same field in the same combinations (0x4000…0x3C000). They are now copied (`RENDER_STATE_BITS`).
  - At Chris's spot, the snow sheets of s104 `uwamono8` (meshes 18, 27, 30; Fyuki01 snow, flags 0x90c28043 / 0x90c28083) are one-sided. *All* their wall triangles face away from his position, so from there they are culled and you see through them. These are the only LP1 materials with bit 0x20000 near him.
  - What 0x20000 means is not proven: a geometry test (`cullbit.py`) doesn't separate it from the other meshes. So `lp1_mod` now adds explicit back faces for LP1 materials with bit 0x20000 (`TWO_SIDED_BIT`). This does not depend on how LP2 reads the bit. In the 23 rebuilt stages this hit 1–28 materials per stage, in 15 of them.
  - LOD: LP1 meshes carry a LOD mask at mesh +5 (0x01 near, 0xFE far, 0xFF both). LP2 uses 0x01 / 0x0E / 0xFF. We still draw both (0xFF), as shipped. Mapping them (`USE_LP1_LOD`) is ready but off, because LP2's switch distances (1000/3000, a601's) are not LP1's.
- **(2) Material kind at the spot.** Everything is opaque lightmap. The only alpha-test meshes there are flat floor decals at y −17776 (`s104-05_BM`, alpha 255 everywhere, so effectively opaque). The icicles (`turara`, `s104-04_BM` with cut-outs) are 7k+ away. Alpha blending is used only by the Fyuki01 `_AM` snow overlays.
- **(3) Lightmaps.** All canyon pieces have lightmaps. The values at the spot are dark in LP1's own data: 40–65 of 255, the canyon walls `s104-17` around 50–80.
- **The solid black surface** (right half of `chris_look3_full.png`): s104 `uwamono8` meshes 5 and 39 form an 8247 × 4100 plate through Chris's position. Their LP1 material has scrambled slots: shadow mask `s104-25_SM` (average 41/255) in the lightmap slot, the lightmap in the shadow slot, and the base map in the mask slot.
  - LP2 reads slots by position, so the plate was lit by the shadow mask.
  - Survey of all stages (`slotsurvey.py`):
    - LM/SM swapped: s102_8, s104 uwamono8.
    - NM/MM swapped: s621, 13 materials.
    - Mask map in the normal slot: s105, s106.
    - NOICON placeholders: s131.
  - `lp1_mod.fix_slots` now re-sorts slots 1–4 by name tag (`_NM _MM _LM _SM`, also `-NM-` and `…MM`). A texture whose tag doesn't fit any slot leaves its slot empty, and the neutral texture is used. The base map slot is never changed.
- **Dark objects** (snow mounds uOm86xx, `chris_look4_full.png`).
  - Cause: not the cube. `lpc_area_CM` is only referenced by our converted scenery; LP2's objects never load it.
  - It is the light pick. LP1 lights objects with *every* 0x2000 sun. s104 has a 10.0 × 0.05 one and a 0.33–0.68 one. The fix above took the second alone, plus the 0.33 object hemisphere, where the old pick had a white 1.5 hemisphere.
  - Now: LP2's object sun = the **sum** of the diffuse parts of LP1's 0x2000 suns, direction from the strongest. `--light-scale` (sun + hemisphere) defaults to **1.5**. That puts s104's objects at about their old brightness and keeps every stage under LP2's own 1-08 object sun (3.2–4.5).
- **Dark canyon.** The lightmaps are dark in LP1's data, and the cube change removed the environment reflection that brightened the ice before.
  - LP1 itself had no reflection on materials without a `_CM`.
  - To compare, every stage now also gets `redirect_env_full_cubereflect_<stage>.txt`: the full table plus one line that maps the scenery cube back to the borrowed area's faces (`lpc_area_CM_reflect`).
- **Rebuilds.**
  - s104 and the other stage1 stages (s102, s105, s106, s111, s112, s113, s121, s123, s124, s131, s132, s141, s151) are **not** rebuilt yet: Chris is in s104, and their files share `lpc\scr\stage1`.
  - The 23 stages in stage2/4/5/6 were rebuilt with all of the above.
  - Command for the rest: `python work\lp1-port\batch_mod.py --redo --stages s102,s104,s105,s106,s111,s112,s113,s121,s123,s124,s131,s132,s141,s151`.

### Stage list for the dev overlay (`lpc\stages.txt`)

Format: `label <TAB> table <TAB> description`, one line per stage.
- The first line is `LP2 - Prologue (no LP1 content)` with an empty table.
- Only stages whose full table exists are listed. `batch_mod.py` rewrites the file every run (`--list-only` to rewrite only the list).
- Label example: `LP1 - Mission 5: End of the Road - part 1 - Snowfield (s211)`.

**Mission titles are LP1's own text.** They come from the "Mission Objectives" PDA screen in `nativePC\message\mes_usa\msg_eng_00.msg`, copied to `source-files\LP1\message\mes_usa\`.

How to read the file (format MSG1):
- The header is 0x40 bytes.
- A glyph table follows: header +0x1C = count; each entry is 12 bytes (u16 char, u16 glyph, u16 width, …).
- Then the text: 6-byte records (u16 char, u16 glyph, u16 width). Record char 3 ends a string.
- The block after "Mission Objectives / Destination / Data Posts / Other", at offset 0x60E2, holds objective text, title and hint per mission.

The 12 titles, in file order:

| Order in file | Title | Assigned to |
|---|---|---|
| 1 | Akrid Hive | Mission 1 |
| 2 | Pirate Fortress | Mission 2 |
| 3 | On the Snow Plains | Mission 3 |
| 4 | Mountain Peak | Mission 4 |
| 5 | End of the Road | Mission 5 |
| 6 | Inside the Dome | Mission 6 |
| 7 | Behind the Fortress | Mission 7 |
| 8 | Volcano Dome Approach | Mission 8 |
| 9 | Canyon Depths | Mission 9 |
| 10 | Elevator Prep Facility | Mission 10 |
| 11 | Orbital Elevator | Mission 11 |
| 12 | NEVEC Research Facility | Mission 0 (not confirmed) |

**How the titles were assigned to missions:**
- The game's own results screen says "Mission 01"…"Mission 11", so LP1 numbers 11 missions. The flow table's Mission00 has no number in the game.
- Titles 1–11 map to flow-table Missions 01–11 by content:
  - "Pirate Fortress" ↔ s124's `s122_toride` (toride = fort) in Mission 2
  - "End of the Road" (second mountain route, then a tunnel) ↔ the s211 mountain snowfield, then the s112 and s113 caves in Mission 5
  - lava ↔ Missions 8 and 9
  - orbital elevator ↔ Missions 10 and 11
- The 12th title comes last in the file. It is assigned to Mission 0 (s223, a metal facility), marked "(?)" in the label because this is **not confirmed**. Confirming it needs the message IDs plus the LP1 code that picks the objective per mission.

**Place names are given only where the stage's own data says what it is**; otherwise there is none in the label. The sources are model and texture names (romaji: souko = warehouse, toride = fort, yogan = lava, gareki = rubble…) and Chris's in-game view for s211, s112 and s113.

**LP2's prologue name:** not searched. LP2's menu text sits in its Flash/GFx data, not in a message file like LP1's. The label stays "LP2 - Prologue".

### `_OM` bake and the other look fixes (2026-11-01, from Lumen's `notes\lp1-look.md`)

The earlier note here ("`_SM`/`_OM` bake not done") had the roles wrong. Lumen decoded LP1's scenery shader: `_OM` (slot 8) is ambient occlusion that multiplies the lightmap, and `_SM` only masks the cube reflection. All five of Lumen's fixes are now in the converters. Each is a general rule with its own switch:

| # | Fix | Where | Default | Switch |
|---|---|---|---|---|
| 1 | Multiply the paired `_OM` into the baked lightmap, before the clamp: `LM × lerp(1, OM.r, w)`, w = material +0x6C. When several materials share a lightmap, the most common (OM, w) wins. Nearest sample per mip. | `stage_mod.bake_all` / `bake_lightmap` / `lightmap_om_pairs` | on | `--no-om` |
| 2 | Lightmap headroom: bake at half scale, double the material's lightmap scale | `stage_mod` + `lp1_mod.convert(lm_scale_mult)` | **off** | `--lm-headroom` |
| 3 | LP1's per-material lightmap scale (+0x50..+0x58) instead of a601's 1.2. Unlit (sky) materials keep the template. | `lp1_mod.convert(lp1_consts)` | on | `--no-lp1-consts` |
| 4 | LP1's `uLevelCorrectFilter` (levels + per-channel gamma, at the stage's env frame) written into LP2's tone curves R/G/B, 8 points. 1-08's `mAdjustCurve` set to identity; the two correctors (contrast, saturation) `mEnable` = 0. Only the corrector `mEnable`s are touched, not other filters. Packs without a LevelCorrectFilter keep LP2's grade (logged). | `env_mod.patch_filter` | on | `--no-lp1-grade` |
| 5a | Bloom colour = LP1's `mBloomColor` × `BloomScale`, capped at 1.2, instead of 1-08's (0.73, 0.86, 0.98). The threshold stays LP2's. | `env_mod.patch_filter` | on | `--no-white-bloom` |
| 5b | 1-08's story effect `000_00` (`effect\efl_RT_DEMO\rt_a901\...`) removed from every LP1 stage's Efc scheduler | `env_mod.patch_effect` | on | `--keep-rt-demo` |

Why #2 is off: it only works if LP2's +0x50 really multiplies the lightmap, which nobody has shown yet (Lumen's `alb` A/B), and #1 alone brings most clipped texels under 1.0.

Other changes in this round:
- Bakes are now cached in `work\scratch\lp1port-B\bake_cache.json`, keyed by OM, blend, scale and source mtime, so a changed setting re-bakes.
- `lp1_env` now also reports LP1's levels and bloom values in `env_report.json`.

Test build (scratch only, `work\scratch\lp1port-B\testout\nativePC\lpc`, s104):
- 57 lightmaps baked. The `_OM` paths resolve: tenzyou_OM, the `s104-0x_LOD0_OM` maps, and others.
- Mean baked lightmap is ×0.77 overall. The warehouse lightmaps go from 74/47 to 24/21.
- uwamono8 lightmap scales are now 0.68 / 1.0 / 1.5 (LP1's) instead of 1.2.
- Grade (s100 environment): R curve 0, 0.03, 0.12, 0.26, 0.47, 0.74, 1, 1. Bloom (1.2, 1.2, 1.2). `rt_a901` removed.
- Live game files are not rebuilt yet. That waits for main's pick from Lumen's in-game A/B.

Still to re-tune after the A/B: `--light-scale` 1.5 (it was tuned against the over-bright scenery) and s106's `--lm-gain`.

**Chris's decision after Lumen's A/B (2026-11-01): "just remove filters", lighting unchanged.** Defaults now:
- `env_mod --filters off|lp2|lp1grade`, default **off**. Every filter in 1-08's Filter scheduler is made neutral:
  - colour correctors: `mEnable` 0;
  - tone curves R/G/B and the tone-map adjust curve: identity;
  - bloom threshold: 1000;
  - depth of field: blur limits 0.
  - The tone-mapping operator itself (`uToneMapControl`) stays, because LP2 renders in HDR and needs it for exposure. No LP1 levels are written.
  - Background: the filter classes have no enable flag of their own (`uFilter` has only `mPass` and `mPriority`), so "off" means neutral values.
  - `lp2` keeps 1-08's filters as they are; `lp1grade` is the earlier LP1-levels version.
- `_OM` bake: **off** (`--om` to enable). In the A/B the `om` variants turned s104's cliff nearly black, which LP1 never does.
- LP1 material constants: **off** (`--lp1-consts`). They were only tested together with `_OM`.
- Lightmap headroom stays off. The `rt_a901` removal stays on.
- Check before the rebuild:
  - A scratch build of s104 against the live files: 366 of 369 files byte-identical (models, textures, baked lightmaps, cube, Scr scheduler, Light scheduler, sky modes, redirect tables). Only `Filter_aArea_1_08.sdl`, `Efc_aArea_1_08.sdl` (rt_a901) and the text `env_report.json` differ. So the lighting is exactly the live build's.
  - Tool: `j6\difflive.py`.
- Middle grey (2026-11-01, Chris: "the grey doesn't look right"; Lumen's fix #1 in `lp1-look.md`):
  - New switch `env_mod --midgray`. It defaults to 0.45 when `--filters off` is used; `0` keeps 1-08's 0.35 / 0.38 / 0.385. It sets all keys of `uToneMapControl.mMidGray`.
  - Don't go above 0.5: Lumen's 0.5–0.6 variant clipped 20 % of the image.
  - Applied to **s104 only** so far, for Chris's check. Diffed against the previous s104 Filter scheduler: only `mMidGray` changed. The other 36 stages wait for his OK.
- **s104's missing "pit / void" (Chris, 2026-11-01). Cause: LP1's sea plane is not converted.**
  - LP1 has no pit geometry. North of the cliff edge (z > 14.6k) s104 has no scenery at all except the distant-view model `enkei`, the field of ice blocks Chris sees, which LP1 shows too.
  - What fills the void in LP1 is the `OceanWater` object of the mission pack's env scheduler (`m10_s100.arc` `s100env`). It is a 400k × 400k water plane at y −21000, about 35 m below the edge, drawn by an NVIDIA-style ocean shader:
    - deep colour (0.16, 0.36, 0.23), shallow (0.03, 0.02, 0.035);
    - reflection colour (0.67, 0.69, 0.73) × 0.3, HDR multiplier 5, Fresnel power 10.
    - From the edge it reads as a dark green-black sea fading into the fog.
  - Our build has no water. The view down hits the bottom cap of the sky dome (`sora`, down to y −43k, grey cloud texture) behind s104's fog (alpha 0.7), so it reads as flat grey.
  - The same object exists in:
    - `m20_s100` (s102, s105, s106): black water, white reflection × 0.4, y −18000;
    - `m30_s130` (s131): y −21000;
    - `m70_s140` (s141): y −17700, 80 million units wide.
    - No other pack has one.
  - Not the cause: AreaHit zones (no zone covers the edge, so no per-zone filter set) and the Camera fog keys.
  - **Fix: `stage_mod` adds the plane as a generated scenery model** (`lpc\scr\...\<stage>\lpc_ocean`, `env_mod.lp1_ocean` + `lp1_mod.make_plane_model`). Switch: `--no-ocean`.
    - It uses the lightmap template, so it is fogged like the rest of the scenery: an 8 × 8 grid facing up, one flat colour (`lpc_ocean_BM`), a white lightmap, lightmap scale 1.0.
    - The colour approximates LP1's shader seen about 30° down: lerp(deep, shallow, 0.5) × water amount + reflection colour × amount × HDR × 0.1 × 0.5. That gives s104 (0.15, 0.24, 0.19), s102/s105/s106 0.06 grey, s131 0.11, s141 0.10.
    - The plane is clipped to ±500k, for s141.
    - No waves, reflection or depth transparency yet. LP2 has its own `uWater` class, but wiring it means cloning a uWater object from another LP2 area's scheduler.
  - Test build of s104 (scratch): the only differences from live are the new `lpc_ocean.mod` and its two textures, plus the Scr scheduler and `redirect_visible_s104.txt`, which now list the extra model.
  - **Live rebuild of all 37** (Chris's go, 2026-11-01, 10:15:42–10:20:38, no failures): filters off, middle grey 0.45, ocean plane in s102/s104/s105/s106/s131/s141, lighting otherwise unchanged. Log: `j6\batch_ocean.log`.
  - During that window another process (not our batch: different timing, campaign order 10:17:18–10:20:36) rewrote all `ObjSet_lp1.osf` files. Reported to main; presumably Thermal's re-staging.
- **s104 warehouse with the glass roof (Chris, 2026-11-01; shots `…-102713`, `…-102723`). Both problems are ours.**
  - **See-through roof glass.** The panes (`tenzyou` mat 1, `souko_naka` mat 11, `tenzyou_koware` mat 1) use `Ukouzyou-16_BM`: white frost whose alpha is a soft coverage mask (p10 0, p50 38, p90 151).
    - Their LP1 flags are 0x90000103 / 0x90004103. LP1's 0x100 is *not* an alpha test: `XfMaterialStandard` has no discard and there is no alpha-reference constant in `shader10.arc`, so LP1 blends these.
    - We mapped 0x100 to LP2's alpha-test template, which drops everything under its threshold, so only a few specks of frost remained.
    - They also have no lightmap; LP1 binds its NullWhite texture there.
  - **Hanging brown beams.** s104's ScrList places both `tenzyou` (the intact roof frame, ScrList index 0) and `tenzyou_koware` (the broken roof: bent beams and glass shards in mid-air, index 1), with identical bounding boxes.
    - LP1 swaps them on a mission event we don't run. The s104 scr schedulers are empty, so the toggle lives in the mission flow.
    - We drew both, so the debris hung under the intact roof.
  - **Fixes** (general rules, each with a switch):
    1. LP1 flag-0x100 materials whose base-map alpha is soft (more than 30 % of texels between 16 and 239) become a new kind, `alpha_blend`.
       - They use LP2's blended layer material (the `lightmap_am` template, vertex format 0x1255302B), with a generated `<BM>_lpcalpha_AM` (base-map alpha as grey, BC1 format 25) as the layer mask, sampled with the base UV.
       - Binary-alpha materials (railings, trusses, grates: 96) stay alpha tested.
       - Switch: `--no-alpha-blend`.
    2. Lit materials without a lightmap get `lpc_white_LM` (LP1's NullWhite). In all 37 stages that is only s104's roof glass.
    3. A model named `<other model>_koware` in the same stage is an alternate (broken) state and is left out, because the start state is intact (`man["alternate_states_left_out"]`). Switch: `--keep-alt-states`.
       - Survey: `_koware` exists only in s104.
       - The only other same-bounding-box pair is s501 / s501_F: one identical 12-triangle mesh each, harmless, left as is.
  - **Survey of soft-alpha flag-0x100 materials** (`j6\alphasurvey.py`): 36 materials in 15 stages get the blended path. Besides s104's glass:
    - s102 / s105: Fyuki05 snow drifts;
    - s106: s106_BM-024 / -027;
    - s111: s111_s;
    - s113, s201/s202 (s202_BM-33), s221, s401;
    - s412: boss;
    - s501/s502: lava alpha `yogan_alpha`, neon signs, circle top;
    - s601.
  - Untested in game: whether LP2's layer shader blends a stand-alone layer (no base surface under it) as expected. If the glass now looks wrong, `--no-alpha-blend` restores the old path.
  - Test build of s104 (scratch) against live:
    - changed: `tenzyou.mod` and `souko_naka.mod` (the glass material), the Scr scheduler and the `redirect_visible` tables (no `tenzyou_koware`), and the manifest;
    - new: the AM texture;
    - unchanged: everything else.
    - Not rebuilt live yet.
- Transparent car on s104 (Chris, 2026-11-01): not ours.
  - The scenery near (-5558, -17573, 8660) is only s104's terrain model zimen2, all opaque lightmap materials.
  - The cars are uOm8607 objects from Thermal's `ObjSet_lp1`, using LP2's own skinned `autoArc\uOm8607.arc` (13 joints, 12 link-collision parts). They were routed to Thermal via main.

## Stage queue (shared: Permafrost = walk side, Whiteout = visible + environment)

Both of us update this table (Permafrost regenerates it from the files with `work\scratch\lp1port-A\make_queue.py`; Whiteout may edit it by hand, the status columns come from the files). All stages borrow **aArea_1_08**. Walk = `redirect_<stage>_walk_keep_notrig_hk_nav.txt` (s112: `redirect_walk_...`); visible = `redirect_visible_<stage>.txt`; full = `redirect_env_full_<stage>.txt`. The three status columns are read from the files, so they stay true whoever runs the script; a note written by hand in the last column is kept unless the walk side has its own remark for that stage.


**Walk side changed 2026-10-31 (Permafrost):** the walk recipe `redirect_<stage>_walk_keep_notrig_hk_nav(_visible).txt` now drops 1-08's own enemies/objects/pickups (ObjSets 12/25, VS collision); the old recipe is `..._lp2obj`. **Whiteout: please re-run `env_mod.py` for every stage** so the full tables pick it up. Thermal's LP1 objects are wired in automatically from `lpc\<stage>\objset_manifest.json` (format in job05-A section 16) when `build_stage.py` runs.

| # | Mission | Stage | Walk (Permafrost) | Visible (Whiteout) | Full table (Whiteout) | Notes |
|---|---|---|---|---|---|---|
| 1 | Mission00 | s223 | done | done | done | nav piece at spawn only 20 polys (partner may not follow); Havok box ±755 m |
| 2 | Mission01 | s104 | done | done | done | LP1 specials with no LP2 match → plain: 80000100×10021, 80000200×8458 |
| 3 | Mission01 | s111 | done | done | done |  |
| 4 | Mission02 | s102 | done | done | done | Havok box ±699 m; LP1 specials with no LP2 match → plain: 80000100×7945, 80000200×7917 |
| 5 | Mission02 | s105 | done | done | done | LP1 start 14 m above the ground, spawn snapped down; LP1 specials with no LP2 match → plain: 80000100×10404, 80000200×10373 |
| 6 | Mission02 | s106 | done | done | done | Havok box ±731 m; LP1 specials with no LP2 match → plain: 80000100×5672, 80000200×1793 |
| 7 | Mission02 | s121 | done | done | done | Havok box ±889 m |
| 8 | Mission02 | s124 | done | done | done | Havok box ±1183 m; LP1 specials with no LP2 match → plain: 80000100×5835, 80000200×5246 |
| 9 | Mission02 | s123 | done | done | done | Havok box ±1183 m; LP1 specials with no LP2 match → plain: 80000100×7720, 80000200×7703, 80008000×71 |
| 10 | Mission03 | s131 | done | done | done | Havok box ±2188 m; 4 collision files; LP1 specials with no LP2 match → plain: 80000100×25657, 80000200×10501 |
| 11 | Mission04 | s201 | done | done | done | Havok box ±2457 m; LP1 specials with no LP2 match → plain: 80000100×8333, 80000200×8333 |
| 12 | Mission04 | s202 | done | done | done | Havok box ±2457 m; LP1 specials with no LP2 match → plain: 80000100×853, 80000200×853 |
| 13 | Mission04 | s204 | done | done | done | LP1 specials with no LP2 match → plain: 80000100×1697, 80000200×1697 |
| 14 | Mission04 | s205 | done | done | done | Havok box ±686 m; LP1 specials with no LP2 match → plain: 80000100×3833, 80000200×3833 |
| 15 | Mission05 | s211 | done | done | done | walk tested in game; Havok box ±702 m; LP1 specials with no LP2 match → plain: 80000100×1195, 80000200×771 |
| 16 | Mission05 | s112 | done | done | done | tested in game |
| 17 | Mission05 | s113 | done | done | done | walk tested in game |
| 18 | Mission06 | s221 | done | done | done | Havok box ±1410 m; LP1 specials with no LP2 match → plain: 80000100×5479, 80000200×5512 |
| 19 | Mission06 | s222 | done | done | done | nav piece at spawn only 42 polys (partner may not follow); Havok box ±612 m |
| 20 | Mission06 | s224 | done | done | done | Havok box ±604 m; 3 collision files |
| 21 | Mission07 | s132 | done | done | done | Havok box ±2006 m; LP1 specials with no LP2 match → plain: 80000100×11817, 80000200×10744 |
| 22 | Mission07 | s151 | done | done | done | Havok box ±2011 m; LP1 specials with no LP2 match → plain: 80000100×23862, 80000200×8474 |
| 23 | Mission07 | s141 | done | done | done | nav piece at spawn only 10 polys (partner may not follow); Havok box ±1939 m; LP1 specials with no LP2 match → plain: 80000100×19099, 80000200×4013 |
| 24 | Mission08 | s401 | done | done |  |  |
| 25 | Mission08 | s402 | done | done |  | Havok box ±939 m |
| 26 | Mission08 | s501 | done | done |  | Havok box ±1278 m |
| 27 | Mission08 | s502 | done | done |  | nav piece at spawn only 16 polys (partner may not follow); Havok box ±2270 m |
| 28 | Mission09 | s413 | done | done |  | Havok box ±939 m |
| 29 | Mission09 | s411 | done | done |  | nav piece at spawn only 60 polys (partner may not follow) |
| 30 | Mission09 | s412 | done | done |  | nav piece at spawn only 84 polys (partner may not follow) |
| 31 | Mission10 | s601 | done | done |  |  |
| 32 | Mission10 | s602 | done | done |  |  |
| 33 | Mission10 | s603 | done | done |  | nav piece at spawn only 21 polys (partner may not follow) |
| 34 | Mission10 | s611 | done | done |  | Havok box ±615 m |
| 35 | Mission10 | s612 | done | done |  | Havok box ±616 m |
| 36 | Mission11 | s621 | done | done |  | LP1 start 46 m above the ground, spawn snapped down; no nav mesh under the spawn |
| 37 | Mission11 | s622 | done | done |  | LP1 start 105 m above the ground, spawn snapped down; nav piece at spawn only 95 polys (partner may not follow); Havok box ±1531 m |

