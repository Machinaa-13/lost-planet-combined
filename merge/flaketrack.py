r"""Flake tracker: every scenario's pass / fail / retry history in one place (Turbo2, 2026-12-02).

    python work\merge\flaketrack.py update            rebuild the state from all sources (also done by every train)
    python work\merge\flaketrack.py report [--all]    flaky / quarantined scenarios, with their owners (for owners)
    python work\merge\flaketrack.py show <scenario>   one scenario's runs
    python work\merge\flaketrack.py quarantine <scenario> --why "..."   by hand (sticks until `release`)
    python work\merge\flaketrack.py release <scenario>                  back to blocking (also a hand override)
    python work\merge\flaketrack.py mainfail <scenario> --why "..."     known to fail on main (non-blocking in trains
                                                                       until a run on main passes)

Sources (all read only; nothing is ever deleted, no test is ever removed):
  1. work\scratch\flaketrack\history.jsonl: one line per scenario result of EVERY run.py run (trains, smokes,
     teammates, nightly), written by scenarios\run.py since 2026-12-02 (build = the copy's dinput8 / lpc_game stamp;
     ctx = 'train <id> <tree> first|retry' from the train, else 'agent <name>')
  2. the merge trains' shard and retry results (scratch\merge\train\<id>\smoke-*-<tree>-*.json / retry-*.json and
     the run.py JSON each one points at): older trains, grouped by tree
  3. scratch\merge\flakes.json (Pipeline's per-train retry record)
A FLAKE = a scenario that both failed and passed on the same code (same train tree, or same build stamp within 24 h).
  flake_rate = failures inside such mixed groups / runs (last --days, default 14)
  hard_fail  = a group of 2+ runs that only failed (a real failure; never quarantined for that)
QUARANTINED ("non-blocking") when runs >= 4, flaky failures >= 2 and flake_rate >= 10 % (or by hand). A train still
RUNS a quarantined scenario; when it fails, the failure is a WARN in the train result (no retry, no drop, no bisect),
listed for the owner here. It is released automatically after 8 runs in a row without a failure.
Files: scratch\flaketrack\state.json (per scenario), report.txt (the owners' list), overrides.json (hand calls).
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

DIR = os.path.join(ml.ROOT, "work", "scratch", "flaketrack")
HISTORY = os.path.join(DIR, "history.jsonl")
STATE = os.path.join(DIR, "state.json")
REPORT = os.path.join(DIR, "report.txt")
OVERRIDES = os.path.join(DIR, "overrides.json")
TRAIN_DIR = os.path.join(ml.SCRATCH, "train")
FLAKES = os.path.join(ml.SCRATCH, "flakes.json")
OK = ("PASS", "XPASS", "XFAIL")
BAD = ("FAIL", "ERROR")
MIN_RUNS, MIN_FLAKY, MIN_RATE, RELEASE_CLEAN = 4, 2, 0.10, 8
SUITES = [os.path.join(ml.WORK, "scenarios", "suite")]


def _j(p, d=None):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return d


def _w(p, obj):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1)
    os.replace(tmp, p)


def runs_from_trains(since):
    """[(at, scenario, verdict, group, ctx)] from the train folders (one group per train tree)"""
    out = []
    for d in sorted(glob.glob(os.path.join(TRAIN_DIR, "2*"))):
        tid = os.path.basename(d)
        try:
            if datetime.datetime.strptime(tid, "%Y%m%d-%H%M%S") < since:
                continue
        except ValueError:
            continue
        for p in glob.glob(os.path.join(d, "smoke-*.json")) + glob.glob(os.path.join(d, "retry-*.json")):
            m = re.match(r"(smoke|retry)-\w+-([0-9a-f]+)-", os.path.basename(p))
            if not m:
                continue
            sj = _j(p, {}) or {}
            for st in sj.get("stops", []):
                if st.get("stop") != "scenarios":
                    continue
                rj = _j(st.get("json") or "", {}) or {}
                for r in rj.get("results", []):
                    if (r.get("settle") or {}).get("ok") is False:
                        continue   # the copy was already stuck before it began (a wedged copy): not the scenario's
                    if r.get("verdict") in OK + BAD:
                        out.append((rj.get("started") or sj.get("started") or tid, r.get("scenario"), r["verdict"],
                                    "tree:" + m.group(2), "train %s %s %s" % (tid, m.group(2), "retry" if m.group(1) ==
                                                                              "retry" else "first"), r.get("seconds")))
    return out


def runs_from_history(since):
    out = []
    try:
        with open(HISTORY, encoding="utf-8") as f:
            for l in f:
                try:
                    h = json.loads(l)
                except ValueError:
                    continue
                if h.get("verdict") not in OK + BAD or (h.get("at") or "") < since.isoformat():
                    continue
                if (h.get("ctx") or "").startswith("bench "):
                    continue   # trainbench.py: made-up hangs
                if h.get("settle_ok") is False:
                    continue   # the copy was stuck before this scenario began
                ctx = h.get("ctx") or ""
                m = re.match(r"train (\S+) ([0-9a-f]+)", ctx)
                # same code = same train tree; else the same build stamp on the same day
                g = "tree:" + m.group(2) if m else "build:%s:%s" % (h.get("build"), (h.get("at") or "")[:10])
                out.append((h.get("at"), h.get("scenario"), h["verdict"], g, ctx, h.get("seconds")))
    except OSError:
        pass
    return out


def owner_of(scen):
    for s in SUITES:
        p = os.path.join(s, scen)
        try:
            with open(p, encoding="utf-8", errors="replace") as f:
                head = f.read(1500)
        except OSError:
            continue
        m = re.search(r"\b([A-Z][A-Za-z]+[0-9]*)\s*(?:\((?!20\d\d)[^)]*\))?,?\s*\(?20\d\d-\d\d-\d\d", head)
        if m:
            return m.group(1)
    return "?"


def update(days=14, quiet=True):
    since = datetime.datetime.now() - datetime.timedelta(days=days)
    rows = runs_from_trains(since)
    seen = {(r[1], r[3], r[4], r[2]) for r in rows}
    for r in runs_from_history(since):   # a train result is in both sources from 2026-12-02 on: count it once
        if (r[1], r[3], r[4], r[2]) in seen:
            continue
        rows.append(r)
    rows.sort(key=lambda r: r[0] or "")
    by = {}
    for at, scen, v, g, ctx, secs in rows:
        if not scen:
            continue
        by.setdefault(scen, []).append({"at": at, "v": v, "g": g, "ctx": ctx, "s": secs})
    pf = (_j(FLAKES, {}) or {}).get("scenarios", {})
    ov = _j(OVERRIDES, {}) or {}
    old = (_j(STATE, {}) or {}).get("scenarios", {})
    st = {}
    for scen, rs in by.items():
        groups = {}
        for r in rs:
            groups.setdefault(r["g"], []).append(r["v"])
        flaky_fail = sum(sum(1 for v in vs if v in BAD) for vs in groups.values()
                         if any(v in OK for v in vs) and any(v in BAD for v in vs))
        hard = sum(1 for vs in groups.values() if len(vs) >= 2 and all(v in BAD for v in vs))
        fails = sum(1 for r in rs if r["v"] in BAD)
        n = len(rs)
        rate = flaky_fail / float(n) if n else 0.0
        clean_tail = 0
        for r in reversed(rs):
            if r["v"] in BAD:
                break
            clean_tail += 1
        auto = n >= MIN_RUNS and flaky_fail >= MIN_FLAKY and rate >= MIN_RATE
        was = bool((old.get(scen) or {}).get("quarantined"))
        if was and not auto and clean_tail < RELEASE_CLEAN and flaky_fail >= 1:
            auto = True   # stays quarantined until RELEASE_CLEAN clean runs in a row
        q = auto
        why = "auto: %d flaky failure(s) in %d runs (%.0f %%)" % (flaky_fail, n, 100 * rate) if auto else ""
        o = ov.get(scen)
        if o and o.get("set") == "quarantine":
            q, why = True, "by hand: " + o.get("why", "")
        elif o and o.get("set") == "release":
            q, why = False, ""
        st[scen] = {"runs": n, "fails": fails, "flaky_fails": flaky_fail, "hard_fail_groups": hard,
                    "flake_rate": round(rate, 3), "clean_tail": clean_tail, "quarantined": q, "why": why,
                    "train_flakes": (pf.get(scen) or {}).get("count", 0), "last": rs[-1]["at"],
                    "median_s": sorted(r["s"] for r in rs if isinstance(r["s"], (int, float)))[
                        len([r for r in rs if isinstance(r["s"], (int, float))]) // 2] if any(
                        isinstance(r["s"], (int, float)) for r in rs) else None}
    for scen, o in ov.items():   # a hand quarantine of a scenario with no runs in the window
        if scen not in st and o.get("set") == "quarantine":
            st[scen] = {"runs": 0, "fails": 0, "flaky_fails": 0, "hard_fail_groups": 0, "flake_rate": 0.0,
                        "clean_tail": 0, "quarantined": True, "why": "by hand: " + o.get("why", "")}
    mf = main_failing(by, ov)
    res = {"updated": datetime.datetime.now().isoformat(timespec="seconds"), "days": days, "rows": len(rows),
           "rule": "quarantined when runs >= %d, flaky failures >= %d and rate >= %d %% (released after %d clean runs)" % (
               MIN_RUNS, MIN_FLAKY, int(MIN_RATE * 100), RELEASE_CLEAN), "scenarios": st, "main_failing": mf}
    _w(STATE, res)
    write_report(res)
    return res


def main_trees(n=80):
    """tree shas of main's last n first-parent commits (newest first): a result on one of them is a result ON MAIN
    (a train's 'main alone' check, the main pre-check before a bisect, or a train tip that became main)"""
    try:
        return [t for t in ml.git(ml.WORK, "log", "--first-parent", "-n", str(n), "--format=%T",
                                  "refs/heads/" + ml.MAIN_BRANCH).split() if t]
    except Exception:  # noqa: BLE001
        return []


def main_failing(by, ov=None):
    """Turbo2 2026-12-03 (lead: "known failing on main = non-blocking"): {scenario: {...}} for every scenario whose
    LATEST result on a main tree failed. A train treats its failure as main's (WARN: no retry, no bisect) until a
    result on a main tree passes again."""
    trees = main_trees()
    if not trees:
        return {}

    def on_main(g):
        if not g.startswith("tree:"):
            return None
        pre = g[5:]
        return next((t for t in trees if t.startswith(pre)), None)
    out = {}
    for scen, rs in by.items():
        mine = [(r, on_main(r["g"])) for r in rs]
        mine = [(r, t) for r, t in mine if t]
        if not mine:
            continue
        last, t = mine[-1]
        # Turbo3 2026-12-22: a train now runs a failure twice on main, at the same time: one pass there = not failing on
        # main, whichever of the two came last in the files (else a flake would excuse the scenario in later trains)
        tid = last["ctx"].split()[:2]
        if last["v"] in BAD and tid[:1] == ["train"] and any(
                r["v"] in OK and r["g"] == last["g"] and r["ctx"].split()[:2] == tid for r, _ in mine):
            continue
        if last["v"] in BAD:
            fails = [r for r, _ in mine if r["v"] in BAD]
            out[scen] = {"since": fails[0]["at"], "last": last["at"], "tree": t[:12], "ctx": last["ctx"],
                         "main_runs": len(mine), "main_fails": len(fails),
                         "behind": trees.index(t)}   # 0 = main's newest tree
    # by hand (`flaketrack.py mainfail <scenario> --why`): known to fail on main from elsewhere (a teammate's run on
    # main, a stale fit); ends at the first result on a main tree after it that passes (or `release`)
    for scen, o in (ov or {}).items():
        if o.get("set") != "mainfail" or scen in out:
            continue
        later = [r for r in by.get(scen, []) if (r.get("at") or "") > o.get("at", "") and on_main(r["g"])]
        if later and later[-1]["v"] in OK:
            continue
        out[scen] = {"since": o.get("at"), "last": later[-1]["at"] if later else o.get("at"), "tree": "(by hand)",
                     "ctx": "by hand: " + o.get("why", ""), "main_runs": len(later),
                     "main_fails": sum(1 for r in later if r["v"] in BAD), "behind": None}
    return out


def known_failing(state=None):
    """{scenario: info} failing on main now (see main_failing; state.json from the last update)"""
    st = state or _j(STATE, {}) or {}
    return dict(st.get("main_failing") or {})


def quarantined(state=None):
    st = state or _j(STATE, {}) or {}
    return {k for k, v in (st.get("scenarios") or {}).items() if v.get("quarantined")}


def write_report(res):
    sc = res["scenarios"]
    flaky = sorted(((k, v) for k, v in sc.items() if v.get("flaky_fails") or v.get("quarantined")),
                   key=lambda kv: (not kv[1].get("quarantined"), -kv[1].get("flake_rate", 0), kv[0]))
    lines = ["Flaky scenarios (merge\\flaketrack.py, %s; last %d days, %d results)" % (res["updated"], res["days"],
                                                                                    res["rows"]),
             "Rule: %s. Quarantined = still runs in every train; a failure there is a WARN, not a drop. Owners: make it "
             "deterministic, then `flaketrack.py release <scenario>` (or it releases itself after %d clean runs)." % (
                 res["rule"], RELEASE_CLEAN), ""]
    lines.append("%-38s %-10s %5s %5s %6s %6s %5s  %s" % ("scenario", "owner", "runs", "fails", "flaky", "rate",
                                                          "hard", "state"))
    for k, v in flaky:
        lines.append("%-38s %-10s %5d %5d %6d %5.0f%% %5d  %s" % (
            k, owner_of(k), v["runs"], v["fails"], v["flaky_fails"], 100 * v["flake_rate"], v["hard_fail_groups"],
            "QUARANTINED (%s)" % v["why"] if v.get("quarantined") else "watch"))
    mf = res.get("main_failing") or {}
    lines += ["", "Failing ON MAIN now (non-blocking in trains until a run on main passes; %d):" % len(mf)]
    for k, v in sorted(mf.items()):
        lines.append("  %-38s %-10s since %s, last %s (main tree %s, %d of %d main run(s) failed)" % (
            k, owner_of(k), v["since"], v["last"], v["tree"], v["main_fails"], v["main_runs"]))
    os.makedirs(DIR, exist_ok=True)
    with open(REPORT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("update", "report", "show", "quarantine", "release", "mainfail"))
    ap.add_argument("scenario", nargs="?")
    ap.add_argument("--why", default="")
    ap.add_argument("--days", type=int, default=14)
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    if a.cmd in ("quarantine", "release", "mainfail"):
        if not a.scenario:
            ap.error("which scenario?")
        sc = a.scenario if a.scenario.endswith(".py") else a.scenario + ".py"
        ov = _j(OVERRIDES, {}) or {}
        ov[sc] = {"set": a.cmd, "why": a.why, "at": datetime.datetime.now().isoformat(timespec="seconds")}
        _w(OVERRIDES, ov)
        update(a.days)
        print("%s: %s (overrides.json)" % (sc, a.cmd))
        return 0
    res = update(a.days)
    if a.cmd == "show":
        sc = a.scenario if a.scenario.endswith(".py") else a.scenario + ".py"
        print(json.dumps(res["scenarios"].get(sc), indent=1))
        since = datetime.datetime.now() - datetime.timedelta(days=a.days)
        for r in sorted(runs_from_trains(since) + runs_from_history(since), key=lambda r: r[0] or ""):
            if r[1] == sc:
                print("  %s %-6s %-22s %s" % (r[0], r[2], r[3], r[4]))
        return 0
    if a.cmd == "report":
        print(open(REPORT, encoding="utf-8").read())
        if a.all:
            for k, v in sorted(res["scenarios"].items()):
                print("  %-40s runs %3d fails %3d flaky %2d rate %.2f" % (k, v["runs"], v["fails"], v["flaky_fails"],
                                                                         v["flake_rate"]))
        return 0
    print("%d scenarios, %d results, %d quarantined: %s; %d failing on main: %s" % (
        len(res["scenarios"]), res["rows"], len(quarantined(res)), ", ".join(sorted(quarantined(res))),
        len(known_failing(res)), ", ".join(sorted(known_failing(res)))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
