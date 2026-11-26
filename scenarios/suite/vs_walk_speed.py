r"""Pace 2026-11-25 (parity m01-PF21 / m01-PF11): s104's uVs05 walks and jumps at LP1's pace.
Real LP1 (game\LP1t, s104 uVs05, W held from a standstill, LP1 game time): 159 cm at 0.5 s, 478 at 1 s, 1121 at 2 s,
1749 at 3 s, 2380 at 4 s (~635 cm/s steady, act 0x0200); jump (Space 0.25 s): act 0x0300, off the ground 0.52 s,
peak +691 cm at 1.38 s, down at 2.23 s, act 0 at 2.92 s (landing motion 0x1F: LP1 21 frames, LP2 28). Ours before: ~300 cm/s (478 cm at 2 s): LP1 stages run in the borrowed area
1-08, where LP2's walk step (uVitalSuit::vfunc_336) gives the uVs05 family LP2's slow prologue walk.
Now lp1_vsmove.cpp ([LP1Test] VsMoveLp1=1) turns that special case off while an LP1 stage is loaded."""
import math
import time

NAME = "s104 uVs05: LP1's VS walk speed (~635 cm/s) and jump (+691 cm)"
NEEDS = None
TAGS = ("lp1", "s104", "vs", "pace", "vs_walk")
XFAIL = None
LP1_WALK = {1.0: 478, 2.0: 1121, 3.0: 1749, 4.0: 2380}


def gt(s):
    return (s.call("read", "time.gameTime").get("value") or 0) / 29.97


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def sample(s, secs, on, off):
    rows, t0, held = [], time.time(), True
    on()
    try:
        while time.time() - t0 < secs[1]:
            if held and time.time() - t0 >= secs[0]:
                off()
                held = False
            p = s.call("read", "player").get("pos")
            rows.append((gt(s), p, s.call("read", "player.mActNo").get("value")))
            time.sleep(0.02)
    finally:
        off()
    return rows


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("write", "dev.keys2", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    skip_demos(s)
    s.sleep(2.0)
    us = s.call("units", "list", "--kind", "V", "--class", "uVs05").get("units", [])
    s.check("s104 has its uVs05", bool(us))
    if not us:
        return
    v = us[0]["pos"]
    q = s.call("read", "unit:%s.mQuat" % us[0]["ref"]).get("value") or [0, 0, 0, 1]
    yaw = 2 * math.atan2(q[1], q[3])
    s.teleport(v[0] - 170 * math.sin(yaw), v[1] + 40, v[2] - 170 * math.cos(yaw), settle=1.5)
    s.call("write", "dev.keys", 128)   # E held 1 s (as s223_vs_board.py)
    t0 = time.time()
    while time.time() - t0 < 6 and "Vs05" not in str(s.call("read", "player").get("class")):
        if time.time() - t0 > 1.0:
            s.call("write", "dev.keys", 0)
        time.sleep(0.05)
    s.call("write", "dev.keys", 0)
    s.check("boarded the uVs05", "Vs05" in str(s.call("read", "player").get("class")))
    t0 = time.time()
    while time.time() - t0 < 8 and s.call("read", "player.mActNo").get("value") != 0:
        time.sleep(0.1)
    s.sleep(0.5)

    # walk: W 4 s from a standstill
    rows = sample(s, (4.0, 4.4), lambda: s.call("write", "dev.keys", 1), lambda: s.call("write", "dev.keys", 0))
    t_0, p0 = rows[0][0], rows[0][1]
    for T, want in LP1_WALK.items():
        r = min(rows, key=lambda r: abs(r[0] - t_0 - T))
        d = math.dist(p0[::2], r[1][::2])
        s.number("walk_%gs_cm" % T, round(d), " cm (LP1 %d)" % want)
        s.check("W %.0f s: %.0f cm, LP1 %d (within 8 %%)" % (T, d, want), abs(d - want) <= 0.08 * want, d=round(d), lp1=want)
    acts = {r[2] for r in rows}
    s.check("walks in act 0x0200 (LP1 the same)", 0x200 in acts, acts=sorted(a for a in acts if a is not None))

    # jump: Space 0.25 s
    s.sleep(1.5)
    rows = sample(s, (0.25, 3.3), lambda: s.call("write", "dev.keys2", 2), lambda: s.call("write", "dev.keys2", 0))
    t_0, y0 = rows[0][0], rows[0][1][1]
    pk = max(rows, key=lambda r: r[1][1])
    down = next((r[0] - t_0 for r in rows if r[0] > pk[0] and r[1][1] - y0 < 10), None)
    s.number("jump_peak_cm", round(pk[1][1] - y0), " cm (LP1 691)")
    s.check("jump peak ~+691 cm (LP1) within 60", abs(pk[1][1] - y0 - 691) <= 60, peak=round(pk[1][1] - y0))
    s.check("jump peak at ~1.38 s (LP1)", abs(pk[0] - t_0 - 1.38) <= 0.2, at=round(pk[0] - t_0, 2))
    s.check("back on the ground at ~2.23 s (LP1)", down is not None and abs(down - 2.23) <= 0.2, down=down and round(down, 2))
    end = next((r[0] - t_0 for r in rows if r[0] > pk[0] and r[2] == 0), None)
    s.number("jump_act_s", end and round(end, 2), " s (LP1 2.92)")
    s.check("the jump act (landing included) ends at ~2.92 s (LP1; LP2's own 28-frame landing ended at 3.14)",
            end is not None and abs(end - 2.92) <= 0.12, end=end and round(end, 2))
