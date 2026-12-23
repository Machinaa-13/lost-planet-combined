"""Menus (2026-11-28): click-to-edit value rows and click-to-open pages in the pause menu, by injected door input only
(menu.mx / my / click / wheel / nav / padNav; never real input). Chris: "Scrolling while hovering causes it to change -
you should be pressing it, then you would be allowed to scroll or change it with direction keys", and "in game menus it
would be nice to press to be in the menu, so if I hover over something else it doesn't switch my menus on me".
Uses the pause menu (the runner's copy is in gameplay): the settings pages and the MODIFIERS rule list are the same code
as the main menu's SETTINGS and the lobby's MODIFIERS (ui_setpages.cpp, ui_menu.cpp RulesList).
  1. hovering every pause row keeps the open page (OBJECTIVES); a click opens another
  2. host rule CHANGE RULES MID-GAME On: MODIFIERS row; a click on the WEAPONS category opens it (Roar6); the wheel
     over a rule moves the highlight, changes nothing;
     a click edits it (menu.editing), the wheel then changes it; Esc ends editing and stays on the page
  3. SETTINGS > CAMERA: the same; Enter ends editing; < > click steps once without editing; keys / pad Left / Right
     change the highlighted row directly
  4. CHANGE RULES MID-GAME Off: the MODIFIERS row is gone"""
import time
NAME = "Menus: wheel scrolls, click edits a value, hover never switches a page (pause menu, settings, modifiers)"
NEEDS = "lp1 104"   # gameplay for the pause menu
TAGS = ("menus", "ui")
XFAIL = None

UP, DOWN, LEFT, RIGHT, ACCEPT, BACK = 1, 2, 4, 8, 16, 32
T_OBJ, T_SET, T_MOD = 1, 6, 7


def frames(n=3):
    time.sleep(0.12 * n)


def hit(s, lst, row):
    s.write("menu.hitList", lst)
    s.write("menu.hitRow", row)
    frames(2)
    return {k: s.read("menu." + k) for k in ("hitShown", "hitY", "hitX", "hitVX", "hitLX", "hitRX")}


def point(s, x, y):
    s.write("menu.mx", int(x))
    s.write("menu.my", int(y))
    frames(2)


def click(s):
    s.write("menu.click", 1)
    frames(4)


def wheel(s, n):
    s.write("menu.wheel", n)
    frames(3)


def nav(s, bits, pad=False):
    s.write("menu.padNav" if pad else "menu.nav", bits)
    frames(3)


def run(s):
    s.ini("Rules.MidGameRules", "On")
    time.sleep(1.2)
    s.cleanups.append(lambda: s.write("ui.pause", 0))
    s.write("ui.pause", 1)
    frames(8)
    s.write("ui.tab", T_OBJ)
    frames(3)

    # 1. hover every row: the page stays; the MODIFIERS row is there
    rows = []
    for i in range(11):
        g = hit(s, 4, i)
        if g["hitShown"] == 1:
            rows.append((i, g))
    s.check("pause rows drawn, MODIFIERS among them", any(i == T_MOD for i, _ in rows), rows=[i for i, _ in rows])
    switched = []
    for i, g in rows:
        point(s, g["hitX"], g["hitY"])
        if s.read("ui.tab") != T_OBJ:
            switched.append(i)
    s.check("hovering never switches the page", not switched, switched=switched)
    g = dict(rows).get(T_MOD)
    point(s, g["hitX"], g["hitY"])
    click(s)
    s.check("a click opens MODIFIERS", s.read("ui.tab") == T_MOD, tab=s.read("ui.tab"))

    # 2. the rule list: LOADOUTS (kRules row 8), in the WEAPONS category (Roar6 2026-12-22: categories first; a click
    # on a category opens it)
    g = hit(s, 5, 2)
    point(s, g["hitX"], g["hitY"])
    click(s)
    s.check("modifiers: a click on WEAPONS opens it", s.read("menu.modCat") == 2, cat=s.read("menu.modCat"))
    c0 = s.read("menu.changes")
    g = hit(s, 2, 8)
    point(s, g["hitVX"], g["hitY"])
    wheel(s, -1)
    wheel(s, 1)
    s.check("modifiers: the wheel over a value changes nothing", s.read("menu.changes") == c0, changes=s.read("menu.changes") - c0)
    g = hit(s, 2, 8)
    point(s, g["hitX"], g["hitY"])
    click(s)
    s.check("modifiers: a click edits, no change", s.read("menu.editing") == 1 and s.read("menu.changes") == c0)
    wheel(s, 1)
    wheel(s, -1)
    s.check("modifiers: the wheel while editing changes it (twice)", s.read("menu.changes") == c0 + 2, changes=s.read("menu.changes") - c0)
    nav(s, BACK)
    s.check("modifiers: Esc ends editing, the page stays", s.read("menu.editing") == 0 and s.read("ui.pause") == 1 and s.read("ui.tab") == T_MOD)

    # 3. settings > CAMERA row 1
    g = dict(rows).get(T_SET)
    point(s, g["hitX"], g["hitY"])
    click(s)
    s.check("a click opens SETTINGS", s.read("ui.tab") == T_SET, tab=s.read("ui.tab"))
    s.write("keys.page", 2)
    frames(4)
    c1 = s.read("menu.changes")
    g = hit(s, 3, 1)
    point(s, g["hitVX"] if g["hitVX"] > 0 else g["hitX"], g["hitY"])
    wheel(s, -1)
    wheel(s, 1)
    s.check("settings: the wheel over a value changes nothing", s.read("menu.changes") == c1, changes=s.read("menu.changes") - c1)
    g = hit(s, 3, 1)
    point(s, g["hitX"], g["hitY"])
    click(s)
    s.check("settings: a click edits, no change", s.read("menu.editing") == 1 and s.read("menu.changes") == c1)
    wheel(s, 1)
    wheel(s, -1)
    nav(s, ACCEPT)
    s.check("settings: wheel while editing x2, Enter ends editing", s.read("menu.changes") == c1 + 2 and s.read("menu.editing") == 0,
            changes=s.read("menu.changes") - c1)
    g = hit(s, 3, 1)
    if g["hitRX"] > 0:
        point(s, g["hitRX"], g["hitY"])
        click(s)
        g = hit(s, 3, 1)
        point(s, g["hitLX"], g["hitY"])
        click(s)
        s.check("settings: < > clicks step once each, no editing", s.read("menu.changes") == c1 + 4 and s.read("menu.editing") == 0,
                changes=s.read("menu.changes") - c1)
    c2 = s.read("menu.changes")
    nav(s, RIGHT)
    nav(s, LEFT)
    nav(s, RIGHT, pad=True)
    nav(s, LEFT, pad=True)
    s.check("settings: keyboard and pad Left / Right change directly", s.read("menu.changes") == c2 + 4, changes=s.read("menu.changes") - c2)

    # 4. CHANGE RULES MID-GAME Off: no MODIFIERS row
    s.ini("Rules.MidGameRules", "Off")
    time.sleep(1.5)
    g = hit(s, 4, T_MOD)
    s.check("CHANGE RULES MID-GAME Off: no MODIFIERS row", g["hitShown"] == 0, shown=g["hitShown"])
    s.write("ui.pause", 0)
    frames(5)
