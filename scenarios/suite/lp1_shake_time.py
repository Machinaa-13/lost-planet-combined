r"""Turbo3 2026-12-24: LP1's camera shakes last as long as in LP1. LP1 counts a shake's "frames" in 1/60 s (sPlanetMain
+0x68 = 0.5 per frame at its 120 fps), LP2 in 1/30 s (mTrueDeltaTime): passed on unchanged, every LP1 shake lasted twice
as long, at any frame rate. Read in the shake's own record: one of the 16 slots of the camera's QuakeControl (uCtrlCamera
+0x330), its start length +0x44 and what is left +0x40, against the game clock; other shakes of the stage don't count.
The pad rumble goes through the same conversion, but a test copy has no pad."""
NAME = "LP1's camera shakes last as long as in LP1 (at 60 and at 120 fps)"
NEEDS = "lp1 105"
TAGS = ("lp1", "script", "stage2", "events", "shake")
XFAIL = None

import time  # noqa: E402

SHAKES = {"quake": (0x00CB9CA0, 280), "1:6": (0x00CB9B78, 120)}   # script address (s223's quake; s105's 1:6), frames of its shake op


def _slot(s, i, off):
    v = s.read("@ctrlcam+0x%X:f32" % (0x330 + 0x70 * i + off))
    return v if isinstance(v, (int, float)) else 0.0   # a slot never used may hold no number


def _length(s, addr, frames, fps):
    """game seconds the shake of the event at addr lasts; frames: the length LP2's record must start with"""
    s.ok("time", "speed", "1", "step", "%.6f" % (29.97 / fps))
    s.sleep(1.0)
    s.ok("mission", "event", "0x%08X" % addr)
    slot, t0 = None, time.time()
    while slot is None and time.time() - t0 < 5:
        for i in range(16):
            if abs(_slot(s, i, 0x44) - frames) < 0.6 and _slot(s, i, 0x40) > 0:
                slot = i
                break
    if slot is None:
        return 0.0
    g0, r0, g, r = s.gnow(), _slot(s, slot, 0x40), 0.0, 1.0
    while r > 0 and time.time() - t0 < 60:
        time.sleep(0.01)
        g, r = s.gnow(), _slot(s, slot, 0x40)
    return round(g - g0 + (frames - r0) / 29.97, 2)


def run(s):
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.cleanups.append(lambda: (s.call("time", "speed", "off"), s.write("fps.lp1Shakes", 1, undo=False)))
    for fps in (60, 120):
        got = {n: _length(s, a, f * 29.97 / 60.0, fps) for n, (a, f) in SHAKES.items()}
        want = {n: round(f / 60.0, 2) for n, (_, f) in SHAKES.items()}
        for n, v in got.items():
            s.number("shake_%s_%dfps_s" % (n.replace(":", "_"), fps), v)
        s.check("%d fps: each shake lasts its LP1 time (+-0.06 s)" % fps, all(abs(got[n] - want[n]) <= 0.06 for n in want), got=got, lp1=want)
    s.write("fps.lp1Shakes", 0, undo=False)
    old = _length(s, *SHAKES["1:6"], 60)
    s.check("the old way: twice as long (the test sees the fault)", 3.7 <= old <= 4.3, got=old)
