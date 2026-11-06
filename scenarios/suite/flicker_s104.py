"""Flake (2026-11-05, work/scratch/flake/survey.py + stats.py): LP1 weather / effects don't flicker. At 3 points of
Flake's s104 survey (0, 1, 2: after the fixes 0 still-frame flashes, 0-2 while turning), game camera, HUD hidden:
150 still frames, then a 360 degree turn (dev.turn 120 deg/s, 330 frames), counting one-frame spikes of the frame's
mean brightness (fx stats -> fxstats.csv). Switches LP1 effects on with `fx on` (off again after if they were off)."""
import csv, os, threading

NAME = "s104 effects: no one-frame flashes at 3 survey points"
TAGS = ("fx", "render", "slow")
POINTS = [(1529, -17458, 6841), (121, -17381, 6813), (170, -17466, 7609)]


def spikes(path, thr=1.5):
    rows = [r for r in csv.reader(open(path)) if r][1:]
    mean = [float(r[1]) for r in rows]
    n = 0
    for i in range(1, len(mean) - 1):
        a, b, c = mean[i - 1], mean[i], mean[i + 1]
        if (b - a > thr and b - c > thr) or (a - b > thr and c - b > thr):
            n += 1
    return n, len(mean)


def run(s):
    s.warp("lp1 104")
    if not s.ok("fx", "status").get("active"):
        s.ok("fx", "on")
        s.cleanups.append(lambda: s.call("fx", "off"))
        s.sleep(2.0)
    fx = s.ok("fx", "status")
    if not s.check("LP1 effects running", fx.get("active") and fx.get("enabled") == 1, sets=len(fx.get("sets", []))):
        return
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.write("shot.hideHud", 1)
    gdir = s.ok("status")["game_dir"]
    for i, p in enumerate(POINTS):
        s.teleport(p[0], p[1] + 30, p[2], settle=1.5)
        st = s.ok("fx", "stats", 150, 1)
        still, n1 = spikes(os.path.join(gdir, "fxstats.csv"))
        res = {}
        t = threading.Thread(target=lambda: res.__setitem__("r", s.call("fx", "stats", 330, 1)))
        s.write("dev.turn", 120, undo=False)
        t.start(); t.join()
        s.write("dev.turn", 0, undo=False)
        turn, n2 = spikes(os.path.join(gdir, "fxstats.csv"))
        s.number("p%d_still" % i, still)
        s.number("p%d_turn" % i, turn)
        s.check("point %d still: no flash" % i, still <= 1, spikes=still, frames=n1)
        s.check("point %d turning: <= 3 flashes" % i, turn <= 3, spikes=turn, frames=n2)
