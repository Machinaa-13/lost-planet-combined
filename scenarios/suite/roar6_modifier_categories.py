"""Roar6 2026-12-22 (Chris: "Also categorize all the modifiers"; ui\\ui_menu.cpp RulesList / kCats): the host rules
come as 9 categories first (name + how many rules are off their default), then the chosen category's rules with a tab
strip (Q / E, LB / RB, a click). Driven in the pause menu's MODIFIERS page (CHANGE RULES MID-GAME On): the same
RulesList as the lobby's MODIFIERS and a guest's read-only view.
  1. every rule is in exactly one category (menu.catErrors 0; the build also has a static_assert on the count);
  2. the category list: Down with the keyboard and the controller visits the 9 categories and RESET ALL;
  3. each category opened from the list (keyboard Enter for even ones, controller A for odd ones): Down visits each of
     its rules and its RESET row; together the 9 categories reach all 52 rules; Back returns to the list;
  4. Q / E and LB / RB switch category inside;
  5. RESET ALL (asks first), then one value changed in each category (Right / pad Right): LPC.ini [Rules] has the new value for exactly that key,
     the list's counts say "changed"; a fresh read of LPC.ini (menu.modReread: what a restart does) gives the same;
  6. RESET <category>: the YES / NO box first (NO keeps the value), YES puts the category back to its defaults;
  7. a hitch while a category is open (the game's process paused for 0.6 s): the category stays open and the next Right
     changes its rule (Mods1 2026-12-24: the page took a gap over 0.3 s for a new opening and went back to the list);
     closing and opening the pause menu still starts at the category list;
  8. all values put back as they were.
The restart itself (copy stopped and started) was checked by hand for Roar6 (notes\\new-ui.md)."""
import ctypes
import time
NAME = "Modifiers: 9 categories first, every rule reachable by keyboard and controller, a change per category saved"
NEEDS = "lp1 104"
TAGS = ("ui", "menus", "modifiers", "roar6")
XFAIL = None

UP, DOWN, LEFT, RIGHT, ACCEPT, BACK, PREV, NEXT = 1, 2, 4, 8, 16, 32, 128, 256
T_MOD = 7
CATS = [   # = ui_menu.cpp kCats (the order the list shows)
    ("GENERAL", ["MidGameRules", "FriendlyFire", "BattleGauge", "RespawnTime"]),
    ("SQUAD", ["Characters", "Lp1Partners", "SquadDrops"]),
    ("WEAPONS", ["Arsenal", "Loadouts", "Loadout", "KeepWeapons", "ActiveReload", "ReloadCancel", "ReloadThroughJump",
                 "SwapWhileMoving", "WeakSpots", "Ammo", "FireRate", "BlastSize"]),
    ("THERMAL ENERGY", ["ThermalEnergy", "TEngSupplier", "LifeSteal", "FreeHealing"]),
    ("ENEMIES", ["EnemyScaling", "CoopHealthPerPlayer", "CoopBotWeight", "EnemyHitReactions", "EnemySenses", "EnemySpeed",
                 "EnemyDamage", "AkridSize", "EnemyAggression", "EnemyAim", "EnemyDodge"]),
    ("MOVEMENT", ["Movement", "Knockdowns", "DoubleRoll", "Gravity"]),
    ("VITAL SUITS", ["VsMovement", "VsArmor", "VsEnergy", "HoverTime"]),
    ("SPRINT", ["Sprint", "SprintOmni", "SprintSwap", "SprintTeng", "LP2Dash"]),
    ("GRAPPLE", ["GrappleRange", "GrappleInAir", "GrappleChain", "GrappleAfterFlip", "GrappleShoot"]),
]
DEFAULT = {   # option 0's LPC.ini value of each rule (ui_menu.cpp kRules)
    "MidGameRules": "Off", "BattleGauge": "Default", "FriendlyFire": "Blowback", "Arsenal": "Full", "Characters": "Own",
    "Lp1Partners": "Off", "SquadDrops": "On", "TEngSupplier": "On", "Loadouts": "Found", "Loadout": "Game",
    "KeepWeapons": "Off", "Movement": "Hybrid", "VsMovement": "Movement", "Knockdowns": "Movement", "EnemyScaling": "Auto",
    "CoopHealthPerPlayer": "0.5", "CoopBotWeight": "0.5", "EnemyHitReactions": "LP1", "ThermalEnergy": "Normal",
    "Sprint": "On", "SprintOmni": "On", "SprintSwap": "On", "SprintTeng": "0", "LP2Dash": "Off", "SwapWhileMoving": "On",
    "ReloadCancel": "On", "ReloadThroughJump": "On", "DoubleRoll": "On", "GrappleRange": "1.75", "GrappleInAir": "On",
    "GrappleChain": "On", "GrappleAfterFlip": "On", "GrappleShoot": "Off", "ActiveReload": "1",
    "EnemySenses": "Normal", "EnemySpeed": "Normal", "EnemyDamage": "Normal", "AkridSize": "Normal", "WeakSpots": "Normal",
    "Ammo": "Normal", "FireRate": "Normal", "BlastSize": "Normal", "VsArmor": "Normal", "Gravity": "Normal", "LifeSteal": "Off", "RespawnTime": "Normal", "EnemyAggression": "Normal", "VsEnergy": "Normal", "HoverTime": "Normal",
    "EnemyAim": "Normal", "EnemyDodge": "Normal", "FreeHealing": "Off"}
CHANGE = [1, 2, 3, 1, 2, 3, 1, 1, 2]   # the row changed per category (never CHANGE RULES MID-GAME: it hides this page)


def frames(n=3):
    time.sleep(0.12 * n)


def nav(s, bits, pad=False):
    s.write("menu.padNav" if pad else "menu.nav", bits, undo=False)
    frames(3)


def hitch(s, seconds):
    """Pauses this copy's own process (pid from its door) for that long: one long frame, as on a busy PC."""
    pid = int(s.call("status")["pid"])
    k32, nt = ctypes.windll.kernel32, ctypes.windll.ntdll
    k32.OpenProcess.restype = ctypes.c_void_p
    h = k32.OpenProcess(0x0800, False, pid)   # PROCESS_SUSPEND_RESUME
    if not h:
        return False
    h = ctypes.c_void_p(h)
    try:
        ok = nt.NtSuspendProcess(h) == 0
        time.sleep(seconds)
    finally:
        nt.NtResumeProcess(h)
        k32.CloseHandle(h)
    return ok


def ini(s, key):
    return s.call("read", "ini:Rules." + key).get("value") or ""


def to_cat_row(s, c, pad):
    for _ in range(12):
        if s.read("menu.modCatSel") == c:
            return True
        nav(s, DOWN, pad)
    return False


def run(s):
    keys = [k for _, ks in CATS for k in ks]
    # each key written through the door (its own value, or its default when LPC.ini doesn't have it): the undo puts
    # LPC.ini back as it was at the end (a key that wasn't there is removed again)
    for k in keys:
        v = s.call("read", "ini:Rules." + k).get("value")
        s.write("ini:Rules." + k, v if v not in (None, "") else DEFAULT[k])
    s.cleanups.append(lambda: s.call("write", "menu.modReread", 1))
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.ini("Rules.MidGameRules", "On")
    s.write("menu.modReread", 1, undo=False)   # the menu keeps what it read; LPC.ini changed behind it
    time.sleep(1.2)
    s.write("ui.pause", 1, undo=False)
    frames(8)
    s.write("ui.tab", T_MOD, undo=False)
    frames(3)
    nav(s, ACCEPT)   # into the page

    # 1. the table
    s.check("every rule in exactly one category (catErrors 0), 9 categories, 52 rules",
            s.read("menu.catErrors") == 0 and s.read("menu.catCount") == len(CATS) and s.read("menu.ruleCount") == len(keys),
            errors=s.read("menu.catErrors"), cats=s.read("menu.catCount"), rules=s.read("menu.ruleCount"))
    s.check("the page opens on the category list", s.read("menu.modCat") == -1, cat=s.read("menu.modCat"))

    # 2. the category list by keyboard and controller
    for pad in (False, True):
        seen = []
        for _ in range(len(CATS) + 1):
            seen.append(int(s.read("menu.modCatSel")))
            nav(s, DOWN, pad)
        s.check("category list by %s: Down visits the 9 categories and RESET ALL" % ("controller" if pad else "keyboard"),
                sorted(set(seen)) == list(range(len(CATS) + 1)), seen=seen)

    # 3. each category: every rule reachable
    reached, per = set(), {}
    for c, (name, ks) in enumerate(CATS):
        pad = c % 2 == 1
        ok = to_cat_row(s, c, pad)
        nav(s, ACCEPT, pad)
        opened = s.read("menu.modCat") == c
        rows = []
        for _ in range(len(ks) + 1):
            rows.append(int(s.read("menu.modSel")))
            nav(s, DOWN, pad)
        rules = [r for r in rows if r < len(keys)]
        reached |= set(rules)
        per[name] = rules
        s.check("%s: opened by %s, Down visits its %d rules and its RESET row" % (name, "controller" if pad else "keyboard", len(ks)),
                ok and opened and len(set(rules)) == len(ks) and (len(keys) + 1) in rows, rows=rows)
        nav(s, BACK, pad)
        s.check("%s: Back returns to the category list" % name, s.read("menu.modCat") == -1 and s.read("ui.pause") == 1,
                cat=s.read("menu.modCat"))
    s.check("all 52 rules reachable", reached == set(range(len(keys))), missing=sorted(set(range(len(keys))) - reached))

    # 4. Q / E and LB / RB inside a category
    s.write("menu.modCat", 0, undo=False)
    frames(2)
    tabs = []
    for k in range(len(CATS) - 1):
        nav(s, NEXT, pad=k % 2 == 1)
        tabs.append(int(s.read("menu.modCat")))
    nav(s, PREV)
    back1 = s.read("menu.modCat")
    nav(s, PREV, pad=True)
    s.check("E / RB walk the categories 1..8, Q / LB step back", tabs == list(range(1, len(CATS))) and back1 == len(CATS) - 2 and
            s.read("menu.modCat") == len(CATS) - 3, tabs=tabs, back=[back1, s.read("menu.modCat")])

    # 5. RESET ALL (YES), then one change per category
    s.write("menu.modCat", -1, undo=False)
    frames(2)
    to_cat_row(s, len(CATS), False)
    nav(s, ACCEPT)
    frames(4)
    asked = s.read("menu.modResetAsk") == len(CATS)
    nav(s, UP)
    nav(s, ACCEPT)
    frames(3)
    # (in the pause menu CHANGE RULES MID-GAME stays on: its default would close this page)
    s.check("RESET ALL TO DEFAULT: asks first, then every rule at its default but CHANGE RULES MID-GAME (on)",
            asked and s.read("menu.modChanged") == 1 and ini(s, "MidGameRules") == "On",
            asked=asked, changed=s.read("menu.modChanged"))
    changed = {}
    for c, (name, ks) in enumerate(CATS):
        pad = c % 2 == 0
        s.write("menu.modCat", c, undo=False)
        frames(2)
        for _ in range(CHANGE[c]):
            nav(s, DOWN, pad)
        key = ks[CHANGE[c]]
        before = {k: ini(s, k) for k in keys}
        v0 = s.read("menu.modValue")
        nav(s, RIGHT, pad)
        after = {k: ini(s, k) for k in keys}
        diff = [k for k in keys if before[k] != after[k]]
        changed[key] = after[key]
        s.check("%s: Right on %s changes that key only (%r -> %r)" % (name, key, before[key], after[key]),
                diff == [key] and s.read("menu.modValue") != v0, diff=diff)
    s.write("menu.modCat", -1, undo=False)
    frames(2)
    counts = [s.read("menu.modCatChanged%d" % c) for c in range(len(CATS))]
    s.check("every category counts its one changed rule (GENERAL 2: CHANGE RULES MID-GAME on)", counts == [2] + [1] * (len(CATS) - 1),
            counts=counts)
    s.write("menu.modReread", 1, undo=False)
    counts2 = [s.read("menu.modCatChanged%d" % c) for c in range(len(CATS))]
    same = {k: ini(s, k) for k in changed}
    s.check("LPC.ini read again (as at a restart): the same values and counts", counts2 == counts and same == changed,
            counts=counts2)
    s.number("rules_changed", s.read("menu.modChanged"))

    # 6. RESET SPRINT: NO keeps, YES resets
    sp = [n for n, _ in CATS].index("SPRINT")
    s.write("menu.modCat", sp, undo=False)
    frames(2)
    for _ in range(len(CATS[sp][1]) + 1):
        if s.read("menu.modSel") == len(keys) + 1:
            break
        nav(s, DOWN)
    nav(s, ACCEPT)
    frames(4)
    asked = s.read("menu.modResetAsk") == sp
    nav(s, BACK)   # No
    frames(3)
    kept = s.read("menu.modCatChanged%d" % sp) >= 1 and s.read("menu.modResetAsk") == -1
    nav(s, ACCEPT)
    frames(4)
    nav(s, UP)     # the box: YES is the upper button (NO is preselected)
    nav(s, ACCEPT)
    frames(3)
    s.check("RESET SPRINT: asks first; No keeps the change, Yes resets the category", asked and kept and
            s.read("menu.modCatChanged%d" % sp) == 0 and ini(s, "SprintOmni") in ("On", ""),
            asked=asked, kept=kept, after=s.read("menu.modCatChanged%d" % sp), omni=ini(s, "SprintOmni"))
    nav(s, BACK)
    nav(s, BACK)

    # 7. a hitch with a category open; then the pause menu closed and opened
    s.write("ui.tab", T_MOD, undo=False)   # (the Backs above left the page)
    frames(3)
    nav(s, ACCEPT)
    c = [n for n, _ in CATS].index("MOVEMENT")
    s.write("menu.modCat", c, undo=False)
    frames(2)
    for _ in range(3):   # to GRAVITY
        nav(s, DOWN)
    row, v0 = s.read("menu.modSel"), s.read("menu.modValue")
    paused = hitch(s, 0.6)
    frames(3)
    cat, row1 = s.read("menu.modCat"), s.read("menu.modSel")
    nav(s, RIGHT)
    s.check("a 0.6 s hitch: the category stays open and the next Right changes its rule",
            paused and cat == c and row1 == row and s.read("menu.modValue") != v0,
            paused=paused, cat=cat, want=c, rows=[row, row1], value=[v0, s.read("menu.modValue")])
    nav(s, LEFT)
    s.write("ui.pause", 0, undo=False)
    frames(6)
    s.write("ui.pause", 1, undo=False)
    frames(6)
    s.write("ui.tab", T_MOD, undo=False)
    frames(3)
    s.check("the pause menu opened again: the page starts at the category list", s.read("menu.modCat") == -1,
            cat=s.read("menu.modCat"))
