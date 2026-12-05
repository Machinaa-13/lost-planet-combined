"""Path sandbox for convert_all.py (Sweep, 2026-11-03). Python 3 stdlib only.

The LP1 converters in this folder hard-code where they read and write (source-files\\LP1, game\\LP2\\nativePC\\lpc,
work\\scratch\\<owner>\\... caches, a few D:\\Steam fallbacks). convert_all.py runs each converter in its own Python
process with this sandbox installed first, so no converter has to change:

  * every file-system call (open, os.stat / exists / isdir / listdir / scandir / walk / makedirs / replace / remove /
    utime ..., glob and shutil through them) gets its path translated by prefix rules;
  * the converters still *compute* the live paths, so whatever they embed in their outputs (manifests with absolute
    paths) comes out exactly as in a normal run -- that is what makes a staging run byte-comparable to the live tree;
  * writes may only land in the output tree or our side scratch (anything else raises PermissionError);
  * D:\\Steam is never touched: LP2's Steam folder maps to the LP2 copy (game\\LP2 or --lp2), LP1's to --lp1, and any
    other Steam path raises.

Rules (from the JSON in env LPC_SANDBOX, written by convert_all.py):
  lpc        game\\LP2\\nativePC\\lpc                -> the output tree (staging, or the live tree with --direct)
  lp1src     source-files\\LP1 (a flat folder)      -> the LP1 root given with --lp1: a flat folder is used as is; an
                                                     install (LostPlanetDX10.exe + nativePC\\ZZPack1|ZZPack2 ...) is
                                                     shown as a virtual flat folder (sNNN.arc from ZZPack1, core*.arc
                                                     / dNNxNN.arc from ZZPack2, message\\ from nativePC, the exe)
  lp1ref     game\\LP1ref\\nativePC                  -> <LP1 install>\\nativePC
  steam      D:\\Steam\\...\\Lost Planet 2 / lost planet extreme condition -> LP2 copy / LP1 install
  scratch    work\\scratch\\<x> (x != sweep)         -> work\\scratch\\sweep\\side\\<x> (teammates' caches and progress
                                                     files are neither read nor written: a hermetic run, like a
                                                     friend's PC that has none of them)
Every translated read of an lpc path that is missing in the output tree but present in the live tree is recorded
("live-only inputs": a converter reading something no earlier step produced) in the step's sandbox report.
"""
import atexit, builtins, io, json, ntpath, os, shutil, sys

_orig = {}
_cfg = None
_rules = []           # (lower prefix, real prefix, target prefix, kind)
_write_ok = []        # lower prefixes where writes are allowed
_write_deny = []      # lower prefixes where writes are refused even inside _write_ok (build_all: --lp1)
_report = dict(translated={}, live_only_inputs=[], blocked=[], outside_writes=[], needs_scratch_dirs=[])
_live_only = set()
_vflat = None         # virtual flat LP1 dir: (lower prefix, {lower name: real path}, [names])
_work_reads = set()   # build_all: files read under the scripts' own work folder (kind "work")
_writes = set()       # build_all: files written under cfg["out"] (relative)
_out_low = None
_last_kind = None     # rule kind of the last translated path (build_all: missing inputs by kind)
# build_all --jobs (BuildAll 2026-12-04): every path a step touches in the shared mutable trees (--out = "o:", the side
# scratch = "s:"), relative + lower case -> modes: r read / stat / exists, w write / replace / remove, d directory
# created (only when it did not exist), l directory listed. build_all derives the step order graph from these.
_acc = {}
_acc_roots = []       # (lower prefix, tag)
INPUT_KINDS = ("lp1src", "vflat", "lp1ref", "lp2", "lp2src", "steam", "shared", "deny")


def _norm(p):
    return ntpath.normpath(ntpath.join(os.getcwd(), p)) if not ntpath.isabs(p) else ntpath.normpath(p)


def _acc_add(path, mode):
    low = path.lower()
    for pre, tag in _acc_roots:
        if low.startswith(pre + "\\"):
            k = tag + low[len(pre) + 1:]
            m = _acc.get(k, "")
            if mode not in m:
                _acc[k] = m + mode
            return
        if low == pre:
            m = _acc.get(tag, "")
            if mode not in m:
                _acc[tag] = m + mode
            return


def tr(p, write=False, record=False, acc=None):
    """Translate one path (str / PathLike); ints (fds) and bytes pass unchanged. acc: the access mode to record
    (None = r / w from write, "" = none)."""
    if isinstance(p, int) or isinstance(p, bytes) or p is None:
        return p
    try:
        s = os.fspath(p)
    except TypeError:
        return p
    if isinstance(s, bytes):
        return p
    full = _norm(s)
    low = full.lower()
    out = None
    for pre, real, tgt, kind in _rules:
        if low == pre or low.startswith(pre + "\\"):
            if kind == "block":
                _report["blocked"].append(full)
                raise PermissionError("lpc_sandbox: %s is off limits (never touch D:\\Steam)" % full)
            rest = full[len(pre):]
            if kind == "vflat":
                out = _vflat_path(rest)
            elif kind in ("keep", "work"):
                out = full
                if kind == "work" and not write and len(_work_reads) < 5000:
                    _work_reads.add(full)     # build_all: which files of the scripts' folder a step reads
            else:
                out = tgt + rest
            if kind == "deny":
                # build_all (BuildAll 2026-12-04): a dev-only place a tester doesn't have (game\<copies>, the rest of
                # source-files ...): shown as a missing folder, writes refused; every path tried is reported
                d = _report.setdefault("denied", [])
                if len(d) < 300 and full not in d:
                    d.append(full)
            _report["translated"][kind] = _report["translated"].get(kind, 0) + 1
            if kind == "lpc" and record and _cfg.get("live_lpc") and not _orig["exists"](out):
                live = _cfg["live_lpc"] + full[len(pre):]
                if _orig["exists"](live) and live.lower() not in _live_only:
                    _live_only.add(live.lower())
                    _report["live_only_inputs"].append(full[len(pre):].lstrip("\\"))
            break
    global _last_kind
    _last_kind = kind if out is not None else None
    if write and out is not None and kind == "scratch":
        d = ntpath.dirname(out)
        if not _orig["isdir"](d):
            # a converter writing into a dev-only scratch folder it never creates: on a fresh PC (the shell) this
            # would fail; created here so the run goes on, and reported
            _report.setdefault("needs_scratch_dirs", []).append(full)
            _orig["makedirs"](d, 0o777, True)
    if write:
        chk = (out or full).lower()
        if _out_low and chk.startswith(_out_low + "\\") and not chk.endswith(".tmp"):
            _writes.add((out or full)[len(_out_low) + 1:])     # build_all: which step wrote which file
        if any(chk == w or chk.startswith(w + "\\") for w in _write_deny) or \
                not any(chk == w or chk.startswith(w + "\\") for w in _write_ok):
            _report["outside_writes"].append(out or full)
            raise PermissionError("lpc_sandbox: write outside the output tree / side scratch refused: %s" % (out or full))
    if _acc_roots and acc != "":
        _acc_add(out or full, acc or ("w" if write else "r"))
    return out if out is not None else p


def _vflat_path(rest):
    """source-files\\LP1<rest> -> the install's real file."""
    rest = rest.lstrip("\\")
    if not rest:
        return _vflat[0]
    first, _, tail = rest.partition("\\")
    real = _vflat[1].get(first.lower())
    if real is None:
        real = ntpath.join(_vflat[0], first)     # nonexistent: points into the install root
    return ntpath.join(real, tail) if tail else real


def _is_vflat_dir(p):
    if _vflat is None or isinstance(p, (int, bytes)):
        return False
    try:
        full = _norm(os.fspath(p)).lower()
    except TypeError:
        return False
    return full == _vflat[3]


class _Entry:
    def __init__(self, vdir, name, real):
        self.name, self.path, self._real = name, ntpath.join(vdir, name), real

    def is_dir(self, follow_symlinks=True):
        return _orig["isdir"](self._real)

    def is_file(self, follow_symlinks=True):
        return _orig["isfile"](self._real)

    def is_symlink(self):
        return False

    def stat(self, follow_symlinks=True):
        return _orig["stat"](self._real)

    def __fspath__(self):
        return self.path


class _Scan:
    def __init__(self, items):
        self._it = iter(items)

    def __iter__(self):
        return self

    def __next__(self):
        return next(self._it)

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False

    def close(self):
        pass


def _writing_mode(mode):
    return any(c in mode for c in "wax+")


def install(cfg):
    """Patch the file-system entry points. cfg: dict from convert_all.py (see module doc)."""
    global _cfg, _vflat, _out_low
    _cfg = cfg
    _out_low = _norm(cfg["out"]).lower() if cfg.get("out") else None
    for k, v in dict(open=builtins.open, os_open=os.open, stat=os.stat, lstat=os.lstat, exists=os.path.exists,
                     lexists=os.path.lexists, isfile=os.path.isfile, isdir=os.path.isdir, listdir=os.listdir,
                     scandir=os.scandir, mkdir=os.mkdir, makedirs=os.makedirs, remove=os.remove, unlink=os.unlink,
                     rmdir=os.rmdir, replace=os.replace, rename=os.rename, utime=os.utime, chmod=os.chmod,
                     getmtime=os.path.getmtime, getsize=os.path.getsize).items():
        _orig[k] = v
    for r in cfg["rules"]:
        _rules.append((_norm(r["from"]).lower(), _norm(r["from"]), _norm(r["to"]) if r.get("to") else "", r["kind"]))
    _rules.sort(key=lambda r: -len(r[0]))       # longest prefix first
    _write_ok.extend(_norm(w).lower() for w in cfg["write_ok"])
    _write_deny.extend(_norm(w).lower() for w in cfg.get("write_deny", []))
    for tag, root in (("o:", cfg.get("out")), ("s:", cfg.get("side"))):
        if root:
            _acc_roots.append((_norm(root).lower(), tag))
    if cfg.get("vflat"):
        root = _norm(cfg["vflat"]["root"])
        names = {}
        for d in cfg["vflat"]["dirs"]:             # earlier dirs win (ZZPack1 before ZZPack2 ...)
            if _orig["isdir"](d):
                for n in _orig["listdir"](d):
                    names.setdefault(n.lower(), (n, ntpath.join(d, n)))
        for n, real in cfg["vflat"].get("extra", {}).items():
            names[n.lower()] = (n, real)
        src = [r for r in _rules if r[3] == "vflat"][0]
        _vflat = (root, {k: v[1] for k, v in names.items()}, sorted(v[0] for v in names.values()), src[0])

    def p_open(file, mode="r", *a, **k):
        w = _writing_mode(mode)
        t = tr(file, w, record=not w)
        try:
            return _orig["open"](t, mode, *a, **k)
        except FileNotFoundError:
            # an input the given LP1 / LP2 folders don't have (build_all reports them; the converter decides)
            if not w and _last_kind in INPUT_KINDS:
                m = _report.setdefault("missing_inputs", [])
                s = "%s: %s" % (_last_kind, os.fspath(file))
                if len(m) < 300 and s not in m:
                    m.append(s)
            raise

    def p_os_open(path, flags, *a, **k):
        w = bool(flags & (os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_APPEND | os.O_TRUNC))
        return _orig["os_open"](tr(path, w), flags, *a, **k)

    def one(name, write=False):
        f = _orig[name]

        def g(path, *a, **k):
            return f(tr(path, write), *a, **k)
        g.__name__ = name
        return g

    def p_listdir(path="."):
        if _is_vflat_dir(path):
            return list(_vflat[2])
        return _orig["listdir"](tr(path, acc="l"))

    def p_scandir(path="."):
        if _is_vflat_dir(path):
            vdir = os.fspath(path)
            return _Scan([_Entry(vdir, n, _vflat[1][n.lower()]) for n in _vflat[2]])
        return _orig["scandir"](tr(path, acc="l"))

    def p_isdir(path):
        if _is_vflat_dir(path):
            return True
        return _orig["isdir"](tr(path))

    def p_exists(path):
        if _is_vflat_dir(path):
            return True
        return _orig["exists"](tr(path))

    def p_replace(src, dst, *a, **k):
        return _orig["replace"](tr(src, True), tr(dst, True), *a, **k)

    def p_rename(src, dst, *a, **k):
        return _orig["rename"](tr(src, True), tr(dst, True), *a, **k)

    def _new_dirs(t):
        d = t
        while _acc_roots and d and not _orig["isdir"](d):
            _acc_add(d, "d")
            up = ntpath.dirname(d)
            if up == d:
                break
            d = up

    def p_makedirs(name, mode=0o777, exist_ok=False):
        t = tr(name, True, acc="")
        _new_dirs(t)
        return _orig["makedirs"](t, mode, exist_ok)

    def p_mkdir(path, *a, **k):
        t = tr(path, True, acc="")
        _new_dirs(t)
        return _orig["mkdir"](t, *a, **k)

    builtins.open = p_open
    io.open = p_open
    os.open = p_os_open
    os.stat = one("stat")
    os.lstat = one("lstat")
    os.path.exists = p_exists
    os.path.lexists = one("lexists")
    os.path.isfile = one("isfile")
    os.path.isdir = p_isdir
    os.listdir = p_listdir
    os.scandir = p_scandir
    os.mkdir = p_mkdir
    os.makedirs = p_makedirs
    os.remove = one("remove", True)
    os.unlink = one("unlink", True)
    os.rmdir = one("rmdir", True)
    os.replace = p_replace
    os.rename = p_rename
    os.utime = one("utime", True)
    os.chmod = one("chmod", True)
    os.path.getmtime = one("getmtime")
    os.path.getsize = one("getsize")
    shutil.os = os                      # (shutil looks os.* up at call time; kept explicit)
    # Python 3.12's shutil.copy2 / copytree copy with _winapi.CopyFile2, which takes the raw paths and so bypassed
    # every rule above (Kit 2026-12-04: lp1_effects' backup copy into work\scratch failed on a --resume rerun)
    w = getattr(shutil, "_winapi", None)
    if w is not None and hasattr(w, "CopyFile2"):
        class _WinapiShim:
            def __getattr__(self, n):
                return getattr(w, n)

            def CopyFile2(self, src, dst, flags, *a, **k):
                return w.CopyFile2(tr(src), tr(dst, True), flags, *a, **k)
        shutil._winapi = _WinapiShim()
    if cfg.get("report"):
        atexit.register(_save_report)


def _save_report():
    try:
        rep = dict(_report)
        rep["live_only_inputs"] = sorted(set(rep["live_only_inputs"]))[:500]
        rep["outside_writes"] = sorted(set(rep["outside_writes"]))[:200]
        if _out_low:
            rep["writes"] = sorted(_writes)
        if _acc_roots:
            rep["acc"] = dict(sorted(_acc.items()))
        if _work_reads or any(r[3] == "work" for r in _rules):
            base = [r[1] for r in _rules if r[3] == "work"]
            rep["work_reads"] = sorted(_work_reads)
            rep["work_modules"] = sorted({m.__file__ for m in list(sys.modules.values())
                                         if getattr(m, "__file__", None) and base and
                                         m.__file__.lower().startswith(ntpath.dirname(base[0]).lower() + "\\")})
        with _orig["open"](_cfg["report"], "w", encoding="utf-8") as f:
            json.dump(rep, f, indent=1)
    except Exception as e:  # noqa
        sys.stderr.write("lpc_sandbox: report not written: %s\n" % e)
