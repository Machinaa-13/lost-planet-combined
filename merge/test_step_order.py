"""Turbo3 2026-12-24: the order of the install steps (install.order_steps) and its warning (order_warnings).
python merge\\test_step_order.py (no arguments, 1 s; no game, no queue, writes nothing)."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import install  # noqa: E402
import safeargs  # noqa: E402

STORM = ["python lp1-port/lp1_demo.py build d22x02", "python lp1-port/lp1_demo_fog.py d22x02", "python lp1-port/lp1_demo_post.py d22x02"]
CASES = [   # name, a request's lines, the scripts in the order they run, number of warnings
    ("train 38: build, fog, post", STORM, ["lp1_demo", "lp1_demo_fog", "lp1_demo_post"], 0),
    ("all ranked, listed backwards", STORM[::-1], ["lp1_demo", "lp1_demo_fog", "lp1_demo_post"], 0),
    ("no rank, listed last", STORM[:2] + ["python lp1-port/made_up.py d22x02"], ["made_up", "lp1_demo", "lp1_demo_fog"], 2),
    ("no rank, listed first", ["python lp1-port/made_up.py d22x02"] + STORM[:2], ["made_up", "lp1_demo", "lp1_demo_fog"], 0),
    ("two without a rank keep their order", ["python lp1-port/b.py", "python lp1-port/a.py"], ["b", "a"], 0),
]


def main():
    bad = 0
    for name, cmds, want, warns in CASES:
        out = install.order_steps([install.Step(c, "data", "team/x", i) for i, c in enumerate(cmds)])
        got, w = [install.base(s.script) for s in out], install.order_warnings([("X", cmds)], out)
        ok = got == want and len(w) == warns
        bad += not ok
        print("%-5s %s%s" % ("ok" if ok else "FAIL", name, "" if ok else ": %s, warnings %s" % (got, w)))
    # the second round of demo builds: one that a later one covers isn't repeated
    fx = ["python lp1-port/lp1_demo_fx.py a"]
    for name, cmds, want in (
            ("covered by a later one", ["build a", "build b", "build a b c"], ["build a", "build b", "build a b c", "build a b c"]),
            ("covered by an earlier one", ["build a b", "build a"], ["build a b", "build a", "build a b", "build a"]),
            ("not covered", ["build a", "build b"], ["build a", "build b", "build a", "build b"]),
            ("all the demos (no name)", ["build", "build a"], ["build", "build a", "build", "build a"]),
            ("an option", ["build a --force", "build a b"], ["build a --force", "build a b", "build a --force", "build a b"])):
        out = install.order_steps([install.Step(c, "data", "team/x", i) for i, c in enumerate(
            ["python lp1-port/lp1_demo.py " + c for c in cmds] + fx)])
        got = [" ".join(s.args) for s in out if install.base(s.script) == "lp1_demo"]
        bad += got != want
        print("%-5s demo builds, %s%s" % ("ok" if got == want else "FAIL", name, "" if got == want else ": %s" % got))
    # what one request names is not held against another one's lines
    out = install.order_steps([install.Step(c, "data", "team/x", i) for i, c in enumerate(STORM[:1] + ["python lp1-port/made_up.py"])])
    ok = not install.order_warnings([("X", STORM[:1]), ("Y", ["python lp1-port/made_up.py"])], out)
    print("%-5s two requests, no order between them" % ("ok" if ok else "FAIL"))
    return 1 if bad or not ok else 0


if __name__ == "__main__":
    safeargs.check(__doc__)
    sys.exit(main())
