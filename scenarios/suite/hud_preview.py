"""HUD preview (HudScale2 2026-12-24, lead: "a live preview while moving the slider"): Settings > HUD in the pause
menu draws a small HUD with sample values (life 80 %, T-ENG, two weapons, a radio call, a partner) by the same drawing
code as the real HUD (ui_hud.cpp HudPreview). Needs [UI] NewHud=1 at start.
Checks, by the settings rows' own path (door keys.page / keys.sel / keys.step = the menu's left / right):
  1. the HUD page draws, and selecting another size row moves the highlight in the preview (the picture changes)
  2. WEAPON +2 steps writes [UI] HudSizeWeapon 110 and the preview changes at once; stepping back gives the very same
     picture again (nothing left over from the preview)
  3. HUD SCALE +2 steps (1.10x) changes the preview; back to 1.00x the same picture again
Pictures: work\\scratch\\hudscale\\preview\\<case>.png (HUDP_OUT = another folder)."""
import os
import shutil
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui

NAME = "HUD preview: the HUD settings page shows a live sample HUD that follows the sizes"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudscale", "menus")
XFAIL = None
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
T_SET, P_HUD = 6, 4
ACCEPT = 16
R_SCALE, R_VITALS, R_WEAPON, R_RADIO = 2, 8, 9, 12   # ui_setpages.cpp kHud (headers count as rows)


def _load(p):
    from PIL import Image
    for k in range(40):
        try:
            return Image.open(p).convert("RGB")
        except Exception:
            time.sleep(0.1)
    raise RuntimeError("no picture " + p)


def _diff(a, b):
    """pixels under the list, right half (help text and preview; the lit rows above are animated) that differ by more
    than 24"""
    from PIL import ImageChops
    w, h = a.size
    box = (w // 2, int(h * 0.58), w, h)
    a, b = a.crop(box), b.crop(box)
    d = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v > 24 else 0)
    return sum(1 for v in d.getdata() if v)


def run(s):
    out = os.environ.get("HUDP_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "preview"))
    os.makedirs(out, exist_ok=True)
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.call("cheat", "god", "on")
    s.sleep(4.0)
    s.write("ui.pause", 1, undo=False)
    s.sleep(0.8)
    s.write("ui.tab", T_SET, undo=False)
    s.sleep(0.4)
    s.write("menu.nav", ACCEPT, undo=False)   # into the settings list (the rows answer, the selected one is lit)
    s.sleep(0.4)
    s.ok("write", "keys.page", P_HUD)
    s.sleep(0.6)
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.pause()   # a still scene behind the menu: only our drawing changes between the pictures

    def take(case):
        s.sleep(0.7)
        f = shotui(s, "hudprev_" + case)
        if not f:
            raise RuntimeError("no screenshot with our UI")
        shutil.copyfile(f, os.path.join(out, case + ".png"))
        return _load(f)

    def sel(row):
        ok = s.call("write", "keys.sel", row).get("ok")
        s.sleep(0.3)
        return ok

    s.check("the HUD page's size rows can be selected", sel(R_VITALS) and sel(R_WEAPON), rows=(R_VITALS, R_WEAPON))
    sel(R_VITALS)
    vit = take("sel_vitals")
    sel(R_WEAPON)
    wep = take("sel_weapon")
    n = _diff(vit, wep)
    s.number("highlight_px", n, " px")
    s.check("another size row moves the highlight in the preview", n > 200, px=n)

    # 2. WEAPON 100 -> 110 % and back
    for _ in range(2):
        s.ok("write", "keys.step", 1)
    big = take("weapon_110")
    val = s.read("ini:UI.HudSizeWeapon")
    for _ in range(2):
        s.ok("write", "keys.step", -1)
    back = take("weapon_100")
    n1, n0 = _diff(wep, big), _diff(wep, back)
    s.number("weapon_110_px", n1, " px")
    s.check("WEAPON right x2 writes HudSizeWeapon 110", str(val).split(".")[0] == "110", ini=val)
    s.check("the preview follows WEAPON at once", n1 > 300, px=n1)
    s.check("back to 100 %: the very same picture", n0 < 50, px=n0)

    # 3. HUD SCALE 1.00x -> 1.10x and back
    sel(R_SCALE)
    base = take("scale_100")
    for _ in range(2):
        s.ok("write", "keys.step", 1)
    sc = take("scale_110")
    for _ in range(2):
        s.ok("write", "keys.step", -1)
    sback = take("scale_100_again")
    m1, m0 = _diff(base, sc), _diff(base, sback)
    s.number("scale_110_px", m1, " px")
    s.check("the preview follows HUD SCALE", m1 > 400, px=m1)
    s.check("back to 1.00x: the very same picture", m0 < 50, px=m0)
    sel(R_RADIO)
    take("sel_radio")
