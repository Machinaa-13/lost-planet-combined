"""Forge4 (2026-12-09): Construct with a controller (notes/construct.md "Pad"). In the dev room, through the door's fake
pad 0 (construct pad ...; LP2's own XInput read is replaced for a moment): L3 + R3 enters edit mode, the left stick
flies, A places the item you picked, X opens its settings, B closes them, Y deletes, LB + RB + D-pad left undoes,
D-pad up turns snap off and on, L3 + R3 again starts the play-test; unsaved edits are auto-saved. The status panel's budget meter counts against
the caps. Construct is off by default: the scenario turns it on for the session."""
import os

NAME = "construct: controller - toggle, fly, place, settings, delete, undo, snap, budget (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def pad(s, buttons="none", lx=0, ly=0, rx=0, ry=0, lt=0, rt=0, hold=0.2, after=0.3):
    s.ok("construct", "pad", buttons, lx, ly, rx, ry, lt, rt, hold)
    s.sleep(hold + after)


def status(s):
    return s.ok("construct", "status")


def wait(s, pred, secs=3.0):
    """Forge9 (Turbo3): the status after the game has acted (a busy PC stalls frames for a second or more)."""
    t = 0.0
    while True:
        st = status(s)
        if pred(st) or t >= secs:
            return st
        s.sleep(0.2)
        t += 0.2


def items(s, n, secs=3.0):
    t = 0.0
    while True:
        L = s.ok("construct", "list")["items"]
        if len(L) == n or t >= secs:
            return L
        s.sleep(0.2)
        t += 0.2


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ok("construct", "new")
    s.ok("construct", "off")
    pad(s, "l3+r3")
    st = wait(s, lambda x: x["mode"] == "edit")
    s.check("L3 + R3: edit mode", st["mode"] == "edit", mode=st["mode"])
    for _ in range(3):   # Forge9 12-23: an older auto-save / saved layout of the dev room is offered first: start empty
        if not status(s).get("ask"):
            break
        s.ok("construct", "answer", "no")
        s.sleep(0.4)
    s.ok("construct", "cam", 0, 300, -600, 0, -30)
    s.sleep(0.5)
    e0 = status(s)["cursor"]["eye"]
    pad(s, ly=32000, hold=1.0)
    e1 = wait(s, lambda x: x["cursor"]["eye"][2] - e0[2] > 300)["cursor"]["eye"]
    s.check("left stick forward flies the camera forward", e1[2] - e0[2] > 300 and abs(e1[0] - e0[0]) < 50, before=e0, after=e1)
    st = status(s)
    s.check("the hints switched to the controller", st.get("pad") is True)

    s.ok("construct", "cam", 0, 300, -600, 0, -30)
    s.ok("construct", "pick", "uWp30")
    s.sleep(0.5)
    pad(s, "a")
    L = items(s, 1)
    s.check("A places the picked item at the cursor", len(L) == 1 and L[0]["class"] == "uWp30", items=L)
    s.sleep(0.5)
    pad(s, "x")
    st = wait(s, lambda x: str(x.get("panel", "")).startswith("settings"))
    s.check("X on it opens its settings", str(st.get("panel", "")).startswith("settings"), panel=st.get("panel"))
    pad(s, "b")
    st = wait(s, lambda x: x.get("panel") == "")
    s.check("B closes them", st.get("panel") == "", panel=st.get("panel"))
    pad(s, "y")
    s.check("Y deletes what you point at", len(items(s, 0)) == 0)
    pad(s, "lb+rb", hold=0.6, after=0.0)
    pad(s, "lb+rb+left", hold=0.3)
    s.check("LB + RB + D-pad left: undo", len(items(s, 1)) == 1)
    pad(s, "up")
    off = wait(s, lambda x: x.get("snap") is False).get("snap")
    pad(s, "up")
    on = wait(s, lambda x: x.get("snap") is True).get("snap")
    s.check("D-pad up turns snap off and on", off is False and on is True, first=off, second=on)
    pad(s, "x")
    s.ok("construct", "cam", 0, 300, -600, 0, 60)   # look up: nothing under the cursor, so X is the library
    s.sleep(0.3)
    pad(s, "b")
    pad(s, "x")
    st = wait(s, lambda x: x.get("panel") == "library")
    s.check("X with nothing under the cursor opens the library", st.get("panel") == "library", panel=st.get("panel"))
    pad(s, "b")

    # budget: 3 of 12 VS = 25 % is the fullest cap
    for k in range(3):
        s.ok("construct", "place", "uVs00", -600 + 600 * k, 0, 900, 180)
    st = wait(s, lambda x: x.get("live_units", 0) >= 4)
    b = st["budget"]
    s.check("status counts against the caps", b.get("vs") == 12 and len(s.ok("construct", "list")["items"]) == 4,
            budget=b)
    s.check("live units counted", st.get("live_units", 0) >= 4, live_units=st.get("live_units"))
    pad(s, "l3+r3")
    s.check("L3 + R3 again: play-test", wait(s, lambda x: x["mode"] == "play")["mode"] == "play")

    # periodic auto-save of unsaved edits (every 3 s here; [Construct] AutoSaveMinutes=3 by default)
    st = status(s)
    auto = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", st["map"] + ".autosave.json")
    s.cleanups.append(lambda: os.path.exists(auto) and os.remove(auto))
    s.cleanups.append(lambda: s.call("construct", "autosave", 3))
    if os.path.exists(auto):
        os.remove(auto)
    s.ok("construct", "autosave", 0.05)
    s.ok("construct", "place", "uVs00", 600, 0, 1500, 180)
    s.sleep(4.5)
    st = status(s)
    s.check("unsaved edits are auto-saved every few minutes", bool(st.get("autosaved")) and os.path.exists(auto),
            autosaved=st.get("autosaved"), file=auto)
    s.ok("construct", "off")
