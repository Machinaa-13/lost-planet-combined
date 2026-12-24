"""LP1 cut-scene post filters LP2 has no match for -> nativePC\\lpc\\demo\\<demo>\\lp1_post.txt (Cine9, 2026-12-02).
Python 3 stdlib only.

  python lp1_demo_post.py [d22x00 ...] --out <folder>   an lpc folder (default demos: the six of Mission 0/1)
  python lp1_demo_post.py [d22x00 ...] --out LP2x        a test copy's
  python lp1_demo_post.py [d22x00 ...] --list            print the keys, write nothing
There is no default target (Room1 2026-12-22: a bare run wrote to game\\LP2): merge\\install.py and build_all.py name
game\\LP2\\nativePC\\lpc themselves, the merge train its data folder. In a folder called lpc a demo that isn't
converted is skipped; any other folder gets the demo folders it needs.

LP1 demos key these uFilter records (notes\\engine\\rendering.md "LP1 cut-scene post filters (Cine9)",
notes\\lp1-rules\\look.md section 1). LP2 has no uColorSpaceFilter / uHSVFilter, its uTVNoiseFilter draws no
scanlines (and renders the frame at half height while on), and its uFeedbackBlurFilter drew nothing for Cine2; so
the DLL (src\\lp1\\lp1_demopost.cpp) runs LP1's own pixel shaders (shader10.arc XfFilter, ported) on the finished
frame at Present, in LP1's priority order:
  uColorSpaceFilter   out = M (rgb, 1); M = diag(mScale) x euler(mAngle) (LP1 0x005820D0 / 0x00642640)
  uTVNoiseFilter      YCbCr noise, scanlines (mask rows of mScanlineSize px, x (1 - alpha)), HSync shock
  uHSVFilter          h += hue / 360, s = sat(s + mShiftSaturation), v += mShiftValue (LP1 0x00581100)
  uRadialBlurFilter   mean of mSamples taps from the centre (start + width x i / (n - 1)), bright pass, over the frame
  uHazeFilter         uv + (fbm(offset), fbm(offset + 0.5)) x 2 - 1) x mHazeScale; offset += mDirection x mSpeed a tick
                      (LP1 0x0059B6E0 / 0x0059B8A0, PS 0x9938); d22x00 keys mNoiseTexScale 0: the whole frame weaves
  uFeedbackBlurFilter lerp(frame, mean of 16 radial taps of the LAST output, mAlpha) (LP1 0x00592900)
  uVolumeNoiseFilter  lerp(frame, mColor.rgb, max(fbm(view ray x mTexScale + offset) + mBias, 0) x ease(depth) x
                      mColor.a); offset += mDirection x mSpeed a tick (+ eye move x mMoveScale / 1280), wrapped to +-1;
                      ease = Bezier(0, e.x, e.y, 1) of the hardware depth around mDepthCenter (LP1 0x0058BFF0 /
                      0x0058D020, PS 0x79e0; Cine10)
Lines (a line holds from its frame; lerp 1 = toward the next line of its kind, LP1's key flag; on = Trans):
  prio <kind> <index> <LP1 mPriority>   (kind lc = the demo's uLevelCorrectFilter: passes LP1 draws before it are
                                         left out, since ours run after our grade; d22x06's HSV 20 < 32)
  cs <frame> <lerp> <on> ax ay az sx sy sz
  tv <frame> <lerp> <on> power croma scaleY scaleCrCb size alpha hsync vsync shockFreq shockDetail hBlank vBlank
     blank blankSpeed blankAlpha blankSize randomUV
  hsv <frame> <lerp> <on> hue sat value
  rb <index> <frame> <lerp> <on> samples start width cx cy threshold
  fb <index> <frame> <lerp> <on> start width cx cy alpha reset
  hz <frame> <lerp> <on> noiseTexScale hazeScale dirx diry dirz speed moveScale   (uHazeFilter, d22x00's film weave)
  vn <frame> <lerp> <on> r g b a texScale bias easeX easeY depthCenter dirx diry dirz speed moveScale   (d22x01)
  gl <frame> <lerp> 1 star threshold offset rgb scale inclination bloom threshold offset rgb scale starSat   (LP1's uToneMapFilter
      glare, Room1 2026-12-23: the star filter and the soft bloom, drawn by src\\lp1\\lp1_glare.cpp before our grade;
      star / bloom = 1 where LP1 has it on and GLARE below uses it;
      starSat = mStarHSV's saturation shift, d70000 0.168)
  lcg <frame> <lerp> inBlack rgb inWhite rgb gamma rgb outBlack rgb outWhite rgb   (LP1 units; only in a demo with a
      pass before its level correct: the DLL then draws the level correct at Present, in LP1's order)
"""
import argparse, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_demo, lp1_demo_fog

B = "\\"
STOP = os.path.join(mtlib.WORK, "STOP")
# class -> (line kind, [(field, default)]) in line order
FIELDS = {
    "uColorSpaceFilter": ("cs", [("mAngle", (0.0, 0.0, 0.0, 0.0)), ("mScale", (1.0, 1.0, 1.0, 0.0))]),
    "uTVNoiseFilter": ("tv", [("mNoisePower", 0.0), ("mNoisePowerCroma", 0.0), ("mScaleY", 1.0), ("mScaleCrCb", 1.0),
                              ("mScanlineSize", 1), ("mScanlineAlpha", 0.0), ("mHSyncNoiseAmplitude", 0.0),
                              ("mVSyncNoiseAmplitude", 0.0), ("mShockNoiseFreq", 0.0), ("mShockDetailReduction", 1.0),
                              ("mHSyncBlankWidth", 0.0), ("mVSyncBlankWidth", 0.0), ("mEnableBlankScan", 0),
                              ("mBlankSpeed", 0.0), ("mBlankAlpha", 0), ("mBlankSize", 0.0), ("mRandomUVOffset", 1)]),
    "uHSVFilter": ("hsv", [("mShiftHue", 0.0), ("mShiftSaturation", 0.0), ("mShiftValue", 0.0)]),
    "uRadialBlurFilter": ("rb", [("mSamples", 16), ("mBlurStart", 1.0), ("mBlurWidth", 0.0), ("mCenter", (0.5, 0.5, 0.0, 0.0)),
                                 ("mBrightThreshold", 0.0)]),
    "uHazeFilter": ("hz", [("mNoiseTexScale", 0.0), ("mHazeScale", 0.0), ("mDirection", (0.0, -1.0, 0.0, 0.0)),
                            ("mSpeed", 0.0), ("mMoveScale", 0.0)]),
    "uFeedbackBlurFilter": ("fb", [("mBlurStart", 1.0), ("mBlurWidth", 0.0), ("mCenter", (0.5, 0.5, 0.0, 0.0)),
                                   ("mAlpha", 0.0), ("mReset", 0)]),
    # Cine10 2026-12-03: d22x01's green noise haze (LP1 0x0058BFF0 / update 0x0058D020, PS 0x79e0)
    "uVolumeNoiseFilter": ("vn", [("mColor", (1.0, 1.0, 1.0, 0.0)), ("mTexScale", 1.0), ("mBias", 0.0),
                                  ("mEaseCurve", (1.0, 1.0, 0.0, 0.0)), ("mDepthCenter", 0.5),
                                  ("mDirection", (0.0, 0.0, 1.0, 0.0)), ("mSpeed", 0.0), ("mMoveScale", 0.0)]),
}
# Room1 2026-12-23: which parts of LP1's glare a demo takes from lp1_glare.cpp (its values are LP1's own keys). Only the
# demos measured against LP1 are here; the others keep LP2's bloom as lp1_demo.py converts it.
# The bloom only where LP1's makes the picture more like LP1's; elsewhere our cut-scenes are as bright as LP1's without it, and
# LP2's bloom stays (d22x00 f6451 corridor floor 80 with it, LP1 65; d22x02 f126 monitor green 226, LP1 133: so not in d22x02).
# Spans are LP1's own keys: the hall (f1041-5666) and its lamps again from f6559.
GLARE = {"d22x00": ("star", "bloom"), "d70000": ("star", "bloom"), "d22x02": ("bloom",)}
# d70000 (Room1 2026-12-24): the lantern room only (f0-2032, LP1's own star key): red bars and an orange rim round the glass as in LP1;
# and the cup on the table (f5056-5115, one shot: distance to LP1 f5086 27.7 -> 19.6). Farther from LP1 in the other shots.
# d22x02 (Cine14 2026-12-24, m01-CS09): outside in the storm only, from the cut at 1895 (the cockpit before is right without)
BLOOM_SPANS = {"d22x02": ((1895, 1 << 30),), "d22x00": ((1041, 5667), (6559, 1 << 30)), "d70000": ((0, 2033), (5056, 5116))}
# LP1 keys the star on in f3528-3571 too (Gale at the open capsule, threshold 1.2). Our sky is brighter than LP1's there and passes the threshold:
# thin white crosses beside his coat and a yellow capsule, both not in LP1's f3549 / f3564. Off until the sky is LP1's.
STAR_OFF = {"d70000": ((3528, 3572),)}
GLARE_FIELDS = [("EnableStar", 0), ("mStarThreshold", 0.0), ("mStarOffset", 1.0), ("mStarColor", (1.0, 1.0, 1.0, 1.0)),
                ("StarScale", 1.0), ("StarInclination", 0.0), ("EnableBloom", 0), ("mBloomThreshold", 0.0),
                ("mBloomOffset", 1.0), ("mBloomColor", (1.0, 1.0, 1.0, 1.0)), ("BloomScale", 1.0),
                ("mEnableStarHSV", 0), ("mStarHSV", (0.0, 0.0, 0.0, 0.0))]
INDEXED = {"rb", "fb"}            # a demo may have several (d22x01: two feedback blurs)
DEFAULT_PRIO = {"rb": 4100}       # d22x00's RadialBlur_efc keys no mPriority (the other demos' radial blurs: 4100 / 16)
VEC = {"mAngle": 3, "mScale": 3, "mCenter": 2, "mDirection": 3, "mColor": 4, "mEaseCurve": 2}


def fmt(v):
    return "%.6g" % v


def glare_keys(name, s, i):
    """The gl lines of one uToneMapFilter record (LP1's star filter / soft bloom keys)."""
    use = GLARE.get(name, ())
    tr = {n: lp1_demo_fog.track(s, i, n) for n, _ in GLARE_FIELDS}
    out, prev = [], None
    keys = list(lp1_demo_fog.merge(tr, s.frames))
    for e in sorted({x for span in BLOOM_SPANS.get(name, ()) for x in span if 0 < x < s.frames}):   # Cine14: a span may start between LP1's keys
        at = max(k for k in range(len(keys)) if keys[k][0] <= e)
        if keys[at][0] != e:
            if keys[at][1]:
                raise ValueError("%s: bloom span edge %d inside a sliding key" % (name, e))
            keys.insert(at + 1, (e, keys[at][1], keys[at][2]))
    for f, lerp, v in keys:
        g = {n: v.get(n, d) for n, d in GLARE_FIELDS}
        if not any(a <= f < b for a, b in BLOOM_SPANS.get(name, ((0, 1 << 30),))):
            g["EnableBloom"] = 0
        if any(a <= f < b for a, b in STAR_OFF.get(name, ())):
            g["EnableStar"] = 0
        vals = [float(bool(g["EnableStar"]) and "star" in use), g["mStarThreshold"], g["mStarOffset"], *g["mStarColor"][:3],
                g["StarScale"], g["StarInclination"], float(bool(g["EnableBloom"]) and "bloom" in use), g["mBloomThreshold"],
                g["mBloomOffset"], *g["mBloomColor"][:3], g["BloomScale"], g["mStarHSV"][1] if g["mEnableStarHSV"] else 0.0]
        if g["mEnableStarHSV"] and (g["mStarHSV"][0] or g["mStarHSV"][2]):
            print("WARNING: %s: star hue / value shift %s is not drawn" % (name, g["mStarHSV"]))
        if prev and not prev[0] and not lerp and prev[1] == vals:
            continue
        prev = (lerp, vals)
        out.append("gl %d %d 1 %s" % (f, 1 if lerp else 0, " ".join(fmt(x) for x in vals)))
    return out


def post_keys(name):
    """(lines, frames) of a demo's LP1 post filter records."""
    src = lp1_demo.Source(name)
    s = lp1_demo.Sdl9(src.get("event" + B + name + B + name, b"SDL\0"))
    lines, count = [], {}
    for i in s.objects():
        c = s.cls(i)
        if c == "uLevelCorrectFilter" and "lc" not in count:
            # the grade's own priority: a pass LP1 draws BEFORE it (d22x06's HSV 20 < level correct 32) can't be
            # drawn at Present after our grade; the DLL leaves those out
            pv, _ = s.field(i, "mPriority")
            count["lc"] = 1
            lines.append("prio lc 0 %d" % (int(pv[0]) if pv else 5))
            continue
        if c == "uToneMapFilter" and name in GLARE and "gl" not in count:
            count["gl"] = 1
            lines += glare_keys(name, s, i)
            continue
        if c not in FIELDS:
            continue
        kind, fields = FIELDS[c]
        idx = count.get(kind, 0)
        count[kind] = idx + 1
        if kind not in INDEXED and idx:
            continue                   # one record of each colour filter (none of the six demos has two)
        pv, _ = s.field(i, "mPriority")
        lines.append("prio %s %d %d" % (kind, idx, int(pv[0]) if pv else DEFAULT_PRIO.get(kind, 0)))
        tr = {n: lp1_demo_fog.track(s, i, n) for n, _ in fields + [("Trans", 1)]}
        prev = None                    # (lerp, on, vals) of the last line written: drop repeats (merge() writes a
        for f, lerp, v in lp1_demo_fog.merge(tr, s.frames):   # stretch frame by frame when Trans steps meanwhile)
            vals = []
            for n, d in fields:
                x = v.get(n, d)
                if n in VEC:
                    vals += [float(a) for a in tuple(x)[:VEC[n]]]
                else:
                    vals.append(float(x))
            on = 1 if v.get("Trans", 1) else 0
            if prev and not prev[0] and not prev[1] and not on:
                continue               # off and still off: the values don't matter
            if prev and not prev[0] and not lerp and prev[1] == on and prev[2] == vals:
                continue
            prev = (lerp, on, vals)
            head = "%s %d" % (kind, idx) if kind in INDEXED else kind
            lines.append("%s %d %d %d %s" % (head, f, 1 if lerp else 0, on, " ".join(fmt(x) for x in vals)))
    # Cine9 2026-12-02: a pass LP1 draws BEFORE its level correct (d22x06: HSV 20 < 32) can only keep LP1's order if
    # the level correct runs in our Present pass too: then the DLL leaves only the "pre" curve in the area's colour
    # correct (lp1_interior.cpp) and draws LP1's level correct itself, keyed as lp1_look.txt's lc lines (lcg ...)
    lc_prio = next((int(l.split()[3]) for l in lines if l.startswith("prio lc ")), None)
    early = [l for l in lines if l.startswith("prio ") and not l.startswith("prio lc ") and lc_prio is not None
             and int(l.split()[3]) < lc_prio]
    if early:
        import lp1_demo_grade
        lc, _ = lp1_demo_grade.grade_keys(name)
        lines += ["lcg" + l[2:] for l in lc]
    return lines, s.frames


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("demos", nargs="*")
    ap.add_argument("--out", help="an lpc folder or a test copy's name (required unless --list)")
    ap.add_argument("--list", action="store_true", help="print the keys, write nothing")
    a = ap.parse_args(argv)
    if bool(a.out) == a.list:
        ap.error("nothing written: give --out <lpc folder or test copy>, or --list")
    names, listing, base, train = a.demos or lp1_demo.MISSION0, a.list, "", False
    if a.out and os.path.isabs(a.out):
        out = os.path.abspath(a.out)
        base, train = os.path.join(out, "demo"), os.path.basename(out).lower() != "lpc"
    elif a.out:
        if a.out == "LP2" or not a.out.startswith("LP2") or not os.path.isdir(os.path.join(mtlib.ROOT, "game", a.out)):
            ap.error("nothing written: --out takes a test copy (LP2b..LP2z) or a full folder path")
        base = os.path.join(mtlib.ROOT, "game", a.out, "nativePC", "lpc", "demo")
    for n in names:
        if os.path.exists(STOP):
            print("STOP file: stopping before", n)
            return 1
        try:
            lines, frames = post_keys(n)
        except FileNotFoundError as e:
            print("%s: %s" % (n, e))
            continue
        if listing:
            print("== %s (%d frames)" % (n, frames))
            print("\n".join(lines) if lines else "(no post filter keys)")
            continue
        d = os.path.join(base, n)
        if train:
            os.makedirs(d, exist_ok=True)
        if not os.path.isdir(d):
            print("%s: %s missing (convert the demo first: lp1_demo.py build %s)" % (n, d, n))
            continue
        p = os.path.join(d, "lp1_post.txt")
        body = ("# LP1 post filter keys of %s (lp1_demo_post.py; src\\lp1\\lp1_demopost.cpp)\n" % n) + "\n".join(lines) + "\n"
        with open(p + ".tmp", "w", newline="\n") as f:
            f.write(body)
        os.replace(p + ".tmp", p)   # a new file identity: never write through a hard link into another copy
        print("%s: %d post keys -> %s" % (n, len(lines), p))
    return 0


if __name__ == "__main__":
    sys.exit(main())
