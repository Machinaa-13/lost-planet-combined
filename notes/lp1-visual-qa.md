# LP1 stages: visual and content QA (Thermal, 2026-10-31)

What our converted LP1 stages are missing compared with real LP1, with reference frames from LP1 itself and a capture list for the main session. No game start, no git, no edits to `work\dll\`, `LPC.ini`, `work\xlive\` or Whiteout's / Permafrost's converters.

## Short answer

- **We carry the world, not the content.** All 37 stages have LP1 scenery, collision, start, nav mesh, Havok floor, fog/sun/hemisphere and point lights. Nothing that LP1 *places* in a stage is converted yet: no enemies, objects, pickups, triggers, mission flow, effects, sound, radar map, spot lights or animated scenery.
- **Big finding: almost all of LP1's unit classes exist by name in LP2's exe.** The class names match for Hm 8/8, Ak 24/25, Vs 19/20, Wp 14/14, and Om 33/83 classes. By record count that is 3,672 of 3,930 placements (93 %). That makes LP1 enemy and object placement mostly **data conversion** (LP1 OSF → LP2 OSF) plus a per-class check that the same name is the same creature, VS or weapon in LP2.
- **Top gaps by player impact:**
  1. enemies and pickups
  2. mission flow (triggers, checkpoints, stage changes)
  3. interactive objects (data posts, doors, lifts)
  4. scenery effects (steam, snow, hive insects, lava glow)
  5. sound and music
  6. spot lights and per-zone fog
  7. animated scenery
  8. the radar map

  Sizes are in §4.
- **Reference frames:** 206 frames from LP1's four movies. **127 are placed with confidence**: the whole `titlemenu1` = s111 Akrid Hive, the whole `titlemenu2` = s131 snow plains, and 3 demo frames = s104. Another 61 are probable: `titlemenu3` = s601/s602 area, plus 4 demo frames. 18 are cutscene or black frames and can't be placed. The capture list (§5) has 8 positions with world coordinates and look-at points.

## 1. Method

1. **Frames.** LP1's movies were read in place (Steam folder untouched): `demoloop.wmv` (53 s, a trailer-like montage, mostly cutscene shots) and `titlemenu1–3.wmv` (133 / 180 / 143 s, slow in-engine flythroughs of three stages).
   - `mfgrab.exe` seeks to keyframes only (about every 5 s), so I wrote `work\scratch\thermal\tools\mfseq.cpp`. It decodes in one pass and saves exactly every 2.5 s, at half size.
   - 206 frames are in `work\scratch\thermal\ref\{demo,tm1,tm2,tm3}\`, with contact sheets in `ref\sheets\`. Scratch is git-ignored.
2. **Inventory** (`work\lp1-port\qa_inventory.py`, new, read-only, resumable, checks `work\STOP`).
   - Reads every stage archive and every mission pack.
   - Compares them with what our generated manifests carry (`lpc\<stage>\manifest_mod.json`, `env\env_report.json`, the redirect tables).
   - Output: `work\scratch\thermal\missing_by_stage.csv` (1,353 rows: stage, category, item, LP1 count, carried count, status, work kind, classes) and `inventory.json` (raw records with positions).
3. **Placing frames** (`work\lp1-port\qa_render.py`, `qa_render_model.py`, new). These are small software renderers:
   - top-down floor maps of each stage's collision, with enemies, data posts and the start marked;
   - perspective views of the LP1 scenery models, coloured by each material's base-map average × the lightmap under the face.

   I matched the frames against those renders (rocks, walls, wrecks, domes, hive core). The renders are in `work\scratch\thermal\render\`.

### LP1 formats decoded on the way (new)

| What | Layout |
|---|---|
| **LP1 rObjSet (OSF)** | `OSF\0`, version `0x20060626`; header 0x30 (u16 counts Hm/Vs/Ak/Om/Wp, u16 poolWords, u16 unitCount). Records **Hm 0xA0, Vs 0xB0, Ak/Om/Wp 0x90** (sizes solved from all 21 packs, no remainder). Then the group table and unit list, as in LP2. Record fields in LP2's order: +0 kind, +4 group, +8 controlStatus, +0C ctrl enable/kind, +10 think, +14 boss, +18 unit enable, +19..1B class bytes (same explicit-ID scheme as LP2: `uAk0D` = `0x030D0000`), +1C variant, +20 pos, +30 rot (degrees). LP1's record is LP2's first 0x40 bytes plus a kind-specific tail. |
| **Where placement lives** | Per mission *area* pack, not per stage. `m<m>0_s<area>.arc` holds `tool\mission<m>0\s<area>` rObjSet + rAreaSetLayout, and its records cover every stage of that area (s112 and s113 share `m50_s110`). Records are assigned to stages by collision footprint; 84 records in shared packs sit outside every footprint (48 of them in `m80_s500`) and go to the nearest stage. The boss packs `m90_s412boss` and `ma0_s603boss` repeat their area's ObjSet byte for byte. |
| **LP1 rScrList mTypes** | 1 scenery model, 2 collision, 3 effect core set, 4 scenery effect set (mPara1 0/10000, mPara2 30), 5/6 start, 9 sound (package / sequence / BGM / reverb), 10 an RGBA colour (s104, s111; role unknown), 11 PDA map texture |
| **AreaHit / AreaSet SUCCESS bits** | Order follows the fields (0x80 obj set and 0x100 filter are confirmed by their fields): 1 message, 2 area jump, 4 stage change, 8 event, 0x10 puppet demo, 0x20 item, 0x40 flag, 0x80 obj set, 0x100 filter, 0x200 continue (checkpoint, with CONTINUE POS) |
| **Mission flow** | Per-area C++ classes `cStage100`…`cStage620` (`cStageBase`, 14 classes) plus `cEventExec*` (ChangeStage, ChangeFilter, Message, ObjSet, PuppetDemo). LP1 has no mission state-machine file like LP2's rAIFSM. |
| **Om families** | Meaning taken from the same-numbered LP2 classes' reflected fields: `uOm7100` = data post (mNowOccupiesLevel, mRendaCnt, mRespornIdx), 70xx = pickups (mIsGetEnable), 83xx = doors/lifts (uOm8331 mDoorArea, uOm8335 mLiftMotionSPD), 86xx = props/breakables (mBreakParts, mWoodBoadLife), 82xx = debris. For LP1 this is a guess by analogy; `uOm7100` exists in both games. |

## 2. Reference frames

File names are `ref\<movie>\<movie>_<ms>.bmp` (640×360). Contact sheets: `ref\sheets\<movie>_NN.png`.

| Movie | Frames | Stage | Confidence | How it was placed | What it shows |
|---|---|---|---|---|---|
| `titlemenu1.wmv` | `tm1_002502` … `tm1_132499` (53; `_000000` black) | **s111**, Mission 1 "Akrid Hive", part 2 | high | Hive textures and `MT_NEST`; `EF_HAMUSHI` (insect) ambience; boss `uAk40` in the hive chamber. Our render from (−1200, 2900, −26200) looking south shows the same hive sac, stalactite and roots as `tm1_040006` | Dark grey-green cave, ribbed root bridges, **steam vents with rising plumes** (frames 2–27, 85–122), **swarms of glowing yellow insects**, the **glowing orange-pink hive core** with a white light shaft (30–75, 85–97, 125–130), dust haze, no HUD |
| `titlemenu2.wmv` | `tm2_002502` … `tm2_177510` (71) | **s131**, Mission 3 "On the Snow Plains" (s132/s151 reuse the same terrain) | high | Our s131 renders show the same dark rock ridge, slatted concrete walls, crashed wreck/derrick and **red-domed fortress** (s123's textures) at the south end. s131 has Akrid; s132 only humans | Dusk-blue overcast sky, **light snowfall**, **Akrid worms bursting from the snow with snow-spray** (2–47), a blue Akrid, scattered debris, slatted walls, red domes behind sandbag barriers (105–117), derrick/wreck (147–177), no HUD |
| `titlemenu3.wmv` | `tm3_002502` … `tm3_140006` (57) | **s601 / s602**, Mission 10 "Elevator Prep Facility" | **probable** | Elevated roads with lane markings and guard rails match s602; snow dunes with half-buried boxes and a bunker door match s601. **The lattice tower (frames 40–140) was not found** in any stage's scenery models. If it's in this area, it's an object or a model we don't carry, which the in-game capture will show | Bright overcast sky, motion-blurred road flight (15–37), mountain range on the horizon, **drifting steam/snow plumes** (40–75), tall lattice tower with spiral stairs and platforms (80–140) |
| `demoloop.wmv` | `demo_002502`–`demo_007507` | **s104**, Mission 1 part 1 | medium-high | s104 renders show the same slope town with silo tanks and tilted buildings (bearing SW from the base area) | Blue-white blizzard, snow-covered buildings, silos, icicles |
| | `demo_010010`–`demo_015015` | Mission 2 city (s102 / s105 / s106) | low | City stages have this architecture; the clock tower and gazebo were not located | Grey city, clock tower, gazebo arches, snow |
| | `demo_037504` | s131 (slatted wall road) | low | Same slatted walls | VS on a road, snowfall |
| | `demo_020020`, `022522`, `025025`, `027527`, `030030`, `032499`, `035001`, `040006`, `042509`, `045011`, `047514`, `050016`, `052519` | cutscenes / close-ups | – | not stage geometry | Akrid in blizzard, hive explosion, giant moth Akrid at a red sunset, VS combat, hangar, NEVEC troops with VS, the dome at night |
| | `demo_000000`, `demo_017517` | black | – | | |

What the frames say about our build, before any capture:
- **Every titlemenu frame relies on effects we don't carry:** steam plumes, insect swarms, snow-spray from Akrid, falling snow, the hive's glow and light shaft. In our build those scenes will look static and empty even where the geometry matches.
- **s131's start zone has weather off in LP1's data, but `titlemenu2` shows snowfall.** Either the attract camera sits in a weather-on SceneBox zone, or the movie was captured with weather on. Our build follows the start zone, so expect no snow there.

## 3. What is missing: inventory

Full table: `work\scratch\thermal\missing_by_stage.csv`. Totals over all 37 stages:

| Category | Item | LP1 count (stages) | Carried | Work kind |
|---|---|---|---|---|
| World | scenery models / collision / start / nav / Havok | 160 models, 77 collision files / 37 | **all** | done |
| World | point lights | 534 (29) | 532 | done |
| Enemies | Akrid (Ak) | 524 (29) | 0 | data + per-class check |
| Enemies | humans (Hm: pirates, NEVEC, NPCs) | 387 (21) | 0 | data + per-class check |
| Enemies | VS with a controller | 105 (20) | 0 | data + per-class check |
| Enemies | boss-flagged records | 12 (11): s111 uAk40, s113 uAk0A, s123 uVs30, s131 uVs40/uHm05, s205 uAk08, s224 uAk10, s132 uHm42, s141 uVs13, s502 uVs33, s612 uVs41, s622 uVs42 | 0 | code (boss logic in cStage) |
| Objects | empty VS to board | 171 (29) | 0 | data |
| Objects | data posts and post gimmicks (uOm71xx) | 79 (29) | 0 | data (uOm7100 in LP2) |
| Objects | doors, gates, lifts, moving parts (uOm83xx) | 92 (13); s112 21, s113 13, s501 34 | 0 | data + code (all LP1-only classes except uOm8317) |
| Objects | props, breakables, barrels, crates (uOm86xx) | 1,630 (34) | 0 | data (most classes in LP2) |
| Objects | pickups / T-ENG (uOm70xx) | 286 (32) | 0 | data (uOm7003 in LP2) |
| Objects | debris (uOm82xx) | 52 (17) | 0 | data + code (mostly LP1-only) |
| Pickups | weapons (Wp) | 604 (34) | 0 | data (all 14 classes in LP2) |
| Spawning | ObjSet groups / AreaSet spawn zones | 308 groups / 341 zones | 0 | data |
| Triggers | AreaHit zones | 278 (37): continue 56, filter 81, message 69, area jump 45, flag 45, stage change 38, event 22 | filter: start zone only | data + code |
| Cutscenes | in-stage events | 22 event triggers (11 stages) + 5 in-stage event schedulers (s223, s124 ×2, s131, s224) | 0 | code |
| Environment | SceneBox zones (per-zone fog, weather, particle colour) | 828 (37) | start zone only | data |
| Lights | spot lights | 90 (15); s6xx 71 | 0 | data (LP2 has uSpotLight) |
| Lights | shadow-caster lights (capsule / cuboid / point) | 172 / 62 / 101 | 0 | no LP2 class; drop or approximate |
| Scenery | mirror planes | 16 (s221, s222, s223, s224) | 0 | data (LP2 has uMirror) |
| Scenery | animated scr models | 36 (s401, s402, s413, s501, s502, s622) | static | data |
| Effects | scenery effect sets (ScrList 4) / core sets (ScrList 3) | 236 / 31 | 0 | data (format converter) |
| Effects | effect resources in stage archives | 550 | 0 | data |
| Sound | ambience sequences / emitters | 107 (35) | 0 | data + code |
| Sound | music (BGM streams) | 66 (37) | 0 | data + code |
| Sound | surface material banks, reverb | 218 / 37 | 0 | data |
| HUD | PDA / radar map | 37 | 0 | data + DLL (Whiteout D.3) |
| AI | enemy route graph (rRouteNode) | 37 files | 0 (1-08's) | data |
| Mission | flow (cStage code + AreaHit / AreaSet + pack game schedulers) | 37 | 0 | code |
| Misc | ScrList type 10 colour | s104, s111 | 0 | ? |

**Missing everywhere:** enemies, objects, pickups, spawn zones, triggers, mission flow, effects, sound, radar map, enemy routes, per-zone fog/weather.

**Specific to some stages:**
- animated scenery (lava, neon, propellers): s401, s402, s413, s501, s502, s622
- mirrors: s221–s224
- in-stage event schedulers: s223, s124, s131, s224
- spot-light-heavy stages, where they're most of the lighting: s601, s602, s603, s612
- doors/lifts concentrated in s112, s113 and s501
- stages whose LP1 start zone has weather on: s106, s121, s205, s222, s401, s621, s622 (Whiteout keeps LP2's blizzard there)

### Per stage (counts LP1 places; we carry none of these)

`dp` = data posts, `door` = 83xx, `trig` = AreaHit zones, `efx` = ScrList effect sets, `anim` = animated models, `lights` = spot + shadow-caster lights, `snd` = ScrList sound entries, `box` = SceneBox zones.

| Stage | Mission | Ak | Hm | VS ai | VS empty | boss | Om | dp | door | Wp | spawn zones | trig | efx | anim | lights | snd | box |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| s223 | 0 | 8 | 15 | 2 | 1 | 0 | 26 | 4 | 7 | 0 | 10 | 32 | 6 | 0 | 4 | 9 | 32 |
| s104 | 1 | 24 | 0 | 0 | 3 | 0 | 97 | 2 | 0 | 19 | 13 | 10 | 10 | 0 | 0 | 15 | 37 |
| s111 | 1 | 21 | 0 | 0 | 6 | 1 | 55 | 2 | 2 | 9 | 4 | 3 | 7 | 0 | 4 | 13 | 28 |
| s102 | 2 | 22 | 28 | 1 | 6 | 0 | 200 | 5 | 2 | 32 | 22 | 8 | 6 | 0 | 20 | 13 | 22 |
| s105 | 2 | 6 | 21 | 2 | 0 | 0 | 43 | 1 | 0 | 5 | 7 | 13 | 3 | 0 | 20 | 12 | 28 |
| s106 | 2 | 0 | 8 | 1 | 1 | 0 | 19 | 1 | 0 | 2 | 2 | 9 | 5 | 0 | 11 | 12 | 66 |
| s121 | 2 | 0 | 32 | 0 | 1 | 0 | 66 | 1 | 0 | 5 | 7 | 3 | 4 | 0 | 2 | 9 | 19 |
| s124 | 2 | 0 | 48 | 4 | 2 | 0 | 123 | 3 | 1 | 19 | 15 | 12 | 4 | 0 | 51 | 16 | 51 |
| s123 | 2 | 0 | 15 | 5 | 5 | 1 | 34 | 0 | 0 | 11 | 0 | 1 | 5 | 0 | 17 | 9 | 14 |
| s131 | 3 | 15 | 1 | 1 | 17 | 2 | 61 | 8 | 0 | 66 | 7 | 7 | 4 | 0 | 29 | 14 | 37 |
| s201 | 4 | 27 | 3 | 0 | 0 | 0 | 37 | 1 | 1 | 16 | 6 | 3 | 8 | 0 | 10 | 11 | 9 |
| s202 | 4 | 3 | 20 | 1 | 0 | 0 | 35 | 1 | 0 | 7 | 9 | 8 | 2 | 0 | 8 | 11 | 9 |
| s204 | 4 | 21 | 8 | 1 | 2 | 0 | 36 | 2 | 5 | 17 | 8 | 10 | 8 | 0 | 19 | 15 | 12 |
| s205 | 4 | 5 | 0 | 0 | 2 | 1 | 3 | 0 | 0 | 11 | 3 | 11 | 5 | 0 | 7 | 11 | 8 |
| s211 | 5 | 18 | 0 | 0 | 0 | 0 | 48 | 1 | 0 | 10 | 12 | 8 | 3 | 0 | 13 | 10 | 13 |
| s112 | 5 | 31 | 0 | 0 | 4 | 0 | 99 | 2 | 21 | 16 | 20 | 6 | 5 | 0 | 23 | 7 | 49 |
| s113 | 5 | 4 | 0 | 0 | 4 | 1 | 71 | 0 | 13 | 17 | 2 | 4 | 5 | 0 | 1 | 10 | 23 |
| s221 | 6 | 0 | 26 | 6 | 1 | 0 | 56 | 3 | 0 | 8 | 10 | 8 | 9 | 0 | 20 | 15 | 43 |
| s222 | 6 | 4 | 0 | 0 | 0 | 0 | 6 | 0 | 0 | 2 | 0 | 5 | 4 | 0 | 3 | 5 | 6 |
| s224 | 6 | 1 | 0 | 0 | 0 | 1 | 13 | 0 | 0 | 8 | 2 | 9 | 8 | 0 | 0 | 7 | 17 |
| s132 | 7 | 0 | 29 | 18 | 12 | 1 | 73 | 4 | 0 | 29 | 10 | 6 | 4 | 0 | 12 | 11 | 36 |
| s151 | 7 | 41 | 3 | 4 | 18 | 0 | 94 | 11 | 0 | 39 | 9 | 5 | 4 | 0 | 19 | 11 | 36 |
| s141 | 7 | 38 | 18 | 4 | 2 | 1 | 39 | 2 | 1 | 25 | 7 | 8 | 9 | 0 | 0 | 14 | 19 |
| s401 | 8 | 24 | 0 | 0 | 2 | 0 | 105 | 3 | 0 | 19 | 14 | 5 | 8 | 2 | 33 | 18 | 19 |
| s402 | 8 | 29 | 0 | 0 | 6 | 0 | 71 | 4 | 0 | 33 | 13 | 10 | 6 | 3 | 1 | 16 | 15 |
| s501 | 8 | 7 | 29 | 10 | 9 | 0 | 135 | 4 | 34 | 31 | 20 | 6 | 9 | 5 | 1 | 12 | 19 |
| s502 | 8 | 0 | 1 | 11 | 3 | 1 | 33 | 1 | 2 | 19 | 7 | 7 | 11 | 13 | 1 | 12 | 11 |
| s413 | 9 | 12 | 51 | 14 | 2 | 0 | 106 | 3 | 0 | 16 | 29 | 6 | 5 | 2 | 2 | 17 | 18 |
| s411 | 9 | 39 | 0 | 0 | 5 | 0 | 77 | 1 | 1 | 18 | 23 | 9 | 7 | 0 | 4 | 11 | 8 |
| s412 | 9 | 15 | 0 | 0 | 4 | 0 | 49 | 1 | 2 | 12 | 6 | 8 | 7 | 0 | 4 | 13 | 13 |
| s601 | 10 | 31 | 0 | 0 | 2 | 0 | 45 | 1 | 0 | 17 | 9 | 7 | 5 | 0 | 15 | 10 | 38 |
| s602 | 10 | 26 | 0 | 0 | 3 | 0 | 34 | 2 | 0 | 15 | 10 | 5 | 2 | 0 | 20 | 9 | 31 |
| s603 | 10 | 5 | 0 | 0 | 3 | 0 | 1 | 0 | 0 | 12 | 6 | 11 | 5 | 0 | 17 | 13 | 19 |
| s611 | 10 | 14 | 25 | 2 | 5 | 0 | 69 | 4 | 0 | 15 | 9 | 5 | 4 | 0 | 9 | 8 | 11 |
| s612 | 10 | 4 | 4 | 6 | 40 | 1 | 50 | 1 | 0 | 24 | 7 | 6 | 12 | 0 | 24 | 13 | 10 |
| s621 | 11 | 29 | 0 | 11 | 0 | 0 | 26 | 0 | 0 | 0 | 3 | 2 | 10 | 0 | 1 | 8 | 1 |
| s622 | 11 | 0 | 2 | 1 | 0 | 1 | 4 | 0 | 0 | 0 | 0 | 2 | 17 | 11 | 0 | 8 | 1 |

Caveats:
- **Record-to-stage assignment uses the collision footprint.** Stages that share an area pack and overlap (s501/s502, s611/s612, s621/s622) may have some records on the neighbouring stage.
- **The route-node counts in the CSV are only reliable for files that use the common XFS list.** Many read as 1; those files exist but weren't counted.
- **Boss flags:** the s412 and s603 bosses come from boss packs that repeat the area ObjSet, so their bosses are probably spawned by `cStage` code, not by a flagged record.

## 4. Gaps ranked by what the player sees and does

Sizes use the pace rule: format work takes hours to a day; code runs ~30 leaf functions/h or 1–1.5 KB/h of branchy code.

| # | Gap | Player impact | Kind | Rough size |
|---|---|---|---|---|
| 1 | **Enemies, empty VS and pickups** (Ak 524, Hm 387, VS 276, Wp 604): LP1 OSF → LP2 OSF writer (we already rebuild LP2 OSF byte for byte), the area's ObjSet ScrList entries, and the unit archives preloaded | Stages are empty: no combat, no T-ENG, no weapons | **data**, plus a per-class check | Writer 0.5 day. Unit resource loading 0.5 day. Checking that each of the 65 shared classes is the same creature / VS / weapon in LP2 (dev-menu spawn, ~5 min each): ~5 h of in-game time. LP1-only `uAk10` (s224 boss) and `uVs08`: port later or substitute |
| 2 | **Mission flow**: AreaHit (stage change 38, checkpoints 56, messages 69, events 22, flags 45, filters 81) + AreaSet spawn zones (341) + `cStage<area>` logic | No objectives, no stage-to-stage progress, no checkpoints, no wave spawns | AreaHit/AreaSet conversion is **data**; the flow is **DLL/game code** | Layout conversion 0.5–1 day. A generic LP1 stage driver in the DLL (stage change, continue, obj-set groups, filter frames, message hook) 2–3 days. Per-mission specifics from the 14 `cStage` classes (decompile + rebuild) ~0.5 day each → 1–1.5 weeks for all. Needs Permafrost's "own area per stage" |
| 3 | **Interactive objects**: data posts (79, `uOm7100` in LP2), doors/lifts/gates (92, LP1-only except `uOm8317`), props/breakables (1,630; most classes in LP2) | Data posts are LP1's map/T-ENG points. Doors and lifts gate progress (s112, s113, s501); breakables add a lot of clutter | Shared classes: **data** (with #1). LP1-only 83xx/82xx/86xx: **code** (port each class) | Shared: in #1. LP1-only: 50 classes / 253 records; door/lift classes ~2–4 h each → 2–4 days for the 13 classes of the 83xx family (12 LP1-only); skip or substitute the rest |
| 4 | **Scenery effects**: 236 ScrList effect placements + 31 core sets + 550 effect resources (steam, snow-spray, falling snow, hive insects, hive glow, lava, sparks) | Very visible in every reference frame; stages look dead without them | **data** (LP1 rEffectSetDataList/rEffectAnimation → LP2 rEffectList `.efl` / rEffectAnim `.ean`) | Converter 2–4 days (two format versions, more fields than TEX/MOD). Then hook into the Scr/Effect scheduler like the scenery |
| 5 | **Sound**: ambience 107, BGM 66, surface banks 218, reverb 37 | LP2 ambience and music play instead, or nothing | **data** for packages and banks (LP2 has rSoundPackage, Request, Random, StreamRequest); sequences and reverb map to LP2's rSoundSequenceSe / rSoundSeGenerator / rSoundReverb. BGM switching by mission is code | 1–3 days format work + 0.5 day BGM hookup |
| 6 | **Lights and per-zone environment**: spot lights 90 (most of the lighting in s601–s603, s612); SceneBox per-zone fog/weather/particle colour 828 zones; filter-frame changes per zone | Wrong mood once you leave the start zone; dark facility interiors | **data** (LP2 has uSpotLight; rSceneBox2 writer per Whiteout) | Spot lights 1–2 h. rSceneBox2 writer 0.5–1 day (Whiteout's estimate). Filter-frame zones come with #2. Shadow-caster lights (335) have no LP2 class: drop |
| 7 | **Animated scenery** (36 models in 6 stages: lava, neon, propellers) | Static lava and propellers in Missions 8, 9 and 11 | **data** | 0.5–1 day (Whiteout's estimate) |
| 8 | **Radar / PDA map** (37) | No map | **data + DLL** | 0.5–1 day + calibration (Whiteout D.3) |
| 9 | **Enemy route graph** (37 rRouteNode files) | Enemies (once present) path badly | **data** (→ LP2 rAIWayPoint) | 0.5–1 day, together with #1 |
| 10 | **In-stage cutscenes** (22 event triggers, 5 in-stage event schedulers) | Story beats missing mid-stage | **code** (cutscene track) | Part of the cutscene work; days to weeks |
| 11 | Mirrors (16 in s221–s224), ScrList type 10 colour (s104, s111) | Minor | data | 2–4 h together |

Suggested order: **1 + 9** (a stage with enemies, pickups and routes), then **4** (the biggest visual gap), then **2** (the flow that makes it a mission), then 3, 5, 6, 7, 8.

## 5. Capture list for the main session

Coordinates are LP1 world coordinates in cm, which our build keeps unchanged. +z is "north" on the floor maps. Each view gives an eye point and a point to look at; F5 fly to the eye, then turn toward the target (the F1 overlay shows the live position). Quick-start the stage from `stages.txt`. Weather and time of day: what our tables give.

| # | Stage (table) | Reference frames | Eye (x, y, z) | Look toward (x, y, z) | Compare |
|---|---|---|---|---|---|
| 1 | s111 | `tm1_040006`, `tm1_045011`, `tm1_062529` | (−1200, 2900, −26200), ~17 m above the floor at y 1150 | hive core (−1200, 2600, −30700): south, slightly down | Hive sac shape, stalactite in front, root bridges. LP1 has orange glow, light shaft, insects and steam, none of which we carry |
| 2 | s111 | `tm1_005005`–`tm1_025025`, `tm1_100000`–`tm1_122522` | along the cave route between the start (590, −120, −13832) and data post (3987, 52, −19971), ~3 m up | south (−z) | Cave colour and darkness, steam-vent spots (no plumes in ours), dust haze |
| 3 | s131 | `tm2_112512`, `tm2_107507` | (−18000, −11800, 135000), ~9 m above the ground | red-domed fortress (−16134, −10500, 99974): south | Domes between the two rock masses. **Sandbag/slatted barriers in front of the domes in LP1 are not in our scenery render**, so they are probably ObjSet objects (missing) |
| 4 | s131 | `tm2_050016`, `tm2_140006`, `tm2_142509` | (−20000, −12000, 150000), ~7 m above the ground at y −12671 | (−30000, −12500, 145000): west-southwest | Dark rock ridge on the left, slatted concrete walls. LP1 has snowfall and dusk-blue light |
| 5 | s131 | `tm2_165031`, `tm2_005005` | (−20000, −12000, 150000) | (−27000, −12500, 157000): northwest | Wreck/derrick with the dark rock behind. LP1 has a blue Akrid and snow-spray (both missing) |
| 6 | s104 | `demo_005005`, `demo_007507` | (−10642, −9500, 170), ~28 m above the ground at y −12350 | (−17700, −12000, −6900): southwest, down | Slope town, silo tanks, tilted buildings, blizzard haze (LP1 is much bluer and foggier) |
| 7 | s602 (probable) | `tm3_017517`–`tm3_030030` | (10637, −2000, −5962), on the elevated road near the start (ground −2542) | north (+z) along the road | Road with lane markings, guard rails, curved elevated road. If it matches, `titlemenu3` is this area |
| 8 | s601 (probable) | `tm3_057524`–`tm3_075008` | (2824, 500, 1642), ~6 m above the start (−88) | south-southeast toward the bunker door, e.g. (6400, −500, −5400) | Dunes with boxes, bunker, mountains on the horizon. **Look for the lattice tower** (frames 80–140): if LP1 shows it and ours doesn't, it's an object or a model we don't carry |

Not placeable: the demoloop cutscene shots (§2) and the Mission 2 city clock tower (`demo_012512`). If main has time, fly s102 / s105 / s106 looking for a clock tower next to a gazebo with gothic arches.

## 6. Files

- `work\lp1-port\qa_inventory.py`: inventory (new; reads only)
- `work\lp1-port\qa_render.py`: collision floor maps and views (new)
- `work\lp1-port\qa_render_model.py`: scenery-model views coloured by texture and lightmap (new)
- `work\scratch\thermal\` (git-ignored):
  - `missing_by_stage.csv`, `inventory.json`, `arc_lists.tsv` (every LP1 archive entry, with class)
  - `ref\` frames and sheets
  - `render\` renders
  - `tools\mfseq.cpp` / `.exe` (exact-time frame grabber), `tools\sheet.py`, `montage.py`, `pick.py`, `ring.py`, `lookat.py`, `birds.py`, `tops.py`

## 7. Pace log (Thermal)

| Work | Estimate | Actual |
|---|---|---|
| Reference frames (grabber fix, 206 frames, contact sheets) | 1 h | ~15 min |
| Inventory: LP1 OSF layout, pack/stage assignment, AreaHit bits, CSV for 37 stages | 3–4 h | ~40 min |
| Frame placement (floor maps, model renderer, ~20 render sets) | 2 h | ~1.5 h (titlemenu3's tower search took a third of it, unresolved) |
| Ranking, capture list, write-up | 1 h | ~30 min |
