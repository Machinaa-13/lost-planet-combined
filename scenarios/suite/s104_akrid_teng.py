r"""Dead4 2026-12-22 (parity m01-EN02): when a frozen Akrid gives its T-ENG on an LP1 stage, as LP1.
LP1u, s104 (work\scratch\dead4\lp1c_*.json): a dead Chryatis (uAk00) / Dongo (uAk09) freezes, holds its ice carcass 450
LP1 frames = 15.0 s (uAk00: kill -> hold 3.59 s, shatter 18.64 s; uAk09: 2.77 / 17.81 s), then its class value comes
out in 4 uOm7000 pickups (Chryatis 150, Dongo 50) as it shatters; shooting the carcass breaks it at once (act 0xF)
with that value in 1 pickup. No item crates. LP2 does the same (vfunc_321 / vfunc_322) but adds uOm7004 item crates
when the freeze starts (3 for the Chryatis' fall) and at a kill by shots: lp1_akteng.cpp drops them on LP1 stages
([LP1Test] Lp1AkridTeng=1; door `akteng log`).
  1. fresh s104, the first Chryatis woken (it carries LP1's 350 T-ENG; LP2's params 700) and killed (mLife 0): no uOm7004 crate within 25 s; the rule caught LP2's
     freeze-start crates; carcass hold 14.5..15.5 s; at the shatter one 4-pickup set of 150 (4 uOm7000 seen).
  2. a Dongo killed, its carcass shot: it breaks within 3 s (act 0x17 = LP1's 0xF) with one pickup of 50."""
NAME = "s104 frozen Akrid give their T-ENG as LP1 (hold 15 s, value at the shatter or when shot; no item crates)"
NEEDS = None
TAGS = ("s104", "akrid_teng")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402


def act(s, a):
    w = s.read("@0x%X+0x18:u32" % a) or 0
    return ((w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)


def new_om(s, before):
    return [u for u in s.units("--kind", "all", "--raw", "--limit", "0") if u["class"] in ("uOm7000", "uOm7004")
            and u["addr"] not in before]


def gone(s, addr):
    return not [u for u in s.units("--kind", "all", "--raw", "--limit", "0", "--dead") if u["addr"] == addr]


def nearest(s, cls, near=60):
    us = [u for u in s.units("--kind", "all", "--raw", "--limit", "0")
          if u["class"] == cls and (u.get("life") or 0) > 0 and u.get("dist", 1e9) < near]
    return sorted(us, key=lambda x: x.get("dist", 1e9))[0] if us else None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104", fresh=True)
    s.teleport(-2780, -17440, 9803, settle=3)
    s.call("cheat", "notarget", "off")
    s.teleport(-5700, -17750, 3400, settle=0.5)
    u = None
    for _ in range(40):
        u = nearest(s, "uAk00", 30)
        if u and u["pos"][1] > -17850 and abs(u["pos"][0] + 5920.6) > 50:
            break
        s.sleep(1.0)
    s.check("1. a Chryatis came out", bool(u))
    if not u:
        return
    s.sleep(2.0)
    s.call("cheat", "notarget", "on")
    a = int(u["addr"], 16)
    mx = s.read("@0x%X+0x18E0:f32" % a)
    en = s.read("@0x%X+0x18E4:f32" % a)
    s.number("chryatis_teng", en)
    s.check("1. the Chryatis carries LP1's 350 T-ENG (LP2's params: 700)", mx == 350 and en == 350, max=mx, now=en)
    before = {x["addr"] for x in s.units("--kind", "all", "--raw", "--limit", "0")}
    s.call("akteng", "reset")
    b0 = s.call("akteng").get("boxes_dropped", 0)
    s.write("unit:%s.mLife" % u["ref"], 0, unsafe=True, undo=False)
    t0 = time.time(); hold = shatter = tim = None; seen = {}
    while time.time() - t0 < 25:
        t = time.time() - t0
        if gone(s, u["addr"]):
            shatter = shatter or t
            if t - shatter > 1.0:
                break
        else:
            k = act(s, a)
            if k == (4, 0x16, 2) and hold is None:
                hold = t
                tim = s.read("@0x%X+0xB80:f32" % a)
            if k[:2] == (4, 0x16) and k[2] >= 3 and shatter is None:
                shatter = t
        for o in new_om(s, before):
            seen.setdefault(o["addr"], (round(t, 2), o["class"]))
        s.sleep(0.1)
    r = s.call("akteng")
    crates = [v for v in seen.values() if v[1] == "uOm7004"]
    teng = [v for v in seen.values() if v[1] == "uOm7000"]
    sets = [c for c in r.get("log", []) if c.get("who", "").startswith("shatter")]
    s.number("hold_s", round(shatter - hold, 2) if hold and shatter else -1)
    s.number("crates", len(crates))
    s.check("1. no item crate (LP1 has none)", not crates, crates=crates)
    s.check("1. LP2's freeze-start crates caught by the rule", r.get("boxes_dropped", 0) - b0 >= 1,
            boxes_dropped=r.get("boxes_dropped", 0) - b0)
    s.number("hold_timer", tim if tim is not None else -1)
    # the rule is the timer (LP1 450 frames = 15.05 s measured); wall time is looser (10 copies at once slow frames)
    s.check("1. the carcass holds 450 frames (timer 440..451 as it starts) and 14..17.5 s of wall time (LP1 15.05 s)",
            tim is not None and 440 <= tim <= 451 and hold and shatter and 14.0 <= shatter - hold <= 17.5,
            timer=tim, hold=hold and round(hold, 2), shatter=shatter and round(shatter, 2))
    s.check("1. at the shatter: one set of 150 T-ENG in 4 pickups (LP1: 4 uOm7000, param 150)",
            len(sets) == 1 and sets[0]["amount"] == 150 and sets[0]["count"] == 4 and len(teng) >= 4 and
            all(abs(x[0] - shatter) < 1.0 for x in teng), sets=[(c["amount"], c["count"]) for c in sets],
            pickups=[x[0] for x in teng])

    s.call("cheat", "notarget", "off")
    s.teleport(-12400, -17150, -14800, settle=4)
    s.call("cheat", "notarget", "on")
    d = None
    for _ in range(20):
        d = nearest(s, "uAk09")
        if d:
            break
        s.sleep(0.5)
    s.check("2. a Dongo is up", bool(d))
    if not d:
        return
    da = int(d["addr"], 16)
    s.write("unit:%s.mLife" % d["ref"], 0, unsafe=True, undo=False)
    t0 = time.time()
    while time.time() - t0 < 8 and act(s, da) != (4, 0x16, 2):
        s.sleep(0.1)
    p = [x for x in s.units("--kind", "all", "--raw", "--limit", "0", "--dead") if x["addr"] == d["addr"]][0]["pos"]
    s.teleport(p[0] + 500, p[1] + 50, p[2], settle=0.5)
    s.call("akteng", "reset")
    _aim.aim(s, [p[0], p[1] + 60, p[2]], timeout=3.0)
    s.ok("write", "dev.fire", 1)
    t0 = time.time(); broke = None
    while time.time() - t0 < 4:
        if gone(s, d["addr"]) or act(s, da)[:2] == (4, 0x17):
            broke = time.time() - t0
            break
        s.sleep(0.05)
    s.call("write", "dev.fire", 0)
    s.sleep(1.0)
    shot = [c for c in s.call("akteng").get("log", []) if c.get("who", "").startswith("shot carcass")]
    s.number("shot_break_s", round(broke, 2) if broke is not None else -1)
    s.check("2. shooting the carcass breaks it within 3 s (LP1 act 0xF: 1.3 s of MG fire)", broke is not None and broke < 3.0,
            broke=broke and round(broke, 2))
    s.check("2. one pickup of 50 when shot (LP1 0x007035B0: the class value at once)",
            len(shot) == 1 and shot[0]["amount"] == 50, shot=[(c["amount"], c["count"]) for c in shot])
