"""LP1 effects flicker checks (Flake2 2026-11-06; Flake's survey method, work/scratch/flake/survey.py + stats.py).

At each point: teleport, 150 still frames, then a 360 degree game-camera turn (dev.turn 120 deg/s, 330 frames), counting
one-frame spikes of the frame mean (> 1.5, "whole-frame flashes") and of the 8 x 8 region means (> 12) in fx stats.
At the first point the same turn also runs with fx off (control: what the camera / scene alone does).
Also: the frame's temporary vertex buffer must not run full (fx status temp_vb_*; [LP1Test] FxTempVBMB): when it did,
effect batches were dropped in a different order every frame = the flicker found 2026-11-06.
Note for whoever runs it: it renders at full speed for ~10 s per point; don't run it while Chris plays (game\\LP2)."""
import csv, os, threading


def spikes(path):
    rows = [[float(x) for x in r[:72]] for r in list(csv.reader(open(path)))[1:] if r]
    def count(series, thr):
        return sum(1 for i in range(1, len(series) - 1)
                   if (series[i] - series[i - 1] > thr and series[i] - series[i + 1] > thr)
                   or (series[i - 1] - series[i] > thr and series[i + 1] - series[i] > thr))
    whole = count([r[1] for r in rows], 1.5)
    region = sum(count([r[8 + c] for r in rows], 12.0) for c in range(64))
    return whole, region, len(rows)


def turn(s, gdir):
    res = {}
    t = threading.Thread(target=lambda: res.__setitem__("r", s.call("fx", "stats", 330, 1)))
    s.write("dev.turn", 120, undo=False)
    t.start(); t.join()
    s.write("dev.turn", 0, undo=False)
    return spikes(os.path.join(gdir, "fxstats.csv"))


def run_points(s, stage, points, max_whole=3, max_region=40):
    s.warp("lp1 %d" % stage)
    if not s.ok("fx", "status").get("active"):
        s.ok("fx", "on")
        s.cleanups.append(lambda: s.call("fx", "off"))
        s.sleep(2.0)
    fx = s.ok("fx", "status")
    if not s.check("LP1 effects running", fx.get("active") and fx.get("enabled") == 1, sets=len(fx.get("sets", []))):
        return
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.call("cheat", "god", "on")   # Chris 2026-11-06: nothing may end the run (boss / Akrid)
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.write("shot.hideHud", 1)
    gdir = s.ok("status")["game_dir"]
    s.call("fx", "status")   # resets the temp_vb_* counters
    for i, p in enumerate(points):
        s.teleport(p[0], p[1] + 30, p[2], settle=1.5)
        s.ok("fx", "stats", 150, 1)
        sw, sr, n1 = spikes(os.path.join(gdir, "fxstats.csv"))
        tw, tr, n2 = turn(s, gdir)
        s.number("p%d_still_whole" % i, sw)
        s.number("p%d_turn_whole" % i, tw)
        s.number("p%d_turn_region12" % i, tr)
        s.check("point %d still: no flash" % i, sw <= 1, whole=sw, region12=sr, frames=n1)
        s.check("point %d turning: <= %d whole-frame flashes" % (i, max_whole), tw <= max_whole, whole=tw, frames=n2)
        s.check("point %d turning: <= %d region flashes" % (i, max_region), tr <= max_region, region12=tr, frames=n2)
        if i == 0:
            s.ok("fx", "off"); s.sleep(0.5)
            cw, cr, _ = turn(s, gdir)
            s.ok("fx", "on"); s.sleep(2.0)
            s.number("p0_control_turn_whole", cw)
            s.number("p0_control_turn_region12", cr)
    st = s.ok("fx", "status")
    size, peak, full = st.get("temp_vb_size", 0), st.get("temp_vb_peak_use", 0), st.get("temp_vb_full_frames", -1)
    s.number("temp_vb_peak_mb", round(peak / 1048576.0, 2), " MB")
    s.check("temporary vertex buffer never full", full == 0 and size > 2 * 1048576, size=size, peak=peak, full_frames=full)
