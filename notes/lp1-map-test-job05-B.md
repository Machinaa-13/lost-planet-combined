# LP1 map in LP2: visible scenery (track B, job 05)

Date: 2026-10-30. Section for the main session to merge into `notes\lp1-map-test.md` ("Job 05").
Tools: `work\lp1-port\lp1_mod.py` (MOD v0xC5 reader/writer, LP1 → LP2 converter, self-test) and `work\lp1-port\stage_mod.py` (stages the model, the Scr scheduler, helper textures, lightmaps and redirect tables). Python 3 stdlib only.
Copied from Steam with `Copy-Item` (copy only) into `source-files\LP2\`: `nativePC\arcLp2Xml\autoArc\aArea_1_08_scr.arc`, `sa\DX11\Lost2\Game\Episode_1\Area_1_08\package.arc`, `arcXmlTmpPC\aArea_1_08.arc`. Archives were read in memory with `mtlib.Arc`; scratch extracts are in `work\scratch\lp1port-B\`, which is outside git.
No Ghidra was used. The main session decompiled `0x00544870` and `0x00545F20` on request. Everything else was read from the exe bytes with Python. The game was not started.

## Short answer

- **The LP2 scenery MOD format (v0xC5) is fully decoded for static models.** The writer reproduces **all 47 LP2 scenery models byte for byte**: the 8 models of `aArea_1_08_scr` (the a601 map the prologue uses) and the 39 models of `aArea_1_01_scr`.
- **The LP1 → LP2 converter is built.** It converts LP1 Stage112's whole scenery model:
  - 35 meshes, 31,751 vertices and 44,181 triangles (the same count as LP1's header)
  - 13 materials and 28 textures
  - The geometry matches LP1's exactly in a top-down render.
  - The triangle winding agrees with the vertex normals on 100% of triangles, the same convention LP2's own models use.
- **Staged and ready to test** in `game\LP2\nativePC\lpc\` (all new files):
  - `s112.mod`
  - a patched Scr scheduler for `aArea_1_08`, which keeps LP2's sky domes and swaps the a601 terrain for LP1's stage
  - baked LP1 lightmaps and two neutral helper textures
  - `redirect_visible.txt`, plus a fallback `redirect_visible_min.txt`
- **Not checked in game yet.** That is the next step, for the main session or Chris.
- **Q1 (texture format word) is answered** below.
- Effort so far: about 1 day, well under the 2–4 week estimate for scenery. What remains is checking it in game and widening the material map to the other 36 stages.

## 1. LP2 MOD v0xC5 (static scenery)

Loader: `rModel` slot 9, `0x00545F20`. It accepts exactly 'MOD\0' with version 0xC5.

### Header (0x80 bytes)

| Off | Type | Meaning |
|---|---|---|
| 00 | char[4] | 'MOD\0' |
| 04 | u16 | version 0xC5 |
| 06 | u16 | joint count (0 for scenery) |
| 08 | u16 | mesh count |
| 0A | u16 | material count |
| 0C | u32 | vertex count (sum of the mesh vertex counts) |
| 10 | u32 | index count |
| 14 | u32 | triangle count (= index count / 3) |
| 18 | u32 | vertex buffer size in bytes |
| 1C | u32 | texture count |
| 20 | u32 | group count |
| 24 | u32 | joint data offset (0) |
| 28 | u32 | group offset (always 0x80) |
| 2C | u32 | texture offset |
| 30 | u32 | mesh offset |
| 34 | u32 | vertex buffer offset |
| 38 | u32 | index buffer offset; the file ends at offset + 2 × index count |
| 3C | u32 | 0 |
| 40 | f32[4] | bounding sphere: centre = AABB centre, radius = distance to the farthest vertex |
| 50 / 60 | f32[4] | AABB min / max (w = 0) |
| 70 | u32[4] | 1000, 3000, 0, 0 (LOD distances; LP1 has 1000, 3000, 3, 0 at +0x80) |

Sections follow each other with no padding: groups (0x20 each) → textures (char[64] each) → materials (0xA0 each) → meshes (0x30 each) → bounding boxes (u32 count + count × 0x90) → vertices → u16 indices.

**Compared with LP1 v0x99:** LP2 dropped LP1's second vertex stream (offset and size) and the unknown field at +0x2C, so the bounds move from +0x50 to +0x40. Groups, texture names, the 0xA0 materials and the 0x90 per-mesh bounds have the same sizes in both games. LP1 fills unused bytes with 0x2B, LP2 with zeros.

### Group record (0x20)

u32 id; u32 0; u32 0xCDCDCDCD ×2 (uninitialised memory from Capcom's tool); f32[4] sphere.
Meshes refer to groups by id, not by index. Ids seen: 0, 1, 4, 5–9 and 250–253. LP1's ids 0 and 1 are kept.

### Mesh record (0x30)

| Off | Type | Meaning |
|---|---|---|
| 00 | u16 | pass mask: 0xFDF7 in most terrain, also 0xFCF3, 0xFFFF and 0xFCE3. The loader clears bit 0 (skinned) for some formats. |
| 02 | u16 | vertex count (max − min + 1) |
| 04 | u32 | group:12, material:12 << 12, LOD mask:8 << 24 (always 0xFF) |
| 08 | u8 | 1 |
| 09 | u8 | draw order: 0 for opaque, 1…n for blended meshes |
| 0A | u8 | stride |
| 0B | u8 | 3 (triangle list). The loader compares it when batching meshes. |
| 0C | u32 | first vertex. The mesh's vertices start at vertex buffer + run offset + this × stride. |
| 10 | u32 | byte offset of this mesh's vertex run (one run per stride) |
| 14 | u32 | vertex-format ID (below) |
| 18 / 1C | u32 | first index / index count |
| 20 | u32 | 0 |
| 24 | u16 | number of bounding-box records for this mesh (1). The loader uses it to step through the box array. |
| 26 | u16 | batch id. The loader recomputes it; the value stored in the file doesn't matter. |
| 28 / 2A | u16 | min / max index |
| 2C | u32 | runtime field: the loader overwrites it with a pointer to the mesh's box. In the files it is leftover garbage. |

**Primitives:** LP2 uses **u16 triangle lists**. Index count = 3 × triangles in every sample. Index values are vertex numbers inside the mesh's run, not relative to its first vertex. LP1's u16 strips are converted to lists.

### Bounding-box record (0x90, one per mesh)

| Off | Meaning |
|---|---|
| +00 | u32 0xFF (joint = none), then 12 bytes of 0 |
| +10 | sphere (AABB centre, farthest vertex) |
| +20 / +30 | AABB min / max |
| +40 | OBB matrix f32[16], row-major, translation in row 3 |
| +80 | OBB half extents |

The tool fits a rotated OBB. We write an axis-aligned one: it is valid and only slightly looser. The sphere and AABB match Capcom's values exactly.

### Vertex formats

Found by decoding the vertex data, then confirmed against the loader:
- The loader matches `id & 0xFFFFF000` against `sShader2`'s global input-layout table (field +0x28, count +0x30, 8-byte entries).
- It then **rewrites the low 12 bits** with that table's index. **The low bits stored in the file don't matter**; the top 20 bits are a name hash. The same IDs appear in the area shader package's technique table with the low 12 bits cleared.
- An ID that isn't found resolves to 0, which is undefined behaviour, so we only use IDs that LP2's own scenery uses.
- If a layout has `Tangent` and `Normal` elements, the loader repairs tangents that are degenerate (too short).

All formats start with f32 position[3]. N and T are u8×4 stored as (b − 127) / 127 with w = 255, the same encoding as LP1. uv is f16×2. C is u8×4 vertex colour.

| ID | Stride | Layout after the position | Used for (material feature bits) | Uses in the samples |
|---|---|---|---|---|
| `0xB86DE023` | 28 | N, T, uv, lightmap uv | **lightmapped scenery** (00044440) ← LP1 stage meshes | 59 |
| `0x1255302B` | 32 | N, T, uv, uv2, lightmap uv | lightmapped plus an alpha-mask layer (00444440) ← LP1 `_AM` meshes | 19 |
| `0x49B4F022` | 28 | N, T, uv, C | vertex-colour lit (00144480) | 387 |
| `0x9399C02C` | 32 | N, T, uv, uv2, C | vertex colour plus an alpha-mask layer (00544480) | 20 |
| `0x207D6030` | 24 | N, uv, C | unlit, sky domes (00140080) | 110 |
| `0xD1A47031` | 24 | N, uv, lightmap uv | distant scenery (`-enkei`) | 5 |
| `0xA7D7D02F` | 20 | N, uv | shadow-caster mesh (`_shadow`) | 4 |
| `0xA14E0035` | 28 | N, uv, (u8×4 or half2), C | rare, a101 only | 2 |

LP1 uses a single stage vertex: stride 32, format 4 = P, N, T and three f16×2 UV slots. A second 4-byte stream is mostly zero and is not used.

The meaning of the UV slots **depends on the material**:
- **Normal-mapped materials:** +20 uv, +24 uv2 (equal to uv in s112), +28 lightmap uv.
- **Materials without a normal map** (s112 material 0): +20 uv, +24 lightmap uv, +28 = ff ff ff ff.

**Fix after the first in-game test (2026-10-30):** the first build took +24 as the lightmap UV everywhere. On normal-mapped materials that slot is a second copy of the tiling base UV, so the lightmap was sampled with the wrong coordinates. Chris saw this as faceted blue-grey rock with pink and brown patches, roughly one per polygon. `lp1_mod.lp2_vertex` now picks the slot per vertex. A top-down render of the baked lightmaps (`work\scratch\lp1port-B\s112_lm_old_vs_new.png`, outside git) shows per-triangle noise before the fix and smooth baked shadows after it.

### Material (0xA0)

**Word 0 (render flags):**

| Value | Meaning |
|---|---|
| `0x80000043` | opaque |
| `0x80004083` / `0x80000083` | blended |
| `0x80000103` | alpha test (`_NUKI` textures) |
| `0x80004043` | seen on unlit meshes only |

LP1 uses the same values plus bit 0x10000000.

**Word 1 (shader feature bits):** nibbles, the same family as LP1's.

| Bit | Meaning |
|---|---|
| 0x4000 | normal map |
| 0x400 | mask (specular) map |
| 0x40000 | lightmap (LP1 has 0x80000 = lightmap + `_SM`) |
| 0x100000 | vertex colour |
| 0x400000 | alpha-mask layer |

**Texture slots:** 1-based, 0 = none. Every slot listed here is resolved by the loader. Each texture name goes through `FUN_00545BB0` → `getResource`.

| Offset | Slot | Content |
|---|---|---|
| +0C | 0 | `_BM` base colour |
| +10 | 1 | `_NM` normal |
| +14 | 2 | `_MM` mask |
| +18 | 3 | `_LM` lightmap |
| +1C | 4 | never used in LP2 (LP1 puts `_SM` here) |
| +20 | 5 | `_AM` alpha mask |
| +24 | 6 | `_CM` cube map |
| +28, +2C | 7, 8 | unused in the samples |
| +74, +78, +7C, +98, +9C | – | also texture slots (always 0) |

**Other fields:**
- +30: f32 1.0
- +34 / +38 / +3C: runtime pointers left in the file (garbage)
- from +40: shader constants (+48 specular power 16, +4C 0.8, +50…+58 albedo scale 1.2, …). The area's shader package names the constants: fSpecularPow, fFresnelFactor/Bias, fEnvMapPower/Bias, fBinormalFlip, fDetailNormalFactor/Wrap, fAlbedoScale, fLightMapScale, fAlbedoBlendFactor. Their exact offsets are not mapped yet.

**Same material, same slot order in both games.** LP1 keeps its texture slots at +0x18…+0x38 instead of +0x0C, and its constants line up with LP2's from +0x48 on.

### How the Scr scheduler places scenery (job 04 question 2)

`tool\scheduler\Scr\aArea_1_08_Scr_windows` is an `rScheduler` (SDL v20). It has one `uScr` object per scenery model; `uScr` is a `uSwingModel` subclass with class hash 0x1C7BC8D0.

Layout:
- 0x18-byte header: 'SDL\0', u16 0x14, u16 record count, u32 hash 0xE51C20F4 (the same in every Scr scheduler), u32 frames (5000), u32 0, u32 string-table offset.
- Records of 0x18 bytes, starting with Root: kind, owner, name offset, class hash, key-block offset, value-block offset.
- Data blocks, then the string table.

Each object has two fields:
- `mpModel`: kind 0x0001800B, a resource reference. Its value is a string-table offset to the (rModel ID, path) pair.
- `mLightGroup`: kind 0x00010606, an int.

There is **no transform**: models sit at their own world coordinates.

| Area | Objects |
|---|---|
| 1-08 | `a601_00` (main terrain), `a601_01` and `a601_04` (sky domes, `_NOMIP` textures, radius 349,000), `a601_02` and `a601_03` (terrain) |
| 1-01 | 37 objects, with extra fields (`mpSwing`, `mController`, `DetailPower`, `FresnelFactor`…) |

`stage_mod.Sdl` round-trips both Scr schedulers of 1-08 and the 1-01 one (26 KB, 475 records) byte for byte.

## 2. Writer and self-test

`python lp1_mod.py selftest <dir|_scr.arc|.mod> …` decodes each model, re-encodes it with all offsets and counts recomputed, and compares the bytes. It then recomputes the derived data the converter has to generate:
- counts and per-mesh min/max
- vertex runs packed back to back
- per-mesh sphere and AABB
- model bounds

**Results:**
- **47/47 LP2 models are byte-identical** (aArea_1_08_scr: 8, aArea_1_01_scr: 39).
- **Derived data matches Capcom's exactly in 39/47 models.** It also matches in 1-08, the area we borrow. The 8 models that differ, and why:
  - a101-03…06: 35 meshes (numbers 30 and up) store the bounds of a larger vertex set, apparently shared with other meshes.
  - 4 models have unused vertices between their vertex runs. The loader doesn't care, because every mesh carries its own run offset.
  - One model's overall bounds differ.
  - The converter does neither of these things; it writes tight bounds and packed runs.
- The converted `s112.mod` passes the same checks with 0 differences and re-encodes byte-identically.
- Its triangle winding agrees with the vertex normals on 100% of triangles (LP2 samples: 93% on average). The front-face convention is the same.
- Top-down render of LP1's model and the converted one: identical (`work\scratch\lp1port-B\s112_compare.png`, Capcom geometry, outside git).

`stage_mod.py --selftest` also round-trips the area's models and schedulers before it stages anything.

**How LP1 materials map to LP2.** The converter only emits combinations of render flags, feature bits and vertex format that LP2's own a601 scenery uses. The shader constants are copied verbatim from a601_00's materials.

| LP1 material | LP2 template | Vertex format | Textures |
|---|---|---|---|
| 0x00084440 (lightmap + `_SM`), 10 materials | 0x80000043 / 0x00044440 | 0xB86DE023 | BM, NM, MM, LM, CM. `_SM` dropped (12 references): LP2 has no shader that uses slot 4. |
| 0x00040040 (no normal/mask map), material 0 | same as above | 0xB86DE023 | adds `lpc_flat_NM` (flat normal) and `lpc_black_MM` (no specular) |
| 0x00484440 (with `_AM`), materials 5 and 12 | 0x80004083 / 0x00444440 | 0x1255302B | + AM. uv2 = LP1's uv2 slot (+24) (open question 2). |

Render-flag bits that were dropped:
- 0x10000000 on every LP1 material
- 0x4000 on material 6 (0x90004043 → 0x80000043)
- material 12's 0x90000083 → 0x80004083

**Lightmaps (important for the look).** LP1's `_LM` and `_LM_HQ` textures are DXT5 HDR textures:
- the RGB is near white (average 220–250)
- the brightness is in the alpha channel
- each texture's range is in its LP1 header colour scale (0.83–1.96, w = 0)
- so light = rgb × alpha × scale

`lp1_tex.py` drops that scale. LP2's own lightmaps are plain DXT1 (format 19) with no alpha, so LP2's lightmap shader almost certainly reads only the RGB. Used unbaked, LP1's stage would most likely show no baked shadows at all.

`stage_mod.py` therefore **bakes** rgb × alpha × scale into DXT1 format-19 lightmaps (`*_LM*_lpcbake.tex`, about 10 s with caching), and the model points at the baked files.
- The baked averages are 34–71 per channel, about the same as a601's own lightmaps (16–60). This supports the alpha-as-brightness reading.
- Two of them saturate: `s112_LM-02` and `s112_LM_HQ-06`, the bright or emissive areas.
- `--lm-gain` scales the brightness; `--raw-lightmaps` turns baking off.

## 3. Q1: rTexture load `0x00544870`

**Format word +0x10:** an index into the u32 table **`0x016DE488`** (45 entries) of `DXGI_FORMAT` values.

| Format word | DXGI format |
|---|---|
| 19, 20, 25, 26, 30, 41 | BC1_UNORM (71) |
| 21, 22 | BC2_UNORM (74) |
| 23, 24, 27, 31, 32, 33, 35, 36, 37, 42, 43 | BC3_UNORM (77) |
| 7, 9 | R8G8B8A8_UNORM (28) |
| 8 | R8G8B8A8_SNORM (31) |
| 39, 40 | B8G8R8A8_UNORM (87) |
| 34 | B8G8R8X8_UNORM (88) |
| 28 | B5G6R5_UNORM (85) |
| 29 | B5G5R5A1_UNORM (86) |
| 1 | R32G32B32A32_FLOAT (2) |
| 2, 38 | R16G16B16A16_FLOAT (10) |
| 3 | R16G16B16A16_UNORM (11) |
| 4 | R16G16B16A16_SNORM (13) |
| 5 | R32G32_FLOAT (16) |
| 6 | R10G10B10A2_UNORM (24) |
| 10 | R16_UINT (57) |
| 11 | R16G16_FLOAT (34) |
| 12 | R16G16_UNORM (35) |
| 13 | R16G16_SNORM (37) |
| 14 | R32_FLOAT (41) |
| 15 | R24G8_TYPELESS (44) |
| 16 | R16_FLOAT (54) |
| 17 | R16_UNORM (56) |
| 18 | A8_UNORM (65) |
| 44 | R8_UNORM (61) |

The table has **no `_SRGB` formats**.

**Colour-map variants:**
- If the resource path contains `"_BM"`, the loader moves the format to its colour-map variant: 7→9, 19→20, 21→22, 23→24, 32→35, 33→36, 39→40, 42→43. The check is `strstr` (`0x012249F0`) against the string at `0x016E3BF0`.
- Each pair maps to the same DXGI format. So the variant number is a tag for code further on (probably gamma handling in the shader), not a different pixel format.

**Our codes are right:**

| Code | Format | Used for |
|---|---|---|
| 19 | BC1 | colour (→ 20 for `_BM` paths) |
| 23 | BC3 | colour with alpha |
| 25 | BC1 | masks (`_MM`, `_AM`, `_SM`) |
| 31 | BC3 | normal maps |
| 32 | BC3 | cube maps and LP1's raw lightmaps |
| 42 | BC3 | another BC3 variant |

**Top byte of +0x04, bits 24–27: a size shift s, not a "group".**
- The loader stores the logical size (width, height and depth from +0x08/+0x0C) shifted left by s in the texture object (+0xD8, +0xDC, +0xE0), with 1/w and 1/h at +0xD0 and +0xD4.
- It lowers the quality mip-drop by s: drop = (scene value + 2 − (quality setting & 7)) − s, clamped to 0–5.
- So s = 1 means "shipped at half its authoring size".
- `lp1_tex.py`'s values 1 (scenery) and 2 (`_MM`) copy LP2's habits, so they behave like LP2's textures. Only the comment "group" there should read "size shift".

**Bit 0x1000 of +0x04:**
- It is tested and cleared before the version check, so 0x1087 also passes.
- It sets a local flag (1 normally, 0 when the bit is set). The decompile shows that flag overwritten before any use.
- No visible effect in this loader; write 0.

**Also:** versions 0x85 and 0x86 are rejected for cube maps (type 6); only 0x87 supports them.

## 4. What's staged and how to enable it

`python work\lp1-port\stage_mod.py` (options: `--selftest`, `--keep-lp2`, `--raw-lightmaps`, `--lm-gain`). All files are new; no Capcom file was touched.

| File under `game\LP2\nativePC\` | What |
|---|---|
| `lpc\scr\stage1\s112\s112.mod` | LP1 Stage112 scenery, MOD v0xC5, 1.18 MB |
| `lpc\scr\stage1\s112\*_lpcbake.tex` (8) | baked LP1 lightmaps, DXT1 format 19 |
| `lpc\scr\stage1\s112\lpc_flat_NM.tex`, `lpc_black_MM.tex` | neutral helper textures, 32×32 |
| `lpc\s112\Scr_aArea_1_08_windows.sdl` | 1-08 Scr scheduler: `a601_00` → `lpc\scr\stage1\s112\s112`; sky domes `a601_01` and `a601_04` kept; LP2 terrain `a601_02` and `a601_03` removed |
| `lpc\redirect_visible.txt` | 31 lines (below) |
| `lpc\redirect_visible_min.txt` | 30 lines: fallback without the scheduler swap. Only `a601_00` → s112 plus the textures; LP2's a601_02 and a601_03 stay. |
| `lpc\s112\manifest_mod.json` | conversion report: per mesh and per material, what was dropped |

The textures themselves (`lpc\scr\stage1\s112\*.tex`) are job 04's output and were already in place.

**What `redirect_visible.txt` contains:**
- `rScheduler tool\scheduler\Scr\aArea_1_08_Scr_windows → lpc\s112\Scr_aArea_1_08_windows`
- a fallback line `rModel scr\Area6\a601\a601_00 → lpc\scr\stage1\s112\s112`, which only matters if the area fetches its terrain model some other way
- **identity lines** (the same path twice) for the model and for all 28 textures. The model asks for its textures cache-only (flag 0x80), and a loose file only loads when the request goes through the redirect, which applies `(flags & ~0x80) | 0x01`.

**To enable it (main session; I did not touch `LPC.ini` or `work\dll`):**
1. `game\LP2\LPC.ini`, `[LP1Test]`: `Redirect=lpc\redirect_visible.txt`. Comment out `PatternPrefix` and `PatternPool`.
2. The DLL loads **one** table. To combine with track A, concatenate `redirect_visible.txt` with track A's walk table into one file, for example `lpc\redirect_lp1_s112.txt`. If track A's table also redirects `tool\scheduler\Scr\aArea_1_08_Scr_windows`, keep my line; theirs would be the 1-01 template. Track A's ScrList / InitPos redirect moves the spawn to LP1's start (3286, 140, −7898).
3. To log the requests: `LogRequests=400`, `LogFilter=a601` (then `lpc`).

**Where it is in the borrowed area:**
- Without track A, players spawn at 1-08's own start (15682, −1443, −6144), standing on LP2's collision.
- LP1's stage covers x −2,884…14,228, y −4,261…12,942, z −11,528…9,664. Its east passage ends about 1,500 units west of that spawn.
- So the LP1 geometry should be **right there, to the west**, overlapping LP2's (now invisible) terrain.

### Area scope (after the 1-14 crash, 2026-10-30)

**What happened.** Clearing 1-08 moved the game to 1-14, which stopped with `E_INVALIDARG … CreateInputLayout`. The scene order was `aCampaignResult`, then `aArea_1_14` 15 ms before the fatal message box.

**What the log shows.** No redirected resource was requested after 1-08 (the hit log is far below its 200-line cap). So nothing from our tables was *loaded* in 1-14 before the crash.

**Areas share the a601 models.**
- 1-14's Scr scheduler (`tool\Scheduler\Scr\aArea_1_14_scr_windows`, in the same `aArea_1_08_scr.arc`) is byte-identical to 1-08's. It places the same `a601_00`…`a601_04`.
- So the first build's fallback line `rModel scr\Area6\a601\a601_00 → s112` would also have fired in 1-14. In 1-08 that line was the first to load s112, before the scheduler line hit.
- **Removed:** `redirect_visible.txt` now has only the scheduler line (keyed on 1-08's own scheduler name), plus identity lines for `lpc\…` paths that only our files reference. `build_stage.py` re-run, so the combined `redirect_walk*_visible.txt` tables no longer contain an `a601_00` line. `redirect_visible_min.txt` still has it, with a warning.

**Vertex layouts per shader package.** Number of references to each layout hash in the package:

| Package | `0xB86DE` | `0x12553` |
|---|---|---|
| Area_1_08 | 7 | 4 |
| Area_1_14 | 16 | 8 |
| Episode_1 | 3 | 1 |
| CampaignResult | **0** | **0** |

1-14 has both of s112's layouts. The CampaignResult package lacks them, but vanilla `a601_00` uses the same two layouts. So this only matters if s112 **outlives** `a601_00`.

**Likely mechanism (not proven):** the DLL turns the model's cache-only (0x80) requests into loads (0x01). If the cache-only path adds no reference, or the caller doesn't release one it thinks it peeked, s112 and its textures stay alive after 1-08. Their materials would then be re-bound against the next scene's shaders, and the CampaignResult package can't build those input layouts.

## 5. Checklist for Chris (visible test)

1. Main session: set `LPC.ini` as in §4. Then Campaign → Connection Type: Offline → Create Game → Start → Begin the Mission: Yes, and wait for the prologue cutscene to end.
2. `LPC.log` should show, with no `FAILED`:
   - `lp1: rScheduler tool\scheduler\Scr\aArea_1_08_Scr_windows -> lpc\s112\Scr_aArea_1_08_windows ok`
   - `lp1: rModel lpc\scr\stage1\s112\s112 -> … ok`
   - 28 `rTexture … ok` lines
3. In game, **pass** means:
   - the jungle/ruin terrain of the prologue map is gone
   - the sky is still there
   - LP1's grey-blue rock and snow cave stage is visible: a round central chamber, a corridor north, a loop south, a passage east toward you
   - surfaces show LP1 textures with dark baked shadows in corners and lit areas, not flat white
4. Walk to the LP1 geometry. Without track A, you walk on LP2's invisible collision, so you will clip through LP1's walls; that's expected.
5. Things to note:
   - surfaces that are pure black, pink or missing (material or texture problem; give me the mesh area)
   - lighting far too bright or too dark (I'll retune with `--lm-gain`)
   - the whole stage missing while `LPC.log` says `ok` (vertex-format or material problem)
   - any crash (the crash report names the function)
6. Screenshots: save them outside git, as before (Capcom imagery).
7. If nothing from LP1 appears and the log has no `rScheduler` line, use `Redirect=lpc\redirect_visible_min.txt` instead. That swaps only `a601_00`, so LP2's other terrain pieces stay visible next to LP1's.

## 6. Sky, fog, lighting (2026-10-30)

**Short answer.** LP1 Stage112's fog, sun, hemisphere ambient and shadow direction are now in LP2's own per-area schedulers. LP2's blizzard is turned off, and there is an optional variant without LP2's sky domes. Nothing new is needed in the DLL; these are three more scheduler redirects. Not checked in game yet.

### Where each game keeps it

**LP2** keeps it per area: SDL v20 schedulers in `arcXmlTmpPC\<area>.arc`, requested as `tool\scheduler\<kind>\<area>_<kind>_windows`. Values are keyframed. The key block is keyCount × u32 (frame:24 | interpolation:8), and the value block is 16-byte aligned.

| Scheduler | Contents |
|---|---|
| Light (`aArea_1_08_Light_windows`) | `uInfiniteLight` OBJ_Light (the sun for characters and objects, group 0x2000); `uHemiSphereLight` (group 0x2000); `uInGameLightSpaceShadow` (shadow light direction, view distance); SceneBox2 ambient; `HM_Light` rigs (VS, humans) |
| Filter (`…_Filter_windows`) | colour-correct tone curves, DOF, `uToneMapControl`, bloom, and **fog**: SceneBox2 Layout[0..2].mFogData (start, end, colour, distance curve, height fog). The area's `rSceneBox2` zones pick the layout. |
| Effect (`…_Efc_360`) | weather: in 1-08, three `uPlanetEffectVFR` "fubuki" blizzard emitters |
| Scr | the scenery, including the sky domes `a601_01` / `a601_04` |
| global | frame lengths |

Light directions point **toward** the light (a sun has y > 0).

**LP1** keeps it per **mission and area** (stage & 0xFF0), so s112 uses s110's. These are two SDL v9 schedulers in the mission pack `ZZPack1\m50_s110.arc`, loaded by `cStageBase` (`FUN_009CA740`):

| Scheduler | Contents |
|---|---|
| `toolPC\mission50\s110env` | `uToneMapFilter`, `uLevelCorrectFilter`, Camera fog (`mFogStart`, `mFogEnd`, `mFogColor`) |
| `toolPC\mission50\s110envobj` | two `uHemiSphereLight`, `uInfiniteLight`, `uShadow` |

LP1 light directions point **along** the light, so the converter negates them.

**How LP1 picks the values.** The schedulers are paused on frame 60 × N:
- The stage's `rAreaHitLayout` zones carry "FILETR SET1/SET2". Entering a zone sends `cEventExecChangeFilter`.
- `cStageBase` stores the pair at +0x20/+0x24. `FUN_009C9370` moves both schedulers to frame SET2 × 60: one frame per update when SET1 ≠ SET2, or directly when they are equal.
- s112's start zone sets 1/1, so the stage sits at **frame 60**. The zone at the upper exit (around 11000, 4500, 2500) moves it toward frame 120.

**What else LP1 s112 has:**
- **No sky model**, and no sky in the mission pack.
- `tool\mission50\s112scr08`: one extra hemisphere light (group 0x100, grey 0.475).
- `toolPC\mission50\s112obj`: point lights.
- `rSceneBoxLayout`: 49 zones. All of them only set the particle "effect colour" and weather on/off: snow generator on in the outer zone, off in the cave zones. None sets fog or light.

### LP1 values used (frame 60) and where they go

| LP1 (m50_s110, frame 60) | Value | LP2 field (1-08 template) |
|---|---|---|
| Camera fog start / end | 4500 / 16000 | Filter: every Layout's `mFogStart` / `mFogEnd` (was −1500 / 5000 and 60000) |
| fog colour | (0.078, 0.112, 0.156, 1.0), dark blue | `mFogColor`; also the rgb of `mHeightColor` (height ranges and alpha kept) |
| sun `uInfiniteLight` colour | (1.56, 2.15, 1.96) | Light: OBJ_Light `mColor` (was 3.17, 3.53, 4.5) |
| sun direction | (0.386, −0.280, −0.879) | OBJ_Light `mDir`, negated |
| sun diffuse factor | 0.001 (no direct sun inside the cave) | OBJ_Light `mDiffuseFactor`, a field **added** by cloning it from the HM_Light `uInfiniteLight`, which has one |
| hemisphere (scene) sky / ground | (0.424, 0.507, 0.499) / (0.286, 0.322, 0.328) | HemiSphereLight `mColor` / `mRevColor` (was 0.026… / 0.09…) |
| shadow light direction, view distance | (0.062, −0.733, −0.678), 8000 | LightSpaceShadow `mLightDir` (negated), `mShadowViewDistance` (was 5000) |
| weather (s112's cave zones: off) | – | Effect: the three blizzard emitters are removed; the RT demo emitter and the effect hemisphere light stay |
| no sky model | – | optional: Scr scheduler without `a601_01` / `a601_04` (`redirect_env_nosky.txt`) |

**Kept as LP2's** (the models are too different to copy numbers across):
- tone mapping and bloom (LP1's middle grey is 0.18, LP2's is 0.35)
- colour-correct curves. LP1's LevelCorrect lifts blacks (output black 30/255, gamma 0.6). That could become LP2 tone curves later.
- DOF
- the SceneBox2 ambient colour
- the HM_Light rigs

**Not converted yet:**
- s112's point lights (`s112obj`)
- the extra hemisphere light in `s112scr08` (group 0x100)
- the zone-by-zone particle colours: these need an LP2 `rSceneBox2` 'SBL' v259 writer
- LP1's own snow and steam effects (`sl_s112\s11200…04`): these need the effect converter

### Tool and self-test

`work\lp1-port\env_mod.py` reads LP1's SDL v9 and evaluates keys at a frame (linear, or step for ints). It patches copies of 1-08's Light, Filter and Effect schedulers through `stage_mod.Sdl`.

`stage_mod.Sdl` now:
- writes keys with the 16-byte value alignment;
- keeps the original string table, because Capcom's tool shares suffixes ("Group" is the tail of "mGroup") and sometimes duplicates names;
- can add a cloned field and replace values.

**All 18 LP2 schedulers we have round-trip byte for byte:** 1-08's global, Light, Filter, Effect, Obj, Sound and Scr; 1-14's Scr; 1-01's Scr and grass; and 8 event timelines (d000, d020, rt_a901 ×6).

Run: `python work\lp1-port\env_mod.py`. Options: `--frame 120` (the upper-exit state), `--light-scale` (if characters look too bright), `--keep-weather`. Re-run it after `build_stage.py`.

### Staged files

All are new files under `game\LP2\nativePC\lpc\`:

| File | What |
|---|---|
| `s112\env\Light_aArea_1_08.sdl`, `Filter_aArea_1_08.sdl`, `Efc_aArea_1_08.sdl` | the patched schedulers |
| `s112\Scr_aArea_1_08_windows_nosky.sdl` | the Scr scheduler without LP2's sky domes |
| `redirect_env.txt` | the three scheduler lines only |
| `redirect_env_nosky.txt` | the same plus the no-sky Scr line |
| `redirect_env_full.txt` | **ready to use:** `redirect_walk_keep_notrig_hk_nav_visible.txt` + `redirect_env.txt` |
| `redirect_env_full_nosky.txt` | the same with the no-sky line |
| `s112\env\env_report.json` | the LP1 values and what was changed |

**Combining with Permafrost's table:** append our lines after the walk/visible table. The DLL keeps the **last** line for a repeated key (`g_map[key] = …`), so the no-sky Scr line overrides the visible table's Scr line.

**To enable:** `LPC.ini [LP1Test] Redirect=lpc\redirect_env_full.txt`, or `…_full_nosky.txt`.

**To confirm the names are hit:** set `LogRequests=4000` and `LogFilter=scheduler`. The log should show `lp1: rScheduler tool\scheduler\Light\aArea_1_08_Light_windows -> lpc\s112\env\Light_aArea_1_08 ok`, and the same for Filter and `Efc_360`.

### What Chris should see

- **Inside the cave:** dark blue-grey fog that thickens with distance (from about 45 m, full at 160 m) instead of 1-08's bright white-blue haze. Far tunnel walls fade to dark blue.
- **No blowing snow** inside the tunnels. With the LP2 blizzard emitters gone there is no snow anywhere; LP1 had light snow only at the openings.
- Characters lit evenly by a cool blue-grey ambient, with almost no direct sun: LP1's cave lighting. Shadows still fall in LP1's direction.
- The baked lightmaps on the walls look the same as before.
- **With `_nosky`:** openings to the outside show fog and empty background instead of LP2's blue sky dome.
- **Pass:** the fog colour and density change clearly, there is no blizzard, nothing crashes, and the log has the three `rScheduler … ok` lines.
- **Tell me if:**
  - characters look washed out or too bright (`--light-scale 0.5`)
  - the fog looks wrong at the cave mouth (try `--frame 120`)
  - the openings look better with or without the sky dome

## 7. What's left (honest estimate)

| Item | Estimate |
|---|---|
| **In-game check of s112 and fixes** (likely candidates: material flags, lightmap brightness, the alpha-mask layer's UV) | 1–3 days with Chris's feedback |
| **Other LP1 stages**, survey first. Only s112 has been converted. Other stages may use LP1 material kinds s112 doesn't have (alpha test `0x103`, unlit, vertex-colour-only, other vertex formats or strides), and each needs a matching LP2 template. The converter refuses to emit anything else and reports it. | 1–2 weeks to cover all 37 stages, then about 0.5 day per stage to check |
| LP1's `_SM` maps (probably a shadow mask paired with the lightmap): dropped. LP2's lightmap is a single texture, so the information is lost unless we bake it into the lightmap. | 0.5–1 day once we know what `_SM` does |
| Shader constants mapped by name (specular, Fresnel, env map, lightmap scale) instead of copying a601's values | 2–3 days (constant-buffer layout from the SPK / decomp) |
| A rotated OBB fit for culling (cosmetic: ours is axis-aligned and a bit looser) | 0.5 day |
| An own Scr scheduler per LP1 stage (instead of borrowing 1-08's) and an own area entry: already planned in the stage route | with the area work |
| Skinned models (characters, Akrids, VS): joints, weights, the skinned vertex formats (e.g. 0x14D4…, 0xD829… in the package table) | +2–3 weeks, unchanged |

**Scenery writer: done, apart from the in-game check. For all stages, about 2–3 weeks more** (survey, templates and per-stage checks), compared with the original 2–4 weeks for the whole job.

## 8. Open questions

1. **Does the area's scheduler go through `getResource` under the name `tool\scheduler\Scr\aArea_1_08_Scr_windows`?** (job 04 Q6). The log will tell. The fallback table covers the case where it doesn't.
2. **Which UV LP1 uses for the `_AM` alpha mask** of its blended materials 5 and 12. Now LP1's uv2 slot (+24), which equals the base UV in s112. The first build used the lightmap UV. This only affects 3 small meshes.
3. **What do LP1's material bit 0x4000 (material 6) and 0x10000000 (every material) mean?** Dropped for now.
4. **`FUN_00545BB0`** (the model's per-texture load): its exact getResource flags weren't in the decompile I received. Job 04 §9 showed 0x80, and the identity redirects cover that either way.
5. The shader-constant layout inside the material (+0x40…+0x9C). Not needed for the first test.

## Notes

- Copies only. Nothing under `D:\Steam` was written; nothing in `source-files\` was modified (three archives added).
- Not touched: `work\dll`, `LPC.ini`, `work\rebuild`, and track A's files (`build_stage.py`, `lp1_sbc.py`, `redirect_stage.txt`, `redirect_walk*.txt`).
- `lp1_mod.py` and `stage_mod.py` contain no Capcom data. They hold only format constants: the LP2 template material words, which are 28 numbers copied from a601_00.
