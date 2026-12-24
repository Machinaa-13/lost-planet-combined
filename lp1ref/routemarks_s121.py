r"""Squad7 2026-12-23 (job "routemarks"): real LP1, s121 zone 17 (group 51): where its uHm43 stand 0 / 2 / 5 / 10 / 20 s
after the zone wakes them. Group 51's two start-0x30 pirates ((-21226 -11409 76390), (-21163 -11404 76522)) run
think script 0x00C83198 = a run to the route node marked 0x200000 (-21500 -11432 75643). Compare with
scenarios\suite\s121_routemarks_pirates.py (ours). LP1 rules: lp1safe only, one LP1 at a time, never while game\LP2 runs.

    python work\lp1ref\routemarks_s121.py [--instance LP1p] [--out work\scratch\squad7\lp1_s121_routes.json] [--keep]
"""
import argparse
import json
import math
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.environ.get("LP1REF_DIR", HERE))   # a worktree has no lp1safe build: LP1REF_DIR=work\lp1ref
import lp1door as L  # noqa: E402

NODE = (-21500.0, -11432.0, 75643.0)
START = ((-21226.0, -11409.0, 76390.0), (-21163.0, -11404.0, 76522.0))
ZONE17 = (-24700.5, -11395.1, 75235.6)


def near_pirates():
    r = L.call("units", "--kind", "H", "--limit", "0", "--raw")
    return [u for u in r.get("units", []) if u.get("class") == "uHm43" and math.dist(u["pos"], NODE) < 2500]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--instance", default="LP1p")
    ap.add_argument("--out", default=os.path.join(HERE, "..", "scratch", "squad7", "lp1_s121_routes.json"))
    ap.add_argument("--keep", action="store_true", help="leave LP1 running")
    a = ap.parse_args()
    L.set_instance(a.instance)
    started = False
    out = {"node": NODE, "start": START, "samples": []}
    try:
        if not L.door_open():
            L.start(900, agent="Squad7")
            started = True
            L.newgame(stage="s121")
        else:
            L.warp("s121")
        L.call("god", "on")
        L.call("notarget", "on")
        before = near_pirates()
        out["before"] = [(u["addr"], u["pos"]) for u in before]
        L.call("teleport", *ZONE17)
        t0 = time.time()
        for at in (0.5, 2.0, 5.0, 10.0, 20.0):
            time.sleep(max(0.0, at - (time.time() - t0)))
            us = near_pirates()
            row = []
            for u in us:
                p0 = min(START, key=lambda q: math.dist(q, u["pos"]))
                row.append({"addr": u["addr"], "pos": [round(x) for x in u["pos"]],
                            "node_cm": round(math.dist(u["pos"], NODE)), "from_start_cm": round(math.dist(u["pos"], p0))})
            out["samples"].append({"t": at, "units": row})
            print("%4.1f s: %s" % (at, [(r["node_cm"], r["pos"]) for r in row]))
    finally:
        os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
        json.dump(out, open(a.out, "w"), indent=1)
        print("wrote", os.path.abspath(a.out))
        if started and not a.keep:
            L.stop()


if __name__ == "__main__":
    main()
