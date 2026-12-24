r"""Room1 2026-12-23 (Forge9: LP1 s411 "no scenery at all, only plain grey around the characters"). LP2 draws nothing for a
scenery mesh with one texture in a format its lightmap material can't use; LP1's s411 and s621 store most of theirs that
way (98 % and 99 % of the triangles missing since the first conversion). lp1_scenery_formats.py turns them into LP2's.
Checks: no stage on this copy has such a texture left; s411's tunnel and s621's hall are there (share of picture blocks
without any detail around the start: 411 60 %, 621 39 % before; 0 % / 0 % after).
NOT checked: Mission 7 / 9 / 11's look next to LP1.
Data: lp1_scenery_formats.py all."""
import os as _os, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "LP1 stage scenery in formats LP2 draws: s411 (Mecha facility) and s621 are not empty"
NEEDS = "lp1 411"
TAGS = ("room1", "lp1scenery")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _flat(path):
    """Percent of 20 x 20 blocks (of 640 x 360, around the characters) with no detail at all."""
    from PIL import Image, ImageStat
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((640, 360))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    b = [ImageStat.Stat(im.crop((x, y, x + 20, y + 20))).stddev[0] for y in range(150, 350, 20) for x in range(60, 580, 20)]
    return round(100.0 * sum(v < 1.5 for v in b) / len(b))


def run(s):
    import glob
    import lp1_scenery_formats as F
    pc = _os.path.join(ROOT, "game", s.copy, "nativePC")

    def read(p):
        try:
            return open(_os.path.join(pc, p), "rb").read()
        except OSError:
            return None
    mods = [p for p in sorted(glob.glob(_os.path.join(pc, "lpc", "scr", "stage*", "s*", "*.mod")))]
    bad = {}
    for p in mods:
        r = F.fix([open(p, "rb").read()], read)
        if r:
            bad[_os.path.basename(p)] = len(r)
    s.check("no stage model uses a texture LP2 can't draw", mods and not bad, models=len(mods), bad=bad)
    for st in ("411", "621"):
        if st != "411":
            s.warp("lp1 " + st, timeout=150)
        s.sleep(4)
        v = _flat(s.shot())
        s.number("s%s empty blocks" % st, v, "%")
        s.check("s%s: scenery around the start" % st, v <= 25, empty=v)
