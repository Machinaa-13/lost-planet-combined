"""HUD STYLE (HudScale2 2026-12-24, Chris: "switch them right to lp2, lp1 or my hud"): one row at the top of Settings >
HUD, COMBINED / LP1 CLASSIC / LP2 CLASSIC ([UI] HudStyle, NewHud written along), live in play without a restart.
Checks:
  1. the row cycles Combined -> LP1 -> LP2 -> Combined through the menu (keys.step) and writes HudStyle + NewHud
  2. in LP2 CLASSIC the other rows are greyed: a step on ALWAYS SHOW changes nothing
  3. live in play (paused frame, no menu): LP2 CLASSIC changes the picture (LP2's Flash HUD instead of ours), back to
     COMBINED gives our picture again
Pictures: work\\scratch\\hudscale\\style\\*.png (HUDS2_OUT = another folder)."""
import os
import shutil
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui
from hud_preview import _load, _diff, ROOT, T_SET, P_HUD, ACCEPT

NAME = "HUD STYLE: Combined / LP1 classic / LP2 classic from the settings row, live in play"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudscale", "menus")
XFAIL = None
R_STYLE, R_ALWAYS = 0, 6


def run(s):
    out = os.environ.get("HUDS2_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "style"))
    os.makedirs(out, exist_ok=True)
    s.ini("UI.HudStyle", "Combined")   # undone at the end
    s.ini("UI.NewHud", "1")
    s.ini("UI.HudAlways", "1")
    s.call("cheat", "god", "on")
    s.sleep(4.0)

    def take(tag):
        s.sleep(0.8)
        f = shotui(s, "hudstyle_" + tag)
        if not f:
            raise RuntimeError("no screenshot with our UI")
        shutil.copyfile(f, os.path.join(out, tag + ".png"))
        return _load(f)

    # 1. the row, through the menu
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.write("ui.pause", 1, undo=False)
    s.sleep(0.8)
    s.write("ui.tab", T_SET, undo=False)
    s.sleep(0.4)
    s.write("menu.nav", ACCEPT, undo=False)
    s.sleep(0.4)
    s.ok("write", "keys.page", P_HUD)
    s.ok("write", "keys.sel", R_STYLE)
    seen = []
    for _ in range(3):
        s.ok("write", "keys.step", 1)
        s.sleep(0.3)
        seen.append((str(s.read("ini:UI.HudStyle")), str(s.read("ini:UI.NewHud")).split(".")[0]))
    s.check("HUD STYLE cycles LP1 -> LP2 -> Combined and writes NewHud along",
            seen == [("LP1", "1"), ("LP2", "0"), ("Combined", "1")], seen=seen)

    # 2. greyed rows in LP2 CLASSIC
    s.ok("write", "keys.step", -1)   # Combined -> LP2
    s.sleep(0.3)
    take("menu_lp2")
    before = str(s.read("ini:UI.HudAlways"))
    s.ok("write", "keys.sel", R_ALWAYS)
    s.call("write", "keys.step", 1)
    s.sleep(0.3)
    after = str(s.read("ini:UI.HudAlways"))
    s.check("LP2 CLASSIC: ALWAYS SHOW is greyed (a step changes nothing)", before == after, before=before, after=after)
    s.ok("write", "keys.sel", R_STYLE)
    s.ok("write", "keys.step", 1)   # LP2 -> Combined
    s.sleep(0.3)
    s.write("ui.pause", 0, undo=False)
    s.sleep(1.5)

    # 3. live in play
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.pause()
    comb = take("play_combined")
    s.ini("UI.HudStyle", "LP2")
    lp2 = take("play_lp2")
    s.ini("UI.HudStyle", "LP1")
    take("play_lp1")
    s.ini("UI.HudStyle", "Combined")
    again = take("play_combined_again")
    w, h = comb.size
    full = (0, 0, w, h)
    n1, n0 = _diff(comb, lp2, full), _diff(comb, again, full)
    s.number("lp2_vs_combined_px", n1, " px")
    s.check("LP2 CLASSIC live: the picture changes (LP2's HUD instead of ours)", n1 > 2000, px=n1)
    s.check("back to COMBINED live: our picture again", n0 < 300, px=n0)
