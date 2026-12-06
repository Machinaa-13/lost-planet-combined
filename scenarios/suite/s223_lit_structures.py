r"""Lumen13 2026-12-02: s223's uOm8604 NEVEC structures lit like LP1's objects (lp1_doors.py LIT_PROPS).
Real LP1 v08 (above the hangar bay, Lumen10's lp1shots\s223\v08_lp1.jpg): the two structures at x 2088 / 3869 are dark
teal-grey on their sides with white lit top lips (the "lamp strips"); ours drew them as an evenly lit window block (flat
0.55 lightmap). Checked in the v08 frame (centre 16:9 of our shot, 1280x720 boxes as measured against LP1):
- the side box is dark (LP1 G 38; flat lightmap G 55; lit 33),
- the lip box is clearly brighter than the side box (LP1 +31 luma, lit +55, flat lightmap +5).
The side / lip boxes only judge the structure when lp1_doors' lit data is installed (doors_report.json "lit"); a copy
without it reports the data as missing (lp1_doors s223 is a manual install step).
Data: lp1_doors.py s223 (manual)."""
import json, os
NAME = "s223 NEVEC structures (uOm8604) lit like LP1's objects: dark sides, white lit top lips"
NEEDS = "lp1 223"
TAGS = ("lp1", "s223", "look", "litprops")
XFAIL = None

POSE = (4000, 2500, -54800, 2977, 67, -53210, 50)
SIDE = (80, 60, 330, 230)
LIP = (200, 410, 330, 440)


def _box(im, b):
    w, h = im.size
    if w / float(h) > 2.5:
        im = im.crop((w // 4, 0, 3 * w // 4, h))
    im = im.resize((1280, 720))
    px = list(im.crop(b).getdata())
    return [sum(p[i] for p in px) / float(len(px)) for i in range(3)]


def _lit_installed(s):
    try:
        g = s.call("status").get("game_dir")
        r = json.load(open(os.path.join(g, "nativePC", "lpc", "s223", "doors_report.json")))
        return any((d.get("model_report") or {}).get("lit") for d in r.get("doors", []) if d.get("cls") == "uOm8604")
    except Exception:
        return False


def run(s):
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    lit = _lit_installed(s)
    s.number("lit_data_installed", 1 if lit else 0)
    if not lit:
        s.check("lp1_doors s223 lit data not installed here (manual step): structure look not judged", True)
        return
    s.teleport(2977, 67, -53210, settle=2.0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *POSE)
    s.sleep(2.0)
    path = s.shot()
    s.sleep(1.0)
    try:
        from PIL import Image
        im = Image.open(path).convert("RGB")
        side, lip = _box(im, SIDE), _box(im, LIP)
    except Exception as e:
        s.check("shot readable", False, error=str(e), file=path)
        return
    y = lambda c: 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
    s.number("side_g", side[1])
    s.number("lip_minus_side", y(lip) - y(side))
    s.check("structure side dark (G < 48; LP1 38, flat lightmap 55)", side[1] < 48, side=[round(v) for v in side], file=path)
    s.check("top lip brighter than the side by > 20 luma (LP1 +31, flat lightmap +5)", y(lip) - y(side) > 20,
            lip=[round(v) for v in lip], side=[round(v) for v in side], file=path)
