"""Stride2 (2026-11-03, work/scratch/stride2 m.py / suite.py): on foot, W runs straight along the camera, the
sprint (LShift) is faster and goes the same way; the camera doesn't drift while running straight."""
import math
from lib import wrap, yaw_deg

NAME = "on-foot run and sprint follow the camera"
NEEDS = "lp1 104"
TAGS = ("movement", "feel", "quick")
START = (1849.5, -17447.2, 7404.7)  # s104 start, flat (Stride2's suite.py)


def cam_yaw(s):
    c = s.ok("read", "camera")
    p, t = c["pos"], c["target"]
    return yaw_deg(t[0] - p[0], t[2] - p[2])


def leg(s, keys, seconds=2.5):
    s.teleport(*START, settle=1.0)
    y0 = cam_yaw(s)
    s.write("dev.keys", keys, undo=False)
    rows = s.sample(lambda: s.pos(), seconds, every=0.05)
    s.write("dev.keys", 0, undo=False)
    s.sleep(0.6)
    st = rows[int(len(rows) * 0.4):]
    (ta, a), (tb, b) = st[0], st[-1]
    dx, dz = b[0] - a[0], b[2] - a[2]
    speed = math.hypot(dx, dz) / 100.0 / (tb - ta)
    y1 = cam_yaw(s)
    return speed, wrap(yaw_deg(dx, dz) - y1), wrap(y1 - y0)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    run_v, run_dir, run_drift = leg(s, 1)
    s.number("run_speed", run_v, " m/s")
    s.check("run speed plausible (LP1/LP2 run ~3.8 m/s)", 2.5 < run_v < 5.5, speed=run_v)
    s.check("run goes where the camera looks", abs(run_dir) < 12, off_deg=run_dir)
    s.check("camera steady while running", abs(run_drift) < 5, drift_deg=run_drift)
    sp_v, sp_dir, sp_drift = leg(s, 1 | 2)
    s.number("sprint_speed", sp_v, " m/s")
    s.check("sprint faster than run", sp_v > run_v * 1.15, sprint=sp_v, run=run_v)
    s.check("sprint goes where the camera looks", abs(sp_dir) < 12, off_deg=sp_dir)
