r"""Cine14 2026-12-23 (crashes LP2g 20261222-172122, LP2r 20261223-182356: call to address 0 out of uGlobalScheduler's
destructor 0x008B8C00). At every area change LP2 deletes the six area schedulers first and then goes through their old
addresses; it crashes when that freed memory already holds something that looks alive ([General] AreaExitSafe,
dll\src\areaexit.cpp, notes\engine\areas-and-loading.md "Area schedulers").
Makes that happen every time: area.exitPoison 1 leaves the crash's words in the six until their owner is gone.
Without the fix the first area change below crashes. Ways out: the pause menu's restart checkpoint / restart mission and
a warp, with an LP1 cut-scene playing, paused by `time pause`, or none."""
import os
import time

NAME = "area change with the area schedulers' freed memory in use again: no crash (menu restarts and warp, LP1 cut-scene playing / paused)"
NEEDS = "lp1 223"
TAGS = ("areaexit", "crash", "demo", "s223")
XFAIL = None

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
if os.path.basename(ROOT) != "Lost Planet Combined":
    ROOT = r"D:\Lost Planet Combined"
WAYS = [("restart checkpoint", None), ("restart checkpoint", "playing"), ("restart mission", "playing"),
        ("warp", "playing"), ("warp", "paused")]


def crash_files(copy):
    d = os.path.join(ROOT, "game", copy, "crash")
    return set(f for f in os.listdir(d) if f.endswith("-exception.txt")) if os.path.isdir(d) else set()


def quiet(s):
    for _ in range(100):
        if s.call("mission", "demo", "status").get("state") == "idle":
            return True
        s.call("mission", "demo", "skip")
        s.sleep(0.3)
    return False


def play(s, demo="d22x01"):
    s.ok("mission", "demo", "play", demo)
    t0 = time.time()
    while time.time() - t0 < 30:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" and d.get("frame", 0) >= 20:
            return True
        s.sleep(0.05)
    return False


def leave(s, way):
    if way == "warp":
        return s.call("warp", "lp1", "223").get("ok")
    for _ in range(40):
        if s.read("ui.pause"):
            break
        s.call("write", "ui.pause", 1)
        s.sleep(0.1)
    return s.call("write", "ui.action", {"restart checkpoint": 2, "restart mission": 3}[way]).get("ok")


def run(s):
    before = crash_files(s.copy)
    if not s.check("the fix is on", s.read("area.exitSafe") == 1):
        return
    s.cleanups.append(lambda: s.call("write", "area.exitPoison", 0))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.ok("write", "area.exitPoison", 1)
    for way, scene in WAYS:
        what = "%s, cut-scene %s" % (way, scene or "none")
        quiet(s)
        if scene:
            s.check(what + ": plays", play(s))
        if scene == "paused":
            s.call("time", "pause")
            s.sleep(0.3)
        ex, st, po = [s.read("area." + k) for k in ("exits", "exitStale", "exitPoisoned")]
        s.check(what + ": accepted", bool(leave(s, way)))
        t0 = time.time()
        while time.time() - t0 < 40 and (s.read("area.exits") or 0) <= ex:
            s.sleep(0.2)
        s.sleep(3.0)
        if crash_files(s.copy) - before:
            break
        ex2, st2, po2 = [s.read("area." + k) for k in ("exits", "exitStale", "exitPoisoned")]
        s.check(what + ": the area changed", ex2 > ex, exits=ex2 - ex)
        s.check(what + ": all six freed schedulers held the crash's words", po2 - po == 6 * (ex2 - ex), poisoned=po2 - po)
        s.check(what + ": none of them left in the owner's list", st2 == st, stale=st2 - st)
        s.settle()
    new = crash_files(s.copy) - before
    s.number("new_crash_reports", len(new))
    s.check("no new crash report", not new, files=sorted(new))
    st = s.call("status")
    s.check("back in aArea_1_08", st.get("area") == "aArea_1_08", area=st.get("area"))
    quiet(s)
