r"""Crumble5 2026-11-28: s223's catwalk bridges uOm8637 collapse as LP1's (uOm8637::vfunc_63 0x008AA1E0): plank bodies
from LP1's link layout om8637_00 for the joints within 3 m of the hit, the radius grows 50 cm a frame to 15 m (each new
plank pushed x 0.53 from the hit, force 30), bodies dropped at timer 22, removed at 0 = 200 frames (LP1o: 6.70 s after the
kill). Checks: `mission break 15 break` -> a live host with all 20 plank bodies, the planks fall (> 3 m), removed 6.4-7.0 s
after the break; reset brings the bridge back."""
import time
NAME = "s223 bridge uOm8637: LP1's plank collapse (Havok bodies), removed after 6.7 s"
NEEDS = "lp1 223"
TAGS = ("lp1", "s223", "nevec", "crumble5")
XFAIL = None


def host(s, n):
    for h in (s.call("mission", "crumble").get("live") or {}).get("hosts", []):
        if h.get("n") == n:
            return h
    return None


def run(s):
    s.cleanups.append(lambda: s.call("mission", "break", 15, "reset"))
    s.ok("mission", "break", 15, "reset")
    s.sleep(0.5)
    t0 = time.time()
    s.ok("mission", "break", 15, "break")
    best, end, gone = None, None, None
    while time.time() - t0 < 9.0:
        h = host(s, 15)
        if h:
            best = h if not best or h.get("bodies", 0) >= best.get("bodies", 0) else best
            end = h
            if h.get("finished") and gone is None:
                gone = time.time() - t0
        s.sleep(0.1)
    s.check("a live host made LP1's plank bodies (20)", bool(best) and best.get("bodies") == 20, host=best and {k: best[k] for k in ("bodies", "failed", "state")})
    s.check("the planks fall (max travel > 3 m)", bool(end) and end.get("spread_cm", 0) > 300, spread=end and end.get("spread_cm"))
    s.number("removed_s", gone if gone is not None else -1, " s")
    # LP1's timer counts game time (200 frames); a loaded PC runs our copy below 30 fps and game time falls behind (LP2y:
    # 6.71 s at 119 fps, 8.29 s at 28 fps): real time is only bounded loosely, the reason must be the timer
    ev = s.call("events", "since", 0, "--kind", "lp1_log", "--match", "text=*door 15 (uOm8637): removed*", "--limit", "50").get("events", [])
    why = ev[-1].get("text", "") if ev else ""
    s.check("removed by LP1's timer (200 frames; LP1 6.70 s), 6.4-9.5 s real time", gone is not None and 6.4 <= gone <= 9.5 and "timer ran out" in why,
            took=gone, why=why[-120:])
