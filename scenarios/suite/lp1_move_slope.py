r"""Ledge (2026-11-24): run pace on LP1 stages, ours vs real LP1 (game\LP1h vs game\LP2e; work\scratch\ledge\probe_*.py).
Flat ground: LP1 3.76 m/s, ours 3.76 (s223 start). Uphill on s223's 30 degree ramp (leg 32, x 9500 -> 8000 at z -60625):
LP1 keeps 3.77 m/s horizontally; LP2 pushes you off the slope along its normal and ran 2.8. src\lp1\lp1_move.cpp makes
the push vertical on ground faces (LP1), on LP1 stages, unless the host rule [Rules] Movement is LP2.
Checks: flat pace, uphill pace with Movement Hybrid (the default) like LP1, and LP2's own pace with Movement LP2."""
import os
import sys
import time

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
import walk as W  # noqa: E402

NAME = "LP1 run pace on slopes: s223 ramp at LP1's 3.77 m/s (Movement Hybrid), LP2's 2.8 with Movement LP2"
NEEDS = None
TAGS = ("lp1", "player", "movement")
XFAIL = None


def unhint(s):
    if s.read("lp1.hintState", 0) == 2:
        s.call("write", "lp1.hintClose", 1)
        s.sleep(0.3)


def face(s, side, yaw):
    for _ in range(60):
        st = side.state()
        e = W.wrap(yaw - st["yaw"]) if st else 0
        if abs(e) < 3:
            break
        side.steer(e)
        s.sleep(0.05)
    side.steer(0.0)


def run_leg(s, side, start, yaw, t_from, t_to):
    """horizontal m/s between t_from and t_to of a W run from start"""
    unhint(s)
    side.teleport(start)
    face(s, side, yaw)
    side.forward(True)
    t0, a, b = time.time(), None, None
    while time.time() - t0 < t_to + 0.1:
        el = time.time() - t0
        p = s.pos()
        if a is None and el >= t_from:
            a = (el, p)
        if el >= t_to:
            b = (el, p)
            break
        s.sleep(0.02)
    side.forward(False)
    s.sleep(0.5)
    return ((b[1][0] - a[1][0]) ** 2 + (b[1][2] - a[1][2]) ** 2) ** 0.5 / 100.0 / (b[0] - a[0])


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.Movement", "Hybrid")
    s.warp("lp1 223")
    s.call("mission", "demo", "skip"); s.sleep(1.0); s.call("mission", "demo", "skip")
    side = W.Ours(s.copy, s.agent)
    s.cleanups.append(side.release)
    flat = run_leg(s, side, [19497, -20, -49331], 270, 1.0, 3.0)
    s.number("flat_mps", round(flat, 2), " m/s")
    s.check("flat run like LP1 (3.76 m/s)", 3.55 <= flat <= 3.95, mps=round(flat, 2))
    up = run_leg(s, side, [9500, 1150, -60625], 270, 0.7, 3.2)
    s.number("uphill_mps", round(up, 2), " m/s")
    s.check("uphill on the 30 degree ramp like LP1 (3.77 m/s horizontal; LP2 2.8)", 3.5 <= up <= 3.95, mps=round(up, 2))
    s.ini("Rules.Movement", "LP2")
    s.sleep(1.5)   # lp1_move.cpp reads the rule once a second
    up2 = run_leg(s, side, [9500, 1150, -60625], 270, 0.7, 3.2)
    s.number("uphill_mps_rule_lp2", round(up2, 2), " m/s")
    s.check("Movement LP2 keeps LP2's own slope pace (~2.8 m/s)", 2.5 <= up2 <= 3.1, mps=round(up2, 2))
    st = s.ok("mission", "ledge").get("status", "")
    s.number("status", st)
