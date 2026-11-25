"""Shared helpers for the merge gate (Merge, 2026-11-06): paths, git, owner marks, the function map.

Only reads the repo (git diff / show / ls-files). Nothing here writes to the main checkout work\\.
"""
import csv
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _main_checkout():
    """The main checkout, also when this file runs from a teammate's worktree (Branch 2026-11-08: work-<Name>\\merge
    is a copy of these tools; the gate, its lock and scratch\\merge always belong to the main checkout)."""
    try:
        r = subprocess.run(["git", "-C", HERE, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.strip():
            return os.path.normpath(os.path.dirname(r.stdout.strip()))
    except OSError:
        pass
    return os.path.dirname(HERE)


# LPC_MERGE_WORK (Train 2026-11-24): run the gate against another repo, e.g. a throw-away clone
# D:\Lost Planet Combined\work-TrainLab, so tests have their own lock, scratch\merge, gate worktree, queue and
# team/* branches and never touch the real gate. It must be a direct child of the project folder (ROOT = its parent).
WORK = os.path.normpath(os.environ["LPC_MERGE_WORK"]) if os.environ.get("LPC_MERGE_WORK") else _main_checkout()
ROOT = os.path.dirname(WORK)                      # D:\Lost Planet Combined
MAIN_BRANCH = "main"
TEAM_PREFIX = "team/"                             # one branch per teammate: team/<name-lower> (merge\team.ps1)
GAME = os.path.join(ROOT, "game")
SCRATCH = os.path.join(WORK, "scratch", "merge")
STOP_FILE = os.path.join(WORK, "STOP")
SHARED_NOTES = os.environ.get(
    "LPC_SHARED_NOTES",
    r"C:\Users\CK\AppData\Local\Claude-Data\claude_pzs8sxrjxfjjc\side-session-notes"
    r"\local_e3e062e0-8df7-4f16-abff-de5a0dc3a3a6")

csv.field_size_limit(10 ** 8)


def stop_requested():
    return os.path.exists(STOP_FILE)


def check_stop(where=""):
    if stop_requested():
        print("STOP file found (%s): stopping cleanly%s" % (STOP_FILE, (" before " + where) if where else ""))
        sys.exit(3)


# ---------------------------------------------------------------- git
def git(repo, *args, check=True, binary=False, input=None):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, input=input)
    if check and r.returncode != 0:
        raise RuntimeError("git %s failed (%d): %s" % (" ".join(args), r.returncode,
                                                      r.stderr.decode("utf-8", "replace").strip()))
    return r.stdout if binary else r.stdout.decode("utf-8", "replace")


def git_rc(repo, *args, input=None):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, input=input)
    return r.returncode, r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace")


def git_rc_bytes(repo, *args):
    r = subprocess.run(["git", "-C", repo] + list(args), capture_output=True)
    return r.returncode, r.stdout, r.stderr.decode("utf-8", "replace")


def head_commit(repo):
    return git(repo, "rev-parse", "HEAD").strip()


def head_files(repo, paths, rev="HEAD"):
    """{path: bytes} of HEAD (or another commit) for every file under the given path prefixes."""
    names = [n for n in git(repo, "ls-tree", "-r", "--name-only", rev, "--", *paths).splitlines() if n]
    out = {}
    if not names:
        return out
    data = git(repo, "cat-file", "--batch", binary=True,
               input=("".join("%s:%s\n" % (rev, n) for n in names)).encode("utf-8"))
    pos = 0
    for n in names:
        nl = data.index(b"\n", pos)
        hdr = data[pos:nl].split()
        size = int(hdr[2]) if len(hdr) >= 3 and hdr[1] != b"missing" else 0
        out[n] = data[nl + 1:nl + 1 + size]
        pos = nl + 1 + size + 1
    return out


def work_files(repo, paths, exts=None):
    """{path: bytes} of the working tree (tracked + untracked, not ignored) under the given prefixes."""
    names = git(repo, "ls-files", "--cached", "--others", "--exclude-standard", "--", *paths).splitlines()
    out = {}
    for n in sorted(set(names)):
        if exts and not n.lower().endswith(exts):
            continue
        p = os.path.join(repo, n)
        if os.path.isfile(p):
            with open(p, "rb") as f:
                out[n] = f.read()
    return out


# ---------------------------------------------------------------- build
def prepare_worktree(wt):
    """A fresh worktree misses what .gitignore keeps out of git but the build needs: MinHook's *.c / *.h
    (the '*.c' and '*.h' rules). Copied from the main checkout's dll\\third_party (ignored files only, so the
    worktree stays clean). Returns the number of files copied."""
    import shutil
    src_root = os.path.join(WORK, "dll", "third_party")
    n = 0
    for dp, _, fs in os.walk(src_root):
        for f in fs:
            s = os.path.join(dp, f)
            d = os.path.join(wt, "dll", "third_party", os.path.relpath(s, src_root))
            if not os.path.exists(d):
                os.makedirs(os.path.dirname(d), exist_ok=True)
                shutil.copyfile(s, d)
                n += 1
    return n


def reset_worktree(wt, target=None):
    """My own scratch worktree back to a clean HEAD of the main checkout, or to target (a commit), detached (never
    used on work\\ itself)."""
    if os.path.normcase(os.path.abspath(wt)) == os.path.normcase(WORK):
        raise SystemExit("refusing to reset the main checkout")
    top = git(wt, "rev-parse", "--show-toplevel").strip()
    if os.path.normcase(os.path.abspath(top)) == os.path.normcase(WORK):
        raise SystemExit("refusing to reset the main checkout")
    if os.path.exists(os.path.join(wt, ".git")) and git_rc(wt, "rev-parse", "-q", "--verify", "MERGE_HEAD")[0] == 0:
        git(wt, "merge", "--abort")    # a branch gate run that stopped inside its merge
    git(wt, "reset", "--hard", "-q")   # the previous gate run's staged files (in this worktree only)
    git(wt, "clean", "-fdq")           # untracked only; ignored files (MinHook sources) stay
    git(wt, "checkout", "-q", "-f", "--detach", target or head_commit(WORK))
    return head_commit(wt)


# ---------------------------------------------------------------- branches (Branch 2026-11-08)
def rev(repo, ref):
    """Full sha of a ref / commit, or None."""
    rc, out, _ = git_rc(repo, "rev-parse", "-q", "--verify", ref + "^{commit}")
    return out.strip() if rc == 0 and out.strip() else None


def team_branch(name):
    return TEAM_PREFIX + name.lower()


def team_branches(repo=None):
    """[(branch, tip sha)] of every team/* branch."""
    out = git(repo or WORK, "for-each-ref", "--format=%(refname:short) %(objectname)", "refs/heads/" + TEAM_PREFIX)
    return [tuple(l.split()) for l in out.splitlines() if l.strip()]


def worktree_of(branch, repo=None):
    """The folder where a branch is checked out, or None."""
    cur = None
    for l in git(repo or WORK, "worktree", "list", "--porcelain").splitlines():
        if l.startswith("worktree "):
            cur = os.path.normpath(l[9:])
        elif l.startswith("branch ") and l[7:] == "refs/heads/" + branch:
            return cur
    return None


def build(checkout, out, split=False, log=None, mp=False):
    """Run <checkout>\\dll\\build.bat into the absolute folder out (default or split build). Returns (ok, seconds,
    tail of the output). LPC.sym is copied from the main checkout's dll\\build when the checkout has none.
    mp (Train 2026-11-24): cl compiles the files of each cl call on all cores (CL=/MP in the environment; cl reads
    it as extra options, build.bat unchanged). Measured on the 16-core 9950X3D: default 104 -> 14 s, split 107 ->
    16 s, same DLL sizes byte for byte."""
    import time
    bat = os.path.join(checkout, "dll", "build.bat")
    os.makedirs(out, exist_ok=True)
    cmd = 'cmd /s /c ""%s" "%s"%s"' % (bat, out, " split" if split else "")
    env = None
    if mp:
        env = dict(os.environ)
        env["CL"] = ("/MP " + env.get("CL", "")).strip()
    t = time.time()
    r = subprocess.run(cmd, capture_output=True, cwd=os.path.join(checkout, "dll"), env=env)
    dt = time.time() - t
    text = (r.stdout + r.stderr).decode("utf-8", "replace")
    if log:
        with open(log, "w", encoding="utf-8") as f:
            f.write(text)
    ok = r.returncode == 0 and "FAILED" not in text
    sym = os.path.join(out, "LPC.sym")
    main_sym = os.path.join(WORK, "dll", "build", "LPC.sym")
    if ok and not os.path.exists(sym) and os.path.exists(main_sym):
        import shutil
        shutil.copyfile(main_sym, sym)
    errs = [l for l in text.splitlines() if re.search(r"\berror\b|FAILED", l)]
    tail = "\n".join((errs[:15] if errs else text.strip().splitlines()[-3:]))
    return ok, dt, tail


def build_both(checkout, outs, parallel=False, logs=None, mp=False):
    """The default and the split build of one checkout: outs = {"default": dir, "split": dir}. parallel (Train
    2026-11-24): both at once (build.bat runs one single-threaded cl per build, so two fit side by side; each writes
    only its own folder except LPC.sym, which build.bat regenerates into <checkout>\\dll\\build and copies: that one
    file is written again afterwards, once, so a race between the two can't leave a torn copy).
    Returns ({kind: (ok, seconds, tail)}, wall seconds)."""
    import shutil
    import threading
    import time
    logs = logs or {k: v + ".log" for k, v in outs.items()}
    res = {}
    t = time.time()
    if not parallel:
        for kind in ("default", "split"):
            res[kind] = build(checkout, outs[kind], kind == "split", log=logs[kind], mp=mp)
        return res, time.time() - t

    def one(kind):
        res[kind] = build(checkout, outs[kind], kind == "split", log=logs[kind], mp=mp)
    th = [threading.Thread(target=one, args=(k,)) for k in ("default", "split")]
    for x in th:
        x.start()
    for x in th:
        x.join()
    sym = os.path.join(checkout, "dll", "build", "LPC.sym")
    gen = os.path.join(checkout, "dll", "tools", "gen_symbols.py")
    if all(r[0] for r in res.values()) and os.path.exists(gen):
        subprocess.run([sys.executable, gen], capture_output=True, cwd=os.path.join(checkout, "dll"))
    src = sym if os.path.exists(sym) else os.path.join(WORK, "dll", "build", "LPC.sym")
    if os.path.exists(src):
        for kind, d in outs.items():
            if res[kind][0]:
                shutil.copyfile(src, os.path.join(d, "LPC.sym"))
    return res, time.time() - t


# ---------------------------------------------------------------- owner marks
# "// Visor 2026-11-05", "# Lumen2 2026-11-04:", "(Chime; Callsign 2026-11-05)", "// Stride2: 64 = S"
STOPWORDS = {"Chris", "WC", "Removed", "Measured", "Found", "Fixed", "Tested", "Seen", "Since", "Until", "Before",
             "After", "Added", "Changed", "Updated", "Built", "Note", "Notes", "Date", "Done", "Moved", "Made", "Was",
             "From", "On", "In", "At", "As", "Of", "Run", "Ran", "Started", "Stopped", "Today", "Job", "Round",
             "Steam", "Capcom", "Ghidra", "LP1", "LP2", "VS", "TODO", "FIXME", "NB", "Also", "Then", "Last", "First"}
MARK_DATE = re.compile(r"(?<![\w/\\.-])([A-Z][A-Za-z]+[0-9]?)(?:\s*\([^)]{0,20}\))?,?\s+(20\d\d-\d\d-\d\d)")
MARK_SHORT = re.compile(r"(?:(?://|#)\s*|\(|;\s*)([A-Z][A-Za-z]+[0-9]?)\s*[:;)]")
_known = None


def brief_table():
    """[(name, owns-text)] from the shared brief's teammates table (empty if the brief isn't there)."""
    p = os.path.join(SHARED_NOTES, "team-brief.md")
    rows = []
    try:
        for line in open(p, encoding="utf-8", errors="replace"):
            if not line.startswith("|") or line.startswith("|---") or line.startswith("| Name"):
                continue
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            if len(cells) >= 4 and re.match(r"^[A-Za-z][A-Za-z0-9]*$", cells[0]):
                rows.append((cells[0], cells[3]))
    except OSError:
        pass
    return rows


_marks = None


def known_names():
    """Teammate names an owner can be (Branch 2026-11-08, after the 11-07 "Fix" incident: a comment
    "Fix 2026-11-07" made "Fix" a teammate and the gate dropped Match's crash fix): ONLY the brief's teammates table
    plus the shared notes' <Name>.md files (every teammate leaves one; the brief's rule). Marks in the sources no
    longer add names: an unknown "<Word> 2026-.." mark is reported by unknown_marks() instead of being assigned."""
    global _known
    if _known is not None:
        return _known
    names = set(n for n, _ in brief_table())
    try:
        for f in os.listdir(SHARED_NOTES):
            b, e = os.path.splitext(f)
            if e.lower() == ".md" and re.match(r"^[A-Za-z][A-Za-z0-9]*$", b) and b not in ("team-brief", "lead-handover"):
                names.add(b[0].upper() + b[1:])
    except OSError:
        pass
    names -= STOPWORDS
    names.discard("Lead")
    _known = names
    return names


def unknown_marks(text, names=None):
    """'<Word> 20xx-xx-xx' marks in text whose word is no teammate (known_names) and no ordinary word (STOPWORDS):
    [(word, 'Word 2026-11-07')]. The gate and owners.py print these loudly; they never make an owner."""
    names = names or known_names()
    lower = {n.lower() for n in names}
    out = []
    for m in MARK_DATE.finditer(text):
        w = m.group(1)
        if w.lower() not in lower and w not in STOPWORDS and w != "Lead":
            item = (w, "%s %s" % (w, m.group(2)))
            if item not in out:
                out.append(item)
    return out


def mark_names(extra_texts=()):
    """The old, wide name set, for DISPLAY only (hooks.py's owner column of committed code): known_names() plus every
    '<Name> 2026-..-..' mark in the sources (Forge, Keel, Hearth ... who have no note file). Never used to stage."""
    global _marks
    if _marks is not None and not extra_texts:
        return _marks
    names = set(known_names())
    for root in ("dll/src", "lp1-port", "door", "gamecopy", "merge"):
        d = os.path.join(WORK, root)
        for dp, _, fs in os.walk(d):
            for f in fs:
                if not f.endswith((".cpp", ".h", ".py", ".ps1")):
                    continue
                try:
                    t = open(os.path.join(dp, f), encoding="utf-8", errors="replace").read()
                except OSError:
                    continue
                for m in re.finditer(r"(?://|#)[^\n]*?\b([A-Z][A-Za-z]+[0-9]?) 20\d\d-\d\d-\d\d", t):
                    names.add(m.group(1))
    for t in extra_texts:
        for m in MARK_DATE.finditer(t):
            names.add(m.group(1))
    names -= STOPWORDS
    names.discard("Lead")
    _marks = names
    return names


def canon(name, names=None):
    """Case-insensitive match of a name to a known teammate ('reel' -> 'Reel', 'snap2' -> 'Snap2')."""
    names = names or known_names()
    for n in names:
        if n.lower() == name.lower():
            return n
    return None


def marks_in(text, names=None, short=True):
    """Owner names marked in a piece of text, in order of appearance (dated marks first; short '// Name:' marks
    only when there's no dated one)."""
    names = names or known_names()
    lower = {n.lower(): n for n in names}
    out = []
    for m in MARK_DATE.finditer(text):
        n = lower.get(m.group(1).lower())
        if n and n not in out:
            out.append(n)
    if not out and short:
        for m in MARK_SHORT.finditer(text):
            n = lower.get(m.group(1).lower())
            if n and n not in out:
                out.append(n)
    return out


def file_owner_from_brief(path):
    """Owner of a file by the brief's 'Owns' column (path globs like src\\lp1\\lp1_events.*, lp1-port\\x.py)."""
    p = path.replace("\\", "/").lower()
    best = None
    for name, owns in brief_table():
        for tok in re.findall(r"`([^`]+)`", owns):
            t = tok.replace("\\", "/").lower().strip()
            if t.startswith("work/"):
                t = t[5:]
            if t.startswith("src/"):
                t = "dll/" + t
            if not t or " " in t:
                continue
            rx = "^(?:.*/)?" + re.escape(t).replace(r"\*", "[^/]*") + "$"
            if t.endswith("/"):
                rx = "^(?:.*/)?" + re.escape(t) + ".*$"
            if re.match(rx, p):
                if not best or len(t) > best[1]:
                    best = (name, len(t))
    return best[0] if best else None


# ---------------------------------------------------------------- function map
class FunctionMap:
    """LP2 function starts and names (work\\function-map\\function_map.csv; better names from rebuild\\tracker.csv)."""

    def __init__(self, work=WORK):
        import bisect
        self._bisect = bisect
        self.start = {}
        self.names = {}
        fm = os.path.join(work, "function-map", "function_map.csv")
        if not os.path.exists(fm):
            fm = os.path.join(WORK, "function-map", "function_map.csv")
        for r in csv.DictReader(open(fm, encoding="utf-8")):
            a = int(r["address"], 16)
            self.start[a] = int(r["size"] or 0)
            self.names[a] = (r["namespace"] + "::" if r["namespace"] else "") + r["name"]
        self.starts = sorted(self.start)
        self.tracker = {}
        tr = os.path.join(work, "rebuild", "tracker.csv")
        if os.path.exists(tr):
            for r in csv.DictReader(open(tr, encoding="utf-8")):
                try:
                    a = int(r["address"], 16)
                except ValueError:
                    continue
                self.tracker[a] = r
                n = r.get("name") or ""
                if n and not n.startswith("FUN_") and (a not in self.names or self.names[a].endswith("FUN_%08x" % a)
                                                        or "FUN_" in self.names[a]):
                    self.names[a] = n

    def is_start(self, a):
        return a in self.start

    def containing(self, a):
        i = self._bisect.bisect_right(self.starts, a) - 1
        if i < 0:
            return None
        s = self.starts[i]
        if a < s + max(self.start[s], 1):
            return s
        return None

    def name(self, a):
        if a in self.names:
            return self.names[a]
        s = self.containing(a)
        if s is not None:
            return "%s+0x%X" % (self.names.get(s, "FUN_%08x" % s), a - s)
        return "?"


def read_hooks_csv(work=WORK):
    """{address: [(files, effect, what)]} from rebuild\\hooks.csv."""
    out = {}
    p = os.path.join(work, "rebuild", "hooks.csv")
    if not os.path.exists(p):
        return out
    for r in csv.DictReader(open(p, encoding="utf-8", errors="replace")):
        a = (r.get("address") or "").strip()
        if not a.lower().startswith("0x"):
            continue
        try:
            a = int(a, 16)
        except ValueError:
            continue
        files = [f.strip().replace("\\", "/") for f in re.split(r"\s*\+\s*|;\s*", r.get("file") or "") if f.strip()]
        out.setdefault(a, []).append((files, r.get("effect") or "", r.get("what") or ""))
    return out
