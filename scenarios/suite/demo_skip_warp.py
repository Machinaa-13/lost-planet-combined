r"""Cine2 2026-11-24 (crash LP2r 20261124-181804: 0xC0000096 in nvgpucomp32 from sPlanetMain::vfunc_06_frame): an LP1
cut-scene skipped in the same moment as a warp. The skip ended the demo normally while the area was already being torn
down: the viewport camera read 0, EndScheduler put the old area's camera back, and the next frame crashed. Now a skip
during a stage change (a warp loading, the scene not the game's, or the viewport camera 0) drops the demo instead,
and EndScheduler never restores a camera over 0. A player can skip during a stage change too (not only a dev warp).
Checks, several rounds: play d22x06, `warp lp1 223` and `mission demo skip` sent back to back; the game must come back
in s223 with its game thread running, the demo idle, and no new crash report."""
import os
import time

NAME = "LP1 cut-scene skip racing a warp: no crash, the demo is dropped"
NEEDS = "lp1 223"
TAGS = ("lp1", "demo", "s223", "crash")
XFAIL = None
ROUNDS = 4

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))     # D:\Lost Planet Combined


def crash_files(copy):
    d = os.path.join(ROOT, "game", copy, "crash")
    return set(f for f in os.listdir(d) if f.endswith("-exception.txt")) if os.path.isdir(d) else set()


def run(s):
    before = crash_files(s.copy)
    s.cleanups.append(lambda: s.call("mission", "demo", "skip"))
    for r in range(ROUNDS):
        for i in range(60):   # anything still playing (the stage's opening demos after a warp) first
            if s.call("mission", "demo", "status").get("state") == "idle":
                break
            if i % 5 == 4:
                s.call("mission", "demo", "skip")
            s.sleep(0.5)
        s.ok("mission", "demo", "play", "d22x06")
        t0 = time.time()
        while time.time() - t0 < 30:
            d = s.call("mission", "demo", "status")
            if d.get("state") == "playing" and d.get("frame", 0) >= 20 + 10 * r:
                break
            s.sleep(0.05)
        s.check("round %d: d22x06 playing" % r, d.get("state") == "playing", state=d.get("state"))
        s.call("warp", "lp1", "223")      # back to back: the skip lands while the area is going
        s.call("mission", "demo", "skip")
        s.warp("lp1 223")                 # waits for the load (and the mission's checkpoint teleport)
        u0 = s.call("time", "status").get("game_updates", 0)
        s.sleep(1.5)
        u1 = s.call("time", "status").get("game_updates", 0)
        s.check("round %d: game thread running after the warp" % r, u1 > u0, updates=(u0, u1))
        st = s.call("status")
        s.check("round %d: back in aArea_1_08" % r, st.get("area") == "aArea_1_08", area=st.get("area"))
    new = crash_files(s.copy) - before
    s.number("new_crash_reports", len(new))
    s.check("no new crash report", not new, files=sorted(new))
    for _ in range(60):
        if s.call("mission", "demo", "status").get("state") == "idle":
            break
        s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.check("demo idle at the end", s.call("mission", "demo", "status").get("state") == "idle")
