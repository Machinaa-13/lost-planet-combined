"""Turbo 2026-11-29: the door's test-only fast mode (`time speed <x>`, fixed game step) in the dev room.
  1. time speed 3: time.speed 3, the game clock (time.gameSeconds) runs faster than the wall clock (dev room: 2.3-2.4x
     measured on LP2m with 9 other copies running; the check wants > 1.3x), the test clock (read time test_clock,
     LpcTestNow: what the LP1 runtime's timers use) follows game time, events carry gt.
  2. time seed 7 is accepted; time speed off: back to the normal frame timer (speed 0, game clock ~ wall clock)."""
NAME = "turbo: time speed 3 (fixed step) runs the game faster, test clock follows game time, speed off restores"
NEEDS = "dev"
TAGS = ("turbo", "door", "quick")
XFAIL = None

import time


def run(s):
    s.cleanups.append(lambda: s.call("time", "speed", "off"))
    r = s.ok("time", "speed", "3")
    s.check("1. time speed 3 accepted", r.get("ok"), new=r.get("new"))
    time.sleep(1.5)
    a = s.call("time")
    w0, g0, c0 = time.time(), a.get("game_seconds", 0), a.get("test_clock", 0)
    seq = s.event_seq()
    time.sleep(3.0)
    b = s.call("time")
    w1, g1, c1 = time.time(), b.get("game_seconds", 0), b.get("test_clock", 0)
    rate = (g1 - g0) / (w1 - w0)
    s.number("game_per_wall", rate)
    s.number("render_fps", b.get("render_fps", 0))
    s.check("1. time.speed reads 3", float(s.read("time.speed")) == 3.0)
    # a busy PC (many copies, Chris's game: copies yield) may not have the frames: then the rate is only recorded,
    # but each update must still be the fixed step (game s per frame = 0.25 / 29.97)
    fps = float(b.get("render_fps") or 0)
    s.check("1. game clock faster than wall clock (> 1.3x; or fewer than 200 fps free on this PC)",
            rate > 1.3 or (fps < 200 and abs(rate - fps * 0.25 / 29.97) < 0.25), rate=round(rate, 2), fps=round(fps))
    s.check("1. test clock follows game time (within 5 %)", abs((c1 - c0) - (g1 - g0)) <= 0.05 * (g1 - g0) + 0.05,
            test_clock=round(c1 - c0, 2), game=round(g1 - g0, 2))
    r = s.call("time", "seed", "7")
    s.check("2. time seed 7 accepted", r.get("ok"), new=r.get("new"))
    ev = s.events(max(1, seq - 200))   # the ring's newest events (the warp's at least)
    s.check("1. events carry gt (game seconds)", bool(ev) and all("gt" in e for e in ev[-50:]), n=len(ev))
    s.ok("time", "speed", "off")
    time.sleep(1.5)
    a = s.call("time")
    w0, g0 = time.time(), a.get("game_seconds", 0)
    time.sleep(2.0)
    b = s.call("time")
    rate = (b.get("game_seconds", 0) - g0) / (time.time() - w0)
    s.check("2. speed off: time.speed 0, game clock ~ wall clock", float(s.read("time.speed")) == 0.0 and 0.8 < rate < 1.1,
            rate=round(rate, 2))
