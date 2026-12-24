"""LP1 cut-scene fog keys -> nativePC\\lpc\\demo\\<demo>\\fog.txt for the DLL (Fog, 2026-11-24). Python 3 stdlib only.

  python lp1_demo_fog.py [d22x01 ...] [--out LP2x]     (default: the six Mission 0/1 demos, game\\LP2)
  python lp1_demo_fog.py [d22x01 ...] --out <folder>   (Cine8: the merge train's data folder, lpc layout)
  python lp1_demo_fog.py --list [demo ...]             print the keys, write nothing

LP1 demos fog in two ways (notes\\engine\\rendering.md "LP1 cut-scene fog (Fog)"):
  - material fog: the sCamera record's viewport fields mFogStart / mFogEnd / mFogColor (alpha = the cap of the fog
    ramp). The sShader record's mFogColor / mDistanceFogStart / mDistanceFogEnd write the same viewport fields (LP1
    setters 0x0046E4A0 / 0x0046E520), so where it keys them it wins (it comes later in the record list). Its
    mHeightFog* keys are no LP1 properties and are ignored, as LP1 does. Every Mission 0/1 demo keys mFogColor, mostly
    with alpha 0: LP1 then draws no stage fog under the demo, and we turn the area's uColorFog off too.
  - uNoiseFogFilter (d22x01): Trans, mColor, mDepthStart / End, mHeightStart / End, mTexScale, mBias.
Lines (a line holds from its frame; lerp 1 = toward the next line of its kind, LP1's key flag):
  mat <frame> <lerp> r g b a start end
  noise <frame> <lerp> r g b a dStart dEnd hStart hEnd texScale bias
The DLL (src\\lp1\\lp1_demofog.cpp) maps them onto LP2's uColorFog every frame while the demo plays.
It also writes each demo's grade lpc\\demo\\<demo>\\lp1_look.txt from lp1_demo_look.json (as lp1_demo.py build does):
with the stage fog gone the grades were refit (work\\scratch\\fog\\regrade.py: a fixed exposure 'lum' + curves).
Cine8 2026-11-26: the grade is LP1's own level correct per frame now (lp1_demo_grade.py); the fitted curves stay in
the file as the fallback for an older DLL.
"""
import json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_demo

B = "\\"
STOP = os.path.join(mtlib.WORK, "STOP")
LOOK = os.path.join(HERE, "lp1_demo_look.json")   # Cine2's per-demo grade (Fog 2026-11-24: + lum, refit)


def track(s, obj, name):
    """[(frame, lerp, value)] of a field of an object record (None = not keyed)."""
    vals, frames = s.field(obj, name)
    if vals is None:
        return None
    raw = None
    for j in s.children(obj):   # the key words with their flag byte (field() strips it)
        if s.ttype(j) == 5:
            for k in s.children(j):
                if s.name(k) == name:
                    raw = s.keys(k)
        elif s.name(j) == name:
            raw = s.keys(j)
    return [(f, (r >> 24) != 0, v) for f, r, v in zip(frames, raw, vals)]


def at(tr, f):
    """LP1 value of a track at frame f, and whether it changes linearly right after f."""
    i = -1
    for k, (kf, _, _) in enumerate(tr):
        if kf <= f:
            i = k
    if i < 0:
        i = 0
    kf, lerp, v = tr[i]
    if lerp and i + 1 < len(tr) and tr[i + 1][0] > kf and f >= kf:
        nf, _, nv = tr[i + 1]
        t = (f - kf) / float(nf - kf)
        if isinstance(v, tuple):
            v = tuple(a + (b - a) * t for a, b in zip(v, nv))
        else:
            v = v + (nv - v) * t
        return v, f < nf
    return v, False


def merge(tracks, frames_total):
    """Key frames of a group of tracks -> [(frame, lerp, {name: value})]. One line's lerp covers all its values, so a
    stretch where one field ramps (LP1 key flag) while another steps at the next key is written frame by frame."""
    tracks = {n: tr for n, tr in tracks.items() if tr}
    fs = sorted({kf for tr in tracks.values() for kf, _, _ in tr} | {0})
    fs = [f for f in fs if f < frames_total]
    def vals_at(f):
        vals, lerp = {}, set()
        for n, tr in tracks.items():
            v, l = at(tr, f)
            vals[n] = v
            if l:
                lerp.add(n)
        return vals, lerp
    out = []
    for k, f in enumerate(fs):
        vals, lerp = vals_at(f)
        nf = fs[k + 1] if k + 1 < len(fs) else None
        if not lerp or nf is None:
            out.append((f, False, vals))
            continue
        before, _ = vals_at(nf - 1e-3)
        steps = [n for n in tracks if n not in lerp and before[n] != vals_at(nf)[0][n]]
        if not steps:
            out.append((f, True, vals))
            continue
        for g in range(f, nf):   # mixed: per frame, held
            out.append((g, False, vals_at(g)[0]))
    return out


# FITTED (Cine14 2026-12-24, m01-CS09): the storm of d22x02 with LP1's own bloom. The DLL halves the fog colour (LP1 encodes x 0.5);
# at that 0.5 sky and snow clouds are too dark, at 1.0 too white, 0.75 fits 10 of 12 cuts (mean 0..255, f2895: LP1 199, 153 / 193 / 225).
# LP1DEMO_FOG_GAIN=1 = the plain colour.
FOG_GAIN = {"d22x02": float(os.environ.get("LP1DEMO_FOG_GAIN", "1.5"))}


def fog_keys(name):
    src = lp1_demo.Source(name)
    s = lp1_demo.Sdl9(src.get("event" + B + name + B + name, b"SDL\0"))
    lines = []
    cam = [i for i in s.objects() if s.cls(i) == "sCamera"]
    shd = [i for i in s.objects() if s.cls(i) == "sShader"]
    mat = {"color": None, "start": None, "end": None}
    for i in cam[:1]:
        mat["color"], mat["start"], mat["end"] = track(s, i, "mFogColor"), track(s, i, "mFogStart"), track(s, i, "mFogEnd")
    for i in shd[:1]:   # sShader writes the same viewport fields: its keys win
        for n, f in (("color", "mFogColor"), ("start", "mDistanceFogStart"), ("end", "mDistanceFogEnd")):
            t = track(s, i, f)
            if t:
                mat[n] = t
    if mat["color"]:
        for f, lerp, v in merge(mat, s.frames):
            c = v["color"]
            st = v.get("start", 1000.0)   # LP1 viewport defaults (sCamera::Viewport ctor) when not keyed
            en = v.get("end", 30000.0)
            k = FOG_GAIN.get(name, 1.0)
            lines.append("mat %d %d %.6g %.6g %.6g %.6g %.6g %.6g" % (f, lerp, c[0] * k, c[1] * k, c[2] * k, c[3], st, en))
    for i in s.objects():
        if s.cls(i) != "uNoiseFogFilter":
            continue
        tr = {n: track(s, i, n) for n in ("Trans", "mColor", "mDepthStart", "mDepthEnd", "mHeightStart", "mHeightEnd",
                                          "mTexScale", "mBias")}
        for f, lerp, v in merge(tr, s.frames):
            c = v.get("mColor", (1.0, 1.0, 1.0, 1.0))
            a = c[3] if v.get("Trans", 1) else 0.0
            lines.append("noise %d %d %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g %.6g" % (
                f, lerp, c[0], c[1], c[2], a, v.get("mDepthStart", 1000.0), v.get("mDepthEnd", 30000.0),
                v.get("mHeightStart", 100.0), v.get("mHeightEnd", 0.0), v.get("mTexScale", 1.0), v.get("mBias", 0.0)))
    return lines, s.frames


def main(argv):
    out_copy = None
    if "--out" in argv:
        k = argv.index("--out")
        out_copy = argv[k + 1]
        del argv[k:k + 2]
    listing = "--list" in argv
    names = [a for a in argv if not a.startswith("--")] or lp1_demo.MISSION0
    base = os.path.join(mtlib.ROOT, "game", out_copy or "LP2", "nativePC", "lpc", "demo")
    train = False
    if out_copy and os.path.isabs(out_copy):
        # Cine8 2026-11-26: the merge train's data folder (<copy>\nativePC\lpc-train-data, lpc layout, empty at first)
        chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
        assert not os.path.abspath(out_copy).lower().startswith(chris.lower()), "--out never into game\\LP2"
        base, train = os.path.join(os.path.abspath(out_copy), "demo"), True
    elif out_copy:
        assert out_copy != "LP2" and out_copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z) or a folder"
    for n in names:
        if os.path.exists(STOP):
            print("STOP file: stopping before", n)
            return 1
        lines, frames = fog_keys(n)
        if listing:
            print("== %s (%d frames)" % (n, frames))
            print("\n".join(lines) if lines else "(no fog keys)")
            continue
        d = os.path.join(base, n)
        if train:
            os.makedirs(d, exist_ok=True)
        if not os.path.isdir(d):
            print("%s: %s missing (convert the demo first: lp1_demo.py build %s)" % (n, d, n))
            continue
        p = os.path.join(d, "fog.txt")
        body = ("# LP1 fog keys of %s (lp1_demo_fog.py; src\\lp1\\lp1_demofog.cpp)\n" % n) + "\n".join(lines) + "\n"
        tmp = p + ".tmp"
        with open(tmp, "w", newline="\n") as f:
            f.write(body)
        os.replace(tmp, p)   # a new file identity: never write through a hard link into another copy
        print("%s: %d fog keys -> %s" % (n, len(lines), p))
        # the demo's grade: Cine8 2026-11-26: LP1's own level correct per frame (lp1_demo_grade.py; the same text
        # lp1_demo.py build writes)
        import lp1_demo_grade
        txt = lp1_demo_grade.look_text(n)
        if txt:
            p = os.path.join(d, "lp1_look.txt")
            with open(p + ".tmp", "w", newline="\n") as f:
                f.write(txt)
            os.replace(p + ".tmp", p)
            print("%s: grade -> %s" % (n, p))
    return 0


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
