"""Room1 2026-12-23: steps.install_call_problem (the queue's "does the step run without --out?") on made-up converters in
a temp folder. python merge\\test_install_call.py (no arguments, ~10 s; no game, no queue)."""
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import safeargs  # noqa: E402
import steps  # noqa: E402

HEAD = "import argparse, os, sys, time\nap = argparse.ArgumentParser()\n"
WRITE = "os.makedirs(a.out, exist_ok=True)\nopen(os.path.join(a.out, 'x.txt'), 'w').write('x')\n"
CASES = [   # name, source, expected level
    ("default game folder", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\n" + WRITE, None),
    ("required=True (install.py adds --out)", "ap.add_argument('--out', required=True)\na = ap.parse_args()\n" + WRITE, None),
    ("still busy at the limit", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\ntime.sleep(60)\n", None),
    ("nothing to do", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\n", None),
    ("wants --out or --check (S411)", "ap.add_argument('--out')\nap.add_argument('--check', action='store_true')\na = ap.parse_args()\n"
     "if bool(a.out) == a.check:\n    ap.error('give --out <folder> or --check')\n" + WRITE, "ERROR"),
    ("own message, exit 1", "ap.add_argument('--out')\na = ap.parse_args()\nif not a.out:\n    sys.exit('needs --out')\n" + WRITE, "ERROR"),
    ("another fault", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\nraise ValueError('no such stage')\n", "NOTE"),
]


def main():
    failed = 0
    with tempfile.TemporaryDirectory() as t:
        game = os.path.join(t, "LP2")
        os.makedirs(os.path.join(game, "nativePC", "lpc"))
        for i, (name, src, want) in enumerate(CASES):
            with open(os.path.join(t, "c%d.py" % i), "w", encoding="utf-8") as f:
                f.write(HEAD + "GAME = %r\n" % os.path.join(game, "nativePC", "lpc") + src)
            got = steps.install_call_problem(t, "python c%d.py" % i, limit=4.0, protect=game)
            left = [x for _, _, fs in os.walk(game) for x in fs]
            ok = (got and got[0]) == want and not left
            failed += not ok
            print("%-5s %-40s %s%s" % ("ok" if ok else "FAIL", name, got or "takes the call", "; WROTE %s" % left if left else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    safeargs.check(__doc__)
    sys.exit(main())
