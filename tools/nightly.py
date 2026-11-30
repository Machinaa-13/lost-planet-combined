#!/usr/bin/env python3
r"""The overnight run (Nightly, 2026-11-29): main's whole test picture while Chris's PC is free, and a morning report.

    python work\tools\nightly.py run [--wait-chris] [--until 07:30] [--copies 3] [--max-games 3]
                                     [--parts suite,retry,tours,review,audit] [--stages s223,s104,s111] [--reps 2]
                                     [--suite-only a,b | --suite-tags t] [--no-opt-in] [--commit SHA] [--night DATE]
    python work\tools\nightly.py run --dry       one stage (s223), one tour per side, the quick scenarios + the s223
                                                 cue tour, one LP2 copy + one LP1 copy (~25 min)
    python work\tools\nightly.py report [--night DATE]   rebuild report.md / latest.md from what the night recorded
    python work\tools\nightly.py status [--night DATE]   what is done, what is left
Start it for the night from PowerShell (detached, hidden, low priority): work\tools\nightly.ps1 (notes\nightly.md).

What a night does, on main's tip at the start (pinned for the whole night, also across a resume):
  1. a clean tree of that commit (worktree D:\Lost Planet Combined\work-nightlyrun) and its default build (the merge
     train's build of the same tree when it exists)
  2. claims up to --copies LP2 test copies (Pipeline's gamecopy\pool.py; LPC.ini backed up, put back at the end),
     installs the build (-Claimant Nightly), and one free LP1 copy (CLAIM.txt; LP1 only through compare.py ->
     lp1door -> lp1safe). At most --max-games games at once (LP1 counts); one copy start at a time.
  3. in parallel, one worker per copy pulling jobs from one queue (long jobs first):
       - the scenario suite of that tree, every scenario incl. the opt-in long ones (cue tours audio_cues_*, walks,
         crash_warploop, ...), in chunks of a few scenarios (run.py --only ... --keep on the copy's running game)
       - Retour-style tours: compare.py --side ours (god only, the views files), --reps runs per stage, the copy
         restarted before each run and set to the full look (FilterGamma / FilterSaturation 1 / 1)
       - the matched views: review.py's ours capture at 2560x720, full look, LP1 = the reference shots (--lp1-views,
         default work\scratch\retour\review = the 11-08 LP1 shots) -> review's analysis (FLIP, D, flags)
     and the LP1 worker: compare.py --side lp1 for every (run, stage)
  4. every scenario that FAILed / ERRORed runs once more on its own: passes then = FLAKY tonight
  5. timeline.py + cues.py per tour run, a Sound-style cue run, then audit.py on tonight's runs (its own --out, no
     notes summary, no inspector pages)
  6. work\scratch\nightly\<date>\report.md + nightly.json and work\scratch\nightly\latest.md: new failures vs the
     previous night, fixed, flaky (tonight and over the last nights), audit counts and their trend, top changes
     (views, scenario numbers, cue counts), crash / hang reports, focus problems, time per part.
Safety: never while Chris's game\LP2 runs: checked every 30 s; the moment it starts our child tools are killed and
our copies closed (LP2 by pid, LP1 through lp1safe's STOP); --wait-chris then waits until it has been closed for
--quiet-min minutes and resumes (before --until), else the run ends (exit 4) and `run` again resumes it.
work\STOP: stops between jobs (exit 3). A copy that comes to the front stops all further starts (exit 5).
Everything runs at BELOW_NORMAL priority without windows. Resumable: work\scratch\nightly\<date>\progress.json.
"""
import argparse
import collections
import datetime
import glob
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nightlib as N  # noqa: E402

RUN_TREE = os.path.join(N.ROOT, "work-nightlyrun")
STAGES = ("s223", "s104", "s111")
FULL_LOOK = [("LP1Look", "FilterGamma", "1"), ("LP1Look", "FilterSaturation", "1")]
REVIEW_RES = "2560x720"
LP1_VIEWS_REF = os.path.join(N.SCRATCH, "retour", "review")
DEFAULT_EST = 60.0
CHUNK_S, CHUNK_N = 420.0, 8
MAX_RETRIES = 40
FAILED = ("FAIL", "ERROR")


def night_id(d=None):
    if d:
        return d
    t = datetime.datetime.now()
    if t.hour < 12:   # a night started before midnight and resumed after it stays one night
        t -= datetime.timedelta(days=1)
    return t.strftime("%Y-%m-%d")


def run_name(night):
    return "night" + night.replace("-", "")


def night_dir(night):
    return os.path.join(N.NIGHT_ROOT, night)


def py():
    return sys.executable


# ================================================================ the night
class Night:
    def __init__(self, a):
        self.a = a
        self.night = night_id(a.night)
        self.dir = night_dir(self.night)
        os.makedirs(self.dir, exist_ok=True)
        self.log = N.Log(os.path.join(self.dir, "nightly.log"))
        self.pfile = os.path.join(self.dir, "progress.json")
        self.lock = threading.RLock()
        self.p = N.read_json(self.pfile) or {}
        self.copies, self.lp1 = [], None
        self.watch = None
        self.stop_reason = None
        self.focus_bad = False

    # -- progress
    def save(self):
        with self.lock:
            N.write_json(self.pfile, self.p)

    def done(self, jid):
        return bool(self.p.get("jobs", {}).get(jid, {}).get("done"))

    def mark(self, jid, **info):
        with self.lock:
            j = self.p.setdefault("jobs", {}).setdefault(jid, {})
            j.update(info)
            self.save()

    def add_time(self, part, secs):
        with self.lock:
            t = self.p.setdefault("times", {})
            t[part] = round(t.get(part, 0) + secs, 1)
            self.save()

    # -- go / no go
    def check(self, where=""):
        if self.watch is not None and self.watch.hit.is_set():
            raise N.Interrupted("Chris's game started" + (" (%s)" % where if where else ""))
        if N.stop_requested():
            raise N.Interrupted("work\\STOP")
        if self.focus_bad:
            raise N.Interrupted("a copy came to the front: no more starts")
        if self.past_deadline():
            raise N.Interrupted("deadline %s" % self.a.until)

    def past_deadline(self):
        if not self.a.until:
            return False
        h, m = [int(x) for x in self.a.until.split(":")]
        start = datetime.datetime.fromisoformat(self.p.get("started", N.now()))
        dl = start.replace(hour=h, minute=m, second=0)
        if dl <= start:
            dl += datetime.timedelta(days=1)
        return datetime.datetime.now() >= dl

    # -- setup
    def setup(self):
        a = self.a
        if not self.p.get("sha") or a.fresh:
            sha = N.ml.rev(N.WORK, a.commit) if a.commit else N.main_tip()
            if not sha:
                raise SystemExit("no commit %s" % (a.commit or "main"))
            self.p = {"night": self.night, "sha": sha, "started": N.now(),
                      "subject": N.ml.git(N.WORK, "log", "-1", "--format=%s", sha).strip()[:200],
                      "opts": vars(a), "jobs": {}, "results": {}, "retries": {}, "interruptions": [], "times": {},
                      "crashes": [], "focus": [], "lp1_kills": []}
            self.save()
        else:
            self.log("resuming night %s on %s (%d jobs done)" % (self.night, self.p["sha"][:7], sum(
                1 for j in self.p.get("jobs", {}).values() if j.get("done"))))
            # the options of the first start stay (same plan); --until / --wait-chris of this start count
            keep = ("until", "wait_chris", "quiet_min")
            o = dict(self.p.get("opts", {}))
            for k in keep:
                o[k] = getattr(a, k)
            for k, v in o.items():
                if k not in keep and hasattr(a, k):
                    setattr(a, k, v)
        sha = self.p["sha"]
        t = time.time()
        N.prepare_tree(RUN_TREE, sha, self.log)
        self.build = N.build_for(RUN_TREE, sha, self.log)
        self.p["build"] = self.build
        self.add_time("build", time.time() - t)
        self.scen = N.scenario_files(RUN_TREE)
        self.est = N.known_durations()

    def parts(self):
        return [x.strip() for x in self.a.parts.split(",") if x.strip()]

    # -- the jobs
    def plan_suite(self):
        if "chunks" in self.p:
            return
        a = self.a
        names = sorted(self.scen)
        if a.suite_only:
            want = [x.strip() for x in a.suite_only.split(",") if x.strip()]
            names = [n for n in names if n in want or any(w.endswith("_") and n.startswith(w) for w in want)]
        elif a.suite_tags:
            want = set(x.strip() for x in a.suite_tags.split(","))
            names = [n for n in names if want & set(self.scen[n]["tags"])]
        elif a.no_opt_in:
            names = [n for n in names if not self.scen[n]["opt_in"]]
        est = self.est
        chunks, cur, cur_s = [], [], 0.0
        for n in names:
            e = est.get(n, DEFAULT_EST)
            if e >= CHUNK_S * 0.7:
                chunks.append(([n], e))
                continue
            if cur and (cur_s + e > CHUNK_S or len(cur) >= CHUNK_N):
                chunks.append((cur, cur_s))
                cur, cur_s = [], 0.0
            cur.append(n)
            cur_s += e
        if cur:
            chunks.append((cur, cur_s))
        self.p["chunks"] = {"c%03d" % i: {"scen": c, "est": round(s)} for i, (c, s) in enumerate(chunks)}
        self.p["suite_est_s"] = round(sum(s for _, s in chunks))
        self.save()
        self.log("suite: %d scenarios in %d chunks, ~%.0f min of game time" % (
            len(names), len(chunks), self.p["suite_est_s"] / 60.0))

    def lp2_jobs(self):
        """[(priority, id, fn)] for the LP2 workers: tours and the views first (long, one per copy), then the suite."""
        jobs = []
        parts = self.parts()
        if "tours" in parts:
            for rep in self.reps():
                jid = "tour:ours:%s" % rep
                if not self.done(jid):
                    jobs.append((0, jid, lambda c, rep=rep: self.tour_ours(c, rep)))
        if "review" in parts and not self.done("review"):
            jobs.append((1, "review", lambda c: self.review(c)))
        if "suite" in parts:
            for cid, ch in sorted(self.p["chunks"].items(), key=lambda kv: -kv[1]["est"]):
                jid = "suite:" + cid
                if not self.done(jid):
                    jobs.append((2, jid, lambda c, cid=cid: self.suite_chunk(c, cid)))
        return jobs

    def reps(self):
        return "abcdefgh"[:max(1, self.a.reps)]

    def stages(self):
        return [s.strip() for s in self.a.stages.split(",") if s.strip()]

    # -- LP2 copy work
    def ensure_up(self, c, look=False):
        if c.up():
            return
        self.check("start " + c.name)
        c.restore_ini()
        if look:
            c.set_ini(FULL_LOOK)
        c.start(watch=self.watch)
        if c.focus:
            self.focus_bad = True
            with self.lock:
                self.p.setdefault("focus", []).extend("%s: %s" % (c.name, f) for f in c.focus)
                self.save()
            c.focus = []
            raise N.Interrupted("focus problem on %s" % c.name)

    def suite_chunk(self, c, cid, retry=False):
        ch = self.p["chunks"][cid] if not retry else {"scen": [cid], "est": 0}
        names = ch["scen"]
        jid = ("retry:" if retry else "suite:") + cid
        self.ensure_up(c)
        sub = "retry" if retry else "suite"
        jpath = os.path.join(self.dir, sub, "%s.json" % cid)
        lpath = os.path.join(self.dir, sub, "%s.log" % cid)
        if os.path.exists(jpath):
            os.remove(jpath)
        est = sum(self.est.get(n, DEFAULT_EST) for n in names)
        timeout = est * 2.5 + 300
        self.log("%s: %s %s (%d scenario(s), ~%.0f s): %s" % (c.name, sub, cid, len(names), est, ", ".join(names)[:160]))
        cmd = [py(), os.path.join(RUN_TREE, "scenarios", "run.py"), os.path.join(RUN_TREE, "scenarios", "suite"),
               "--copy", c.name, "--agent", N.AGENT, "--only", ",".join(names), "--keep", "--json", jpath]
        rc, dt = N.CHILDREN.run(cmd, lpath, timeout=timeout, env=dict(os.environ, LPC_AGENT=N.AGENT), cwd=RUN_TREE)
        self.check(jid)
        res = (N.read_json(jpath) or {}).get("results")
        hung = res is None
        if hung:   # timed out or died: what the log says finished, the rest as ERROR
            res = salvage(lpath, names, "chunk timed out after %.0f s (hang?)" % dt if rc is None else
                          "run.py ended without its JSON (exit %s)" % rc)
            self.log("%s: %s %s: no JSON (%s): %d verdicts from the log" % (c.name, sub, cid, rc, sum(
                1 for r in res if not r.get("salvaged_missing"))))
            c.stop()   # a hung game: start it again for the next job
        with self.lock:
            store = self.p["retries" if retry else "results"]
            for r in res:
                r["copy"] = c.name
                r["chunk"] = cid
                store[r["scenario"].replace(".py", "")] = r
            self.save()
        self.note_crashes(c, jid)
        cnt = collections.Counter(r["verdict"] for r in res)
        self.mark(jid, done=N.now(), copy=c.name, seconds=round(dt), rc=rc, json=jpath, hung=hung,
                  counts=dict(cnt))
        self.add_time("retry" if retry else "suite", dt)
        self.log("%s: %s %s: %s (%.0f s)" % (c.name, sub, cid, " ".join("%s %d" % kv for kv in sorted(cnt.items())), dt))

    def note_crashes(self, c, where):
        new = c.new_crashes()
        if not new:
            return
        with self.lock:
            seen = {x["file"] for x in self.p.setdefault("crashes", []) if x.get("copy") == c.name}
            for f, head in new:
                if f not in seen:
                    self.p["crashes"].append({"copy": c.name, "file": f, "where": where, "head": head, "at": N.now()})
                    self.log("%s: CRASH / HANG report %s during %s: %s" % (c.name, f, where, head[:200]))
            self.save()

    def tour_ours(self, c, rep):
        jid = "tour:ours:%s" % rep
        run = os.path.join(N.SCRATCH, "parity", "%s_%s" % (run_name(self.night), rep))
        todo = [st for st in self.stages() if not os.path.exists(os.path.join(run, st, "ours.json"))]
        t0 = time.time()
        if todo:
            c.stop()           # Retour2: our copy restarted before each run (the hint bank keeps seen hints)
            self.ensure_up(c, look=True)
        for st in todo:
            self.check(jid)
            out = os.path.join(run, st)
            os.makedirs(out, exist_ok=True)
            for attempt in (1, 2):
                self.log("%s: tour ours run %s %s (try %d)" % (c.name, rep, st, attempt))
                rc, dt = N.CHILDREN.run(self.compare_cmd(st, "ours", c.name, out), os.path.join(out, "ours.log"),
                                        timeout=1500, env=self.compare_env(), cwd=RUN_TREE)
                self.check(jid)
                if os.path.exists(os.path.join(out, "ours.json")):
                    break
                self.note_crashes(c, "%s %s" % (jid, st))
                c.stop()
                self.ensure_up(c, look=True)
            self.log("%s: tour ours %s %s: %s (%.0f s)" % (c.name, rep, st, "ok" if os.path.exists(
                os.path.join(out, "ours.json")) else "NO ours.json", dt))
        self.note_crashes(c, jid)
        c.stop()
        c.restore_ini()
        self.mark(jid, done=N.now(), copy=c.name, run=run, seconds=round(time.time() - t0))
        self.add_time("tours (ours)", time.time() - t0)

    def compare_cmd(self, st, side, copy, out):
        return [py(), os.path.join(RUN_TREE, "lp1ref", "compare.py"), st, os.path.join(RUN_TREE, "lp1ref", "views",
                st + ".txt"), "--side", side, "--copy", copy, "--lp1", self.lp1 or "LP1run", "--no-notarget",
                "--out", out]

    def compare_env(self):
        e = dict(os.environ, LPC_AGENT=N.AGENT)
        if self.lp1:
            e["LP1_INSTANCE"] = self.lp1
        e["LP1REF_BUILD"] = os.path.join(N.WORK, "lp1ref", "build")   # the lead's rig build (gitignored)
        return e

    def review(self, c):
        t0 = time.time()
        out = os.path.join(self.dir, "review")
        ref = self.a.lp1_views
        for st in self.stages():   # LP1 side: the reference shots (paths rewritten to our copies)
            d = os.path.join(out, st)
            os.makedirs(d, exist_ok=True)
            lj = N.read_json(os.path.join(ref, st, "lp1.json"))
            if not lj:
                self.log("review: no LP1 reference shots for %s in %s (views compared on ours only)" % (st, ref))
                continue
            for v, info in lj.get("views", {}).items():
                src = info.get("img")
                if src and os.path.exists(src):
                    dst = os.path.join(d, os.path.basename(src))
                    if not os.path.exists(dst):
                        shutil.copyfile(src, dst)
                    info["img"] = dst
            N.write_json(os.path.join(d, "lp1.json"), lj)
        c.stop()
        c.restore_ini()
        c.set_ini(FULL_LOOK)
        cmd = [py(), os.path.abspath(__file__), "_review", "--copy", c.name, "--out", out, "--stages",
               ",".join(self.stages())]
        self.log("%s: matched views (review.py ours side at %s, full look)" % (c.name, REVIEW_RES))
        rc, dt = N.CHILDREN.run(cmd, os.path.join(out, "review.log"), timeout=3600,
                                env=dict(os.environ, LPC_AGENT=N.AGENT), cwd=RUN_TREE)
        self.check("review")
        c.stop()
        c.restore_ini()
        self.note_crashes(c, "review")
        ok = all(os.path.exists(os.path.join(out, st, "metrics.json")) for st in self.stages())
        self.mark("review", done=N.now() if ok else None, copy=c.name, rc=rc, seconds=round(dt), out=out,
                  tries=self.p.get("jobs", {}).get("review", {}).get("tries", 0) + 1)
        if not ok and self.p["jobs"]["review"]["tries"] >= 2:
            self.mark("review", done=N.now(), failed=True)
        self.add_time("views", time.time() - t0)
        self.log("%s: matched views %s (%.0f s)" % (c.name, "done" if ok else "INCOMPLETE (rc %s)" % rc, dt))

    # -- LP1 work
    def lp1_jobs(self):
        if "tours" not in self.parts() or not self.lp1:
            return []
        out = []
        for rep in self.reps():
            for st in self.stages():
                jid = "tour:lp1:%s:%s" % (rep, st)
                if not self.done(jid):
                    out.append((jid, rep, st))
        return out

    def tour_lp1(self, jid, rep, st):
        run = os.path.join(N.SCRATCH, "parity", "%s_%s" % (run_name(self.night), rep))
        out = os.path.join(run, st)
        os.makedirs(out, exist_ok=True)
        t0 = time.time()
        for attempt in (1, 2, 3):
            if os.path.exists(os.path.join(out, "lp1.json")):
                break
            self.check(jid)
            if N.chris_running():   # LP1 never while Chris's game runs (lp1door refuses too)
                raise N.Interrupted("Chris's game started")
            _, n0 = N.lp1safe_kills(self.lp1)
            self.log("%s: tour LP1 run %s %s (try %d)" % (self.lp1, rep, st, attempt))
            # the start lock is held from before compare.py's launch until LP1's door is up (or 120 s): no LP2 copy
            # starts while LP1 is starting (team brief), and LP1 never starts while one of ours is starting
            box = {}
            child = threading.Thread(target=lambda: box.update(r=N.CHILDREN.run(
                self.compare_cmd(st, "lp1", "LP2z", out), os.path.join(out, "lp1.log"), timeout=1500,
                env=self.compare_env(), cwd=RUN_TREE)), daemon=True)
            with N.start_lock("LP1 " + self.lp1, self.log):
                child.start()
                self.wait_lp1_door(child)
            child.join()
            rc, dt = box.get("r", (None, 0))
            kills, _ = N.lp1safe_kills(self.lp1, n0)
            if kills:
                with self.lock:
                    self.p.setdefault("lp1_kills", []).extend("%s %s: %s" % (rep, st, k) for k in kills)
                    self.save()
                self.log("%s: lp1safe: %s" % (self.lp1, "; ".join(kills)[:300]))
            N.lp1_stop(self.lp1)
            self.check(jid)
        ok = os.path.exists(os.path.join(out, "lp1.json"))
        self.mark(jid, done=N.now(), ok=ok, seconds=round(time.time() - t0))
        self.add_time("tours (LP1)", time.time() - t0)
        self.log("%s: tour LP1 %s %s: %s (%.0f s)" % (self.lp1, rep, st, "ok" if ok else "NO lp1.json", time.time() - t0))

    def wait_lp1_door(self, child, limit=120):
        import lp1door as L
        L.set_instance(self.lp1)
        t = time.time()
        while child.is_alive() and time.time() - t < limit:
            try:
                if L.door_open():
                    time.sleep(6)   # its window is made a hidden tool window within ~0.1 s (lp1safe.log)
                    return True
            except Exception:  # noqa: BLE001
                pass
            time.sleep(1)
        return False

    # -- workers
    def worker(self, c, q, errors):
        while True:
            try:
                self.check("worker " + c.name)
            except N.Interrupted as e:
                errors.append(e)
                return
            try:
                pri, jid, fn = q.get_nowait()
            except queue.Empty:
                return
            try:
                fn(c)
            except N.Interrupted as e:
                errors.append(e)
                return
            except Exception as e:  # noqa: BLE001 (one broken job must not end the night)
                if self.watch.hit.is_set() or N.stop_requested():
                    errors.append(N.Interrupted("Chris's game started" if self.watch.hit.is_set() else "work STOP"))
                    return
                import traceback
                self.log("%s: job %s FAILED: %s\n%s" % (c.name, jid, e, traceback.format_exc()))
                n = self.p.get("jobs", {}).get(jid, {}).get("errors", 0) + 1
                self.mark(jid, errors=n, last_error=str(e)[:300])
                if n >= 2:
                    self.mark(jid, done=N.now(), failed=True)
                c.stop()
                if "did not reach gameplay" in str(e) or "unusable" in str(e):
                    return   # this copy is broken: leave the queue to the others

    def lp1_worker(self, jobs, errors, finished):
        try:
            for jid, rep, st in jobs:
                self.tour_lp1(jid, rep, st)
        except N.Interrupted as e:
            errors.append(e)
        except Exception as e:  # noqa: BLE001
            import traceback
            self.log("LP1 worker FAILED: %s\n%s" % (e, traceback.format_exc()))
        finally:
            N.lp1_stop(self.lp1)
            finished.set()

    def run_queue(self, jobs, n_lp2, lp1_jobs):
        q = queue.PriorityQueue()
        for i, (pri, jid, fn) in enumerate(jobs):
            q.put((pri, "%04d %s" % (i, jid), fn))
        errors, threads = [], []
        lp1_done = threading.Event()
        if lp1_jobs:
            t = threading.Thread(target=self.lp1_worker, args=(lp1_jobs, errors, lp1_done), daemon=True)
            t.start()
            threads.append(t)
        else:
            lp1_done.set()
        active = []
        for c in self.copies[:n_lp2]:
            t = threading.Thread(target=self.worker, args=(c, q, errors), daemon=True)
            t.start()
            threads.append(t)
            active.append(c)
        extra_started = False
        while any(t.is_alive() for t in threads):
            time.sleep(2)
            # the LP1 copy is done: its game slot can take one more LP2 worker
            if lp1_jobs and lp1_done.is_set() and not extra_started and not q.empty() and not errors:
                extra_started = True
                spare = [c for c in self.copies if c not in active]
                if spare:
                    t = threading.Thread(target=self.worker, args=(spare[0], q, errors), daemon=True)
                    t.start()
                    threads.append(t)
                    active.append(spare[0])
                    self.log("LP1 tours done: %s joins the queue" % spare[0].name)
        if errors:
            raise errors[0]

    # -- after the games
    def post_tours(self):
        if "tours" not in self.parts():
            return
        t0 = time.time()
        rn = run_name(self.night)
        first = None
        for rep in self.reps():
            run = os.path.join(N.SCRATCH, "parity", "%s_%s" % (rn, rep))
            for st in self.stages():
                d = os.path.join(run, st)
                if not (os.path.exists(os.path.join(d, "lp1.json")) and os.path.exists(os.path.join(d, "ours.json"))):
                    self.log("tours: %s_%s %s: a side is missing" % (rn, rep, st))
                    continue
                for tool, args in (("timeline.py", ["--full", "--no-spawn", "--out", os.path.join(d, "timeline.md")]),
                                   ("cues.py", ["--out", os.path.join(d, "cues.md")])):
                    N.CHILDREN.run([py(), os.path.join(RUN_TREE, "lp1ref", tool), st, "--dir", d] + args,
                                   os.path.join(self.dir, "post.log"), timeout=600, cwd=RUN_TREE)
                if first in (None, rep):
                    first = rep
                    snd = os.path.join(N.SCRATCH, "sound", rn, st)
                    os.makedirs(snd, exist_ok=True)
                    for f in ("cues.md", "ours.json"):
                        if os.path.exists(os.path.join(d, f)):
                            shutil.copyfile(os.path.join(d, f), os.path.join(snd, f))
        self.mark("post:tours", done=N.now())
        self.add_time("post", time.time() - t0)

    def audit(self):
        if "audit" not in self.parts():
            return
        t0 = time.time()
        rn = run_name(self.night)
        reps = [r for r in self.reps() if os.path.isdir(os.path.join(N.SCRATCH, "parity", "%s_%s" % (rn, r)))]
        out = os.path.join(self.dir, "audit")
        cmd = [py(), os.path.join(RUN_TREE, "tools", "audit.py")] + self.stages() + [
            "--out", out, "--summary", "", "--no-page"]
        if reps:
            cmd += ["--parity-run", "%s_%s" % (rn, reps[-1]), "--repeats", ",".join("%s_%s" % (rn, r) for r in reps)]
        if os.path.isdir(os.path.join(N.SCRATCH, "sound", rn)):
            cmd += ["--sound-run", rn]
        if os.path.isdir(os.path.join(self.dir, "review")):
            cmd += ["--review", os.path.join(self.dir, "review")]
        lp = os.path.join(out, "audit.log")
        rc, dt = N.CHILDREN.run(cmd, lp, timeout=1800, cwd=RUN_TREE)
        counts = parse_audit(lp)
        self.mark("audit", done=N.now(), rc=rc, counts=counts, seconds=round(dt), out=out)
        self.add_time("audit", time.time() - t0)
        self.log("audit: %s" % json.dumps(counts))

    # -- the whole run (one attempt; resumable)
    def attempt(self):
        a = self.a
        self.setup()
        self.check("setup")
        parts = self.parts()
        if "suite" in parts:
            self.plan_suite()
        jobs = self.lp2_jobs()
        lp1_need = "tours" in parts and any(not self.done("tour:lp1:%s:%s" % (r, s)) for r in self.reps()
                                            for s in self.stages())
        if lp1_need:
            old = self.p.get("lp1")
            mine = old and N.CLAIMANT.lower() in (N.read_claim(old) or "").lower() and not N.copy_pids(old)
            self.lp1 = old if mine else N.claim_lp1(self.log, "nightly %s" % self.night,
                                                    prefer=(a.lp1,) if a.lp1 else ("LP1k",))
            if not self.lp1:
                self.log("no free LP1 copy: LP1 tour sides skipped tonight")
            self.p["lp1"] = self.lp1
            self.save()
        lp1_jobs = self.lp1_jobs()
        want = max(1, min(a.copies, a.max_games))
        n_lp2 = want if not lp1_jobs else max(1, min(a.copies, a.max_games - 1))
        if jobs:
            self.copies = N.claim_copies(want, self.log, "nightly %s" % self.night,
                                         prefer=tuple(x for x in (a.copy or "").split(",") if x))
            if not self.copies:
                raise RuntimeError("no free LP2 test copy")
            for c in self.copies:
                if not c.install(self.build):
                    raise RuntimeError("install into game\\%s failed" % c.name)
            self.p.setdefault("copies_used", [])
            for c in self.copies:
                if c.name not in self.p["copies_used"]:
                    self.p["copies_used"].append(c.name)
            self.save()
        t0 = time.time()
        self.log("night %s: %d LP2 job(s) on %d copy(ies) (%s), %d LP1 job(s) on %s" % (
            self.night, len(jobs), min(n_lp2, len(self.copies)), ", ".join(c.name for c in self.copies),
            len(lp1_jobs), self.lp1 or "-"))
        self.run_queue(jobs, n_lp2, lp1_jobs)
        # every first-run failure once more on its own
        if "retry" in parts and "suite" in parts:
            fails = [n for n, r in sorted(self.p.get("results", {}).items()) if r.get("verdict") in FAILED]
            todo = [n for n in fails if not self.done("retry:" + n)][:MAX_RETRIES]
            if todo:
                self.log("retry: %d failed scenario(s) once more, each on its own" % len(todo))
                rj = [(3, "retry:" + n, lambda c, n=n: self.suite_chunk(c, n, retry=True)) for n in todo]
                self.run_queue(rj, len(self.copies), [])
        self.add_time("games (wall)", time.time() - t0)
        self.close_games()
        if not self.done("post:tours"):
            self.post_tours()
        self.audit()
        self.p["ended"] = N.now()
        self.save()

    def close_games(self):
        for c in self.copies:
            try:
                self.note_crashes(c, "end")
                N.release_copy(c, self.log)
            except Exception as e:  # noqa: BLE001
                self.log("release %s: %s" % (c.name, e))
        self.copies = []
        if self.lp1:
            N.release_lp1(self.lp1, self.log)
            self.lp1 = None
            self.p["lp1"] = None
            self.save()

    def emergency_close(self):
        for c in list(self.copies):
            c.stop()
        if self.lp1:
            N.lp1_stop(self.lp1)


def salvage(log_path, names, why):
    """Per-scenario verdicts from a run.py log that ended without its JSON."""
    try:
        txt = open(log_path, encoding="utf-8", errors="replace").read().split("\n# ")[-1]
    except OSError:
        txt = ""
    got = {}
    cur = None
    for l in txt.splitlines():
        m = re.match(r"^- .* \((\w+)\.py\)", l.strip())
        if m:
            cur = m.group(1)
            continue
        m = re.match(r"^  (PASS|FAIL|XFAIL|XPASS|ERROR) .*\(([\d.]+) s\)", l)
        if m and cur:
            got[cur] = {"scenario": cur + ".py", "verdict": m.group(1), "seconds": float(m.group(2)), "from_log": True}
            cur = None
    out = []
    for n in names:
        out.append(got.get(n) or {"scenario": n + ".py", "verdict": "ERROR", "error": why if n == cur or not cur else
                                  "not run: " + why, "salvaged_missing": True, "seconds": 0})
    return out


def parse_audit(log_path):
    out = {"stages": {}}
    try:
        txt = open(log_path, encoding="utf-8", errors="replace").read()
    except OSError:
        return out
    for m in re.finditer(r"^(s\d{3}): (GAP \d+, REMAP \d+, NOISE \d+, UNVERIFIED \d+) \((\d+) items\)", txt, re.M):
        d = {k: int(v) for k, v in re.findall(r"(\w+) (\d+)", m.group(2))}
        d["items"] = int(m.group(3))
        out["stages"][m.group(1)] = d
    m = re.search(r"checklist: (\d+) rows, (\d+) MATCH; flagged MATCH rows (\d+)", txt)
    if m:
        out["checklist"] = {"rows": int(m.group(1)), "MATCH": int(m.group(2)), "flagged": int(m.group(3))}
    tot = collections.Counter()
    for d in out["stages"].values():
        for k in ("GAP", "REMAP", "NOISE", "UNVERIFIED", "items"):
            tot[k] += d.get(k, 0)
    out["total"] = dict(tot)
    return out


# ================================================================ the report
def final_verdicts(p):
    """{scenario: (verdict, first, retry)}: a failure that passed alone = FLAKY."""
    out = {}
    for n, r in p.get("results", {}).items():
        first = r.get("verdict")
        rr = p.get("retries", {}).get(n)
        second = rr.get("verdict") if rr else None
        v = first
        if first in FAILED and second in ("PASS", "XPASS", "XFAIL"):
            v = "FLAKY"
        out[n] = (v, first, second)
    return out


def previous_nights(night, n=7):
    out = []
    for d in sorted(glob.glob(os.path.join(N.NIGHT_ROOT, "20??-??-??")), reverse=True):
        nm = os.path.basename(d)
        if nm >= night:
            continue
        j = N.read_json(os.path.join(d, "nightly.json"))
        if j:
            out.append(j)
        if len(out) >= n:
            break
    return out


def cue_totals(run_dir, stage):
    """{side: {category: count}} for one tour run of a stage (cues.py's reduction)."""
    sys.path.insert(0, os.path.join(RUN_TREE, "lp1ref"))
    try:
        import cues
    except Exception:
        return {}
    res = {}
    for side, fn in (("lp1", "norm_lp1"), ("ours", "norm_ours")):
        j = N.read_json(os.path.join(run_dir, stage, side + ".json"))
        if not j:
            continue
        try:
            norm = cues.stage_filter(getattr(cues, fn)(j.get("events", []), stage), stage)
            c = collections.Counter(x[1] for x in cues.collapse(norm) if x[1] not in ("tp", "load"))
            res[side] = dict(c)
        except Exception as e:  # noqa: BLE001
            res[side] = {"error": str(e)[:100]}
    return res


def view_flips(review_dir, stages):
    out = {}
    for st in stages:
        m = N.read_json(os.path.join(review_dir, st, "metrics.json"))
        if not m:
            continue
        out[st] = {v: {"flip": (x.get("flip") or {}).get("mean"), "score": x.get("score"),
                       "flags": x.get("flags", [])} for v, x in m.get("views", {}).items()}
    return out


def build_report(night):
    d = night_dir(night)
    p = N.read_json(os.path.join(d, "progress.json"))
    if not p:
        raise SystemExit("no progress.json for night %s" % night)
    opts = p.get("opts", {})
    stages = [s for s in (opts.get("stages") or ",".join(STAGES)).split(",") if s]
    reps = "abcdefgh"[:max(1, int(opts.get("reps") or 2))]
    fv = final_verdicts(p)
    prev = previous_nights(night)
    last = prev[0] if prev else None
    last_v = {k: v[0] for k, v in (last or {}).get("scenarios", {}).items()}
    rn = run_name(night)
    views = view_flips(os.path.join(d, "review"), stages)
    cues_now = {st: cue_totals(os.path.join(N.SCRATCH, "parity", "%s_%s" % (rn, reps[0])), st) for st in stages}
    audit = p.get("jobs", {}).get("audit", {}).get("counts") or {}
    summary = {
        "night": night, "sha": p.get("sha"), "subject": p.get("subject"), "started": p.get("started"),
        "ended": p.get("ended"), "times": p.get("times", {}),
        "scenarios": {n: [v, f, r, (p["results"][n].get("seconds"))] for n, (v, f, r) in fv.items()},
        "numbers": {n: r.get("numbers", {}) for n, r in p.get("results", {}).items() if r.get("numbers")},
        "audit": audit, "views": views, "cues": cues_now, "crashes": p.get("crashes", []), "focus": p.get("focus", []),
        "lp1_kills": p.get("lp1_kills", []), "interruptions": p.get("interruptions", []),
        "copies": p.get("copies_used", []), "lp1": p.get("lp1"),
    }
    cnt = collections.Counter(v for v, _, _ in fv.values())
    bad_now = {n for n, (v, _, _) in fv.items() if v in FAILED}
    new_fail = sorted(n for n in bad_now if last and last_v.get(n) not in FAILED)
    fixed = sorted(n for n, v in last_v.items() if v in FAILED and fv.get(n, ("?",))[0] not in FAILED and n in fv)
    still = sorted(n for n in bad_now if last and last_v.get(n) in FAILED)
    flaky_now = sorted(n for n, (v, _, _) in fv.items() if v == "FLAKY")
    # flaky over nights: the verdict flipped between pass and fail at least twice in the last nights + tonight
    hist = collections.defaultdict(list)
    for j in reversed(prev):
        for n, x in j.get("scenarios", {}).items():
            hist[n].append(x[0])
    for n, (v, _, _) in fv.items():
        hist[n].append(v)
    flips = {}
    for n, h in hist.items():
        s = ["F" if v in FAILED else ("K" if v == "FLAKY" else "P") for v in h]
        f = sum(1 for a_, b_ in zip(s, s[1:]) if a_ != b_) + s.count("K")
        if f >= 2:
            flips[n] = "".join(s)
    summary["flaky_over_nights"] = flips
    L = []
    t = p.get("times", {})
    wall = ""
    try:
        wall = "%.0f min" % ((datetime.datetime.fromisoformat(p["ended"]) - datetime.datetime.fromisoformat(
            p["started"])).total_seconds() / 60)
    except Exception:  # noqa: BLE001
        wall = "not finished"
    L.append("# Nightly %s: main %s" % (night, (p.get("sha") or "?")[:7]))
    L.append("")
    L.append("%s. Started %s, ended %s (%s). Copies %s + LP1 %s." % (
        p.get("subject", ""), p.get("started"), p.get("ended") or "-", wall, ", ".join(p.get("copies_used", [])) or "-",
        p.get("lp1") or (opts.get("lp1") or "-")))
    if p.get("interruptions"):
        L.append("")
        L.append("Interruptions: " + "; ".join(p["interruptions"]))
    L.append("")
    L.append("## Scenarios: %s" % ", ".join("%s %d" % kv for kv in sorted(cnt.items())))
    L.append("")
    if last:
        L.append("Against the previous night (%s, main %s):" % (last.get("night"), (last.get("sha") or "?")[:7]))
        L.append("- **new failures (%d)**: %s" % (len(new_fail), ", ".join(new_fail) or "none"))
        L.append("- fixed (%d): %s" % (len(fixed), ", ".join(fixed) or "none"))
        L.append("- still failing (%d): %s" % (len(still), ", ".join(still) or "none"))
    else:
        L.append("No previous night to compare with: failing now (%d): %s" % (len(bad_now), ", ".join(sorted(bad_now)) or "none"))
    L.append("- flaky tonight (failed, then passed alone) (%d): %s" % (len(flaky_now), ", ".join(flaky_now) or "none"))
    if flips:
        L.append("- flaky over the nights (P pass / F fail / K flaky, oldest first): " + ", ".join(
            "%s %s" % kv for kv in sorted(flips.items())))
    rows = [(n, v, f, r) for n, (v, f, r) in sorted(fv.items()) if v in FAILED + ("FLAKY", "XPASS")]
    if rows:
        L.append("")
        L.append("| scenario | tonight | first / alone | why (first failing check or error) |")
        L.append("|---|---|---|---|")
        for n, v, f, r in rows:
            res = p["results"][n]
            why = res.get("error") or next(("%s %s" % (c.get("name"), {k: c[k] for k in list(c)[2:4]})
                                            for c in res.get("checks", []) if not c.get("ok")), "")
            L.append("| %s | %s | %s / %s | %s |" % (n, v, f, r or "-", str(why).replace("|", "/")[:160]))
    # audit
    L.append("")
    L.append("## Audit (GAP / REMAP / NOISE / UNVERIFIED, checklist MATCH)")
    L.append("")
    if audit.get("stages"):
        L.append("| night | main | GAP | REMAP | NOISE | UNVERIFIED | items | MATCH (flagged) |")
        L.append("|---|---|---|---|---|---|---|---|")
        for j in [summary] + prev[:6]:
            au = j.get("audit") or {}
            tt, cl = au.get("total") or {}, au.get("checklist") or {}
            if not tt:
                continue
            L.append("| %s | %s | %s | %s | %s | %s | %s | %s (%s) |" % (
                j["night"], (j.get("sha") or "?")[:7], tt.get("GAP"), tt.get("REMAP"), tt.get("NOISE"),
                tt.get("UNVERIFIED"), tt.get("items"), cl.get("MATCH"), cl.get("flagged")))
        L.append("")
        L.append("Per stage tonight: " + "; ".join("%s GAP %d / UNVERIFIED %d" % (s, x.get("GAP", 0), x.get(
            "UNVERIFIED", 0)) for s, x in sorted(audit["stages"].items())) + ". Details: `%s`" % os.path.join(
            d, "audit", "checklist.md"))
    else:
        L.append("not run")
    # top changes
    L.append("")
    L.append("## Top changes since the previous night")
    L.append("")
    ch = top_changes(summary, last)
    L += ["- " + x for x in ch] if ch else ["- none measured" if last else "- (first night: nothing to compare)"]
    # views
    if views:
        L.append("")
        L.append("## Matched views (ours vs LP1, FLIP mean; flags)")
        L.append("")
        for st, vs in views.items():
            fl = [x["flip"] for x in vs.values() if x.get("flip") is not None]
            worst = sorted(((x.get("score") or 0, v) for v, x in vs.items()), reverse=True)[:4]
            L.append("- %s: %d views, mean FLIP %s; highest scores %s; `%s`" % (
                st, len(vs), "%.3f" % (sum(fl) / len(fl)) if fl else "-",
                ", ".join("%s %.1f" % (v, s) for s, v in worst), os.path.join(d, "review", st)))
    # cues
    if any(cues_now.values()):
        L.append("")
        L.append("## Tour cue counts (run %s_%s; LP1 / ours per category)" % (rn, reps[0]))
        L.append("")
        for st, sides in cues_now.items():
            if not sides:
                continue
            cats = sorted(set(sides.get("lp1", {})) | set(sides.get("ours", {})))
            L.append("- %s: %s" % (st, ", ".join("%s %s / %s" % (k, sides.get("lp1", {}).get(k, 0),
                                                                    sides.get("ours", {}).get(k, 0)) for k in cats)))
        L.append("")
        L.append("Timelines / cue diffs: `%s\\<stage>\\timeline.md`, `cues.md`" % os.path.join(
            N.SCRATCH, "parity", rn + "_<run>"))
    # crashes
    L.append("")
    L.append("## Crash / hang reports, focus, LP1 watchdog")
    L.append("")
    if p.get("crashes"):
        for x in p["crashes"]:
            L.append("- %s `%s` during %s: %s" % (x["copy"], x["file"], x["where"], x["head"][:220]))
    else:
        L.append("- no crash or hang report in our copies")
    L.append("- focus: " + ("; ".join(p["focus"]) if p.get("focus") else "no copy came to the front, all hidden"))
    L.append("- lp1safe: " + ("; ".join(p["lp1_kills"]) if p.get("lp1_kills") else "no kill"))
    hung = [j for j, x in p.get("jobs", {}).items() if x.get("hung")]
    if hung:
        L.append("- chunks that ended without their JSON (timeout / game died): " + ", ".join(hung))
    failed_jobs = ["%s (%s)" % (j, x.get("last_error", "")[:80]) for j, x in p.get("jobs", {}).items() if x.get("failed")]
    if failed_jobs:
        L.append("- jobs given up: " + "; ".join(failed_jobs))
    # time
    L.append("")
    L.append("## Time")
    L.append("")
    L.append("Wall %s. Per part (game-copy seconds, summed over copies): %s." % (wall, ", ".join(
        "%s %.0f min" % (k, v / 60.0) for k, v in t.items())))
    L.append("")
    L.append("Files: `%s` (progress.json, nightly.log, suite\\*.json / .log, retry\\, review\\, audit\\)." % d)
    rep = "\n".join(L) + "\n"
    with open(os.path.join(d, "report.md"), "w", encoding="utf-8") as f:
        f.write(rep)
    N.write_json(os.path.join(d, "nightly.json"), summary)
    # latest.md: the short version
    S = ["# Nightly %s (main %s): %s" % (night, (p.get("sha") or "?")[:7], ", ".join(
        "%s %d" % kv for kv in sorted(cnt.items())) or "no scenarios")]
    S.append("")
    if last:
        S.append("- **new failures**: %s" % (", ".join(new_fail) or "none"))
        S.append("- fixed: %s" % (", ".join(fixed) or "none"))
    else:
        S.append("- failing: %s" % (", ".join(sorted(bad_now)) or "none"))
    S.append("- flaky: %s" % (", ".join(flaky_now + sorted(n for n in flips if n not in flaky_now)) or "none"))
    tt, cl = (audit.get("total") or {}), (audit.get("checklist") or {})
    if tt:
        pt = ((last or {}).get("audit") or {}).get("total") or {}
        S.append("- audit: GAP %s%s, UNVERIFIED %s%s, MATCH %s (flagged %s)" % (
            tt.get("GAP"), delta(tt.get("GAP"), pt.get("GAP")), tt.get("UNVERIFIED"),
            delta(tt.get("UNVERIFIED"), pt.get("UNVERIFIED")), cl.get("MATCH"), cl.get("flagged")))
    S.append("- crashes / hangs: %s" % (", ".join("%s %s" % (x["copy"], x["file"]) for x in p.get("crashes", [])) or "none"))
    if p.get("focus"):
        S.append("- **FOCUS: a copy came to the front**: " + "; ".join(p["focus"]))
    if p.get("interruptions"):
        S.append("- interrupted: " + "; ".join(p["interruptions"]))
    S.append("- time: %s" % wall)
    S.append("")
    S.append("Full report: `%s`" % os.path.join(d, "report.md"))
    with open(os.path.join(N.NIGHT_ROOT, "latest.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(S) + "\n")
    return os.path.join(d, "report.md")


def delta(a, b):
    if a is None or b is None:
        return ""
    return " (%+d)" % (a - b) if a != b else " (=)"


def top_changes(now, last, n=12):
    """The biggest measured moves since the last night: audit totals, views' FLIP, cue counts, scenario numbers."""
    if not last:
        return []
    out = []
    a, b = (now.get("audit") or {}).get("total") or {}, (last.get("audit") or {}).get("total") or {}
    for k in ("GAP", "UNVERIFIED", "REMAP", "NOISE"):
        if a.get(k) is not None and b.get(k) is not None and a[k] != b[k]:
            out.append((abs(a[k] - b[k]) * 2.0, "audit %s %d -> %d" % (k, b[k], a[k])))
    for st, vs in (now.get("views") or {}).items():
        for v, x in vs.items():
            y = ((last.get("views") or {}).get(st) or {}).get(v) or {}
            if x.get("flip") is not None and y.get("flip") is not None and abs(x["flip"] - y["flip"]) >= 0.03:
                out.append((abs(x["flip"] - y["flip"]) * 100, "view %s %s FLIP %.3f -> %.3f (%s)" % (
                    st, v, y["flip"], x["flip"], "closer to LP1" if x["flip"] < y["flip"] else "further from LP1")))
    for st, sides in (now.get("cues") or {}).items():
        o, q = sides.get("ours") or {}, (((last.get("cues") or {}).get(st) or {}).get("ours") or {})
        for k in set(o) | set(q):
            x, y = o.get(k, 0), q.get(k, 0)
            if isinstance(x, int) and isinstance(y, int) and x != y and abs(x - y) >= max(2, 0.2 * max(x, y)):
                out.append((min(abs(x - y), 30) / 3.0, "cues %s ours %s %d -> %d (LP1 %s)" % (
                    st, k, y, x, (sides.get("lp1") or {}).get(k, "?"))))
    for sc, nums in (now.get("numbers") or {}).items():
        old = (last.get("numbers") or {}).get(sc) or {}
        for k, v in nums.items():
            w = old.get(k)
            if isinstance(v, (int, float)) and isinstance(w, (int, float)) and v != w:
                rel = abs(v - w) / max(abs(w), abs(v), 1e-6)
                if rel >= 0.25 and abs(v - w) >= 0.5:
                    out.append((rel * 3, "scenario %s %s %s -> %s" % (sc, k, fmt(w), fmt(v))))
    for sc, x in (now.get("scenarios") or {}).items():
        y = (last.get("scenarios") or {}).get(sc)
        if y and x[3] and y[3] and x[3] > 2 * y[3] + 60:
            out.append((3.0, "scenario %s took %.0f s (last night %.0f s)" % (sc, x[3], y[3])))
    out.sort(key=lambda t: -t[0])
    return [s for _, s in out[:n]]


def fmt(v):
    return ("%.3g" % v) if isinstance(v, float) else str(v)


# ================================================================ entry points
def cmd_run(a):
    if a.dry:
        a.stages = a.stages if a.stages_given else "s223"
        a.reps = 1
        a.copies = min(a.copies, 1) if not a.copies_given else a.copies
        a.max_games = 2
        if not (a.suite_only or a.suite_tags):
            a.suite_only = "door_probe,move_run,post_tap,s111_chain,audio_cues_s223"
        a.night = a.night or (night_id() + "-dry")
    N.low_priority()
    nt = Night(a)
    watch = N.ChrisWatch(nt.log, every=a.poll)
    watch.on_hit.append(nt.emergency_close)
    watch.start()
    nt.watch = watch
    rc = 0
    try:
        while True:
            if N.chris_running():
                if not a.wait_chris:
                    nt.log("Chris's game\\LP2 runs: not starting (use --wait-chris to wait)")
                    return 4
                if not wait_quiet(nt, a):
                    return 4
            watch.hit.clear()
            try:
                nt.attempt()
                break
            except N.Interrupted as e:
                why = str(e)
                nt.log("STOPPED: %s" % why)
                nt.p.setdefault("interruptions", []).append("%s at %s" % (why, N.hm()))
                nt.save()
                nt.close_games()
                if "Chris" in why and a.wait_chris and not nt.past_deadline():
                    if wait_quiet(nt, a):
                        continue
                rc = 3 if "STOP" in why else 5 if "focus" in why else 4
                break
    finally:
        watch.quit.set()
        try:
            nt.close_games()
        except Exception as e:  # noqa: BLE001
            nt.log("close: %s" % e)
        try:
            path = build_report(nt.night)
            nt.log("report: %s" % path)
        except SystemExit as e:
            nt.log("no report: %s" % e)
        except Exception as e:  # noqa: BLE001
            import traceback
            nt.log("report FAILED: %s\n%s" % (e, traceback.format_exc()))
    return rc


def wait_quiet(nt, a):
    """Waits until Chris's game has been closed for --quiet-min minutes (polling every --poll s). False at the
    deadline or on work\\STOP."""
    nt.log("waiting: Chris's game\\LP2 runs; resuming after it has been closed for %d min" % a.quiet_min)
    quiet_since = None
    while True:
        if N.stop_requested() or nt.past_deadline():
            nt.log("waiting ended: %s" % ("work\\STOP" if N.stop_requested() else "deadline"))
            return False
        if N.chris_running():
            quiet_since = None
        elif quiet_since is None:
            quiet_since = time.time()
        elif time.time() - quiet_since >= a.quiet_min * 60:
            nt.log("Chris's game closed for %d min: resuming" % a.quiet_min)
            return True
        time.sleep(a.poll)


def cmd_review(a):
    """Internal (a child of `run`): review.py's ours capture + analysis into --out, our copy booted by review's own
    OursSide (start_copy -Guard, off-screen) inside the nightly start lock."""
    N.low_priority()
    sys.path[:0] = [os.path.join(RUN_TREE, "lp1ref"), os.path.join(RUN_TREE, "merge"), os.path.join(RUN_TREE, "door")]
    os.environ["LPC_AGENT"] = N.AGENT
    import review as R
    R.AGENT = N.AGENT
    R.OUTROOT = a.out

    class Ours(R.OursSide):
        def boot(self):
            with N.start_lock("LP2 %s (review)" % self.copy):
                R.OursSide.boot(self)
            if self.sm and self.sm.pid:
                N.low_priority(self.sm.pid)

    stages = [s for s in a.stages.split(",") if s]
    errors = []
    R.run_side(Ours(a.copy, REVIEW_RES, 4.0), stages, lambda s: os.path.join(RUN_TREE, "lp1ref", "views", s + ".txt"),
               True, errors)
    for st in stages:
        if os.path.exists(os.path.join(a.out, st, "ours.json")):
            R.analyze_stage(st)
    print("errors", errors)
    return 1 if errors else 0


def cmd_status(a):
    night = night_id(a.night)
    p = N.read_json(os.path.join(night_dir(night), "progress.json"))
    if not p:
        print("no night %s" % night)
        return 1
    jobs = p.get("jobs", {})
    print("night %s on %s (%s), started %s, ended %s" % (night, p.get("sha", "?")[:7], p.get("subject", "")[:80],
                                                       p.get("started"), p.get("ended") or "-"))
    done = [j for j, x in jobs.items() if x.get("done")]
    print("jobs done %d; suite chunks %d; results %d; retries %d" % (len(done), len(p.get("chunks", {})),
                                                                     len(p.get("results", {})), len(p.get("retries", {}))))
    left = [c for c in p.get("chunks", {}) if not jobs.get("suite:" + c, {}).get("done")]
    print("chunks left: %s" % (", ".join(left) or "none"))
    print("interruptions: %s" % ("; ".join(p.get("interruptions", [])) or "none"))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--night", help="night id (default: today; before noon: yesterday's). Same id = resume")
    r.add_argument("--commit", help="test this commit instead of main's tip")
    r.add_argument("--fresh", action="store_true", help="start the night over (new sha, all jobs again)")
    r.add_argument("--copies", type=int, default=3, help="LP2 test copies (default 3)")
    r.add_argument("--copy", default="", help="preferred copies, comma list (pool.py still checks they're free)")
    r.add_argument("--lp1", default="", help="preferred LP1 copy (default LP1k)")
    r.add_argument("--max-games", type=int, default=3, help="games running at once, LP1 included (default 3)")
    r.add_argument("--parts", default="suite,retry,tours,review,audit")
    r.add_argument("--stages", default=",".join(STAGES))
    r.add_argument("--reps", type=int, default=2, help="tour runs per stage and side (default 2)")
    r.add_argument("--suite-only", help="comma list of scenarios (name_ = prefix)")
    r.add_argument("--suite-tags", help="comma list of tags")
    r.add_argument("--no-opt-in", action="store_true", help="leave the opt-in long scenarios out")
    r.add_argument("--lp1-views", default=LP1_VIEWS_REF, help="LP1 reference shots for the matched views")
    r.add_argument("--wait-chris", action="store_true", help="when Chris's game runs: wait, resume when closed")
    r.add_argument("--quiet-min", type=int, default=15, help="--wait-chris: minutes closed before resuming")
    r.add_argument("--until", help="HH:MM: no new jobs after this time (report written)")
    r.add_argument("--poll", type=float, default=30.0, help="seconds between Chris checks (default 30)")
    r.add_argument("--dry", action="store_true", help="short test: one stage, one run per side, a few scenarios")
    for name in ("report", "status"):
        x = sub.add_parser(name)
        x.add_argument("--night")
    rv = sub.add_parser("_review")
    rv.add_argument("--copy", required=True)
    rv.add_argument("--out", required=True)
    rv.add_argument("--stages", required=True)
    a = ap.parse_args(argv)
    if a.cmd == "run":
        raw = argv if argv is not None else sys.argv[1:]
        a.stages_given = "--stages" in raw
        a.copies_given = "--copies" in raw
        return cmd_run(a)
    if a.cmd == "report":
        print(build_report(night_id(a.night)))
        return 0
    if a.cmd == "status":
        return cmd_status(a)
    if a.cmd == "_review":
        return cmd_review(a)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
