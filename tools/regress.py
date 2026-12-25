#!/usr/bin/env python3
r"""Post-merge regression check (Nightly, 2026-11-29): ~10 min on one test copy, against the last accepted baseline.

    python work\tools\regress.py check [--commit SHA] [--copy LP2x] [--label train-...] [--wait] [--stages ...]
    python work\tools\regress.py baseline [--commit SHA]     a check with 2 passes (measures its own noise), stored
                                                             as a candidate; nothing is compared
    python work\tools\regress.py accept <run id | run folder> [--by lead]   (the lead) that run becomes the baseline
    python work\tools\regress.py status                     current baseline, the last runs

A run (default: main's tip), all on one copy claimed through Pipeline's pool.py (LPC.ini backed up and put back):
  1. a clean tree of the commit (worktree D:\Lost Planet Combined\work-regressrun) + its default build (the merge
     train's build of that tree when it exists, else cl /MP ~15 s), installed with -Claimant Nightly
  2. the copy windowed at 2560x720 (review.py's 32:9 framing), off-screen, [LP1Test] Demos=0, full look (1 / 1), started
     through start_copy.ps1 -Guard (focus checks after the start)
  3. per stage (s223, s104, s111): load like compare.py (god + notarget, party parked, HUD hidden), the KEY VIEWS of
     lp1ref\views\<stage>.txt shot with the simulation paused, then the first steps of that views file as a short cue
     tour (door events drained after every step) -> cue counts per category (lp1ref\cues.py's reduction), plus new
     ERROR / MISMATCH lines in LPC.log
  4. scenarios on the same running game: crash_warploop_lite (8 stage loads in and out of VSs, quarantine: stale
     writes) + every scenario tagged quick (door_probe, move_run, post_tap, s111_chain)
  5. compare with the baseline (work\scratch\baselines\regress\current.json; gitignored, game pictures):
       views     FLIP mean vs the baseline shot above max(0.05, the baseline's own pass-to-pass FLIP + 0.04), or the
                 near-black / white share of the frame up > 10 points, or an exposure move > 12 luma -> WORSE
       cues      a category count outside the baseline passes' range by more than max(2, 25 %), or a cue the baseline
                 had in every pass missing now -> WORSE (a stage that lost one runs once more first and it counts
                 only when both passes show it; new cue keys: listed, not counted)
       log       more new ERROR lines in a stage than the baseline + 3 -> WORSE
       scenarios PASS (or XFAIL) in the baseline, FAIL / ERROR now -> WORSE; any new crash / hang report -> WORSE
Output: work\scratch\regress\<id>\report.md + result.json (+ shots), work\scratch\regress\latest.md. Exit 0 OK (or
no baseline yet), 1 WORSE, 2 couldn't run, 3 work\STOP, 4 Chris's game\LP2 runs (--wait: waits for it, up to 2 h).
Baselines change only through `accept` (the lead). gate.py --train --regress puts the check into merge.ps1 right after
the fast-forward.
"""
import argparse
import collections
import datetime
import json
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nightlib as N  # noqa: E402

REG_TREE = os.path.join(N.ROOT, "work-regressrun")
RUNS = os.path.join(N.SCRATCH, "regress")
BASE_ROOT = os.path.join(N.SCRATCH, "baselines", "regress")
CURRENT = os.path.join(BASE_ROOT, "current.json")
STAGES = ("s223", "s104", "s111")
RES = "2560x720"
KEY_VIEWS = {   # names in lp1ref\views\<stage>.txt: wide views of what merges keep touching (look, scenery, effects)
    "s223": ("start", "cp3", "s3", "s1", "s7"),
    "s104": ("start", "a_mound", "a_warehouse_in", "s4", "s12"),
    "s111": ("start", "a_entry", "a_nests", "a_hall"),
}
TOUR_STEPS = {"s223": 12, "s104": 8, "s111": 6}   # first N steps of the views file (gotos / waits) for the cue tour
SETTLE = 3.0
SCEN_EXTRA = ("crash_warploop_lite",)
ERR_RX = re.compile(r"\b(ERROR|MISMATCH|crash report)\b")
FLIP_MIN, FLIP_MARGIN, EXPO_MAX, FLAT_GROW = 0.05, 0.04, 12, 0.10


def run_id(sha):
    return "%s-%s" % (datetime.datetime.now().strftime("%Y%m%d-%H%M%S"), sha[:7])


def tree_imports(tree):
    for d in ("lp1ref", "merge", "door"):
        p = os.path.join(tree, d)
        if p not in sys.path:
            sys.path.insert(0, p)
    os.environ["LPC_AGENT"] = N.AGENT
    import compare as C
    import cues
    import review as R
    C.AGENT = N.AGENT
    C.NO_NOTARGET = False
    R.AGENT = N.AGENT
    return C, cues, R


def views_of(stage, tree):
    """(key views {name: (pose, fov)}, tour steps) from the stage's views file."""
    import compare as C
    steps = C.parse_views(os.path.join(tree, "lp1ref", "views", stage + ".txt"), stage)
    v = {s[1]: (s[2], s[3]) for s in steps if s[0] == "view"}
    keys = {k: v[k] for k in KEY_VIEWS.get(stage, ()) if k in v}
    tour = [s for s in steps if s[0] in ("goto", "wait")][:TOUR_STEPS.get(stage, 6)]
    return keys, tour


# ================================================================ one run
class Run:
    def __init__(self, a, passes):
        self.a, self.passes = a, passes
        sha = N.ml.rev(N.WORK, a.commit) if a.commit else N.main_tip()
        if not sha:
            raise SystemExit("no commit %s" % (a.commit or "main"))
        self.sha = sha
        self.id = run_id(sha) + ("-" + re.sub(r"[^\w.-]", "_", a.label) if a.label else "")
        self.dir = os.path.join(RUNS, self.id)
        os.makedirs(self.dir, exist_ok=True)
        self.log = N.Log(os.path.join(self.dir, "regress.log"))
        self.res = {"id": self.id, "sha": sha, "subject": N.ml.git(N.WORK, "log", "-1", "--format=%s", sha).strip()[:200],
                    "label": a.label, "started": N.now(), "passes": passes, "stages": {}, "scenarios": {},
                    "crashes": [], "focus": [], "kind": "baseline" if passes > 1 else "check"}
        self.copy = None
        self.watch = None

    def save(self):
        N.write_json(os.path.join(self.dir, "result.json"), self.res)

    def check(self, where):
        if self.watch and self.watch.hit.is_set():
            raise N.Interrupted("Chris's game started (%s)" % where)
        if N.stop_requested():
            raise N.Interrupted("work\\STOP")

    def go(self):
        a = self.a
        t0 = time.time()
        N.prepare_tree(REG_TREE, self.sha, self.log)
        build = N.build_for(REG_TREE, self.sha, self.log, out_root=os.path.join(RUNS, "builds"))
        self.res["build"] = build
        self.check("build")
        C, cues, R = tree_imports(REG_TREE)
        got = N.claim_copies(1, self.log, "regress %s" % self.sha[:7], prefer=(a.copy,) if a.copy else ())
        if not got:
            raise RuntimeError("no free LP2 test copy")
        c = self.copy = got[0]
        self.res["copy"] = c.name
        self.watch.on_hit.append(c.stop)
        if not c.install(build):
            raise RuntimeError("install into game\\%s failed" % c.name)
        c.set_ini([("Display", "Mode", "Windowed"), ("Display", "Resolution", RES), ("LP1Test", "Demos", "0"),
                   ("LP1Look", "FilterGamma", "1"), ("LP1Look", "FilterSaturation", "1")])
        c.start(offscreen=True, watch=self.watch)
        self.res["focus"] = list(c.focus)
        if c.focus:
            raise N.Interrupted("focus problem on %s: %s" % (c.name, c.focus))
        time.sleep(8)   # review.py: a warp right after the 1-8 boot raced its area load once
        self.res["boot_s"] = round(time.time() - t0)
        stages = [s for s in a.stages.split(",") if s]
        for p in range(1, self.passes + 1):
            for st in stages:
                self.check(st)
                self.stage(C, cues, R, c, st, p)
                self.save()
        if self.passes == 1:   # a stage whose short cue tour lost a cue the baseline always had: once more (the
            # 11-30 test: s104 radio 58 missing in 1 of 3 runs, a tour-timing miss); only a cue lost in both counts
            for st in self.recheck_stages(stages):
                self.check(st)
                self.log("%s: a baseline cue is missing: the stage once more" % st)
                self.stage(C, cues, R, c, st, 2)
                self.save()
        self.check("scenarios")
        if not a.no_scenarios:
            self.scenarios(c)
        self.res["crashes"] = [{"file": f, "head": h} for f, h in c.new_crashes()]
        self.res["seconds"] = round(time.time() - t0)
        self.save()

    def recheck_stages(self, stages):
        bdir = baseline_dir(self.a.baseline)
        base = N.read_json(os.path.join(bdir, "result.json")) if bdir else None
        out = []
        for st in stages:
            b = (base or {}).get("stages", {}).get(st)
            d = self.res["stages"].get(st)
            if not b or not d or not b["passes"]:
                continue
            always = set.intersection(*[set(x.get("cue_keys", [])) for x in b["passes"]])
            if always - set(d["passes"][0].get("cue_keys", [])):
                out.append(st)
        return out

    def stage(self, C, cues, R, c, st, p):
        t0 = time.time()
        keys, tour = views_of(st, REG_TREE)
        out = os.path.join(self.dir, st)
        os.makedirs(out, exist_ok=True)
        logp = os.path.join(c.gdir, "LPC.log")
        log0 = os.path.getsize(logp) if os.path.exists(logp) else 0
        ours = C.Ours(c.name)
        for attempt in (1, 2):
            try:
                if not c.up():
                    self.log("%s: the game is down: starting it again" % c.name)
                    c.start(offscreen=True, watch=self.watch)
                    time.sleep(8)
                ours.load(st)
                break
            except N.Interrupted:
                raise
            except Exception as e:  # noqa: BLE001
                self.log("%s: %s load failed (%s)%s" % (c.name, st, e, " - once more" if attempt == 1 else ""))
                if attempt == 2:
                    raise
                c.stop()
        ours.c("write", "shot.hideHud", "1")
        shots = {}
        for v, (pose, fov) in keys.items():
            self.check(st)
            dst = os.path.join(out, "%s_p%d.jpg" % (v, p))
            try:
                ours.c("freecam", "on")
                ours.c("freecam", "pose", *pose, fov)
                time.sleep(1.5)
                ours.c("time", "pause")
                time.sleep(0.3)
                r = ours.c("shot")
            finally:
                ours.c("time", "resume")
                ours.c("freecam", "off")
            if r.get("ok"):
                R.save_jpg(r["file"], dst)
                try:
                    os.remove(r["file"])
                except OSError:
                    pass
                shots[v] = dst
            else:
                self.log("%s %s: no shot (%s)" % (st, v, r.get("error")))
        ours.c("write", "shot.hideHud", "0")
        for s in tour:
            self.check(st)
            if s[0] == "goto":
                ours.goto(s[1])
                time.sleep(SETTLE)
                ours.recover(st)
            else:
                time.sleep(s[1])
            ours.drain()
        ev = ours.events()
        with open(os.path.join(out, "events_p%d.json" % p), "w", encoding="utf-8") as f:
            json.dump(ev, f)
        norm = cues.collapse(cues.stage_filter(cues.norm_ours(ev, st), st))
        norm = [x for x in norm if x[1] not in ("tp", "load")]
        cats = collections.Counter(x[1] for x in norm)
        keys_seen = sorted(set("%s %s" % (x[1], x[2]) for x in norm))
        try:
            with open(logp, "rb") as f:
                f.seek(log0)
                lines = f.read().decode("utf-8", "replace").splitlines()
        except OSError:
            lines = []
        errs = [l.strip()[:200] for l in lines if ERR_RX.search(l)]
        d = self.res["stages"].setdefault(st, {"passes": []})
        d["passes"].append({"pass": p, "shots": shots, "cues": dict(cats), "cue_keys": keys_seen, "events": len(ev),
                            "lost": getattr(ours, "lost", None), "log_errors": len(errs), "log_error_lines": errs[:8],
                            "seconds": round(time.time() - t0, 1)})
        self.log("%s pass %d: %d shots, cues %s, %d events, %d log errors (%.0f s)" % (
            st, p, len(shots), dict(cats), len(ev), len(errs), time.time() - t0))

    def scenarios(self, c):
        t0 = time.time()
        files = N.scenario_files(REG_TREE)
        names = [n for n in SCEN_EXTRA if n in files] + sorted(n for n, x in files.items() if "quick" in x["tags"])
        if not c.up():
            c.start(offscreen=True, watch=self.watch)
        jp = os.path.join(self.dir, "scenarios.json")
        cmd = [sys.executable, os.path.join(REG_TREE, "scenarios", "run.py"), os.path.join(REG_TREE, "scenarios", "suite"),
               "--copy", c.name, "--agent", N.AGENT, "--only", ",".join(names), "--keep", "--json", jp]
        self.log("scenarios: %s" % ", ".join(names))
        rc, dt = N.CHILDREN.run(cmd, os.path.join(self.dir, "scenarios.log"), timeout=1200, cwd=REG_TREE,
                                env=dict(os.environ, LPC_AGENT=N.AGENT))
        self.check("scenarios")
        if rc == 3:      # run.py: work\STOP with scenarios left (the file may be gone again)
            raise N.Interrupted("work\\STOP")
        for r in (N.read_json(jp) or {}).get("results", []):
            self.res["scenarios"][r["scenario"].replace(".py", "")] = {
                "verdict": r["verdict"], "seconds": r.get("seconds"), "numbers": r.get("numbers", {}),
                "why": r.get("error") or next((ch.get("name") for ch in r.get("checks", []) if not ch.get("ok")), None)}
        for n in names:
            self.res["scenarios"].setdefault(n, {"verdict": "ERROR", "why": "no result (run.py exit %s)" % rc})
        self.log("scenarios: %s (%.0f s)" % (", ".join("%s %s" % (n, x["verdict"]) for n, x in self.res["scenarios"].items()), dt))

    def close(self):
        if self.copy:
            try:
                self.res["crashes"] = self.res.get("crashes") or [{"file": f, "head": h} for f, h in self.copy.new_crashes()]
                N.release_copy(self.copy, self.log)
            except Exception as e:  # noqa: BLE001
                self.log("release: %s" % e)
            self.copy = None


# ================================================================ against the baseline
def baseline_dir(which=None):
    if which and os.path.isdir(which):
        return which
    if which:
        p = os.path.join(BASE_ROOT, which)
        return p if os.path.isdir(p) else None
    cur = N.read_json(CURRENT)
    return os.path.join(BASE_ROOT, cur["id"]) if cur and os.path.isdir(os.path.join(BASE_ROOT, cur["id"])) else None


def flip_pairs(R, jobs):
    """[(ref, test)] -> {test: mean FLIP} (review.flip_batch: flipdiff.py in tools\\venv-compare)."""
    if not jobs:
        return {}
    r = R.flip_batch([(a, b, None) for a, b in jobs])
    return {k: v.get("mean") for k, v in r.items()}


def compare(res, bdir, R):
    """Flags (list of strings) + per-item details of res against the baseline run in bdir."""
    base = N.read_json(os.path.join(bdir, "result.json")) or {}
    flags, notes, det = [], [], {"views": {}, "cues": {}, "scenarios": {}}
    # views
    jobs, noise_jobs = [], []
    for st, d in res.get("stages", {}).items():
        b = base.get("stages", {}).get(st)
        if not b:
            notes.append("%s: not in the baseline" % st)
            continue
        bp = b["passes"]
        for v, shot in d["passes"][0]["shots"].items():
            ref = rebase(bp[0]["shots"].get(v), base, bdir)
            if not ref or not os.path.exists(ref):
                notes.append("%s %s: no baseline shot" % (st, v))
                continue
            jobs.append((ref, shot))
            if len(bp) > 1 and bp[1]["shots"].get(v):
                other = rebase(bp[1]["shots"][v], base, bdir)
                if other and os.path.exists(other):
                    noise_jobs.append((ref, other))
    flips = flip_pairs(R, jobs + noise_jobs)
    noise = {ref: flips.get(other) for ref, other in noise_jobs}
    zeros = None
    for ref, shot in jobs:
        st = os.path.basename(os.path.dirname(shot))
        v = os.path.basename(shot).rsplit("_p", 1)[0]
        f = flips.get(shot)
        nz = noise.get(ref) or base.get("noise", {}).get("%s %s" % (st, v))
        thr = max(FLIP_MIN, (nz or 0) + FLIP_MARGIN)
        x = {"flip": f, "noise": nz, "thr": round(thr, 3), "ref": ref, "now": shot}
        try:
            if zeros is None:
                import numpy
                zeros = numpy.zeros((R.AH, R.AW), bool)   # ours vs ours: no LP1 HUD to mask
            m, _, _, _ = R.analyze_pair(ref, shot, zeros)
            x.update(score=m.get("score"), flags=[fl for fl in m.get("flags", []) if fl.startswith(("FLAT", "EXPOSURE", "LARGE"))],
                     luma_base=m.get("luma_lp1"), luma_now=m.get("luma_ours"))
        except Exception as e:  # noqa: BLE001
            x["analyze_error"] = str(e)[:120]
        bad = []
        if f is not None and f > thr:
            bad.append("FLIP %.3f > %.3f" % (f, thr))
        # flat black / white area (Retour2's black slab class): review's FLAT flags are made for LP1 vs ours and fire
        # on a slightly moved shadow edge between two of our own shots; here the near-black / near-white share of the
        # frame must grow by FLAT_GROW (the s111 start view, 33.6 % -> 35.6 %, was flagged by review's rule)
        fb, fn = flat_frac(ref), flat_frac(shot)
        x["flat_base"], x["flat_now"] = fb, fn
        if fb is not None and fn is not None and fn - fb > FLAT_GROW:
            bad.append("flat black / white area %.0f %% -> %.0f %% of the frame" % (100 * fb, 100 * fn))
        if x.get("luma_base") is not None and x.get("luma_now") is not None and abs(x["luma_now"] - x["luma_base"]) > EXPO_MAX:
            bad.append("exposure %+d luma" % (x["luma_now"] - x["luma_base"]))
        x["worse"] = bad
        det["views"]["%s %s" % (st, v)] = x
        if bad:
            flags.append("view %s %s: %s (baseline vs now: %s)" % (st, v, ", ".join(bad), shot))
    # cues + log errors
    for st, d in res.get("stages", {}).items():
        b = base.get("stages", {}).get(st)
        if not b:
            continue
        now = d["passes"][0]
        nows = d["passes"]   # pass 2 = the recheck of a stage that lost a cue: something counts only in every pass
        cats = set().union(*[set(x["cues"]) for x in nows]) | set().union(*[set(x["cues"]) for x in b["passes"]])
        for k in sorted(cats):
            vals = [x["cues"].get(k, 0) for x in b["passes"]]
            lo, hi = min(vals), max(vals)
            vs = [x["cues"].get(k, 0) for x in nows]
            tol = max(2, 0.25 * max([hi] + vs))
            det["cues"]["%s %s" % (st, k)] = {"now": vs, "base": vals}
            if all(v < lo - tol or v > hi + tol for v in vs):
                flags.append("cues %s %s: %s now, baseline %s" % (st, k, "/".join(map(str, vs)), "/".join(map(str, vals))))
        always = set.intersection(*[set(x.get("cue_keys", [])) for x in b["passes"]]) if b["passes"] else set()
        seen_now = set().union(*[set(x.get("cue_keys", [])) for x in nows])
        lost = sorted(always - seen_now)
        new = sorted(set(now.get("cue_keys", [])) - set().union(*[set(x.get("cue_keys", [])) for x in b["passes"]]))
        if lost:
            flags.append("cues %s: missing now (in every baseline pass and in %d check pass(es)): %s" % (
                st, len(nows), ", ".join(lost[:10])))
        elif always - set(now.get("cue_keys", [])):
            notes.append("cues %s: %s missing in the first pass, there in the recheck (tour timing)" % (
                st, ", ".join(sorted(always - set(now.get("cue_keys", []))))))
        if new:
            notes.append("cues %s: new cue keys (not in the baseline): %s" % (st, ", ".join(new[:10])))
        bmax = max(x.get("log_errors", 0) for x in b["passes"])
        if now.get("log_errors", 0) > bmax + 3:
            flags.append("LPC.log %s: %d new ERROR lines (baseline %d), first: %s" % (
                st, now["log_errors"], bmax, (now.get("log_error_lines") or ["?"])[0][:140]))
    # scenarios
    for n, x in res.get("scenarios", {}).items():
        y = base.get("scenarios", {}).get(n)
        det["scenarios"][n] = {"now": x["verdict"], "base": y and y["verdict"]}
        if x["verdict"] in ("FAIL", "ERROR") and (y is None or y["verdict"] not in ("FAIL", "ERROR")):
            flags.append("scenario %s: %s (baseline %s): %s" % (n, x["verdict"], y and y["verdict"] or "-", x.get("why")))
    return flags, notes, det


def flat_frac(path):
    """Share of the frame (at 640x180) that is near-black (luma < 10) or near-white (> 245)."""
    try:
        import numpy as np
        from PIL import Image
        a = np.asarray(Image.open(path).convert("L").resize((640, 180)), dtype=np.float32)
        return round(float(((a < 10) | (a > 245)).mean()), 4)
    except Exception:  # noqa: BLE001
        return None


def rebase(path, base, bdir):
    """A shot path recorded in a run folder -> the same file inside the baseline copy of it."""
    if not path:
        return None
    if os.path.exists(path) and os.path.normcase(path).startswith(os.path.normcase(bdir)):
        return path
    st = os.path.basename(os.path.dirname(path))
    return os.path.join(bdir, st, os.path.basename(path))


def write_report(res, flags, notes, det, bdir, path):
    L = ["# Regression check %s: %s" % (res["id"], res.get("verdict"))]
    L.append("")
    L.append("Commit %s (%s)%s, copy %s, %s s. Baseline: %s." % (
        res["sha"][:7], res.get("subject", ""), " [%s]" % res["label"] if res.get("label") else "", res.get("copy"),
        res.get("seconds"), ("%s (main %s)" % (os.path.basename(bdir), (N.read_json(os.path.join(bdir, "result.json"))
                                                                       or {}).get("sha", "?")[:7])) if bdir else
        "none yet (`regress.py accept %s` makes this run the baseline)" % res["id"]))
    if res.get("error"):
        L += ["", "**Could not finish:** %s" % res["error"]]
    L.append("")
    L.append("## Worse than the baseline (%d)" % len(flags))
    L.append("")
    L += ["- " + f for f in flags] or ["- nothing"]
    if res.get("crashes"):
        L.append("")
        L.append("## Crash / hang reports during the run")
        L += ["- `%s`: %s" % (x["file"], x["head"][:220]) for x in res["crashes"]]
    if notes:
        L.append("")
        L.append("## Notes")
        L += ["- " + n for n in notes]
    if det.get("views"):
        L.append("")
        L.append("## Key views (FLIP vs baseline / threshold)")
        L.append("")
        L.append("| view | FLIP | threshold | baseline noise | score | flags |")
        L.append("|---|---|---|---|---|---|")
        for k, x in det["views"].items():
            L.append("| %s | %s | %s | %s | %s | %s |" % (k, fmtn(x.get("flip")), x.get("thr"), fmtn(x.get("noise")),
                                                      fmtn(x.get("score")), ", ".join(x.get("flags", [])) or "-"))
    L.append("")
    L.append("## Per stage")
    L.append("")
    for st, d in res.get("stages", {}).items():
        for ps in d["passes"]:
            L.append("- %s pass %d: %d shots, cues %s, %d door events, %d new LPC.log ERROR lines, %.0f s" % (
                st, ps["pass"], len(ps["shots"]), ", ".join("%s %d" % kv for kv in sorted(ps["cues"].items())) or "none",
                ps["events"], ps["log_errors"], ps["seconds"]))
    if res.get("scenarios"):
        L.append("")
        L.append("## Scenarios")
        L += ["- %s: %s%s%s" % (n, x["verdict"], " (%s s)" % x.get("seconds") if x.get("seconds") else "",
                                ": %s" % x["why"] if x.get("why") and x["verdict"] not in ("PASS",) else "")
              for n, x in res["scenarios"].items()]
    L.append("")
    L.append("Files: `%s`" % os.path.dirname(path))
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")


def fmtn(v):
    return "-" if v is None else ("%.3f" % v if isinstance(v, float) else str(v))


def noise_of(res, R):
    """A 2-pass run's own pass-to-pass FLIP per view (stored in result.json "noise")."""
    jobs = []
    for st, d in res.get("stages", {}).items():
        if len(d["passes"]) < 2:
            continue
        for v, a in d["passes"][0]["shots"].items():
            b = d["passes"][1]["shots"].get(v)
            if b:
                jobs.append(("%s %s" % (st, v), a, b))
    fl = flip_pairs(R, [(a, b) for _, a, b in jobs])
    return {k: fl.get(b) for k, a, b in jobs}


# ================================================================ commands
def cmd_check(a, passes):
    N.low_priority()
    os.makedirs(RUNS, exist_ok=True)
    if N.chris_running():
        if not a.wait:
            print("regress.py: Chris's game\\LP2 runs: not running a copy now (--wait to wait for it)")
            return 4
        t0 = time.time()
        while N.chris_running():
            if time.time() - t0 > 7200 or N.stop_requested():
                print("regress.py: gave up waiting for Chris's game to close")
                return 4
            time.sleep(30)
    r = Run(a, passes)
    r.watch = N.ChrisWatch(r.log)
    r.watch.start()
    rc = 0
    try:
        r.log("regress %s: %s on %s (%s)" % (r.res["kind"], r.id, r.sha[:7], r.res["subject"][:80]))
        r.go()
    except N.Interrupted as e:
        r.res["error"] = "interrupted: %s" % e
        rc = 3 if "STOP" in str(e) else 4
    except Exception as e:  # noqa: BLE001
        import traceback
        r.res["error"] = "%s: %s" % (type(e).__name__, e)
        r.log("FAILED: %s\n%s" % (e, traceback.format_exc()))
        rc = 2
    finally:
        r.watch.quit.set()
        r.close()
    try:
        _, _, R = tree_imports(REG_TREE)
    except Exception as e:  # noqa: BLE001 (the tree never got made)
        r.res.setdefault("error", "no tree: %s" % e)
        R, rc = None, rc or 2
    if passes > 1 and R is not None:
        r.res["noise"] = noise_of(r.res, R)
    bdir = None if passes > 1 else baseline_dir(a.baseline)
    flags, notes, det = ([], [], {})
    if bdir and not r.res.get("error") and R is not None:
        flags, notes, det = compare(r.res, bdir, R)
    elif not bdir and passes == 1:
        notes.append("no baseline yet: nothing compared")
    if r.res.get("crashes"):
        flags += ["crash / hang report %s: %s" % (x["file"], x["head"][:160]) for x in r.res["crashes"]]
    if r.res.get("focus"):
        flags.append("a copy came to the front: %s" % "; ".join(r.res["focus"]))
    r.res["flags"], r.res["notes"], r.res["details"] = flags, notes, det
    r.res["baseline"] = os.path.basename(bdir) if bdir else None
    r.res["verdict"] = ("COULD NOT RUN" if rc == 2 else "INTERRUPTED" if rc else
                        "WORSE (%d)" % len(flags) if flags else ("BASELINE CANDIDATE" if passes > 1 else
                                                                  "OK" if bdir else "OK (no baseline)"))
    r.res["ended"] = N.now()
    r.save()
    rp = os.path.join(r.dir, "report.md")
    write_report(r.res, flags, notes, det, bdir, rp)
    shutil.copyfile(rp, os.path.join(RUNS, "latest.md"))
    print("\nregress %s: %s -> %s" % (r.id, r.res["verdict"], rp))
    for f in flags:
        print("  WORSE " + f)
    if passes > 1 and not rc:
        print("baseline candidate: when the lead accepts it: python \"%s\" accept %s" % (os.path.abspath(__file__), r.id))
    if rc:
        return rc
    return 1 if flags else 0


def cmd_accept(a):
    src = a.run if os.path.isdir(a.run) else os.path.join(RUNS, a.run)
    res = N.read_json(os.path.join(src, "result.json"))
    if not res:
        raise SystemExit("no result.json in %s" % src)
    if res.get("error"):
        raise SystemExit("that run did not finish (%s): not a baseline" % res["error"])
    dst = os.path.join(BASE_ROOT, res["id"])
    if os.path.exists(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst, ignore=shutil.ignore_patterns("events_p*.json", "*.log"))
    # shot paths inside result.json -> the baseline's copies
    for st, d in res.get("stages", {}).items():
        for ps in d["passes"]:
            ps["shots"] = {v: os.path.join(dst, st, os.path.basename(p)) for v, p in ps["shots"].items()}
    if not res.get("noise"):
        old = baseline_dir()
        if old:
            res["noise"] = (N.read_json(os.path.join(old, "result.json")) or {}).get("noise", {})
    N.write_json(os.path.join(dst, "result.json"), res)
    prev = N.read_json(CURRENT)
    cur = {"id": res["id"], "sha": res["sha"], "accepted": N.now(), "by": a.by, "from": src,
           "previous": prev.get("id") if prev else None}
    N.write_json(CURRENT, cur)
    with open(os.path.join(BASE_ROOT, "accepted.log"), "a", encoding="utf-8") as f:
        f.write("%s %s %s by %s (was %s)\n" % (cur["accepted"], cur["id"], cur["sha"][:7], a.by, cur["previous"]))
    print("baseline is now %s (main %s); previous: %s" % (res["id"], res["sha"][:7], cur["previous"]))
    return 0


def cmd_status(a):
    cur = N.read_json(CURRENT)
    print("baseline: %s" % (("%s (main %s, accepted %s by %s)" % (cur["id"], cur["sha"][:7], cur["accepted"], cur["by"]))
                            if cur else "none (regress.py baseline, then accept)"))
    runs = sorted(d for d in os.listdir(RUNS) if os.path.isfile(os.path.join(RUNS, d, "result.json"))) if os.path.isdir(RUNS) else []
    for d in runs[-8:]:
        r = N.read_json(os.path.join(RUNS, d, "result.json")) or {}
        print("  %s  %-20s %s s  %s" % (d, r.get("verdict"), r.get("seconds"), "; ".join(r.get("flags", []))[:120]))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    for name in ("check", "baseline"):
        c = sub.add_parser(name)
        c.add_argument("--commit", help="default: main's tip")
        c.add_argument("--copy", help="preferred test copy (pool.py still checks it is free)")
        c.add_argument("--label", help="a word for the run id (e.g. train-20261129-1830)")
        c.add_argument("--stages", default=",".join(STAGES))
        c.add_argument("--baseline", help="compare against this baseline id / folder instead of the current one")
        c.add_argument("--no-scenarios", action="store_true")
        c.add_argument("--wait", action="store_true", help="Chris's game runs: wait for it to close (up to 2 h)")
    ac = sub.add_parser("accept")
    ac.add_argument("run")
    ac.add_argument("--by", default="lead")
    sub.add_parser("status")
    a = ap.parse_args(argv)
    if a.cmd == "check":
        return cmd_check(a, 1)
    if a.cmd == "baseline":
        return cmd_check(a, 2)
    if a.cmd == "accept":
        return cmd_accept(a)
    if a.cmd == "status":
        return cmd_status(a)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
