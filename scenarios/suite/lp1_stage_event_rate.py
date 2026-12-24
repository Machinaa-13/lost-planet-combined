"""Turbo3 2026-12-24: the real-time events' waits (uRealEventCtrl waitFrames: s105's and s124's shell hits one after the
other) last as long at 60 fps as at 120, and as long as in LP1. LP1 runs its events once per frame and holds itself at 120
fps (0x006A9710); ours ran them once per drawn frame, so at 60 fps they took twice as long. [LP1Test] Lp1ScriptRate=0 = the
old way: at 60 fps the test has to see the double time, or it couldn't see the fault."""
import re
import time

NAME = "LP1 stage events: the shell hits of s105 and s124 come at LP1's pace at 60 and at 120 fps"
TAGS = ("lp1", "script", "stage2", "events")
XFAIL = None

# event: (script address, the sum of its waitFrames). By address: by number LP1 lets each start once per mission
EVENTS = {"lp1 105": {"1:6": (0x00CB9B78, 90), "1:10": (0x00CB9EB8, 55)},
          "lp1 124": {"1:1": (0x00CB9990, 80), "1:2": (0x00CB9A10, 220), "1:3": (0x00CB9A68, 125), "1:4": (0x00CB9AC0, 375)}}


def _run_all(s, evs, fps):
    """({event: seconds from its start to its end}, drawn frames per second of game time meanwhile), all started together
    at a locked step"""
    s.ok("time", "speed", "1", "step", "%.6f" % (29.97 / fps))
    s.sleep(1.0)
    seq, a0 = s.event_seq(), s.call("read", "time")
    for a, _ in evs.values():
        s.ok("mission", "event", "0x%08X" % a)
    got, t = {}, time.time()
    while len(got) < len(evs) and time.time() - t < 20:
        time.sleep(0.2)
        for e in s.call("events", "since", seq, "--kind", "lp1_log", "--limit", "500").get("events", []):
            m = re.search(r"end \(controller \d+, \d+ ops, ([\d.]+) s\)", e.get("text", ""))
            for n, (a, _) in evs.items():
                if m and re.search("%08X" % a, e["text"], re.I):
                    got[n] = float(m.group(1))
    a1 = s.call("read", "time")
    return got, (a1["frames"] - a0["frames"]) / max(0.1, a1["game_seconds"] - a0["game_seconds"])


def run(s):
    s.cleanups.append(lambda: (s.call("time", "speed", "off"), s.write("fps.lp1Scripts", 1, undo=False)))
    for stage, evs in EVENTS.items():
        s.warp(stage)
        s.sleep(2.0)
        name = "s" + stage.split()[1]
        for fps in (60, 120):
            got, real = _run_all(s, evs, fps)
            want = {n: round(f / 120.0, 2) for n, (_, f) in evs.items()}
            for n, v in got.items():
                s.number("%s_%s_%dfps_s" % (name, n.replace(":", "_"), fps), v)
            # two drawn frames at 60 fps: the event starts and ends on one
            s.check("%s at %d fps: every event lasts as long as in LP1 (+-0.04 s)" % (name, fps),
                    len(got) == len(evs) and all(abs(got[n] - want[n]) <= 0.04 for n in evs) and abs(real - fps) < 0.06 * fps,
                    got=got, lp1=want, fps=round(real, 1))
        if name == "s105":
            s.write("fps.lp1Scripts", 0, undo=False)
            got, real = _run_all(s, evs, 60)
            s.write("fps.lp1Scripts", 1, undo=False)
            s.check("the old way at 60 fps: about twice as long (the test sees the fault)",
                    len(got) == len(evs) and all(1.7 < got[n] / (evs[n][1] / 120.0) < 2.4 for n in evs), got=got, fps=round(real, 1))
