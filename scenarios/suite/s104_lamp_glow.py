r"""Lumen17 2026-12-04: s104 garage ceiling lamps glow like LP1's (parity s104-VI22).
Real LP1 (LP1t, r14): the wide soft halo, the star streaks and the light cone down the pillar under each lamp are the
effect set s10400 (a generator set: one uPlanetEffectField per lamp panel, 13); hidden alone, LP1's lamp is a plain
grey-white grille. Its tone-map bloom adds ~0 there. Ours had s10400 at the world origin (nothing at the lamps) and faked
the halo with LP2's bloom + a x8 lamp lightmap. Now lp1_effects places s10400 on the 13 lamp panels (GENERATOR_POINTS).
Checks:
- fx.txt: s10400's groups sit at the lamps (y about -17899), its set line has flag 2 (static: never indoor-culled),
- at route view r14 (paused, full look): hiding s10400 alone (fx hide) takes light off the lamp region: mean added
  luma in LP1's range (LP1 +28.3; before: 0).
Data: python lp1-port/lp1_effects.py --stage s104 (in the train's data); restart after (effect files are cached)."""
import os
NAME = "s104 garage lamps: LP1's s10400 halo / streaks / light cone at each lamp"
NEEDS = "lp1 104"
TAGS = ("lp1", "s104", "look", "lamps")
XFAIL = None

GOTO = (-8641, -18305, 1221)
POSE = (-7969, -17985, 1418, -9600, -18285, 941, 60)
BOX = (0.58, 0.0, 0.88, 0.4)   # the A-05 lamp, as a fraction of the 16:9 frame


def _lum(path):
    from PIL import Image
    im = Image.open(path).convert("L")
    w, h = im.size
    if w / float(h) > 2.5:
        im = im.crop((w // 4, 0, 3 * w // 4, h))
        w, h = im.size
    px = list(im.crop((int(BOX[0] * w), int(BOX[1] * h), int(BOX[2] * w), int(BOX[3] * h))).getdata())
    return px


def run(s):
    g = s.call("status").get("game_dir")
    fx = os.path.join(g, "nativePC", "lpc", "fx", "s104", "fx.txt")
    lines = open(fx).read().splitlines() if os.path.exists(fx) else []
    k = [i for i, l in enumerate(lines) if l.startswith("set ") and l.split()[1].endswith("s10400")]
    s.check("fx.txt has s10400", bool(k), file=fx)
    if not k:
        return
    setline = lines[k[0]].split()
    groups = []
    for l in lines[k[0] + 1:]:
        if not l.startswith("group "):
            break
        groups.append([float(v) for v in l.split()[2:6]])
    s.number("s10400_groups", len(groups))
    s.check("s10400 groups at the lamps (y -17899, not the origin)", groups and all(abs(q[1] + 17899) < 50 for q in groups),
            groups=groups)
    s.check("s10400 static flag (2) on its set line", int(setline[5]) & 2 == 2, line=lines[k[0]])

    s.cleanups.append(lambda: s.call("fx", "hide", "clear"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.call("write", "shot.hideHud", "1")
    s.party(False)
    s.teleport(*GOTO, settle=2.0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *POSE)
    s.sleep(3.0)
    us = s.call("fx", "hide", "99").get("units", [])
    s.call("fx", "hide", "clear")
    idx = [i for i, u in enumerate(us) if u.endswith("s10400")]
    s.check("s10400 spawned in the garage", bool(idx), units=us)
    if not idx:
        return
    s.pause()
    s.sleep(0.4)
    a = s.shot()
    s.sleep(0.8)
    s.ok("fx", "hide", str(idx[0]))
    s.sleep(0.6)
    b = s.shot()
    s.sleep(0.8)
    s.call("fx", "hide", "clear")
    s.resume()
    try:
        pa, pb = _lum(a), _lum(b)
    except Exception as e:
        s.check("shots readable", False, error=str(e))
        return
    add = sum(x - y for x, y in zip(pa, pb)) / float(len(pa))
    s.number("lamp_added_luma", add)
    s.check("s10400 adds LP1's light at the r14 lamp (mean +18..+40 luma; LP1 +28.3)", 18 <= add <= 40, add=round(add, 1),
            on=a, off=b)
