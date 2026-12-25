"""install.py --staged offline (merge\\staged.py): a made-up game folder, small converters, the real write sandbox.

    python merge\\test_staged.py      exit 0 = ok
"""
import os
import re
import shutil
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
sys.path.append(os.path.join(HERE, "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__)
import install  # noqa: E402
import mergelib as ml  # noqa: E402
import staged  # noqa: E402
import steps as stp  # noqa: E402

CONV = r'''
import argparse, os, sys
ap = argparse.ArgumentParser(); ap.add_argument("--out"); ap.add_argument("what"); ap.add_argument("rest", nargs="*"); a = ap.parse_args()
def w(rel, t, mode="w"):
    p = os.path.join(a.out, rel); os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, mode) as f: f.write(t)
LP2 = os.path.join(r"@GAME@", "LP2", "nativePC", "lpc")
if a.what == "write": w(a.rest[0], a.rest[1])
if a.what == "append": w(a.rest[0], a.rest[1], "a")
if a.what == "copy": w(a.rest[1], open(os.path.join(a.out, a.rest[0])).read())
if a.what == "remove": os.remove(os.path.join(a.out, a.rest[0]))
if a.what == "readlp2": w("got.txt", open(os.path.join(LP2, a.rest[0])).read())
if a.what == "asklp2": w("got.txt", str(os.path.exists(os.path.join(LP2, a.rest[0]))))
if a.what == "listlp2": w("got.txt", str(len(os.listdir(os.path.join(LP2, a.rest[0])))))
if a.what == "writelp2": open(os.path.join(LP2, "a.txt"), "w").write("bad")
if a.what == "spawn": import subprocess; subprocess.run([sys.executable, "-c", "1"])
if a.what == "fail": w("half.txt", "half"); sys.exit("no input")
'''
bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("%-4s %s%s" % ("ok" if ok else "FAIL", what, "" if ok else "   " + str(more)[:300]))


class Lab:
    def __init__(self, d):
        self.d, self.said = d, []
        self.game = os.path.join(d, "game")
        self.co = os.path.join(d, "co")
        self.out = os.path.join(d, "install")
        ml.GAME, ml.ROOT, stp.BAKE_CACHE = self.game, d, os.path.join(d, "bake-cache")
        for rel, t in (("a.txt", "A"), ("sub/b.txt", "B"), ("sub/c.txt", "C"), ("Gone.txt", "G")):
            self.put("LP2", rel, t)
        os.makedirs(os.path.join(self.co, "lp1-port"))
        with open(os.path.join(self.co, "lp1-port", "conv.py"), "w") as f:
            f.write(CONV.replace("@GAME@", self.game))
        self.I = types.SimpleNamespace(out=self.out)

    def put(self, copy, rel, t):
        p = os.path.join(staged.lpc(copy), rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(t)

    def tree(self, copy="LP2"):
        r = staged.lpc(copy)
        return {k.replace(os.sep, "/"): open(os.path.join(r, k)).read() for k in staged.files(r)}

    def say(self, s):
        self.said.append(s)

    def clone(self):
        return staged.clone(staged.lpc("LP2"), staged.lpc(staged.STAGE), os.path.join(self.out, "clone-extras"))

    def run(self, *cmds):
        ss = [install.Step("python lp1-port/conv.py " + c, k, "b", i) for i, (k, c) in enumerate(cmds)]
        staged.run_steps(self.I, ss, self.co, "LP2", set(), self.say, lambda w: None)
        return ss


OLD = {"a.txt": "A", "sub/b.txt": "B", "sub/c.txt": "C", "Gone.txt": "G"}


def case(name):
    def deco(fn):
        with tempfile.TemporaryDirectory() as d:
            print("--", name)
            fn(Lab(d))
        return fn
    return deco


@case("steps build on each other, the game isn't touched until the swap")
def _(L):
    exp = L.clone()
    check("the clone is links", all(os.path.samefile(os.path.join(staged.lpc("LP2"), r), os.path.join(staged.lpc(staged.STAGE), r)) for r in exp))
    ss = L.run(("manual", "write a.txt A2"), ("manual", "append sub/b.txt +"), ("data", "write sub/new.txt N"),
               ("manual", "copy sub/new.txt sub2/n2.txt"), ("manual", "remove Gone.txt"), ("manual", "write sub/c.txt C"))
    check("all ran", [s.rc for s in ss] == [0] * 6, L.said)
    check("LP2 as before the swap", L.tree() == OLD, L.tree())
    new, ch, gone = staged.compare(staged.lpc("LP2"), staged.lpc(staged.STAGE), exp)
    check("found: new / changed / gone (same content isn't a change)",
          (new, ch, gone) == (["sub2\\n2.txt", "sub\\new.txt"], ["a.txt", "sub\\b.txt"], ["Gone.txt"]), (new, ch, gone))
    before = os.path.join(L.out, "before")
    staged.swap("LP2", new, ch, gone, before, L.say, exp)
    want = {"a.txt": "A2", "sub/b.txt": "B+", "sub/c.txt": "C", "sub/new.txt": "N", "sub2/n2.txt": "N"}
    check("LP2 after the swap", L.tree() == want, L.tree())
    check("the old ones are kept", {k: open(os.path.join(before, k)).read() for k in staged.files(before)} ==
          {"a.txt": "A", "sub\\b.txt": "B", "Gone.txt": "G"})
    check("no journal, nothing left over", not os.path.exists(staged.journal_path("LP2")) and
          not os.path.exists(os.path.join(L.game, "LP2", "nativePC", "lpc-install-ready")))
    L.put(staged.STAGE, "stray.txt", "S")
    L.clone()
    check("the next clone is LP2 again", L.tree(staged.STAGE) == want, L.tree(staged.STAGE))
    check("a stray file was moved, not deleted", os.path.exists(os.path.join(L.out, "clone-extras", "stray.txt")))


@case("a failed step")
def _(L):
    L.clone()
    ss = L.run(("manual", "write a.txt A2"), ("data", "fail"), ("manual", "write d.txt D"))
    check("its exit code is kept, the others run", [s.rc for s in ss] == [0, 1, 0], [s.rc for s in ss])
    check("a failed --data step puts nothing in", "half.txt" not in L.tree(staged.STAGE))


for nm, cmds, rx in (
        ("reads LP2's old file", (("manual", "write a.txt A2"), ("manual", "readlp2 a.txt")), "a.txt"),
        ("asks for a file that is new", (("data", "write z.txt Z"), ("manual", "asklp2 z.txt")), "z.txt"),
        ("asks for a file that is gone", (("manual", "remove Gone.txt"), ("manual", "asklp2 gone.txt")), "gone.txt"),
        ("lists a folder that has a new file", (("manual", "write sub/z.txt Z"), ("data", "listlp2 sub")), "z.txt"),
        ("writes into LP2", (("manual", "writelp2"),), "sandbox"),
        ("starts a program", (("manual", "spawn"),), "sandbox"),
        ("names its own --out", (("data", "write a.txt x --out y"),), "out")):
    @case("not staged: a step that " + nm)
    def _(L):
        L.clone()
        try:
            L.run(*cmds)
            check("refused", False, L.said)
        except staged.NotStaged as e:
            check("refused", bool(re.search(rx, str(e))), e)
        check("LP2 untouched", L.tree() == OLD, L.tree())


@case("reading LP2 files no step changed is fine")
def _(L):
    L.clone()
    ss = L.run(("manual", "write a.txt A2"), ("manual", "readlp2 sub/b.txt"), ("manual", "asklp2 nothere.txt"), ("manual", "listlp2 sub"))
    check("all ran", [s.rc for s in ss] == [0] * 4)


def ready(L):
    exp = L.clone()
    L.run(("manual", "write a.txt A2"), ("manual", "write sub/b.txt B2"), ("manual", "write sub/new.txt N"), ("manual", "remove Gone.txt"))
    return exp, staged.compare(staged.lpc("LP2"), staged.lpc(staged.STAGE), exp)


for stop_at in (1, 2, 3):
    @case("the swap breaks at file %d" % stop_at)
    def _(L):
        exp, d = ready(L)
        real, n = os.replace, []

        def broken(a, b):
            if "lpc-install-ready" in a:
                n.append(1)
                if len(n) == stop_at:
                    raise OSError("disk")
            return real(a, b)
        staged.os.replace = broken
        try:
            staged.swap("LP2", *d, os.path.join(L.out, "before"), L.say, exp)
            check("raised", False)
        except OSError as e:
            check("raised", "disk" in str(e))
        finally:
            staged.os.replace = real
        check("everything back", L.tree() == OLD, L.tree())
        check("journal gone", not os.path.exists(staged.journal_path("LP2")))


for stop_at in (1, 2, 3, 4):
    @case("killed inside the swap after %d change(s), then the next install" % (stop_at - 1))
    def _(L):
        exp, d = ready(L)

        class Killed(BaseException):
            pass
        real_r, real_rm, real_pb, n = os.replace, os.remove, staged.put_back, []

        def tick():
            n.append(1)
            if len(n) == stop_at:
                raise Killed()

        def r(a, b):
            if "lpc-install-ready" in a:
                tick()
            return real_r(a, b)

        def rm(p):
            if p.endswith("Gone.txt"):
                tick()
            return real_rm(p)
        staged.os.replace, staged.os.remove, staged.put_back = r, rm, lambda *a: None      # dead: no clean-up either
        try:
            staged.swap("LP2", *d, os.path.join(L.out, "before"), L.say, exp)
            check("killed", False)
        except Killed:
            pass
        finally:
            staged.os.replace, staged.os.remove, staged.put_back = real_r, real_rm, real_pb
        check("the journal is there", os.path.exists(staged.journal_path("LP2")))
        check("put back", staged.put_back("LP2", L.say) is True and L.tree() == OLD, L.tree())
        check("only once", staged.put_back("LP2", L.say) is False)
        exp, d = ready(L)
        staged.swap("LP2", *d, os.path.join(L.out, "before2"), L.say, exp)
        check("the next install works", L.tree() == {"a.txt": "A2", "sub/b.txt": "B2", "sub/c.txt": "C", "sub/new.txt": "N"}, L.tree())


@case("someone changed the game meanwhile")
def _(L):
    exp, d = ready(L)
    L.put("LP2", "sub/c.txt", "other")
    try:
        staged.swap("LP2", *d, os.path.join(L.out, "before"), L.say, exp)
        check("refused", False)
    except OSError as e:
        check("refused", "changed while the steps ran" in str(e), e)
    check("nothing swapped", L.tree() == dict(OLD, **{"sub/c.txt": "other"}), L.tree())


@case("Chris saved a Construct layout while the steps ran")
def _(L):
    L.put("LP2", "construct/map.json", "old")
    exp = L.clone()
    L.run(("manual", "write a.txt A2"), ("manual", "remove Gone.txt"))
    os.remove(os.path.join(staged.lpc("LP2"), "construct", "map.json"))      # saved as a new file
    L.put("LP2", "construct/map.json", "his")
    L.put("LP2", "construct/map2.json", "his too")
    d = staged.compare(staged.lpc("LP2"), staged.lpc(staged.STAGE), exp)
    check("his files aren't in the list", d == ([], ["a.txt"], ["Gone.txt"]), d)
    staged.swap("LP2", *d, os.path.join(L.out, "before"), L.say, exp)
    check("installed, and his are his", L.tree() == {"a.txt": "A2", "sub/b.txt": "B", "sub/c.txt": "C", "construct/map.json": "his",
                                                   "construct/map2.json": "his too"}, L.tree())


@case("a step writes a Construct file he saved meanwhile")
def _(L):
    L.put("LP2", "construct/map.json", "old")
    exp = L.clone()
    L.run(("manual", "write construct/map.json ours"),)
    os.remove(os.path.join(staged.lpc("LP2"), "construct", "map.json"))
    L.put("LP2", "construct/map.json", "his")
    d = staged.compare(staged.lpc("LP2"), staged.lpc(staged.STAGE), exp)
    try:
        staged.swap("LP2", *d, os.path.join(L.out, "before"), L.say, exp)
        check("refused", False)
    except OSError:
        check("refused, his stays", L.tree()["construct/map.json"] == "his")


@case("waiting for the game to close")
def _(L):
    seq = [{"LP2": [1]}, {"LP2": [1]}, {}]
    check("goes on once closed", staged.wait_closed("LP2", lambda: seq.pop(0), L.say, lambda w: None, 1, poll=0.01) is True)
    check("said it once", len(L.said) == 1, L.said)
    check("gives up in time", staged.wait_closed("LP2", lambda: {"LP2": [1]}, L.say, lambda w: None, 0.001, poll=0.02) is False)


print("staged: %s" % ("%d FAILED" % bad if bad else "ok"))
sys.exit(1 if bad else 0)
