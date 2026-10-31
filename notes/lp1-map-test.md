# LP1 map in LP2: format survey and phase 1 (track A, job 04)

Date: 2026-10-30. **Draft.** The main session adds the in-game result.
Tools: `work\lp1-port\` (Python 3, stdlib only). Generated game files: `game\LP2\nativePC\lpc\` (a new folder; no Capcom file in `game\LP2` was changed).
Sample stage: **Stage112** (`ZZPack1\s112.arc`, 23 MB, the smallest stage; Mission05: s211 → **s112** → s113).
Copied from Steam with `Copy-Item` (copy only) into `source-files\`: LP1 `s112.arc`, `d71003.arc` (cutscene), `m50_s110.arc` (mission 5 pack); LP2 `sa\DX11\Lost2\Game\Episode_1\package.arc`, `...\Area_1_01\package.arc`, `...\Area_1_01\Event\package.arc`, `nativePC\arcLp2Xml\autoArc\aArea_1_01_scr.arc`.

## Short answer

**LP2's engine cannot load a single LP1 stage file as-is.** Every format is the same family as LP2's but a different version, and LP2's loaders check the version.
- **Archive, textures and XFS data** convert offline with small, mechanical rewrites. Archive and texture converters are **built and checked**: a converted LP1 texture header is byte-for-byte the same as an LP2 texture of the same size and format.
- **Model (MOD), collision (SBC), Havok (HKX), schedulers (SDL), effects and sound** changed layout between the games. Each needs a real converter.
- I decoded LP1's side of MOD and SBC far enough to export the s112 map and its collision. They match each other: 44,181 render triangles, 11,827 walk triangles.
- LP2's side of SBC is half decoded. Its MOD side is not decoded yet.
- **Furthest real result this phase:**
  - LP1's stage geometry and collision extracted and checked (top-down render below).
  - 39 LP1 textures converted to LP2 format, with a DLL redirect draft that puts them on LP2's 1-01 scenery for an in-game check now.
  - The LP2-side stage files (script list, spawn set) generated and staged for when the MOD/SBC writers exist.

**Big finding, affects all LP1 work:**
- LP1 does **not** hash type IDs with CRC32. `MtDTI` (LostPlanetDX10.exe `0x0063F440`) calls `0x0063F5F0`, which seeds an MT19937 generator (`0x00418780`, `0x00418890`) with each character pair of the class name and XORs the first outputs together.
- So `work\structure\lp1\dti.csv`'s `type_id` column is wrong for every CRC-sourced class.
- Corrected table: `work\lp1-port\lp1_type_ids.csv`. Implementation: `mtlib.lp1_type_id()`, verified on all 21 type numbers in s112.arc (`rTexture` = `0x3CAD8076`, `rModel` = `0x1041BD9E`, …).
- LP1's resource extension (vtable slot 6) returns a *pointer* to the string, not the characters in the immediate. Its load function is **slot 8** (LP2: **slot 9**).

## 1. What a stage is in each game

| | LP1 | LP2 |
|---|---|---|
| Map geometry + collision + stage setup | one archive per stage: `ZZPack1\sNNN.arc` (s112: 90 files) | `arcLp2Xml\autoArc\aArea_<ep>_<ch>_scr.arc` (models, textures, SBC, grass, swing models, scheduler that places the models) |
| Mission content (enemies, objects, effects, Akrid models) | `ZZPack1\mXX_sNNN.arc` mission pack (m50_s110: 1,448 files) | `arcXmlTmpPC\aArea_<ep>_<ch>.arc` (effects, sounds, nav mesh, script list, InitPos, SceneBox) + `arcXmlTmpPC\variable\aArea_<ep>_<ch>_v.arc` (ObjSet, FSM, AreaHit/Set, SBC, HKX) |
| Shaders | global `system\shader10.arc` (`rShader`, `.bfx`, 'BFX' v0x18) | **per area** shader package `sa\DX11\Lost2\Game\Episode_N\Area_N_NN\package.arc` (one `rShaderPackage` 'SPK'). This is the `sa\<AreaName>\…` path that `cArea::vfunc_05` requests. There are also per-episode and per-event packages. |
| What lists the files | `tool\mission50\s112.rsl` (`rScrList`): model, collisions, effects, sounds, start position | `Tool\ScrList\<area>` (rScrList, path built at `0x00888288` from `"Tool\ScrList\%s"`) + six schedulers `tool\scheduler\{Light,Filter,Effect,Obj,Scr,Sound}\<area>_<cat>_windows` (format string `0x013880B0`, used at `0x008B8D29`). **The `Scr` scheduler places the scenery models.** |
| Archive preload list | n/a (mission → stage tables) | `sArchiveManager` table **`0x01730FE0`**: 186 rows of (list pointer, u16 `episode \| chapter<<8`). Each list names the `autoArc\<name>.arc` files to load (unit classes, `aArea_X`, `aArea_X_scr`, costume parts). Used at `0x007D12D3` / `0x007D132A`. |

The LP1 and LP2 script lists share their types for collision and spawn:
- mType 2 = collision (`mPara1` 0 = atari/walk, 1 = tama/bullet)
- mType 5 = start position
- mType 6 = start angle

s112's start position is (3286, 140, -7898).
LP1 lists the model directly (mType 1). LP2 places models through the Scr scheduler instead.

## 2. Format table (s112.arc, 90 files, 21 types)

LP1 → LP2 type IDs: the same class name gives a different number (MT19937 vs CRC32). Archive entries must be re-tagged.

| Format | Files / bytes in s112 | LP1 | LP2 | Verdict |
|---|---|---|---|---|
| **ARC** container | — | 'ARC' **v7**, 0x50-byte entries (name[64], type, csize, dsize\|flags, offset), zlib | **v8**, same entry layout; LP2's `rArchive` load (`0x004A63B0`) checks version 8 | **small**: version + type IDs. **Built** (`mtlib.Arc`). |
| **tex** `rTexture` | 39 / 28.7 MB | 'TEX' **v0x70**: 0x28-byte header (u16 ver, type/attr byte, mips, faces, u16 w/h, FourCC, 4 colour-scale floats), cube SH block 0x6C, mip offsets, DXT1/DXT5 data | **v0x87** (loader `0x00544870` accepts 0x85/0x86/0x87): 0x14-byte bit-packed header (type:4, mips:5, faces:8, width:13 \| height:13, depth:13), format enum, same SH block, offsets, **identical DXT data**. Normal maps are DXT5 with R=B=1 in both games. Mip chains stop at 32 px in LP2. | **small**. **Built** (`lp1_tex.py`). Lost: LP1's per-texture colour scale (only lightmaps use it, e.g. 0.83 intensity). |
| **mod** `rModel` | 1 / 1.3 MB (the whole stage) | 'MOD' **v0x99** (load `0x004A1B90`, also accepts 0x98): 35 meshes × 0x34, 13 materials × 0xA0, 33 texture paths × 64, one 32-byte vertex format (f32 pos, packed normal/tangent, half UV, half lightmap UV, colour), second 4-byte vertex stream, u16 **triangle strips** | **v0xC5** exactly (loader `0x00545F20`): different header (bbox at 0x40 vs 0x50), 0x30-byte mesh records with a vertex-format hash per mesh (e.g. `0x207D6030`, `0x49B4F022`), mixed strides, different material block | **different**. LP1 side decoded (`lp1_geo.py`: OBJ export, 44,181 triangles = header count). LP2 writer not built. |
| **sbc** `rCollision` | 2 / 2.8 MB (atari 11,827 faces, tama 29,376) | **'SBC1'**: 0x50 header, (faces+1) × 12-byte quantised BVH nodes, parts 0x20, faces 0x30 (3 × u16 vertex + u32 attribute), vertices f32[4] | **'SBC\xFF'** + `0x77BFB5B8`: header, AABBs, part records, faces 0x20 (f32 normal, 3 × u16 vertex, u16 attribute index), vertices f32[4], attribute table 0x20 each, then a **'BVHC'** block (version 2008120100) with a 4-wide SIMD BVH (32-byte child header + 96 bytes of SoA bounds) | **different** (same content). LP1 side decoded (`lp1_geo.py`). LP2 layout known up to the BVHC node encoding (question 3). |
| **hkx** `rHkCollision` | 1 / 0.9 MB | Havok binary packfile **file version 2**, pre-"hkp" class names (`hkRigidBody`, `hkMoppBvTreeShape`, `hkSimpleMeshShape`) | packfile **version 7**, **Havok-6.6.0-r1** (`hkpRigidBody`, `hkpMoppBvTreeShape`, `hkpSimpleMeshShape`) | **different** (two Havok major versions). The MOPP code can't be rebuilt without the Havok SDK. |
| **hkm** `rHkMaterial` | 1 / 117 KB | 4 bytes per Havok triangle (`04 01 12 01`) | same idea (`25 00 01 01`), different value set | **small**: needs a surface-ID table. Only matters with hkx. |
| shaders / materials | none in the stage | `rShader` 'BFX' v0x18 (load `0x004A7DB0`), global | `rShaderPackage` 'SPK' (load `0x006DD9E0`), **per area** | **different**. Not convertible. LP1 materials must be re-expressed as LP2 material types. The area's SPK must contain those shader permutations, so borrow an LP2 area's package and limit materials to the types it has. |
| **sdl** `rScheduler` | 12 / 26 KB (`s112scr00…09`, lighting such as `HemiSphereLight`) | 'SDL' **v9** (load `0x004A7A20`) | **v20** (load `0x00556BF0`), extra hash after the header; resource refs stored as (type ID, path) | **different**. For the test, keep LP2's Light/Filter schedulers and patch the template Scr scheduler's model paths. |
| **rsl** `rScrList` | 1 | XFS **v4** | XFS **v8** | **small** format difference (version + class hashes; `lp1_xfs.py` **built**), but the mType numbering differs. The stage's LP2 list is generated from an LP2 template instead (**built**). |
| **ahl** `rAreaHitLayout` | 1 | XFS v4 | XFS v8; LP2's `LayoutInfo` has 5 extra fields (`CHAPTER RESULT GRAPH NO`, `FSM SYNC SET`, `RADER MAP CHANGE`, `SUCCESS EGJ NO`, `p->mScsCondition`) | **small** (add defaults), but the trigger meanings are LP1's (area jumps, stage changes). |
| **sbl** `rSceneBoxLayout` (fog, light, weather zones) | 1 / 20 KB | XFS v4, uses type 21 (colour) | **class gone**: LP2 uses `rSceneBox2`, binary 'SBL' v259 | **different**. Not needed to walk; needed for LP1's look. |
| route `rRouteNode` | 1 / 53 KB | XFS v4 | class gone (LP2: `rAINavigationMeshList`, `rAIWayPoint`) | **different**. Enemy phase. |
| effects | esl 7, efa 5 | `rEffectSetDataList` 'ESL' v1812, `rEffectAnimation` 'EFA' v4374, 'EFS' v1829 | `rEffectList` 'EFL' v1553, `rEffectAnim` 'EAN', 'EFS' v2322 | **different**. Later; stage effects (snow, steam) matter for the look. |
| sound | spc 3, srq 4, sngw 1, srd 2, stq, seg, rev, seq | SPAC v3, SREQ v14, STRQ v16, Ogg `sngw` | SPAC v10, SREQ v18, STRQ v22, `sngw` (same class) | **small to different** per type. Later. |
| pda map | 1 tex | `etc\pda\map\map_110_BM` | LP2 radar textures | texture: converted |
| sub-archive lists | 4 'ARCS' v7 | | 'ARCS' v8 | small |

Also seen in the mission pack (m50_s110): `rObjSet` 'OSF' **v1574** (LP2: `0x20090728`, different), `rHit`, `rObjAdj`, Havok layouts as XML/XFS, LMT v0x28.

### Loader evidence

| Class | LP1 load (vtable slot 8) | Checks | LP2 load (slot 9) | Checks |
|---|---|---|---|---|
| rTexture | `0x004B9420` | 'TEX', ver == 0x70 | `0x00544870` | 'TEX', ver ∈ {0x85, 0x86, 0x87} |
| rModel | `0x004A1B90` | 'MOD', ver 0x99 or 0x98 | `0x00545F20` | 'MOD', ver == 0xC5 |
| rCollision | `0x0048FD20` | byte-stream parser of SBC1 | `0x0066E730` | (no immediate magic) |
| rHkCollision | `0x009E3550` | raw blob | `0x00FD00F0` | raw blob |
| rScheduler | `0x004A7A20` | 'SDL', ver 9 | `0x00556BF0` | 'SDL', ver 0x14 |
| rMotionList | `0x004A5FC0` | 'LMT', ver 0x28 | `0x007154E0` | 'LMT', ver 0x38 |
| rCameraList | `0x0048C420` | 'LCM', ver 1 | `0x00699200` | 'LCM', ver 1 |
| rArchive | `0x0048B800` | 'ARC'/'ARCS', ver 7 | `0x004A63B0` | 'ARC', ver 8 |
| rShader / rShaderPackage | `0x004A7DB0` | 'BFX', 0x18 | `0x006DD9E0` | 'SPK', 0x18 |
| rScrList | `0x009EB5F0` | XFS reader | `0x00FE54B0` | XFS reader |

LP2 vtables are from `work\function-map\dti_classes.csv`. LP2 bytes were read straight from the exe; the LP2 Ghidra project was not opened.

### Check: LP1 s112 render model (left) and walk collision (right), top-down, height-shaded

Generated by `lp1_geo.py arc` + `objview.py` into `work\scratch\lp1port\obj\s112_top.png` (gitignored; Capcom geometry). The two outlines match: a round central area with a corridor north, a loop south and a passage east. The render model also has an overhead part over the centre (bright in the left panel) that the walk collision leaves open.

## 3. Route per format

| Format | Route | Why |
|---|---|---|
| ARC | **offline** repack v8 + LP2 type IDs | trivial; LP2 rejects v7 |
| TEX | **offline** convert (built) | pixel data identical; header rewrite only; loose `.tex` files load as-is |
| XFS data (rsl, ahl, ips…) | **offline**: build from LP2 templates now; class-by-class converters later | format is the same; meanings differ per class |
| MOD (scenery) | **offline** convert to v0xC5 | LP2's renderer and shaders only understand LP2 models and material types. A runtime LP1 loader would still need LP2 materials. Offline is testable and cached. |
| SBC | **offline** convert, building LP2's BVH | same data, different container and tree; deterministic |
| HKX | **leave out first**; later either write Havok 6.6 packfiles with an un-MOPPed mesh shape or skip Havok on LP1 maps | MOPP needs the Havok SDK. Characters walk on SBC (to confirm in-game). Havok only adds physics props and debris. |
| hkm | with HKX | |
| Shaders | **reuse an LP2 area's SPK**; map LP1 materials onto LP2 material types in the MOD converter | LP1 BFX shaders are DX10-era and don't fit LP2's pipeline |
| SDL | **offline**: patch LP2 template schedulers now (Scr = model placement); convert LP1 lighting schedulers later | v9 → v20 changed the layout |
| Sky / lighting / fog | keep LP2's template lighting for the test; LP1 `HemiSphereLight` schedulers + `rSceneBoxLayout` → LP2 SDL + `rSceneBox2` later | look, not walkability |
| Effects / sound | later, offline | not needed to walk |
| Area hookup | **DLL**: redirect one LP2 area's resource names through `sResource::getResource` (`0x0049FE10`) | no Capcom files edited; switchable in `LPC.ini` |

## 4. What I built

`work\lp1-port\` (commit this folder; it contains no Capcom data):

| File | What |
|---|---|
| `mtlib.py` | PE reader; LP2 CRC32 type ID and **LP1 MT19937 type ID**; MT `.arc` v7/v8 reader **and writer**; LP1/LP2 class tables with extensions |
| `survey.py` | list an archive: type → LP1 class / LP2 class / extension / count / magic + version |
| `lp1_type_ids.py` → `lp1_type_ids.csv` | all 1,467 LP1 classes with correct LP1 ID, LP2 ID, extensions. 114 resource classes, 80 also exist in LP2. |
| `lp1_tex.py` | **TEX v0x70 → v0x87** (all 39 s112 textures: DXT1/DXT5, 2D and cube; header self-check). Inferred format map: 19 DXT1 colour, 25 DXT1 linear (masks), 23 DXT5 colour, 31 DXT5 normal, 32 DXT5 lightmap/cube. |
| `lp1_xfs.py` | **XFS v4 → v8** (version + class-hash remap; compares property lists against an LP2 sample) |
| `lp1_geo.py` | LP1 **MOD v0x99** and **SBC1** readers with OBJ export (layouts documented in the file) |
| `objview.py` | top-down PNG of OBJ files, for quick visual checks |
| `build_stage.py` | assembles the LP2-side files for one stage (below); idempotent |
| `dll\lp1_redirect.cpp` | **DLL draft**: `getResource` hook + redirect tables (below) |

`game\LP2\nativePC\lpc\` (generated, outside git):

| Path | State |
|---|---|
| `lpc\scr\stage1\s112\*.tex`, `lpc\effect\…\*.tex`, `lpc\etc\pda\map\map_110_BM.tex` | 39 converted textures (**ready**) |
| `lpc\redirect_texture_test.txt` | 68 redirects: LP2 1-01 scenery `_BM`/`_NM` textures → LP1 s112 textures (**ready**) |
| `lpc\s112\ScrList.rsl` | LP2 script list from the 1-01 template: LP2 global scheduler, draw distances, SceneBox, LP1 collisions (`lpc\scr\stage1\s112\ataris112` / `tamas112`), LP1 start (3286, 140, -7898), spawn set; no ObjSet/FSM/AI/effects (**staged**) |
| `lpc\s112\InitPos.ips` | LP2 spawn set with the 4 player positions moved to the LP1 start (**staged**) |
| `lpc\redirect_stage.txt` | redirects `Tool\ScrList\aArea_1_01` and the 1-01 Scr scheduler to the LP1 stage (**staged; don't enable yet**) |
| `lpc\s112\manifest.json` | converted / staged / missing list with reasons |

Missing for a walkable LP1 map: `lpc\scr\stage1\s112\ataris112.sbc` + `tamas112.sbc` (SBC writer), and for a visible one: `s112.mod` (MOD writer) + `lpc\s112\Scr_windows.sdl` (patched template scheduler).

## 5. In-game plan

### Now: LP1 textures on LP2 surfaces (main session)
1. Integrate `work\lp1-port\dll\lp1_redirect.cpp`:
   - add `void Lp1RedirectInstall();` to `lpc.h`
   - call it in `main.cpp` next to `FilesInstall()`
   - hook: `0x0049FE10`, `__thiscall(sResource*, MtDTI*, const char* path, uint32_t flags)`, `ret 0xC` (checked in the bytes)
2. `LPC.ini`: `[LP1Test]` `Redirect=lpc\redirect_texture_test.txt`. The `lpc\` files are already in place.
3. Campaign → Connection Type **Offline** → Create Game → Episode 1, **Chapter 1** → Start.
4. Expected:
   - `LPC.log` shows `lp1: rTexture scr\Area1\a101\a101_BM-12 -> lpc\scr\stage1\s112\s112_BM-02 ok` and similar.
   - Jungle rock and ground surfaces show LP1 snow, rock and ice textures. Normal maps still match, because LP1 normal maps were swapped in too.
5. If a line says `FAILED (null)` or the game stops with a texture error, the format enum guess is wrong (question 1). If no `lp1:` lines appear, the scenery textures are fetched without `getResource` (question 2).

**Checklist for Chris:** in 1-01, the ground and cliffs look like LP1's snow and rock, not jungle; no black or purple surfaces; no crash on load; `LPC.log` has `lp1:` lines.

### Next: walkable, then visible
1. **Walkable, invisible:** SBC writer → enable `redirect_stage.txt`, minus the Scr scheduler line. You spawn at the LP1 start in 1-01's sky and lighting, standing on LP1 collision with LP2's 1-01 scenery visible around you (wrong place) or nothing. LP2's jungle collision is no longer loaded.
2. **Visible:** MOD writer + patched Scr scheduler (template `tool\scheduler\Scr\aArea_1_01_Scr_windows`; references are stored as (rModel ID, path) pairs).
3. **Own area instead of borrowing 1-01:** add a row to the preload table `0x01730FE0` and an area-table entry (`0x017465F8`) via the DLL. Borrowing 1-01 is enough for the test.

## 6. Cutscenes (Chris's requirement: in-engine, full 32:9)

**All LP1 story cutscenes are real-time.**
- They are the 33 `ZZPack2\dNNxNN.arc` archives, plus `StaffRoll.arc`. 28 of them are named in the campaign flow table between missions (d22x06, d22x00, d70000, d11x00, d71000 … d61x02); d12x00, d12x01, d22x01, d22x04 and d60x01 are not.
- `InterMission*.arc` (3.3 MB each) are the between-mission briefing screens.
- Sample `d71003.arc` (before Mission05, so s112's mission) has 264 files:
  - one `rScheduler` (the event timeline: `Camera`, `MotionCamera`, viewport, fog tracks)
  - one `rCameraList`
  - three `rMotionList`, per character
  - 11 models, 200 textures
  - `rFacialPattern` / `rFacialAnimation`, `rCloth`
  - effects, and a music track (`rSoundSourceMusic`, Ogg)
- **s112 itself has no event data.** Its mission's cutscenes are d71003 (before) and d20x00 (after Mission05).

**Pre-rendered video in LP1:** only `nativePC\movie\demoloop.wmv` (attract loop) and `titlemenu1/2/3.wmv` (title backgrounds). They are not story scenes. They can't be re-rendered at 32:9; our own menus replace them anyway.

| Cutscene piece | LP1 | LP2 event system | Verdict / route |
|---|---|---|---|
| Timeline | `rScheduler` SDL v9 (`event\d71003\d71003`) | `rScheduler` SDL v20 (`event_lp2\rt_a101_01\rt_a101_01`), started from area FSMs (`Scheduler Set`) | **different**. Offline SDL v9 → v20 with an LP1 → LP2 track/class map (`MotionCamera` → `uEventMotionCamera`, …). Biggest cutscene job. |
| Camera | `rCameraList` LCM v1 | `rCameraList` LCM v1 (`event_lp2\…\list\camera_pl01..04`); both loaders check version 1 | **same version**; check the body layout. Possibly as-is. |
| Motion | `rMotionList` LMT v0x28 | LMT v0x38 | **different**. Offline LMT 40 → 56 converter (track encodings). |
| Character models | MOD v0x99 skinned | MOD v0xC5 | **different**: the MOD converter plus skinning and bones |
| Faces | `rFacialPattern` FCP v1, `rFacialAnimation` FCA v2 | classes exist in LP2 (`fcp`, `fca`) | probably **small**; no LP2 sample checked yet |
| Cloth | `rCloth` 'CDF' | no `rCloth` in LP2 | **different**: drop or re-rig with LP2's chain system |
| Music / effects | Ogg `sngw`; ESL/EFA | `sngw` (same class); EFL/EAN | sound: small; effects: with the effect converter |

**32:9:**
- Real-time scenes render through LP2's camera, which is Hor+, so they come out full width with no extra work.
- Risk: LP1 framed its scenes for 16:9, so 32:9 shows set edges, actors waiting off-screen and pop-in. This is what the planned per-scene 16:9 fallback is for.
- The `cFSMOrder::Camera*` parameters and `uEventMotionCamera` are LP2's playback side. LP1 scenes go through the same path once converted.

## 7. Effort estimate (all 37 LP1 stages)

The stage tables list **37 stage entries** (Mission00–11), each with its own `sNNN.arc`, plus 21 `mXX_sNNN` mission packs. `notes\structure.md` says 30; the 37 comes from counting `mission_tables.csv`.
- **One-time** = writing the converter.
- **Per stage** = running it plus fixing what breaks, about 0.5 day per stage after the first.

| Format | One-time | All 37 stages | Confidence |
|---|---|---|---|
| ARC / type IDs | done | automatic | high |
| TEX | done; +1 day for formats other stages use (if any: DXT3, uncompressed, L8) and the lightmap scale | automatic | high (pending in-game check) |
| XFS mechanics | done | automatic | high |
| Script list / InitPos (from templates) | done | automatic | high |
| **SBC writer** | 1–2 weeks (BVHC tree + attribute mapping LP1 `0x3FFFFF00` / `0x8000xxxx` → LP2 attribute records) | automatic | medium |
| **MOD writer (scenery)** | 2–4 weeks (v0xC5 layout, vertex-format IDs, material mapping to LP2 scenery material types, lightmaps, strips) | automatic plus per-stage material fixes | medium-low |
| MOD skinned (characters, Akrids, VS) | +2–3 weeks | — | low |
| HKX | 1–2 weeks to write Havok 6.6 packfiles without MOPP, or 0 if LP1 maps skip Havok | automatic | low |
| SDL schedulers (lighting, scr) | 1–2 weeks | automatic | medium |
| SceneBox (fog, weather) | 1 week | automatic | medium |
| Effects | 2–3 weeks | automatic | low |
| Sound | 1–2 weeks | automatic | medium |
| Cutscenes (SDL timeline map + LMT 40 → 56 + facial) | 4–6 weeks on top of MOD skinned | 33 scenes, ~0.5 day each for checking | low |
| Per-stage integration and play check | — | ~3–4 weeks (37 × 0.5 day) | — |

**Map only (walkable and visible with LP1 textures and LP2 lighting): about 4–7 weeks.** With LP1's own lighting, fog and effects: +4–6 weeks. Cutscenes and enemies are separate jobs.

## 8. Questions for the main session (LP2 disassembly)

1. **rTexture load `0x00544870`:**
   - Which `DXGI_FORMAT` does each value of the format word at +0x10 (19, 23, 25, 31, 32, 42) map to? I inferred: 19 BC1 sRGB, 25 BC1 linear, 23 BC3 sRGB, 31 BC3 normal, 32 BC3 lightmap/cube.
   - What does the top byte of +0x04 (0 / 1 / 2) do?
   - What is bit 0x1000 of +0x04, which the loader tests and clears?
2. **rModel load `0x00545F20`:**
   - Does it fetch its textures through `sResource::getResource` (`0x0049FE10`)? If yes, the redirect works.
   - Which vertex-format IDs does it accept (e.g. `0x207D6030`, `0x49B4F022`), and which stride and input layout does each mean?
3. **rCollision load `0x0066E730`:** the 'BVHC' block (version 2008120100). I need:
   - node size and layout
   - how a child slot says leaf vs node
   - where a leaf's face range is stored (in the u16 face index list?)
   - what the two header counts (4764 and 9572 for `ataria101`) are
4. **`getResource` fallback:** confirm a path that is in no loaded archive is read from `nativePC\<path>.<ext>`. The texture test will show it.
5. **rScrList handler:** which mTypes must be present for an area to start? Can it run without 32 (area FSM), 13/14 (AreaHit/AreaSet) and 29–31 (AI)? Is a fixed array length expected? I kept the template's length.
6. **Area name in format strings:** confirm `"Tool\ScrList\%s"` (`0x00888288`) and `"tool\scheduler\%s\%s_%s_"` (`0x008B8D29`) receive the area class name (`aArea_1_01`), which is what `redirect_stage.txt` keys on.
7. **Walking:** do players walk on `rCollision` (SBC) alone, or does movement need the Havok world (`rHkCollision`)? This decides whether HKX conversion is needed.

## Notes

- Copies only. Nothing under `D:\Steam` was written.
- Nothing in `source-files\` was modified; new copies and `s112\` were added (unpacked with ARCtool `-x -txt`).
- The LP2 Ghidra project was not opened, and the game was not started. Only the LP1 Ghidra project was used, read-only through `probe_lp1.py`.
- Scratch is in `work\scratch\lp1port\`.
- `work\structure\lp1\dti.csv` was left untouched. Its `type_id` column should be regenerated with `mtlib.lp1_type_id` (or replaced by `lp1-port\lp1_type_ids.csv`), and `structure.md` §6 "same MtDTI scheme" needs the hash caveat.

## 9. In-game result (main session, 2026-10-30 19:18)

**LP1 textures render on LP2 surfaces.** All 40 colour textures of the playable prologue map were replaced with converted LP1 Stage112 textures; the game loaded every one (`lp1: … ok`), with no crash and no error box. Screenshot (Capcom imagery, kept outside git): `notes\lp1-texture-test.png`. The surfaces look striped and mis-scaled, as expected: LP1 textures on LP2 geometry with LP2's texture coordinates. This proves the TEX conversion and the runtime redirect route; it says nothing yet about geometry.

What it took (answers to §8):
- **Q2, do models fetch textures through `getResource`?** Yes. Every scenery texture arrives as `rTexture scr\AreaN\…` through `0x0049FE10`, requested by the model as it loads.
- **Q4, are loose files picked up?** Not by default. `getResource` flag **0x80 = look only in what is already loaded** (archives); if the resource isn't cached, it returns null without touching the disk. 0x01 = load from file now, 0x02 = load in the background (code at the end of `0x0049FE10`). Models ask for textures with 0x80, so the first test failed 40/40. **Redirects must clear 0x80 and set 0x01** (`LoadFlags()` in `work\dll\src\lp1_redirect.cpp`); after that the loose `nativePC\lpc\…\*.tex` files load.
- **The prologue's playable part is `aArea_1_08`, and it is built on the Episode 6 map `scr\Area6\a601`**, not 1-01. `redirect_texture_test.txt` (a101) was right for 1-01 but never reached in the prologue. For testing on a fresh profile, target `a601`.
- New `LPC.ini [LP1Test]` keys for testing: `LogRequests=N` + `LogFilter=<substring>` (logs what goes through `getResource`), `PatternPrefix` + `PatternPool` (swap every `_BM-` texture under a prefix for a pool of LP1 textures). All are off by default (commented out in Chris's `LPC.ini`).

Not answered yet: Q1, Q3, Q5–Q7 (texture format word, BVHC layout, required rScrList types, path parameters, SBC vs Havok for walking). They are next for the MOD/SBC writer work.

**Correction for WC:** LP1 type IDs are not CRC32 (MT19937-based, see the teammate's finding). `work\structure\lp1\dti.csv` `type_id` is wrong for name-derived IDs; use `work\lp1-port\lp1_type_ids.csv`. `notes\structure.md` §6 should be read with that in mind.

### Checklist for Chris (texture test)
1. In `game\LP2\LPC.ini` under `[LP1Test]`, remove the `;` in front of `PatternPrefix=` and `PatternPool=`.
2. Start the game → Campaign → Connection Type: Offline → Create Game → Start Game → Begin the Mission: Yes. Wait for the prologue cutscene to end.
3. You should see: the ground and rock walls covered in LP1's snow/rock textures, striped and oddly scaled (expected).
4. Put the `;` back afterwards; the game looks normal again.

## 10. Job 05 result (2026-10-30, evening)

**LP1 Stage112 is playable inside LP2.** You spawn at LP1's start point in LP1's ice caves, walk on LP1's collision, see LP1's scenery with LP1's baked lighting, and grenades bounce on LP1's floor. Chris played it: "holy shit it works".

Teammates:
- **Permafrost** (collision/world): track A. Details in `lp1-map-test-job05-A.md`.
- **Whiteout** (scenery): track B. Details in `lp1-map-test-job05-B.md`.
- Main session: track C (`steamworks-plan.md`), the dev tools, and the in-game tests.

| Piece | Tool | Self-test | In game |
|---|---|---|---|
| Collision (SBC) | `lp1-port\lp1_sbc.py` | 321/321 LP2 files round-trip byte for byte | Walking, slopes and walls work on LP1 ground |
| Scenery (MOD v0xC5) | `lp1-port\lp1_mod.py`, `stage_mod.py` | 47/47 LP2 scenery models round-trip | s112 renders. First build had patchy lighting (lightmap read with the base UV); fixed |
| Havok area world | `lp1-port\lp1_hkx.py` | Checker reads Capcom's hava601; ours has no errors | Grenades collide (512 fixed mesh bodies, no MOPP) |
| Area setup | `lp1-port\build_stage.py` | 1-08's ScrList rebuilds byte-identical | Spawn at LP1 start; 1-08 trigger zones moved out of reach |

**Answers to the job-04 questions:**
- **Q1 (texture format):** format word → DXGI table at `0x016DE488`. 19/25 → BC1, 23/31/32/42 → BC3, no sRGB. The top byte of +0x04 is a size shift (texture shipped at reduced size). Bit 0x1000 is ignored; write 0.
- **Q5 (required ScrList types):** no type is mandatory in code (max 256 entries, unknown types skipped). But 1-08's area code crashes if its own entries go missing, so **keep the area's own list and swap entries** (mType 2 collision, 5 start, 13 trigger zones, 15 Havok, 24 spawn set).
- **Q6:** both format strings take the area class name (`Tool\ScrList\aArea_1_08`, `tool\scheduler\Scr\aArea_1_08_Scr_windows`).
- **Q7 (Havok):** walking uses SBC only (`cScrAdj` → `sCollision`). Physics bodies (grenades, debris, ragdolls) need the area Havok world.

**Test history:**
1. Scenery only: loads, no crash, but out of view from the 1-08 spawn.
2. Reduced script list: crash in 1-08's area update (it frees objects it expects from its own list).
3. 1-08's own list with LP1 entries swapped: works.
4. Chris walked into 1-08's zone 0 ("area jump to 14"): aCampaignResult → aArea_1_14 → fatal `CreateInputLayout`. Fixed by moving the zones away (`AreaHit_off`). The global `a601_00` fallback redirect was removed, because 1-14 uses the same map.
5. Havok world: grenades work.

**Current table:** `LPC.ini [LP1Test] Redirect=lpc\redirect_walk_keep_notrig_hk_visible.txt`.

**Dev tools:** `LPC.ini [Dev] Enabled=1`.
- **F5:** fly (W/S along the view, A/D strafe, Space up, Ctrl down, Shift ×4).
- **F6:** speed ×1/×2/×4/×8. Without fly, it scales walking.
- Implemented in `dll\src\dev.cpp`, inside the camera update hook.

**Partner AI: works.** Permafrost's LNV generator (`lp1-port\lp1_lnv.py`): 1-08's nav mesh round-trips byte-identical, and s112's mesh (2,332 polygons, 50° slope limit) is generated from the walk collision. Chris confirmed in game (2026-10-30 ~20:30) that the partner follows him. Table: `redirect_walk_keep_notrig_hk_nav_visible.txt`. Built in about 25 minutes against a 2–3 day estimate.

**Sky, fog and lighting: work** (Whiteout, `lp1-port\env_mod.py`). Table: `redirect_env_full.txt`.
- LP1 s112's fog, sun, hemisphere light and shadow direction (frame 60 of LP1's mission-50 env schedulers) are written into 1-08's Light/Filter schedulers, and the blizzard emitters are removed from Effect.
- In game (20:45): all three `rScheduler … lpc\s112\env\… ok`, no crash.
- The cave reads as LP1: dark blue fog, cool even light, no blowing snow. Characters are not washed out; `--light-scale` was not needed.
- Not yet chosen: the no-sky variant (`redirect_env_full_nosky.txt`).

**Open:**
- **The 1-14 crash** (fatal `CreateInputLayout` after clearing 1-08) is unexplained. The global `a601_00` line is gone, but nothing redirected loaded in 1-14. Settle it with a three-way test: clear 1-08 with no redirect, with the walk-only table, and with the full table. Suspect: s112 resources leaked by the 0x80 → 0x01 load path.
- **s112 lighting leftovers:** LP1's point lights (`s112obj`), the extra hemisphere light (`s112scr08`), the per-zone particle colours (needs a SceneBox writer), and LP1's snow/steam effects (needs an effect converter).
- **Nav mesh reach:** only the main cave route is linked. The upper and lower levels connect only through steeper triangles (60° would link more). Enemy route graph (mType 30) and cover data (mType 31) are still 1-08's.
- **1-08's enemies and objects** still appear at LP2 positions. LP1's own enemies, objects and mission script are not converted yet.
- **Sky, fog and lighting setup** are still the prologue's.
- **Scene scope for redirects:** the DLL should apply LP1 tables only in the borrowed area (`RedirectScene=`). Also check whether the cache-only (0x80) → load path adds a reference without releasing it (Whiteout's leak theory).
- **The other 36 stages:** Whiteout estimates 2–3 weeks (more material types and vertex formats).
- **Repo fix:** our DLL headers (`lpc.h`, `rebuild.h`, `types.h`) were ignored by `*.h` and never committed. Now tracked.
