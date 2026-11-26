"""Continue 2026-11-25 (parity s223-FL18, Play): our InterMission screen ran over a live s223 (zones fired under it: h31 and
its checkpoint 3 s after it came up; you could still move). LP1 runs no stage there. Now, while the screen is up
(before START): the game is paused (LP2's own pause), the mission runtime runs no zones / radio / stage hooks, and the
input is ours. Uses the door's test screen (ui.intermission N) over s223: stand in zone h31 under it -> no checkpoint,
no 13/23; close it -> unpaused, h31 fires as you stand there."""

NAME = "InterMission screen holds the stage under it: paused, no zones, no movement (s223 h31)"
NEEDS = None
TAGS = ("continue",)


def run(s):
    s.warp("lp1 104")   # another mission first: s223 then starts fresh (a reload of s223 would go back to its checkpoint)
    s.warp("lp1 223")
    for _ in range(60):   # LP1's opening cut-scenes: skip them as a player would
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(1.0)
    cp0 = s.ok("mission", "status")["checkpoint"].get("from")
    s.check("fresh s223: checkpoint is not h31 yet", cp0 != "h31", cp=cp0)
    w0 = int(s.ok("mission", "flags")["mission"][5], 16)
    # the screen, then at once into zone h31 (continue point + 13/23): the teleport is a door job at the next safe point,
    # where the runtime already sees the screen (while paused there is no player to teleport)
    s.ok("write", "ui.intermission", 1)
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
    s.ok("teleport", 460.0, 2224.0, -55127.9)
    s.sleep(1.0)
    s.check("InterMission screen up", s.read("ui.intermission", 0) == 1)
    s.check("the game is paused under it", s.read("ui.paused", -1) == 1, paused=s.read("ui.paused", -1))
    s.sleep(3.0)
    st = s.ok("mission", "status")
    w1 = int(s.ok("mission", "flags")["mission"][5], 16)
    s.check("no zone under the screen: h31's checkpoint not taken", st["checkpoint"].get("from") != "h31", cp=st["checkpoint"].get("from"))
    s.check("no zone under the screen: 13/23 not set", not (w1 & 0x100) or (w0 & 0x100), before=hex(w0), after=hex(w1))
    s.ok("write", "ui.intermission", 0)
    s.sleep(2.0)
    s.check("closed: unpaused", s.read("ui.paused", -1) == 0)
    st = s.ok("mission", "status")
    s.check("closed: h31 fires where you stand", st["checkpoint"].get("from") == "h31", cp=st["checkpoint"].get("from"))
