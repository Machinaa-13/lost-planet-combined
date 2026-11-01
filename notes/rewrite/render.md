# Full rewrite: rendering (Prism, 2026-11-01)

Teammate Prism, one of four on the full-rewrite sizing. Scope: `sRender` and the DX11 backend, draw pipeline, shaders (MFX / SPK, LP1 BFX), textures, models, skinning, lighting, shadows, sky/fog, post-processing, effects, cutscene render side, the Scaleform render hookup, DX11 extras.
Method: sizing from `function_map.csv` + `calls.csv` + `class_layouts.csv`, 59 functions decompiled in my private Ghidra copy (`ghidra-copies\prism`, read-only), every LP2 DX11 shader archive scanned read-only. Scripts and decompiles: `work\scratch\rewrite\prism\` (git-ignored). The game was not started. D:\Steam was not touched.

## Summary (5 lines)

1. **Rendering is ~1.52 MB / ~2,560 functions of LP2 game code** (1.43 MB tagged or render-class code, plus ~0.09 MB of untagged backend code); **1.31 MB is real logic** once reflection lists and stubs are removed. Effects are the biggest single block (0.62 MB, 46 element types), then post filters (0.15 MB, 44 filter classes).
2. **The "4.5 MB sRender state" is mostly two 2 MB draw-command buffers.** MT's design is simple: game objects write draw state into `cDraw` (101 KB state block), commands go into a double buffer, and a render thread replays ~10 opcodes into D3D11. The backend itself (device, executor, resource wrappers) is only ~0.13 MB.
3. **Shaders can be reused, not rewritten:** 315 SPK packages hold **66,228 unique SM 5.0 DXBC blobs** (64,227 PS, 1,966 VS, 29 DS, 6 HS; plus 5 compute shaders) with full reflection, and no runtime compiler. They run unchanged on D3D11 and D3D12, and translate to Vulkan through DXVK's DXBC→SPIR-V. New looks (LP1 filters, new features) need our own HLSL.
4. **Reproducing LP2's DX11 look on a modern API is a port on the GPU side and a structural rewrite on the CPU side.** The API layer is cheap; owning MT's ~1.3 MB of render logic (materials, lights, shadows, filters, effects) is the real cost, and it is needed for a standalone exe whatever the API.
5. **Estimate: ~1,230 / 1,940 / 3,030 h (low / likely / high)** for a standalone renderer for both games, plus ~15–30 visual-parity sessions with Chris. The cheap intermediate step is a new backend inside the hybrid (replace the render-thread executor, ~150–280 h). DXVK as a drop-in `d3d11.dll` would give Vulkan for 0 h of code (untested).

## 1. Sizing

### Code

Method: `subsystem = Rendering` (minus 10 mis-tagged AI/config classes such as `cPositionFilter*`), plus 47 untagged render classes (`uModel`, `uBaseModel`, `uPlanetModel`, `uScr`, `uModelSky`, `sScene`, `sPrimitive`, occluders, culling box, `uMovie`, soft bodies, `rSceneBox2`…). Unnamed functions are assigned to a family through their callers (`attrib.py`). "Props" = slot-3 `createProperty` reflection lists (data, nearly free in a rewrite, because `class_fields.csv` already has them). Effective = what has to be written as logic.

| Family | Functions | Bytes | Props | Effective | Main classes |
|---|---|---|---|---|---|
| Effects / particles | 823 | 670 KB | 44 KB | **621 KB** | `uEffect` (46 element types), `uProjectionEffect`, `uEffect2D`, `uSimpleEffect`, `uPlanetEffectVFR` + `sPlanetEffectVFR` (weather), emitters, providers, `sGpuParticle`, laser sight, tentacle, boids |
| Post filters | 287 | 183 KB | 32 KB | **147 KB** | 44 classes: colour correct (34 KB, of which one 27 KB corrector switch `0x00472340`), godray, bokeh, SSAO, DOF, image plane, tone map control, outline, radial / multi / motion blur, TV noise, haze, fish eye… |
| Models / scene / culling | 263 | 127 KB | 23 KB | **101 KB** | `uModel` (part is joint pose / IK math, see §7), `uPlanetModel`, `rModel`, `sScene`, `uScr`, `uModelSky`, `rOccluder` / `sOccluder`, `sCullingBox`, event models |
| Shadows | 138 | 93 KB | 8 KB | **83 KB** | 15 classes: cascaded light-space, spot, point, uniform, projection, shadow regions, event shadows |
| Shaders / materials / textures | 191 | 72 KB | 18 KB | **51 KB** | `cMaterial`, `cMaterialStandard`, `cLP2Material`, `uMaterialControl`, `rTexture`, `rShaderPackage`, `rShader2`, `sShader2`, texture blend, projection texture, opt camo |
| Lights / fog | 133 | 64 KB | 13 KB | **49 KB** | 22 classes: infinite (sun), hemisphere, ambient, back, point / spot / capsule / cuboid, 4 cube-map lights, sonar, light shaft, light-scattering fog, fog, colour fog |
| Grass / wind | 168 | 55 KB | 11 KB | **42 KB** | `rGrass`, `uGrass`, 8 wind classes |
| Water / wave particles | 24 | 50 KB | 9 KB | **41 KB** | `uWater` (one 10 KB function with water shadow), `cWaveParticle` (DX11 compute) |
| Backend (sRender, nDraw) | 133 (+~190 untagged) | 36 KB (+~90 KB) | 7 KB | **~116 KB** | `sRender`, `cDraw`, `nDraw::*` wrappers, the executor, device init, display modes |
| Soft body / cloth | 30 | 25 KB | 6 KB | **18 KB** | `uSimSoftBody` (DX11 soft body), `uPlanetSoftBody`, `cClothSim` |
| Immediate primitives | 45 | 15 KB | 4 KB | **10 KB** | `sPrimitive`, `cPrim*` (debug lines, HUD primitives) |
| Movie | 27 | 5 KB | 3 KB | **2 KB** | `uMovie`, `rMovie*` (WMV) |
| Misc | 108 | 36 KB | 3 KB | **32 KB** | `rDeformWeightMap`, shader work objects, draw view info |
| **Total** | **~2,560** | **~1.52 MB** | **0.18 MB** | **~1.31 MB** | ~265 classes |

Uncertainty: about ±15 %. Render code may still hide among the 12,947 untagged functions, and the effect/animation border is fuzzy. For scale: all LP2 game code is 12.3 MB, so rendering is ~12 % of it.

### State

`class_layouts.csv`: `sRender` is 4,570,984 bytes. The decompiles show what it holds (`sRender::sRender` `0x00493B10`, `sRender::vfunc_06` `0x0049A5B0`):
- `mDraw` (`cDraw`, 101,232 bytes) at +0x414: the draw-state block (per-parameter slots, dirty bits, linear allocator for constant blocks).
- **Two 2 MB draw buffers** at `mDraw + 0x18B78 + i × 0x200000`, which is +0x18F8C to +0x418F8C: 4.19 MB of the 4.47 MB "unknown".
- About 0.25 MB of tables: a deferred-release list (+0x419090, up to 2,816 entries), the buffer list (+0x457B4C), and temporary VB/IB pools.

`sShader2` (236 KB) is the shader table: one 8-byte entry per shader object, 12-bit IDs. **None of this is complex hidden state.** It is buffers plus tables, so a rewrite does not have to mirror 4.5 MB of unknown fields.

### Data the renderer must read

From `arc_types.py` over the test install's `nativePC` (2,303 archives) and `source-files\LP1` (59 archives; only part of LP1):

| Resource | LP2 unique files | LP1 unique files (partial copy) |
|---|---|---|
| `rTexture` .tex | 22,385 (9.8 GB with duplicates) | 9,441 |
| `rModel` .mod | 2,223 (1.7 GB) | 478 (v0x99) |
| `rEffectList` .efl | **3,655** (251 MB) | (LP1 uses `rEffectSetDataList` .esl: **1,336**, + 20 .efa, 59 .efs) |
| `rEffectProvider` .epv / `rEffect2D` .e2d / `rEffectAnim` .ean / `rEffectStrip` .efs | 527 / 176 / 58 / 72 | |
| `rScheduler` .sdl (env, filter, light keys) | 1,277 | 490 |
| `rSceneBox2` / `rOccluder` / `rMaterialSkipList` / `rGrass` / `rGrassWind` / `rWaterBoundary` / `rTexDetailEdit` | 69 / 167 / 122 / 18 / 21 / 26 / 177 | |
| `rRenderTargetTexture` .rtex | 98 | 10 |
| `rShaderPackage` .spkg (`sa\DX11`) | **315 packages, 66,228 unique DXBC** | LP1: `system\shader10.arc` (BFX, SM 4), not counted (no copy in `source-files`) |
| MFX (`KazShader11\Lp2Shader_11.mfx`) | 1 file, 858 KB, 1,954 entries, 3,714 strings | |
| Compute shaders (`system\cs\shader.cs`) | 5 (wave particles: CSCopy, CSUpdate, CSGenerate…) | |
| Movies | 2 WMV | |

## 2. What I looked at (59 functions decompiled)

Batches: `cmds1.txt` (43 functions), `cmds2.txt` (16 functions), `cmds3.txt` (imports). Outputs are `out1.txt`–`out3.txt`, ~0.8 MB of decompiled text, scratch only.

| Address | Function | Finding | Difficulty to rewrite |
|---|---|---|---|
| `0x00493550` | device init | `D3D11CreateDeviceAndSwapChain`, **feature level ≥ 11.0 required** (`< 0xB000` → fatal); one immediate context; reads Config.ini (GRAPHICS / DISPLAY / VSYNC / Stereo); `MakeWindowAssociation`; display-mode enumeration (`0x00495B40`) | easy |
| `0x00493B10` | `sRender::sRender` | sets up `cDraw`, the two draw buffers, a **render thread** (`0x0049A010`) with two events, 3 temporary VB/IB rings, `mDefferedRendering`, `mParallelTrans`, `mConnectDrawCall`, `mSRGBEnable` | easy |
| `0x0049A5B0` | `sRender::vfunc_06` | per-frame build: shader frame begin, scene → units draw (`sUnit` slot 14) → camera; passes named **"Common", "Overlay", "SysMenu"**; temp-buffer budgets, 0x20000 reserves | easy–medium |
| `0x0049A010` | render thread | waits for the frame, then deferred path (`0x00498B10`) or immediate path (`0x00499660`), with performance counters | easy |
| `0x00499660` | **command executor** | walks priority-sorted ranges of 8-byte records; **switch over ~10 opcodes** (0 Draw, 1 DrawIndexed with draw-call merging, 2–9 state/RT/clear…); lazy state appliers `0x004977E0` / `0x00497B30` / `0x00497CD0` / `0x00497DB0` | medium (small, central) |
| `0x00494FE0` | context reset | unbinds all stages (`isDeviceContextSafeSection()` thread check) | easy |
| `0x00462BB0`, `0x00771830`–`0x00771DF0`, `0x0074BED0`, `0x0074DD40`, `0x0074E260` | `nDraw` wrappers | thin D3D11 wrappers (texture 1D/2D/3D, SRV, RTV, DSV, buffers, depth / raster / sampler / blend states, queries, external swap chain); assert strings name every D3D call | easy |
| `0x006722B0` | input layout | builds `D3D11_INPUT_ELEMENT_DESC` from the MFX IA table (by 12-bit ID), then `CreateInputLayout` against the shader blob | easy |
| `0x00671A40` | constant buffers | one `ID3D11Buffer` per MFX cbuffer; output-encode fragments `FOutputEncodeRGBI / RGBE / RCRGB / Depth24` | easy |
| `0x006DD9E0` | `rShaderPackage::vfunc_09` (load) | **`SPK\0`**, version check against the MFX hash (`sShader2+0x34040`), pointer fix-ups, a 0x1000-bucket permutation table (+0x2C…+0x4028), `CreateVertexShader` / `CreatePixelShader` / HS / DS direct from the blobs | medium (format) |
| `0x00670460`, `0x00671070`, `0x006716D0` | shader reflection / key | **`D3DReflect` on every blob** to map cbuffers and textures to MFX parameter IDs; flags shaders that write `SV_DEPTH` or use `discard`; logs missing permutations as `[SHADER_DX11_KEY]:…`; "Shader object id conflict" | medium |
| imports | | only `D3DReflect` and `D3DDisassemble` from `d3dcompiler_42.dll`. **No `D3DCompile`: no runtime shader compiler** | — |
| `0x0066FE70` | `sShader2::vfunc_06` | loads `sa\%s\package` / `sc\%s\package` per area | easy |
| `0x0066CD20` | graphics options | "DX11 Shadow", "Tessellation", "HIGHEST", `ObjectTessellationFactorCoef`, `SwingTessellationFactorCoef`, "DX11 Soft Body Sim", `EnableWaveParticle` (OpenAutomate benchmark glue next to it) | easy |
| `0x0053F930` | `cMaterialStandard::vfunc_06` (5.4 KB) | material flag bitfields (`+0xA0` nibbles) → **fragment IDs written into `cDraw` slots** (e.g. `0xAF5E5497`, `0x1CA7E495`), textures into slots tagged with a 12-bit ID, dirty bits at `cDraw+0x124`, constant blocks from the frame allocator; CRC of the constant block for change detection | medium (many cases, all table-like) |
| `0x00542A30`, `0x00FC1780` | `cMaterial::vfunc_06`, `cLP2Material::vfunc_06` | same pattern, base and LP2-specific | medium |
| `0x004ECC30`, `0x004EAE60` | `uModel::vfunc_15` (8.7 KB), `vfunc_14` (4.9 KB) | **joint world matrices and joint-constraint types** (0x03…0x33: look-at, IK, waist adjust). Inlined matrix math, so big in bytes but small in a rewrite. Belongs with animation | easy (math) |
| `0x008C23D0` | `uPlanetModel::vfunc_15` (8.8 KB) | same, planet-specific joints | easy (math) |
| `0x00545F20`, `0x00544870` | `rModel` / `rTexture` load | in-place load with pointer fix-ups, then vertex/index buffer and texture creation | easy (formats already decoded by our converters) |
| `0x0047B9D0` | `uBloomFilter::vfunc_09` | typical filter: fill a constant block (colour, threshold), technique ID `0x236FC781`, bind RTs, full-screen quads (`0x00464130`) | easy |
| `0x0047D640` | `uToneMapControl::vfunc_06` | exposure / adaptation curve | easy–medium |
| `0x00478FE0` (+ `0x00472340` 27 KB) | `uColorCorrectFilter::vfunc_06` | per-corrector-type matrices (contrast, saturation, curves…), one big switch | medium (long, mechanical) |
| `0x00464910` | `uDOFFilter::vfunc_09` (9 KB) | multi-pass DOF | medium |
| `0x0046E1C0` | `uMotionBlurFilter::vfunc_09` (4.6 KB) | velocity-buffer motion blur | medium |
| `0x0055CA40`, `0x005585A0`, `0x005603A0` | `uLightSpaceShadow::vfunc_18` (14 KB) + helpers | **cascaded shadow maps** (3–4 splits via `mThreshold0/1`, `mSmoothCascade`, `mAdjustNearPlane`), receive-shader fragment selection, frustum fitting | medium–hard (must match split math and bias) |
| `0x00489CF0` | scene pass setup | light / shadow pre-passes, `mPerPixelShadow`, clears, RT chain | medium |
| `0x0048E8F0` | view setup (18.5 KB, 19 callers) | view / projection / inverse / frustum constant blocks, all inlined 4×4 math | easy (math) |
| `0x005B1E20` | `uEffect::vfunc_09` | **switch over 46 effect element types** (0x00–0x2E+), each a 1.5–12 KB updater (`0x005F7840`…`0x0061CE40`) | **hard by volume** |
| `0x005FAC00` | one element updater (11.9 KB) | particle spawn / integrate / write vertices into temp VB; many parameter curves | medium each, ×46 |
| `0x005B62A0` | `uEffect::vfunc_44` (10.8 KB) | effect instance setup from EFL | medium |
| `0x0054FF60`, `0x0067A8F0` | `sEffect::vfunc_05`, `sGpuParticle::vfunc_09` | effect manager tick; GPU particle VB/IB contexts | easy |
| `0x00536C70`, `0x00531B20` | hemisphere / infinite light | small: push colours and directions into slots | easy |
| `0x006B5DA0` | `uModelSky::vfunc_09` | sky dome with base map, pass mask | easy |
| `0x005978C0`, `0x005980E0` | `sScene` | scene list, per-pixel-shadow switch | easy |
| `0x00675740` | `sPrimitive::vfunc_19` | immediate-mode primitive batching | easy |
| `0x006C5590` | water (10 KB) | water surface, mask, ripple, water shadow | medium |
| `0x00722FE0` | `cWaveParticle::vfunc_05` | DX11 compute wave particles (structured buffers + UAV) | medium |
| `0x0067F2F0` | `rEffectTessellation` | tessellated effect meshes | easy |
| `0x00554460` | `uMovie::vfunc_09` | movie texture update | easy |

**How MT renders, in one paragraph.** Every drawable (model, scenery, light, shadow, filter, effect) writes into a `cDraw` context. It writes:
- a **fragment ID** per shader-graph slot: the hash of a technique or fragment variant chosen from material flags;
- **constant blocks** taken from a per-frame linear allocator;
- **texture handles** into slots identified by 12-bit MFX parameter IDs;
- **dirty bits**.

Draw calls go into a 2 MB command buffer, sorted by priority/pass. The render thread replays them. For each draw it looks up the precompiled permutation in the area's SPK package (key = technique + slot fragment IDs, which is what `[SHADER_DX11_KEY]` prints), applies state lazily and calls `Draw` / `DrawIndexed`.

Two consequences:
- Faithful output depends on reproducing **which fragment IDs each material, light and filter picks** and **what goes into each constant block**. Each case is simple; there are many of them.
- The D3D11 backend is a thin, replaceable layer.

## 3. Shader verdict: reuse the DXBC (port), write HLSL only for new looks

Facts (`sa_scan.py`, `sa_scan2.py`, `dxbc_sample.py`):
- 315 SPK packages (`sa\DX11\package.arc` + one per area / flow / unit set), 3.4 GB unpacked, **393,765 DXBC blobs, 66,228 unique (644 MB)**.
- All **SM 5.0**: 64,227 PS, 1,966 VS, 29 DS, 6 HS, plus 5 CS (cs_5_0) in `system\cs\shader.cs`. No GS.
- **Not stripped**: every unique blob has RDEF + ISGN + OSGN + SHEX + STAT. Cbuffer names are readable: `CBMaterial`, `CBAmbient`, `CBDynamicLighting`, `CBHDRFactor`, `CBFog`, `CBFinalCombiner`, `CBSkinning`, `CBShadowReceive`, `CBLightScattering`, `CBLP2MaterialParamDefault`…
- Sample of 4,000 blobs (Area_1_08): PS median 143 instructions, p90 198, max 301; at most 9 textures and 12 cbuffers per shader. Comfortable within D3D11/12 limits.
- The MFX holds the graph: 234 input layouts, 743 `F*` fragments, 68 VS / 122 PS / 14 HS / 6 DS entry names (e.g. `PS_MaterialSkin`, `PS_BloomGather`, `HS_MaterialPN`, `DS_MaterialDM`, `VS_Water`, `VS_GpuParticle`). It holds **no HLSL source**.
- The game ships no compiler, so **the SPK packages are the complete set of shaders the game can ever use**.

| Target | How | Work |
|---|---|---|
| D3D11 (32- or 64-bit) | create the shaders directly from the blobs, as the game does | 0 h beyond the loader |
| D3D12 | D3D12 accepts SM 5.0 DXBC. One root signature: b0–b13, t0–t15, s0–s15, built from RDEF. Optional DXBC→DXIL with `dxilconv` (DirectXShaderCompiler) if we ever want SM 6 | small |
| Vulkan | DXVK's DXBC→SPIR-V compiler (zlib licence), the one that already runs this generation of DX11 games; or vkd3d-shader (LGPL). Translate on first use, keep a local disk cache (66 K shaders) | medium (integration + cache) |

**Verdict:** the LP2 look is **reusable as bytecode on every target.** The shaders are read from each player's own install at run time and never redistributed, the same rule as all other content. What can't be reused:
- **New permutations:** any material combination LP2 never shipped (some LP1 material features, new effects, HD options) needs our own HLSL. RDEF names + `D3DDisassemble` give a readable reference for writing it.
- **LP1's BFX** (SM 4, `system\shader10.arc`, read in place by Lumen in `lp1-look.md`). It is reusable the same way, but needs a second, older shader runtime (`sShader::TechniqueDesc`…). Cheaper: keep converting LP1 content to LP2 materials, and write the handful of LP1-only filters ourselves (§5).

**Rewriting all shaders instead** (own HLSL for ~200 entry points and 743 fragments, own permutation system) would add **~200 / 350 / 550 h** and loses bit-exactness. Do it later and selectively, not as the base.

## 4. What a new renderer must reproduce

**LP2 content, faithfully:**
- MOD v0xC5 / TEX / material records, plus the material-flag → fragment-ID tables.
- Skinning: `CBSkinning`, `IASkinBridge1wt/2wt…`, `mSkinningBorder` between CPU and GPU skinning; swing / grass vertex animation.
- Lights: sun, hemisphere, ambient, back, point / spot / capsule / cuboid, cube-map lights with SH blocks.
- Lightmaps.
- Cascaded and local shadows.
- Fog, colour fog, light scattering, light shafts.
- Sky domes.
- Water and ripples.
- 44 post filters with their scheduler keyframes. Tone mapping is `uToneMapControl`: HDR factor and adaptation.
- The effect system: 46 element types, EFL / EPV / E2D / EAN / EFS.
- Weather VFR.
- Grass and wind.
- Occlusion culling (`rOccluder`).
- DX11 extras: PN / displacement / "WS" tessellation, soft body, compute wave particles.
- Render-to-texture for Flash and cockpit, and WMV movies.

**LP1 content:**
- Already converted offline into LP2 formats (scenery MOD, TEX, environment schedulers; job 05/06). In a standalone engine this stays the route: one renderer, LP1 data converted.
- What LP2's renderer **doesn't have** for LP1, from LP1's class list (`structure\lp1\dti.csv`):
  - `uLevelCorrectFilter` and `uToneMapFilter` (Reinhard with middle grey)
  - `uHSVFilter`, `uContrastFilter`, `uToneCurveFilter`, `uColorSpaceFilter`, `uThermographFilter`
  - `uGridEnvLight` / `rGridEnvLight`
  - LP1's AO-lightmap multiply (`_OM`)
  - LP1's effect format (`rEffectSetDataList` .esl + .efa)
- Lumen's look report shows LP1's look gaps are parameter- and filter-level, so these are small own-HLSL additions. LP1 effects are not small (§5, risk 2).

**Engine-generic vs content-specific** (by effective bytes):

| Kind | Share | What |
|---|---|---|
| Engine-generic MT (in RE5, LP2, DMC4-era MT 1.x) | ~75 % (~0.98 MB) | backend, `cDraw`, shader runtime, materials, lights, shadows, standard filters (bloom, DOF, motion blur, tone map, colour correct, blur family, SSAO, godray), base effect system (`uEffect`, `uEffect2D`, emitters), grass, water, prims |
| LP2-specific | ~25 % (~0.33 MB) | `uPlanet*` effects (VFR weather, laser sight, tentacle, freeze crush, field), `cLP2Material`, `uPlanetColorCorrectFilter` / respawn / synchro filters, `uPlanetSpShaderModel`, ground-ship shadows, outline filters (target highlight) |

In a rewrite, the generic part is written once and fed by data. Its cost scales with code, not content. The content (3,655 EFL, 22 K textures, 66 K shaders) is data and costs nothing per file, except effect visual QA.

## 5. Estimate per sub-area

**Pace assumption:**
- Behaviour-faithful reimplementation of branchy logic at the measured **1–1.5 KB of x86 per hour** (`rebuild-loop.md`).
- Inlined-math code (view setup, joint matrices, colour matrices) at ~2–3 KB/h, because it compresses heavily.
- Format work (MFX, SPK, EFL) in hours to a day, per the pace rule.
- The API backend as new design work, not a port.
- Verification by frame comparison against the running original (the harness item below), not shadow mode: two renderers never match bit for bit through a different API, so "same within a tolerance at a fixed camera" is the bar.

| # | Sub-area | Evidence | Low | Likely | High |
|---|---|---|---|---|---|
| 1 | RHI + D3D11 backend, 64-bit, device / swap chain / resources / render thread / temp-buffer rings | ~0.12 MB backend; ~10-opcode executor; `nDraw` thin wrappers | 40 | 60 | 90 |
| 2 | Second backend: D3D12 or Vulkan (NVRHI-style abstraction, root signature / descriptor layout from RDEF, DXBC→SPIR-V cache for Vulkan) | §3 | 60 | 100 | 160 |
| 3 | Shader runtime: MFX parser (1,954 entries), SPK loader (`SPK\0`, 0x1000 buckets, fix-ups), permutation key, reflection binding, input layouts, override table for our HLSL | `0x006DD9E0`, `0x00670460`, `0x00671070`, `0x006722B0` | 50 | 80 | 130 |
| 4 | Draw-state model (`cDraw` equivalent): slots, fragment IDs, dirty bits, frame allocator, pass list "Common / Overlay / SysMenu", priorities, view setup | ~80 KB around `0x00489000`–`0x0049D000` | 40 | 70 | 110 |
| 5 | Scene, models, textures, culling, occluders, sky, scenery (`uScr`), event models | 101 KB effective (minus ~20 KB pose math) | 70 | 110 | 170 |
| 6 | Materials and skinning (flag → fragment tables, material control, texture blend, projection texture, opt camo, freeze) | 51 KB; `0x0053F930` | 45 | 75 | 120 |
| 7 | Lighting, fog, light scattering, light shafts, cube-map / SH lights | 49 KB, 22 classes | 35 | 55 | 90 |
| 8 | Shadows (cascades, spot, point, uniform, projection, regions, event) | 83 KB; `0x0055CA40` 14 KB | 45 | 70 | 110 |
| 9 | Post filters (44 classes, shaders reused) | 147 KB | 90 | 130 | 190 |
| 10 | **LP2 effect system** (46 element types, instances, emitters, providers, 2D effects, strips, VFR weather, GPU particles) + EFL / EPV / E2D / EAN / EFS decode | 621 KB; `0x005B1E20` switch | 350 | 500 | 700 |
| 11 | **LP1 effects** (ESL / EFA): convert to EFL, or a second small runtime, + per-effect QA | 1,336 ESL files; LP1 `uEffect`, `rEffectSetDataList` | 60 | 120 | 220 |
| 12 | Grass and wind | 42 KB | 25 | 40 | 60 |
| 13 | Water + compute wave particles | 41 KB, 5 CS | 25 | 40 | 65 |
| 14 | Soft body + cloth (DX11 options) | 18 KB | 15 | 25 | 40 |
| 15 | Tessellation pipeline (PN / DM / WS; shaders reused) | 6 HS, 29 DS | 10 | 20 | 35 |
| 16 | Immediate primitives (debug, HUD lines) | 10 KB | 8 | 12 | 20 |
| 17 | Movie playback (WMV via Media Foundation) | 2 WMV | 6 | 10 | 16 |
| 18 | UI render hookup: render-to-texture, 2D batching, font atlas, cockpit depth (UI itself is another teammate's) | `uFlash` TextureRend, `cGFxFontCache*`, `DEPTH3D_COCKPIT` | 10 | 20 | 35 |
| 19 | Cutscene render side: event cameras → view, aspect / letterbox fallback, event shadow / blur filters | event classes counted in 8 / 9; `rCameraList` 136 files | 10 | 20 | 40 |
| 20 | LP1 look layer: 7 LP1-only filters as own HLSL, grid env light, AO lightmap term, LP1 bloom / exposure | `lp1-look.md`, LP1 DTI list | 30 | 50 | 90 |
| 21 | LP1 skinned models (MOD v0x99 characters / enemies) in the converter | `lp1_mod.py` covers scenery | 15 | 30 | 60 |
| 22 | Verification harness: DLL capture in the original (`cDraw` slots + permutation key per draw, RenderDoc frames), replay into the new renderer, image diff per pass | the original logs keys itself (`[SHADER_DX11_KEY]`) | 30 | 50 | 80 |
| | Subtotal | | 1,069 | 1,687 | 2,631 |
| | Integration, performance, threading, debugging (+15 %) | | 160 | 253 | 395 |
| | **Total** | | **~1,230 h** | **~1,940 h** | **~3,030 h** |
| | Visual parity sessions with Chris (both games, effects, cutscenes) | | 15 | 20 | 30 sessions |

**Reading the numbers:**
- Rows 3–10 and 12–19 are the "own LP2's renderer" core: **~1,340 h likely for ~1.31 MB**, close to 1 KB/h. That's the conservative end of the measured pace. Job 05/06 actuals suggest real speed may be higher.
- Effects are a third of the total. They are the one place where the pace number dominates and visual QA is long-tail.
- **Without the second API** (ship D3D11 64-bit, use DXVK-native for Vulkan/Linux): subtract row 2, about −100 h.
- **If all shaders are rewritten instead of reused:** +200 / 350 / 550 h.

### Cheaper intermediate milestones (hybrid, exe still present)

| Milestone | What | Hours | Gain |
|---|---|---|---|
| A. DXVK drop-in | DXVK `d3d11.dll` + `dxgi.dll` beside the exe; our Present hook must hook DXVK's swap chain; GFWL/xlive untouched | 2–8 (testing only) | Vulkan backend for free; Linux/Deck path. **Untested** with our DLL and with Scaleform |
| B. Own backend inside the hybrid | replace the render-thread executor (`0x00499660` / `0x00498B10`) and the `nDraw` creation wrappers with our RHI (D3D12/Vulkan), consuming Capcom's own command stream; Scaleform's own D3D11 renderer needs D3D11On12 or interop | 150 / 200 / 280 | "new renderer API" in V2 without owning scene code; the first rows (1–4) of the full plan, reused |
| C. Then own producers class by class | filters, lights, shadows, materials, effects, swapped one at a time behind `[Rebuild]` with frame-diff verification | rest of the table | the incremental path to standalone, same method as `rebuild-loop.md` |

## 6. Recommended architecture

1. **RHI:** NVRHI (MIT; D3D11 / D3D12 / Vulkan; takes DXBC for D3D and SPIR-V for Vulkan; binding layouts by register slot, which matches MT's model) or an own thin D3D11-shaped layer. bgfx is a poor fit: it wants its own shader format, which defeats DXBC reuse. Diligent works but its binding model fights raw register layouts. Allocators: D3D12MA / VMA. Start on **D3D11 64-bit**, the closest to the original, so differences are logic and not API. Then D3D12/Vulkan on the same RHI.
2. **MT-compatible draw-state layer:** slots keyed by MFX parameter ID, fragment IDs, dirty tracking, per-frame constant allocator, render-state cache, priority-sorted command list consumed by a render thread. Keeping the MT contract lets every scene-side module be written and verified against captures from the original.
3. **Shader runtime:** MFX + SPK loader, permutation lookup, reflection binding. Add an **override table** so any technique or permutation can be replaced by our own HLSL: LP1 look, fixes, HD features.
4. **Scene-side modules** as clean C++ mirroring the MT classes (models, materials, lights, shadows, filters, effects), parameterised by the same resources and scheduler keys (`sdl`, `epv`, `efl`, `sbl`). Reflection lists come from `class_fields.csv` (generated, not hand-written).
5. **LP1 through conversion:** content converted offline into LP2 formats (as today), plus a small set of LP1-only filters and terms in own HLSL. LP1 effects: converter first, second runtime only if the converter can't hold up.
6. **Verification:** capture from the running original via our DLL (slot values and permutation keys per draw, RenderDoc frames at fixed cameras), replay in the new renderer, diff per pass. This replaces most of Chris's look-checking with automatic diffs; he is needed for effects and "feel".

Open-source help: DXVK (DXBC→SPIR-V, or a full D3D11→Vulkan drop-in), vkd3d-proton / vkd3d-shader, `dxilconv` (DXBC→DXIL), NVRHI, D3D12MA / VMA, Media Foundation (WMV), RenderDoc / PIX (reference captures), Dear ImGui (already ours). **Nothing off the shelf plays MT effects:** the effect system is ours to write.

## 7. Risks

1. **Permutation key fidelity.** If our fragment-ID choice differs in one slot, the SPK lookup misses or picks the wrong shader.
   - Mitigation: the original logs the key format; capture keys per draw from the running game and compare.
2. **Effects volume.** 46 element types, 3,655 LP2 effect files with long-tail parameter use, plus LP1's different format (1,336 ESL). This is the biggest schedule risk and the biggest QA load. CLAUDE.md already lists LP1 effects as open in the hybrid.
3. **Visual parity for both games.**
   - LP2: tone-map adaptation, cascade split math and shadow bias, and colour-correct order are where small numeric differences become visible.
   - LP1: needs filters LP2 doesn't have (§4); Lumen's A/B captures for LP1's look are still pending.
4. **Missing permutations.** The SPK set is closed (no compiler). Any new material combination for LP1 or a new option needs our HLSL, which has to match the reused shaders' look at the seams.
5. **Cutscenes.** In-engine `uEventModel` / event filters / event shadows plus cameras. Full-width 32:9 with fallback is a camera-side feature; event-only filter paths need their own captures.
6. **64-bit.** The resource formats are loaded in place with 32-bit pointer fix-ups (`rShaderPackage`, `rModel`, `rTexture` loaders). A 64-bit engine has to parse them properly instead. Moderate format work, already done for MOD/TEX in our converters.
7. **Scope fuzz.**
   - Render code may still hide in untagged functions (±15 %).
   - The animation border: joint pose / IK (~20 KB in `uModel` / `uPlanetModel`) is counted here but belongs to animation. Skinning matrices are counted here; the motion system is not.
   - Scaleform's own D3D11 renderer (in the 0.61 MB library bucket) is not counted: it leaves with Scaleform.
8. **DX11-only extras** (tessellation, soft body, wave particles) are optional quality features; LP2's DX9 exe runs without them. They can slip to after first light without blocking play.
9. **Data rule.** DXBC, MFX and SPK are Capcom data, loaded from the player's install, never in git and never redistributed. Translated-shader caches stay local, like the existing `lpc\` outputs.
10. **Not checked here:**
    - LP1's BFX shader count (no copy in `source-files\LP1`; copy `system\shader10.arc` from Steam with copy, not drag, if it's needed).
    - LP1's effect code size.
    - The deferred executor `0x00498B10`.
    - The `0x00498DA0` / `0x00497DB0` state appliers in detail.

## 8. Files

Scratch (git-ignored): `work\scratch\rewrite\prism\`
- `size.py`, `attrib.py`, `attrib_ns.py`: render sizing and family attribution.
- `sa_scan.py`, `sa_scan2.py`, `sa_packages.txt`: SPK / DXBC census.
- `dxbc_sample.py`, `sample_ps.txt`: disassembly sample.
- `mfx11_strings.txt`: MFX string table.
- `arc_types.py`, `arc_types_lp1.py`, `lp2_arc_types.txt`, `lp1_arc_types.txt`: resource census.
- `effect_types.txt`: the 46 effect element updaters.
- `cmds1-3.txt`, `out1-3.txt`: Ghidra commands and decompiles.
