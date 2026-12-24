r"""Mods1 2026-12-23: HOVER TIME and VS ENERGY (dll\src\mods.cpp) on a Vital Suit you ride: a uVs00 hovers 3 s in LP2 (jump,
then hold jump in the air), x2 on Long, x4 on Very long, 3 s again; the energy its hover and its idling use up: half on
Half, none on Free, on LP2's thermal energy rules and on LP1's drain."""
NAME = "Modifiers: Vital Suit hover time and energy use"
NEEDS = "dev"
TAGS = ("modifiers", "mods1", "vs")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402


def hover(s, a, limit=20):
    """(seconds off the ground, energy used)"""
    e0, g, y0, air = M.raw(s, a + 0x18E4, "f32"), s.gnow(), M.raw(s, a + 0x34, "f32"), 0
    for v, t in ((2, 0.15), (0, 0.3), (2, limit)):
        s.write("dev.keys2", v, undo=False)
        g1 = s.gnow()
        while s.gnow() - g1 < t:
            if M.raw(s, a + 0x34, "f32") > y0 + 30:
                air = s.gnow() - g
            elif v == 2 and air > 1:
                break
            time.sleep(0.02)
    s.write("dev.keys2", 0, undo=False)
    time.sleep(2)
    return round(air, 1), round(e0 - M.raw(s, a + 0x18E4, "f32"), 1)


def idle(s, a, sec=16):
    """energy a second while the suit stands still, from its first step down to its last one: LP2 takes it in steps, so a
    fixed time would count one step more or less (3 or 4 in 8 s)"""
    e, g, steps = M.raw(s, a + 0x18E4, "f32"), s.gnow(), []
    while s.gnow() - g < sec:
        x = M.raw(s, a + 0x18E4, "f32")
        if x < e - 0.001:
            steps.append((s.gnow(), x))
            e = x
        time.sleep(0.01)
    if len(steps) < 2:
        return 0.0
    return round((steps[0][1] - steps[-1][1]) / (steps[-1][0] - steps[0][0]), 2)


def run(s):
    M.setup(s)
    s.cleanups.append(lambda: s.write("dev.keys2", 0, undo=False))
    a, _ = M.ride(s, "uVs00")
    h = {}
    for k, v, o in (("Normal", "Normal", 0), ("Long", "Long", 1), ("Very long", "Very long", 2), ("Normal again", "Normal", 0)):
        M.rule(s, "HoverTime", v, o)
        h[k] = hover(s, a) + (round(s.read("mods.hoverNow") / 29.97, 1),)
    n = h["Normal"]
    s.check("hover: 3 s, 6 s on Long, 12 s on Very long, 3 s again", [x[2] for x in h.values()] == [3.0, 6.0, 12.0, 3.0], air_energy_time=h)
    s.check("the suit really stays up that much longer", abs(h["Long"][0] - n[0] - 3) < 0.7 and abs(h["Very long"][0] - n[0] - 9) < 0.9 and
            abs(h["Normal again"][0] - n[0]) < 0.4)
    for teng in ("Normal", "LP1 drain"):
        s.ini("Rules.ThermalEnergy", teng)
        time.sleep(1.5)
        r = {}
        for k, v, o in (("Normal", "Normal", 0), ("Half", "Half", 1), ("Free", "Free", 2), ("Normal again", "Normal", 0)):
            M.rule(s, "VsEnergy", v, o)
            s.ok("write", "@0x%X:f32" % (a + 0x18E4), 1500, unsafe=True)
            i, v0 = idle(s, a), s.read("mods.vsSaved")
            r[k] = i, hover(s, a)[1], round(s.read("mods.vsSaved") - v0, 1)
        n, h, f, b = r["Normal"], r["Half"], r["Free"], r["Normal again"]
        s.check("thermal energy %s, standing still: half on Half, nothing on Free, the same as before at Normal" % teng, n[0] > 0.3 and
                abs(h[0] - n[0] / 2) < 0.1 * n[0] and f[0] == 0 and abs(b[0] - n[0]) < 0.1 * n[0], idle_per_s_hover_used_and_saved=r)
        # one hover costs LP2's rules 7 to 10 (whole steps), so what the modifier took off is compared with what is left
        s.check("thermal energy %s, a hover: nothing taken off at Normal, half on Half, all on Free" % teng, n[1] > 5 and b[1] > 5 and
                n[2] == b[2] == 0 and f[1] == 0 and f[2] > 5 if teng == "Normal" else n[1] > 5 and f[1] == 0, r=r)
        if teng == "Normal":
            s.check("Half: used and saved are equal", h[1] > 2 and abs(h[1] - h[2]) <= 1.0, used=h[1], saved=h[2])
        else:
            s.check("Half: a hover takes half of LP1's drain too", abs(h[1] - (n[1] + b[1]) / 4) < 0.1 * n[1], used=h[1], normal=[n[1], b[1]])
