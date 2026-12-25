#!/usr/bin/env python3
"""pool.py lets only one LP1 start at a time, with real waiting processes and made-up games (no game, no real copy).

    python work\\gamecopy\\test_one_lp1.py [--pool <another pool.py>]
"""
import argparse
import importlib.util
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
# one start: waits for "go", asks for its slot; says "granted"; its LP1 comes up `up` s later (0 = never) and runs `run` s
START = r'''
import os, sys, time
sys.argv = [sys.argv[0]] + sys.argv[1:]
d, poolpy, copy, up, run = sys.argv[1], sys.argv[2], sys.argv[3], float(sys.argv[4]), float(sys.argv[5])
import importlib.util
sp = importlib.util.spec_from_file_location("pool", poolpy); pool = importlib.util.module_from_spec(sp); sp.loader.exec_module(pool)
sys.path.insert(0, os.path.dirname(poolpy))
G = os.path.join(d, "up")
pool.game_procs = lambda: [(1, os.path.join(pool.GAME, c, "LostPlanetDX10.exe")) for c in os.listdir(G)]
def log(what):
    with open(os.path.join(d, "log", "%s-%s" % (copy, what)), "w") as f: f.write(repr(time.time()))
log("ready")
while not os.path.exists(os.path.join(d, "go")): time.sleep(0.001)
rc = pool.slot_wait(copy, prio="team", who="T", max_wait=30, owner=os.getpid(), poll=0.05, say=lambda s: None)
if rc: log("rc%d" % rc); sys.exit(rc)
log("granted")
if not up: time.sleep(60)
time.sleep(up); open(os.path.join(G, copy), "w").close()
time.sleep(run); log("ended"); os.remove(os.path.join(G, copy))
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--pool", default=os.path.join(HERE, "pool.py"))
    poolpy = os.path.abspath(ap.parse_args().pool)
    bad = []

    def check(name, ok, info=""):
        print("%s %s %s" % ("ok  " if ok else "FAIL", name, "" if ok else info))
        if not ok:
            bad.append(name)

    class Room:
        """a private slots folder with its made-up games"""
        def __init__(self):
            self.d = tempfile.mkdtemp(prefix="lpc-lp1-")
            for n in ("up", "log", "slots"):
                os.makedirs(os.path.join(self.d, n))
            self.env = dict(os.environ, LPC_SLOTS_DIR=os.path.join(self.d, "slots"), LPC_SLOT_CAP="10")
            self.p = {}

        def start(self, copy, up=0.3, run=0.5):
            self.p[copy] = subprocess.Popen([sys.executable, "-c", START, self.d, poolpy, copy, str(up), str(run)], env=self.env)
            assert self.wait(copy + "-ready")

        def go(self):
            open(os.path.join(self.d, "go"), "w").close()

        def at(self, what):
            try:
                return float(open(os.path.join(self.d, "log", what)).read() or 0) or None
            except (OSError, ValueError):
                return None

        def wait(self, what, s=15):
            t0 = time.time()
            while time.time() - t0 < s:
                if self.at(what):
                    return True
                time.sleep(0.02)
            return False

        def end(self):
            for p in self.p.values():
                if p.poll() is None:
                    p.kill()
                p.wait()

    # ---- starts at the same moment, eight times: one after another, never two
    over, missing = [], []
    for i in range(8):
        r = Room()
        cs = ["LP1b", "LP1c"] + (["LP1run"] if i % 2 else [])
        for c in cs:
            r.start(c, up=0.2, run=0.2)
        r.go()
        missing += [c for c in cs if not r.wait(c + "-ended")]
        spans = sorted((r.at(c + "-granted") or 0, r.at(c + "-ended") or 0, c) for c in cs)
        over += ["%s got its slot %.2f s before %s ended" % (b[2], a[1] - b[0], a[2]) for a, b in zip(spans, spans[1:]) if b[0] < a[1]]
        r.end()
    check("two or three LP1 starts at the same moment: one after another", not over, "; ".join(over[:3]))
    check("each of them had its turn", not missing, str(missing))

    # ---- the start dies with its slot, before its LP1 is up
    r = Room()
    r.start("LP1b", up=0)
    r.go()
    assert r.wait("LP1b-granted")
    r.start("LP1c")
    time.sleep(0.7)
    held = r.at("LP1c-granted") is None
    r.p["LP1b"].kill()
    r.p["LP1b"].wait()
    t0 = time.time()
    check("a start that has its slot holds the next one back", held)
    check("it dies: the next one goes at once", r.wait("LP1c-granted", 5), "not after %.0f s" % (time.time() - t0))
    r.end()

    # ---- the rules, one state at a time
    r = Room()
    os.environ.update(LPC_SLOTS_DIR=r.env["LPC_SLOTS_DIR"], LPC_SLOT_CAP="3")
    sp = importlib.util.spec_from_file_location("pool_t", poolpy)
    pool = importlib.util.module_from_spec(sp)
    sp.loader.exec_module(pool)
    up = []
    pool.game_procs = lambda: [(1, os.path.join(pool.GAME, c, "LostPlanetDX10.exe" if c.startswith("LP1") else "LP2DX11.exe"))
                               for c in up]
    td = os.path.join(pool.SLOTS, "tickets")

    def tickets(*ts):
        for f in os.listdir(td) if os.path.isdir(td) else []:
            os.remove(os.path.join(td, f))
        for i, (copy, state, ago) in enumerate(ts):
            pool._write_json(os.path.join(td, copy + ".json"), {"copy": copy, "who": "T", "prio": "team", "owner": os.getpid(),
                             "t": 1e9 + i, "state": state, "granted_at": time.time() - ago})

    def may(copy):
        return pool.slot_decide(pool.slot_state(clean=False), copy)[0]

    tickets(("LP1b", "granted", 5), ("LP1c", "waiting", 0))
    check("slot given 5 s ago, LP1 not up yet: the next waits", not may("LP1c"))
    tickets(("LP1b", "granted", pool.GRANT_TTL + 1), ("LP1c", "waiting", 0))
    check("slot given %d s ago and no LP1 came up: the next goes" % pool.GRANT_TTL, may("LP1c"))
    up[:] = ["LP1b"]
    tickets(("LP1b", "waiting", 0))
    check("the same copy still runs: its next start waits", not may("LP1b"))
    up[:] = ["LP1b", "LP2b"]
    tickets(("LP1c", "waiting", 0), ("LP1d", "waiting", 0), ("LP2c", "waiting", 0))
    check("two waiting LP1s don't hold up an LP2 behind them", may("LP2c") and not may("LP1c"))
    up[:] = ["LP2b", "LP2d"]
    check("no LP1 up: the first LP1 takes the last slot, nobody passes it", may("LP1c") and not may("LP1d") and not may("LP2c"))
    up[:] = ["LP2b", "LP2d", "LP2e"]
    check("all slots taken: an LP1 waits as well", not may("LP1c"))

    # ---- a start whose LP1 comes up while another one reads the state, its ticket gone in the same moment
    up[:] = []
    tickets(("LP1b", "granted", 5), ("LP1c", "waiting", 0))
    real = pool.game_procs

    def late():
        was = real()
        up[:] = ["LP1b"]
        if os.path.exists(os.path.join(td, "LP1b.json")):
            os.remove(os.path.join(td, "LP1b.json"))
        return was
    pool.game_procs = late
    check("LP1 comes up in the middle of the look: still seen", not may("LP1c"))
    r.end()

    # ---- the command line
    def cli(*a):
        return subprocess.run([sys.executable, poolpy, "slot"] + list(a), env=r.env, capture_output=True, text=True).returncode
    check("the command line takes LP1 names, not LP1ref or LP2", [cli("done", c) for c in ("LP1r", "LP1run", "LP2k", "LP1ref", "LP2")] ==
          [0, 0, 0, 2, 2])
    print("one LP1 at a time: %s" % ("%d FAILED" % len(bad) if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
