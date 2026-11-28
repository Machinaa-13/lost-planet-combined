r"""Tough5 2026-11-26 (m01 weapons: distance falloff as LP1). Both damage cores scale a shot beyond 10 m by
max(0, 1 - k x d x 0.001) (d = shell start -> hit point, cm). LP1's MG k = 0.15 (shot table 0x00CB5018 type 0 +0x24),
LP2's uWp30 shell uShell00 k = 0.12. Measured on a pinned s104 Dongo (work\scratch\tough5\): LP1h rig per hit at
5 / 10 / 15 / 20 / 30 m: 100 100 80 75 58; ours before 10 10 8.5 7.9 6.7, after ([Falloff] uShell00@10=0.15)
10 10 8.0-8.1 7.3 5.9-6.2. Shotgun pellets (0.15), VS gatling (0.05) and the grenade blast (0) already matched LP1.
Check: lpc\lp1_toughness.ini [Falloff] loaded; MG hits at ~5 m take 10, at ~15 m 7.6..8.3 (LP1 80-81 / 10; LP2's own
k gave 8.5); the dmglog shows k2 0.12 -> k1 0.15 (k2 read from the shell's own data each hit: it is put back)."""
# Tough5 2026-11-26
NAME = "MG distance falloff = LP1 (k 0.15 instead of LP2's 0.12) on LP1 stages"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "falloff")
XFAIL = None

import math

WAKE = (-12342.8, -17250, -14985.7)   # s104 group 2 Dongos


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "dmglog", "off"))
    s.warp("lp1 104")
    fo = s.call("mission", "tough", "falloff")
    rules = fo.get("rules") or {}
    s.check("[Falloff] rules loaded (python lp1-port/lp1_toughness.py)", abs((rules.get("uShell00@10") or 0) - 0.15) < 1e-4 and fo.get("on"),
            rules=rules)
    if not rules:
        return
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.call("give", "mg")
    s.ok("teleport", *WAKE)
    tgt = None
    for _ in range(40):
        s.sleep(0.25)
        us = [u for u in s.call("units", "--class", "uAk09", "--limit", "40", "--raw").get("units", []) if (u.get("life") or 0) > 0]
        if us:
            us.sort(key=lambda u: u.get("dist", 0))
            tgt = us[0]
            break
    s.check("a Dongo woke", tgt is not None)
    if not tgt:
        return
    s.sleep(1.5)
    t = [u for u in s.call("units", "--class", "uAk09", "--limit", "40", "--raw").get("units", []) if u["ref"] == tgt["ref"]][0]
    tp, addr = t["pos"], t["addr"]
    me = s.call("read", "player").get("pos") or list(WAKE)
    dx, dz = me[0] - tp[0], me[2] - tp[2]
    d0 = math.hypot(dx, dz) or 1.0
    ux, uz = dx / d0, dz / d0
    s.ok("mission", "tough", "pin", addr, tp[0], tp[1], tp[2], math.degrees(math.atan2(ux, uz)))
    sign = {}

    def cam():
        r = s.call("read", "camera")
        return r["pos"], r["target"]

    def yerr():
        p, q = cam()
        return (math.degrees(math.atan2(tp[0] - p[0], tp[2] - p[2])) - math.degrees(math.atan2(q[0] - p[0], q[2] - p[2])) + 540) % 360 - 180

    def perr():
        p, q = cam()
        return math.degrees(math.atan2(tp[1] + 100 - p[1], math.hypot(tp[0] - p[0], tp[2] - p[2]))) - \
            math.degrees(math.atan2(q[1] - p[1], math.hypot(q[0] - p[0], q[2] - p[2])))

    def settle(field, err, tol, gain, cap, n=60):
        for _ in range(n):
            e = err()
            if abs(e) < tol:
                return
            rate = max(-cap, min(cap, gain * e)) * sign.get(field, 1)
            s.call("write", field, "%.1f" % rate)
            s.sleep(0.15)
            s.call("write", field, "0")
            if field not in sign:
                sign[field] = -1 if abs(err()) > abs(e) else 1

    res = {}
    for dist in (5, 15):
        s.ok("teleport", tp[0] + ux * dist * 100, tp[1] + 30, tp[2] + uz * dist * 100)
        s.sleep(1.2)
        nxt = s.call("mission", "tough", "dmglog", "on").get("next", 0)
        for _ in range(2):
            settle("dev.turn", yerr, 1.5, 3.0, 150.0)
            settle("dev.turnY", perr, 0.7, 3.0, 100.0, 40)
            s.call("give", "mg")
            s.call("write", "dev.fire", "1")
            s.sleep(1.2)
            s.call("write", "dev.fire", "0")
        s.sleep(0.6)
        calls = [x for x in s.call("mission", "tough", "dmg", "since", nxt).get("calls", []) if x.get("unit", "").lower() == addr.lower()]
        res[dist] = [x for x in calls if (x.get("drop") or 0) > 0 and x.get("shape") != 0]   # body hits (shape 0 = its weak back)
        s.number("hits_%dm" % dist, len(res[dist]))
        if res[dist]:
            s.number("drop_per_hit_%dm" % dist, round(sum(x["drop"] for x in res[dist]) / len(res[dist]), 3))
    near, far = res.get(5, []), res.get(15, [])
    s.check("MG hits at 5 m take 10 (no falloff inside 10 m, LP1 100)", len(near) >= 3 and all(abs(x["drop"] - 10.0) < 0.05 for x in near),
            drops=[round(x["drop"], 2) for x in near][:12])
    s.check("MG hits at 15 m take LP1's 8.0 (7.6..8.3; LP2's own k gave 8.5)",
            len(far) >= 3 and all(7.6 <= x["drop"] <= 8.3 for x in far), drops=[round(x["drop"], 2) for x in far][:12])
    s.check("dmglog: LP2's k 0.12 -> LP1's 0.15 used, the shell's own k still 0.12 at every hit",
            len(far) > 0 and all(abs(x.get("k2", 0) - 0.12) < 1e-4 and abs(x.get("k1", 0) - 0.15) < 1e-4 for x in far),
            sample=[(x.get("k2"), x.get("k1")) for x in far[:3]])
