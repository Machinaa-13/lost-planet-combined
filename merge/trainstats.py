r"""Where a merge train's wall time went (Turbo2, 2026-12-02).

    python work\merge\trainstats.py [TRAIN_ID ...] [--last N] [--json out.json] [--sim]

Per train (scratch\merge\train\<id>): wall time of each phase, rebuilt from its files (trains from 2026-12-02 on also
write exact phases into train.json "phases"):
  setup      train start -> first smoke shard start (members, merges, hooks, builds, --data / --manual steps)
  round N    a smoke of one tree on all its shards (round 1 = the tip; later rounds = re-checks after a drop / bisect
             prefixes): wall, the shards' busy time, the IDLE TAIL (copies that finished early and waited for the
             slowest shard), the slowest shard, scenario time spent on a WEDGED copy (settle timeouts + warp timeouts
             after the game hung)
  retries    the fresh-copy retries of failed scenarios: wall, how many, in how many batches (a batch waits for its
             slowest retry before the next one starts)
  tail       the rest (bisect bookkeeping, finish)
--sim: what the same scenario times would have cost with Turbo2's scheduler (one shared queue that every copy pulls
from, a wedged copy handing its rest back at once, retries pulled by every copy without batches): a lower bound from
the measured durations, printed next to the real numbers.
"""
import argparse
import datetime
import glob
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

TRAIN_DIR = os.path.join(ml.SCRATCH, "train")
BOOT_S = 25.0          # fresh copy start until gameplay, incl. install + quit (measured 19-21 s + ~4 s)


def _j(p, d=None):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return d


def _t(s):
    return datetime.datetime.fromisoformat(s).timestamp() if s else None


def _scen_json(st):
    """the run.py result JSON a smoke's 'scenarios' stop points at (may live in another work tree's scratch)"""
    p = st.get("json")
    return _j(p, {}) if p else {}


def wedged_seconds(results):
    """scenario seconds lost on a hung copy: from the first 'warp ... timeout' / failed settle on, every scenario
    that died the same way (its settle wait + its own seconds)"""
    lost, n, on = 0.0, 0, False
    for r in results:
        st = r.get("settle") or {}
        err = r.get("error") or ""
        bad_settle = st.get("ok") is False
        hung = ("timeout" in err and "warp" in err) or bad_settle or r.get("verdict") == "NOTRUN"
        if hung and (on or "timeout" in err):
            on = True
            lost += float(st.get("waited_s") or 0) + float(r.get("seconds") or 0)
            n += 1
    return lost, n


def train_phases(tid):
    d = os.path.join(TRAIN_DIR, tid)
    tj = _j(os.path.join(d, "train.json"), {}) or {}
    t0 = datetime.datetime.strptime(tid, "%Y%m%d-%H%M%S").timestamp()
    total = float(tj.get("seconds") or 0)
    rounds = {}
    for p in glob.glob(os.path.join(d, "smoke-*.json")):
        m = re.match(r"smoke-(\w+)-([0-9a-f]+)-(\w+?)(?:-.+)?\.json$", os.path.basename(p))
        if not m:
            continue
        sj = _j(p, {}) or {}
        s0 = _t(sj.get("started"))
        if s0 is None:
            continue
        res = []
        for st in sj.get("stops", []):
            if st.get("stop") == "scenarios":
                res = _scen_json(st).get("results", []) or []
        rounds.setdefault(m.group(2), []).append({
            "copy": m.group(3), "start": s0, "end": s0 + float(sj.get("seconds") or 0), "boot": sj.get("boot_s"),
            "stops": [s for s in sj.get("stops", []) if s.get("stop") != "scenarios"],
            "results": res})
    retries = {}
    for p in glob.glob(os.path.join(d, "retry-*.json")):
        m = re.match(r"retry-(\w+)-([0-9a-f]+)-(.+)\.json$", os.path.basename(p))
        sj = _j(p, {}) or {}
        s0 = _t(sj.get("started"))
        if not m or s0 is None:
            continue
        res = []
        for st in sj.get("stops", []):
            if st.get("stop") == "scenarios":
                res = _scen_json(st).get("results", []) or []
        retries.setdefault(m.group(2), []).append({"scen": m.group(3), "copy": sj.get("copy"), "start": s0,
                                                   "end": s0 + float(sj.get("seconds") or 0),
                                                   "verdict": res[0].get("verdict") if res else None,
                                                   "scen_s": float(res[0].get("seconds") or 0) if res else 0.0})
    out = {"id": tid, "verdict": tj.get("verdict"), "members": [m.get("name") for m in tj.get("members", [])],
           "dropped": [m.get("name") for m in tj.get("members", []) if m.get("status") == "dropped"],
           "copies": tj.get("copies"), "total_s": total, "stats": tj.get("stats"), "rounds": [], "retries": []}
    if tj.get("phases"):
        out["phases_exact"] = tj["phases"]
    order = sorted(rounds.items(), key=lambda kv: min(x["start"] for x in kv[1]))
    first = min([x["start"] for _, v in order for x in v] or [t0 + total])
    out["setup_s"] = round(first - t0, 1)
    for tree, sh in order:
        s, e = min(x["start"] for x in sh), max(x["end"] for x in sh)
        busy = sum(x["end"] - x["start"] for x in sh)
        idle = sum(e - x["end"] for x in sh)
        nscen = sum(len(x["results"]) for x in sh)
        scen_s = sum(float(r.get("seconds") or 0) for x in sh for r in x["results"])
        settle_s = sum(float((r.get("settle") or {}).get("waited_s") or 0) for x in sh for r in x["results"])
        wl, wn = 0.0, 0
        for x in sh:
            a, b = wedged_seconds(x["results"])
            wl += a
            wn += b
        slow = max(sh, key=lambda x: x["end"] - x["start"])
        longest = max((r for x in sh for r in x["results"]), key=lambda r: float(r.get("seconds") or 0), default=None)
        out["rounds"].append({
            "tree": tree, "shards": len(sh), "start_off_s": round(s - t0), "wall_s": round(e - s, 1),
            "busy_s": round(busy, 1), "idle_tail_s": round(idle, 1), "scenarios": nscen, "scenario_s": round(scen_s, 1),
            "settle_s": round(settle_s, 1), "wedged_s": round(wl, 1), "wedged_n": wn,
            "slowest": "%s %.0f s" % (slow["copy"], slow["end"] - slow["start"]),
            "longest_scenario": "%s %.0f s" % (longest.get("scenario"), float(longest.get("seconds") or 0)) if longest else None,
            "per_shard": [{"copy": x["copy"], "s": round(x["end"] - x["start"]), "n": len(x["results"]),
                           "boot": x["boot"]} for x in sh],
            "durations": {r.get("scenario"): float(r.get("seconds") or 0) + float((r.get("settle") or {}).get(
                "waited_s") or 0) for x in sh for r in x["results"]},
            "wedged_list": [r.get("scenario") for x in sh for r in x["results"]
                            if (r.get("settle") or {}).get("ok") is False or ("timeout" in (r.get("error") or ""))]})
    for tree, rs in sorted(retries.items(), key=lambda kv: min(x["start"] for x in kv[1])):
        s, e = min(x["start"] for x in rs), max(x["end"] for x in rs)
        batches = []
        for x in sorted(rs, key=lambda x: x["start"]):
            if batches and x["start"] - batches[-1][0] < 30:
                batches[-1][1].append(x)
            else:
                batches.append([x["start"], [x]])
        out["retries"].append({"tree": tree, "n": len(rs), "batches": len(batches), "start_off_s": round(s - t0),
                               "wall_s": round(e - s, 1), "busy_s": round(sum(x["end"] - x["start"] for x in rs), 1),
                               "items": [(x["scen"], x["verdict"], round(x["end"] - x["start"]), x["scen_s"]) for x in rs]})
    accounted = out["setup_s"] + sum(r["wall_s"] for r in out["rounds"]) + sum(r["wall_s"] for r in out["retries"])
    out["tail_s"] = round(max(0.0, total - accounted), 1) if total else None
    return out


def simulate(round_, copies, boot=BOOT_S):
    """The same scenarios through one shared queue (longest first, every copy pulls), a wedged copy's rest handed
    back at once (its settle + timeout seconds dropped, the scenarios re-run elsewhere at their median), stops on
    one copy. Returns the round's wall time (a lower bound: no CPU contention change modelled)."""
    durs = dict(round_["durations"])
    for s in round_.get("wedged_list", []):
        durs[s] = 60.0          # re-run elsewhere at a typical scenario time instead of 150 s of timeouts
    loads = [boot + 70.0] + [boot] * (copies - 1)       # shard 0 also does the 5 level stops (~70 s)
    for f, t in sorted(durs.items(), key=lambda kv: -kv[1]):
        i = min(range(copies), key=lambda k: loads[k])
        loads[i] += t + 1.0
    return max(loads)


def sim_retries(items, copies, boot=BOOT_S):
    loads = [0.0] * copies
    for _, _, wall, s in sorted(items, key=lambda x: -x[2]):
        i = min(range(copies), key=lambda k: loads[k])
        loads[i] += wall
    return max(loads) if items else 0.0


def show(o, sim=False):
    print("train %s: %s  (%.0f s = %.1f min; members %s%s; copies %s)" % (
        o["id"], o["verdict"], o["total_s"], o["total_s"] / 60.0, ", ".join(o["members"]),
        "; dropped " + ", ".join(o["dropped"]) if o["dropped"] else "", ", ".join(o["copies"] or [])))
    print("  setup (merge, hooks, builds, data steps)   %6.0f s" % o["setup_s"])
    ncop = len(o["copies"] or []) or 3
    for i, r in enumerate(o["rounds"]):
        print("  round %d tree %s: %d shard(s) %6.0f s wall  busy %5.0f  IDLE TAIL %5.0f  wedged %4.0f s (%d scen)  "
              "%d scenarios (%5.0f s + settle %4.0f)  slowest %s; longest %s" % (
                  i + 1, r["tree"], r["shards"], r["wall_s"], r["busy_s"], r["idle_tail_s"], r["wedged_s"],
                  r["wedged_n"], r["scenarios"], r["scenario_s"], r["settle_s"], r["slowest"], r["longest_scenario"]))
        if sim:
            r["sim_wall_s"] = round(simulate(r, ncop))
            print("      sim (shared queue on %d copies, wedge hand-back): %6.0f s" % (ncop, r["sim_wall_s"]))
    for r in o["retries"]:
        print("  retries tree %s: %d in %d batch(es) %6.0f s wall (busy %4.0f)  %s" % (
            r["tree"], r["n"], r["batches"], r["wall_s"], r["busy_s"],
            ", ".join("%s %s %ds" % (a, b, c) for a, b, c, _ in r["items"])[:300]))
        if sim:
            r["sim_wall_s"] = round(sim_retries(r["items"], ncop))
            print("      sim (pulled by %d copies, no batches): %6.0f s" % (ncop, r["sim_wall_s"]))
    if o.get("tail_s") is not None:
        print("  rest (bisect bookkeeping, finish, gaps)    %6.0f s" % o["tail_s"])
    if sim:
        o["sim_total_s"] = round(o["setup_s"] + sum(r.get("sim_wall_s", r["wall_s"]) for r in o["rounds"]) +
                                 sum(r.get("sim_wall_s", r["wall_s"]) for r in o["retries"]) + (o.get("tail_s") or 0))
        print("  => sim total %.0f s (%.1f min) vs real %.0f s (%.1f min)" % (
            o["sim_total_s"], o["sim_total_s"] / 60, o["total_s"], o["total_s"] / 60))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ids", nargs="*")
    ap.add_argument("--last", type=int, default=0, help="the last N trains that ran a smoke")
    ap.add_argument("--json")
    ap.add_argument("--sim", action="store_true")
    a = ap.parse_args()
    ids = a.ids
    if not ids:
        ids = sorted((x for x in os.listdir(TRAIN_DIR) if re.match(r"\d{8}-\d{6}$", x)), reverse=True)
        ids = [x for x in ids if glob.glob(os.path.join(TRAIN_DIR, x, "smoke-*.json"))][:a.last or 5]
    out = []
    for tid in ids:
        o = train_phases(tid)
        show(o, a.sim)
        print()
        for r in o["rounds"]:
            r.pop("durations", None)
        out.append(o)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
