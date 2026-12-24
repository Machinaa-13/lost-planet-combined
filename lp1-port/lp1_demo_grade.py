"""LP1 cut-scene grade, exactly (Cine8, 2026-11-26). Python 3 stdlib only. No command line of its own: lp1_demo.py build
and lp1_demo_fog.py call look_text(name) for lpc\\demo\\<demo>\\lp1_look.txt.

LP1 grades every Mission 0/1 cut-scene with a uLevelCorrectFilter (+ a uHSVFilter, uToneMapFilter bloom) record in
the demo's own timeline (notes\\engine\\rendering.md "LP1 cut-scene grade, exactly (Cine8)"):
  LP1 uLevelCorrectFilter::draw 0x00582CF0 + the XfFilter pixel shader "FilterColorCorrect" (shader10.arc):
    t = saturate((x - inBlack) / (inWhite - inBlack) * (outWhite - outBlack) + outBlack);  out = t ^ (1 / gamma)
  per channel, the property setters (0x005835F0 ...) divide the 0..255 property values by 255. The output levels come
  before the gamma: d22x00's gamma (0.5, 0.58, 0.565) crushes red more than blue, which is what makes the troopers'
  purple-grey trousers (hm41-01_BM) navy in LP1.
We used tone curves fitted on matched frames instead (lp1_demo_look.json), and lp1_interior.cpp shaped them with
[LP1Look] FilterGamma / FilterSaturation (0.75 / 0.5, Chris's choice for the stages): half of LP1's channel split
was lost (purple trousers), the fitted curves clipped highlights to pure white (0.72 -> 0.98) where LP1 keeps a
blue-white, and LP1's level-correct black lift (outBlack 30 -> 50 in d22x01) was a fitted guess.

Lines written (lp1_interior.cpp reads them; older DLLs ignore all but lum / out):
  grade lp1                         LP1's own grade, frame by frame, no FilterGamma / FilterSaturation shaping
  lc <frame> <lerp> inBlack r g b  inWhite r g b  gamma r g b  outBlack r g b  outWhite r g b   (LP1 units)
  hsv <frame> <lerp> <on> <hue> <saturation> <value>   (LP1's uHSVFilter shift; not applied by the DLL yet)
  pre R|G|B x0..x7 y0..y7          our picture -> LP1's picture before its grade (lp1_demo_look.json "pre"; optional)
  lum <L>                           fixed exposure (lp1_demo_look.json)
  out R|G|B ...                     the old fitted curves, for a DLL without "grade lp1"
LP1DEMO_GRADE=fit writes the old file (fitted curves only), as does "grade": "fit" in a demo's lp1_demo_look.json entry
(d11x00, see its grade_note)."""
import json, os
import lp1_demo, lp1_demo_fog

B = "\\"
HERE = os.path.dirname(os.path.abspath(__file__))
LOOK = os.path.join(HERE, "lp1_demo_look.json")
MODE = os.environ.get("LP1DEMO_GRADE", "lp1")
# Cine9 2026-12-22 (m01-CS08): LP1's cut-scenes run WITHOUT tone mapping (uToneMapFilter EnableToneMapping 0 in all six
# demos' timelines), so exposure 1, no adaptation. In our units: uToneMapControl mMidGray 0.45 x lum = 1, lum 2.222. These demos
# get that instead of the fitted "lum" + "pre" of lp1_demo_look.json (fitted on pictures without LP1's occlusion and
# bloom: the curve lifted black to 0.083 and capped white at 0.887). Needs LP1's bloom (lp1_demo BLOOM_OFFSET_GAIN).
# LP1DEMO_EXPOSURE= (empty) = the fitted values.
# Redone 2026-12-23 at BrightnessLP1 1, only this changed: d22x06 mean error 9.9-13.2 (4 plays), fitted 14.0 and 17.1 (2 plays).
# Better in the bright parts and f526; f656's dark tones were nearer with the fitted curve (quarter point LP1 15, 10, fitted 15).
# d22x01 stays fitted (lum 2.59): at 2.222 its white ice wave turns grey (f476 green LP1 229, 179, fitted 215).
# d11x00 (Cine9 2026-12-23, m01-CS34): had no value and took the loaded stage's, so it changed with the stage it plays on (Mission 1's last
# stage, or Mission 2's by "restart the mission from the beginning"). LP1's rule is the same everywhere.
EXPOSURE_LP1 = set(filter(None, os.environ.get("LP1DEMO_EXPOSURE", "d22x06,d11x00").split(",")))
LUM_LP1 = 1.0 / 0.45
LC_FIELDS = ("mInputBlack", "mInputWhite", "mInputGamma", "mOutputBlack", "mOutputWhite")
LC_DEFAULT = {"mInputBlack": (0.0, 0.0, 0.0, 0.0), "mInputWhite": (255.0, 255.0, 255.0, 0.0),
              "mInputGamma": (1.0, 1.0, 1.0, 0.0), "mOutputBlack": (0.0, 0.0, 0.0, 0.0),
              "mOutputWhite": (255.0, 255.0, 255.0, 0.0)}


def grade_keys(name):
    """(lc lines, hsv lines) of a demo's LP1 grade records."""
    src = lp1_demo.Source(name)
    s = lp1_demo.Sdl9(src.get("event" + B + name + B + name, b"SDL\0"))
    lc, hsv = [], []
    for i in s.objects():
        if s.cls(i) == "uLevelCorrectFilter" and not lc:
            tr = {n: lp1_demo_fog.track(s, i, n) for n in LC_FIELDS + ("Trans",)}
            for f, lerp, v in lp1_demo_fog.merge(tr, s.frames):
                vals = []
                on = v.get("Trans", 1)
                for n in LC_FIELDS:
                    x = v.get(n, LC_DEFAULT[n]) if on else LC_DEFAULT[n]
                    vals += [float(c) for c in x[:3]]
                lc.append("lc %d %d %s" % (f, lerp, " ".join("%.6g" % x for x in vals)))
        if s.cls(i) == "uHSVFilter" and not hsv:
            tr = {n: lp1_demo_fog.track(s, i, n) for n in ("Trans", "mShiftHue", "mShiftSaturation", "mShiftValue")}
            for f, lerp, v in lp1_demo_fog.merge(tr, s.frames):
                hsv.append("hsv %d %d %d %.6g %.6g %.6g" % (f, lerp, 1 if v.get("Trans", 1) else 0, v.get("mShiftHue", 0.0),
                                                           v.get("mShiftSaturation", 0.0), v.get("mShiftValue", 0.0)))
    return lc, hsv


def look_text(name):
    """lp1_look.txt for a demo, or None (no grade at all)."""
    lj = json.load(open(LOOK)).get(name) if os.path.exists(LOOK) else None
    exact = MODE == "lp1" and (lj or {}).get("grade", "lp1") == "lp1"   # "grade": "fit" in the json keeps a demo's curves
    lc, hsv = grade_keys(name) if exact else ([], [])
    if not lj and not lc:
        return None
    txt = ["# LP1 look of %s (lp1_demo_grade.py%s): %s" % (name, ", LP1's level correct per frame" if lc else "",
                                                          (lj or {}).get("note", ""))]
    if lc:
        txt.append("grade lp1")
        txt += lc + hsv
    plain = bool(lc) and name in EXPOSURE_LP1
    if plain:
        txt.append("lum %.4g" % LUM_LP1)
    elif lj and lj.get("lum"):
        txt.append("lum %.4g" % lj["lum"])
    if lc and lj and lj.get("pre") and not plain:
        for k, ch in enumerate("RGB"):
            txt.append("pre %s %s %s" % (ch, " ".join("%.4f" % x for x in lj["pre"]["xs"]),
                                         " ".join("%.4f" % y for y in lj["pre"]["ys"][k])))
    if lj:
        for k, ch in enumerate("RGB"):
            txt.append("out %s %s %s" % (ch, " ".join("%.4f" % x for x in lj["xs"]), " ".join("%.4f" % y for y in lj["out"][k])))
    return "\n".join(txt) + "\n"
