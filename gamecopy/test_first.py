#!/usr/bin/env python3
"""pool.py's "first" mark in the copy slot queue, with made-up copies, claims and waiting starts (no game, no real copy).

    python work\\gamecopy\\test_first.py
"""
import argparse
import contextlib
import io
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pool  # noqa: E402


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    d = tempfile.mkdtemp(prefix="lpc-first-")
    pool.GAME, pool.SLOTS = os.path.join(d, "game"), os.path.join(d, "slots")
    pool.FIRST = os.path.join(pool.SLOTS, "first.json")
    pool.look_warning = lambda *a, **k: None
    procs = []
    pool.game_procs, pool.running = (lambda: list(procs)), (lambda: {})
    os.environ["LPC_SLOT_CAP"] = "2"

    def exe(c):
        return os.path.join(pool.GAME, c, "LP2DX11.exe")

    def cli(*a):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = pool.main(list(a))
        return rc, out.getvalue() + err.getvalue()

    def wait(copy, t, prio="team"):
        pool._write_json(os.path.join(pool.SLOTS, "tickets", copy + ".json"),
                         {"copy": copy, "who": pool.auto_who(copy), "prio": prio, "owner": os.getpid(), "t": t, "state": "waiting"})

    def queue():
        return [l.split()[2] for l in pool.slot_lines() if l.startswith("  waiting ")]

    def may(copy):
        return pool.slot_decide(pool.slot_state(), copy)[0]

    for c in "bcdef":
        os.makedirs(os.path.join(pool.GAME, "LP2" + c))
        open(exe("LP2" + c), "w").close()
    for c, n in (("LP2b", "Anna"), ("LP2c", "Ben"), ("LP2d", "Cleo"), ("LP2e", "merge-train")):
        assert pool.write_claim(c, n, "test")
    pool._copy_of = lambda p: os.path.basename(os.path.dirname(p))
    procs.append((1, exe("LP2z")))              # one of the two slots is taken
    now = 1e9
    wait("LP2b", now), wait("LP2c", now + 1), wait("LP2d", now + 2)
    assert queue() == ["LP2b", "LP2c", "LP2d"] and may("LP2b") and not may("LP2d")

    # who may, and with a reason only
    assert cli("first", "LP2d", "--by", "Ben", "--why", "x")[0] == 1            # someone else's copy
    assert cli("first", "LP2d", "--by", "Cl", "--why", "x")[0] == 1             # half a name
    assert cli("first", "LP2d", "--why", "x")[0] == 1 and cli("first", "LP2d", "--by", "Cleo")[0] == 1
    assert cli("first", "LP2f", "--by", "Lead", "--why", "x")[0] == 1           # no claim
    assert queue() == ["LP2b", "LP2c", "LP2d"]

    # a start that already waits moves up; the order among "first" ones stays the request time
    assert cli("first", "LP2d", "--by", "Cleo", "--why", "last points of Mission 1")[0] == 0
    assert queue() == ["LP2d", "LP2b", "LP2c"] and may("LP2d") and not may("LP2b")
    assert any("FIRST: last points of Mission 1" in l for l in pool.slot_lines())
    assert cli("first", "LP2c", "--by", "lead", "--why", "y")[0] == 0
    assert queue() == ["LP2c", "LP2d", "LP2b"]
    assert "Cleo" in cli("first")[1] and "set by lead: y" in cli("first")[1]

    # the train stays in front, waiting or holding slots
    wait("LP2e", now + 9, "train")
    assert queue()[0] == "LP2e" and may("LP2e") and not may("LP2c")
    os.remove(os.path.join(pool.SLOTS, "tickets", "LP2e.json"))
    pool.train_reserve("t", os.getpid(), ["LP2e"], 1)
    assert not may("LP2c")
    pool.train_release("t")
    assert may("LP2c")

    # taken back; ends with the claim, also when the copy is claimed again
    assert cli("first", "LP2c", "--by", "Ben", "--off")[0] == 0 and queue() == ["LP2d", "LP2b", "LP2c"]
    assert pool.release("LP2d", "Cleo")[0] and pool.write_claim("LP2d", "Dora", "test")
    assert queue() == ["LP2b", "LP2c", "LP2d"] and cli("first")[1] == ""

    # claim and mark in one go; damaged file = no marks, the queue still works
    assert cli("claim", "Emil", "--first", " ")[0] == 2
    rc, txt = cli("claim", "Emil", "--prefer", "LP2f", "--first", "urgent")
    assert rc == 0 and "first in the slot queue" in txt and "LP2f" in pool.first_marks()
    with open(pool.FIRST, "w") as f:
        f.write("{")
    assert pool.first_marks() == {} and queue() == ["LP2b", "LP2c", "LP2d"]
    print("pool.py first: ok")


if __name__ == "__main__":
    main()
