r"""Pirate2 2026-12-24: the grapple's rope is as thick as LP1's on LP1 stages. LP1's rope mesh (wp00.mod) is 2.0 x 2.3 cm; LP2
draws its own (effect 0x40 of uWp00, efm7017) about 1.2 cm thick, on LP2's maps as well: thinner than LP1's in the same picture. [LP1Test] RopeWidth=170 widens the effect unit across (mScale x / y), not along the rope. Here: hang in s223's shaft,
the rope's unit has 1.7 / 1.7 / 1; on an LP2 map the same rope keeps 1 / 1 / 1. RopeWidth=100 fails it."""
import os
import sys

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
import walk as W  # noqa: E402

NAME = "the grapple's rope is as thick as LP1's on LP1 stages, LP2's own on LP2 maps"
NEEDS = None
TAGS = ("lp1", "player", "ledge", "rope", "s223", "pirate2")
XFAIL = None


def rope_scale(s):
    """mScale of the effect units that hang on the player's grapple gun (parent = the gun)"""
    gun = int(s.read("@player+0x16A0:u32") or 0)
    out = []
    for e in s.ok("lights", "units", "uPlanetEffectVFR")["units"]:
        a = int(e.split()[0], 16)
        if gun and any(int(s.read("@0x%X:u32" % (a + o)) or 0) == gun for o in range(0x18, 0x140, 4)):
            out.append([round(float(s.read("@0x%X:f32" % (a + 0x50 + 4 * k)) or 0), 2) for k in range(3)])
    return out


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    side = W.Ours(s.copy, s.agent)
    s.cleanups.append(side.release)
    s.warp("lp1 223")
    s.call("mission", "demo", "skip"); s.sleep(1.0); s.call("mission", "demo", "skip")
    s.cleanups.append(lambda: s.call("mission", "flag", "14", "2", "0"))
    s.ok("mission", "flag", "14", "2", "1")   # the glass hatch over the shaft breaks
    s.sleep(1.5)
    side.teleport([17460, 1490, -53560])
    for _ in range(60):
        st = side.state()
        e = W.wrap(180 - st["yaw"]) if st else 0
        if abs(e) < 3:
            break
        side.steer(e)
        s.sleep(0.05)
    side.steer(0.0)
    side.forward(True); s.sleep(0.6); side.forward(False)
    s.sleep(2.5)
    r = rope_scale(s)
    s.check("s223: one rope from the hand to the claw, 1.7 times as thick, not longer", r == [[1.7, 1.7, 1.0]], scale=r)
    s.warp("lp2 1 1")
    s.sleep(1.0)
    r = []
    for _ in range(4):   # the shot is short: looked at while the game is paused
        side.press("grapple"); s.sleep(0.12)
        s.call("time", "pause")
        try:
            r = rope_scale(s)
        finally:
            s.call("time", "resume")
        if r:
            break
        s.sleep(2.0)
    s.check("LP2 1-1: LP2's own rope, unchanged", r == [[1.0, 1.0, 1.0]], scale=r)
