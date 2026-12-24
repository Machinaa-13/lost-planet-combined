"""HUD layout screen (HudScale2 2026-12-24, Chris: "show them how it would look if you change position of this or
that"): Settings > HUD > EDIT LAYOUT in the pause menu. The menu goes away, the HUD with sample values stands over the
paused game at its real size, each piece framed. Driven like a player through the door (keys.sel / keys.step = Enter
on the row, keys.lpick / lmove / lsize / lreset / layout = pick, move, size, reset, save or cancel).
Checks:
  1. EDIT LAYOUT opens the screen (door keys.layout = 1) and the menu goes away (left half of the picture changes)
  2. moving the WEAPON panel 250/1000 of the height to the left changes the picture; LPC.ini is not written yet
  3. a move far off the right edge stops at the edge: another move right changes nothing
  4. Esc (cancel) leaves LPC.ini as it was, and the real HUD is back where it was
  5. a move + Enter (save) writes [UI] HudPosWeapon; reset all + save writes 0,0 again
Pictures: work\\scratch\\hudscale\\layout\\<case>.png (HUDL_OUT = another folder)."""
import os
import shutil
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui
from hud_preview import _load, _diff, ROOT, T_SET, P_HUD, ACCEPT, R_LAYOUT

NAME = "HUD layout: EDIT LAYOUT moves HUD pieces on the real screen, keeps them on it, saves or cancels"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudscale", "menus")
XFAIL = None
PC_WEAPON = 1


def mv(dx, dy):
    return (dx + 1000) * 10000 + (dy + 1000)


def run(s):
    out = os.environ.get("HUDL_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "layout"))
    os.makedirs(out, exist_ok=True)
    s.ini("UI.HudPosWeapon", "0,0")   # undone at the end (whatever the screen saved)
    s.ini("UI.HudAlways", "1")
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.cleanups.append(lambda: s.call("write", "keys.layout", 0))
    s.call("cheat", "god", "on")
    s.sleep(4.0)
    s.write("ui.pause", 1, undo=False)
    s.sleep(0.8)
    s.write("ui.tab", T_SET, undo=False)
    s.sleep(0.4)
    s.write("menu.nav", ACCEPT, undo=False)
    s.sleep(0.4)
    s.ok("write", "keys.page", P_HUD)
    s.sleep(0.6)
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.pause()

    def take(case):
        s.sleep(0.7)
        f = shotui(s, "hudlay_" + case)
        if not f:
            raise RuntimeError("no screenshot with our UI")
        shutil.copyfile(f, os.path.join(out, case + ".png"))
        return _load(f)

    s.ok("write", "keys.sel", R_LAYOUT)
    s.sleep(0.3)
    menu = take("menu")
    s.ok("write", "keys.step", 1)   # = Enter on EDIT LAYOUT
    s.sleep(0.4)
    opened = s.read("keys.layout")
    s.check("EDIT LAYOUT opens the layout screen", opened == 1, layout=opened)
    lay = take("open")
    w, h = lay.size
    left = (0, int(h * 0.1), w // 2, int(h * 0.85))
    n = _diff(menu, lay, left)
    s.check("the menu goes away", n > w * h * 0.02, px=n)

    full = (0, 0, w, h)
    s.ok("write", "keys.lpick", PC_WEAPON)
    s.ok("write", "keys.lmove", mv(-250, 0))
    moved = take("weapon_left")
    m = _diff(lay, moved, full)
    s.number("move_px", m, " px")
    s.check("moving WEAPON changes the picture", m > 500, px=m)
    s.check("not saved while moving", str(s.read("ini:UI.HudPosWeapon")) in ("0,0", "0"), ini=s.read("ini:UI.HudPosWeapon"))

    s.ok("write", "keys.lreset", 1)
    s.ok("write", "keys.lmove", mv(999, 0))   # far past the right edge
    s.ok("write", "keys.lmove", mv(999, 0))
    far = take("weapon_far_right")
    s.ok("write", "keys.lmove", mv(999, 0))    # once more: nothing changes (the stored offset stops at the edge too)
    edge = take("weapon_far_right2")
    e = _diff(far, edge, full)
    s.check("a move off the screen stops at the edge", e < 50, px=e)

    # past the middle the panel flips: count and text on the outer (left) side, left-aligned, letters readable
    s.ok("write", "keys.lreset", 1)
    s.ok("write", "keys.lmove", mv(-999, 0))
    s.ok("write", "keys.lmove", mv(-999, 0))
    flipped = take("weapon_flipped")
    s.check("moved to the left edge: the picture changes", _diff(lay, flipped, full) > 500)
    s.ok("write", "keys.lpick", 0)
    s.ok("write", "keys.lmove", mv(999, -300))   # life and T-ENG to the upper right
    take("vitals_flipped")
    s.ok("write", "keys.layout", 0)   # cancel
    s.sleep(0.4)
    s.check("cancel leaves LPC.ini alone", str(s.read("ini:UI.HudPosWeapon")) in ("0,0", "0"), ini=s.read("ini:UI.HudPosWeapon"))
    after = take("menu_after_cancel")
    c = _diff(menu, after)
    s.check("cancel: the menu is back as before", c < 50, px=c)

    s.ok("write", "keys.step", 1)
    s.sleep(0.4)
    s.ok("write", "keys.lpick", PC_WEAPON)
    s.ok("write", "keys.lmove", mv(-120, -40))
    s.ok("write", "keys.layout", 2)   # save
    s.sleep(0.4)
    saved = str(s.read("ini:UI.HudPosWeapon"))
    s.check("save writes HudPosWeapon", saved == "-120,-40", ini=saved)
    s.ok("write", "keys.step", 1)
    s.sleep(0.4)
    s.ok("write", "keys.lreset", 2)
    s.ok("write", "keys.layout", 2)
    s.sleep(0.4)
    back = str(s.read("ini:UI.HudPosWeapon"))
    s.check("reset all + save writes 0,0", back == "0,0", ini=back)
