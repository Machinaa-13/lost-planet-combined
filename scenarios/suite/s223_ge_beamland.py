"""Dead2 2026-12-10 (parity s223-EN04): the Green Eye's path beams (mode 5, acts 0x13 / 0x14) land as LP1's do.
LP1 uShellEffectA0::vfunc_40 (modes 4..7): every 20 ticks a ray down from the stream's head; a floor within +-20 cm of
the owner's height = a landing: ak1010 group 10 there (its type-5 meshes = big ice crystals, hold 200 frames). LP1u s7:
the crystals cover the stairs in front of the Green Eye on every path beam; ours made none (only mode 4 could land,
and only as "the head crosses the owner's height"). lp1_ak10fx.cpp GroundHit, [LP1Test] Ak10LandRule (default 1).
  1. fresh s223, god + notarget, the LP1 tour's points to s7 (tutorial Dongo killed on the way), stand on the corridor
     floor (9628, 80, -60305).
  2. within 60 s at least 2 mode-5 beams, and at least 1 ground hit (beamhit spawned) among them."""
NAME = "s223 Green Eye path beams land on the corridor floor (LP1's landing rule; the ice crystals)"
NEEDS = None
TAGS = ("s223", "ge_beamland")
XFAIL = None

TOUR = [(18900, 40, -49000, 3), (17855, 40, -49192, 2), (17073, 50, -48754, 1), (17064, 1443, -50021, 8),
        (17475, 1490, -50850, 2), (17447, 1518, -52000, 1), (17447, 1518, -52500, 6), (17475, 1535, -52720, 1),
        (17465, 1250, -53735, 2), ("kill", 8), (17017, -48, -54000, 1), (16842, -50, -55753, 10), (16862, -50, -56208, 14),
        (16895, -50, -56125, 2), (15675, 100, -55700, 2), (13250, 99, -54802, 2), (14100, 95, -52250, 2),
        (11900, 69, -53750, 6), (13402, 50, -54006, 24), (12477, 50, -54292, 44), (12450, 100, -53769, 1),
        (10800, 50, -57150, 3), (10800, 50, -57150, 7), (9675, 78, -57273, 2), (10900, 900, -60635, 2)]


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 223", fresh=True)
    for step in TOUR:
        if step[0] == "kill":   # the tutorial Dongo (group 20) blocks the chain while it lives
            for u in s.units("--kind", "all", "--raw", "--limit", "0"):
                if u["class"] == "uAk09":
                    s.write("unit:%s.mLife" % u["ref"], 0, unsafe=True, undo=False)
            s.sleep(step[1])
            continue
        x, y, z, wait = step
        s.teleport(x, y, z)
        s.sleep(wait)
    s.teleport(9628, 80, -60305)
    s.sleep(1.0)
    fx = s.call("mission", "ak10", "fx")
    g0, h0 = fx.get("beams", 0), fx.get("ground_hits", 0)
    s.check("1. the Green Eye's effects are on (mission ak10 fx)", fx.get("fx") is True, fx=fx.get("fx"))
    import time
    mode5, seen = 0, False
    t0 = time.time()
    while time.time() - t0 < 60 and mode5 < 3:
        b = s.call("mission", "ak10", "fx").get("beam") or []
        on = bool(b and b[0].get("fx") and b[0].get("mode") == 5)
        if on and not seen:
            mode5 += 1
        seen = on
        s.sleep(0.2)
    s.sleep(3.0)   # the last beam's landing tests (every 20 ticks)
    fx = s.call("mission", "ak10", "fx")
    hits = fx.get("ground_hits", 0) - h0
    s.number("mode5_beams", mode5)
    s.number("ground_hits", hits)
    s.check("2. at least 2 path beams (mode 5) at s7", mode5 >= 2, beams=mode5, total=fx.get("beams", 0) - g0)
    s.check("2. LP1's landing: at least 1 ground hit (ice crystals) from the path beams (ours made 0 before)",
            hits >= 1, hits=hits, last=fx.get("last"))
