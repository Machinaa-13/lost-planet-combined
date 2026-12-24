"""Turbo3 2026-12-23: one long frame doesn't take your character away. rb::CameraIfFresh() called the camera old after
0.5 s by the clock, so in a frame of 0.6 .. 1.2 s (PC at 100 %) our mission code, HUD and door saw "not in gameplay":
"spawn uAk09: not in gameplay" (mods1_enemies), "--near needs your character" (break5_s104_ice_shatter). Now it must also
have missed more than 2 game frames. Here: `spikes test 900` stalls the game thread right before our frame work, and a
spawn and a --near list are asked for in that frame."""
import threading

NAME = "a 0.9 s frame: your character is still there for our code (spawn, units --near)"
NEEDS = "dev"
TAGS = ("quick", "door", "camera")
XFAIL = None


def in_hitch(s, *cmd):
    """sends cmd 0.65 s into a 0.9 s standstill of the game thread: a read (units) is answered at once, a change (spawn)
    is applied in that same long frame"""
    out = {}
    t = threading.Thread(target=lambda: out.update(s.call(*cmd)))
    s.ok("spikes", "test", 900)
    s.sleep(0.65)
    t.start()
    t.join(10)
    return out


def run(s):
    s.ok("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.sleep(1)
    bad = []
    for _ in range(4):
        r = in_hitch(s, "units", "--near", 30)
        if not r.get("ok"):
            bad.append(str(r.get("error") or r)[:80])
        s.sleep(0.8)
    s.check("units --near in a 0.9 s frame, four times", not bad, bad=bad)
    r = in_hitch(s, "spawn", "uAk09", "here")
    s.check("spawn in a 0.9 s frame", r.get("ok") and r.get("unit"), got=str(r)[:140])
    if r.get("ref"):
        s.call("kill", r["ref"])
