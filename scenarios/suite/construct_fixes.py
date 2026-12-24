"""Forge8 (2026-12-22): ForgeCheck sections B-F (notes/construct.md "Round 8"). Dev room, real key presses through the
fake keyboard / mouse (construct keys / mouse), door only to set up and read: Ctrl+D then right click takes the copy
back; Ctrl+D while carrying is refused with a message; Delete while carrying a group deletes the whole group (one
undo step); C flies down and Ctrl doesn't (Ctrl is only for shortcuts); H opens the keys panel and Esc closes it;
the map settings' LEAVE CONSTRUCT asks with unsaved work and then goes back to normal play (the work in the
auto-save); a kill zone over the only player spawn sends you back once, not every frame (3 s of grace, a warning)."""
import os

NAME = "construct: Ctrl+D cancel, carrying a group, C down / Ctrl not, keys panel, leave Construct, kill zone over the spawn (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def st(s):
    return s.ok("construct", "status")


def wait(s, pred, timeout=8.0):
    t = 0.0
    a = st(s)
    while t < timeout and not pred(a):
        s.sleep(0.25)
        t += 0.25
        a = st(s)
    return a


def key(s, k, until=None, secs=0.12):
    s.ok("construct", "keys", k, secs)
    s.sleep(0.3)
    return wait(s, until) if until else st(s)


def new_id(r):
    return int(r["new"].split()[0][1:])


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    d = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct")
    auto = os.path.join(d, "dev.autosave.json")
    aside = auto + ".scenario_aside"
    if os.path.exists(auto):
        os.rename(auto, aside)

    def restore():
        if os.path.exists(auto):
            os.remove(auto)
        if os.path.exists(aside):
            os.rename(aside, auto)
    s.cleanups.append(restore)
    s.ok("construct", "new")
    s.ok("construct", "edit")
    s.ok("construct", "cam", 0, 400, -900, 0, -25)
    s.sleep(0.5)

    # --- Ctrl+D, then right click: the copy goes again (28)
    w = new_id(s.ok("construct", "place", "uWp08", 0, 0, 0, 0))
    n0 = st(s)["items"]
    s.ok("construct", "cam", 0, 200, -300, 0, -29.5)   # the reticle on the weapon
    a = wait(s, lambda a: a.get("hover") == w, 4.0)
    s.check("aiming at the weapon", a.get("hover") == w, hover=a.get("hover"))
    key(s, "ctrl+d", lambda a: a["items"] == n0 + 1)
    a = st(s)
    s.check("Ctrl+D: a copy in hand", a["items"] == n0 + 1 and a.get("grab"), items=a["items"], grab=a.get("grab"))
    key(s, "ctrl+d", lambda a: "put down" in a.get("toast", ""))
    a = st(s)
    s.check("Ctrl+D while carrying: refused with a message, nothing added", a["items"] == n0 + 1 and "put down" in a.get("toast", ""),
            items=a["items"], toast=a.get("toast"))
    s.ok("construct", "mouse", 0, 0, "r", 0.12)
    a = wait(s, lambda a: a["items"] == n0)
    s.check("right click: the copy is taken back (not left 1 m to the side)", a["items"] == n0 and not a.get("grab") and "removed" in a.get("toast", "").lower(),
            items=a["items"], toast=a.get("toast"))

    # --- Delete while carrying a group (12)
    b = new_id(s.ok("construct", "place", "uWp08", 200, 0, 0, 0))
    s.ok("construct", "select", w, b)
    s.ok("construct", "grab", w)
    a = st(s)
    n1 = a["items"]
    key(s, "del", lambda a: a["items"] == n1 - 2)
    a = st(s)
    s.check("Delete while carrying a group: the whole group goes", a["items"] == n1 - 2 and not a.get("grab"), items=a["items"], before=n1)
    key(s, "ctrl+z", lambda a: a["items"] == n1)
    s.check("one undo brings both back", st(s)["items"] == n1, items=st(s)["items"])

    # --- C flies down, Ctrl doesn't (26)
    s.ok("construct", "cam", 0, 400, -900, 0, -25)
    s.sleep(0.4)
    y0 = st(s)["cam"][1]
    key(s, "ctrl", secs=0.6)
    s.sleep(0.4)
    y1 = st(s)["cam"][1]
    key(s, "c", secs=0.6)
    s.sleep(0.4)
    y2 = st(s)["cam"][1]
    s.number("c_down_cm", round(y1 - y2), "cm")
    s.check("Ctrl alone doesn't move the camera; C flies down", abs(y1 - y0) < 1 and y1 - y2 > 100, y=[round(y0), round(y1), round(y2)])

    # --- the keys panel (help)
    a = key(s, "h", lambda a: a.get("help_open"))
    s.check("H opens the keys panel", a.get("help_open") is True)
    a = key(s, "esc", lambda a: not a.get("help_open"))
    s.check("Esc closes it", a.get("help_open") is False)

    # --- a kill zone over the only spawn (30)
    s.ok("construct", "new")
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    s.ok("construct", "place", "killzone", 0, 0, -600, 0)
    k0 = st(s).get("zone_kills", 0)   # Turbo3 2026-12-23: it counts since the game started: construct_zones before this left 3
    r = s.ok("construct", "play", "nobake")
    s.sleep(4.5)
    a = st(s)
    s.check("a kill zone over the spawn: sent back at most twice in 4.5 s (not every frame), and told why",
            a.get("zone_kills", 99) - k0 <= 2 and ("kill zone" in str(r) or "kill zone" in a.get("toast", "").lower()),
            kills=a.get("zone_kills", 0) - k0, toast=a.get("toast"), play=r.get("where", r))
    s.ok("construct", "edit")

    # --- leave Construct from the map settings (27)
    s.ok("construct", "place", "uWp08", 0, 0, 0, 0)
    r = s.ok("construct", "prop", "map", "leave", 0)
    a = wait(s, lambda a: a.get("ask"))
    s.check("leave with unsaved work asks first", "unsaved" in a.get("ask", ""), ask=a.get("ask"))
    a = key(s, "enter", lambda a: a["mode"] == "off")
    s.check("Enter: Construct is off, normal play; the work is in the auto-save", a["mode"] == "off" and os.path.exists(auto),
            mode=a["mode"], toast=a.get("toast"))
