"""Turbo3 2026-12-24: a "mission failed" that nobody answers ends in LP2's own campaign menu (aGameOver -> aCampaign after
~36 s). LP2 empties its rules there (sNetRuleMediator::clearAll 0x0081F680), so every later start from our menu had no AI
partners until the game was restarted; and an LP1 stage's tables stayed loaded, so LP2's prologue (area 1-08, the one LP1
borrows) started from LP2's menu came up as that LP1 stage.
Played the way a player does it: mission s104 with partners, it fails, the screen runs out, Back / Back / "Return to the
Title Screen without saving" (door `warp keys`), our menu's START.
- LP2's menu: no LP1 tables left ([LP1Test] LobbyDropsStage).
- Control, rules.keepPartners 0 (the old way): alone. With [Rules] KeepPartners (default): three partners, and friendly
  fire, difficulty as before the failure. Every start here comes after a quit from the pause menu or that menu."""
import time

NAME = "After 'mission failed' has run out: AI partners, friendly fire and difficulty as before, no LP1 stage left in LP2's menu"
NEEDS = None
TAGS = ("lp1", "flow", "partners")

RULE, GM, INFO = 0x01852850, 0x018520C0, 0x01852238


def scene(s):
    return s.ok("warp", "status").get("scene")


def until(s, want, limit):
    t = time.time()
    while time.time() - t < limit:
        if want(scene(s) or ""):
            return True
        s.sleep(0.5)
    return False


def rules(s):
    rd = lambda base, off, kind: s.read("@0x%X:%s" % (int(s.read("@0x%X:u32" % base)) + off, kind))  # noqa: E731
    return {"friendly_fire": rd(RULE, 0x64, "u32"), "difficulty": rd(RULE, 0x76, "u8"), "ff_setting": rd(GM, 0x25D, "u8"),
            "difficulty_setting": rd(GM, 0x25C, "u8"), "party": len(s.call("read", "party").get("party", []))}


def nav(s, bit):
    s.write("menu.nav", bit, undo=False)
    s.sleep(0.25)


def start(s, index):
    """our own menu at the title: Campaign, Lost Planet 1, the stage with this place in the list, START"""
    s.sleep(4.0)
    s.write("menu.screen", 1, undo=False)
    s.sleep(0.8)
    for row, want in ((0, 1), (1, index)):
        for _ in range(8):
            if s.read("menu.sel") == row:
                break
            nav(s, 2 if s.read("menu.sel") < row else 1)
        for _ in range(60):
            if s.read("menu.value") == want:
                break
            nav(s, 8)
    for _ in range(8):
        if s.read("menu.sel") == 5:
            break
        nav(s, 2)
    nav(s, 16)
    up = until(s, lambda x: x.startswith("aArea_"), 60)
    s.sleep(5.0)
    return up and s.ok("mission", "status").get("stage")


def quit_to_title(s):
    s.write("ui.pause", 1, undo=False)
    s.sleep(1.0)
    s.write("ui.action", 4, undo=False)
    return until(s, lambda x: x == "aTitle", 40)


def run(s):
    s.cleanups.append(lambda: (s.write("rules.keepPartners", 1), s.warp("lp1 104")))
    s.ini("Rules.Lp1Partners", "On")
    s.ini("Rules.FriendlyFire", "Blowback")
    s.write("rules.keepPartners", 1)
    s.warp("lp1 104")
    s.check("back at the title for the player's start", quit_to_title(s))
    st = start(s, 1)
    before = rules(s)
    s.check("before: s104 with three AI partners, friendly fire Blowback", st == "s104" and before["party"] == 4 and
            before["friendly_fire"] == 2, stage=st, **before)

    s.write("ui.failed", 1, undo=False)
    out = until(s, lambda x: x == "aCampaign", 75)
    s.sleep(3.0)
    if not s.check("the mission-failed screen runs out into LP2's campaign menu", out, scene=scene(s)):
        return
    s.check("LP2's campaign menu has no LP1 stage loaded any more", s.read("lp1.tables") == 0, tables=s.read("lp1.tables"))

    s.ok("warp", "keys", "BACK 5, BACK 2.5, UP 0.8, RETURN 3")   # campaign -> main menu -> "without saving"
    s.check("Back twice and 'without saving': our title", until(s, lambda x: x == "aTitle", 40), scene=scene(s))
    s.write("rules.keepPartners", 0)
    st = start(s, 1)
    c = rules(s)
    s.check("control, KeepPartners off: the old fault, you are alone", st == "s104" and c["party"] == 1, stage=st, **c)

    s.write("rules.keepPartners", 1)
    s.check("pause menu: quit to the title", quit_to_title(s), scene=scene(s))
    st = start(s, 1)
    after = rules(s)
    s.check("after the lost mission: partners, friendly fire and difficulty as before", st == "s104" and after == before,
            stage=st, before=before, after=after)
