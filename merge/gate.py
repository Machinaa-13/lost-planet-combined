"""The whole merge check for one teammate (Merge, 2026-11-06; branch flow: Branch, 2026-11-08). Never commits to
main, never installs into game\\LP2.

Branch flow (one worktree + branch per teammate, merge\\team.ps1; the default when team/<name> exists):
  python work\\merge\\gate.py Stride3                 (= --branch team/stride3)
  python work\\merge\\gate.py --branch team/stride3 [--base main] [--no-smoke] [--hud] [--scenarios quick] ...
  1. the gate worktree (work\\scratch\\merge\\wt) reset to main's tip, MinHook sources copied in, then
     git merge --no-ff team/<name>. A merge conflict -> NOT READY with the files listed (exit 2; the teammate runs
     team.ps1 update -Name <Name>, resolves on the branch, gates again). The merge commit is kept as refs/gate/<name>.
  2. hooks.py --diff against main's tip (what the branch adds), plus its new hook addresses against the main
     checkout's uncommitted edits (old-flow teammates; CONFLICT) and the other unmerged team/* branches (WARN)
  3. build default + split, 4. smoke on LP2p (never while Chris's game\\LP2 runs), optional --hud / --scenarios
  5. READY -> the lead's one command: git -C work merge --ff-only <gate merge commit> (also in gate\\<Name>\\merge.ps1),
     or what blocks it (main checkout not on main, main moved, uncommitted edits in files the merge changes)

Mark flow (old: teammates' uncommitted edits in the shared work\\, lines marked '// <Name> 2026-11-0x'):
  python work\\merge\\gate.py Stride2 --marks [--split] [--strict] [--assign file:line=Name ...] [--copy LP2p]
                                     [--no-smoke] [--smoke-split] [--stops "lp1 223,dev"] [--wt <worktree>]
  (--marks is implied when there is no team/<name> branch.) Names: only the brief's teammates table + the shared
  notes' <Name>.md files; unknown '<Word> date' marks are listed loudly, never made owners.
  1. my worktree (default work\\scratch\\merge\\wt) reset to the main checkout's HEAD, MinHook sources copied in
  2. owners.py --stage <Name> into it (only that teammate's hunks; stops on a mixed hunk unless --split cuts it)
  3. hooks.py --diff in the worktree: hooks / patches the teammate adds and any conflict they bring
  4. build default + split (work\\scratch\\merge\\gate\\<Name>\\build, \\split)
  5. smoke.py on the test copy (default LP2p) with the default build (--smoke-split: the split build too)
  6. summary + the exact commands for the lead to commit just these hunks from the main checkout
     (git hash-object -w + git update-index --cacheinfo + git commit, the lead's usual way: the other teammates'
     edits stay in the working tree), also written to gate\\<Name>\\commit.ps1
Exit code: 0 ready, 1 something failed (see the summary), 2 stopped before building (staging / merge conflict),
3 STOP file.

Merge trains + queue (Train, 2026-11-24; train.py, notes\\merge.md "Merge trains"):
  python work\\merge\\gate.py <Name> --queue [--scenarios TAGS]   teammate: ask for the next train (no lock, instant)
  python work\\merge\\gate.py --queue-list                         the queue, the running train, the last result
  python work\\merge\\gate.py --train [Name ...] [--no-smoke] ...  lead: many branches, one lock / build / smoke,
                                                                  bisect on a failure, ONE --ff-only command
  A single run waiting for the lock says so when a running train already holds its branch (--skip-if-in-train:
  exit 0 then). --parallel-builds: a single run builds default + split at once with cl /MP (~22 s instead of ~210 s).
  --scenarios runs the suite of the merge result (staged in <project>\\work-gatescen), not main's.

Pipeline 2026-11-29 (notes\\merge-and-install.md):
  gate.py <Name> --queue --manual "python lp1-port/env_mod.py --stage s111 --area aArea_1_08"   an install-only step
  gate.py --train [--shards 3] [--shard-copies LP2q] [--no-retry]   smoke + scenarios split over 3 copies at once;
      a failed scenario runs once more on a fresh copy (pass = flake, not counted); the bisect runs only the failing
      stops / scenarios and never repeats one already known for that tree
  gate.py --flakes                                                  the flaky scenarios
  python work\\merge\\install.py [--dry-run]                         the lead's one-command install into game\\LP2

Pipeline2 2026-12-02 (notes\\tools\\):
  gate.py <Name> --queue      also prints the overlaps of the branch with the other unmerged team branches (git conflict,
                              same hook address, same lines, same file: merge\\overlap.py --branch <Name>), and checks
                              its --data / --manual commands (script in the branch, --out)
  --train                     runs the members' --manual steps too (merge\\steps.py: clean checkout, sandbox, install
                              order); its smoke copies wait for / hold copy slots (gamecopy\\pool.py slot)
"""
import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402
import owners  # noqa: E402
import hooks  # noqa: E402

DEFAULT_WT = os.path.join(ml.SCRATCH, "wt")
# Capcom formats and our build outputs: never in git (CLAUDE.md). A branch that adds one is NOT READY.
FORBIDDEN_EXT = (".arc", ".exe", ".dll", ".pdb", ".gpr", ".tex", ".mod", ".lmt", ".sbc", ".hkx", ".xfs", ".mrl",
                 ".efl", ".xwb", ".xsb", ".xgs", ".sngw", ".wmv", ".bik", ".lib", ".obj", ".exp", ".ilk")
BIG_FILE = 5 * 1024 * 1024


def ensure_wt(wt, target=None):
    if not os.path.isdir(wt):
        ml.git(ml.WORK, "worktree", "add", "--detach", wt, target or "HEAD")
    ml.reset_worktree(wt, target)
    ml.prepare_worktree(wt)
    return ml.head_commit(wt)


def commit_commands(name, wt, paths, summary, head, snap):
    """The lead's commit: the staged versions of exactly these files into the main index, then commit. The staged
    files are snapshotted under snap (the worktree is reset by the next gate run)."""
    import shutil
    lines = ["# %s: commit only %s's hunks (staged by work\\merge\\gate.py %s)" % (
        datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), name, name),
        "$w = \"%s\"" % ml.WORK,
        "if ((git -C $w rev-parse HEAD) -ne \"%s\") { throw \"HEAD moved since the gate run: run gate.py again\" }" % head,
        "if (git -C $w diff --cached --name-only) { throw \"the main index already has staged changes\" }"]
    for p in paths:
        src = os.path.normpath(os.path.join(wt, p))
        if os.path.exists(src):
            dst = os.path.normpath(os.path.join(snap, p))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            src = dst
            mode = "100644"
            st = ml.git(ml.WORK, "ls-files", "-s", "--", p).split()
            if st:
                mode = st[0]
            lines.append("git -C $w update-index --add --cacheinfo \"%s,$(git -C $w hash-object -w -- \"%s\"),%s\"" % (
                mode, src, p))
        else:
            lines.append("git -C $w update-index --force-remove -- \"%s\"" % p)
    msg = "%s: <what it does> (%s)\n\n%s\n\nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" % (
        name, name, summary)
    lines.append("git -C $w commit -m @'\n%s\n'@" % msg)
    lines.append("git -C $w diff HEAD --stat   # what's left: the other teammates' edits")
    return "\n".join(lines)


# ---------------------------------------------------------------- checks shared by both flows
class Run:
    def __init__(self, a, name):
        self.a, self.name, self.t0 = a, name, time.time()
        self.out = os.path.join(ml.SCRATCH, "gate", name)
        os.makedirs(self.out, exist_ok=True)
        self.res = {"name": name, "started": datetime.datetime.now().isoformat(timespec="seconds"), "steps": {}}
        self.verdict = []
        self.warns = []

    def save(self):
        self.res["seconds"] = round(time.time() - self.t0, 1)
        with open(os.path.join(self.out, "gate.json"), "w", encoding="utf-8") as f:
            json.dump(self.res, f, indent=1, default=str)

    def step(self, title):
        ml.check_stop(title)
        print("\n==== %s" % title, flush=True)


def branch_hook_clashes(new_sites, skip_branch, base):
    """New hook addresses of this run against the other unmerged team/* branches (what each adds over base)."""
    fmap = ml.FunctionMap(ml.WORK)
    paths = [hooks.SRC, "dll/build.bat"]
    mine = {}
    for s in new_sites:
        if s["kind"] == "hook" and s["address"] is not None:
            mine.setdefault(s["address"], []).append(s)
    if not mine:
        return []
    base_sigs = None
    out = []
    skip = set(skip_branch) if isinstance(skip_branch, (set, list, tuple)) else {skip_branch}  # a train: all members
    for br, tip in ml.team_branches():
        if br in skip:
            continue
        if ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (base, tip)).strip() == "0":
            continue  # nothing main doesn't have
        if base_sigs is None:
            base_sigs = {hooks.site_sig(b) for b in hooks.scan(ml.head_files(ml.WORK, paths, base), fmap)}
        for s in hooks.scan(ml.head_files(ml.WORK, paths, tip), fmap):
            if s["kind"] in ("hook", "rebuild") and s["address"] in mine and hooks.site_sig(s) not in base_sigs:
                for m in mine[s["address"]]:
                    out.append("0x%08X: %s:%d (%s) is also hooked on %s (not merged yet) at %s:%d" % (
                        s["address"], m["file"], m["line"], m["owner"], br, s["file"], s["line"]))
    return out


def clash_with_main(new_sites, name):
    """The new hook addresses against everything else in the main checkout (old-flow teammates' uncommitted hooks)."""
    if not any(s["kind"] == "hook" and s["address"] is not None for s in new_sites):
        return []
    main_sites = hooks.run(ml.WORK)["sites"]
    clash = []
    for s in new_sites:
        if s["kind"] != "hook" or s["address"] is None:
            continue
        for m in main_sites:
            if m["kind"] in ("hook", "rebuild") and m["address"] == s["address"] and m["file"] != s["file"]:
                clash.append("0x%08X: %s:%d (%s) also hooked at %s:%d (%s, main checkout)" % (
                    s["address"], s["file"], s["line"], name or s.get("owner"), m["file"], m["line"], m["owner"]))
    return clash


def regress_lines(a, commit, label):
    """--regress (Nightly 2026-11-29): the post-merge regression check, run by merge.ps1 right after its fast-forward
    (a failed fast-forward throws first, so it never checks a main that didn't move)."""
    if not getattr(a, "regress", False):
        return []
    tool = os.path.join(ml.WORK, "tools", "regress.py")
    return ["# post-merge regression check (~10 min, one test copy, vs the accepted baseline; report: "
            "work\\scratch\\regress\\latest.md; exit 1 = something got worse)",
            "python \"%s\" check --commit %s --label %s --wait" % (tool, commit, re.sub(r"[^\w.-]", "_", label))]


def chris_playing():
    """Chris's copy game\\LP2 running: no smoke (lead 2026-11-06: a gate smoke while he played slowed his game)."""
    try:
        import smoke
        return smoke.copy_pids("LP2")
    except Exception:
        return []


def checks(r, wt, hr, skip_branch=None, base=None):
    """Steps after staging / merging: hook report, clashes, builds, smoke. Returns (nconf, clash, builds, smokes)."""
    a, name = r.a, r.name
    nconf = hooks.print_report(hr)
    r.res["steps"]["hooks"] = {"conflicts": nconf, "flags": hr["flags"],
                               "new_sites": [hooks.site_ref(s) for s in hr["new_sites"]],
                               "changed_sites": [hooks.site_ref(s) for s in hr["changed_sites"]],
                               "removed_sites": hr["removed_sites"]}
    clash = clash_with_main(hr["new_sites"], name)
    r.res["steps"]["hooks"]["clash_with_main"] = clash
    for c in clash:
        print("  CONFLICT (with the main checkout) " + c)
    try:
        bclash = branch_hook_clashes(hr["new_sites"], skip_branch, base or ml.rev(ml.WORK, ml.MAIN_BRANCH))
    except Exception as e:  # never let the courtesy check break the gate
        bclash = ["(branch check failed: %s)" % e]
    r.res["steps"]["hooks"]["clash_with_branches"] = bclash
    for c in bclash:
        print("  WARN (another teammate's branch) " + c)
    if bclash:
        r.warns.append("%d hook address(es) also hooked on another unmerged branch" % len(bclash))
    if nconf or clash:
        r.verdict.append("hook conflict")
    r.save()
    builds = {}
    if getattr(a, "parallel_builds", False):  # Train 2026-11-24: opt-in for single runs (measured in notes\merge.md)
        r.step("build default + split (in parallel, cl /MP)")
        outs = {k: os.path.join(r.out, k) for k in ("default", "split")}
        both, wall = ml.build_both(wt, outs, parallel=True, mp=True)
        print("builds in parallel: %d s wall" % wall)
        r.res["build_wall_s"] = round(wall)
        for kind in ("default", "split"):
            ok, dt, tail = both[kind]
            builds[kind] = {"ok": ok, "seconds": round(dt), "dir": outs[kind], "tail": tail}
            print("%s build: %s in %d s%s" % (kind, "ok" if ok else "FAILED", dt, ("\n" + tail) if not ok else ""))
            if not ok:
                r.verdict.append("%s build failed" % kind)
    else:
        for split in (False, True):
            kind = "split" if split else "default"
            r.step("build %s" % kind)
            bdir = os.path.join(r.out, kind)
            ok, dt, tail = ml.build(wt, bdir, split, log=bdir + ".log")
            builds[kind] = {"ok": ok, "seconds": round(dt), "dir": bdir, "tail": tail}
            print("%s build: %s in %d s%s" % (kind, "ok" if ok else "FAILED", dt, ("\n" + tail) if not ok else ""))
            if not ok:
                r.verdict.append("%s build failed" % kind)
    r.res["steps"]["build"] = builds
    r.save()
    smokes = {}
    if not a.no_smoke:
        pids = chris_playing()
        if pids:
            print("\nsmoke NOT run: Chris's game\\LP2 is running (pid %s). Re-run the gate when it's closed "
                  "(or --no-smoke for a build-only check)." % pids)
            r.verdict.append("smoke not run (game\\LP2 running)")
            r.res["steps"]["smoke"] = {"skipped": "game\\LP2 running", "pids": pids}
            return nconf, clash, builds, smokes
        import smoke
        for kind in (["default", "split"] if a.smoke_split else ["default"]):
            if not builds[kind]["ok"]:
                continue
            r.step("smoke.py %s with the %s build" % (a.copy, kind))
            sm = smoke.Smoke(a.copy, builds[kind]["dir"], True, a.stops or smoke.DEFAULT_STOPS)
            sm.scenarios = a.scenarios
            sm.scenario_tree = wt  # the merge result's scenarios, not main's (Train 2026-11-24, Cine2's gate21)
            if a.scenarios and "auto" in a.scenarios.split(","):   # Turbo 2026-11-29: depmap's pick for the diff
                sys.path.insert(0, os.path.join(os.path.dirname(ml.HERE), "scenarios"))
                import depmap
                dm = depmap.DepMap(wt)
                files, hunks = depmap.changed_files(wt, ml.MAIN_BRANCH, "HEAD")
                tagged = [t for t in a.scenarios.split(",") if t and t != "auto"]
                sel = dm.select(files, hunks, a.auto_budget)
                sm.scenario_files = depmap.ordered(dm, sel)
                if tagged:
                    sm.scenario_files += [b for b in sorted(dm.tok) if b not in sm.scenario_files and re.search(
                        r"^TAGS\s*=.*[\"'](%s)[\"']" % "|".join(map(re.escape, tagged)), dm.scen[b]["text"], re.M)]
                sm.scenarios = "auto"
                print("scenarios auto: %d changed file(s) -> %d scenario(s), ~%d s; %d deferred to the nightly run" % (
                    sel["changed"], len(sm.scenario_files), sel["estimate_s"], len(sel["deferred"])))
            rc = sm.run()
            sm.res["events"] = sm.events
            jp = os.path.join(r.out, "smoke-%s.json" % kind)
            with open(jp, "w", encoding="utf-8") as f:
                json.dump(sm.res, f, indent=1)
            print(sm.summary())
            smokes[kind] = {"rc": rc, "verdict": sm.res["verdict"], "json": jp, "summary": sm.summary()}
            if rc != 0:
                r.verdict.append("smoke %s %s" % (kind, sm.res["verdict"]))
        if a.hud and builds["default"]["ok"]:
            r.step("smoke.py %s --hud (HUD / menu screenshots at %s)" % (a.copy, smoke.HUD_RES))
            sm = smoke.Smoke(a.copy, builds["default"]["dir"], True)
            rc = sm.hud_run(smoke.HUD_RES)
            sm.res["events"] = sm.events
            jp = os.path.join(r.out, "hud.json")
            with open(jp, "w", encoding="utf-8") as f:
                json.dump(sm.res, f, indent=1)
            print(sm.hud_summary())
            smokes["hud"] = {"rc": rc, "verdict": sm.res["verdict"], "json": jp, "summary": sm.hud_summary()}
            if rc != 0:
                r.verdict.append("hud check %s" % sm.res["verdict"])
    r.res["steps"]["smoke"] = smokes
    return nconf, clash, builds, smokes


def summary_line(r, what, base, hr, nconf, clash, builds, smokes):
    return "Merge gate: %s at %s; hooks: %d new, %d conflicts; builds: %s; smoke %s: %s" % (
        what, base[:7], len(hr["new_sites"]), nconf + len(clash),
        ", ".join("%s %s" % (k, "ok" if v["ok"] else "FAILED") for k, v in builds.items()), r.a.copy,
        ", ".join("%s %s" % (k, v["verdict"]) for k, v in smokes.items()) or "not run")


# ---------------------------------------------------------------- branch flow (Branch 2026-11-08)
def branch_gate(a):
    branch = a.branch or ml.team_branch(a.name)
    if not branch.startswith(ml.TEAM_PREFIX):
        branch = ml.TEAM_PREFIX + branch
    name = a.name or branch[len(ml.TEAM_PREFIX):]
    r = Run(a, name)
    res = r.res
    res.update(flow="branch", branch=branch)

    def stop(verdict, code):
        res["verdict"] = verdict
        r.save()
        print("\n==== %s: %s" % (name, verdict))
        sys.exit(code)

    r.step("1. gate worktree at %s + git merge --no-ff %s" % (a.base, branch))
    tip = ml.rev(ml.WORK, "refs/heads/" + branch)
    base = ml.rev(ml.WORK, a.base)
    if not tip:
        stop("STOPPED: no branch %s (merge\\team.ps1 list)" % branch, 2)
    if not base:
        stop("STOPPED: base %s not found" % a.base, 2)
    ahead = int(ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (base, tip)).strip())
    behind = int(ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (tip, base)).strip())
    subjects = [l for l in ml.git(ml.WORK, "log", "--reverse", "--format=%h %s", "%s..%s" % (base, tip)).splitlines() if l]
    res.update(base=base, tip=tip, ahead=ahead, behind=behind, commits=subjects)
    print("%s at %s: %d commit(s) not in %s (%s), %d of %s's not in the branch" % (
        branch, tip[:7], ahead, a.base, base[:7], behind, a.base))
    for s in subjects:
        print("  " + s)
    if ahead == 0:
        stop("NOTHING TO MERGE: %s has no commit that %s doesn't have" % (branch, a.base), 2)
    wtc = ensure_wt(a.wt, base)
    print("%s at %s" % (a.wt, wtc[:7]))
    msg = "Merge %s (%s): %d commit(s)\n\n%s\n\nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" % (
        branch, name, ahead, "\n".join("- " + s.split(" ", 1)[1][:200] for s in subjects))
    rc, out, err = ml.git_rc(a.wt, "merge", "--no-ff", "--no-edit", "-m", msg, tip)
    if rc != 0:
        conflicts = [l for l in ml.git(a.wt, "diff", "--name-only", "--diff-filter=U").splitlines() if l]
        print((out + err).strip())
        ml.git_rc(a.wt, "merge", "--abort")
        res["steps"]["merge"] = {"rc": rc, "conflicts": conflicts, "output": (out + err).strip()[-3000:]}
        print("\nmerge CONFLICT in %d file(s):" % len(conflicts))
        for c in conflicts:
            print("  " + c)
        print("The teammate: powershell -ExecutionPolicy Bypass -File \"%s\" update -Name %s%s   (merges %s into the "
              "branch;\nresolve those files there, commit), then gate again." % (
                  os.path.join(ml.WORK, "merge", "team.ps1"), name,
                  "" if a.base == ml.MAIN_BRANCH else " -Base " + a.base, a.base))
        stop("NOT READY: merge conflict in %s" % (", ".join(conflicts) or "(see the git output)"), 2)
    merge = ml.head_commit(a.wt)
    ml.git(ml.WORK, "update-ref", "refs/gate/" + name.lower(), merge)   # keeps the commit for the lead's ff-only
    changed = []
    for l in ml.git(ml.WORK, "diff", "--name-status", "--no-renames", base, merge).splitlines():
        st, p = l.split("\t", 1)
        changed.append((st, p))
    res["steps"]["merge"] = {"rc": 0, "merge": merge, "files": ["%s %s" % c for c in changed]}
    print("merged: %s (refs/gate/%s), %d file(s) changed against %s" % (merge[:7], name.lower(), len(changed), a.base))
    for st, p in changed:
        print("  %s %s" % (st, p))
    bad = []
    for st, p in changed:
        if st == "D":
            continue
        if p.lower().endswith(FORBIDDEN_EXT):
            bad.append("%s (file type that never goes into git)" % p)
            continue
        size = int(ml.git(ml.WORK, "cat-file", "-s", "%s:%s" % (merge, p)).strip() or 0)
        if size > BIG_FILE:
            r.warns.append("%s is %.1f MB (game data? generated dump?)" % (p, size / 1048576.0))
    if bad:
        for b in bad:
            print("  FORBIDDEN " + b)
        r.verdict.append("forbidden file(s): " + ", ".join(bad))
    for w_ in r.warns:
        print("  WARN " + w_)
    r.save()

    r.step("2. hooks.py --diff against %s (what %s adds)" % (a.base, branch))
    hr = hooks.run(a.wt, diff=True, base=base, owner=name)
    nconf, clash, builds, smokes = checks(r, a.wt, hr, skip_branch=branch, base=base)

    ok = not r.verdict
    res["verdict"] = "READY" if ok else "NOT READY: " + ", ".join(r.verdict)
    res["warnings"] = r.warns
    summary = summary_line(r, "%s (%d commits, %d files)" % (branch, ahead, len(changed)), base, hr, nconf, clash,
                           builds, smokes)
    # the lead's step: fast-forward main to the gate's merge commit
    blockers = []
    head_ref = ml.git_rc(ml.WORK, "symbolic-ref", "--short", "-q", "HEAD")[1].strip()
    main_tip = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
    if head_ref != ml.MAIN_BRANCH:
        blockers.append("the main checkout is on '%s', not %s" % (head_ref or "a detached HEAD", ml.MAIN_BRANCH))
    if main_tip != base:
        if ml.git_rc(ml.WORK, "merge-base", "--is-ancestor", main_tip, merge)[0] != 0:
            blockers.append("%s is at %s now, the gate merged onto %s (%s): run the gate again" % (
                ml.MAIN_BRANCH, (main_tip or "?")[:7], a.base, base[:7]))
    touched = {p for _, p in changed}
    dirty = []
    for l in ml.git(ml.WORK, "status", "--porcelain", "--untracked-files=all", "--no-renames").splitlines():
        p = l[3:].strip().strip('"')
        if p in touched:
            dirty.append("%s %s" % (l[:2].strip(), p))
    if dirty:
        blockers.append("uncommitted edits in the main checkout in file(s) this merge changes (git would refuse): " +
                        ", ".join(dirty))
    res["ff_blockers"] = blockers
    cmds = "\n".join([
        "# %s: merge %s (%s) into %s: fast-forward to the gate's merge commit (work\\merge\\gate.py %s)" % (
            datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), branch, name, ml.MAIN_BRANCH, name),
        "$w = \"%s\"" % ml.WORK,
        "if ((git -C $w symbolic-ref --short HEAD) -ne \"%s\") { throw \"the main checkout isn't on %s\" }" % (
            ml.MAIN_BRANCH, ml.MAIN_BRANCH),
        "if ((git -C $w rev-parse %s) -ne \"%s\") { throw \"%s moved since the gate run: run gate.py %s again\" }" % (
            ml.MAIN_BRANCH, base, ml.MAIN_BRANCH, name),
        "git -C $w merge --ff-only %s" % merge,
        "git -C $w log --oneline -%d" % min(ahead + 1, 8)] + regress_lines(a, merge, name))
    mp = os.path.join(r.out, "merge.ps1")
    with open(mp, "w", encoding="utf-8") as f:
        f.write(cmds + "\n")
    res["merge_ps1"] = mp
    res["merge"] = merge
    r.save()
    print("\n==== %s: %s (%.0f s)" % (name, res["verdict"], time.time() - r.t0))
    print(summary)
    for w_ in r.warns:
        print("WARN " + w_)
    if ok:
        if blockers:
            print("\nREADY, but the fast-forward is blocked right now:")
            for b in blockers:
                print("  - " + b)
            print("When that's cleared (PowerShell; nothing has been merged or installed):")
        else:
            print("\nFor the lead (PowerShell; nothing has been merged or installed):")
        print(cmds)
        print("\n(also in %s; the merge commit is kept as refs/gate/%s)" % (mp, name.lower()))
    sys.exit(0 if ok else 1)


# ---------------------------------------------------------------- mark flow (Merge 2026-11-06)
def marks_gate(a):
    name = ml.canon(a.name)
    if not name:
        sys.exit("gate.py: '%s' is no teammate in the brief's table or the shared notes' <Name>.md files, and there's no "
                 "branch %s (Branch 2026-11-08: unknown names are refused; add the row to team-brief.md)" % (
                     a.name, ml.team_branch(a.name)))
    r = Run(a, name)
    res = r.res
    res["flow"] = "marks"
    # 1
    r.step("1. worktree at HEAD")
    head = ensure_wt(a.wt)
    res["head"] = head
    print("%s at %s" % (a.wt, head[:7]))
    # 2
    r.step("2. owners.py --stage %s" % name)
    files = owners.attribute(ml.WORK, owners.collect(ml.WORK, owners.DEFAULT_PATHS), a.assign)
    rc, patch = owners.stage(ml.WORK, files, name, a.wt, strict=a.strict, split=a.split)
    staged = [l[3:] for l in ml.git(a.wt, "status", "--porcelain", "--untracked-files=all").splitlines()]
    unknown = [h.to_dict() for f in files for h in f.hunks if h.unknown]
    res["steps"]["stage"] = {"rc": rc, "patch": patch, "files": staged, "unknown_marks": unknown,
                             "hunks": [h.to_dict() for f in files for h in f.hunks if h.owner == name or name in h.mixed]}
    if unknown:
        r.warns.append("%d hunk(s) with an unknown '<Word> date' mark (listed with !!! above)" % len(unknown))
    if rc != 0:
        res["verdict"] = "STOPPED: staging failed (rc %d)" % rc
        r.save()
        print("\n%s: %s" % (name, res["verdict"]))
        sys.exit(2)
    # 3
    r.step("3. hooks.py --diff in the worktree")
    hr = hooks.run(a.wt, diff=True)
    nconf, clash, builds, smokes = checks(r, a.wt, hr)
    # 6
    ok = not r.verdict
    res["verdict"] = "READY" if ok else "NOT READY: " + ", ".join(r.verdict)
    res["warnings"] = r.warns
    summary = summary_line(r, "%d hunks in %d files" % (len(res["steps"]["stage"]["hunks"]), len(staged)), head, hr,
                           nconf, clash, builds, smokes)
    snap = os.path.join(r.out, "files")
    if os.path.isdir(snap):
        import shutil
        shutil.rmtree(snap)
    cmds = commit_commands(name, a.wt, staged, summary, head, snap)
    with open(os.path.join(r.out, "commit.ps1"), "w", encoding="utf-8") as f:
        f.write(cmds + "\n")
    res["commit_ps1"] = os.path.join(r.out, "commit.ps1")
    r.save()
    print("\n==== %s: %s (%.0f s)" % (name, res["verdict"], time.time() - r.t0))
    print(summary)
    for w_ in r.warns:
        print("WARN " + w_)
    print("files: " + ", ".join(staged))
    print("\nFor the lead (PowerShell; nothing has been committed or installed):")
    print(cmds)
    print("\n(also in %s; the staged files are kept in %s)" % (res["commit_ps1"], snap))
    sys.exit(0 if ok else 1)


def _args():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name", nargs="?")
    ap.add_argument("--branch", help="team/<name>: the branch flow (default when that branch exists)")
    ap.add_argument("--marks", action="store_true", help="the old mark flow even if team/<name> exists")
    ap.add_argument("--base", default=ml.MAIN_BRANCH, help="branch flow: merge onto this commit (default main; "
                                                           "e.g. refs/gate/<other> to try two merges in a row)")
    ap.add_argument("--wt", default=DEFAULT_WT)
    ap.add_argument("--split", action="store_true")
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--assign", action="append", default=[])
    ap.add_argument("--copy", default="LP2p")
    ap.add_argument("--no-smoke", action="store_true")
    ap.add_argument("--smoke-split", action="store_true")
    ap.add_argument("--stops", default=None)
    ap.add_argument("--scenarios", metavar="TAGS", help="smoke also runs Probe's scenario suite (e.g. quick). 'auto' "
                    "(Turbo 2026-11-29; the trains' default): scenarios\\depmap.py picks what the diff can affect + "
                    "the core; with tags: auto,crumble")
    ap.add_argument("--no-auto", action="store_true", help="--train: only the tags asked for (no 'auto' picks)")
    ap.add_argument("--auto-budget", type=float, default=180.0, help="'auto': seconds of past median scenario time "
                    "for its scored picks (changed scenarios, helper importers, core and explicit tags always run)")
    ap.add_argument("--warm", action="store_true", help="--train (Turbo 2026-11-30, opt-in until it has run in a real "
                    "train): gamecopy\\warm.py reuses a smoke copy that already runs the build, swaps lpc_game.dll when "
                    "only the module changed, and leaves LP2p / LP2q running (parked) for the next train")
    ap.add_argument("--hud", action="store_true", help="also the HUD / menu screenshot check (smoke.py --hud)")
    ap.add_argument("--parallel-builds", action="store_true",
                    help="single run: build default and split at the same time (trains do by default)")
    # merge trains + queue (Train 2026-11-24; train.py, notes\merge.md "Merge trains")
    tr = ap.add_argument_group("merge trains (train.py)")
    tr.add_argument("--train", nargs="*", metavar="NAME", help="merge several branches in one run: the names given, "
                    "or with none every queued branch + every branch whose last gate result is READY")
    tr.add_argument("--queue", action="store_true", help="<Name>: ask to be in the next train (records the tip; "
                    "no lock, returns at once)")
    tr.add_argument("--unqueue", action="store_true", help="<Name>: take the queue request back")
    tr.add_argument("--queue-list", action="store_true", help="show the queue and the running train")
    tr.add_argument("--note", help="--queue: a line for the lead")
    tr.add_argument("--data", action="append", metavar="CMD", help="--queue, repeatable: a converter the branch's "
                    "scenarios need, as run from the work folder without --out (e.g. \"python lp1-port/lp1_audit.py\"); "
                    "the train runs it from the merge result with --out <smoke copy>\\nativePC\\lpc before the smoke "
                    "and lists it for game\\LP2")
    tr.add_argument("--manual", action="append", metavar="CMD", help="--queue, repeatable (Pipeline 2026-11-29): an "
                    "install step the train can't run (needs game\\LP2's files, e.g. \"python lp1-port/env_mod.py "
                    "--stage s111 --area aArea_1_08\"), as run from the work folder without --out; install.py runs it "
                    "into game\\LP2 in its order (stage_mod -> env_mod -> lp1_doors -> lp1_hkx_floor -> the rest -> "
                    "char / demo / fx)")
    tr.add_argument("--shards", type=int, default=3, help="--train (Pipeline 2026-11-29): smoke copies at once: "
                    "--copy, LP2q, then idle copies from gamecopy\\pool.py (default 3; 1 = one copy as before)")
    tr.add_argument("--shard-copies", metavar="LIST", help="--train: the copies tried after --copy (default LP2q), "
                    "before the pool")
    tr.add_argument("--no-retry", action="store_true", help="--train: a failed scenario counts at once (default: "
                    "once more on a fresh copy; a pass then = a flake, scratch\\merge\\flakes.json)")
    tr.add_argument("--flakes", action="store_true", help="show the flaky scenarios recorded by trains")
    tr.add_argument("--ready-hours", type=float, default=24.0, help="--train without names: READY gate results "
                    "this recent are taken (default 24)")
    tr.add_argument("--queue-only", action="store_true", help="--train without names: only queue requests, no "
                    "READY results")
    tr.add_argument("--serial-builds", action="store_true", help="--train: default and split one after the other")
    tr.add_argument("--no-branch-scenarios", action="store_true", help="--train: don't add the members' queued "
                    "--scenarios tags to the smoke")
    tr.add_argument("--regress", action="store_true", help="READY: merge.ps1 also runs work\\tools\\regress.py check "
                    "on the new main right after the fast-forward (~10 min on one copy, against the accepted baseline; "
                    "Nightly 2026-11-29). Off by default")
    tr.add_argument("--skip-if-in-train", action="store_true", help="single run: if a running train already holds "
                    "this branch's tip, say so and exit 0 instead of waiting for the lock")
    t2 = ap.add_argument_group("faster trains (Turbo2 2026-12-02, notes\\tools\\turbo2.md)")
    t2.add_argument("--static-shards", action="store_true", help="--train: Pipeline's fixed shards + retry batches "
                    "(default since the bench of 2026-12-03: one shared queue every copy pulls from, hung copies "
                    "restarted by run.py's watchdog, retries pulled)")
    t2.add_argument("--pull-queue", action="store_true", help=argparse.SUPPRESS)   # the default now
    t2.add_argument("--light-shards", type=int, default=0, metavar="N", help="--train: N more copies in light mode "
                    "(640x360, [Dev] LightFps; gamecopy\\light.py) that take only novisual scenarios (within the slot cap)")
    t2.add_argument("--light-guess", action="store_true", help="--light-shards: also scenarios run.py guesses are "
                    "non-visual (default: only those tagged novisual)")
    t2.add_argument("--no-known-main", action="store_true", help="--train: scenarios failing on main now (merge\\flaketrack.py "
                    "report) block like any other (default: their failure is main's: WARN, no retry, no bisect)")
    t2.add_argument("--no-main-precheck", action="store_true", help="--train: no run of the tip's failed scenarios on "
                    "main before the bisect (default: once, in parallel; those failing on main too are left out)")
    t2.add_argument("--quarantine", action="store_true", help="--train: quarantined (flaky) scenarios (merge\\flaketrack.py) "
                    "don't block: their failure is a WARN (default: they block like any other)")
    t2.add_argument("--pick-stops", action="store_true", help="--train: level stops picked from the changed files "
                    "(DLL-core changes still get all 5; default: all 5)")
    t2.add_argument("--speculate", action="store_true", help="the NEXT train, speculatively, while one runs: the queue "
                    "merged onto the running train's predicted result (main + its members), built and smoked on spare "
                    "copies; the real next train reuses what matches (same tree), a drop changes the tree and nothing "
                    "is reused. No lock, no queue / gate results written, never the running train's copies")
    t2.add_argument("--spec-wait", type=float, default=0.0, metavar="S", help="--speculate: wait up to S s for the "
                    "running train to reach its retries / bisect before starting (0 = start now)")
    t2.add_argument("--speculate-next", action="store_true", help="--train: when this train reaches its retries, "
                    "start gate.py --speculate for the next one (detached; its log in the train folder)")
    t3 = ap.add_argument_group("less re-testing (Turbo3 2026-12-22, notes\\merge.md; all on by default)")
    t3.add_argument("--no-fast-lane", action="store_true", help="--train: always build and run the game tests, also for "
                    "notes / docs / merge\\ only changes, and never reuse a build of another tree with the same sources")
    t3.add_argument("--no-suspect-first", action="store_true", help="--train: bisect from the middle, not from the "
                    "member that brings or owns the failed scenario")
    t3.add_argument("--no-confirm", action="store_true", help="--train: drop the last branch of a bisect without running "
                    "the failure on the tip again")
    t3.add_argument("--no-twins", action="store_true", help="--train: a re-check's second run waits for its first")
    t2.add_argument("--no-keep-passes", action="store_true", help="--train: after a drop run every scenario again, also where "
                    "DLL, data, runner and scenario file are the same as in this train's earlier round")
    t2.add_argument("--unit-cache", action="store_true", help="--train: reuse passes from "
                    "scratch\\merge\\train\\unit-cache.json (a speculation's / an earlier run's of the same tree + data)")
    a = ap.parse_args()
    if a.speculate:
        a.train = list(a.train or [])
    if a.train is None and not a.queue_list and not a.flakes and not a.name and not a.branch:
        ap.error("give a teammate name or --branch team/<name> (or --train / --queue-list)")
    if a.train is not None and a.name:
        a.train = [a.name] + a.train   # gate.py A --train B
        a.name = None
    if a.train is not None and a.marks:
        ap.error("--marks teammates stay on the single path: gate.py <Name> --marks")
    return a


def main(a):
    if a.speculate:   # Turbo2: never takes the gate lock (see _locked_main), never writes the queue / gate results
        import train
        sys.exit(train.run_speculative(a))
    if a.train is not None:
        import train
        sys.exit(train.run_train_guarded(a))
    if a.branch or (not a.marks and ml.rev(ml.WORK, "refs/heads/" + ml.team_branch(a.name))):
        branch_gate(a)
    else:
        marks_gate(a)


def _train_note(a, said):
    """While a single run waits for the lock: does a running train already include this branch? Says so once (and
    again when it changes). Returns True when the train holds exactly this branch's tip."""
    if a.train is not None or a.marks:
        return False
    try:
        import train
        branch = a.branch or ml.team_branch(a.name)
        if not branch.startswith(ml.TEAM_PREFIX):
            branch = ml.TEAM_PREFIX + branch
        hit = train.running_train_with(branch)
        if not hit:
            return False
        st, m = hit
        tip = ml.rev(ml.WORK, "refs/heads/" + branch) or ""
        same = tip == m["sha"]
        msg = ("gate.py: the merge train running now (%s, pid %s, %s) already includes %s at %s%s" % (
            st.get("id"), st.get("pid"), st.get("stage"), branch, m["sha"][:7],
            " = its tip: this run would repeat it (its result: gate.py --queue-list, scratch\\merge\\train\\last.json)"
            if same else "; the branch has newer commits (%s), so this run still checks those" % tip[:7]))
        if msg not in said:
            said.add(msg)
            print(msg, flush=True)
        return same
    except Exception:
        return False


def _locked_main():
    a = _args()
    if a.queue or a.unqueue or a.queue_list or a.flakes:   # never waits for the lock
        import train
        if a.flakes:
            sys.exit(train.flakes_list(a))
        if a.queue_list:
            sys.exit(train.queue_list(a))
        if a.queue:   # 2026-12-22: a script that works before it looks at --help never gets into main
            import test_safeargs
            careless = test_safeargs.problems_of_branch(ml.WORK, a.branch or ml.team_branch(a.name))
            if careless:
                print("not queued: %s\n(safeargs.check(__doc__) as the first line of the script, or argparse; "
                      "lp1-port\\safeargs.py, merge\\test_safeargs.py)" % "\n            ".join(
                          "%s: %s" % x for x in sorted(careless.items())))
                sys.exit(2)
            import test_lpcguard     # 2026-12-24: a converter that writes through a copy's hard link neither
            raw = test_lpcguard.problems_of_branch(ml.WORK, a.branch or ml.team_branch(a.name))
            if raw:
                print("not queued: %s\n(import lpcio; with lpcio.open(path, \"wb\") as f: ... - lp1-port\\lpcio.py. A file that "
                      "never lies in a game folder: RAW_OK in merge\\test_lpcguard.py)" % "\n            ".join(
                          "%s: %s" % x for x in sorted(raw.items())))
                sys.exit(2)
        sys.exit(train.queue_remove(a) if a.unqueue else train.queue_add(a))
    if a.speculate:   # Turbo2: its own worktree / copies / folders; one speculation at a time (its own lock)
        main(a)
        return
    # lead 2026-11-06: one gate run at a time. Two runs at once (Results 18:11 + Visor2 18:12) shared the worktree and
    # overwrote each other's staged files, so a commit picked up another teammate's half-finished lines.
    lock = os.path.join(ml.SCRATCH, "gate.lock")
    os.makedirs(ml.SCRATCH, exist_ok=True)
    t0 = time.time()
    said = set()
    while True:
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            os.write(fd, ("%d %s %s" % (os.getpid(), " ".join(sys.argv[1:]), datetime.datetime.now().isoformat(timespec="seconds"))).encode())
            os.close(fd)
            break
        except FileExistsError:
            try:
                held = open(lock, encoding="utf-8").read().strip()
                pid = int(held.split()[0])
                alive = subprocess.run(["tasklist", "/FI", "PID eq %d" % pid, "/NH"], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
                if str(pid) not in alive:
                    os.remove(lock); continue   # stale lock from a run that died
            except (OSError, ValueError, IndexError):
                pass
            if _train_note(a, said) and a.skip_if_in_train:
                print("gate.py: --skip-if-in-train: not waiting; the train's result covers this tip.")
                sys.exit(0)
            if time.time() - t0 > 3600:
                sys.exit("gate.py: another gate run holds %s for over an hour: %s" % (lock, held))
            if int(time.time() - t0) % 60 == 0:
                print("gate.py: waiting for the other gate run (%s)" % held, flush=True)
            time.sleep(5)
    try:
        main(a)
    finally:
        try: os.remove(lock)
        except OSError: pass


if __name__ == "__main__":
    _locked_main()
