"""Hint 2026-11-24: LP1 hint pages and Flow's InterMission screen never share the screen or the input. A page wanted
while the InterMission screen is up waits (LP1 has no hint there: the mission isn't running); a page that is up when
the InterMission screen opens goes away and the game isn't left paused."""
NAME = "hint vs InterMission: never over it, released when it opens"
NEEDS = None
TAGS = ("lp1", "hint", "s104")
XFAIL = None


def run(s):
    if s.call("mission", "status").get("stage") not in ("s104", "s111"):
        s.warp("lp1 104")
    s.sleep(1.0)
    s.write("lp1.hintCoop", 0, undo=False)
    s.cleanups.append(lambda: s.call("write", "lp1.hintCoop", -1))
    # 1. InterMission up -> a page waits
    s.ok("write", "ui.intermission", 2)
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
    s.wait("ui.intermission", ">=", 1, timeout=5)
    s.ok("write", "lp1.hint", 3)
    s.sleep(1.5)
    s.check("page waits while the InterMission screen is up", s.read("lp1.hintState") == 0 and s.read("lp1.hintQueued") >= 1,
            state=s.read("lp1.hintState"), queued=s.read("lp1.hintQueued"))
    s.ok("write", "ui.intermission", 0)
    r = s.wait("lp1.hintState", "==", 2, timeout=6)
    s.check("after the InterMission screen: the page shows", r.get("ok") and s.read("lp1.hint") == 3)
    # 2. page up -> InterMission opens -> the page goes, the game isn't held
    s.ok("write", "ui.intermission", 2)
    r = s.wait("lp1.hintState", "==", 0, timeout=4)
    s.check("InterMission opening releases the page", r.get("ok"))
    s.sleep(0.5)
    s.check("no hint pause left behind", s.read("ui.paused") == 0)
    s.ok("write", "ui.intermission", 0)
