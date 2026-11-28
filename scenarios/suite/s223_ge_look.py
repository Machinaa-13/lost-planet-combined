r"""Tough5 2026-11-26 (s223 Green Eye part breaks as LP1). LP1's uAk10 (LostPlanetDX10.exe, LP1h measured): setup
0x0077D990 keeps mesh groups 0x0403FFFF / 0xFFFFFC00 (broken sacs 18..25 / 37..40, shell-opening frames 27..31, inner
sacs 32..36, core 41 hidden) and switches the inner weak shapes 0x38..0x3B and the core 0x3C / 0x3D off. A part's
break (record 0x00CA6C00) hides its intact group and shows the broken one `wait` LP1 frames later (part 0: 14 -> 22
after 12 frames; LP1h 0x0443BFFF at 0.41..0.60 s). Legs' 8 parts broken -> stage 1 (shell opens, inner sacs shown):
LP1h 03FC03FF FFFFFC1E; inner 4 broken -> stage 2 (core): LP1h 03FC01FF FFFFFFE0. Ours (lp1_tough.cpp GeLook,
lp1_ak10.cpp writes the bits to +0x158 / +0x15C; [PartBreak] / [PartMask] from lp1_toughness.py): the same bits at
the same steps (door `mission tough gebreak` breaks a part the way a hit does). Not compared here: the break effects
(not ported) and the sacs' glow (material)."""
# Tough5 2026-11-26
NAME = "Green Eye weak-point breaks look and gate like LP1 (draw bits per stage)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "tough", "gelook")
XFAIL = None

import math


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.warp("lp1 104")
    s.warp("lp1 223", fresh=True)   # a mission start: an earlier scenario may leave s223 at a late checkpoint
    skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.ok("teleport", 12476.8, 102.1, -54292.2)
    s.sleep(0.5)
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    skip_demos(s, 6.0)
    ge = None
    for _ in range(40):
        us = s.call("units", "--class", "uAk20", "--raw").get("units", [])
        want = [u.get("pos") for u in s.call("mission", "ak10").get("units", []) if u.get("record") == 2]
        if us and want:
            us.sort(key=lambda u: math.dist(u["pos"], want[0]))
            ge = us[0]
            break
        s.sleep(0.5)
    s.check("group 100's Green Eye is there", ge is not None)
    if not ge:
        return
    addr = ge["addr"]
    s.ok("mission", "tough", "pin", addr, 14446.0, 71.3, -57639.4, 0)
    s.sleep(1.0)
    a = int(addr, 16)

    def bits():
        return "%08X %08X" % (s.read("@0x%08X:u32" % (a + 0x158)) or 0, s.read("@0x%08X:u32" % (a + 0x15C)) or 0)

    def look():
        g = s.call("mission", "tough").get("ge") or {}
        return g.get("0x%08X" % a) or {}

    b0 = bits()
    s.check("start: LP1's setup bits 0403FFFF FFFFFC00 on the model (not every group)", b0 == "0403FFFF FFFFFC00", bits=b0, look=look())
    s.ok("mission", "tough", "gebreak", addr, "0")
    s.sleep(0.15)
    early = bits()
    s.sleep(0.8)
    late = bits()
    s.check("part 0: intact group 14 -> broken 22 after LP1's 12 frames (0.4 s), not at once",
            early == "0403FFFF FFFFFC00" and late == "0443BFFF FFFFFC00", early=early, late=late)
    for p in range(1, 8):
        s.ok("mission", "tough", "gebreak", addr, str(p))
    s.sleep(1.5)
    b1, l1 = bits(), look()
    s.check("legs' 8 broken -> stage 1, bits = LP1's 03FC03FF FFFFFC1E (shell open, inner sacs shown)",
            l1.get("stage") == 1 and b1 == "03FC03FF FFFFFC1E", bits=b1, look=l1)
    for p in range(8, 12):
        s.ok("mission", "tough", "gebreak", addr, str(p))
    s.sleep(1.5)
    b2, l2 = bits(), look()
    s.check("inner 4 broken -> stage 2, bits = LP1's 03FC01FF FFFFFFE0 (core shown)",
            l2.get("stage") == 2 and b2 == "03FC01FF FFFFFFE0", bits=b2, look=l2)
