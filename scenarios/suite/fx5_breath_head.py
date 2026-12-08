r"""Fx5 2026-12-06 (Chris, playing main b34ee1e: "the snow breath in lp1 missions is not near his mouth, it's under
his legs"). Fx4's breath (LP1 uHuman::vfunc_548 -> hm0000 group 0 on LP1 joint 10 = LP2 joint ID 11, the head) is
spawned by lp1_fxtwin.cpp SpawnOn -> lp1_fx.cpp Lp1FxSpawnOn, which wrote only the low byte of uCoord mParentNo
(+0x28, an s32; a new effect unit has -1 there): 0xFFFFFF0B = -245, no such joint, so LP2 put the puff at the unit's
origin = the feet. Fix: SpawnOn writes the whole s32 ([LP1Test] FxParentFix=1).
Check, on s223 and s104: a breath puff three frames after its spawn sits on the head joint (world position from the
puff's mWmat +0xD0 vs the joint's; door fxtwin breath_last) at head height above the unit. With FxParentFix=0 (the old
code, for the before / after shots) the same puff sits at the unit's origin. Side shots of both in game\<copy>\shots.
Ends with party on, FxParentFix as it was, the free camera off."""
# Fx5 2026-12-06
import math

NAME = "breath puff on the head joint (not at the feet), s223 + s104"
NEEDS = None
TAGS = ("lp1", "fx", "fx5", "breath", "s223", "s104")
XFAIL = None


def breath_n(s):
    for f in s.call("fxtwin").get("feet", []):
        if f.startswith("breath "):
            try:
                return int(f.split("(")[1].split(" ok")[0])
            except (IndexError, ValueError):
                return None
    return None


def puff(s, timeout=8.0):
    """Wait for the next breath puff; returns (puff xyz, head xyz, unit xyz) measured 3 frames after its spawn."""
    n0 = breath_n(s)
    t = 0.0
    while t < timeout:
        s.sleep(0.1)
        t += 0.1
        n = breath_n(s)
        if n is not None and n0 is not None and n > n0:
            s.sleep(0.25)
            bl = s.call("fxtwin").get("breath_last") or []
            if len(bl) == 9:
                return bl[0:3], bl[3:6], bl[6:9]
    return None


def side_shot(s, unit):
    x, y, z = unit
    s.call("freecam", "pose", x + 260, y + 150, z, x, y + 110, z, 45)
    s.sleep(0.3)
    return s.shot()


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("fxtwin", "reload"))
    for stage in ("223", "104"):
        s.warp("lp1 " + stage, fresh=True)
        s.ok("party", "off")
        shots = {}
        for fix in (0, 1):
            s.ini("LP1Test.FxParentFix", fix)
            s.call("fxtwin", "reload")
            r = puff(s)
            s.check("s%s FxParentFix=%d: a breath puff came" % (stage, fix), r is not None)
            if not r:
                continue
            p, head, unit = r
            d_head = math.dist(p, head)
            d_unit = math.dist(p, unit)
            s.number("s%s_fix%d_puff_to_head_cm" % (stage, fix), round(d_head, 1))
            s.number("s%s_fix%d_puff_above_unit_cm" % (stage, fix), round(p[1] - unit[1], 1))
            if fix:
                s.check("s%s: the puff is on the head joint (< 20 cm)" % stage, d_head < 20.0, puff=p, head=head)
                s.check("s%s: the puff is at head height (> 120 cm above the unit)" % stage, p[1] - unit[1] > 120.0,
                        above=p[1] - unit[1])
            else:
                s.number("s%s_fix0_puff_to_unit_cm" % stage, round(d_unit, 1))
            shots[fix] = side_shot(s, unit)
            s.call("freecam", "off")
        s.number("s%s_shots" % stage, len(shots))
        s.log("s%s side shots: before (FxParentFix=0) %s / after %s" % (stage, shots.get(0), shots.get(1)))
