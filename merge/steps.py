"""Install steps (--data / --manual) in the merge train, from a clean checkout (Pipeline2, 2026-12-02).

Why: Cine9's --manual step `lp1_mirror.py build --stage s222` passed its train (trains never ran --manual steps) and
then failed at the lead's install.py: its inputs lived in work\\scratch\\mirror_faces of the main checkout, not in the
clean checkout (work-lead) install.py runs converters from. Now the train runs a member's --data AND --manual steps,
in install.py's order (install.order_steps: stage_mod -> env_mod -> lp1_doors -> ... -> demo / fx, with its auto steps),
from a clean full checkout of the merge result, into its smoke copy, before the smoke:
  - the checkout: <project>\\work-trainsteps = every tracked file of the merge result + the main checkout's gitignored
    tool data that teammates' worktrees also get (lp1-port\\crumble_data, third_party, function-map dumps ...), never
    scratch\\ (a step that needs files from someone's scratch fails here exactly as it would at install)
  - --data steps: as before (--out an empty folder, files copied into every smoke copy)
  - --manual steps: run in merge\\stepbox.py's write sandbox with --out = the smoke copy (folder or copy name, as the
    converter takes it): copy-on-write for the copy's hard links into game\\LP2, writes only into the copy's lpc and
    the checkout, game\\LP2 compared before / after
  - a step that fails drops its member (NOT READY) with the reason: exit code, its last lines and the inputs it looked
    for and didn't find ("missing input ... (scratch: not in git; put it in shared-inputs\\)")
  - a step the sandbox can't run (it writes outside the copy, starts another program, has no --out) is only FLAGGED
    (the member stays; the lead runs it at install as before) and listed in the train's warnings
Inputs that aren't in git (captures, recordings, hand-made files) belong in D:\\Lost Planet Combined\\shared-inputs\\
(SHARED_INPUTS here, mtlib.SHARED_INPUTS for converters): every checkout and every PC path sees the same folder.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time
import warnings

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

STAGE = os.path.join(ml.ROOT, os.path.basename(ml.WORK) + "-trainsteps")
_MARK = ".train-steps-stage"
SHARED_INPUTS = os.path.join(ml.ROOT, "shared-inputs")
# gitignored files of the main checkout a clean checkout also gets (smoke.SCEN_DIRS + team.ps1's Copy-Ignored sets)
IGNORED_SETS = ("scenarios", "door", "lp1ref", "gamecopy", "lp1-port", "structure", "motion", "third_party",
                "function-map/calls.csv", "function-map/vtables_raw.csv", "function-map/dti_vtables.csv")
BAKE_CACHE = os.path.join(ml.ROOT, "bake-cache")     # lp1-port\bakecache.py: results found by content, no step output
BOX = os.path.join(os.path.dirname(os.path.abspath(__file__)), "stepbox.py")
TIMEOUT = 1800


def stage_full(checkout, dest=STAGE):
    """dest = a clean copy of checkout's tracked files (+ untracked not ignored) and the main checkout's gitignored
    IGNORED_SETS; no scratch. Wiped first (only a folder this function made: it has the mark file)."""
    if os.path.isdir(dest):
        if not os.path.exists(os.path.join(dest, _MARK)):
            raise RuntimeError("%s exists and isn't the train's step checkout (no %s): not touching it" % (dest, _MARK))
        for e in os.listdir(dest):
            p = os.path.join(dest, e)
            if os.path.islink(p) or (os.name == "nt" and os.path.isdir(p) and _is_junction(p)):
                raise RuntimeError("%s is a link / junction: not wiping the step checkout" % p)
            if os.path.isdir(p):
                shutil.rmtree(p)
            elif e != _MARK:
                os.remove(p)
    os.makedirs(dest, exist_ok=True)
    with open(os.path.join(dest, _MARK), "w") as f:
        f.write("the merge train's clean checkout for --data / --manual steps (merge\\steps.py)\n")
    n = 0
    for rel in ml.git(checkout, "ls-files", "--cached", "--others", "--exclude-standard").splitlines():
        src = os.path.join(checkout, rel)
        if not rel or not os.path.isfile(src) or rel.replace("\\", "/").startswith("scratch/"):
            continue
        dst = os.path.join(dest, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
        n += 1
    for rel in ml.git(ml.WORK, "ls-files", "--others", "--ignored", "--exclude-standard", "--", *IGNORED_SETS).splitlines():
        if not rel or "__pycache__" in rel:
            continue
        src, dst = os.path.join(ml.WORK, rel), os.path.join(dest, rel)
        if os.path.isfile(src) and not os.path.exists(dst):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            n += 1
    return dest


def _is_junction(p):
    import ctypes
    return bool(ctypes.windll.kernel32.GetFileAttributesW(p) & 0x400)


def script_of(cmd):
    """'python lp1-port\\x.py a b' -> ('lp1-port/x.py', ['a', 'b'])"""
    import install
    return install.split_cmd(cmd)


def out_style(path):
    """How the converter takes --out: 'folder' (argparse --out = an lpc folder), 'copy' (a test copy's name, e.g.
    lp1_demo / lp1_demo_scenery), None (no --out at all)."""
    try:
        src = open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return None
    if re.search(r"add_argument\(\s*[\"']--out[\"']", src):
        return "folder"
    if re.search(r"[\"']--out[\"']\s+in\s+\w", src):
        return "copy"
    return None


def plan(members):
    """[install.Step] of the members' --data / --manual commands in install.py's order (its auto steps included);
    each step's .branches = the members it comes from."""
    import install
    steps, seq = [], 0
    for m in members:
        for kind, cmds in (("data", m.data), ("manual", m.manual)):
            for c in cmds or []:
                steps.append(install.Step(c, kind, m.branch, seq))
                seq += 1
    out = install.order_steps(steps)
    for s in out:
        br = []
        for x in s.src:
            for b in str(x).split(", "):
                if b and b not in br:
                    br.append(b)
        s.branches = br
    return out


def lp2_snapshot():
    """{rel: (size, mtime_ns)} of game\\LP2\\nativePC\\lpc (the second check that a sandboxed step changed nothing
    there; ~1 s)."""
    root = os.path.join(ml.GAME, "LP2", "nativePC", "lpc")
    out = {}
    for dp, _, fs in os.walk(root):
        for f in fs:
            p = os.path.join(dp, f)
            try:
                st = os.stat(p)
            except OSError:
                continue
            out[os.path.relpath(p, root)] = (st.st_size, st.st_mtime_ns)
    return out


def install_running():
    try:
        import install
        pid = int(open(install.LOCK).read().split()[0])
        import train
        return train._pid_alive(pid)
    except (OSError, ValueError, IndexError, ImportError):
        return False


def run_boxed(stage, script, args, copy, log, report, data_out=None, protect=None, snapshot=True):
    """A --manual step in the sandbox, its --out the smoke copy. Returns a dict: rc, style, outputs (paths relative
    to the copy's nativePC\\lpc), rep (stepbox's report), text, seconds, lp2_changed.
    data_out (merge\\staged.py): a --data step, --out = that folder, as the train's own --data line. protect: one more
    copy nothing may be written into. snapshot False: no look at game\\LP2 before and after (1.5 s; staged.py compares
    once at the end)."""
    path = os.path.join(stage, script.replace("/", os.sep))
    res = {"rc": None, "style": None, "outputs": [], "rep": {}, "text": "", "seconds": 0.0, "lp2_changed": []}
    if not os.path.exists(path):
        res.update(rc=2, text="%s is not in the merge result" % script)
        return res
    style = out_style(path)
    res["style"] = style
    if style is None and not data_out:
        res.update(rc=None, text="the converter has no --out (it can only write into game\\LP2): not run by the "
                                 "train; the HARD RULE wants an --out (lead 2026-11-26)")
        return res
    if any(re.match(r"^--out(=|$)", x) for x in args):
        res.update(rc=None, text="the command names its own --out: not run by the train")
        return res
    gdir = os.path.join(ml.GAME, copy)
    lpc = os.path.join(gdir, "nativePC", "lpc")
    out_arg = data_out or (lpc if style == "folder" else copy)
    cmd = [sys.executable, BOX, "--report", report, "--write-root", lpc, "--write-root", stage,
           "--protect", os.path.join(ml.GAME, "LP2"), "--protect", os.path.join(ml.GAME, protect or "LP2"),
           "--write-root", BAKE_CACHE, "--read-ok", BAKE_CACHE] + (["--write-root", data_out] if data_out else []) + [
           "--read-ok", ml.GAME, "--read-ok", os.path.join(ml.ROOT, "source-files"),
           "--read-ok", os.path.join(ml.ROOT, "tools"), "--read-ok", SHARED_INPUTS]
    try:
        import site
        cmd += ["--read-ok", site.getusersitepackages()]
    except Exception:  # noqa: BLE001
        pass
    cmd += ["--", path] + list(args) + ["--out", out_arg]
    before = lp2_snapshot() if snapshot else None
    inst0 = install_running()
    t = time.time()
    try:
        r = subprocess.run(cmd, cwd=stage, capture_output=True, text=True, encoding="utf-8", errors="replace",
                           env=dict(os.environ, PYTHONUTF8="1"), timeout=TIMEOUT, creationflags=0x08000000)
        rc, text = r.returncode, (r.stdout or "") + (r.stderr or "")
    except subprocess.TimeoutExpired:
        rc, text = -1, "timed out after %d s" % TIMEOUT
    res["seconds"] = round(time.time() - t, 1)
    after = lp2_snapshot() if snapshot else None
    if snapshot and not (inst0 or install_running()):
        res["lp2_changed"] = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))[:20]
    with open(log, "w", encoding="utf-8") as f:
        f.write(" ".join('"%s"' % c if " " in c else c for c in cmd) + "\n\n" + text)
    rep = {}
    try:
        with open(report, encoding="utf-8") as f:
            rep = json.load(f)
    except (OSError, ValueError):
        pass
    res.update(rc=rc, text=text, rep=rep)
    nl = os.path.normcase(lpc)
    outs = []
    for p in rep.get("written") or []:
        if os.path.normcase(p).startswith(nl + os.sep) and os.path.isfile(p):
            outs.append(os.path.relpath(p, lpc))
    res["outputs"] = sorted(set(outs))
    return res


def explain(res, stage):
    """Short human lines: why a step failed / what it needed."""
    rep = res.get("rep") or {}
    out = []
    st = os.path.normcase(stage)
    miss = []
    # paths the step itself names in its error output (a converter that checks os.path.exists first, then says so)
    named = [m.group(0).rstrip(".,;:)'\"") for m in re.finditer(re.escape(stage) + r"[\\/][^\s'\"]+",
                                                                  res.get("text") or "", re.I)]
    seen = set()
    for p in (rep.get("missing") or []) + [x for x in named if not os.path.exists(x)]:
        if "__pycache__" in p or p.endswith((".pyc", ".pyd", ".dll")) or os.path.normcase(p) in seen:
            continue
        seen.add(os.path.normcase(p))
        if os.path.normcase(p).startswith(st + os.sep):
            rel = os.path.relpath(p, st)
            tag = " (scratch: not in git, so not in a clean checkout: put it in shared-inputs\\)" if \
                rel.lower().startswith("scratch" + os.sep) else " (not in the merge result)"
            miss.append("work\\" + rel + tag)
        else:
            miss.append(p)
    if miss:
        out.append("missing input(s): " + "; ".join(miss[:6]) + (" ..." if len(miss) > 6 else ""))
    outside = [p for p in rep.get("outside_reads") or [] if "__pycache__" not in p and not p.endswith(".pyc")]
    if outside:
        out.append("read outside the clean checkout (works only on this PC's folders): " + "; ".join(outside[:4]))
    if rep.get("refused"):
        out.append("sandbox refused: " + "; ".join(rep["refused"][:3]))
    if rep.get("error"):
        out.append(rep["error"][:200])
    return out


def sandbox_limited(res):
    """True when the step failed because of the sandbox itself (flag, don't drop)."""
    rep = res.get("rep") or {}
    return res.get("rc") is None or bool(rep.get("refused")) or bool(rep.get("subprocess"))


# ---------------------------------------------------------------- queue-time check
PROBE_S = 15.0


def install_call_problem(checkout, cmd, limit=PROBE_S, protect=None):
    """Room1 2026-12-23 (S411: its tool wanted --out or --check, passed the train, which adds --out, and failed at the
    install). Starts the step as install.py does (no --out, except where install.needs_out adds it) in stepbox's sandbox with
    every write refused outside a temp folder of its own, so nothing reaches game\\LP2. A step that gets as far as writing, or is
    still busy after limit seconds, took the call. -> None, or (level, text): ERROR = it refused its options (exit 2, or
    it asks for --out), NOTE = it stopped for another reason."""
    import tempfile
    import install
    script, args = script_of(cmd)
    protect = protect or os.path.join(ml.GAME, "LP2")
    if install.needs_out(script, checkout):
        args = list(args) + ["--out", os.path.join(protect, "nativePC", "lpc")]
    with tempfile.TemporaryDirectory(prefix="stepprobe-", ignore_cleanup_errors=True) as tmp:
        report = os.path.join(tmp, "report.json")
        run = [sys.executable, BOX, "--report", report, "--protect", protect, "--",
               os.path.join(checkout, script.replace("/", os.sep))] + list(args)
        # no .pyc files: their refused writes would look like the step's own
        env = dict(os.environ, PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1", TEMP=tmp, TMP=tmp)
        try:
            r = subprocess.run(run, cwd=checkout, capture_output=True, text=True, encoding="utf-8", errors="replace",
                               env=env, timeout=limit, creationflags=0x08000000, stdin=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            return None
        try:
            with open(report, encoding="utf-8") as f:
                refused = json.load(f).get("refused")
        except (OSError, ValueError):
            refused = None
    if r.returncode == 0 or refused:
        return None
    last = " | ".join([x.strip() for x in ((r.stdout or "") + (r.stderr or "")).splitlines() if x.strip()][-2:])[:400]
    if r.returncode == 2 or "--out" in last:
        return ("ERROR", "the lead's install runs it without --out and it refuses that (exit %s: %s). Declare --out "
                         "with required=True (the install then names game\\LP2) or give it that default "
                         "(notes\\merge-and-install.md)" % (r.returncode, last))
    return ("NOTE", "run as the lead's install does (no --out) it stopped with exit %s: %s" % (r.returncode, last))


def queue_check(branch_tip, cmd, kind):
    """Problems a --data / --manual command shows already at --queue (no run): [(level, text)]. level ERROR = not
    queued, NOTE = printed."""
    script, args = script_of(cmd)
    out = []
    if not script.endswith(".py"):
        return out
    rc, src, _ = ml.git_rc(ml.WORK, "show", "%s:%s" % (branch_tip, script))
    if rc != 0:
        return [("ERROR", "%s is not in your branch's last commit (commit it, or fix the path: write it as run from "
                          "the work folder, e.g. python lp1-port/x.py)" % script)]
    if kind == "manual":
        if not re.search(r"add_argument\(\s*[\"']--out[\"']", src) and not re.search(r"[\"']--out[\"']\s+in\s+\w", src):
            out.append(("NOTE", "%s has no --out: the train can't run this manual step into its smoke copy (the lead's "
                                "install still runs it into game\\LP2)" % script))
    # inputs named on the command line that look like files of the work tree
    for x in args:
        if x.startswith("-") or not re.search(r"[\\/]|\.\w{2,4}$", x) or re.match(r"^[A-Za-z]:[\\/]", x):
            continue
        rel = x.replace("\\", "/")
        rel = re.sub(r"^(\./|work/)", "", rel)
        if ml.git_rc(ml.WORK, "cat-file", "-e", "%s:%s" % (branch_tip, rel))[0] != 0 and \
                not os.path.exists(os.path.join(ml.ROOT, x)):
            out.append(("NOTE", "argument %s is no file of your branch: if it's an input, a clean checkout won't have "
                                "it (non-git inputs: shared-inputs\\)" % x))
    return out


# ---------------------------------------------------------------- keep the data after a drop (Turbo3 2026-12-24)
# folders no converter takes anything from (checked again below for the steps in question)
NOT_DATA = ("dll/", "scenarios/", "merge/", "gamecopy/")


def names_folder(checkout, script):
    """A folder of NOT_DATA that script, or a module of its own folder it imports (transitively), names in a string, or None.
    An unreadable script counts as naming one."""
    import ast
    todo, seen = [script.replace("\\", "/")], set()
    while todo:
        f = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        try:
            with open(os.path.join(checkout, f.replace("/", os.sep)), encoding="utf-8", errors="replace") as h, \
                    warnings.catch_warnings():
                warnings.simplefilter("ignore")
                tree = ast.parse(h.read())
        except (OSError, SyntaxError, ValueError) as e:
            return "%s (%s)" % (f, type(e).__name__)
        docs = {id(n.body[0].value) for n in ast.walk(tree) if isinstance(n, (ast.Module, ast.FunctionDef, ast.ClassDef))
                and n.body and isinstance(n.body[0], ast.Expr)}
        for n in ast.walk(tree):
            if isinstance(n, ast.Constant) and isinstance(n.value, str) and id(n) not in docs:
                if n.value.lower().strip("\\/") in [d.strip("/") for d in NOT_DATA]:
                    return "%s names %s" % (f, n.value)
            mods = [a.name for a in n.names] if isinstance(n, ast.Import) else \
                [n.module or ""] + [a.name for a in n.names] if isinstance(n, ast.ImportFrom) else []
            for m in mods:
                g = os.path.dirname(f) + "/" + m.split(".")[0] + ".py"
                if g not in seen and os.path.exists(os.path.join(checkout, g.replace("/", os.sep))):
                    todo.append(g)
    return None


def data_differs(prev, plan_now, changed, reports, checkout):
    """Why the data of an earlier round can't stand for this one (None = it can). prev: that round's [(kind, command)];
    plan_now: this one's; changed: files that differ between the two trees; reports: stepbox reports of prev's steps."""
    if prev != plan_now:
        return "other steps"
    other = [f for f in changed if not f.replace("\\", "/").startswith(NOT_DATA)]
    if other:
        return "%s changed" % ", ".join(other[:3])
    st = os.path.normcase(checkout) + os.sep
    for r in reports:
        for k in ("read", "missing"):
            for p in r.get(k) or []:
                n = os.path.normcase(p)
                if n.startswith(st) and n[len(st):].replace("\\", "/").startswith(NOT_DATA):
                    return "a step looks at %s" % n[len(st):]
    for script in sorted({c.split(" ")[0] for _, c in plan_now}):
        why = names_folder(checkout, script)
        if why:
            return why
    return None


def sha(path):
    import hashlib
    h = hashlib.sha256()
    try:
        with open(path, "rb") as f:
            for b in iter(lambda: f.read(1 << 20), b""):
                h.update(b)
    except OSError:
        return None
    return h.hexdigest()
