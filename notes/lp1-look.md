# LP1 stages: why they look brighter and flatter than LP1 (Lumen, 2026-10-31)

## Filters off, first look (2026-11-01)

**Shots compared:** Chris's s104 shots `game\LP2\shots\20261101-0955{30,32,33,46}_s104_aArea_1_08.png` and `…-0958{01,09}…`. Positions are in `LPC.log` ("shot:"); the shots run from about (−7980, −17655, 3835) to (−5560, −17575, 8660). Preview: `work\scratch\shots\chris_nofilter.png`.

**References:** the Colonies footage `work\scratch\lumen\ref_yt\yt_lp1_360_{2,3,4,6,7}.png` (the snow frames) and the s104 trailer frames `work\scratch\thermal\ref\demo\demo_00{2502,5005,7507}.bmp`.

**Tool:** `work\scratch\lumen\bands.py` (central 16:9, 640×360; the BMPs are in `work\scratch\lumen\bmp3\`).

| | p5 | p95 | darkest 15 % RGB | middle 40–60 % RGB | brightest 15 % RGB | clipped |
|---|---|---|---|---|---|---|
| Filters off, s104 (5 snow shots) | 27–35 | 180–210 | (30–41, 31–46, 32–51) | (120–132, 132–148, 147–166) | (157–195, 181–212, 194–226) | 0 % |
| Filters off, 095809 (hazy) | 35 | 116 | (49, 51, 53) | (96, 111, 119) | (116, 126, 127) | 0 % |
| LP1 Colonies, snow frames | 7–30 | 245–253 | (5–24, 11–42, 22–56) | (87–117, 110–151, 132–188) | (224–240, 242–251, 247–254) | 1–8 % |
| LP1 trailer, s104 | 42–47 | 120–219 | (28–38, 47–55, 68–92) | (66–98, 86–147, 113–207) | (100–185, 122–227, 127–227) | 0 % |
| Before (`chris_look4`, LP2 grade) | 26 | 253 | (18, 28, 42) | (48, 72, 100) | (230, 246, 250) | 6 % |

**Main's read is right.** The image is compressed at both ends:
- whites stop at about 190–210 where LP1 reaches 245–253;
- blacks sit at about 30–50, neutral grey, where LP1 is at 5–24 and blue;
- the blue is weak: B−R in the mids is about 34, LP1's about 76.

The mid levels themselves are close to LP1's.

**Why:** LP1's own look *is* its post chain.
- **Reinhard tone mapping** compresses the whites below 1.
- **`uLevelCorrectFilter`** then re-expands them and crushes the darks. For s100/s104 that is gain 1.17–1.2 (whites clip from 0.83–0.86 up) followed by x^2.0 / 1.67 / 1.54 per channel. The per-channel exponents are also where most of the blue in the shadows comes from: red is crushed hardest.
- With filters off we keep LP2's tone mapping (its whites stay compressed) and nothing re-expands. Hence the flat grey.

**Smallest changes, ranked:**

1. **Tone-map exposure, `uToneMapControl` `mMidGray`.** Doesn't change lighting.
   - Today it is 1-08's 0.35 → 0.38. Try **0.45** (about ×1.3).
   - Expected: lit snow from about 190 to about 235–245, mids from about 145 to about 170 (slightly above LP1), darks only +5–10.
   - Bound: `lp1lv_mg` (0.5–0.6, plus curves) clipped 20 %, so stay at or below 0.5.
   - One value in `env_mod.patch_filter`. It doesn't fix contrast or blue.
2. **Black point / contrast through the tone mapper's own `mAdjustCurve`** (identity today).
   - Proposal: an S-curve that only puts back LP1's level-correct shape, e.g. 0→0, 0.15→0.05, 0.5→0.42, 0.85→1.
   - Expected: darks from about 30–50 to about 10–20, whites to clip like LP1; together with 1 this is about the Colonies look.
   - **Needs Chris's OK:** it is a grade in all but name.
   - Caveat: `lp1lv` put LP1's curve into the colour-correct curves and the whites came out at about 150. LP2 seems to apply those curves in a different (pre-exposure) range. So set this curve by eye in one fixed-view session, not from the formula.
3. **Blue shadows.** The blue that's left without a grade comes from the lighting.
   - LP1's lightmaps are already blue-tinted (e.g. `zimen2_LM` average R 205, G 230, B 254).
   - The neutral 30–50 floor looks like an additive, neutral fill on top: the **SH ambient** our scenery still gets from 1-08's cube block (`lpc_area_CM` keeps the SH; LP1's lightmapped pixel shaders have no SH term) and/or the 30 % grey fog (LP1 has the same fog, so it is shared).
   - Zeroing that SH block for LP1 scenery would drop the floor and let the lightmaps' blue show.
   - **This changes lighting, so it needs Chris's OK.** Check it first with one A/B in a fixed view.
   - Fog colour and the sky won't help: LP1's s104 fog colour is near-neutral (0.70, 0.72, 0.74), and the sky only fills the background.

**Not the cause:** the sky, the fog colour, and the lighting values (byte-identical to before).

**Partners pinkish / see-through (0955xx shot 2):** the same partly see-through look was in every A/B capture before the change (quick-start partners). It looks like LP2's spawn/respawn shimmer and hasn't been checked in game. If it stays pink long after spawning, the next suspect is the character shader losing 1-08's colour correction it was tuned with.

## Status 2026-11-01: parked, Chris chose no filters

Chris decided the look himself: **all LP2 post filters off for LP1 stages**, no grade substituted, and `_OM` and LP1 material constants off. Whiteout is building that. The tuning iteration below is stopped. The sections after this one are the 2026-10-31 analysis, kept for reference: they explain the cause, but their fix proposals are not the plan.

**What the A/B captures showed** (main's read; `work\scratch\lumen\shots\s104_*`, grid `work\scratch\lumen\grid_s104.png`; tonal bands from `bands.py` against Chris's Colonies footage in `work\scratch\lumen\ref_yt\`):

| Region | LP1 snow frames (yt 2, 3, 4, 6, 7) | Our `base` |
|---|---|---|
| Darkest 15 % | about (5–24, 11–42, 22–56) | (16, 29, 52): lifted |
| Middle 40–60 % | about (90–117, 110–151, 130–188) | (86, 130, 181): more saturated blue |
| Brightest 15 % | about (225–240, 242–251, 247–254) | (212, 235, 248): a bit dark |

- So LP1 is high-key and contrasty: near-white lit snow, blue mostly in the shadows, very dark darks.
- `lp1lv_mg` was closest: highlights white (but 20 % clipped), mids too bright and cyan.
- **The captures are not fully comparable.** `lp1lv` and `om` spawned at a different spot, and the batch has no fixed camera. A real iteration needs fixed views: a dev teleport/look-at feature, or live editing of the post-filter fields.

**`_OM`, re-checked in LP1's shader** (`bfxdis.py` over `shader10.arc` XfMaterialStandard; listing `work\scratch\lumen\ms_all.txt`):
- Every lightmap pixel-shader variant that uses the AmbientOcc map computes `light = LM.rgb·LM.a·gXfLightMapScale·lerp(1, AO.r·v1.w, gXfDetailFactor.w) + dynamicLights·AO.r·v1.w`. The AO is sampled with the lightmap UV.
- `v1.w` comes from every one of the 155 vertex shaders as `mov o1.w, v2.w`, where `v2` = **TANGENT**. In s104 the tangent's 4th byte is 0xE0–0xFF on every sampled vertex, so `v1.w` ≈ 1 (if the format is UNORM).
- So the darkening is real in LP1's shader: the lightmap times `1 − w·(1 − OM)`, with w = 0.9 typical.
- Still not proven: that the `_OM` in material slot 8 is the texture bound to that sampler. The scenery path `FUN_00636A70` binds AmbientOcc from a runtime field (+0xF0), not traced back to the file slot.
- Likely reason the `om` variants turned cliffs near-black while LP1 doesn't show black cliffs: LP1 brightens dark scenes afterwards with Reinhard auto-exposure (key = middleGray / average luminance, limits 0.12–1.25), and LP2's tone mapping doesn't do the same. That is a hypothesis; it wasn't tested.
- Correct to drop it for now, as Chris decided.

**Green characters in `lp1lv_mg`: not fixed, cause not confirmed.**
- The partners look partly translucent or ghostly in every capture, including `base`, `nograde` and `om`. That looks like LP2's spawn or respawn shimmer at quick-start time (the captures are 15 s after the quick start).
- `lp1lv_mg` raised middle grey from 0.35 to 0.5–0.6, about 1.7× exposure, and applied LP1's levels curves (R^2, G^1.67, B^1.54). Together these would saturate that additive shimmer and shift it to green-cyan, because red is crushed most.
- To test: the same table captured 40 s after start (shimmer gone?), or middle grey alone without the curves.
- Not relevant once all filters are off. If it still shows with filters off, it's the shimmer effect itself.

**Still worth keeping from the analysis**, even with filters off:
- the lightmap bake clamp at 1.0 (§2): flat white sunlit surfaces;
- the a601 template's lightmap/albedo scale of 1.2 against LP1's per-material values (§3);
- 1-08's stray `rt_a901` cutscene effect in every LP1 stage's Efc scheduler (§6).

For Whiteout (scenery and environment converters). The causes below are ranked by how much each one hurts the look. The evidence for each comes from LP1's own shaders and code, LP1's data, and pixel statistics.

**In-game A/B status:** every A/B table is built and ready, but none has been captured yet. The game was busy (Chris, then main's weapon-swap test) for the whole session. I never started the game and never changed `LPC.ini`. The tables are listed in §8 with a one-command batch, so the captures take about 10 minutes of game time.

Scripts are in `work\scratch\lumen\` (see `README.txt` there). Decompiled snippets stay in scratch only.

## Short answer

Our LP1 stages are brighter than LP1 for three stacked reasons:

1. **A whole multiply of LP1's lighting is missing.** LP1 multiplies every lightmap by an ambient-occlusion map, the `_OM` in material slot 8. We drop it. In the town stages (s102, s104, s105) it makes LP1 2–3× darker than ours on most surfaces.
2. **The lightmap bake clips at 1.0.** About 11 % of the s102/s104 lightmap texels clip, so sunlit snow and walls come out as flat white.
3. **We keep LP2 1-08's own colour grade and drop LP1's.** LP2's grade lifts the midtones (and its bloom is tinted blue). LP1's grade is a levels filter with gamma 0.5–0.65 that crushes the midtones toward a dark, blue, contrasty look.

On top of these, the a601 material template adds about 20 % (lightmap scale 1.2 against LP1's per-material 1.0).

## Evidence files

| What | Our shot | LP1 reference |
|---|---|---|
| s102: flat white slab above the arch, blue glow cloud | `work\scratch\shots\chris_bright_full.png`, crop `work\scratch\lumen\c_slab.png`, `c_bright_mid.png` | `work\scratch\thermal\ref\demo\demo_010010.bmp`–`demo_015015.bmp` (Mission 2 city, low confidence on the exact place) |
| s104: blown-out snow, hard blue shadows | `chris_look4_full.png`, `chris_look3_full.png` | `ref\demo\demo_002502.bmp`, `demo_005005.bmp`, `demo_007507.bmp` (s104) |
| snow plains / cliffs | `chris_look5_full.png`, `chris_look6_full.png` | `ref\tm2\*` (s131), sheets `ref\sheets\tm2_0*.png` |

Pixel statistics are in `work\scratch\lumen\stats_ref_vs_chris.txt`: the central 16:9 of our shots against LP1 frames, all at 640×360.
- **Our bright shots:** p5 = 2–9, p95 = 251–253, 5–6 % of pixels clipped (`chris_bright`, `chris_look4`).
- **LP1 s104 / city frames:** p5 = 40–58 (lifted, hazy blacks), p95 = 120–219, about 0.1 % clipped.
- **LP1 is bluer in s104:** B−R = 78–83 there against our 44–57.
- LP1's snow plains (tm2/tm3) do clip in sky glare. The global numbers depend on the scene, so the in-game same-view A/B is still needed to confirm the size of each fix.

## 1. LP1's lightmap occlusion map (`_OM`) is dropped: the biggest single cause

**What LP1 does** (LP1 `shader10.arc` → `XfMaterialStandard`, read in place; disassembly with `bfxdis.py`, blobs `0x1a297c` and `0x1fc68c`):

```
light = LM.rgb * LM.a * gXfLightMapScale * lerp(1, AO.r * v.w, gXfDetailFactor.w)   // AO sampled with the LIGHTMAP uv
color = albedo * gXfBaseMapScale * light + cube * mask * fresnel * AO * ShadowMap ; fog ; * 0.5 (HDR encode)
```

**Where the constants come from** (LP1 `FUN_00459110`, material = the 0xA0 file record; handle globals in brackets):
- `gXfDetailFactor` [`0x00D47F10`] = mat +0x60. Its `.w` is mat **+0x6C**: 0.9 typical, 0.5 / 0.75 / 1.0 on some materials.
- `gXfLightMapScale` [`0x00D47DA4`] = mat **+0x50..+0x58**.
- `gXfFresnelFactor` [`0x00D47D6C`] = mat +0x40.

**Which texture is which:**
- Slot 3 → `XfSamplerLightMap` [`0x00D47E78`].
- Slot 4 (`_SM`) → `XfSamplerShadowMap` [`0x00D47D64`]. The shader uses it only to mask the cube reflection, so dropping it is harmless now that the cube is black.
- The AmbientOcc sampler [`0x00D47DAC`] is bound in the scenery draw path `FUN_00636A70` from a runtime field (+0xF0), with a white default when there is none.

**`_OM` = AO is inferred, not traced field by field**, from three things:
- every `_OM` has exactly the size of its paired `_LM` (e.g. `s104-25_LM` / `s104-25_LOD0_OM`, both 1024²);
- the `LOD0_OM` naming;
- the stages that have **no** `_OM` (s112, s113) are exactly the ones that were judged right at lightmap gain 1.0.

**How much darker LP1 is because of it** (`work\scratch\lumen\omstages.txt`; material-weighted mean of lerp(1, mean(OM), w)):

| Factor | Stages |
|---|---|
| 0.46–0.51 | s501, s502, s622 |
| 0.56–0.63 | s104, s105, s121, s141, s223, s611, s621 |
| 0.69–0.79 | s102, s106, s123, s124, s401, s402, s411, s412, s413, s601, s602, s603, s612 |
| 0.86–0.92 | s111, s131, s201, s202, s204, s205, s211 |
| 1.00 (no `_OM`) | s112, s113, s132, s151, s222, s224 |

Single surfaces drop to 0.13–0.35. For example, s104's warehouse `Ukouzyou_00/01` lightmaps get ×0.35 and `zimen2` ×0.75.

**Fix (Whiteout, `stage_mod.bake_all` / `bake_lightmap`):** bake the occlusion into the lightmap.
- Formula: `LM' = LM.rgb × LM.a × range × (1 + w × (OM.r − 1))`, with `w` = material +0x6C. When several materials share a lightmap, use the most common `w`.
- Apply it **before** the clamp.
- Resample the `_OM` when its size differs (rare).
- Prototype: `work\scratch\lumen\bake_om.py`, already run for s104 (37 lightmaps) and s102 (62 lightmaps). Output: `lpc\lumen\<stage>\lm\`.
- This replaces the deferred "`_SM`/`_OM` bake" in job06-B. That note had the roles backwards: `_OM` darkens the lightmap; `_SM` only masks reflections.
- It likely also covers s106's open "overexposed band" (s106 factor 0.78, minimum 0.13).

## 2. The lightmap bake clips at 1.0: flat white snow and walls

`work\scratch\lumen\clipstat.py` (inline run, numbers below):

| Stage | Lightmap texels > 1.0 | Light lost to the clamp |
|---|---|---|
| s104 | 10.8 % (p99 1.43) | 5.2 % |
| s102 | 11.2 % | 5.8 % |
| s106 | 7.4 % (p99 1.51) | 5.6 % |
| s131 | 5.5 % | 1.2 % |

Those are exactly the sunlit tops and walls, which come out as uniform 255 and then go through ×1.2 (template) and LP2's grade. That gives the "flat white slab" look: `c_slab.png` is an icy wall with almost no texture contrast left.

**Fix:**
- §1 alone brings most of these texels under 1.0.
- For the rest, bake at half scale and double the material's lightmap scale (§3), so DXT1 keeps headroom up to 2.0. This needs one in-game check that LP2's +0x50 really multiplies the lightmap (A/B `alb` in §8).

## 3. Material constants come from a601, not from LP1

`work\scratch\lumen\lp1matconst.py`: from +0x48 on, the LP1 and LP2 0xA0 material records line up word for word (16.0, x, s, s, s, 0, 0.5, 10.0, 0, y, 1.0…). `lp1_mod` writes `_TPL_TAIL` for every material.

| Offset | LP2 template | LP1 | LP1 meaning |
|---|---|---|---|
| +0x50..+0x58 | 1.2, 1.2, 1.2 | per material: mostly 1.0; s104 1.35 ×13; s102 1.15 / 0.89; s201 0.49–0.6; s602 1.4; s612 1.3; s132/s151 1.99 / 4.96 | `gXfLightMapScale` |
| +0x4C | 0.8 | 1.0–1.25 | env-map factor (`gXfFresnelFactor.w`) |
| +0x6C | 0.5 | 0.9 | AO blend (§1) |

So every converted surface gets about +20 % over LP1, and LP1's per-material balance is lost. In s201 we are about 2× too bright on 46 of 51 materials. In s132/s151 a few emissive-like materials are 2–4× too dark.

**Fix (`lp1_mod.convert`):** copy LP1's +0x50..+0x58 into the LP2 material instead of `_TPL_TAIL`'s 1.2. Also copy +0x6C, only if §1's bake is not done.
- **Caveat:** whether LP2's shader reads +0x50 as lightmap scale or as albedo scale isn't proven. Either way it multiplies the lit colour, so copying LP1's value is right.
- Prototype: `work\scratch\lumen\matpatch.py` patches converted `.mod` copies (`alb` = +0x50..58; `lp1c` = +0x4C..+0x6C) for s104 and s102.

## 4. Colour grade: LP2 1-08's grade is kept, LP1's levels filter is not converted

**LP1** (per mission pack, `s<area>env`; `work\scratch\lumen\lp1post.txt`, every pack):
- `uLevelCorrectFilter` shader (XfFilter blob `0x3edb4`): `out = saturate((c−inB)/(inW−inB) × (outW−outB) + outB) ^ (1/gamma)`, in 0–255 units.
- The CPU side (`0x00582CF0`) passes 1/gamma.
- s100 (Mission 2: s102, s105, s106): gamma 0.5 / 0.6 / 0.65, in white 120, out white 140. That is a gain of 1.17, then x^2.0 (R), x^1.67 (G), x^1.54 (B): a mid-grey of 0.5 becomes (0.34, 0.41, 0.44). Darker, contrastier and bluer.
- Other packs: gamma 0.43–0.7 everywhere except s610 (1.0 → 0.83). Several lift the blacks (out black 20–40), which matches the hazy p5 = 40–58 of the LP1 frames.
- `env_mod` reads only `ToneMapFilter`, and only for the report.

**What we keep instead** (LP2 `aArea_1_08_Filter_windows`, dumped with `sdldump.py`):
- `uPlanetColorCorrectFilter` hermite tone curves (`MtHermiteCurve` x[8], y[8]; `uColorCorrectFilter::vfunc_09` `0x00479800` loads 8 points). They pull red down and push blue up.
- Corrector type 2: contrast ×1.1 around 0.5 (`0x00472340`, factor × 2).
- Corrector type 4: saturation ×0.83–0.86.
- `uToneMapControl` `mAdjustCurve` lifts the midtones (0.22→0.30, 0.68→0.86).
- Net: LP2 lifts where LP1 crushes.

**Fix (`env_mod.patch_filter`):**
- Write LP1's levels into the colour-correct tone curves R/G/B: 8 points, x = i/7, y = the LP1 formula at the stage's env frame.
- Set `mAdjustCurve` to identity and the two correctors' `mEnable` to 0.
- Prototype: `work\scratch\lumen\mkvariants.py` (`lp1lv`; the curve values are printed in its output).
- **Open point:** whether LP2 applies the tone curves before or after its own tone mapping in display space. The A/B shows it. If the result is too dark, drop the gamma part and keep only the gain.
- Per-zone filter changes (AreaHit "FILETR" frames) come with the mission-flow work.

## 5. Bloom is blue-tinted and on LP2's thresholds

- **LP2 1-08 `uBloomFilter`:** `mBloomColor` (0.73, 0.86, 0.98), threshold 1.5 → 2.0 (keyed), dispersion 8.
- **LP1:** bloom colour white, `BloomScale` 1–1.2 (5 on some keys), threshold 0.8 (s100) to 2.
- Every bright thing therefore gets a cyan halo in our build. That fits the "very bright blue glow cloud" in `chris_bright_full.png` (`c_bright_mid.png`).
- **Fix (`env_mod`):** `mBloomColor` = (1, 1, 1) × LP1 `BloomScale` (clamped to about 1.2). Keep LP2's threshold until the A/B (`nobloom`) shows how much of the cloud is bloom.

## 6. The blue glow cloud (s102): candidates, not confirmed

It sits mid-street at ground level, with small orange objects next to it (`c_bright_mid.png`). Candidates:

| # | Candidate | Test |
|---|---|---|
| a | An LP1 object or enemy effect from Thermal's new `ObjSet_lp1` (Akrid / uOm86xx debris), drawn with LP2 effect intensity under the effect hemisphere | — |
| b | (a) amplified by the blue bloom (§5) | `nobloom` |
| c | 1-08's Efc object `000_00` = `effect\efl_RT_DEMO\rt_a901\rt_a901_b_000_00`, an LP2 cutscene effect with no position fields that every LP1 stage still carries (`env_mod.patch_effect` drops only the `efl_SCR` weather) | `nort` |

**Fix (`env_mod.patch_effect`):** drop `000_00` regardless of the A/B result. It is 1-08 story content.

## 7. Smaller items

- **Exposure:** LP1 is Reinhard with key = middleGray / avgLum (`mMiddleGray` 0.2–0.6, limits 0.12–1.25; XfFilter blobs `0x473f4`, `0x50b44`). LP2 is type 1 with its own curve, middle grey 0.35–0.385. They aren't directly comparable; the `lp1lv_mg` A/B tests LP1's middle grey literally. If the result is still off after §1–§4, it needs a DLL look at `uToneMapControl::vfunc_06` (`0x0047D640`) / `vfunc_14` (`0x0047DCD0`).
- **Sky-in-scenery rule:** checked, not the slab. s102 has only one unlit-sky material (`s102_2` mat 0, `K_BM-05`, the 389k dome). `skymats.py`.
- **Object lighting `--light-scale 1.5`:** revisit after §1–§4. It was tuned against the over-bright scenery.

## 8. Ready A/B tables (in-game step still to do)

All tables are under `game\LP2\nativePC\lpc\lumen\`. Each one puts its overrides first, then the stage's `redirect_env_full_<stage>.txt` (first match wins).

| Variant | s104 | s102 | s131 / s111 | What it changes |
|---|---|---|---|---|
| `base` | ✓ | ✓ | ✓ | today's build |
| `nobloom` | ✓ | ✓ | ✓ | bloom threshold 1000 |
| `nograde` | ✓ | ✓ | ✓ | LP2 tone curves, correctors and adjust curve off |
| `lp1lv` | ✓ | ✓ | ✓ | LP1 levels in the tone curves (§4) |
| `lp1lv_nobloom` | ✓ | ✓ | ✓ | `lp1lv` + bloom off |
| `lp1lv_mg` | ✓ | ✓ | ✓ | `lp1lv` + LP1 middle grey |
| `om` | ✓ | ✓ | | lightmaps with `_OM` baked (§1) |
| `alb` / `lp1c` | ✓ | ✓ | | LP1 material constants (§3) |
| `om_alb`, `om_lv`, `om_alb_lv` | ✓ | ✓ | | combinations |
| `nort` | ✓ | ✓ | | no `rt_a901` effect (§6) |

**Run, only after main says the game is free** (resumable; leaves the game closed and Redirect restored to `lpc\redirect_env_full_s104.txt`):

```
powershell -ExecutionPolicy Bypass -File work\scratch\lumen\batch.ps1 -stage s104 -variants base,nobloom,nograde,lp1lv,om,om_alb,om_alb_lv,lp1lv_mg
```

Then the same for s102 with `base,nobloom,nort,om_alb_lv`. Compare with:

```
work\scratch\lumen\sbs.ps1 -out <png> -cols 2 <shots>
work\scratch\lumen\tobmp.ps1 + stats.py
```

against `demo_00*` (s104). For a same-view match, s104 capture #6 in `lp1-visual-qa.md` §5 can be flown with F5 from the spawn (1849, −17440, 7402); there is no teleport helper, and I made no DLL change.

## 9. Proposed order for Whiteout

1. Bake `_OM` into the lightmaps, before the clamp (§1).
2. Copy LP1's +0x50..58 into the material (§3).
3. LP1 levels into the colour-correct tone curves; LP2's adjust curve and correctors off (§4).
4. White bloom colour; drop 1-08's `rt_a901` effect (§5, §6).
5. Re-tune `--light-scale` and s106's `--lm-gain` only after 1–4.

The DLL is needed only if the exposure stays off after 1–4 (§7).
