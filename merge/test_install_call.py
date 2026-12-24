"""Room1 2026-12-23: the one rule for a converter's target. It has game\\LP2 as its default, or it declares --out as
required and the install names game\\LP2. Made-up converters of both kinds, and wrong ones, in a temp folder:
  1. the queue's check (steps.install_call_problem) takes the good ones, refuses the others, writes nothing
  2. install.py's own run_step and the train's command line really run both kinds, each into the right folder
  3. lp1_demo_post.py (no default) writes nothing without --out, and passes both calls' checks
python merge\\test_install_call.py (no arguments, ~15 s; no game, no queue)."""
import os
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import install  # noqa: E402
import safeargs  # noqa: E402
import steps  # noqa: E402
import train  # noqa: E402

HEAD = "import argparse, os, sys, time\nap = argparse.ArgumentParser()\n"
WRITE = "os.makedirs(a.out, exist_ok=True)\nopen(os.path.join(a.out, 'x.txt'), 'w').write('x')\n"
CASES = [   # name, source, expected level
    ("default game folder", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\n" + WRITE, None),
    ("required=True (install.py adds --out)", "ap.add_argument('--out', required=True)\na = ap.parse_args()\n" + WRITE, None),
    ("required unless --list (install.py adds it)", "ap.add_argument('--out', help='folder '\n    '(required unless --list)')\n"
     "ap.add_argument('--list', action='store_true')\na = ap.parse_args()\nif bool(a.out) == a.list:\n    ap.error('give --out')\n" + WRITE, None),
    ("still busy at the limit", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\ntime.sleep(60)\n", None),
    ("nothing to do", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\n", None),
    ("wants --out or --check (S411)", "ap.add_argument('--out')\nap.add_argument('--check', action='store_true')\na = ap.parse_args()\n"
     "if bool(a.out) == a.check:\n    ap.error('give --out <folder> or --check')\n" + WRITE, "ERROR"),
    ("own message, exit 1", "ap.add_argument('--out')\na = ap.parse_args()\nif not a.out:\n    sys.exit('needs --out')\n" + WRITE, "ERROR"),
    ("another fault", "ap.add_argument('--out', default=GAME)\na = ap.parse_args()\nraise ValueError('no such stage')\n", "NOTE"),
]


def both_calls(t, game, script, name):
    """The real calls: install.py into the (made-up) game folder, the train into its own."""
    lpc, box = os.path.join(game, "nativePC", "lpc"), os.path.join(t, "train-data")
    ins = install.Install(types.SimpleNamespace(target="LP2"))
    ins.out = os.path.join(t, "log")
    real, train.lpc_dir = train.lpc_dir, lambda copy: lpc
    try:
        rc, last, _ = ins.run_step(0, install.Step("python " + script, "data", "x", 0), t)
    finally:
        train.lpc_dir = real
    x = os.path.join(lpc, "x.txt")
    in_game = os.path.exists(x)
    if in_game:
        os.remove(x)
    r = subprocess.run(train.data_cmdline("python " + script, box), cwd=t, capture_output=True, creationflags=0x08000000)
    y = os.path.join(box, "x.txt")
    in_box = os.path.exists(y) and not os.path.exists(x)
    if os.path.exists(y):
        os.remove(y)
    ok = rc == 0 and in_game and r.returncode == 0 and in_box
    print("%-5s   install (rc %s, in the game folder: %s), train (rc %s, only in its folder: %s)%s" % (
        "ok" if ok else "FAIL", rc, in_game, r.returncode, in_box, "" if rc == 0 else " " + str(last)))
    return ok


def demo_post():
    """lp1_demo_post.py: never a target of its own (the accident of 12-22)."""
    work, rel = os.path.dirname(HERE), "lp1-port/lp1_demo_post.py"
    bad = []
    for args in ([], ["d22x00"], ["--install"], ["--out", "LP2"], ["--list", "--out", "LP2b"]):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:   # in the sandbox: even a wrong tool can't write
            r = subprocess.run([sys.executable, steps.BOX, "--report", os.path.join(tmp, "r.json"), "--protect",
                                os.path.join(steps.ml.GAME, "LP2"), "--", os.path.join(work, rel)] + args, capture_output=True,
                               cwd=work, creationflags=0x08000000, env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1", TEMP=tmp, TMP=tmp))
        if r.returncode != 2:
            bad.append("%s: exit %s" % (args, r.returncode))
    if not install.needs_out(rel, work):
        bad.append("install.py doesn't name its target")
    p = steps.install_call_problem(work, "python " + rel)
    if p:
        bad.append(str(p))
    print("%-5s lp1_demo_post.py: no target of its own, the install names it%s" % ("FAIL" if bad else "ok", " " + "; ".join(bad) if bad else ""))
    return not bad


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
            print("%-5s %-44s %s%s" % ("ok" if ok else "FAIL", name, got or "takes the call", "; WROTE %s" % left if left else ""))
            if want is None and WRITE in src:
                failed += not both_calls(t, game, "c%d.py" % i, name)
    failed += not demo_post()
    return 1 if failed else 0


if __name__ == "__main__":
    safeargs.check(__doc__)
    sys.exit(main())
