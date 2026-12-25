"""HUD layout screen in the LP1 look (HudScale2 2026-12-24, lead: "look at EDIT LAYOUT in the LP1 look"): hud_layout's
checks with HUD STYLE = LP1 CLASSIC (the layout screen draws Lp1Body; its pieces' frames come from HudPieceSetBox).
Pictures: work\\scratch\\hudscale\\layout_lp1\\<case>.png (HUDL1_OUT = another folder)."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hud_layout
from hud_preview import ROOT

NAME = "HUD layout in the LP1 look: EDIT LAYOUT moves LP1's pieces, keeps them on screen, saves or cancels"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudscale", "menus")
XFAIL = None


def run(s):
    s.ini("UI.HudStyle", "LP1")   # undone at the end
    s.sleep(1.0)
    s.check("LP1's HUD files are there (else ours would draw)", s.read("hud.lp1Ready", 0) == 1)
    old = os.environ.get("HUDL_OUT")
    os.environ["HUDL_OUT"] = os.environ.get("HUDL1_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "layout_lp1"))
    try:
        hud_layout.run(s)
    finally:
        if old is None:
            os.environ.pop("HUDL_OUT", None)
        else:
            os.environ["HUDL_OUT"] = old
