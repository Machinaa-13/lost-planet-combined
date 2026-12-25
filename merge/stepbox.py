"""Runs one install step (a converter) in a write sandbox, for the merge train (Pipeline2, 2026-12-02).

    python merge\\stepbox.py --report <file.json> --write-root <dir> [--write-root <dir> ...] --protect <dir>
                             -- <script.py> <args ...>

The train runs --manual install steps (env_mod, stage_mod, lp1_mirror build, lp1_demo_scenery ...: steps that read and
rewrite files already in the game's nativePC\\lpc) into its smoke copy, whose lpc files are HARD LINKS into Chris's
game\\LP2. A plain run would write through those links into his game. This wrapper runs the script in this Python
process (runpy) under an audit hook (sys.addaudithook, PEP 578) that sees every file open / rename / remove first:
  - copy-on-write: a write-open of an existing file with more than one hard link first replaces it with a private copy
    (copy + os.replace), so the write lands in the copy's own file and game\\LP2's stays as it was
  - writes (open for writing, rename / replace / remove / link / chmod / utime / truncate) are allowed only under the
    --write-root folders (the smoke copy's nativePC\\lpc, the step's own checkout, the temp folder); anything under
    --protect (game\\LP2) or elsewhere is refused (PermissionError: the step fails, the report says "sandbox")
  - subprocesses are refused (their writes couldn't be watched)
  - records: files written (outputs), files read, reads of missing files (inputs the step needed and didn't find),
    reads outside the checkout / the game folders (e.g. another checkout's work\\scratch: not there on a clean
    checkout), refusals; removed: files it deleted; probed: files under --protect it only asked about (os.path.exists,
    os.stat ...: Python has no audit event for those, so the functions themselves are wrapped); listed: folders under
    --protect it listed
The report (JSON) is written at the end, also when the script raises or exits. Exit code = the script's.
Limits: C code that opens files without Python's io (none of our converters) isn't seen; the train also compares
game\\LP2's lpc before / after every manual step (steps.py) as a second check.
"""
import json
import os
import runpy
import shutil
import sys
import tempfile
import threading

_tl = threading.local()
REP = {"probed": [], "listed": [], "removed": [], "written": [], "read": [], "missing": [], "outside_reads": [], "refused": [], "cow": [], "subprocess": [],
       "exit": None, "error": None}


def _norm(p):
    try:
        return os.path.normcase(os.path.abspath(os.fsdecode(p)))
    except (TypeError, ValueError):
        return None


def _raw(p):
    """The path as the step wrote it (absolute, its own upper / lower case: the report's paths are copied by name)."""
    try:
        return os.path.abspath(os.fsdecode(p))
    except (TypeError, ValueError):
        return str(p)


def _under(p, roots):
    return any(p == r or p.startswith(r.rstrip("\\/") + os.sep) for r in roots)


class Box:
    def __init__(self, write_roots, protect, read_ok):
        self.write_roots = [_norm(r) for r in write_roots]
        self.protect = [_norm(r) for r in protect]
        self.read_ok = [_norm(r) for r in read_ok]
        self.seen_w, self.seen_r, self.seen_p = set(), set(), set()

    def refuse(self, what, p):
        REP["refused"].append("%s %s" % (what, p))
        raise PermissionError("stepbox: %s refused: %s (the merge train's sandbox: writes only into %s)" % (
            what, p, ", ".join(self.write_roots)))

    def check_write(self, what, p):
        if p is None:
            return
        if _under(p, self.protect) or not _under(p, self.write_roots):
            self.refuse(what, p)
        rp = os.path.normcase(os.path.realpath(p))   # a junction / symlink into game\LP2
        if rp != p and (_under(rp, self.protect) or not _under(rp, self.write_roots)):
            self.refuse(what, "%s (-> %s)" % (p, rp))

    def cow(self, p):
        """p has other hard links: give it its own copy first."""
        try:
            st = os.stat(p)
        except OSError:
            return
        if st.st_nlink <= 1:
            return
        tmp = p + ".stepbox-cow"
        shutil.copyfile(p, tmp)
        shutil.copystat(p, tmp)
        os.replace(tmp, p)
        REP["cow"].append(p)

    def probe(self, path):
        if getattr(_tl, "busy", False) or isinstance(path, int):
            return
        p = _norm(path)
        if p and p not in self.seen_p and _under(p, self.protect):
            self.seen_p.add(p)
            REP["probed"].append(_raw(path))

    def watch_probes(self):
        def wrap(fn):
            def asked(path, *a, **k):
                self.probe(path)
                return fn(path, *a, **k)
            asked.__name__ = getattr(fn, "__name__", "asked")
            for s in (os.supports_dir_fd, os.supports_fd, os.supports_follow_symlinks):
                if fn in s:
                    s.add(asked)
            return asked
        for mod, names in ((os, ("stat", "lstat", "access")),
                           (os.path, ("exists", "lexists", "isfile", "isdir", "getsize", "getmtime"))):
            for n in names:
                setattr(mod, n, wrap(getattr(mod, n)))

    def hook(self, event, args):
        if getattr(_tl, "busy", False):
            return
        _tl.busy = True
        try:
            self._hook(event, args)
        finally:
            _tl.busy = False

    def _hook(self, event, args):
        if event == "open":
            path, mode, flags = (list(args) + [None, None, None])[:3]
            if isinstance(path, int) or path is None:
                return
            p = _norm(path)
            if p is None:
                return
            if isinstance(mode, str):
                writing = any(c in mode for c in "wax+")
            else:
                writing = bool((flags or 0) & (os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND))
            if writing:
                self.check_write("write", p)
                if os.path.exists(p):
                    self.cow(p)
                if p not in self.seen_w:
                    self.seen_w.add(p)
                    REP["written"].append(_raw(path))
            else:
                if p not in self.seen_r:
                    self.seen_r.add(p)
                    if not os.path.exists(p):
                        REP["missing"].append(_raw(path))
                    else:
                        REP["read"].append(_raw(path))
                        if not _under(p, self.read_ok):
                            REP["outside_reads"].append(_raw(path))
        elif event in ("os.rename", "os.replace"):
            src, dst = _norm(args[0]), _norm(args[1])
            self.check_write(event, src)
            self.check_write(event, dst)
            if dst and dst not in self.seen_w:
                self.seen_w.add(dst)
                REP["written"].append(_raw(args[1]))
        elif event in ("os.remove", "os.rmdir", "os.truncate", "os.chmod", "os.utime", "os.mkdir", "shutil.rmtree"):
            a0 = args[0] if args else None
            if isinstance(a0, int) or a0 is None:
                return
            p = _norm(a0)
            self.check_write(event, p)
            if event == "os.remove" and p and os.path.exists(p):
                REP["removed"].append(_raw(a0))
            if event in ("os.truncate", "os.chmod", "os.utime") and p and os.path.exists(p):
                self.cow(p)
        elif event in ("os.link", "os.symlink"):
            self.check_write(event, _norm(args[1]))
        elif event in ("subprocess.Popen", "os.system", "os.startfile", "os.spawn", "os.exec", "os.posix_spawn"):
            REP["subprocess"].append(repr(args)[:300])
            REP["refused"].append("%s %s" % (event, repr(args)[:200]))
            raise PermissionError("stepbox: %s refused (the merge train's sandbox can't watch another program's "
                                  "writes)" % event)
        elif event in ("os.listdir", "os.scandir"):
            a0 = args[0] if args else None
            if isinstance(a0, (str, bytes)) or hasattr(a0, "__fspath__"):
                p = _norm(a0)
                if p and p not in self.seen_p and _under(p, self.protect) and os.path.exists(p):
                    REP["listed"].append(_raw(a0))
                if p and not os.path.exists(p) and p not in self.seen_r:
                    self.seen_r.add(p)
                    REP["missing"].append(_raw(a0))


def main(argv):
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--report", required=True)
    ap.add_argument("--write-root", action="append", default=[])
    ap.add_argument("--protect", action="append", default=[])
    ap.add_argument("--read-ok", action="append", default=[])
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    a = ap.parse_args(argv)
    cmd = a.cmd[1:] if a.cmd and a.cmd[0] == "--" else a.cmd
    if not cmd:
        ap.error("no script")
    script = os.path.abspath(cmd[0])
    report = os.path.abspath(a.report)
    box = Box(a.write_root + [tempfile.gettempdir(), os.path.dirname(report)], a.protect,
              a.read_ok + [os.path.dirname(os.path.dirname(script)), sys.prefix, sys.base_prefix,
                           os.path.dirname(os.__file__), os.path.dirname(os.path.abspath(__file__))])
    sys.argv = [script] + cmd[1:]
    sys.path.insert(0, os.path.dirname(script))
    box.watch_probes()
    sys.addaudithook(box.hook)
    rc = 0
    try:
        runpy.run_path(script, run_name="__main__")
    except SystemExit as e:
        rc = e.code if isinstance(e.code, int) else (0 if e.code is None else 1)
        if not isinstance(e.code, int) and e.code is not None:
            print(e.code, file=sys.stderr)
    except BaseException as e:  # noqa: BLE001
        import traceback
        traceback.print_exc()
        REP["error"] = "%s: %s" % (type(e).__name__, e)
        rc = 1
    REP["exit"] = rc
    _tl.busy = True   # the report itself isn't watched
    with open(report, "w", encoding="utf-8") as f:
        json.dump(REP, f, indent=1)
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(rc)


if __name__ == "__main__":
    main(sys.argv[1:])
