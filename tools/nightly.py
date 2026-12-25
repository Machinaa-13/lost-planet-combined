#!/usr/bin/env python3
r"""Idle-time test runner (Nightly, 2026-11-29): main's whole test picture, run in the daytime gaps when Chris isn't
playing, in small resumable chunks, with a rolling report.

(The first plan was an overnight run; Chris can't leave the PC on at night, so it works in idle gaps instead. The tool
keeps its name.)

    python work\tools\nightly.py run [--copies 2] [--max-games 2] [--quiet-min 5] [--until HH:MM] [--no-wait]
                                     [--parts suite,retry,tours,review,audit] [--stages s223,s104,s111] [--reps 2]
                                     [--suite-only a,b | --suite-tags t] [--no-opt-in] [--commit SHA] [--new]
    python work\tools\nightly.py run --dry       short test: s223 only, one tour per side, a few scenarios, 1 LP2 + LP1
    python work\tools\nightly.py report [--cycle ID]    rebuild the cycle's report.md, latest.md, today's daily summary
    python work\tools\nightly.py status [--cycle ID]    what is done, what is left (+ the estimate)
The lead starts it after an install (detached, hidden, low priority): work\tools\nightly.ps1 (notes\nightly.md).

A CYCLE = every job once on one commit (main's tip when the cycle started). `run`:
  - resumes the current cycle (scratch\nightly\current.json) when main is still at its commit;
  - starts a new cycle when main moved (the old one keeps its partial report) or with --new;
  - says "nothing to do" when the cycle on main's tip is complete.
It then works until the cycle is complete (exit 0), and only while Chris's game\LP2 is NOT running:
  - checked every 10 s; the moment his game starts, our child tools are killed and our copies closed (LP2 by pid, LP1
    through lp1safe's STOP) - within ~10-15 s; the job that was running is not marked done and runs again later;
  - then it waits until his game has been closed for --quiet-min minutes (default 5) and carries on where it left off
    (--no-wait: exit 4 instead; `run` again resumes). The PC switched off = the same: the next `run` resumes.
Jobs (each ~3-15 min, one game per job; at most --max-games games at once, LP1 included; one start at a time):
  - scenario shards of the cycle's tree: every scenario incl. the opt-in long ones (cue tours audio_cues_*, walks,
    crash_warploop...), ~10 min of scenarios each (run.py --only ... --keep on the copy's running game)
  - stage tours, Retour style: compare.py --side ours per (run, stage), god only, the views files, the copy started
    fresh for each at the full look (1 / 1); and --side lp1 per (run, stage) on one LP1 copy (lp1door -> lp1safe)
  - matched views per stage: review.py's ours capture at 2560x720, full look, vs the LP1 reference shots
    (--lp1-views, default work\scratch\retour\review = the 11-08 LP1 shots) -> FLIP, D, flags
  - when the first pass is done: every scenario that FAILed / ERRORed once more on its own (passes then = FLAKY)
  - at the end (no game): audit.py on the cycle's tour runs, views and cue run (own --out, no notes summary)
After EVERY job: timeline.py + cues.py for any tour pair now complete, then the rolling report:
  work\scratch\nightly\<cycle>\report.md + nightly.json, work\scratch\nightly\latest.md (short) and
  work\scratch\nightly\daily\<date>.md (what ran today, game time, interruptions, failures found, cycle progress).
Against the previous complete cycle: new failures, fixed, flaky (this cycle and over the last cycles), audit counts and
their trend, top changes (views, scenario numbers, cue counts), crash / hang reports, focus problems, time per part.
work\STOP: stops between jobs (exit 3). A copy that comes to the front stops all further starts (exit 5).
Everything runs at BELOW_NORMAL priority without windows. Resumable: work\scratch\nightly\<cycle>\progress.json.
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
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nightlib as N  # noqa: E402

RUN_TREE = os.path.join(N.ROOT, "work-nightlyrun")
CURRENT = os.path.join(N.NIGHT_ROOT, "current.json")
DAILY = os.path.join(N.NIGHT_ROOT, "daily")
STAGES = ("s223", "s104", "s111")
FULL_LOOK = [("LP1Look", "FilterGamma", "1"), ("LP1Look", "FilterSaturation", "1")]
REVIEW_RES = "2560x720"
LP1_VIEWS_REF = os.path.join(N.SCRATCH, "retour", "review")
DEFAULT_EST = 60.0
CHUNK_S, CHUNK_N = 600.0, 10     # a scenario shard: ~10 min of scenarios
MAX_RETRIES = 40
FAILED = ("FAIL", "ERROR")
TOUR_EST, VIEWS_EST = 240.0, 200.0


def cycle_dir(cid):
    return os.path.join(N.NIGHT_ROOT, cid)


def run_name(cid):
    """Parity / Sound run folder prefix of a cycle: idle<yyyymmdd><sha7>[dry]."""
    return "idle" + re.sub(r"[^0-9a-z]", "", cid.lower())


def py():
    return sys.executable


def pick_cycle(a):
    """(cycle id, sha, why) or (None, sha, why) when there is nothing to do."""
    sha = N.ml.rev(N.WORK, a.commit) if a.commit else N.main_tip()
    if not sha:
        raise SystemExit("no commit %s" % (a.commit or "main"))
    if a.cycle:
        return a.cycle, None, "named"
    if a.dry:
        return "%s-%s-dry" % (datetime.date.today().isoformat(), sha[:7]), sha, "dry run"
    cur = N.read_json(CURRENT) or {}
    if cur.get("id") and cur.get("sha") == sha and not a.new:
        if cur.get("complete"):
            return None, sha, "the cycle on %s (%s) is complete" % (sha[:7], cur["id"])
        return cur["id"], sha, "resuming"
    cid = "%s-%s" % (datetime.date.today().isoformat(), sha[:7])
    n = 2
    while os.path.exists(cycle_dir(cid)) and a.new:
        cid = "%s-%s-%d" % (datetime.date.today().isoformat(), sha[:7], n)
        n += 1
    if cur.get("id") and cur.get("sha") != sha:
        return cid, sha, "main moved %s -> %s: new cycle (%s keeps its partial report)" % (
            cur.get("sha", "?")[:7], sha[:7], cur["id"])
    return cid, sha, "new cycle"


# ================================================================ a cycle
class Cycle:
    def __init__(self, a, cid, sha):
        self.a, self.id = a, cid
        self.dir = cycle_dir(cid)
        os.makedirs(self.dir, exist_ok=True)
        self.log = N.Log(os.path.join(self.dir, "nightly.log"))
        self.pfile = os.path.join(self.dir, "progress.json")
        self.lock = threading.RLock()
        self.rlock = threading.Lock()
        self.p = N.read_json(self.pfile) or {}
        if not self.p.get("sha"):
            self.p = {"cycle": cid, "sha": sha, "started": N.now(),
                      "subject": N.ml.git(N.WORK, "log", "-1", "--format=%s", sha).strip()[:200],
                      "opts": {k: v for k, v in vars(a).items() if k not in ("cmd",)}, "jobs": {}, "results": {},
                      "retries": {}, "interruptions": [], "times": {}, "crashes": [], "focus": [], "lp1_kills": [],
                      "sessions": []}
            self.save()
        else:   # the plan of the first start stays; this start's waiting / deadline options count
            keep = ("until", "no_wait", "quiet_min", "poll", "copy", "lp1")
            for k, v in self.p.get("opts", {}).items():
                if k not in keep and hasattr(a, k):
                    setattr(a, k, v)
        if not a.dry and not a.cycle:
            N.write_json(CURRENT, {"id": cid, "sha": self.p["sha"], "started": self.p["started"], "complete": False})
        self.copies, self.lp1 = [], None
        self.watch = None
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
        if info.get("done"):
            self.rolling()

    def add_time(self, part, secs):
        with self.lock:
            t = self.p.setdefault("times", {})
            t[part] = round(t.get(part, 0) + secs, 1)
            self.save()

    def rolling(self):
        """After every job: tour pairs that are complete get timeline / cues, then report.md, latest.md, daily."""
        with self.rlock:
            try:
                self.post_tours()
                build_report(self.id)
                build_daily()
            except Exception as e:  # noqa: BLE001 (a report problem never stops the tests)
                import traceback
                self.log("rolling report FAILED: %s\n%s" % (e, traceback.format_exc()))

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
        start = datetime.datetime.fromisoformat(self.session_start)
        dl = start.replace(hour=h, minute=m, second=0)
        if dl <= start:
            dl += datetime.timedelta(days=1)
        return datetime.datetime.now() >= dl

    # -- setup
    def setup(self):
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

    def reps(self):
        return "abcdefgh"[:max(1, int(self.a.reps))]

    def stages(self):
        return [s.strip() for s in self.a.stages.split(",") if s.strip()]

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
        chunks, cur, cur_s = [], [], 0.0
        for n in names:
            e = self.est.get(n, DEFAULT_EST)
            if e >= CHUNK_S * 0.6:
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
        self.log("suite: %d scenarios in %d shards, ~%.0f min of game time" % (
            len(names), len(chunks), self.p["suite_est_s"] / 60.0))

    def lp2_jobs(self):
        """[(priority, id, fn)] for the LP2 workers: the stage tours and views first, then the shards."""
        jobs = []
        parts = self.parts()
        if "tours" in parts:
            for rep in self.reps():
                for st in self.stages():
                    jid = "tour:ours:%s:%s" % (rep, st)
                    if not self.done(jid):
                        jobs.append((0, jid, lambda c, rep=rep, st=st: self.tour_ours(c, rep, st)))
        if "review" in parts:
            for st in self.stages():
                if not self.done("views:" + st):
                    jobs.append((1, "views:" + st, lambda c, st=st: self.review(c, st)))
        if "suite" in parts:
            for cid, ch in sorted(self.p["chunks"].items(), key=lambda kv: -kv[1]["est"]):
                if not self.done("suite:" + cid):
                    jobs.append((2, "suite:" + cid, lambda c, cid=cid: self.suite_chunk(c, cid)))
        return jobs

    def retry_jobs(self):
        if "retry" not in self.parts() or "suite" not in self.parts():
            return []
        if any(not self.done("suite:" + c) for c in self.p.get("chunks", {})):
            return []   # retries come after the whole first pass
        fails = [n for n, r in sorted(self.p.get("results", {}).items()) if r.get("verdict") in FAILED]
        return [(3, "retry:" + n, lambda c, n=n: self.suite_chunk(c, n, retry=True))
                for n in fails[:MAX_RETRIES] if not self.done("retry:" + n)]

    def lp1_jobs(self):
        if "tours" not in self.parts():
            return []
        return [("tour:lp1:%s:%s" % (r, s), r, s) for r in self.reps() for s in self.stages()
                if not self.done("tour:lp1:%s:%s" % (r, s))]

    def remaining_est(self):
        """Game seconds left: shards' estimates, tours, views, retries (rough)."""
        s = sum(ch["est"] for cid, ch in self.p.get("chunks", {}).items() if not self.done("suite:" + cid))
        if "tours" in self.parts():
            s += TOUR_EST * sum(1 for r in self.reps() for st in self.stages() for side in ("ours", "lp1")
                                if not self.done("tour:%s:%s:%s" % (side, r, st)))
        if "review" in self.parts():
            s += VIEWS_EST * sum(1 for st in self.stages() if not self.done("views:" + st))
        return s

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
                self.p.setdefault("focus", []).extend("%s %s: %s" % (N.now(), c.name, f) for f in c.focus)
                self.save()
            c.focus = []
            raise N.Interrupted("focus problem on %s" % c.name)

    def suite_chunk(self, c, cid, retry=False):
        names = self.p["chunks"][cid]["scen"] if not retry else [cid]
        jid = ("retry:" if retry else "suite:") + cid
        if c.looks:          # the last job left the copy at the full look: the suite runs with Chris's keys
            c.stop()
            c.looks = False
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
        if rc == 3:      # run.py: work\\STOP with scenarios left (the file may be gone again): the job isn't done
            raise N.Interrupted("work\\STOP")
        res = (N.read_json(jpath) or {}).get("results")
        hung = res is None
        if hung:   # timed out or died: what the log says finished, the rest as ERROR
            res = salvage(lpath, names, "shard timed out after %.0f s (hang?)" % dt if rc is None else
                          "run.py ended without its JSON (exit %s)" % rc)
            self.log("%s: %s %s: no JSON (%s): %d verdicts from the log" % (c.name, sub, cid, rc, sum(
                1 for r in res if not r.get("salvaged_missing"))))
            c.stop()   # a hung game: start it again for the next job
        if retry:   # into Pipeline's flakes.json too (gate.py --flakes)
            first = self.p.get("results", {}).get(cid, {})
            for r in res:
                N.record_flake(self.id, N.tree_of(self.p["sha"]), cid, {"verdict": first.get("verdict"),
                               "copy": first.get("copy")}, {"verdict": r["verdict"], "copy": c.name})
        with self.lock:
            store = self.p["retries" if retry else "results"]
            for r in res:
                r["copy"], r["chunk"], r["at"] = c.name, cid, N.now()
                store[r["scenario"].replace(".py", "")] = r
            self.save()
        self.note_crashes(c, jid)
        cnt = collections.Counter(r["verdict"] for r in res)
        self.add_time("retry" if retry else "suite", dt)
        self.mark(jid, done=N.now(), copy=c.name, seconds=round(dt), rc=rc, json=jpath, hung=hung, counts=dict(cnt))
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

    def run_dir(self, rep):
        return os.path.join(N.SCRATCH, "parity", "%s_%s" % (run_name(self.id), rep))

    def tour_ours(self, c, rep, st):
        jid = "tour:ours:%s:%s" % (rep, st)
        out = os.path.join(self.run_dir(rep), st)
        os.makedirs(out, exist_ok=True)
        t0 = time.time()
        dt = 0
        for attempt in (1, 2):
            if os.path.exists(os.path.join(out, "ours.json")):
                break
            self.check(jid)
            c.stop()           # Retour2: a freshly started copy for each tour (the hint bank keeps seen hints)
            self.ensure_up(c, look=True)
            c.looks = True
            self.log("%s: tour ours run %s %s (try %d)" % (c.name, rep, st, attempt))
            rc, dt = N.CHILDREN.run(self.compare_cmd(st, "ours", c.name, out), os.path.join(out, "ours.log"),
                                    timeout=1500, env=self.compare_env(), cwd=RUN_TREE)
            self.check(jid)
            self.note_crashes(c, jid)
        ok = os.path.exists(os.path.join(out, "ours.json"))
        self.add_time("tours (ours)", time.time() - t0)
        self.mark(jid, done=N.now(), copy=c.name, ok=ok, seconds=round(time.time() - t0))
        self.log("%s: tour ours %s %s: %s (%.0f s)" % (c.name, rep, st, "ok" if ok else "NO ours.json", dt))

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

    def review(self, c, st):
        jid = "views:" + st
        t0 = time.time()
        out = os.path.join(self.dir, "review")
        d = os.path.join(out, st)
        os.makedirs(d, exist_ok=True)
        lj = N.read_json(os.path.join(self.a.lp1_views, st, "lp1.json"))   # LP1 side: the reference shots
        if lj:
            for v, info in lj.get("views", {}).items():
                src = info.get("img")
                if src and os.path.exists(src):
                    dst = os.path.join(d, os.path.basename(src))
                    if not os.path.exists(dst):
                        shutil.copyfile(src, dst)
                    info["img"] = dst
            N.write_json(os.path.join(d, "lp1.json"), lj)
        else:
            self.log("views: no LP1 reference shots for %s in %s (ours only)" % (st, self.a.lp1_views))
        c.stop()
        c.restore_ini()
        c.set_ini(FULL_LOOK)
        c.looks = True
        cmd = [py(), os.path.abspath(__file__), "_review", "--copy", c.name, "--out", out, "--stages", st]
        self.log("%s: matched views %s (review.py ours side at %s, full look)" % (c.name, st, REVIEW_RES))
        rc, dt = N.CHILDREN.run(cmd, os.path.join(out, "review-%s.log" % st), timeout=1800,
                                env=dict(os.environ, LPC_AGENT=N.AGENT), cwd=RUN_TREE)
        self.check(jid)
        c.stop()
        c.restore_ini()
        self.note_crashes(c, jid)
        ok = os.path.exists(os.path.join(d, "metrics.json")) and os.path.exists(os.path.join(d, "ours.json"))
        tries = self.p.get("jobs", {}).get(jid, {}).get("tries", 0) + 1
        self.add_time("views", time.time() - t0)
        self.mark(jid, done=N.now() if ok or tries >= 2 else None, failed=not ok, copy=c.name, rc=rc,
                  seconds=round(dt), tries=tries)
        self.log("%s: matched views %s %s (%.0f s)" % (c.name, st, "done" if ok else "INCOMPLETE (rc %s)" % rc, dt))

    # -- LP1 work
    def tour_lp1(self, jid, rep, st):
        out = os.path.join(self.run_dir(rep), st)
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
            kills, _ = N.lp1safe_kills(self.lp1, n0)
            if kills:
                with self.lock:
                    self.p.setdefault("lp1_kills", []).extend("%s %s %s: %s" % (N.now(), rep, st, k) for k in kills)
                    self.save()
                self.log("%s: lp1safe: %s" % (self.lp1, "; ".join(kills)[:300]))
            N.lp1_stop(self.lp1)
            self.check(jid)
        ok = os.path.exists(os.path.join(out, "lp1.json"))
        self.add_time("tours (LP1)", time.time() - t0)
        self.mark(jid, done=N.now(), ok=ok, seconds=round(time.time() - t0))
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
    def interrupted(self):
        if self.watch is not None and self.watch.hit.is_set():
            return N.Interrupted("Chris's game started")
        if N.stop_requested():
            return N.Interrupted("work\\STOP")
        return None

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
            except Exception as e:  # noqa: BLE001 (one broken job must not end the cycle)
                why = self.interrupted()
                if why:
                    errors.append(why)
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
            why = self.interrupted()
            if why:
                errors.append(why)
            else:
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
        if lp1_jobs and self.lp1:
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
        extra = False
        while any(t.is_alive() for t in threads):
            time.sleep(2)
            # the LP1 copy is done: its game slot can take one more LP2 worker
            if lp1_jobs and lp1_done.is_set() and not extra and not q.empty() and not errors:
                extra = True
                spare = [c for c in self.copies if c not in active]
                if spare:
                    t = threading.Thread(target=self.worker, args=(spare[0], q, errors), daemon=True)
                    t.start()
                    threads.append(t)
                    active.append(spare[0])
                    self.log("LP1 tours done: %s joins the queue" % spare[0].name)
        if errors:
            raise errors[0]

    # -- without games
    def post_tours(self):
        """timeline.md + cues.md for every (run, stage) whose two sides exist and that has none yet; the first
        complete run's cues -> the Sound-style run scratch\\sound\\<run name>\\<stage>\\ (audit's --sound-run)."""
        if "tours" not in self.parts():
            return
        rn = run_name(self.id)
        for rep in self.reps():
            for st in self.stages():
                d = os.path.join(self.run_dir(rep), st)
                if not (os.path.exists(os.path.join(d, "lp1.json")) and os.path.exists(os.path.join(d, "ours.json"))):
                    continue
                if os.path.exists(os.path.join(d, "cues.md")):
                    continue
                t0 = time.time()
                for tool, args in (("timeline.py", ["--full", "--no-spawn", "--out", os.path.join(d, "timeline.md")]),
                                   ("cues.py", ["--out", os.path.join(d, "cues.md")])):
                    N.CHILDREN.run([py(), os.path.join(RUN_TREE, "lp1ref", tool), st, "--dir", d] + args,
                                   os.path.join(self.dir, "post.log"), timeout=600, cwd=RUN_TREE)
                snd = os.path.join(N.SCRATCH, "sound", rn, st)
                if not os.path.exists(os.path.join(snd, "cues.md")):
                    os.makedirs(snd, exist_ok=True)
                    for f in ("cues.md", "ours.json"):
                        if os.path.exists(os.path.join(d, f)):
                            shutil.copyfile(os.path.join(d, f), os.path.join(snd, f))
                self.add_time("post", time.time() - t0)

    def audit(self):
        if "audit" not in self.parts() or self.done("audit"):
            return
        t0 = time.time()
        rn = run_name(self.id)
        reps = [r for r in self.reps() if os.path.isdir(self.run_dir(r))]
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
        self.add_time("audit", time.time() - t0)
        self.mark("audit", done=N.now(), rc=rc, counts=counts, seconds=round(dt), out=out)
        self.log("audit: %s" % json.dumps(counts))

    # -- one session (until the cycle is complete or something interrupts; resumable)
    def session(self):
        a = self.a
        self.session_start = N.now()
        with self.lock:
            self.p.setdefault("sessions", []).append({"start": self.session_start})
            self.save()
        self.setup()
        self.check("setup")
        if "suite" in self.parts():
            self.plan_suite()
        for round_ in ("first pass", "retries"):
            jobs = self.lp2_jobs() if round_ == "first pass" else self.retry_jobs()
            lp1_jobs = self.lp1_jobs() if round_ == "first pass" else []
            if not jobs and not lp1_jobs:
                continue
            if lp1_jobs and not self.lp1:
                old = self.p.get("lp1")
                mine = old and N.CLAIMANT.lower() in (N.read_claim(old) or "").lower() and not N.copy_pids(old)
                self.lp1 = old if mine else N.claim_lp1(self.log, "idle tests %s" % self.id,
                                                        prefer=(a.lp1,) if a.lp1 else ("LP1k",))
                if not self.lp1:
                    self.log("no free LP1 copy: the LP1 tour sides wait for the next session")
                with self.lock:
                    self.p["lp1"] = self.lp1
                    self.save()
            lp1_on = bool(lp1_jobs and self.lp1)
            want = max(1, min(a.copies, a.max_games))
            n_lp2 = want if not lp1_on else max(1, min(a.copies, a.max_games - 1))
            if jobs and len(self.copies) < want:
                got = N.claim_copies(want - len(self.copies), self.log, "idle tests %s" % self.id,
                                     prefer=tuple(x for x in (a.copy or "").split(",") if x),
                                     exclude=tuple(c.name for c in self.copies))
                for c in got:
                    c.looks = False
                    if not c.install(self.build):
                        N.release_copy(c, self.log)
                        continue
                    self.copies.append(c)
                    with self.lock:
                        if c.name not in self.p.setdefault("copies_used", []):
                            self.p["copies_used"].append(c.name)
                        self.save()
                if not self.copies:
                    raise RuntimeError("no free LP2 test copy")
            t0 = time.time()
            self.log("%s: %s: %d LP2 job(s) on %d copy(ies) (%s), %d LP1 job(s) on %s; ~%.0f min of game time left" % (
                self.id, round_, len(jobs), min(n_lp2, len(self.copies)), ", ".join(c.name for c in self.copies),
                len(lp1_jobs) if lp1_on else 0, self.lp1 or "-", self.remaining_est() / 60.0))
            self.run_queue(jobs, n_lp2, lp1_jobs if lp1_on else [])
            self.add_time("games (wall)", time.time() - t0)
        self.close_games()
        if any(not self.done("tour:lp1:%s:%s" % (r, s)) for r in self.reps() for s in self.stages()) and \
                "tours" in self.parts():
            raise N.Interrupted("LP1 tour sides left (no free LP1 copy)")
        self.post_tours()
        self.audit()
        with self.lock:
            self.p["ended"] = N.now()
            self.p["complete"] = True
            self.save()
        if not a.dry and not a.cycle:
            N.write_json(CURRENT, {"id": self.id, "sha": self.p["sha"], "started": self.p["started"], "complete": True,
                                   "ended": self.p["ended"]})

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
            with self.lock:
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


# ================================================================ reports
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


def all_cycles():
    """[(started, id)] of every cycle folder with a progress.json, oldest first."""
    out = []
    for d in glob.glob(os.path.join(N.NIGHT_ROOT, "20??-??-??-*")):
        p = N.read_json(os.path.join(d, "progress.json"))
        if p and p.get("started"):
            out.append((p["started"], os.path.basename(d)))
    return sorted(out)


def previous_cycles(cid, n=7):
    """nightly.json of the complete cycles before this one, newest first (dry runs only compare with dry runs)."""
    me = N.read_json(os.path.join(cycle_dir(cid), "progress.json")) or {}
    dry = cid.endswith("-dry")
    out = []
    for started, other in reversed(all_cycles()):
        if other == cid or started >= me.get("started", "9") or other.endswith("-dry") != dry:
            continue
        j = N.read_json(os.path.join(cycle_dir(other), "nightly.json"))
        if j and j.get("complete"):
            out.append(j)
        if len(out) >= n:
            break
    return out


def cue_totals(run_dir, stage):
    """{side: {category: count}} for one tour run of a stage (cues.py's reduction)."""
    if os.path.join(RUN_TREE, "lp1ref") not in sys.path:
        sys.path.insert(0, os.path.join(RUN_TREE, "lp1ref"))
    try:
        import cues
    except Exception:  # noqa: BLE001
        return {}
    res = {}
    for side, fn in (("lp1", "norm_lp1"), ("ours", "norm_ours")):
        j = N.read_json(os.path.join(run_dir, stage, side + ".json"))
        if not j:
            continue
        try:
            norm = cues.stage_filter(getattr(cues, fn)(j.get("events", []), stage), stage)
            res[side] = dict(collections.Counter(x[1] for x in cues.collapse(norm) if x[1] not in ("tp", "load")))
        except Exception as e:  # noqa: BLE001
            res[side] = {"error": str(e)[:100]}
    return res


def view_flips(review_dir, stages):
    out = {}
    for st in stages:
        m = N.read_json(os.path.join(review_dir, st, "metrics.json"))
        if m:
            out[st] = {v: {"flip": (x.get("flip") or {}).get("mean"), "score": x.get("score"),
                           "flags": x.get("flags", [])} for v, x in m.get("views", {}).items()}
    return out


def progress_line(p, cid):
    jobs = p.get("jobs", {})
    opts = p.get("opts", {})
    stages = [s for s in (opts.get("stages") or ",".join(STAGES)).split(",") if s]
    reps = "abcdefgh"[:max(1, int(opts.get("reps") or 2))]
    parts = opts.get("parts") or "suite,retry,tours,review,audit"
    total = done = 0
    for c in p.get("chunks", {}):
        total += 1
        done += bool(jobs.get("suite:" + c, {}).get("done"))
    if "tours" in parts:
        for r in reps:
            for s in stages:
                for side in ("ours", "lp1"):
                    total += 1
                    done += bool(jobs.get("tour:%s:%s:%s" % (side, r, s), {}).get("done"))
    if "review" in parts:
        for s in stages:
            total += 1
            done += bool(jobs.get("views:" + s, {}).get("done"))
    return "%d of %d jobs done%s" % (done, total, ", complete" if p.get("complete") else "")


def build_report(cid):
    d = cycle_dir(cid)
    p = N.read_json(os.path.join(d, "progress.json"))
    if not p:
        raise SystemExit("no progress.json for cycle %s" % cid)
    opts = p.get("opts", {})
    stages = [s for s in (opts.get("stages") or ",".join(STAGES)).split(",") if s]
    reps = "abcdefgh"[:max(1, int(opts.get("reps") or 2))]
    fv = final_verdicts(p)
    prev = previous_cycles(cid)
    last = prev[0] if prev else None
    last_v = {k: v[0] for k, v in (last or {}).get("scenarios", {}).items()}
    rn = run_name(cid)
    views = view_flips(os.path.join(d, "review"), stages)
    cue_rep = next((r for r in reps if os.path.isdir(os.path.join(N.SCRATCH, "parity", "%s_%s" % (rn, r)))), reps[0])
    cues_now = {st: cue_totals(os.path.join(N.SCRATCH, "parity", "%s_%s" % (rn, cue_rep)), st) for st in stages}
    audit = p.get("jobs", {}).get("audit", {}).get("counts") or {}
    prog = progress_line(p, cid)
    summary = {
        "cycle": cid, "sha": p.get("sha"), "subject": p.get("subject"), "started": p.get("started"),
        "ended": p.get("ended"), "complete": bool(p.get("complete")), "times": p.get("times", {}),
        "scenarios": {n: [v, f, r, p["results"][n].get("seconds")] for n, (v, f, r) in fv.items()},
        "numbers": {n: r.get("numbers", {}) for n, r in p.get("results", {}).items() if r.get("numbers")},
        "audit": audit, "views": views, "cues": cues_now, "crashes": p.get("crashes", []), "focus": p.get("focus", []),
        "lp1_kills": p.get("lp1_kills", []), "interruptions": p.get("interruptions", []),
        "copies": p.get("copies_used", []), "progress": prog,
    }
    cnt = collections.Counter(v for v, _, _ in fv.values())
    bad_now = {n for n, (v, _, _) in fv.items() if v in FAILED}
    new_fail = sorted(n for n in bad_now if last and last_v.get(n) not in FAILED)
    fixed = sorted(n for n, v in last_v.items() if v in FAILED and n in fv and fv[n][0] not in FAILED)
    still = sorted(n for n in bad_now if last and last_v.get(n) in FAILED)
    flaky_now = sorted(n for n, (v, _, _) in fv.items() if v == "FLAKY")
    hist = collections.defaultdict(list)   # flaky over the cycles: pass <-> fail flips (+ flaky verdicts)
    for j in reversed(prev):
        for n, x in j.get("scenarios", {}).items():
            hist[n].append(x[0])
    for n, (v, _, _) in fv.items():
        hist[n].append(v)
    flips = {}
    for n, h in hist.items():
        s = ["F" if v in FAILED else ("K" if v == "FLAKY" else "P") for v in h]
        if sum(1 for x, y in zip(s, s[1:]) if x != y) + s.count("K") >= 2:
            flips[n] = "".join(s)
    summary["flaky_over_cycles"] = flips
    t = p.get("times", {})
    game_s = sum(v for k, v in t.items() if k not in ("games (wall)", "build", "post", "audit"))
    L = ["# Idle-time tests, cycle %s: main %s (%s)" % (cid, (p.get("sha") or "?")[:7], prog)]
    L.append("")
    L.append("%s. Started %s%s. Sessions %d, game time so far %.0f min. Copies %s." % (
        p.get("subject", ""), p.get("started"), ", complete %s" % p["ended"] if p.get("complete") else "",
        len(p.get("sessions", [])), game_s / 60.0, ", ".join(p.get("copies_used", [])) or "-"))
    if p.get("interruptions"):
        L.append("")
        L.append("Interruptions: " + "; ".join(p["interruptions"][-10:]))
    L.append("")
    L.append("## Scenarios so far: %s" % (", ".join("%s %d" % kv for kv in sorted(cnt.items())) or "none yet"))
    L.append("")
    if last:
        L.append("Against the previous complete cycle (%s, main %s):" % (last.get("cycle"), (last.get("sha") or "?")[:7]))
        L.append("- **new failures (%d)**: %s" % (len(new_fail), ", ".join(new_fail) or "none"))
        L.append("- fixed (%d): %s" % (len(fixed), ", ".join(fixed) or "none"))
        L.append("- still failing (%d): %s" % (len(still), ", ".join(still) or "none"))
    else:
        L.append("No complete cycle before this one: failing now (%d): %s" % (len(bad_now), ", ".join(sorted(bad_now)) or "none"))
    L.append("- flaky in this cycle (failed, then passed alone) (%d): %s" % (len(flaky_now), ", ".join(flaky_now) or "none"))
    if flips:
        L.append("- flaky over the cycles (P pass / F fail / K flaky, oldest first): " + ", ".join(
            "%s %s" % kv for kv in sorted(flips.items())))
    rows = [(n, v, f, r) for n, (v, f, r) in sorted(fv.items()) if v in FAILED + ("FLAKY", "XPASS")]
    if rows:
        L.append("")
        L.append("| scenario | verdict | first / alone | why (first failing check or error) |")
        L.append("|---|---|---|---|")
        for n, v, f, r in rows:
            res = p["results"][n]
            why = res.get("error") or next(("%s %s" % (c.get("name"), {k: c[k] for k in list(c)[2:4]})
                                            for c in res.get("checks", []) if not c.get("ok")), "")
            L.append("| %s | %s | %s / %s | %s |" % (n, v, f, r or "-", str(why).replace("|", "/")[:160]))
    L.append("")
    L.append("## Audit (GAP / REMAP / NOISE / UNVERIFIED, checklist MATCH)")
    L.append("")
    if audit.get("stages"):
        L.append("| cycle | main | GAP | REMAP | NOISE | UNVERIFIED | items | MATCH (flagged) |")
        L.append("|---|---|---|---|---|---|---|---|")
        for j in [summary] + prev[:6]:
            au = j.get("audit") or {}
            tt, cl = au.get("total") or {}, au.get("checklist") or {}
            if tt:
                L.append("| %s | %s | %s | %s | %s | %s | %s | %s (%s) |" % (
                    j["cycle"], (j.get("sha") or "?")[:7], tt.get("GAP"), tt.get("REMAP"), tt.get("NOISE"),
                    tt.get("UNVERIFIED"), tt.get("items"), cl.get("MATCH"), cl.get("flagged")))
        L.append("")
        L.append("Per stage: " + "; ".join("%s GAP %d / UNVERIFIED %d" % (s, x.get("GAP", 0), x.get("UNVERIFIED", 0))
                                           for s, x in sorted(audit["stages"].items())) +
                 ". Details: `%s`" % os.path.join(d, "audit", "checklist.md"))
    else:
        L.append("runs when the cycle's tours and views are done")
    L.append("")
    L.append("## Top changes since the previous complete cycle")
    L.append("")
    ch = top_changes(summary, last)
    L += ["- " + x for x in ch] if ch else ["- none measured" if last else "- (no earlier cycle to compare with)"]
    if views:
        L.append("")
        L.append("## Matched views (ours vs LP1, FLIP mean; highest review scores)")
        L.append("")
        for st, vs in views.items():
            fl = [x["flip"] for x in vs.values() if x.get("flip") is not None]
            worst = sorted(((x.get("score") or 0, v) for v, x in vs.items()), reverse=True)[:4]
            L.append("- %s: %d views, mean FLIP %s; %s; `%s`" % (
                st, len(vs), "%.3f" % (sum(fl) / len(fl)) if fl else "-",
                ", ".join("%s %.1f" % (v, s) for s, v in worst), os.path.join(d, "review", st)))
    if any(cues_now.values()):
        L.append("")
        L.append("## Tour cue counts (run %s_%s; LP1 / ours per category)" % (rn, cue_rep))
        L.append("")
        for st, sides in cues_now.items():
            if sides:
                cats = sorted(set(sides.get("lp1", {})) | set(sides.get("ours", {})))
                L.append("- %s: %s" % (st, ", ".join("%s %s / %s" % (k, sides.get("lp1", {}).get(k, "-"),
                                                                        sides.get("ours", {}).get(k, "-")) for k in cats)))
        L.append("")
        L.append("Timelines / cue diffs: `%s\\<stage>\\timeline.md`, `cues.md`" % os.path.join(
            N.SCRATCH, "parity", rn + "_<run>"))
    L.append("")
    L.append("## Crash / hang reports, focus, LP1 watchdog")
    L.append("")
    if p.get("crashes"):
        L += ["- %s `%s` during %s: %s" % (x["copy"], x["file"], x["where"], x["head"][:220]) for x in p["crashes"]]
    else:
        L.append("- no crash or hang report in our copies")
    L.append("- focus: " + ("; ".join(p["focus"]) if p.get("focus") else "no copy came to the front, all hidden"))
    L.append("- lp1safe: " + ("; ".join(p["lp1_kills"]) if p.get("lp1_kills") else "no kill"))
    hung = [j for j, x in p.get("jobs", {}).items() if x.get("hung")]
    if hung:
        L.append("- shards that ended without their JSON (timeout / game died): " + ", ".join(hung))
    gave_up = ["%s (%s)" % (j, x.get("last_error", "")[:80]) for j, x in p.get("jobs", {}).items() if x.get("failed")]
    if gave_up:
        L.append("- jobs given up: " + "; ".join(gave_up))
    L.append("")
    L.append("## Time")
    L.append("")
    L.append("Per part (game-copy seconds, summed over copies): %s." % (", ".join(
        "%s %.0f min" % (k, v / 60.0) for k, v in t.items()) or "-"))
    L.append("")
    L.append("Files: `%s` (progress.json, nightly.log, suite\\, retry\\, review\\, audit\\)." % d)
    with open(os.path.join(d, "report.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    N.write_json(os.path.join(d, "nightly.json"), summary)
    # latest.md: the short version, rolling
    S = ["# Idle-time tests: cycle %s, main %s: %s" % (cid, (p.get("sha") or "?")[:7], prog), ""]
    S.append("Updated %s. Scenarios so far: %s." % (N.now(), ", ".join("%s %d" % kv for kv in sorted(cnt.items())) or "none"))
    if last:
        S.append("- **new failures** (vs cycle %s): %s" % (last.get("cycle"), ", ".join(new_fail) or "none"))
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
        S.append("- last interruption: %s" % p["interruptions"][-1])
    S += ["", "Cycle report: `%s`; today: `%s`" % (os.path.join(d, "report.md"),
                                                    os.path.join(DAILY, datetime.date.today().isoformat() + ".md"))]
    if not cid.endswith("-dry") or (N.read_json(CURRENT) or {}).get("id") in (None, cid):   # a dry run never
        # overwrites the real cycle's latest.md
        with open(os.path.join(N.NIGHT_ROOT, "latest.md"), "w", encoding="utf-8") as f:
            f.write("\n".join(S) + "\n")
    return os.path.join(d, "report.md")


def build_daily(day=None):
    """work\\scratch\\nightly\\daily\\<date>.md: what ran that day over every cycle (jobs, game time, failures found,
    interruptions, crashes) and where the current cycle stands."""
    day = day or datetime.date.today().isoformat()
    L = ["# Idle-time tests on %s" % day, ""]
    total_s, njobs, fails, crashes, intr = 0, 0, [], [], []
    per = []
    for _, cid in all_cycles():
        p = N.read_json(os.path.join(cycle_dir(cid), "progress.json")) or {}
        jobs = [(j, x) for j, x in p.get("jobs", {}).items() if str(x.get("done") or "").startswith(day)]
        s = sum(x.get("seconds") or 0 for _, x in jobs)
        f = sorted(n for n, r in p.get("results", {}).items() if str(r.get("at", "")).startswith(day)
                   and r.get("verdict") in FAILED)
        c = [x for x in p.get("crashes", []) if str(x.get("at", "")).startswith(day)]
        i = [x for x in p.get("interruptions", []) if x.startswith(day)]
        if not (jobs or c or i):
            continue
        total_s += s
        njobs += len(jobs)
        fails += ["%s (%s)" % (n, cid) for n in f]
        crashes += ["%s %s (%s)" % (x["copy"], x["file"], cid) for x in c]
        intr += i
        kinds = collections.Counter(j.split(":")[0] for j, _ in jobs)
        per.append("- cycle %s (main %s, %s): %d job(s) today (%s), %.0f min of game time" % (
            cid, (p.get("sha") or "?")[:7], progress_line(p, cid), len(jobs),
            ", ".join("%s %d" % kv for kv in sorted(kinds.items())), s / 60.0))
    L.append("%d job(s), %.0f min of game time." % (njobs, total_s / 60.0))
    L.append("")
    L += per or ["- nothing ran"]
    L.append("")
    L.append("- failures found today: %s" % (", ".join(fails) or "none"))
    L.append("- crash / hang reports: %s" % (", ".join(crashes) or "none"))
    L.append("- interruptions (Chris's game, STOP, ...): %s" % ("; ".join(intr) or "none"))
    cur = N.read_json(CURRENT)
    if cur:
        p = N.read_json(os.path.join(cycle_dir(cur["id"]), "progress.json")) or {}
        L.append("")
        L.append("Current cycle %s: %s. Report: `%s`" % (cur["id"], progress_line(p, cur["id"]),
                                                       os.path.join(cycle_dir(cur["id"]), "report.md")))
    os.makedirs(DAILY, exist_ok=True)
    with open(os.path.join(DAILY, day + ".md"), "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")


def delta(a, b):
    if a is None or b is None:
        return ""
    return " (%+d)" % (a - b) if a != b else " (=)"


def top_changes(now, last, n=12):
    """The biggest measured moves since the last cycle: audit totals, views' FLIP, cue counts, scenario numbers."""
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
            out.append((3.0, "scenario %s took %.0f s (last cycle %.0f s)" % (sc, x[3], y[3])))
    out.sort(key=lambda t: -t[0])
    return [s for _, s in out[:n]]


def fmt(v):
    return ("%.3g" % v) if isinstance(v, float) else str(v)


# ================================================================ entry points
def cmd_run(a):
    if a.dry:
        a.stages = a.stages if a.stages_given else "s223"
        a.reps = 1
        a.copies = 1 if not a.copies_given else a.copies
        if not (a.suite_only or a.suite_tags):
            a.suite_only = "door_probe,move_run,post_tap,s111_chain,audio_cues_s223"
    N.low_priority()
    cid, sha, why = pick_cycle(a)
    if not cid:
        print("nightly.py: %s: nothing to do (--new runs it again)" % why)
        return 0
    cy = Cycle(a, cid, sha)
    cy.log("cycle %s on %s: %s" % (cid, cy.p["sha"][:7], why))
    watch = N.ChrisWatch(cy.log, every=a.poll)
    watch.on_hit.append(cy.emergency_close)
    watch.start()
    cy.watch = watch
    rc = 0
    try:
        while True:
            if N.chris_running():
                if a.no_wait:
                    cy.log("Chris's game\\LP2 runs: not starting (--no-wait)")
                    return 4
                if not wait_idle(cy, a):
                    return 4
            watch.hit.clear()
            try:
                cy.session()
                cy.log("cycle %s complete" % cid)
                break
            except N.Interrupted as e:
                why = str(e)
                cy.log("STOPPED: %s" % why)
                with cy.lock:
                    cy.p.setdefault("interruptions", []).append("%s %s" % (N.now(), why))
                    cy.save()
                cy.close_games()
                cy.rolling()
                if ("Chris" in why or "no free LP1" in why) and not a.no_wait and not cy.past_deadline():
                    if wait_idle(cy, a, lp1_retry="no free LP1" in why):
                        continue
                rc = 3 if "STOP" in why else 5 if "focus" in why else 4
                break
    finally:
        watch.quit.set()
        try:
            cy.close_games()
        except Exception as e:  # noqa: BLE001
            cy.log("close: %s" % e)
        cy.rolling()
        cy.log("report: %s; rolling: %s" % (os.path.join(cy.dir, "report.md"), os.path.join(N.NIGHT_ROOT, "latest.md")))
    return rc


def wait_idle(cy, a, lp1_retry=False):
    """Waits until Chris's game has been closed for --quiet-min minutes (checked every --poll s). False at the
    deadline or on work\\STOP. lp1_retry: no LP1 copy was free: try again in 15 min."""
    if lp1_retry:
        cy.log("waiting 15 min for a free LP1 copy")
        t = time.time()
        while time.time() - t < 900:
            if N.stop_requested() or cy.past_deadline():
                return False
            time.sleep(a.poll)
        return True
    cy.log("idle wait: Chris's game\\LP2 runs; carrying on once it has been closed for %d min" % a.quiet_min)
    quiet_since = None
    while True:
        if N.stop_requested() or (a.until and cy.past_deadline()):
            cy.log("idle wait ended: %s" % ("work\\STOP" if N.stop_requested() else "deadline"))
            return False
        if N.chris_running():
            quiet_since = None
        elif quiet_since is None:
            quiet_since = time.time()
        elif time.time() - quiet_since >= a.quiet_min * 60:
            cy.log("Chris's game closed for %d min: carrying on" % a.quiet_min)
            return True
        time.sleep(a.poll)


def cmd_review(a):
    """Internal (a child of `run`): review.py's ours capture + analysis of one stage into --out, our copy booted by
    review's own OursSide (start_copy -Guard, off-screen) inside the start lock."""
    N.low_priority()
    sys.path[:0] = [os.path.join(RUN_TREE, "lp1ref"), os.path.join(RUN_TREE, "merge"), os.path.join(RUN_TREE, "door")]
    os.environ["LPC_AGENT"] = N.AGENT
    import review as R
    R.AGENT = N.AGENT
    R.OUTROOT = a.out

    class Ours(R.OursSide):
        def boot(self):
            with N.start_lock("LP2 %s (views)" % self.copy):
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
    cid = a.cycle or (N.read_json(CURRENT) or {}).get("id")
    p = N.read_json(os.path.join(cycle_dir(cid), "progress.json")) if cid else None
    if not p:
        print("no cycle yet" if not cid else "no cycle %s" % cid)
        return 1
    print("cycle %s on %s (%s): %s" % (cid, p.get("sha", "?")[:7], p.get("subject", "")[:80], progress_line(p, cid)))
    jobs = p.get("jobs", {})
    left = [c for c in p.get("chunks", {}) if not jobs.get("suite:" + c, {}).get("done")]
    print("started %s; sessions %d; scenario results %d, retries %d; shards left %d" % (
        p.get("started"), len(p.get("sessions", [])), len(p.get("results", {})), len(p.get("retries", {})), len(left)))
    print("interruptions: %s" % ("; ".join(p.get("interruptions", [])[-5:]) or "none"))
    print("latest: %s" % os.path.join(N.NIGHT_ROOT, "latest.md"))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--cycle", help="work on this cycle id (default: the current one, or a new one when main moved)")
    r.add_argument("--new", action="store_true", help="a new cycle even if the current one is on main's tip")
    r.add_argument("--commit", help="test this commit instead of main's tip")
    r.add_argument("--copies", type=int, default=2, help="LP2 test copies (default 2)")
    r.add_argument("--copy", default="", help="preferred copies, comma list (pool.py still checks they're free)")
    r.add_argument("--lp1", default="", help="preferred LP1 copy (default LP1k)")
    r.add_argument("--max-games", type=int, default=2, help="games running at once, LP1 included (default 2)")
    r.add_argument("--parts", default="suite,retry,tours,review,audit")
    r.add_argument("--stages", default=",".join(STAGES))
    r.add_argument("--reps", type=int, default=2, help="tour runs per stage and side (default 2)")
    r.add_argument("--suite-only", help="comma list of scenarios (name_ = prefix)")
    r.add_argument("--suite-tags", help="comma list of tags")
    r.add_argument("--no-opt-in", action="store_true", help="leave the opt-in long scenarios out")
    r.add_argument("--lp1-views", default=LP1_VIEWS_REF, help="LP1 reference shots for the matched views")
    r.add_argument("--no-wait", action="store_true", help="when Chris's game runs: exit (4) instead of waiting")
    r.add_argument("--quiet-min", type=int, default=5, help="minutes his game must be closed before carrying on")
    r.add_argument("--until", help="HH:MM: no new jobs after this time (the report is written)")
    r.add_argument("--poll", type=float, default=10.0, help="seconds between Chris checks (default 10)")
    r.add_argument("--dry", action="store_true", help="short test: s223, one run per side, a few scenarios")
    for name in ("report", "status"):
        x = sub.add_parser(name)
        x.add_argument("--cycle")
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
        cid = a.cycle or (N.read_json(CURRENT) or {}).get("id")
        if not cid:
            raise SystemExit("no cycle")
        print(build_report(cid))
        build_daily()
        return 0
    if a.cmd == "status":
        return cmd_status(a)
    if a.cmd == "_review":
        return cmd_review(a)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
