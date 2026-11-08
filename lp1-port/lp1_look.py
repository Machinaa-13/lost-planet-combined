"""LP1's look on LP1 stages, matched to real LP1 (Lumen3, 2026-11-07). Python 3 stdlib only.

Chris (2026-11-07): "bring back the filters as long as you can make it look like LP1". Writes, per stage,
nativePC\\lpc\\<stage>\\env\\lp1_look.txt for the DLL (src\\lp1\\lp1_interior.cpp, [LP1Look] LP1Filter=1):

    lum <L>                      fixed exposure (uToneMapControl min = max luminance): no brightness swings with the
                                 view direction (Chris 2026-11-04 / 11-05); the stage's EXPOSURE_FIX, else LOOK_LUM
    out R|G|B x0..x7 y0..y7      display tone curves outside
    in  R|G|B x0..x7 y0..y7      inside (lp1_interior.py's zones; the DLL blends them over 0.75 s)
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
LOOK_LUM = {"s102": 1.44, "s105": 1.68, "s106": 1.75, "s121": 3.0, "s123": 2.5, "s124": 1.71}


def stage_lum(stage, fit):
    if stage in env_mod.EXPOSURE_FIX:
        return env_mod.EXPOSURE_FIX[stage]["lum"]
    return fit.get("lum") or LOOK_LUM.get(stage)


def text(stage, fit, identity=False):
    lum = stage_lum(stage, fit)
    xs = fit.get("xs", XS)
    lines = ["# LP1 look for %s (lp1_look.py, Lumen3 2026-11-07): %s" % (stage, "identity curves (fit input)" if identity else fit.get("note", "")),
             "# views %s; dropped %s" % (" ".join(fit.get("views", [])), " ".join(fit.get("dropped", [])) or "none")]
    if lum:
        lines.append("lum %g" % lum)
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
        print("%s: %s (exposure %s)" % (st, p, stage_lum(st, fit)))


if __name__ == "__main__":
    main()
