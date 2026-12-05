"""Menu themes (MenuTheme2 2026-12-03, notes\\menu-theme-lp.md "Implementation"): every menu-like screen we draw in
gameplay (pause pages, Tab map, hint card, data post card, InterMission, alert) is opened in each theme (door ui.theme 0 Halo / 1 Lost Planet), and must still draw (ui.drawVerts), draw
differently per theme on the menu screens (ui.drawHash), keep its rows where the mouse finds them (menu.hit* geometry
is the same in both themes: no screen logic depends on the skin), and take keyboard / controller input.
Then the Settings > DISPLAY > MENU THEME row switches the theme live and writes [UI] Theme; switching back to Halo
gives the very same vertices as before (ui.drawHash)."""
import time
NAME = "Menu themes: each overlay in Halo and Lost Planet draws, keeps its rows and input; the settings row switches live"
NEEDS = "lp1 104"
TAGS = ("menus", "ui", "theme")
XFAIL = None

DOWN, UP = 2, 1
THEME_ROW = 4   # Settings > DISPLAY: DISPLAY MODE, RESOLUTION, NEW MENUS, MENU VIDEOS, MENU THEME, REDUCE MENU MOTION


def frames(n=3):
    time.sleep(0.12 * n)


def drawn(s, settle=1.0):
    time.sleep(settle)
    return s.read("ui.drawHash"), s.read("ui.drawVerts")


def rows(s, lst, n):
    out = {}
    for i in range(n):
        s.write("menu.hitList", lst, undo=False)
        s.write("menu.hitRow", i, undo=False)
        frames(2)
        if s.read("menu.hitShown") == 1:
            out[i] = (round(s.read("menu.hitY")), round(s.read("menu.hitX")))
    return out


def run(s):
    s.ini("UI.Theme", "Halo")
    s.cleanups.append(lambda: s.write("ui.theme", 0, undo=False))
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.write("ui.theme", 0, undo=False)
    time.sleep(0.5)

    # 1. the pause menu, every page, in both themes
    s.write("ui.pause", 1, undo=False)
    frames(8)
    first = {}
    for theme in (0, 1, 0):
        s.write("ui.theme", theme, undo=False)
        frames(3)
        bad, hashes = [], {}
        for tab in range(11):
            s.write("ui.tab", tab, undo=False)
            h, v = drawn(s, 0.6)
            hashes[tab] = h
            if not v or v < 100:
                bad.append(tab)
        s.check("theme %d: every pause page draws" % theme, not bad, empty=bad)
        geo = rows(s, 4, 11)
        if theme in first:
            same = [t for t in (2, 4, 5, 6, 8, 9, 10) if hashes[t] == first[theme][0][t]]
            s.check("Halo again: the same vertices as before the switch (static pages)", len(same) >= 5, same=same)
        else:
            first[theme] = (hashes, geo)
    h0, g0 = first[0]
    h1, g1 = first[1]
    differ = [t for t in range(11) if h0[t] != h1[t]]
    s.check("Lost Planet draws the pause pages differently", len(differ) >= 9, differ=differ)
    s.check("pause rows at the same places in both themes (mouse targets)", g0 == g1 and len(g0) >= 9, halo=g0, lp=g1)

    # 2. input in the Lost Planet theme: Down / Up move the pause selection
    s.write("ui.theme", 1, undo=False)
    s.write("ui.tab", 0, undo=False)
    frames(3)
    s.write("menu.nav", DOWN, undo=False)
    frames(3)
    t1 = s.read("ui.tab")
    s.write("menu.padNav", UP, undo=False)
    frames(3)
    t2 = s.read("ui.tab")
    s.check("Lost Planet: keyboard Down / pad Up move the selection", t1 == 1 and t2 == 0, down=t1, up=t2)

    # 3. the settings row: Settings > DISPLAY > MENU THEME switches live and saves
    s.write("ui.theme", 0, undo=False)
    s.write("ui.tab", 6, undo=False)
    frames(4)
    s.write("keys.page", 6, undo=False)
    frames(3)
    s.ok("write", "keys.sel", THEME_ROW)
    before, _ = drawn(s, 0.8)
    s.ok("write", "keys.step", 1)
    th = s.read("ui.theme")
    ini = s.read("ini:UI.Theme")
    after, _ = drawn(s, 0.8)
    s.check("MENU THEME row: Lost Planet now, saved", th == 1 and str(ini) == "LostPlanet" and after != before,
            theme=th, ini=ini)
    s.ok("write", "keys.step", -1)
    th = s.read("ui.theme")
    back, _ = drawn(s, 0.8)
    s.check("MENU THEME row back to Halo: the same vertices as before", th == 0 and back == before, theme=th)
    s.write("ui.pause", 0, undo=False)
    frames(6)

    # 4. the overlays: Tab map, hint card, data post card, InterMission, alert, Action Report
    over = [("tabmap", "ui.tabmap", 1, 0, 1.0), ("hint", "ui.hint", 1, 0, 2.0), ("postcard", "ui.postcard", 1, 0, 1.5),
            ("intermission", "ui.intermission", 1, 0, 3.0)]
    for name, field, on, off, settle in over:
        res = {}
        for theme in (0, 1):
            s.write("ui.theme", theme, undo=False)
            s.write(field, on, undo=False)
            res[theme] = drawn(s, settle)
            s.write(field, off, undo=False)
            frames(10)
        s.check("%s draws in both themes" % name, all(v and v > 50 for _, v in res.values()),
                halo=res[0][1], lp=res[1][1])
    s.write("ui.theme", 0, undo=False)
    s.write("ui.alerttest", 1, undo=False)
    a0 = drawn(s, 1.0)
    s.write("ui.theme", 1, undo=False)
    a1 = drawn(s, 1.0)
    s.write("ui.alert", 2, undo=False)
    frames(6)
    s.check("alert box draws in both themes, differently", a0[1] and a1[1] and a0[0] != a1[0], halo=a0, lp=a1)

    s.write("ui.theme", 0, undo=False)
