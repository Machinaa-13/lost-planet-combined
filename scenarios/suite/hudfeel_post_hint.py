r"""HudFeel 2026-12-02: a solo player's own data post capture on s104 (Q taps, AI partners on) shows LP1's hint page 1
"Data Post Functionality" (LP1 uOm7100::captureUpdate 0x00878011; LP1h showed it on the same capture), and LP2's white
"+500" (uMessage2) is not drawn on LP1 stages (LP1 shows no number: work\scratch\hudfeel\lp1_post_after_sheet.png).
Before: lp1_hints.cpp compared mFirstTouchPlayer (the capturing SIDE, 1 = the players) with the local player index (0)
and logged "captured by player 1, not you (0): no hint here"."""
import time

NAME = "s104 data post captured solo (partners on): LP1 hint page 1; no LP2 +500 number"
NEEDS = None
TAGS = ("hud", "hint", "post", "lp1")
XFAIL = None

POST = (-12346.3, -18335.3, -76.0)


def run(s):
    s.warp("lp1 104", fresh=True)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    # page 1 not wanted / not seen yet (global 1/0, 2/0), as on a fresh profile
    s.call("mission", "flag", "1", "0", "0")
    s.call("mission", "flag", "2", "0", "0")
    s.teleport(POST[0], POST[1] + 135, POST[2] - 170, settle=1.5)
    m0 = s.read("hud.lp1Message2Skipped", 0)
    t0 = time.time()
    shown = None
    while time.time() - t0 < 16:
        s.write("dev.keys", 128, undo=False)
        time.sleep(0.05)
        s.write("dev.keys", 0, undo=False)
        time.sleep(0.05)
        if s.read("lp1.hintState", 0) == 2:
            shown = (s.read("lp1.hint", -1), time.time() - t0)
            break
    s.check("your own capture shows LP1's hint page 1", shown is not None and shown[0] == 1,
            page=shown and shown[0], after_s=shown and round(shown[1], 2))
    if shown:
        s.sleep(0.5)
        s.write("lp1.hintClose", 1, undo=False)
        s.sleep(2.0)
    s.check("LP2's uMessage2 number (\"+500\") left out on the LP1 stage",
            s.read("hud.lp1Message2Skipped", 0) > m0, skipped=s.read("hud.lp1Message2Skipped", 0) - m0)
