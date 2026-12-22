"""Forge8 (2026-12-22): Construct's saved maps are safe (ForgeCheck section A; notes/construct.md "Round 8"). Dev room,
real key presses through the fake keyboard (construct keys), door only to set up and read: opening Construct on a map
with a saved layout offers it (Esc starts empty); Ctrl+S over a layout not loaded this session asks first (Esc keeps
it, Enter replaces it and the old file goes to lpc\\construct\\backup); Ctrl+O loads (not the library) and asks first
when there is unsaved work (that work goes to the auto-save); a failed write (faked full disk) leaves the saved file
as it was, also for a prefab rename; a damaged file loads nothing and changes nothing; an item with a bad number is
left out, said so, and written back by the next save; a newer auto-save is offered on opening; typed positions past
100 km are refused. The map's own files (and the backups) are moved aside first and put back after."""
import json
import os
import shutil

NAME = "construct: saved maps are safe (asks before replacing, Ctrl+O, failed writes, damaged files, kept items, backups) (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def st(s):
    return s.ok("construct", "status")


def key(s, k, wait=0.5, until=None, timeout=8.0):
    """a real key press (the fake keyboard, merged where DirectInput's state arrives); then wait, or until
    until(status) holds (a busy PC stalls frames for seconds)"""
    s.ok("construct", "keys", k, 0.12)
    s.sleep(wait)
    if until:
        t = 0.0
        while t < timeout and not until(st(s)):
            s.sleep(0.25)
            t += 0.25


def layout(items):
    return json.dumps({"format": "lpc-construct", "version": 1, "map": "x", "items": items}, indent=1)


def item(i, x, kind="weapon", cls="uWp08"):
    return {"id": i, "type": kind, "class": cls, "pos": [x, 0, -600], "yaw": 0}


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "failwrite", 0))
    s.ok("construct", "edit")
    m = st(s)["map"]
    d = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct")
    os.makedirs(d, exist_ok=True)
    f, auto, bak = os.path.join(d, m + ".json"), os.path.join(d, m + ".autosave.json"), os.path.join(d, "backup")
    aside = []
    for p in (f, auto, bak):   # the map's own files go aside (renames only: pool files are hard links) and come back
        if os.path.exists(p):
            os.rename(p, p + ".scenario_aside")
            aside.append(p)

    def restore():
        for p in (f, auto, f + ".tmp"):
            if os.path.exists(p):
                os.remove(p)
        if os.path.isdir(bak):
            shutil.rmtree(bak)
        for p in aside:
            os.rename(p + ".scenario_aside", p)
    s.cleanups.append(restore)

    def count(p=f):
        with open(p, encoding="utf-8") as h:
            return len(json.load(h)["items"])

    def write(p, text):   # a new file (never through an existing directory entry)
        if os.path.exists(p):
            os.remove(p)
        with open(p, "w", encoding="utf-8") as h:
            h.write(text)

    # --- a saved layout this session never loaded
    s.ok("construct", "new")
    s.ok("construct", "off")
    s.ok("construct", "forget")
    write(f, layout([item(1, 0), item(2, 200)]))
    key(s, "grave", 0.3, lambda a: a.get("ask"))   # the Construct key, from off
    a = st(s)
    s.check("opening Construct on a map with a saved layout offers it", a["mode"] == "edit" and "saved layout (2 items" in a.get("ask", ""), ask=a.get("ask"), mode=a.get("mode"))
    key(s, "esc", 0.3, lambda a: not a.get("ask"))
    a = st(s)
    s.check("Esc: starts empty", not a.get("ask") and a["items"] == 0, ask=a.get("ask"), items=a["items"])
    s.ok("construct", "place", "uWp08", 0, 0, -800, 0)
    key(s, "ctrl+s", 0.3, lambda a: a.get("ask"))
    a = st(s)
    s.check("Ctrl+S over a layout not loaded asks first", "haven't loaded" in a.get("ask", ""), ask=a.get("ask"))
    key(s, "esc", 0.3, lambda a: not a.get("ask"))
    s.check("Esc keeps the saved layout (2 items)", count() == 2 and not st(s).get("ask"), n=count())
    key(s, "ctrl+s", 0.3, lambda a: a.get("ask"))
    key(s, "enter", 0.3, lambda a: not a.get("dirty"))
    s.check("Enter replaces it (1 item); the old one is backup 1", count() == 1 and count(os.path.join(bak, m + ".1.json")) == 2,
            n=count(), backups=sorted(os.listdir(bak)) if os.path.isdir(bak) else None)

    # --- Ctrl+O loads; with unsaved work it asks first
    s.ok("construct", "place", "uWp08", 300, 0, -800, 0)
    key(s, "ctrl+o", 0.3, lambda a: a.get("ask"))
    a = st(s)
    s.check("Ctrl+O with unsaved work asks first (no library)", "unsaved changes" in a.get("ask", "") and a.get("panel") != "library",
            ask=a.get("ask"), panel=a.get("panel"))
    key(s, "enter", 0.3, lambda a: a["items"] == 1)
    a = st(s)
    s.check("Enter loads the saved layout (1 item); the unsaved work went to the auto-save (2 items)",
            a["items"] == 1 and os.path.exists(auto) and count(auto) == 2, items=a["items"])

    # --- a failed write leaves the file as it was
    s.ok("construct", "place", "uWp08", 600, 0, -800, 0)
    s.ok("construct", "failwrite", 1)
    key(s, "ctrl+s", 0.3, lambda a: "disk" in a.get("toast", ""))
    a = st(s)
    s.check("a failed write (full disk): the message says so, the saved file is unchanged, no temp file left",
            "disk is full" in a.get("toast", "") and count() == 1 and not os.path.exists(f + ".tmp"), toast=a.get("toast"), n=count())
    key(s, "ctrl+s", 0.3, lambda a: not a.get("dirty"))
    s.check("the next Ctrl+S saves (2 items)", count() == 2, n=count())

    # --- a damaged file: nothing loaded, nothing changed
    write(f, '{"format": "lpc-construct", "version": 1, "items": [{"id": 1, "ty')
    key(s, "ctrl+o", 0.3, lambda a: "damaged" in a.get("toast", ""))
    a = st(s)
    s.check("a damaged file: 'damaged', the layout in the editor stays (2 items)", "damaged" in a.get("toast", "") and a["items"] == 2,
            toast=a.get("toast"), items=a["items"])

    # --- one bad item: left out, said so, written back
    write(f, layout([item(1, 0), item(2, 200), item(3, 1e9)]))
    key(s, "ctrl+o", 0.3, lambda a: a.get("ask") or "left out" in a.get("toast", ""))
    if st(s).get("ask"):
        key(s, "enter", 0.3, lambda a: "left out" in a.get("toast", ""))
    a = st(s)
    s.check("an item with a bad number is left out and said so; the rest loads", a["items"] == 2 and a.get("kept") == 1 and "left out" in a.get("toast", ""),
            items=a["items"], kept=a.get("kept"), toast=a.get("toast"))
    key(s, "ctrl+s", 0.3, lambda a: not a.get("dirty"))
    s.check("the next save writes it back (3 items in the file)", count() == 3, n=count())

    # --- rolling backups: the last 5, newest first
    for _ in range(7):
        s.ok("construct", "save")
    bs = sorted(x for x in os.listdir(bak) if x.startswith(m + ".") and x.endswith(".json"))
    s.check("seven more saves keep 5 rolling backups (.1 newest .. .5)", bs == [m + ".%d.json" % k for k in range(1, 6)] and count(os.path.join(bak, m + ".1.json")) == 3,
            backups=bs)

    # --- typed positions in range
    i = s.ok("construct", "list")["items"][0]["id"]
    r = s.call("construct", "prop", i, "x", 2e9)
    s.check("a position past 100 km is refused", not r.get("ok") and "100 km" in json.dumps(r), r=r)

    # --- a newer auto-save is offered on opening
    s.ok("construct", "new")
    s.ok("construct", "off")
    s.ok("construct", "forget")
    write(auto, layout([item(1, 0), item(2, 100), item(3, 200), item(4, 300)]))
    os.utime(f, (os.path.getmtime(auto) - 60, os.path.getmtime(auto) - 60))
    key(s, "grave", 0.3, lambda a: a.get("ask"))
    a = st(s)
    s.check("opening offers the newer auto-save (4 items)", "auto-save of this map (4 items" in a.get("ask", ""), ask=a.get("ask"))
    key(s, "enter", 0.3, lambda a: a["items"] == 4)
    a = st(s)
    s.check("Enter: the auto-save is loaded (4 items, unsaved)", a["items"] == 4 and a.get("dirty") is True, items=a["items"], dirty=a.get("dirty"))

    # --- a prefab rename that can't write keeps the prefab
    s.ok("construct", "failwrite", 0)
    s.ok("construct", "select", "all")
    s.ok("construct", "prefab", "save", "Zorb Safe")
    s.ok("construct", "failwrite", 1)
    s.call("construct", "prefab", "rename", "Zorb Safe", "to", "Zorb Moved")
    a = st(s)
    s.check("a prefab rename that can't write: the prefab keeps its name, no half rename", "Zorb Safe" in a.get("prefabs", []) and "Zorb Moved" not in a.get("prefabs", []),
            prefabs=a.get("prefabs"))
    s.ok("construct", "prefab", "delete", "Zorb Safe")
