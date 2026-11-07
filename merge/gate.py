"""The whole merge check for one teammate (Merge, 2026-11-06). Never commits, never installs into game\\LP2.

  python work\\merge\\gate.py Stride2 [--split] [--strict] [--assign file:line=Name ...] [--copy LP2p]
                                     [--no-smoke] [--smoke-split] [--stops "lp1 223,dev"] [--wt <worktree>]

Steps (stops cleanly between them when work\\STOP exists):
  1. my worktree (default work\\scratch\\merge\\wt) reset to the main checkout's HEAD, MinHook sources copied in
  2. owners.py --stage <Name> into it (only that teammate's hunks; stops on a mixed hunk unless --split cuts it)
  3. hooks.py --diff in the worktree: hooks / patches the teammate adds and any conflict they bring
  4. build default + split (work\\scratch\\merge\\gate\\<Name>\\build, \\split)
  5. smoke.py on the test copy (default LP2p) with the default build (--smoke-split: the split build too)
  6. summary + the exact commands for the lead to commit just these hunks from the main checkout
     (git hash-object -w + git update-index --cacheinfo + git commit, the lead's usual way: the other teammates'
     edits stay in the working tree), also written to gate\\<Name>\\commit.ps1
Exit code: 0 ready to commit, 1 something failed (see the summary), 2 stopped before building.
"""
import argparse
import datetime
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402
import owners  # noqa: E402
import hooks  # noqa: E402

DEFAULT_WT = os.path.join(ml.SCRATCH, "wt")


def ensure_wt(wt):
    if not os.path.isdir(wt):
        ml.git(ml.WORK, "worktree", "add", "--detach", wt, "HEAD")
    ml.reset_worktree(wt)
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name")
    ap.add_argument("--wt", default=DEFAULT_WT)
    ap.add_argument("--split", action="store_true")
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--assign", action="append", default=[])
    ap.add_argument("--copy", default="LP2p")
    ap.add_argument("--no-smoke", action="store_true")
    ap.add_argument("--smoke-split", action="store_true")
    ap.add_argument("--stops", default=None)
    ap.add_argument("--scenarios", metavar="TAGS", help="smoke also runs Probe's scenario suite (e.g. quick)")
    ap.add_argument("--hud", action="store_true", help="also the HUD / menu screenshot check (smoke.py --hud)")
    a = ap.parse_args()
    t0 = time.time()
    name = ml.canon(a.name) or a.name
    out = os.path.join(ml.SCRATCH, "gate", name)
    os.makedirs(out, exist_ok=True)
    res = {"name": name, "started": datetime.datetime.now().isoformat(timespec="seconds"), "steps": {}}
    verdict = []

    def save():
        res["seconds"] = round(time.time() - t0, 1)
        with open(os.path.join(out, "gate.json"), "w", encoding="utf-8") as f:
            json.dump(res, f, indent=1, default=str)

    def step(title):
        ml.check_stop(title)
        print("\n==== %s" % title, flush=True)

    # 1
    step("1. worktree at HEAD")
    head = ensure_wt(a.wt)
    res["head"] = head
    print("%s at %s" % (a.wt, head[:7]))
    # 2
    step("2. owners.py --stage %s" % name)
    files = owners.attribute(ml.WORK, owners.collect(ml.WORK, owners.DEFAULT_PATHS), a.assign)
    rc, patch = owners.stage(ml.WORK, files, name, a.wt, strict=a.strict, split=a.split)
    staged = [l[3:] for l in ml.git(a.wt, "status", "--porcelain", "--untracked-files=all").splitlines()]
    res["steps"]["stage"] = {"rc": rc, "patch": patch, "files": staged,
                             "hunks": [h.to_dict() for f in files for h in f.hunks if h.owner == name or name in h.mixed]}
    if rc != 0:
        res["verdict"] = "STOPPED: staging failed (rc %d)" % rc
        save()
        print("\n%s: %s" % (name, res["verdict"]))
        sys.exit(2)
    # 3
    step("3. hooks.py --diff in the worktree")
    hr = hooks.run(a.wt, diff=True)
    nconf = hooks.print_report(hr)
    res["steps"]["hooks"] = {"conflicts": nconf, "flags": hr["flags"],
                             "new_sites": [hooks.site_ref(s) for s in hr["new_sites"]],
                             "changed_sites": [hooks.site_ref(s) for s in hr["changed_sites"]],
                             "removed_sites": hr["removed_sites"]}
    # the same new hook addresses against everything else in the main checkout (other teammates' uncommitted hooks)
    main_sites = hooks.run(ml.WORK)["sites"]
    clash = []
    for s in hr["new_sites"]:
        if s["kind"] != "hook" or s["address"] is None:
            continue
        for m in main_sites:
            if m["kind"] in ("hook", "rebuild") and m["address"] == s["address"] and m["file"] != s["file"]:
                clash.append("0x%08X: %s:%d (%s) also hooked at %s:%d (%s, main checkout)" % (
                    s["address"], s["file"], s["line"], name, m["file"], m["line"], m["owner"]))
    res["steps"]["hooks"]["clash_with_main"] = clash
    for c in clash:
        print("  CONFLICT (with the main checkout) " + c)
    if nconf or clash:
        verdict.append("hook conflict")
    save()
    # 4
    builds = {}
    for split in (False, True):
        kind = "split" if split else "default"
        step("4. build %s" % kind)
        bdir = os.path.join(out, kind)
        ok, dt, tail = ml.build(a.wt, bdir, split, log=bdir + ".log")
        builds[kind] = {"ok": ok, "seconds": round(dt), "dir": bdir, "tail": tail}
        print("%s build: %s in %d s%s" % (kind, "ok" if ok else "FAILED", dt, ("\n" + tail) if not ok else ""))
        if not ok:
            verdict.append("%s build failed" % kind)
    res["steps"]["build"] = builds
    save()
    # 5
    smokes = {}
    if not a.no_smoke:
        import smoke
        for kind in (["default", "split"] if a.smoke_split else ["default"]):
            if not builds[kind]["ok"]:
                continue
            step("5. smoke.py %s with the %s build" % (a.copy, kind))
            sm = smoke.Smoke(a.copy, builds[kind]["dir"], True, a.stops or smoke.DEFAULT_STOPS)
            sm.scenarios = a.scenarios
            rc = sm.run()
            sm.res["events"] = sm.events
            jp = os.path.join(out, "smoke-%s.json" % kind)
            with open(jp, "w", encoding="utf-8") as f:
                json.dump(sm.res, f, indent=1)
            print(sm.summary())
            smokes[kind] = {"rc": rc, "verdict": sm.res["verdict"], "json": jp, "summary": sm.summary()}
            if rc != 0:
                verdict.append("smoke %s %s" % (kind, sm.res["verdict"]))
    if a.hud and not a.no_smoke and builds["default"]["ok"]:
        import smoke
        step("5b. smoke.py %s --hud (HUD / menu screenshots at %s)" % (a.copy, smoke.HUD_RES))
        sm = smoke.Smoke(a.copy, builds["default"]["dir"], True)
        rc = sm.hud_run(smoke.HUD_RES)
        sm.res["events"] = sm.events
        jp = os.path.join(out, "hud.json")
        with open(jp, "w", encoding="utf-8") as f:
            json.dump(sm.res, f, indent=1)
        print(sm.hud_summary())
        smokes["hud"] = {"rc": rc, "verdict": sm.res["verdict"], "json": jp, "summary": sm.hud_summary()}
        if rc != 0:
            verdict.append("hud check %s" % sm.res["verdict"])
    res["steps"]["smoke"] = smokes
    # 6
    ok = not verdict
    res["verdict"] = "READY" if ok else "NOT READY: " + ", ".join(verdict)
    summary = "Merge gate: %d hunks in %d files at %s; hooks: %d new, %d conflicts; builds: %s; smoke %s: %s" % (
        len(res["steps"]["stage"]["hunks"]), len(staged), head[:7], len(hr["new_sites"]), nconf + len(clash),
        ", ".join("%s %s" % (k, "ok" if v["ok"] else "FAILED") for k, v in builds.items()), a.copy,
        ", ".join("%s %s" % (k, v["verdict"]) for k, v in smokes.items()) or "not run")
    snap = os.path.join(out, "files")
    if os.path.isdir(snap):
        import shutil
        shutil.rmtree(snap)
    cmds = commit_commands(name, a.wt, staged, summary, head, snap)
    with open(os.path.join(out, "commit.ps1"), "w", encoding="utf-8") as f:
        f.write(cmds + "\n")
    res["commit_ps1"] = os.path.join(out, "commit.ps1")
    save()
    print("\n==== %s: %s (%.0f s)" % (name, res["verdict"], time.time() - t0))
    print(summary)
    print("files: " + ", ".join(staged))
    print("\nFor the lead (PowerShell; nothing has been committed or installed):")
    print(cmds)
    print("\n(also in %s; the staged files are kept in %s)" % (res["commit_ps1"], snap))
    sys.exit(0 if ok else 1)


def _locked_main():
    # lead 2026-11-06: one gate run at a time. Two runs at once (Results 18:11 + Visor2 18:12) shared the worktree and
    # overwrote each other's staged files, so a commit picked up another teammate's half-finished lines.
    lock = os.path.join(ml.SCRATCH, "gate.lock")
    t0 = time.time()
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
                alive = subprocess.run(["tasklist", "/FI", "PID eq %d" % pid, "/NH"], capture_output=True, text=True).stdout
                if str(pid) not in alive:
                    os.remove(lock); continue   # stale lock from a run that died
            except (OSError, ValueError, IndexError):
                pass
            if time.time() - t0 > 3600:
                sys.exit("gate.py: another gate run holds %s for over an hour: %s" % (lock, held))
            if int(time.time() - t0) % 60 == 0:
                print("gate.py: waiting for the other gate run (%s)" % held, flush=True)
            time.sleep(5)
    try:
        main()
    finally:
        try: os.remove(lock)
        except OSError: pass


if __name__ == "__main__":
    _locked_main()
