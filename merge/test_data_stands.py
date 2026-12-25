"""The train's rule for keeping placed data after a drop (steps.data_differs, Train.data_stands), offline.

    python merge\\test_data_stands.py      exit 0 = ok
"""
import os
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__)
import mergelib as ml  # noqa: E402
import steps as stp  # noqa: E402
import train  # noqa: E402

bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("%-4s %s%s" % ("ok" if ok else "FAIL", what, "" if ok else "   " + str(more)[:300]))


def put(p, t):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w") as f:
        f.write(t)


with tempfile.TemporaryDirectory() as d:
    co = os.path.join(d, "co")
    put(os.path.join(co, "lp1-port", "a.py"), '"""dll scenarios"""\nimport b\nfrom os import path\nX = "dll-side"\n')
    put(os.path.join(co, "lp1-port", "b.py"), 'import json\n')
    put(os.path.join(co, "lp1-port", "c.py"), 'import e\n')
    put(os.path.join(co, "lp1-port", "e.py"), 'import os\nP = os.path.join("..", "dll", "src")\n')
    put(os.path.join(co, "lp1-port", "broken.py"), 'def (\n')
    P = [("manual", "lp1-port/a.py --stage s1"), ("data", "lp1-port/b.py")]
    rep = [{"read": [os.path.join(co, "lp1-port", "a.py")], "missing": []}]

    def why(plan=P, changed=("dll/src/x.cpp", "scenarios/suite/y.py"), reports=rep, prev=P):
        return stp.data_differs(prev, plan, list(changed), reports, co)

    check("only dll\\ and scenarios\\ differ: stands", why() is None, why())
    check("nothing differs: stands", why(changed=()) is None)
    check("one step fewer", why(plan=P[:1]) == "other steps")
    check("another order", why(plan=P[::-1]) == "other steps")
    check("a converter changed", "lp1-port/b.py" in (why(changed=("lp1-port/b.py",)) or ""))
    check("structure changed", bool(why(changed=("dll/a.cpp", "structure/t.csv"))))
    check("a file in the root changed", bool(why(changed=("dllx.txt",))))
    check("a step read from dll\\", bool(why(reports=[{"read": [os.path.join(co, "dll", "src", "k.h")]}])))
    check("a step looked for something in scenarios\\", bool(why(reports=[{"missing": [os.path.join(co, "scenarios", "k")]}])))
    Q = [("data", "lp1-port/c.py")]
    check("an imported module names dll", "e.py names dll" in (why(plan=Q, prev=Q) or ""), why(plan=Q, prev=Q))
    Q = [("data", "lp1-port/broken.py")]
    check("a script that can't be read", bool(why(plan=Q, prev=Q)))

    # the placed files
    ml.GAME, stp.STAGE = os.path.join(d, "game"), co
    ml_git, diff = ml.git, ["dll/src/x.cpp"]
    ml.git = lambda *a, **k: "\n".join(diff)
    for c in ("LP2p", "LP2q"):
        put(os.path.join(train.lpc_dir(c), "sub", "f.txt"), "F")
    said = []
    plan = [types.SimpleNamespace(kind=k, key=c) for k, c in P]

    def stands(copies=("LP2p", "LP2q"), man=None, done=True, off=False):
        t = types.SimpleNamespace(id="T", stats={}, say=said.append, a=types.SimpleNamespace(no_keep_passes=off))
        t._data_done = {"commit": "a" * 40, "plan": P, "reports": rep, "files": {
            "sub/f.txt": stp.sha(os.path.join(train.lpc_dir("LP2p"), "sub", "f.txt"))}} if done else None
        return train.Train.data_stands(t, "b" * 40, plan, list(copies), man or {"sub/f.txt": {"train": "T"}, "old": {"train": "S"}})

    check("the files are the ones placed: not run again", stands() is True, said)
    check("no complete run before", stands(done=False) is False)
    check("switched off", stands(off=True) is False)
    check("another set of placed files", stands(man={"sub/f.txt": {"train": "T"}, "g": {"train": "T"}}) is False)
    check("a copy that doesn't have them", stands(copies=("LP2p", "LP2r")) is False)
    put(os.path.join(train.lpc_dir("LP2q"), "sub", "f.txt"), "G")
    check("a copy whose file was changed since", stands() is False)
    put(os.path.join(train.lpc_dir("LP2q"), "sub", "f.txt"), "F")
    diff[:] = ["dll/src/x.cpp", "lp1-port/b.py"]
    check("a converter differs between the two trees", stands() is False)

    def broken(*a, **k):
        raise RuntimeError("git")
    ml.git = broken
    check("git can't say: run them", stands() is False)
    ml.git = ml_git
print("data_stands: %s" % ("%d FAILED" % bad if bad else "ok"))
sys.exit(1 if bad else 0)
