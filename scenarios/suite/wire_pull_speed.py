r"""Pace 2026-11-25 (parity s223-SQ06 / s223-TI12 / m01-PF10): the squad leader's wire pull takes LP1's time.
Real LP1 (game\LP1t, s223 leader to the walkway, 11 ms samples, LP1 game time): act 0x2500 1.04 s = 0.41 s standing at
the foot of the wire (fire motion 0x9B, the body sways <= 25 cm) + 0.61 s flight to the rim (~1750 cm/s), then 0x2600.
LP1 and LP2 pull at the same 60 cm per 1/30 s (LP1 uHuman 0x0083EEF0, LP2 uHuman::vfunc_373 0x00C5C4C0); the player's
grapple is the same code in both games. Ours flew at once (0x2500 0.5 s): LP2's scripted shot leaves the anchor already
stuck, so (0, 0x25) skipped the fire motion. Now lp1_sqgrapple.cpp holds the body 0.41 s with the fire motion 0x4A."""
import math
import time

NAME = "s223 squad grapple: LP1's wire pull timing (0.41 s fire, then ~1750 cm/s)"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "pace", "wire_pull")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 104")   # a fresh Mission 0
    s.warp("lp1 223")
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    seq0 = s.event_seq()
    s.teleport(17855, 60, -49192)   # zone h2: the leader's run to the walkway
    rows, t0 = [], time.time()
    while time.time() - t0 < 10:
        gt = s.call("read", "time.gameTime").get("value") or 0
        for u in s.call("units", "list", "--kind", "H", "--class", "uHm04", "--fields", "mActNo", "--limit", "4").get("units", []):
            if 15500 < u["pos"][0] < 17600 and -50300 < u["pos"][2] < -48200:
                rows.append((gt / 29.97, u["fields"].get("mActNo"), u["pos"]))
                break
        if rows and rows[-1][1] == 0x2800:
            break
        time.sleep(0.02)
    pull = [r for r in rows if r[1] == 0x2500]
    hang = next((r for r in rows if r[1] == 0x2600), None)
    s.check("fire + pull (0x2500) then hang (0x2600)", bool(pull) and hang is not None)
    if not pull or not hang:
        return
    t_pull = hang[0] - pull[0][0]
    s.number("pull_act_s", round(t_pull, 2), " s (LP1 1.04)")
    s.check("0x2500 lasts ~1 s (LP1 1.04: 0.41 fire + 0.61 flight; ours' run-in ends ~3 m nearer the rim)", 0.8 <= t_pull <= 1.25, t=round(t_pull, 2))
    p0 = pull[0][2]
    start = next((r for r in pull if math.dist(r[2], p0) > 60), None)
    hold = (start[0] - pull[0][0]) if start else None
    if hold is not None:
        s.number("fire_hold_s", round(hold, 2), " s (LP1 0.41)")
    s.check("stands at the foot of the wire ~0.4 s first (LP1 0.41 s)", hold is not None and 0.3 <= hold <= 0.55, hold=hold)
    if start:
        fl = hang[0] - start[0]
        sp = math.dist(start[2], hang[2]) / max(fl, 0.01)
        s.number("pull_cm_s", round(sp), " cm/s (LP1 ~1750)")
        s.check("flies up at ~1750 cm/s (LP1; 60 cm per 1/30 s in both)", 1400 <= sp <= 2100, speed=round(sp))
    ev = s.wait_event("lp1_log", since=seq0, timeout=0.5, text="*pulls up the wire after LP1's*")
    s.check("lp1_sqgrapple held the pull for LP1's fire motion", ev.get("ok"))
