"""LP1 cut-scene post filters LP2 has no match for -> nativePC\\lpc\\demo\\<demo>\\lp1_post.txt (Cine9, 2026-12-02).
Python 3 stdlib only.

  python lp1_demo_post.py [d22x00 ...] --out LP2x        (default demos: the six of Mission 0/1)
  python lp1_demo_post.py [d22x00 ...] --out <folder>   (the merge train's data folder, lpc layout)
  python lp1_demo_post.py [d22x00 ...] --install         game\\LP2 itself (build_all.py / the installer only)
  python lp1_demo_post.py [d22x00 ...] --list            print the keys, write nothing
Without one of the three, or with an unknown option, nothing is written (Room1 2026-12-22: a bare run wrote to game\\LP2).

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
  lcg <frame> <lerp> inBlack rgb inWhite rgb gamma rgb outBlack rgb outWhite rgb   (LP1 units; only in a demo with a
      pass before its level correct: the DLL then draws the level correct at Present, in LP1's order)
"""
import os, sys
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
INDEXED = {"rb", "fb"}            # a demo may have several (d22x01: two feedback blurs)
DEFAULT_PRIO = {"rb": 4100}       # d22x00's RadialBlur_efc keys no mPriority (the other demos' radial blurs: 4100 / 16)
VEC = {"mAngle": 3, "mScale": 3, "mCenter": 2, "mDirection": 3, "mColor": 4, "mEaseCurve": 2}


def fmt(v):
    return "%.6g" % v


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


def main(argv):
    out_copy = None
    if "--out" in argv:
        k = argv.index("--out")
        out_copy = argv[k + 1]
        del argv[k:k + 2]
    listing, install = "--list" in argv, "--install" in argv
    bad = [a for a in argv if a.startswith("-") and a not in ("--list", "--install")]
    if bad or not (listing or install or out_copy) or (install and out_copy):
        print(__doc__)
        print("nothing written: " + ("unknown option %s" % " ".join(bad) if bad else
                                     "give --out <copy or folder>, --install or --list (one of them)"))
        return 0 if bad and set(bad) <= {"-h", "--help"} else 2
    names = [a for a in argv if not a.startswith("--")] or lp1_demo.MISSION0
    base = os.path.join(mtlib.ROOT, "game", out_copy or "LP2", "nativePC", "lpc", "demo")
    train = False
    if out_copy and os.path.isabs(out_copy):
        chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
        assert not os.path.abspath(out_copy).lower().startswith(chris.lower()), "--out never into game\\LP2"
        base, train = os.path.join(os.path.abspath(out_copy), "demo"), True
    elif out_copy:
        assert out_copy != "LP2" and out_copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z) or a folder"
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
    sys.exit(main(sys.argv[1:]))
