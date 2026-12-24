"""Roar7 2026-12-23: LP1's cut-scene subtitles (lp1_demo.cpp, ImGui's foreground list) were drawn over our pause menu
("They killed our comrades..." across the MODIFIERS page). Now none of the demo's drawing (subtitle, fades, 16:9 bars)
while one of our full-screen menus is open (mission.cpp Lp1RadioCovered: pause menu, Tab, Action Report, alert, MISSION
FAILED, hint screen, bug note, customize room); the demo runs on and its line is back when the menu closes.
LP2's own subtitle / radio call is ours too (ui_hud.cpp DrawSubtitles, LP2's Flash hidden) and is not drawn under our
menus (ui_main.cpp returns before HudFrame). Both themes."""
NAME = "Menus over subtitles: no LP1 cut-scene line over our pause menu (both themes); back when it closes"
NEEDS = None
TAGS = ("ui", "menus", "demo", "roar7")
XFAIL = None

import time


def demo(s):
    return s.call("mission", "demo")


def run(s):
    s.cleanups.append(lambda: s.call("write", "ui.pause", 0))
    s.cleanups.append(lambda: s.call("mission", "demo", "skip"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    theme0 = s.read("ui.theme")
    s.cleanups.append(lambda: s.call("write", "ui.theme", theme0))
    s.warp("lp1 111", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("mission", "demo", "play", "d11x00")   # Mission 1's closing demo: lines from frame 131
    t0 = time.time()
    d = {}
    while time.time() - t0 < 30:
        d = demo(s)
        if d.get("subtitle") and d.get("subtitle_drawn"):
            break
        time.sleep(0.2)
    s.check("a demo line is on screen", bool(d.get("subtitle")) and d.get("subtitle_drawn") is True,
            frame=d.get("frame"), sub=d.get("subtitle"))
    def due(timeout=6.0):
        """the demo state at a moment it has a line due"""
        t1, d1 = time.time(), {}
        while time.time() - t1 < timeout:
            d1 = demo(s)
            if d1.get("subtitle"):
                time.sleep(0.1)   # one more Present with that line
                return demo(s)
            time.sleep(0.1)
        return d1

    for th in (0, 1):
        s.write("ui.theme", th, undo=False)
        s.write("ui.pause", 1, undo=False)
        time.sleep(0.5)
        d = due()
        s.check("theme %d: pause menu open, the line is due but not drawn over it" % th,
                s.read("ui.pause") == 1 and bool(d.get("subtitle")) and d.get("subtitle_drawn") is False,
                frame=d.get("frame"), sub=d.get("subtitle"), drawn=d.get("subtitle_drawn"))
        s.write("ui.pause", 0, undo=False)
        time.sleep(0.5)
        d = due()
        s.check("theme %d: menu closed, the line is back" % th, bool(d.get("subtitle")) and d.get("subtitle_drawn") is True,
                frame=d.get("frame"), sub=d.get("subtitle"), drawn=d.get("subtitle_drawn"))
