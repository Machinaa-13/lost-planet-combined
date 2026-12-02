r"""Hive4 2026-12-02 (s223-EN04 / EN05 / EN07): the group-100 Green Eye's moves as real LP1 (LP1h, Frida tracer
work\tools\frida\ak10_trace.py; notes\engine\lp1.md "Green Eye beam, stomp / foot effects, turn (Hive4)"):
- rear-up (act (1, 4)): the kind-4 effect 0x4000103 (ak1024) once, at joint 0; no 2D SE (Ak10's AK_COMMON_00 3 is gone);
- feet: FootEffectControl plants (ak1001 at y 51 + AK_1000 180..184 at the same point): LP1h 46 in a lunge (1, 1),
  0.1-1 per second walking / idle;
- turns (2, 0xA / 0xB / 4 / 5): joint 0 re-posed, idle blended from it: joint 0's world position moves < 15 cm in the
  two updates after the switch (LP1h: the same position before / after, (10831, 535, -53157) at the first turn);
- path beams (1, 0x13) / (1, 0x14), script 9: the beam effect on joint 50 aimed at the path (uShellEffectA0 mode 5),
  ended when the act stops aiming; 0x14's aimed span (steps 2..4) 3.5 s with you far away (LP1h 2.48 + 1.00 s) and
  its repeat every ~8.5 s (LP1h 8.5 s).
Needs the moves data: python lp1-port/lp1_ak10_fx.py (lpc\fx\ak10\ak10_moves.txt + moves\*.efl)."""
# Hive4 2026-12-02
NAME = "Green Eye moves = LP1: rear-up / foot effects + foot SE, turn re-pose, path beams (timing)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "gemoves")
XFAIL = None

import re
import time


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5); t += 1.5
        else:
            s.sleep(0.5); t += 0.5


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    fx0 = s.call("mission", "ak10", "fx")
    if not fx0.get("data"):
        s.check("moves data installed (python lp1-port/lp1_ak10_fx.py)", False)
        return
    s.ok("cheat", "god", "on"); s.ok("cheat", "notarget", "on"); s.ok("party", "off")
    s.ok("teleport", 12476.8, 102.1, -54292.2)
    s.sleep(0.5)
    seq = s.event_seq()
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    skip_demos(s, 6.0)
    t0 = time.time()
    beams = []          # (start, end) wall seconds of each beam
    on = None
    plants_lunge = None
    while time.time() - t0 < 150:
        fx = s.call("mission", "ak10", "fx")
        b = fx.get("beam") or []
        now = time.time() - t0
        if b and on is None:
            on = now
        elif not b and on is not None:
            beams.append((on, now)); on = None
        if len(beams) >= 3:
            break
        s.sleep(0.25)
    fx = s.call("mission", "ak10", "fx")
    for k in ("rears", "foot_plants", "foot_se", "foot_se_failed", "beams", "spawn_failed"):   # counters run since the game start
        fx[k] = (fx.get(k) or 0) - (fx0.get(k) or 0)
    s.number("rears", fx.get("rears"), "")
    s.number("foot_plants", fx.get("foot_plants"), "")
    s.number("foot_se", fx.get("foot_se"), "")
    s.number("beams", fx.get("beams"), "")
    s.check("rear-up effect (0x4000103) once", fx.get("rears") == 1, rears=fx.get("rears"))
    s.check("foot plants with their SE", (fx.get("foot_plants") or 0) >= 20 and fx.get("foot_se") == fx.get("foot_plants"),
            plants=fx.get("foot_plants"), se=fx.get("foot_se"), se_failed=fx.get("foot_se_failed"))
    s.check("no effect spawn failed", fx.get("spawn_failed") == 0, failed=fx.get("spawn_failed"))
    s.check("path beams ran and ended (>= 2)", len(beams) >= 2, beams=beams)
    if len(beams) >= 3:
        spans = [round(e - a, 2) for a, e in beams]
        gaps = [round(beams[i + 1][0] - beams[i][0], 2) for i in range(len(beams) - 1)]
        s.number("beam_span_s", spans[-1], " s")
        s.check("0x14 aimed 3.5 s (LP1h 2.48 + 1.00) +- 0.6", abs(spans[-1] - 3.5) < 0.6, spans=spans)
        s.check("0x14 every ~8.5 s (LP1h 8.5) +- 1.2", abs(gaps[-1] - 8.5) < 1.2, gaps=gaps)
    # LPC.log lines through the door's lp1_log events
    turns, after, se2d = [], [], 0
    for e in s.events(seq, "lp1_log"):
        t = e.get("text", "")
        if "turn 0x" in t and "re-posed" in t:
            turns.append(t)
        m = re.search(r"after the turn \(\+(\d) update\).*?, ([\d.]+) cm from before", t)
        if m:
            after.append(float(m.group(2)))
        if "SE 0x04000069" in t.upper() or "SE 0x04000103" in t.upper():
            se2d += 1
    s.check("turns re-pose joint 0 (LP1 actTurn step 4)", len(turns) >= 1 and all("ok" in t for t in turns), turns=turns[:3])
    s.check("joint 0 continuous after the turn (< 15 cm)", len(after) >= 1 and max(after) < 15.0, after=after[:6])
    s.check("no 2D stomp / rear SE (they are effects)", se2d == 0, se2d=se2d)
