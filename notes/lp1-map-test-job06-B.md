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
