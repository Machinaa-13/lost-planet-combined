"""Flow 2026-11-24: helpers for the flow scenarios (m0_no_report.py, intermission.py)."""
import os
import shutil
import time

OUT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "work", "scratch", "flow"))


def shotui(s, tag):
    """a shot with our UI drawn (LPC.shotui), copied to work\\scratch\\flow\\<tag>.png"""
    game = os.path.join(os.path.dirname(OUT), "..", "..", "game", s.copy)
    req, done = os.path.join(game, "LPC.shotui"), os.path.join(game, "LPC.shotui.done")
    if os.path.exists(done):
        os.remove(done)
    open(req, "w").close()
    t0 = time.time()
    while not os.path.exists(done) and time.time() - t0 < 10:
        time.sleep(0.1)
    if not os.path.exists(done):
        return None
    name = open(done, encoding="utf-8", errors="replace").read().strip()
    time.sleep(1.0)
    src = os.path.join(game, "shots", name)
    dst = os.path.join(OUT, tag + ".png")
    try:
        shutil.copy2(src, dst)
    except OSError:
        return None
    return dst


def skip_demos(s, seconds):
    """skip every LP1 demo that plays within <seconds> (d22x02, d70000); returns the names seen"""
    seen = []
    t0 = time.time()
    while time.time() - t0 < seconds:
        d = s.call("mission", "demo", "status")
        name = d.get("demo") or ""
        if d.get("state") == "playing" and name:
            if name not in seen:
                seen.append(name)
            s.sleep(1.0)
            s.call("mission", "demo", "skip")
        if s.read("ui.report", 0) == 1 or s.read("ui.intermission", 0):
            break
        s.sleep(0.25)
    return seen
