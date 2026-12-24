r"""Paint1 2026-12-22 (s111-VI24): the parked uVs04 in Mission 1's boss hall is tan with black machinery, not pale grey.
Two causes: VSs wearing LP1's models were in light group 0x12000, whose 0x10000 half is LP2's blue-white rim rig for
humans, and their white reflection cube added several times what LP1's reflection adds. Now group 0x2000 (LP1's object
lights) and [LP1Look] VsEnvScale. Third cause: LP1's per-vertex shade (tangent byte 4) was written as 255.
Data: python lp1-port/lp1_vs08.py --model vs04 (and vs05, vs00, vs08). Measured on the VS's own pixels (paused: as it is, then not drawn), from the front:
the dark parts (20th percentile), the armour (80th) and how tan the armour is ((R - B) / R)."""
import os

import numpy as np

NAME = "s111 parked uVs04: tan armour, black machinery (not pale grey)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "vspaint")
XFAIL = None
# 2026-12-22, dark / armour ratio and tan, all with the light of team/light 41883d78 unless noted:
#   LP1 0.12 / 0.34 (dark 17, armour 146)
#   LP1's vertex shade in the model (lp1_vs08.py SHADE) 0.10 / 0.273 (16, 156)
#   the same without it 0.375 / 0.219 (76, 202); before Paint1, main's light 0.49 / 0.08
# The tan limit (0.28, still missed at 0.273) is checked in s111_vs_tan.py, a known failure, so this one stays strict.
MAX_DARK = 0.28
MIN_TAN = 0.28


def shot(s):
    from PIL import Image
    a = s.call("shot")
    for _ in range(40):
        s.sleep(0.25)
        try:
            im = Image.open(a["file"])
            im.load()
            break
        except (OSError, KeyError):
            continue
    else:
        return None
    px = np.asarray(im.convert("RGB").resize((1280, 720)), float)
    im.close()
    try:
        os.remove(a["file"])
    except OSError:      # still being written out: leave it
        pass
    return px


def numbers(px, mask):
    """dark / armour luma, tan-ness of the armour, dark luma, armour luma"""
    v = px[mask]
    y = v @ np.array([.299, .587, .114])
    lo, hi = np.percentile(y, 20), np.percentile(y, 80)
    a = v[(y >= hi) & (y < 250)]
    a = a.mean(axis=0) if len(a) else np.array([255., 255., 255.])      # burnt out: no colour left
    return lo / max(hi, 1), (a[0] - a[2]) / max(a[0], 1), lo, hi


def parked(s):
    us = s.call("units", "--kind", "all", "--class", "uVs04", "--raw", "--limit", "0").get("units") or []
    us = [u for u in us if not u.get("you")]
    return min(us, key=lambda u: abs(u["pos"][0] + 581) + abs(u["pos"][2] + 31426)) if us else None


def mats(s, a):
    p, n = s.read("@0x%08X:u32" % (a + 0x124)), s.read("@0x%08X:u32" % (a + 0x128))
    return [s.read("@0x%08X:u32" % (p + 4 * i)) for i in range(min(n or 0, 16))]


def measure(s, u):
    """paused, camera in front of it: (picture, its pixels)"""
    x, a = u["pos"], int(u["addr"], 16)
    s.call("time", "pause")
    try:
        s.call("freecam", "pose", *[str(v) for v in (x[0], x[1] + 300, x[2] + 800, x[0], x[1] + 120, x[2])], "50")
        s.sleep(0.8)
        px = shot(s)
        ms = mats(s, a)
        old = [s.read("@0x%08X:f32" % (m + 0x3C)) for m in ms]
        for m in ms:
            s.call("write", "@0x%08X:f32" % (m + 0x3C), "0", unsafe=True)     # env power 0: not drawn
        s.sleep(0.6)
        gone = shot(s)
        for m, v in zip(ms, old):
            s.call("write", "@0x%08X:f32" % (m + 0x3C), repr(v), unsafe=True)
    finally:
        s.call("time", "resume")
    if px is None or gone is None:
        return None, None
    return px, np.abs(px - gone).max(axis=2) > 12


def setup(s):
    for k in ("god", "notarget"):
        s.call("cheat", k, "on")
        s.cleanups.append(lambda k=k: s.call("cheat", k, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.teleport(-581, 1600, -30700, settle=3.0)
    s.call("write", "shot.hideHud", "1")
    s.call("write", "shot.hideParty", "1")
    s.call("freecam", "on")


def run(s, tan_only=False):
    setup(s)
    u = parked(s)
    if not s.check("the parked uVs04 is there", u is not None):
        return
    a = int(u["addr"], 16)
    lg = s.read("@0x%08X:u32" % (a + 0x14C))
    s.check("in LP1's object lights only (0x2000, no human rig 0x10000)", lg == 0x2000, value=hex(lg or 0))
    env = [s.read("@0x%08X:f32" % (m + 0x3C)) for m in mats(s, a)]
    s.check("its reflection has s111's factor (VsEnvScale 0.15)", bool(env) and all(abs(e - 0.15) < 0.01 for e in env), value=env)
    px, mask = measure(s, u)
    if not s.check("found its pixels", mask is not None and 8000 < mask.sum() < 400000,
                   value=None if mask is None else int(mask.sum())):
        return
    ratio, tan, lo, hi = numbers(px, mask)
    for k, v in (("dark_over_armour", ratio), ("tan", tan), ("dark", lo), ("armour", hi)):
        s.number(k, round(float(v), 3))
    if tan_only:
        s.check("the armour is tan", tan > MIN_TAN, value=round(tan, 3), want="> %s" % MIN_TAN)
        return
    s.check("the machinery is dark against the armour", ratio < MAX_DARK, value=round(ratio, 3), want="< %s" % MAX_DARK)
