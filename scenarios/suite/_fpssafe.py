"""Turbo3 2026-12-23: helpers of the fpssafe_* scenarios ([General] FpsSafe, dll\\src\\fpssafe.cpp). Each one runs the same
moment in steps of a 60 fps frame and of a 240 fps frame (door `time step N dt`) and compares the two. Bars: with the fix
on 240 is within 8 % of 60, the 60 fps number is the same with it off and on, and with it off 240 is far off."""
import math

REF = 29.97 / 60                      # a 60 fps frame in the game's time units
DT = {60: REF, 240: REF / 4}


class Raw:
    """raw reads / writes of a unit while the game is paused"""

    def __init__(self, s):
        self.s = s
        s.call("cheat", "god", "on")
        s.cleanups.append(lambda: s.call("cheat", "god", "off"))
        s.party(False)
        s.cleanups.append(lambda: s.party(True))
        s.check("all values are patched (fps.sites = 12)", s.read("fps.sites") == 12, n=s.read("fps.sites"))

    def pause(self):
        self.s.pause()
        self.s.cleanups.append(lambda: self.s.call("time", "resume"))

    def rd(self, a, t="f32"):
        return self.s.read("@0x%X:%s" % (a, t))

    def wr(self, a, v, t="f32"):
        self.s.write("@0x%X:%s" % (a, t), v, unsafe=True, undo=False)

    def pos(self, a):
        return [self.rd(a + o) for o in (0x30, 0x34, 0x38)]

    def put(self, a, p, at=0x30):
        for i, v in enumerate(p):
            self.wr(a + at + 4 * i, float(v))

    def act(self, a):
        w = int(self.rd(a + 0x18, "u32") or 0)
        return (w >> 8) & 255, (w >> 16) & 255, w >> 24

    def setact(self, a, mode, act, step):
        for o, v in ((0x19, mode), (0x1A, act), (0x1B, step)):
            self.wr(a + o, v, "u8")

    def step(self, fps, n=1):
        while n > 0:
            k = min(n, 480)
            self.s.ok("time", "step", k, "%.6f" % DT[fps], timeout=60)
            n -= k

    def units(self, cls):
        u = self.s.units("--class", cls, "--raw", "--kind", "all") or []
        p = self.s.read("player.mPos")
        return [int(x["addr"], 16) for x in sorted(u, key=lambda x: math.dist(x["pos"], p))]

    def spawn(self, cls, settle=2):
        r = self.s.ok("spawn", cls, "here")
        self.s.sleep(settle)
        return int(r["unit"], 16)

    def me(self):
        p = self.s.read("player.mPos")
        u = self.s.units("--raw", "--kind", "H") or []
        return int(min(u, key=lambda x: math.dist(x["pos"], p))["addr"], 16)


def compare(s, r, name, unit, fn, off=1.6, tol=0.08):
    """fn(fps) -> a number; checks 60 against 240 with fps.safe off and on. off: how far apart they are without the fix"""
    v = {}
    try:
        for safe in (0, 1):
            s.write("fps.safe", safe, undo=False)
            for fps in (60, 240):
                r.step(fps)
                v[safe, fps] = fn(fps)
                s.number("%s_%s_%d" % (name, "on" if safe else "off", fps), v[safe, fps])
    finally:
        s.write("fps.safe", 1, undo=False)
    a, b = v[0, 60], v[0, 240]
    s.log("    %s (%s): fix off 60 fps %.1f / 240 fps %.1f; on %.1f / %.1f" % (name, unit, a, b, v[1, 60], v[1, 240]))
    ratio = max(a, b) / max(1e-6, min(a, b))
    s.check("%s: without the fix 240 fps differs from 60" % name, ratio >= off, ratio=round(ratio, 2))
    s.check("%s: the fix leaves 60 fps alone" % name, abs(v[1, 60] - a) <= 0.02 * abs(a), off=a, on=v[1, 60])
    s.check("%s: with the fix 240 fps matches 60" % name, abs(v[1, 240] - v[1, 60]) <= tol * abs(v[1, 60]),
            fps60=v[1, 60], fps240=v[1, 240])
