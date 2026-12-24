#!/usr/bin/env python3
"""Safety copies of notes\\, which is in no repo (Doors1 2026-12-24, after a script emptied notes\\engine\\rendering.md).

    python work\\merge\\notes_snapshot.py             copy notes\\ to notes-safe\\<date-time> if anything changed since the last copy
    python work\\merge\\notes_snapshot.py --check     only compare with the last copy and say what is wrong; writes nothing

train.py and install.py call it when they start (auto()); it never stops them. Every copy has a list of its files (MARK:
path -> size, sha1). Loud warning (also in notes-safe\\WARNINGS.txt), exit 1: a file is empty, is smaller than half of what it
was in the last copy, is gone, or can't be read. The copy from before a warning is kept for good: it has the good file.
Otherwise the newest KEEP copies stay, plus the last one of each day. Only folders with our MARK are ever removed, copies
made by hand stay. To get a note back: copy the file out of notes-safe\\<date-time>\\ (to a temporary name, then rename).
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import sys
import time

import mergelib as ml

NOTES = os.path.join(ml.ROOT, "notes")
SAFE = os.path.join(ml.ROOT, "notes-safe")
MARK = "_snapshot.json"
KEEP = 40
NAME = re.compile(r"^(\d{8})-\d{6}(-\d+)?$")


def _read(path):
    """A file's bytes; tries again for 2 s, a teammate may be replacing it right now. None: can't be read."""
    for _ in range(10):
        try:
            with open(path, "rb") as f:
                return f.read()
        except OSError:
            time.sleep(0.2)
    return None


def snapshots(safe):
    """[(name, mark)] of our own copies, oldest first."""
    out = []
    for n in sorted(os.listdir(safe)) if os.path.isdir(safe) else []:
        if NAME.match(n):
            try:
                with open(os.path.join(safe, n, MARK), encoding="utf-8") as f:
                    out.append((n, json.load(f)))
            except (OSError, ValueError):
                pass
    return out


def warnings(old, new, unread):
    """What looks like lost text: old / new = {path: [size, sha1]}."""
    w = ["%s can't be read" % p for p in unread]
    for p, (size, _) in sorted(new.items()):
        was = old.get(p, [0])[0]
        if not size and (was or p not in old):
            w.append("%s is EMPTY (was %d bytes)" % (p, was))
        elif size * 2 < was:
            w.append("%s SHRANK from %d to %d bytes" % (p, was, size))
    return w + ["%s is GONE (was %d bytes)" % (p, old[p][0]) for p in sorted(set(old) - set(new) - set(unread))]


def prune(safe, snaps, keep):
    """Our copies beyond the newest `keep`, except each day's last and those marked keep. Returns the names removed."""
    last_of_day = {n[:8]: n for n, _ in snaps}
    gone = [n for n, m in snaps[:-keep] if n != last_of_day[n[:8]] and not m.get("keep")]
    for n in gone:
        shutil.rmtree(os.path.join(safe, n))
    return gone


def snapshot(notes=NOTES, safe=SAFE, keep=KEEP, check=False, now=None, say=print):
    """Returns (name of the new copy or None, [warnings])."""
    data, unread = {}, []
    for d, _, files in os.walk(notes):
        for f in files:
            p = os.path.join(d, f)
            b = _read(p)
            rel = os.path.relpath(p, notes)
            if b is None:
                unread.append(rel)
            else:
                data[rel] = b
    if not data and not unread:
        raise OSError("%s has no files" % notes)
    new = {p: [len(b), hashlib.sha1(b).hexdigest()] for p, b in data.items()}
    snaps = snapshots(safe)
    old = snaps[-1][1]["files"] if snaps else {}
    warn = warnings(old, new, unread)
    name = None
    if new != old and not check:
        os.makedirs(safe, exist_ok=True)
        base = name = (now or datetime.datetime.now()).strftime("%Y%m%d-%H%M%S")
        n = 1
        while os.path.exists(os.path.join(safe, name)):
            n += 1
            name = "%s-%d" % (base, n)
        tmp = os.path.join(safe, "tmp-%d-%s" % (os.getpid(), name))
        for p, b in data.items():
            t = os.path.join(tmp, p)
            os.makedirs(os.path.dirname(t), exist_ok=True)
            with open(t, "wb") as f:
                f.write(b)
        with open(os.path.join(tmp, MARK), "w", encoding="utf-8") as f:
            json.dump({"files": new, "warnings": warn}, f)
        os.rename(tmp, os.path.join(safe, name))      # complete, or not there at all
        if warn and snaps:                            # the copy before the damage stays for good
            m = os.path.join(safe, snaps[-1][0], MARK)
            with open(m + ".new", "w", encoding="utf-8") as f:
                json.dump(dict(snaps[-1][1], keep=True), f)
            os.replace(m + ".new", m)
        gone = prune(safe, snapshots(safe), keep)
        say("notes: %d files copied to %s%s" % (len(new), os.path.join(safe, name), ", %d old copies removed" % len(gone) if gone else ""))
    else:
        say("notes: %s" % ("checked only" if check else "nothing changed since %s" % snaps[-1][0]))
    if warn:
        say("!" * 100)
        for x in warn:
            say("!!  NOTES WARNING: " + x)
        say("!!  last copy before this: %s" % (os.path.join(safe, snaps[-1][0]) if snaps else "none"))
        say("!" * 100)
        if name:
            with open(os.path.join(safe, "WARNINGS.txt"), "a", encoding="utf-8") as f:
                f.writelines("%s  %s  (copy before: %s)\n" % (name, x, snaps[-1][0] if snaps else "none") for x in warn)
    return name, warn


def auto(say=print):
    """For train.py and install.py: never raises."""
    try:
        return snapshot(say=say)
    except Exception as e:  # noqa: BLE001
        say("!!  NOTES WARNING: no safety copy of notes\\ made: %s" % e)
        return None, [str(e)]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="compare with the last copy, write nothing")
    a = ap.parse_args(argv)
    return 1 if snapshot(check=a.check)[1] else 0


if __name__ == "__main__":
    sys.exit(main())
