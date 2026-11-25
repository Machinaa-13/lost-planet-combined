"""Walker (2026-11-08): helper for the walk_*.py scenarios: walks legs of work\\lp1ref\\routes\\<stage>.json in the
scenario's copy with work\\lp1ref\\walk.py's walker and checks them against real LP1's times on the same legs
(routes\\<stage>.lp1.json, written by `python work\\lp1ref\\walk.py baseline <stage>` after an LP1 run)."""
import json
import os
import sys

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
import walk as W  # noqa: E402


def walk_legs(s, stage, specs):
    route = json.load(open(os.path.join(W.ROUTES, stage + ".json")))
    bp = os.path.join(W.ROUTES, stage + ".lp1.json")
    base = json.load(open(bp)).get("legs", {}) if os.path.exists(bp) else {}
    side = W.Ours(s.copy, s.agent)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(side.release)
    side.skip_demos(6.0)
    side.c("cheat", "god", "on")
    side.c("cheat", "notarget", "on")
    s.cleanups.append(lambda: side.c("cheat", "god", "off"))
    s.cleanups.append(lambda: side.c("cheat", "notarget", "off"))
    side.seq = side.c("events", "seq")["next"]
    side.stage = stage
    legs = []
    for spec in specs:
        legs += [x for x in W.pick_legs(route, spec) if x not in legs]
    prev = None
    for i, leg in legs:
        first = leg.get("start") or leg["points"][0]
        st = side.state()
        if leg["kind"] == "spot" or prev != i - 1 or not st or W.hd(st["pos"], first) > 400:
            side.teleport(first)
            yaw = W.yaw_to(first, leg["points"][1] if len(leg["points"]) > 1 else first)
            for _ in range(40):
                st = side.state()
                e = W.wrap(yaw - st["yaw"]) if st else 0
                if abs(e) < 6:
                    break
                side.steer(e)
                s.sleep(W.TICK)
            side.steer(0.0)
        r = W.walk_leg(side, leg, s.log)
        prev = i if r["reached"] else None
        key = "leg%d" % i
        s.number(key + "_s", r["seconds"], " s")
        s.number(key + "_mps", r["speed_mps"], " m/s")
        b = base.get(str(i))
        if b and not b.get("reached"):   # LP1 doesn't get through either: the route, not ours (recorded only)
            s.number(key + "_reached_where_lp1_stops", int(r["reached"]))
        else:
            s.check("leg %d %s: reached on foot" % (i, leg["name"][:50]), r["reached"], why=r["why"],
                    end=[round(v) for v in r["end"]] if r["end"] else None, progress_m=r["progress_cm"] / 100)
        if b and not b.get("reached"):   # Ledge 2026-11-24: LP1 falls / stops there too (s111 legs 8 / 9): recorded only
            s.number(key + "_falls", len(r["falls"]))
        else:
            s.check("leg %d: no fall" % i, not r["falls"], falls=[f["pos"] for f in r["falls"]])
        for g in r["grapples"]:
            s.check("leg %d: grapple lifted you" % i, g["ok"], rose_cm=g["rose_cm"])
        if b and b.get("reached") and r["reached"]:
            lim = b["seconds"] * 1.25 + 2.0
            s.check("leg %d: not slower than LP1" % i, r["seconds"] <= lim, ours=r["seconds"], lp1=b["seconds"], limit=round(lim, 1))
