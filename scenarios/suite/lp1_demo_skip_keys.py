r"""Diff3 2026-12-22 (parity m01-CS19): an LP1 cut-scene skips on LP1's keys only. Real LP1 (LP1b, d11x00, one key at a
time, Diff2 2026-12-10) skips on Esc and nothing else (pad: Start = bit 8; flow demo 0x009D0420, puppet demo
0x009A1910); ours skipped on Esc / Enter / Space / pad B / Start. lp1_demo.cpp: [LP1Test] DemoSkipKeys=0 (default) =
Esc / pad Start; 1 = the old set. Copies run unfocused, so the keys come from the door's test input lp1.demoSkipTest
(1 Esc, 2 Enter, 4 Space, 8 pad Start, 16 pad B, held while set).
Checks on d11x00: Enter / Space / pad B held 1 s each don't skip; Esc does; pad Start does; with lp1.demoSkipKeys 1
Enter does again."""
import time

NAME = "LP1 cut-scene skip keys: Esc / pad Start only (LP1's), the wider set behind DemoSkipKeys=1"
NEEDS = "lp1 223"
TAGS = ("lp1", "demo", "diff3")
XFAIL = None


def _idle(s):
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            return True
        if st == "playing" and i % 4 == 3:
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    return False


def _play(s, demo="d11x00"):
    s.check("idle before %s" % demo, _idle(s))
    s.ok("mission", "demo", "play", demo)
    t0 = time.time()
    d = {}
    while time.time() - t0 < 40:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" and (d.get("frame") or 0) >= 45:
            return True
        s.sleep(0.1)
    return False


def _hold(s, bits, secs=1.0):
    """hold test keys; -> True when the demo stopped playing while they were held"""
    s.write("lp1.demoSkipTest", bits)
    t0 = time.time()
    stopped = False
    while time.time() - t0 < secs:
        if s.call("mission", "demo", "status").get("state") != "playing":
            stopped = True
            break
        s.sleep(0.05)
    s.write("lp1.demoSkipTest", 0, undo=False)
    s.sleep(0.3)
    return stopped


def run(s):
    s.cleanups.append(lambda: s.call("write", "lp1.demoSkipTest", 0))
    s.cleanups.append(lambda: s.call("mission", "demo", "skip"))
    s.write("lp1.demoSkipKeys", 0)
    s.check("d11x00 playing", _play(s))
    n0 = s.read("lp1.demoSkips")
    for bits, name in ((2, "Enter"), (4, "Space"), (16, "pad B")):
        s.check("%s does not skip (LP1: no)" % name, not _hold(s, bits))
    s.check("Esc skips (LP1: yes)", _hold(s, 1))
    s.check("... counted as a skip", s.read("lp1.demoSkips") == n0 + 1, skips=(n0, s.read("lp1.demoSkips")))
    s.check("d11x00 playing again", _play(s))
    s.check("pad Start skips (LP1: bit 8)", _hold(s, 8))
    s.write("lp1.demoSkipKeys", 1)
    s.check("d11x00 playing a third time", _play(s))
    s.check("DemoSkipKeys=1: Enter skips again (the old wider set)", _hold(s, 2))
    _idle(s)
