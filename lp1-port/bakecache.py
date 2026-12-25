r"""Cache for slow, pure texture bakes, found by content (Turbo3, 2026-12-24).

stage_mod's own bake_cache.json goes by path and file time, so a fresh checkout (the merge train) or another target folder
(install.py after the train) bakes every lightmap again: s106 spent 255 of its 292 s there. Here the key is a SHA-256 over
everything the result depends on: the code that makes it (the module's source file and numpy's version) and every argument's
bytes. The same key can only give the same bytes, so the step itself still runs in full and only the baking is skipped.

    get(kind, module file, args, make)   -> the cached bytes, or make()'s (then stored)
    python bakecache.py                  -> entries and size of the folder

Folder: <project>\bake-cache (converted content: never in git); LPC_BAKE_CACHE=<folder> moves it, LPC_BAKE_CACHE=0 = off.
An entry holds its own SHA-256: a damaged one is baked again. An argument of a kind this file doesn't know, or a folder it
can't write to (the train's sandbox), means: bake, don't store. Nothing is ever deleted here.
"""
import hashlib, os, sys
import numpy as np

MAGIC = b"LPCBAKE1"
stats = {"hit": 0, "made": 0, "stored": 0}
_src = {}


def folder():
    v = os.environ.get("LPC_BAKE_CACHE")
    if v == "0":
        return None
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    return v or os.path.join(root, "bake-cache")


def _source(path):
    if path not in _src:
        with open(path, "rb") as f:
            _src[path] = hashlib.sha256(f.read()).digest()
    return _src[path]


def _feed(h, x):
    """x into the hash, with its type and length (two different argument lists never give the same stream)"""
    if x is None or isinstance(x, (bool, int, float, str)):
        b = repr(x).encode("utf-8")
        h.update(b"%s:%d:" % (type(x).__name__.encode(), len(b)) + b)
    elif isinstance(x, (bytes, bytearray)):
        h.update(b"bytes:%d:" % len(x))
        h.update(x)
    elif isinstance(x, np.ndarray) and x.dtype.kind in "biuf":
        h.update(("array:%s:%s:" % (x.dtype.str, x.shape)).encode())
        h.update(np.ascontiguousarray(x).tobytes())
    elif isinstance(x, (np.integer, np.floating, np.bool_)):
        h.update(("np:%s:%r:" % (x.dtype.str, x.item())).encode())
    elif isinstance(x, (tuple, list)):
        h.update(b"%s:%d:" % (type(x).__name__.encode(), len(x)))
        for y in x:
            _feed(h, y)
    elif isinstance(x, dict):
        h.update(b"dict:%d:" % len(x))
        for k, v in x.items():
            _feed(h, k)
            _feed(h, v)
    else:
        raise TypeError("no key for a %s" % type(x).__name__)


def key(kind, module_file, args):
    h = hashlib.sha256()
    for x in (kind, _source(module_file), _source(os.path.abspath(__file__)), np.__version__, sys.version, list(args)):
        _feed(h, x)
    return h.hexdigest()


def _path(d, k):
    return os.path.join(d, k[:2], k + ".bin")


def _load(p):
    try:
        with open(p, "rb") as f:
            raw = f.read()
    except OSError:
        return None
    n = len(MAGIC)
    if raw[:n] != MAGIC or hashlib.sha256(raw[n + 32:]).digest() != raw[n:n + 32]:
        return None
    return raw[n + 32:]


def _store(p, data):
    tmp = "%s.%d.tmp" % (p, os.getpid())
    try:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(tmp, "wb") as f:
            f.write(MAGIC + hashlib.sha256(data).digest() + data)
        os.replace(tmp, p)
        stats["stored"] += 1
    except OSError:
        pass


def get(kind, module_file, args, make):
    d = folder()
    p = None
    if d:
        try:
            p = _path(d, key(kind, module_file, args))
        except (TypeError, OSError):
            p = None
    data = _load(p) if p else None
    if data is not None:
        stats["hit"] += 1
        return data
    data = make()
    stats["made"] += 1
    if p:
        _store(p, data)
    return data


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    d_, n_, size = folder(), 0, 0
    for dp, _, fs in os.walk(d_ or ""):
        for f_ in fs:
            n_ += 1
            size += os.path.getsize(os.path.join(dp, f_))
    print("%s: %d entries, %.1f GB" % (d_, n_, size / 1e9))
