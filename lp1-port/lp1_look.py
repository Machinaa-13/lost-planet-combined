"""LP1's look on LP1 stages, matched to real LP1 (Lumen3, 2026-11-07). Python 3 stdlib only.

Chris (2026-11-07): "bring back the filters as long as you can make it look like LP1". Writes, per stage,
nativePC\\lpc\\<stage>\\env\\lp1_look.txt for the DLL (src\\lp1\\lp1_interior.cpp, [LP1Look] LP1Filter=1):

    lum <L>                      fixed exposure (uToneMapControl min = max luminance): no brightness swings with the
                                 view direction (Chris 2026-11-04 / 11-05); the stage's EXPOSURE_FIX, else LOOK_LUM
    out R|G|B x0..x7 y0..y7      display tone curves outside
    in  R|G|B x0..x7 y0..y7      inside (lp1_interior.py's zones; the DLL blends them over 0.75 s)
    charlight <rig> <stage>      scale of the lights on characters (LOOK_EXTRA)
    bloom <thr> <r> <g> <b>      LP1's bloom (LOOK_EXTRA)
    adapt <k> <Mref> <Mlo> <Mhi> <tau>   LP1's per-view exposure around lum (adapt_line; Lumen8 2026-11-29)
    ocean <u> <v>                LP1's OceanWater mBumpSpeed: the converted sea's texture scrolls (Lumen8 2026-11-29)
    w out|in w0..w7              the zone's pixel mass at the 8 x points: [LP1Look] FilterGamma keeps the mean
                                 output luma (brightness) with it

The curves come from lp1_look_fit.json (same folder), written by the fitting tool
(work\\scratch\\lumen3\\look\\fitlook.py --write): per stage and zone, ours (filters off, fixed exposure) is matched
to real LP1 at the same free-camera poses (Mirror's LP1 door, lp1safe), per channel. The colour-correct tone curves
act on the displayed image (measured: an offline curve on a screenshot predicts the game's result within 2 %).

    python lp1_look.py [--stage s104 ...] [--out <game>\\nativePC\\lpc] [--identity]
      --identity  identity curves with the fixed exposure (the fit's input; LP1Filter on = "neutral")
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, env_mod

FIT = os.path.join(HERE, "lp1_look_fit.json")
XS = [0.0, 0.04, 0.10, 0.20, 0.33, 0.50, 0.72, 1.0]
# fixed exposure where env_mod.EXPOSURE_FIX has none: the median of LP2's own adapted luminance over the matched views
# in today's look (uToneMapControl mCurLuminance, work\\scratch\\lumen3\\look\\curlum.py), so the stage keeps its
# usual brightness without the swings
# (the median over views below LP2's 3.0 clamp: dark views sat at the clamp and would set a glaring exposure)
LOOK_LUM = {"s102": 1.44, "s105": 1.68, "s106": 1.75, "s121": 3.0, "s123": 2.5, "s124": 1.71,
            # Lumen3 2026-11-08 (Eye: s104 snow slopes flat white): at the Filter data's 2.3 LP2's tone mapping already
            # clips the lit snow slope (s12: 44 % of the frame at 255, filter off); 2.0 clips nothing there (p95 220),
            # and the curves (refitted on 2.0) bring the brightness back with the snow's texture and LP1's blue
            "s104": 2.0}
# Lumen3 2026-11-08 (Eye's visual review), measured against real LP1 at matched views:
#   charlight (rig, stage): scale of the dynamic lights on characters: LP2's human light rig (groups 0x10000 /
#     0x200000, 1-08's daylight values) and LP1's converted group-0x2000 lights (env_mod --light-scale 1.5). s223's dark
#     facility: our player was self-lit (jacket p97 234 vs LP1 102); rig 0.3 / stage 0.5 gives LP1's (p97 ~105).
#   bloom (threshold, r, g, b): LP1's own bloom (env scheduler uToneMapFilter: s111 threshold 2.0, BloomScale 1.2,
#     white), which "filters off" had switched off (threshold 1000): the hive core's glow. LP2's HDR scene is 2.48x
#     LP1's (LP2 middle grey = 2.48 x LP1's, Lumen2), so LP1's 2.0 is 0.8 here; measured at s111 z_entry: hive core
#     mean 158 (LP1 161; no bloom 134, LP2-scale 2.0: 136, 0.6: 175 with a halo LP1 doesn't have).
# Lumen4 2026-11-24: with Tex's object light gain 0.5 (env_mod.LIGHT_SCALE, LP1's x0.5 HDR encode) and LP1's point
#   lights now at the same 0.5 (env_mod --point-light-scale), the stage part needs no extra scale (1); the 0.5 here had
#   halved them again (player 0.73-0.91 x LP1's mean luma at s0 / s1 / s2 / s5). The LP2 human rig (1-08's daylight
#   rig, which LP1 doesn't have) stays at 0.3: player mean luma 0.82-1.06 x LP1's at those views
#   (work\scratch\lumen4\sweep3).
LOOK_EXTRA = {
    "s223": dict(charlight=(0.0, 1.0)),   # Look9 2026-12-23: rig 0 as s104; Wayne closer to LP1 in 5 of 5 views
    # Lumen4 2026-11-24: Mission 1 the same way: LP1's player is a dark silhouette in s104's blizzard and s111's caves,
    #   ours at rig 1 was lit pale (s111 start 2.4 x LP1's mean luma, 0.9 x at 0.3; crops scratch\lumen4\crops104 / 111)
    # Lumen13 2026-12-02: s104's garage lamps bloom as LP1's (LP1 s104 bloom threshold 0.8, soft knee: big white halos
    #   with streaks around each ceiling lamp). LP2's hard knee at LP1's level (0.32 here) blows the outside snow white,
    #   so: the lamp lightmaps x8 (stage_mod.LAMP_LM_GAIN) and threshold 1.0 with colour 3: only the lamps pass it
    #   (r14 |dY| 13.0 -> 11.3, r16 16.2 -> ~17; outside start / z_roof_top +1.8 / 0.0 luma). LP1's halo is still wider.
    # Lumen17 2026-12-04: that halo / streaks / pillar light is NOT LP1's bloom: it is the effect set s10400 (one
    #   uPlanetEffectField per lamp; hiding it in real LP1 leaves a plain grey grille), now converted at the lamps
    #   (lp1_effects GENERATOR_POINTS). LP1's own tone-map bloom adds almost nothing in the garage (r14 / r15 / r17 bloom
    #   on - off: mean +0.06 levels, p99 +3), so no LP2 bloom on s104 (and no lamp lightmap gain, stage_mod).
    # Look9 2026-12-23: rig 0 = LP1's rule (LP1 has no such rig). The 0.3 stood in for LP1's own lights at a quarter of
    #   their value; at full value (env_mod LIGHT_SCALE 1.0) Wayne was near white in the garage, where LP1 has him near black.
    "s104": dict(charlight=(0.0, 1.0)),
    "s111": dict(bloom=(0.8, 1.2, 1.2, 1.2), charlight=(0.0, 1.0)),   # Look9 2026-12-23: rig 0; closer by eye in 3 of 3 views, by box mean in 1
}


# Lumen8 2026-11-29 (Chris 2026-11-29: "LP1 auto exposure on LP1 maps"; LP2 chapters keep LP2's own): LP1's per-view
# exposure on every LP1 stage with a look. LP1's uToneMapFilter adapts: picture x mMiddleGray / clamp(La, mMinLimit,
# mMaxLimit) (s111 0.22 / 0.18 / 1.1, s104 0.6 / 0.35 / 1.0, s223 0.25 / 0.12 / 1.0: the stage's env scheduler, read here
# with env_mod.lp1_env). La measured in real LP1 (LP1r) by pinning min = max = X in the same paused frame
# (work\scratch\lumen8\lp1exp.py / lafit.py / fitall.py) against LP2's own measured mAvgLuminance M (uToneMapControl
# +0x44, the inverse of the scene luminance) at the same views: La = clamp(c x M^-k, floor, ceil).
#   s111 (30 views): k 0.6, c 0.607, floor 0.21 (log rms 0.088; constant 0.119); with k = 1: c 1.105, rms 0.090
#   s104 (25 views): k 0.85, c 0.951, floor 0.415 (rms 0.086; constant 0.207); with k = 1: c 1.041, rms 0.088
#   s223 (12 views): k 1, c 1.17, floor 0.12 = mMinLimit (rms 0.035): only cp1 / s0 (the lit rooms) above the floor
# LP1's own law is k = 1 (Reinhard). Stages without an LP1 measurement (Mission 2): k 1, c 1.10 (the three stages' c at
# k = 1), floor / ceil = the stage's own mMinLimit / mMaxLimit. The DLL line: exposure = lum x (clamp(M, Mlo, Mhi) /
# Mref)^k, Mlo = (c / ceil)^(1 / k), Mhi = (c / floor)^(1 / k); Mref = the geometric mean of clamp(M) over the stage's
# review views in ours (ADAPT_MREF, measured with work\scratch\lumen8vg111.py; the look fit was made at the fixed
# exposure, so its average brightness stays).
# [LP1Look] Adapt=0 = the fixed exposure everywhere.
ADAPT_GENERIC = dict(k=1.0, c=1.10)
ADAPT_FIT = {"s111": dict(k=0.6, c=0.607, floor=0.21, mref=5.28),
             "s104": dict(k=0.85, c=0.951, floor=0.415, mref=2.304),
             "s223": dict(k=1.0, c=1.17, floor=0.12, mref=9.12)}
# Mission 2 (not checked against LP1; per-view swing -0.9 .. +0.9 EV with LP1's limits): the geometric mean of clamp(M)
# over the stage's review views (lp1ref\views\<stage>.txt) in ours, 2026-11-29
ADAPT_MREF = {"s102": 2.19, "s105": 2.51, "s106": 2.44, "s121": 6.92, "s123": 2.45, "s124": 1.78}
ADAPT_TAU = 0.5
# Share of LP1's measured swing (x k in the line). The look fits were made at the fixed exposure against real LP1, so
# where our scene's room-to-room contrast already differs from LP1's raw one the full law double-counts: s223's lit rooms
# (cp1 / s0) matched LP1 at the fixed exposure and went 68 / 61 -> 48 / 47 (LP1 70 / 61) with the full law; s104's lit
# slopes went 15-25 levels under LP1 while its dark views came up to LP1's. Tuned on the review views (1 = LP1's law).
# Lumen9 2026-11-29: s104 refitted with the adaptation on (identity curves + LP1's law at strength 1: pre curve and inside
# curves from rv_IA, work\\scratch\\lumen9\\fit9.py), so s104 runs LP1's full law: review 155.6 / 0.371 / 8.3 ->
# 116.6 / 0.364 / 6.4 (score sum / FLIP / |luma|). s223 stays at 0.25: refitted the same way at strength 1 it got worse
# (53.1 / 0.298 / 8.6 -> 57.2 / 0.308 / 10.7): LP1's law darkens the lit rooms (cp1 / s0 62 / 57 -> 47 / 47, LP1 70 / 61)
# while our dark corridors stay brighter and more contrasty than LP1's (start p95 76-84 vs 50, std 20-24 vs 13), so no
# single curve fits both: a lighting difference between rooms, not the grade.
ADAPT_STRENGTH = {"s104": 1.0, "s223": 0.25, "s111": 1.0}
ADAPT_STRENGTH_DEFAULT = 0.5   # Mission 2 (not reviewed with the adaptation on): half LP1's swing, as s104


# Look8 2026-12-22 / Look9 2026-12-23: LP1's own exposure and curve, on by default ([LP1Look] LP1Exposure=0 = the fitted
# curves of lp1_look.txt); lp1_look_exp.txt. All of it measured in real LP1 (s104, effects removed, uToneMapFilter poked:
# manual and pinned exposures 1 / 0.85 / 0.7 / 0.55, no picture noise; work\scratch\look9\tm_lp1.py, gs3.py):
#   - exposure = 0.6 / La, La = the LOGARITHMIC average of the picture with every pixel limited to 0.35..1 first (shader
#     0x46a50 / 0x473f4). A natural picture is pixel for pixel the one pinned at La. The tone map itself is linear (W = 1).
#   - behind it LP1 does not clip at 180 / 150 x 1.2 as its level correct reads: it rolls off to white (LP1_CURVE; the same
#     curve explains all pins of three views, rms 0.6 / 0.6 / 1.1 levels in R / G / B). Where the roll-off is computed was
#     not found in the code. A hard clip gave twice LP1's pure white.
#   - meter: La = average(0.670 x light), +- 2.2 % over 13 views (light = LP1_CURVE's axis at La 1, / 0.6). Ours read 2 %
#     less than LP1 at the same 12 cameras, so 0.687 here (then -3..+4 % per view).
# unit = Lumen2's exposure ratio of the two games (2.48, scenery at 1.2) x 1.2; LP1_CURVE_GAIN = LP1's light / ours at the
# same exposure (median of 12 views, look9\la10.py). mc (only without a compute shader) = La x our M, median of 15 views.
LP1_EXPOSURE = {"s104": dict(unit=2.976, mc=1.078, meter=0.687)}
# Look9 2026-12-24, Mission 2: the same rule with the stage's own numbers. LP1_CURVE with s104's level correct taken out again is one
# curve for R, G and B (LP1_PRE: straight up to 0.45, then a soft shoulder; the channels differ by a factor only), so the roll-off
# sits BEFORE the level correct and belongs to LP1's tone map, not to s104. Every other stage = its own uLevelCorrectFilter over
# LP1_PRE, its own mMiddleGray / limits. The unit and the meter's factor are the two games' scene units, not s104's.
LP1_EXPOSURE.update({s: LP1_EXPOSURE["s104"] for s in ("s102", "s105", "s106", "s121", "s123", "s124")})
LP1_PRE = ([0.0, 0.06, 0.12, 0.18, 0.26, 0.34, 0.42, 0.5, 0.58, 0.66, 0.74, 0.82, 0.9, 0.98, 1.06, 1.14, 1.2, 1.3, 1.4],
           [0.0, 0.058, 0.120, 0.188, 0.270, 0.348, 0.424, 0.495, 0.562, 0.624, 0.682, 0.729, 0.770, 0.795, 0.815, 0.833, 0.845, 0.86, 0.87])   # above 0.83: guessed on (s104 is white there; s102 / s105 / s106 need 0.857 and do reach white)
LP1_PRE_GAIN = (0.999, 1.051, 1.074)   # LP1_CURVE_GAIN x the channel's factor in LP1_CURVE (1, 0.94, 0.925)
LP1_CURVE_GAIN = (0.999, 1.118, 1.161)
LP1_CURVE_U = [0.0, 0.06, 0.12, 0.18, 0.26, 0.34, 0.42, 0.5, 0.58, 0.66, 0.74, 0.82, 0.9, 0.98, 1.06, 1.14, 1.22, 1.3]
LP1_CURVE = (      # light -> LP1's displayed level, R / G / B
    [0.0, 0.9, 4.6, 13.0, 26.7, 44.4, 65.9, 89.9, 116.1, 143.2, 170.6, 195.4, 217.7, 236.4, 249.7, 255.0, 255.0, 255.0],
    [0.0, 3.5, 10.2, 19.6, 35.2, 53.7, 74.2, 96.0, 118.5, 140.9, 163.2, 184.5, 203.5, 220.0, 234.1, 245.0, 252.3, 255.0],
    [0.0, 4.8, 13.1, 23.9, 40.6, 59.9, 80.0, 101.4, 122.9, 143.7, 164.2, 183.6, 201.5, 216.2, 230.4, 240.7, 248.7, 255.0])
LP1_CURVE_MAX = 1.25      # LP2's curve ends at 1: LP1 is white only here, so the exposure is divided by it
# LP2's curve is straight between 8 points: these positions miss LP1_CURVE least (1.8 levels at most)
LP1_EXPOSURE_XS = [0.0, 0.0857, 0.2199, 0.3709, 0.6051, 0.7526, 0.8632, 1.0]
LP1_EXPOSURE_XS_W = [0.0, 0.04, 0.1, 0.2, 0.35, 0.55, 0.8334, 1.0]   # the points w_out_lp1exp was measured at
# LP1's uShadow mShadowColor (rgb, a): ground in cast shadow = lit x (1 - a) + rgb x a. LP2 used min(light map, ambient)
# instead: near-black shadows (s104 22 / 48 / 60, LP1 67 / 109 / 146). s111 has its shadows off (stage flag).
LP1_SHADOW_STAGES = ("s104", "s102", "s105", "s106", "s121", "s123", "s124")


# Look9 2026-12-23: scenery with LP1's own light-map scale (stage_mod.LP1_OWN_LM_STAGES) is 1.2 darker than the one the
# fits were made on: the same picture needs 1.2 x the exposure, and M (the inverse of the picture's average) reads 1.2 x.
# Only for looks fitted on the old light (own list, so a stage can join LP1_OWN_LM_STAGES without this: s111, Hive10).
LP1_OWN_LIGHT_LOOK = {"s104", "s102", "s105", "s106", "s121", "s123", "s124"}


def own_light(stage):
    sm = env_mod.stage_mod
    return sm.TEMPLATE_LM_SCALE if stage in sm.LP1_OWN_LM_STAGES and stage in LP1_OWN_LIGHT_LOOK else 1.0


def adapt_line(stage, lum):
    try:
        tm = env_mod.lp1_env(stage).get("tonemap") or {}
    except Exception:   # noqa: BLE001 (no LP1 env scheduler for the stage: no adaptation)
        return None
    if not tm.get("mMinLimit") or not tm.get("mMaxLimit"):
        return None
    f = ADAPT_FIT.get(stage)
    g = ADAPT_GENERIC
    k = f["k"] if f else g["k"]
    c = f["c"] if f else g["c"]
    floor = f["floor"] if f else tm["mMinLimit"]
    ceil = tm["mMaxLimit"]
    lo, hi = (c / ceil) ** (1.0 / k), (c / floor) ** (1.0 / k)
    mref = f["mref"] if f else ADAPT_MREF.get(stage)
    if not mref:   # no M measured in ours: no adaptation (a guessed Mref would shift the whole stage)
        return None
    k_line = k * ADAPT_STRENGTH.get(stage, ADAPT_STRENGTH_DEFAULT)   # the clamp points stay LP1's (where La meets its limits)
    o = own_light(stage)
    return "adapt %g %g %g %g %g" % (round(k_line, 3), round(mref * o, 3), round(lo * o, 3), round(hi * o, 3), ADAPT_TAU)


def stage_lum(stage, fit):
    lum = _fit_lum(stage, fit)
    return lum and round(lum * own_light(stage), 4)


def _fit_lum(stage, fit):
    if stage in LOOK_LUM:   # Lumen3 2026-11-08: the look's own exposure wins over the Filter data's (s104)
        return LOOK_LUM[stage]
    if stage in env_mod.EXPOSURE_FIX:
        return env_mod.EXPOSURE_FIX[stage]["lum"]
    return fit.get("lum")


# Lumen7 2026-11-28: LP1's own grade outside. A CDF fit of our hazy frames onto LP1's learned a concave top (our snow
# and the camera-weather haze squeezed into 180-200: an even grey veil), where LP1's uLevelCorrectFilter is convex there
# (gain inWhite / outWhite, then x^(1 / gamma) per channel: it spreads the top, so LP1's haze reads as bright patches over
# crisp snow). "lp1grade" in lp1_look_fit.json = LP1's level-correct values + a "pre" curve (our identity-look picture
# -> LP1's picture before its level correct, CDF per channel on scene-only frames: weather hidden in both games); the
# outside curves are LP1's formula over the pre curve at "xs" (the DLL keeps one x set per channel for out and in, so
# the inside curves and the pixel-mass weights are resampled at those points). Fit: work\scratch\lumen7\mkgrade.py.
def lc_eval(lc, c, x):
    inB, inW, oB, oW = lc["inB"][c] / 255.0, lc["inW"][c] / 255.0, lc["outB"][c] / 255.0, lc["outW"][c] / 255.0
    t = min(1.0, max(0.0, (x - inB) / (inW - inB) * (oW - oB) + oB))
    return t ** (1.0 / lc["gamma"][c]) if t > 0 else 0.0


def interp(x, xs, ys):
    if x <= xs[0]:
        return ys[0]
    for i in range(len(xs) - 1):
        if x <= xs[i + 1]:
            d = xs[i + 1] - xs[i]
            return ys[i] + (ys[i + 1] - ys[i]) * ((x - xs[i]) / d if d > 1e-9 else 1.0)
    return ys[-1]


def rebin(w, old, new):
    """pixel mass at the old x points -> the new ones (split linearly between the two nearest new points)"""
    out = [0.0] * len(new)
    for x, m in zip(old, w):
        for i in range(len(new) - 1):
            if x <= new[i + 1] or i == len(new) - 2:
                t = min(1.0, max(0.0, (x - new[i]) / (new[i + 1] - new[i])))
                out[i] += m * (1 - t); out[i + 1] += m * t
                break
    return out


def with_lp1_grade(fit):
    g = fit.get("lp1grade")
    if not g:
        return fit
    old, xs = fit.get("xs", XS), g["xs"]
    f = dict(fit, xs=xs)
    f["out"] = [[min(1.0, lc_eval(g["lc"], c, interp(x, g["pre_xs"], g["pre"][c]))) for x in xs] for c in range(3)]
    f["inside"] = [[interp(x, old, ys) for x in xs] for ys in fit["inside"]]
    for k in ("w_out", "w_in"):
        if fit.get(k):
            f[k] = rebin(fit[k], old, xs)
    return f


def balanced(curve, xs):
    """heights at xs for the straight pieces that miss curve least (least squares; the two ends exact)"""
    import numpy as np
    x = np.linspace(xs[0], xs[-1], 2000)
    base = np.stack([np.interp(x, xs, row) for row in np.eye(len(xs))], 1)
    y = np.array([curve(q) for q in xs])
    fixed = [0, len(xs) - 1]
    free = [i for i in range(len(xs)) if i not in fixed]
    want = np.array([curve(q) for q in x]) - base[:, fixed] @ y[fixed]
    y[free] = np.linalg.lstsq(base[:, free], want, rcond=None)[0]
    return [float(min(1.0, max(0.0, q))) for q in y]


LEVELS = {}   # LP1's uLevelCorrectFilter per stage, read once


def lp1_curve(stage, c, x):
    """LP1's displayed level (0..1) for our exposed light x (1 = LP1_CURVE_MAX)"""
    if stage != "s104":   # Look9 2026-12-24
        lv = LEVELS[stage] if stage in LEVELS else LEVELS.setdefault(stage, env_mod.lp1_env(stage)["levels"])
        lc = dict(inB=lv["mInputBlack"], inW=lv["mInputWhite"], outB=lv["mOutputBlack"], outW=lv["mOutputWhite"], gamma=lv["mInputGamma"])
        return lc_eval(lc, c, interp(x * LP1_CURVE_MAX * LP1_PRE_GAIN[c], *LP1_PRE))
    return interp(x * LP1_CURVE_MAX * LP1_CURVE_GAIN[c], LP1_CURVE_U, LP1_CURVE[c]) / 255


def best_xs(curves):
    """the 8 points of LP2's straight-piece curve that miss the three curves least (one set for all channels), the miss"""
    import numpy as np
    x = np.linspace(0, 1, 500)
    want = np.array([[f(q) for q in x] for f in curves])

    def miss(xs):
        base = np.stack([np.interp(x, xs, row) for row in np.eye(8)], 1)
        ends = want[:, [0, -1]] @ base[:, [0, 7]].T
        y = np.linalg.lstsq(base[:, 1:7], (want - ends).T, rcond=None)[0]
        return np.abs(base[:, 1:7] @ y + ends.T - want.T).max()

    xs, step = list(LP1_EXPOSURE_XS), 0.08
    low = miss(xs)
    while step > 0.004:
        moved = False
        for i in range(1, 7):
            for d in (-step, step):
                t = xs[:i] + [round(xs[i] + d, 4)] + xs[i + 1:]
                if t[i - 1] + 0.01 < t[i] < t[i + 1] - 0.01 and miss(t) < low - 1e-5:
                    xs, low, moved = t, miss(t), True
        if not moved:
            step /= 2
    return xs, low


def with_lp1_exposure(stage, fit):
    """LP1's measured curve, inside as outside: LP1 has one curve and one exposure rule for the whole stage"""
    old, xs = fit.get("xs", XS), LP1_EXPOSURE_XS
    curves = [lambda x, c=c: lp1_curve(stage, c, x) for c in range(3)]
    if stage != "s104":
        xs = best_xs(curves)[0]
    f = dict(fit, xs=xs)
    f["out"] = f["inside"] = [balanced(q, xs) for q in curves]
    if fit.get("w_in"):
        f["w_in"] = rebin(fit["w_in"], old, xs)
    if fit.get("w_out_lp1exp"):
        f["w_out"] = rebin(fit["w_out_lp1exp"], [w / LP1_CURVE_MAX for w in LP1_EXPOSURE_XS_W], xs)
        if fit.get("w_in") == fit.get("w_out"):      # Mission 2's fits never had their own indoor views
            f["w_in"] = f["w_out"]
    elif fit.get("w_out"):
        f["w_out"] = rebin(fit["w_out"], old, xs)
    return f


def text(stage, fit, identity=False, test_exp=False):
    """test_exp = the look with LP1's own exposure (lp1_look_exp.txt, [LP1Look] LP1Exposure=1)"""
    lum = stage_lum(stage, fit)
    tm = (env_mod.lp1_env(stage).get("tonemap") or {}) if stage in LP1_EXPOSURE else {}
    exp = stage in LP1_EXPOSURE and "mMinLimit" in tm and not identity and test_exp
    if not identity:
        fit = with_lp1_exposure(stage, fit) if exp else with_lp1_grade(fit)
    xs = fit.get("xs", XS)
    lines = ["# LP1 look for %s (lp1_look.py, Lumen3 2026-11-07): %s" % (stage, "identity curves (fit input)" if identity else fit.get("note", "")),
             *(["# " + fit["lp1grade"]["note"]] if fit.get("lp1grade") and not identity else []),
             "# views %s; dropped %s" % (" ".join(fit.get("views", [])), " ".join(fit.get("dropped", [])) or "none")]
    if lum:
        lines.append("lum %g" % lum)
    ex = LOOK_EXTRA.get(stage, {})
    if ex.get("charlight"):
        lines.append("charlight %g %g" % ex["charlight"])
    if ex.get("bloom"):
        lines.append("bloom %g %g %g %g" % ex["bloom"])
    al = adapt_line(stage, lum) if not identity else None   # Lumen8 2026-11-29 (identity = the fit input: fixed lum)
    if al:
        lines.append(al)
    if exp:   # Look8 2026-12-22
        x = LP1_EXPOSURE[stage]
        lines.append("lp1exp %g %.4g %.4g %.4g %g" % (x["unit"] / LP1_CURVE_MAX, tm["mMiddleGray"], tm["mMinLimit"], tm["mMaxLimit"], x["mc"]))
        # Look9 2026-12-23: LP1's average (lp1_meter.cpp) instead of LP2's; the last number divides the picture in lp1exp's
        # units: LP1's meter factor, undone for LP1_CURVE_MAX, our light's gain weighted as the luminance. lp1exp's mc only
        # counts without a compute shader.
        gain = sum(w * k for w, k in zip((0.2125, 0.7154, 0.0721), LP1_CURVE_GAIN))
        lines.append("lp1meter %.4g %.4g %.4g" % (tm["mMinLimit"], tm["mMaxLimit"], 1 / (x["meter"] * gain * LP1_CURVE_MAX)))
    if stage in LP1_SHADOW_STAGES and not identity:
        sc = (env_mod.lp1_env(stage).get("shadow") or {}).get("color")
        if sc:
            lines.append("shadow %g %g %g %g" % tuple(sc))
    # Lumen8 2026-11-29: the converted sea (stage_mod's unlit ocean plane) scrolls at LP1's OceanWater mBumpSpeed
    if stage in env_mod.stage_mod.OCEAN_LOOK_STAGES:
        oc = env_mod.lp1_ocean(stage)
        if oc and oc.get("normal") and any(oc.get("bump_speed", [0, 0])):
            lines.append("ocean %g %g" % tuple(oc["bump_speed"]))
    for zone, key in (("out", "out"), ("in", "inside")):
        for c, ys in zip("RGB", fit[key]):
            ys = xs if identity else ys
            lines.append("%s %s %s %s" % (zone, c, " ".join("%.5f" % x for x in xs), " ".join("%.5f" % y for y in ys)))
    # pixel mass at the curve points (the zone's fit views): FilterGamma keeps the mean output luma with these
    for zone, key in (("out", "w_out"), ("in", "w_in")):
        if fit.get(key):
            lines.append("w %s %s" % (zone, " ".join("%.5f" % x for x in fit[key])))
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", nargs="*")
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--identity", action="store_true")
    a = ap.parse_args()
    fits = json.load(open(FIT)) if os.path.exists(FIT) else {}
    stages = a.stage or sorted(fits)
    for st in stages:
        fit = fits.get(st) or dict(xs=XS, out=[XS] * 3, inside=[XS] * 3)
        if st not in fits and not a.identity:
            print("%s: no fit in lp1_look_fit.json (use --identity for the neutral file)" % st)
            continue
        d = os.path.join(a.out, st, "env")
        os.makedirs(d, exist_ok=True)
        p = os.path.join(d, "lp1_look.txt")
        tmp = p + ".tmp"
        open(tmp, "w", newline="\r\n").write(text(st, fit, a.identity))
        os.replace(tmp, p)   # a new file: never writes through a game copy's hard link
        if st in LP1_EXPOSURE:   # Look8 2026-12-22: the look for [LP1Look] LP1Exposure=1
            q = os.path.join(d, "lp1_look_exp.txt")
            open(q + ".tmp", "w", newline="\r\n").write(text(st, fit, a.identity, test_exp=True))
            os.replace(q + ".tmp", q)
        print("%s: %s (exposure %s)" % (st, p, stage_lum(st, fit)))


if __name__ == "__main__":
    main()
