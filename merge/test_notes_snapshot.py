"""Doors1 2026-12-24: merge\\notes_snapshot.py on made-up notes in a temp folder (never the real ones).
python merge\\test_notes_snapshot.py (no arguments, a few seconds)."""
import argparse
import datetime
import inspect
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import install  # noqa: E402
import notes_snapshot as N  # noqa: E402
import train  # noqa: E402

BAD = []


def check(what, ok, got=""):
    print("  %s %s%s" % ("PASS" if ok else "FAIL", what, "" if ok else "   got: %r" % (got,)))
    if not ok:
        BAD.append(what)


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    with tempfile.TemporaryDirectory() as t:
        notes, safe = os.path.join(t, "notes"), os.path.join(t, "notes-safe")
        os.makedirs(os.path.join(notes, "engine"))
        clock = [datetime.datetime(2026, 1, 1, 8, 0, 0)]
        out = []

        def put(rel, text):
            with open(os.path.join(notes, rel), "wb") as f:
                f.write(text)

        def snap(minutes=1, **k):
            clock[0] += datetime.timedelta(minutes=minutes)
            del out[:]
            return N.snapshot(notes, safe, now=clock[0], say=out.append, **k)

        def names():
            return sorted(n for n in os.listdir(safe) if N.NAME.match(n))

        put("a.md", b"a" * 1000)
        put("engine\\r.md", b"line\r\n" * 1000)
        n1, w = snap()
        check("first copy, same bytes, folders too", n1 and not w and
              open(os.path.join(safe, n1, "engine", "r.md"), "rb").read() == b"line\r\n" * 1000, (n1, w))
        check("nothing changed: no new copy", snap() == (None, []) and names() == [n1], names())
        put("a.md", b"b" * 1000)
        check("same size, other text: a new copy", snap()[0] is not None and len(names()) == 2, names())
        put("a.md", b"b" * 501)
        check("a little more than half left: no warning", snap()[1] == [], out)
        put("a.md", b"b" * 250)
        good = names()[-1]
        check("less than half: warning", len(snap()[1]) == 1 and any("SHRANK from 501 to 250" in x for x in out), out)
        check("the copy before it is kept for good", json.load(open(os.path.join(safe, good, N.MARK)))["keep"] is True)
        put("engine\\r.md", b"")
        before = names()
        check("--check warns and writes nothing", len(snap(check=True)[1]) == 1 and names() == before, out)
        good2 = names()[-1]
        n, w = snap()
        check("empty: warning with the way back", len(w) == 1 and "EMPTY (was 6000 bytes)" in w[0] and any(good2 in x for x in out), out)
        check("the warning is in WARNINGS.txt", "EMPTY" in open(os.path.join(safe, "WARNINGS.txt")).read())
        os.remove(os.path.join(notes, "a.md"))
        check("gone: warning", any("a.md is GONE" in x for x in snap()[1]), out)

        by_hand = os.path.join(safe, "20260101-000000")          # looks like ours, has no MARK
        os.makedirs(by_hand)
        for i in range(30):                                      # 3 days, 10 copies each
            put("a.md", b"c" * (1000 + i))
            snap(minutes=144)
        left = names()
        put("a.md", b"d" * 2000)
        new = snap(keep=5)[0]
        after = names()
        days = {x[:8] for x in left}
        check("prune: the newest 5 stay", after[-5:] == (left + [new])[-5:], after)
        check("prune: each day's last stays", all(max(x for x in left + [new] if x[:8] == d) in after for d in days), after)
        check("prune: copies from before a warning stay", good in after and good2 in after, after)
        check("prune: the others are gone", len(after) < 15, after)
        check("a folder without our mark is never removed", os.path.isdir(by_hand))
        check("no half copies left", not [x for x in os.listdir(safe) if x.startswith("tmp")], os.listdir(safe))

        keep = N.snapshot
        N.snapshot = lambda **k: 1 / 0
        try:
            check("a fault never stops a train", N.auto(say=out.append)[1] and "no safety copy" in out[-1], out)
        finally:
            N.snapshot = keep
    for m, f in ((train, train._run), (install, install.run)):
        check("%s calls it" % m.__name__, "notes_snapshot.auto(" in inspect.getsource(f))
    print("PASS" if not BAD else "FAIL: %d" % len(BAD))
    return 1 if BAD else 0


if __name__ == "__main__":
    sys.exit(main())
