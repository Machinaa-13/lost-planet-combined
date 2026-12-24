r"""merge\bothsides.py: a failed check's numbers on the tip and on main (made-up train folder, no game).

  python work\merge\test_bothsides.py
"""
import argparse
import json
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bothsides  # noqa: E402

TIP, MAIN = "aaaaaaa1", "bbbbbbb2"


def put(d, name, at, result):
    """One smoke: the train's file (verdicts only) and the runner's own file with the checks"""
    full = os.path.join(d, "full-%s" % name)
    with open(full, "w", encoding="utf-8") as f:
        json.dump({"results": [result]}, f)
    p = os.path.join(d, name)
    with open(p, "w", encoding="utf-8") as f:
        json.dump({"stops": [{"stop": "scenarios", "json": full, "results": [
            {"scenario": result["scenario"], "verdict": result["verdict"]}]}]}, f)
    os.utime(p, (at, at))


def res(scen, verdict, *checks, error=None):
    return {"scenario": scen, "verdict": verdict, "error": error, "checks": [dict(c) for c in checks]}


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    arch = lambda ok, k: {"name": "arch > LIMIT", "ok": ok, "ratio": k, "note": "x", "dark": not ok}  # noqa: E731
    mean = lambda ok, a: {"name": "s102: mean (%s vs 93.2)" % a, "ok": ok}  # noqa: E731
    fine = {"name": "s104: mean (80.0 vs 80.0)", "ok": True}
    with tempfile.TemporaryDirectory() as d:
        put(d, "smoke-default-aaaaaaa-LP2p.json", 100, res("a.py", "FAIL", arch(False, 0.12)))
        put(d, "retry-default-aaaaaaa-a.json", 200, res("a.py", "FAIL", arch(False, 0.118)))
        put(d, "smoke-default-bbbbbbb-LP2q.json", 300, res("a.py", "PASS", arch(True, 0.157)))
        t = bothsides.lines(d, "default", TIP, MAIN, ["a.py"])
        assert t[0] == 'a.py, "arch > LIMIT"', t
        assert t[1].split() == "ratio tip 0.12 FAIL | 0.118 FAIL main 0.157 ok".split() and len(t) == 2, t
        put(d, "smoke-default-aaaaaaa-LP2q-a-1.json", 400, res("a.py", "PASS", arch(True, 0.224)))
        t = bothsides.lines(d, "default", TIP, MAIN, ["a.py"])
        assert "0.118 FAIL | 0.224 ok" in t[1] and "both passed and failed" in t[2], t
        # numbers in the check's name; s102 and s104 are different checks
        put(d, "smoke-split-aaaaaaa-LP2p.json", 1, res("b.py", "FAIL", mean(False, "101.5"), fine))
        put(d, "smoke-split-bbbbbbb-LP2p.json", 2, res("b.py", "PASS", mean(True, "99.9"), fine))
        t = bothsides.lines(d, "split", TIP, MAIN, ["b.py"])
        assert len(t) == 2 and "101.5 / 93.2 FAIL" in t[1] and "99.9 / 93.2 ok" in t[1], t
        # an error instead of a failed check; a test main doesn't have; nothing there at all; a broken file
        put(d, "smoke-hud-aaaaaaa-LP2p.json", 1, res("c.py", "ERROR", error="no door"))
        assert bothsides.lines(d, "hud", TIP, MAIN, ["c.py"]) == ["c.py, tip: ERROR no door"]
        put(d, "smoke-one-aaaaaaa-LP2p.json", 1, res("a.py", "FAIL", arch(False, 0.1)))
        assert bothsides.lines(d, "one", TIP, MAIN, ["a.py"])[1].endswith("main  no run")
        assert bothsides.lines(d, "none", TIP, MAIN, ["a.py"]) == []
        with open(os.path.join(d, "smoke-none-aaaaaaa-LP2p.json"), "w") as f:
            f.write("{")
        assert bothsides.lines(d, "none", TIP, MAIN, ["a.py"]) == []
    print("bothsides: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
