r"""CoopSync 2026-12-23 (step 3): enemy deaths with real hits, host + guest (notes\engine\network.md "Step 3").
Both copies already paired on an LP1 stage (coop_pair.py up ... --guest-follows). For each shooter (host, then guest):
pick the nearest live <class> unit to a point, pin it there on both copies, put the shooter <dist> cm away with the
machine gun (god, notarget), aim with dev.turn / dev.turnY, hold fire for a short burst, then read the unit's life on
both copies (matched by position: the same unit is in the same place on both); then fire until it dies on the
shooter's side and read both again (life, state, alive).
usage: coop_hits.py [--host LP2d] [--guest LP2h] [--class uAk09] [--at x,y,z] [--dist 700] [--out file.json]"""
import json
import math
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "work", "door"))
import door  # noqa: E402


def opt(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


HOST, GUEST = opt("--host", "LP2d"), opt("--guest", "LP2h")
CLS = opt("--class", "uAk09")
DIST = float(opt("--dist", "700"))
AT = [float(x) for x in opt("--at", "-6343,-11790,-29231").split(",")]
OUT = opt("--out", os.path.join(ROOT, "work", "scratch", "coopsync", "hits.json"))
AGENT = "coopsync"


def c(copy, *a, **kw):
    return door.call(*[str(x) for x in a], instance=copy, agent=AGENT, **kw)


def units(copy):
    return c(copy, "units", "--class", CLS, "--limit", "80", "--raw").get("units", [])


def near(copy, p, alive_only=True):
    best, bd = None, 1e18
    for u in units(copy):
        if alive_only and u.get("life") is not None and u["life"] <= 0:
            continue
        q = u["pos"]
        d = (q[0] - p[0]) ** 2 + (q[1] - p[1]) ** 2 + (q[2] - p[2]) ** 2
        if d < bd:
            best, bd = u, d
    return best, math.sqrt(bd) if best else None


def look(copy, p):
    u, d = near(copy, p, alive_only=False)
    if not u:
        return {"found": False}
    return {"found": True, "life": u.get("life"), "state": u.get("state"), "addr": u.get("addr"), "off_cm": round(d), "pos": [round(x) for x in u["pos"]]}


def mag(copy):   # rounds in the hand weapon's magazine (uWeapon +0x20FA)
    w = c(copy, "read", "@player+0x1688:u32").get("value") or 0
    v = c(copy, "read", "@0x%08X+0x20F8:u32" % w).get("value") if w else None
    return (v >> 16) & 0xFFFF if v is not None else -1


def aim(copy, tp, aimh=100.0):
    sign = {}

    def yaw_err():
        cam = c(copy, "read", "camera")
        p, q = cam["pos"], cam["target"]
        cur = math.degrees(math.atan2(q[0] - p[0], q[2] - p[2]))
        want = math.degrees(math.atan2(tp[0] - p[0], tp[2] - p[2]))
        return (want - cur + 540) % 360 - 180

    def pitch_err():
        cam = c(copy, "read", "camera")
        p, q = cam["pos"], cam["target"]
        cur = math.degrees(math.atan2(q[1] - p[1], math.hypot(q[0] - p[0], q[2] - p[2])))
        want = math.degrees(math.atan2(tp[1] + aimh - p[1], math.hypot(tp[0] - p[0], tp[2] - p[2])))
        return want - cur

    def settle(field, err, tol, n):
        for _ in range(n):
            e = err()
            if abs(e) < tol:
                return e
            rate = max(-150.0, min(150.0, 3.0 * e)) * sign.get(field, 1)
            c(copy, "write", field, "%.1f" % rate)
            time.sleep(0.15)
            c(copy, "write", field, "0")
            if field not in sign:
                sign[field] = -1 if abs(err()) > abs(e) else 1
        return err()

    settle("dev.turn", yaw_err, 2.0, 60)
    settle("dev.turnY", pitch_err, 1.0, 40)
    return round(settle("dev.turn", yaw_err, 2.0, 10), 1), round(pitch_err(), 1)


def run(shooter, other):
    res = {"shooter": shooter}
    tgt, d = near(HOST, AT)
    if not tgt:
        res["error"] = "no live %s near %s on the host" % (CLS, AT)
        return res
    tp = tgt["pos"]
    res["target"] = {"addr_host": tgt["addr"], "pos": [round(x) for x in tp], "life_host": tgt.get("life")}
    for cp in (HOST, GUEST):
        u, _ = near(cp, tp)
        if u:
            c(cp, "mission", "tough", "pin", u["addr"], tp[0], tp[1], tp[2])
    c(shooter, "cheat", "god", "on")
    c(shooter, "cheat", "notarget", "on")
    if "--give" in sys.argv:   # a given uWp30 had an empty magazine in a co-op session (2026-12-23): the loadout's own gun by default
        c(shooter, "give", "mg")
    me = c(shooter, "read", "player").get("pos") or [tp[0] + DIST, tp[1], tp[2]]
    dx, dz = me[0] - tp[0], me[2] - tp[2]
    dd = math.hypot(dx, dz) or 1.0
    if dd < 50:
        dx, dz, dd = 1.0, 0.0, 1.0
    c(shooter, "teleport", tp[0] + dx / dd * DIST, tp[1] + 30, tp[2] + dz / dd * DIST)
    time.sleep(1.5)
    res["aim"] = aim(shooter, tp)
    res["before"] = {"host": look(HOST, tp), "guest": look(GUEST, tp)}
    res["mag_before"] = mag(shooter)
    c(shooter, "write", "dev.fire", "1")
    time.sleep(1.0)
    c(shooter, "write", "dev.fire", "0")
    rows = []
    for k in range(6):
        time.sleep(0.5)
        rows.append({"t": round(0.5 * (k + 1), 1), "host": look(HOST, tp), "guest": look(GUEST, tp)})
    res["after_burst"] = rows
    t0 = time.time()
    dead_at = None
    while time.time() - t0 < 25:
        s = look(shooter, tp)
        if s.get("found") and s.get("life") is not None and s["life"] <= 0:
            dead_at = round(time.time() - t0, 1)
            break
        c(shooter, "write", "dev.fire", "1")
        time.sleep(1.0)
        c(shooter, "write", "dev.fire", "0")
        aim(shooter, tp)
    c(shooter, "write", "dev.fire", "0")
    res["dead_on_shooter_after_s"] = dead_at
    res["mag_after"] = mag(shooter)
    end = []
    for k in range(4):
        time.sleep(1.0)
        end.append({"t": k + 1, "host": look(HOST, tp), "guest": look(GUEST, tp)})
    res["end"] = end
    for cp in (HOST, GUEST):
        c(cp, "mission", "tough", "pin", "off")
    return res


def main():
    out = {"class": CLS, "at": AT, "runs": []}
    for shooter, other in ((HOST, GUEST), (GUEST, HOST)):
        r = run(shooter, other)
        out["runs"].append(r)
        b, a = r.get("before", {}), (r.get("after_burst") or [{}])[-1]
        print("mag %s -> %s" % (r.get("mag_before"), r.get("mag_after")))
        print("%s shoots: before host %s guest %s | after burst host %s guest %s | dead on shooter after %s s | end host %s guest %s" % (
            shooter, b.get("host", {}).get("life"), b.get("guest", {}).get("life"), a.get("host", {}).get("life"), a.get("guest", {}).get("life"),
            r.get("dead_on_shooter_after_s"), (r.get("end") or [{}])[-1].get("host", {}).get("life"), (r.get("end") or [{}])[-1].get("guest", {}).get("life")))
    json.dump(out, open(OUT, "w"), indent=1)
    print("written", OUT)


if __name__ == "__main__":
    main()
