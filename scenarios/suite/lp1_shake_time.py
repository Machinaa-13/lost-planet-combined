r"""Turbo3 2026-12-24: LP1's camera shakes last as long as in LP1. LP1 counts a shake's "frames" in 1/60 s (sPlanetMain
+0x68 = 0.5 per frame at its 120 fps), LP2 in 1/30 s (mTrueDeltaTime): passed on unchanged, every LP1 shake lasted twice
as long, at any frame rate. The free camera undoes a shake and counts the frames it did (freecam read, quakeHeld), so
those frames / fps = the shake's length. The pad rumble goes through the same conversion, but a test copy has no pad."""
NAME = "LP1's camera shakes last as long as in LP1 (at 60 and at 120 fps)"
NEEDS = "lp1 105"
TAGS = ("lp1", "script", "stage2", "events", "shake")
XFAIL = None

SHAKES = {"quake": (0x00CB9CA0, 280), "1:6": (0x00CB9B78, 120)}   # script address (s223's quake; s105's 1:6), frames of its shake op


def _length(s, addr, fps):
    s.ok("time", "speed", "1", "step", "%.6f" % (29.97 / fps))
    s.sleep(1.0)
    n0 = s.ok("freecam", "read").get("quakeHeld", 0)
    s.ok("mission", "event", "0x%08X" % addr)
    s.sleep(5.5)      # 1:6's shake lasts 4 s the old way
    return round((s.ok("freecam", "read").get("quakeHeld", 0) - n0) / float(fps), 2)


def run(s):
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.cleanups.append(lambda: (s.call("time", "speed", "off"), s.call("freecam", "off"), s.write("fps.lp1Shakes", 1, undo=False)))
    s.ok("freecam", "on")
    for fps in (60, 120):
        got = {n: _length(s, a, fps) for n, (a, _) in SHAKES.items()}
        want = {n: round(f / 60.0, 2) for n, (_, f) in SHAKES.items()}
        for n, v in got.items():
            s.number("shake_%s_%dfps_s" % (n.replace(":", "_"), fps), v)
        s.check("%d fps: each shake lasts its LP1 time (+-0.06 s)" % fps, all(abs(got[n] - want[n]) <= 0.06 for n in want), got=got, lp1=want)
    s.write("fps.lp1Shakes", 0, undo=False)
    old = _length(s, SHAKES["1:6"][0], 60)
    s.check("the old way: twice as long (the test sees the fault)", 3.7 <= old <= 4.3, got=old)
