"""The one way our tools write a file into a game folder's nativePC\\lpc (Turbo3 2026-12-24). Python 3 stdlib only.

Why: the lpc files of the game copies (LP2b..LP2z) are HARD LINKS to game\\LP2's. open(path, "wb") on such a file writes
through the link: into Chris's game and into every other copy (2026-12-24: lp1_hud.py --copy LP2x did it to 13 folders).
Here the bytes always go into a new file next to the target; only when it is complete does os.replace put it in the
target's place. The other copies keep their old file, and a converter that fails half-way leaves the old file whole.

    import lpcio
    with lpcio.open(path, "wb") as f:       any mode with w / a / x / +, same arguments as open(); a / r+ start from a
        f.write(data)                       copy of the old file. np.save(f, a), im.save(f, "PNG"), csv.writer(f) work.
    lpcio.write(path, data)                 bytes, or text (encoding= / newline= as for open)
    lpcio.dump(obj, path, indent=1)         json
    lpcio.copyfile(src, path)               shutil.copyfile (copy2(src, path) keeps the date too)

An exception inside the `with` throws the new file away. An empty file never replaces one with content (allow_empty=True
when that is meant). Without `with`, call close(): a file that is only forgotten is thrown away with a warning.
gamecopy\\lpcguard_test.py checks that no converter writes any other way.
"""
import builtins
import json
import os
import shutil
import sys

SUFFIX = ".tmp"      # lpc_sandbox.py knows this ending


def _size(p):
    try:
        return os.stat(p).st_size
    except OSError:
        return None


class _New:
    """A file object for the new file; close() puts it in place."""

    def __init__(self, path, mode, allow_empty, a, k):
        self._f = None
        self.path = os.fspath(path)
        self.tmp = self.path + SUFFIX
        self._empty_ok = allow_empty
        if "x" in mode and os.path.exists(self.path):
            raise FileExistsError("lpcio: %s exists (mode %s)" % (self.path, mode))
        if os.path.exists(self.tmp):
            os.remove(self.tmp)          # a stopped run's rest: may itself be a hard link by now
        if "r" in mode or ("a" in mode and os.path.exists(self.path)):
            shutil.copyfile(self.path, self.tmp)
        self._f = builtins.open(self.tmp, mode, *a, **k)

    def __getattr__(self, n):
        return getattr(self.__dict__["_f"], n)

    def __iter__(self):
        return iter(self._f)

    def __enter__(self):
        return self

    def __exit__(self, et, ev, tb):
        if et is None:
            self.close()
        else:
            self.discard()
        return False

    def discard(self):
        f, self._f = self._f, None
        if f is None:
            return
        try:
            f.close()
        except OSError:
            pass
        try:
            os.remove(self.tmp)
        except OSError:
            pass

    def close(self):
        f = self._f
        if f is None:
            return
        try:
            f.flush()
            want = os.fstat(f.fileno()).st_size
            f.close()
            got, old = _size(self.tmp), _size(self.path)
            if got != want:
                raise OSError("lpcio: %s has %s bytes, written %d: %s left as it was" % (self.tmp, got, want, self.path))
            if not got and old and not self._empty_ok:
                raise ValueError("lpcio: the new %s is empty, the old one has %d bytes: left as it was" % (self.path, old))
            os.replace(self.tmp, self.path)
        except BaseException:
            self.discard()
            raise
        self._f = None

    def __del__(self):
        if self.__dict__.get("_f") is not None:
            sys.stderr.write("lpcio: %s was never closed: thrown away, the old file stays (use `with`)\n" % self.path)
            self.discard()


def open(path, mode="wb", *a, allow_empty=False, **k):    # noqa: A001  (on purpose the same name as the builtin)
    if not any(c in mode for c in "wax+"):
        return builtins.open(path, mode, *a, **k)
    return _New(path, mode, allow_empty, a, k)


def write(path, data, encoding="utf-8", newline=None, allow_empty=False):
    if isinstance(data, str):
        with open(path, "w", encoding=encoding, newline=newline, allow_empty=allow_empty) as f:
            f.write(data)
    else:
        with open(path, "wb", allow_empty=allow_empty) as f:
            f.write(data)


def dump(obj, path, encoding="utf-8", newline=None, **k):
    with open(path, "w", encoding=encoding, newline=newline) as f:
        json.dump(obj, f, **k)


def copyfile(src, path):
    with builtins.open(src, "rb") as s, open(path, "wb", allow_empty=True) as f:
        shutil.copyfileobj(s, f, 1 << 20)


def copy2(src, path):
    copyfile(src, path)
    shutil.copystat(src, path)
