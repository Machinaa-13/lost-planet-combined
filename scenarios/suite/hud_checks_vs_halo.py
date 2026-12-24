"""HUD short checks (HudScale2 2026-12-24, lead): pictures of our HUD inside a Vital Suit (s223's bay uVs00, boarded the
way s223_vs_board does it) and of the HUD settings page + the full-screen preview in the Halo menu theme. Opt-in (one
picture each, for a look by eye); checks only that each step got where it should.
Pictures: work\\scratch\\hudscale\\checks\\*.png (HUDC_OUT = another folder)."""
import os
import shutil
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui, skip_demos
from s223_vs_board import board, BAY_VS
from hud_preview import ROOT, T_SET, P_HUD, ACCEPT, R_WEAPON

NAME = "HUD short checks: inside a Vital Suit, Halo menu theme (pictures)"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudscale", "pictures")
XFAIL = None
OPT_IN = True
NIGHTLY_ONLY = True   # HudScale2 2026-12-24: never through a tag (the hud tag of gates/trains): pictures only, and its VS boarding at s223 can stall the next scenario's warp; --only runs it


def run(s):
    out = os.environ.get("HUDC_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "checks"))
    os.makedirs(out, exist_ok=True)
    s.ini("UI.HudAlways", "1")
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))

    def shot(tag):
        f = shotui(s, "hudchk_" + tag)
        if f:
            shutil.copyfile(f, os.path.join(out, tag + ".png"))
        return f

    # 1. Halo theme: the HUD page with its preview, then hold F
    s.sleep(4.0)
    s.cleanups.append(lambda: s.write("ui.theme", 1, undo=False))
    s.write("ui.theme", 0, undo=False)
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.write("ui.pause", 1, undo=False)
    s.sleep(0.8)
    s.write("ui.tab", T_SET, undo=False)
    s.sleep(0.4)
    s.write("menu.nav", ACCEPT, undo=False)
    s.sleep(0.4)
    s.ok("write", "keys.page", P_HUD)
    s.ok("write", "keys.sel", R_WEAPON)
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.pause()
    s.sleep(0.8)
    s.check("Halo: HUD page picture", bool(shot("halo_hud_page")))
    s.cleanups.append(lambda: s.call("write", "keys.peek", 0))
    s.ok("write", "keys.peek", 1)
    s.sleep(0.8)
    s.check("Halo: full-screen preview picture", bool(shot("halo_peek")))
    s.ok("write", "keys.peek", 0)
    s.ok("write", "keys.layout", 1)
    s.sleep(0.8)
    s.check("Halo: layout screen picture", bool(shot("halo_layout")))
    s.ok("write", "keys.layout", 0)
    s.write("ui.pause", 0, undo=False)
    s.call("time", "resume")
    s.sleep(1.0)

    # 2. inside a Vital Suit (last: a warp out of the VS stalled the next warp)
    s.party(False)
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s, 40)
    for kind in (1, 2):
        s.call("mission", "flag", str(kind), "5", "0")
    s.sleep(2.0)
    rows = board(s, (BAY_VS[0], BAY_VS[1] + 40, BAY_VS[2] - 170), 5.0)
    vs = [r for r in rows if "Vs" in str(r[1])]
    s.check("you are in the VS", bool(vs))
    s.call("write", "lp1.hintClose", 1)
    s.sleep(3.0)
    s.check("VS picture", bool(shot("vs_hud")))
    s.party(True)
