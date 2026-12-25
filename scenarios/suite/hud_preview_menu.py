"""HUD preview in the main menu (HudScale2 2026-12-24): Settings > HUD at the title shows the sample HUD under the help
panel, over a calm dark picture (no game picture in the DLL). Opt-in: needs a copy that sits at the title (start it with
start_copy.ps1 without -Warp, then `run.py ... --only hud_preview_menu`).
Checks: the settings screen opens on the HUD page; WEAPON +2 changes the preview (bottom right) and back gives the
same one. Pictures: work\\scratch\\hudscale\\preview\\menu_*.png (HUDP_OUT = another folder)."""
import os
import shutil
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui
from hud_preview import _load, ROOT, P_HUD, R_WEAPON, R_SCALE
from hud_preview import _diff as _diffbox


def _diff(a, b):
    """pixels of the preview itself (bottom right, under the help panel). HudScale2 12-24: only its inside: the title video
    shows through the help panel and beside the preview (K1 run: 46,236 px of video between two equal previews)"""
    from PIL import ImageChops
    w, h = a.size
    box = (int(w * 0.645), int(h * 0.67), int(w * 0.93), int(h * 0.955))
    d = ImageChops.difference(a.crop(box), b.crop(box)).convert("L").point(lambda v: 255 if v > 24 else 0)
    return sum(1 for v in d.getdata() if v)

NAME = "HUD preview (main menu): the title's HUD settings page shows the sample HUD and follows the sizes"
NEEDS = None
TAGS = ("hud", "hudscale", "menus", "title")
XFAIL = None
OPT_IN = True
NIGHTLY_ONLY = True   # HudScale2 2026-12-24: never through a tag (the hud tag of gates/trains): it needs a copy at the title (train copies sit in gameplay; lead 12-24: train 38 failed it in 0.0 s); --only runs it
SCREEN_SETTINGS = 2


def run(s):
    out = os.environ.get("HUDP_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "preview"))
    os.makedirs(out, exist_ok=True)
    s.cleanups.append(lambda: s.call("write", "menu.screen", 0))
    s.ok("write", "menu.screen", SCREEN_SETTINGS)
    time.sleep(1.0)
    s.ok("write", "keys.page", P_HUD)
    time.sleep(0.6)

    def take(case):
        time.sleep(0.8)
        f = shotui(s, "hudprev_menu_" + case)
        if not f:
            raise RuntimeError("no screenshot with our UI")
        shutil.copyfile(f, os.path.join(out, "menu_" + case + ".png"))
        return _load(f)

    s.check("the HUD page's WEAPON row can be selected", bool(s.call("write", "keys.sel", R_WEAPON).get("ok")))
    base = take("weapon_100")
    for _ in range(2):
        s.ok("write", "keys.step", 1)
    big = take("weapon_110")
    for _ in range(2):
        s.ok("write", "keys.step", -1)
    back = take("weapon_100_again")
    n1, n0 = _diff(base, big), _diff(base, back)
    s.number("menu_weapon_110_px", n1, " px")
    s.check("main menu: the preview follows WEAPON", n1 > 300, px=n1)
    s.number("menu_weapon_back_px", n0, " px")
    s.check("main menu: back to 100 %: the same picture (the menu video may show at the panel's edge)", n0 < max(50, n1 // 4), px=n0)
    s.call("write", "keys.sel", R_SCALE)
    take("scale_row")

    # the full-screen preview (hold F) at the title: the menu goes away, the HUD stands over a dark picture
    s.cleanups.append(lambda: s.call("write", "keys.peek", 0))
    s.ok("write", "keys.peek", 1)
    full = take("peek_full")
    shown = s.read("keys.peek")
    s.ok("write", "keys.peek", 0)
    w, h = base.size
    p1 = _diffbox(base, full, (0, int(h * 0.1), w // 2, int(h * 0.85)))
    s.check("main menu: hold F shows the full-screen preview", shown == 1 and p1 > w * h * 0.02, peek=shown, px=p1)
