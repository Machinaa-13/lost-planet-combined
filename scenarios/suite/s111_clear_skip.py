"""Cine2 2026-11-06 (Chris 19:24: crash skipping d11x00 with [LP1Test] Effects=1; results music over the cut-scene).
EndFlow 2026-11-30: today's order (Flow 2026-11-24, LP1 measured in LP1s: the result screen 0.2 s after the clear, then
A -> d11x00 -> InterMission02). s111 with LP1 effects on: boss kill -> uAk40's LP1 death act -> lp1_clear (~22 s) ->
the Action Report at once, LP1's results theme with it and NOT before -> NEXT LEVEL -> d11x00 plays -> skip at a frame
(943 = Chris's) -> the game lives on (door answers, no new crash report), effects whose parent died under the frozen
world are detached (lp1 demo "parent ... is gone"), the InterMission screen for Mission 2 still comes up.
Frames: env CINE2_FRAMES=<frame> (default 943; one per run, a fresh game each); CINE2_FIGHT=<s> lets the boss fight first.
Each round reloads s111."""
import glob
import os
import random
import time

NAME = "s111 clear: d11x00 skipped at several frames, no crash, results theme only with the report"
NEEDS = None
TAGS = ("lp1", "demo", "s111", "fx")

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def _log_tail(path, start):
    try:
        with open(path, "rb") as f:
            f.seek(start)
            return f.read().decode("latin1", "replace")
    except OSError:
        return ""


def run(s):
    game = os.path.join(ROOT, "game", s.copy)
    logp = os.path.join(game, "LPC.log")
    crashes0 = set(glob.glob(os.path.join(game, "crash", "*.txt")))
    env = os.environ.get("CINE2_FRAMES")
    frames = [int(x) for x in env.split(",")] if env else [943]
    # one round per game start: after a clear, a reload of s111 (warp or the report's RESTART) keeps the mission cleared
    # (the report comes straight back); run the scenario once per frame (CINE2_FRAMES=300, ...)
    frames = frames[:1]
    fx = s.call("fx", "status")
    s.check("LP1 effects on", fx.get("ok") and fx.get("on", fx.get("enabled", True)) is not False, fx=str(fx)[:200])
    for rnd, target in enumerate(frames):
        s.warp("lp1 111")
        s.ok("cheat", "god", "on")
        start = os.path.getsize(logp) if os.path.exists(logp) else 0
        seq = s.event_seq()
        s.ok("mission", "fire", "s0")
        s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
        if rnd == 0:   # the boss bar with its name (Obit's EnemyDisplayName: "GIANT DONGO"): a shot for the eye
            s.sleep(3.0)
            f = s.shot()
            if f:
                s.log("   boss bar shot: " + f)
        fight = float(os.environ.get("CINE2_FIGHT", "0"))   # s of boss fight first (rock rain, drop, partners shooting)
        if fight > 0:
            s.sleep(fight)
        s.ok("mission", "kill", "boss")
        # EndFlow 2026-11-30: uAk40's LP1 death act comes first since Hive2 (clear ~22 s after the kill, LP1 23.3 s)
        c = s.wait_event("lp1_clear", since=seq, timeout=50)
        s.check("r%d lp1_clear" % rnd, c.get("ok"))
        # the report comes at the clear (LP1's result screen moment); d11x00 waits for NEXT LEVEL
        t0 = time.time()
        w = s.wait("ui.report", "==", 1, timeout=10)
        s.check("r%d the report came up at the clear (< 2 s)" % rnd, w.get("met") and time.time() - t0 < 2.0,
                took=round(time.time() - t0, 2))
        d = s.call("mission", "demo", "status")
        s.check("r%d no closing demo before the report" % rnd, d.get("state") != "playing", demo=d.get("demo"), state=d.get("state"))
        s.sleep(2.0)   # an LP1 report takes input after 1.5 s
        text = _log_tail(logp, start)
        a, b = text.find("action report up"), text.find("cue results")
        s.check("r%d results theme not before the report" % rnd, b < 0 or a >= 0 and b > a,
                where=text[b - 200:b + 60] if b >= 0 and not (a >= 0 and b > a) else "")
        s.check("r%d results theme with the report" % rnd, a >= 0 and b > a, report_at=a, results_at=b)
        s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
        s.ok("write", "ui.reportaction", 1)   # NEXT LEVEL -> d11x00
        # d11x00 starts (fade out 0.4 s), then wait for the frame
        t0 = time.time()
        frame, name = -1, ""
        while time.time() - t0 < 120:
            d = s.call("mission", "demo", "status")
            if d.get("state") == "playing":
                frame, name = d.get("frame", -1), d.get("demo") or name
                if frame >= target:
                    break
            elif d.get("state") == "idle" and time.time() - t0 > 10:
                break
            s.sleep(0.05 if frame > target - 40 else 0.5)
        s.check("r%d NEXT LEVEL plays d11x00" % rnd, name == "d11x00", demo=name)
        s.check("r%d d11x00 reached frame %d" % (rnd, target), frame >= target, frame=frame)
        s.ok("mission", "demo", "skip")
        s.number("r%d_skip_frame" % rnd, frame)
        s.sleep(5.0)   # Ending 0.15 s -> world back under black -> InterMission; Chris crashed within the second
        alive = s.call("mission", "demo", "status")
        s.check("r%d game alive 5 s after the skip" % rnd, alive.get("ok") is not False and alive.get("state") in ("idle", "fade in", "hold black"),
                state=alive.get("state"), orphans=alive.get("orphans_fixed"))
        s.check("r%d no new crash report" % rnd, set(glob.glob(os.path.join(game, "crash", "*.txt"))) == crashes0)
        w = s.wait("ui.intermission", "==", 2, timeout=20)
        s.check("r%d InterMission 02 comes up after the skip" % rnd, w.get("met"), took=w.get("elapsed_s"))
        text = _log_tail(logp, start)
        for ln in text.splitlines():
            if "lp1 demo:" in ln and ("is gone" in ln or "gone under the demo" in ln or "had a parent" in ln):
                s.log("   " + ln.strip())
    s.check("no crash report at all", set(glob.glob(os.path.join(game, "crash", "*.txt"))) == crashes0)
