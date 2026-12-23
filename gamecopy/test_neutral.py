#!/usr/bin/env python3
"""neutral.py and pool.py's picture warning, on made-up copies in a temp folder (no game, no real copy).

    python work\\gamecopy\\test_neutral.py
"""
import argparse
import contextlib
import io
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ini_sync  # noqa: E402
import neutral  # noqa: E402
import pool  # noqa: E402


def ini_text(change=None, drop=(), extra=()):
    """A neutral LPC.ini, with changed / left out / extra keys."""
    keys = {(n[0], n[1]): n[2] for n in neutral.NEUTRAL}
    keys.update(change or {})
    keys.update(extra or {})
    out = ["; test"]
    for sect in dict.fromkeys(s for s, _ in keys):
        out.append("[%s]" % sect)
        out += ["%s=%s" % (k, v) for (s, k), v in keys.items() if s == sect and (s, k) not in drop]
    return "\r\n".join(out) + "\r\n"


def make(game, copy, text):
    d = os.path.join(game, copy)
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "LP2DX11.exe"), "w").close()
    with open(os.path.join(d, "LPC.ini"), "w", newline="") as f:
        f.write(text)


def test_differences(game):
    def diff(**k):
        make(game, "LP2b", ini_text(**k))
        return neutral.lines("LP2b", game)
    assert diff() == []
    assert diff(change={("Display", "BrightnessLP1"): "1.0", ("Display", "ExposureLP1"): "0.0",
                        ("UI", "Theme"): "lostplanet"}) == []                       # the same written differently
    assert diff(change={("Display", "BrightnessLP1"): "1.5"}) == ["[Display] BrightnessLP1=1.5   (neutral: 1)"]
    # a missing key means the DLL's default: harmless for BrightnessLP1, a softer filter for FilterGamma
    assert diff(drop=[("Display", "BrightnessLP1"), ("LP1Test", "Effects")]) == []
    assert diff(drop=[("LP1Look", "FilterGamma")]) == [
        "[LP1Look] FilterGamma is missing, so the game takes 0.75   (neutral: 1)"]
    assert len(diff(change={("LP1Look", "FilterGamma"): "0.4", ("LP1Look", "FilterSaturation"): "0.1"})) == 2
    assert diff(extra={("LP1Test", "Weather"): "0"})[0].startswith("[LP1Test] Weather=0   (extra switch")
    assert diff(extra={("LP1Test", "Redirect"): "lpc\\x.txt", ("LP1Test", "LogRequests"): "9", ("LP1Test", "CueLog"): "1",
                       ("Audio", "MasterVolume"): "0"}) == []                       # not picture settings
    make(game, "LP2b", ini_text().replace("Theme=", ";Theme="))
    assert "is missing" in neutral.lines("LP2b", game)[0]
    assert "couldn't compare" in neutral.warning("LP2y", game=game)                 # no LPC.ini: said, not raised


def test_table():
    names = [(n[0].lower(), n[1].lower()) for n in neutral.NEUTRAL]
    assert len(set(names)) == len(names) and all(len(n) in (3, 4) for n in neutral.NEUTRAL)
    want = {(n[0], n[1]): n[2] for n in neutral.NEUTRAL}
    for sect, key, val in ini_sync.FORCED:       # what every smoke forces into a copy is neutral here
        assert neutral.same(want.get((sect, key), val), val), (sect, key)


def test_pool(game):
    """claim / release: warn, never refuse, leave every LPC.ini as it is."""
    def run(*argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = pool.main(list(argv))
        return rc, out.getvalue().strip().splitlines(), err.getvalue()
    keep = pool.GAME, pool.running, pool.busy
    pool.GAME, pool.running, pool.busy = game, lambda: {}, lambda: (None, [])
    try:
        make(game, "LP2", ini_text(change={("LP1Look", "FilterGamma"): "0.4"}))
        make(game, "LP2b", ini_text())
        make(game, "LP2c", ini_text(change={("Display", "BrightnessLP1"): "1.5"}))
        inis = {c: open(os.path.join(game, c, "LPC.ini"), "rb").read() for c in ("LP2", "LP2b", "LP2c")}
        rc, out, err = run("claim", "Tester", "--prefer", "LP2c")
        assert rc == 0 and out[-1] == "LP2c" and err.count("WARNING") == 1 and "BrightnessLP1=1.5   (neutral: 1)" in err
        rc, out, err = run("claim", "Tester", "--prefer", "LP2b", "--json")
        assert rc == 0 and out == ['{"copy": "LP2b"}'] and "WARNING" not in err
        rc, out, err = run("release", "LP2c", "--name", "Other")
        assert rc == 1 and "WARNING" not in err
        rc, out, err = run("release", "LP2c", "--name", "Tester")
        assert rc == 0 and "BrightnessLP1=1.5" in err and "leaving it like this" in err
        assert run("release", "LP2b", "--name", "Tester")[2] == ""
        os.remove(os.path.join(game, "LP2c", "LPC.ini"))
        rc, out, err = run("claim", "Tester", "--prefer", "LP2c")
        assert rc == 0 and out[-1] == "LP2c" and "couldn't compare" in err
        for c in ("LP2", "LP2b"):
            assert open(os.path.join(game, c, "LPC.ini"), "rb").read() == inis[c]
    finally:
        pool.GAME, pool.running, pool.busy = keep


def test_fix(game):
    d = os.path.join(game, "LP2b")

    def refused(copy, *a, **k):
        try:
            neutral.fix(copy, *a, game=game, **k)
        except ValueError as e:
            return str(e)
        raise AssertionError("not refused: %s" % copy)
    text = ini_text(change={("Camera", "FOV"): "91"}, extra={("LP1Test", "Weather"): "0", ("Audio", "MasterVolume"): "0"},
                    drop=[("LP1Look", "FilterGamma"), ("Display", "BrightnessLP1")])
    make(game, "LP2b", text)
    make(game, "LP2", text)
    path = os.path.join(d, "LPC.ini")
    twin = os.path.join(game, "twin.ini")
    os.link(path, twin)
    assert "not a test copy" in refused("LP2", running={}) and "not a test copy" in refused("LP1b", running={})
    assert "not a test copy" in refused("../LP2b", running={}) and "doesn't exist" in refused("LP2y", running={})
    assert "runs" in refused("LP2b", running={"LP2b": [1]})
    with open(os.path.join(d, "CLAIM.txt"), "w") as f:
        f.write("Look7 2026-12-23 12:58 (asked by Tester) [pool.py]")
    assert "claimed" in refused("LP2b", running={}) and "claimed" in refused("LP2b", "Tester", running={})
    assert sorted(os.listdir(d)) == ["CLAIM.txt", "LP2DX11.exe", "LPC.ini"]
    assert len(neutral.fix("LP2b", "look7", game=game, running={})) == 3
    with open(path, newline="") as f:
        now = f.read()
    assert neutral.lines("LP2b", game) == [] and "FilterGamma=1\r\n" in now and "Weather=0" not in now
    assert "BrightnessLP1" not in now and "MasterVolume=0" in now and "; test" in now
    for p in (path + ".bak-neutral", twin, os.path.join(game, "LP2", "LPC.ini")):
        with open(p, newline="") as f:
            assert f.read() == text, p
    assert neutral.fix("LP2b", "Look7", game=game, running={}) == [] and not os.path.exists(path + ".new")


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    test_table()
    with tempfile.TemporaryDirectory() as game:
        test_differences(game)
    with tempfile.TemporaryDirectory() as game:
        test_pool(game)
    with tempfile.TemporaryDirectory() as game:
        test_fix(game)
    print("neutral.py / pool.py picture warning: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
