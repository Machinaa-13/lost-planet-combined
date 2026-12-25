"""The three HUD STYLEs at the same spot and moment, one below the other (HudScale2 2026-12-24, a picture for Chris):
LP1 s104 (snow), time paused, COMBINED / LP1 CLASSIC / LP2 CLASSIC switched live. Pictures only (run at 16:9).
Out: work\\scratch\\hudscale\\three_huds.png and its three parts (HUD3_OUT = another folder)."""
import os
import shutil
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui
from hud_preview import _load, ROOT

NAME = "HUD STYLE pictures: Combined / LP1 classic / LP2 classic at one spot on LP1 snow (one sheet)"
NEEDS = None
TAGS = ("hud", "hudscale", "pictures")
XFAIL = None
OPT_IN = True
NIGHTLY_ONLY = True   # pictures only; --only runs it


def run(s):
    out = os.environ.get("HUD3_OUT", os.path.join(ROOT, "work", "scratch", "hudscale"))
    os.makedirs(out, exist_ok=True)
    s.warp("lp1 104", fresh=True)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.ini("UI.HudAlways", "1")
    s.ini("UI.HudStyle", "Combined")
    s.sleep(6.0)
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.pause()
    parts = []
    for key, name in (("Combined", "combined"), ("LP1", "lp1_classic"), ("LP2", "lp2_classic")):
        s.ini("UI.HudStyle", key)
        s.sleep(1.0)
        f = shotui(s, "hud3_" + name)
        if not f:
            raise RuntimeError("no screenshot with our UI")
        dst = os.path.join(out, "three_huds_" + name + ".png")
        shutil.copyfile(f, dst)
        parts.append((key, _load(f)))
        if key == "LP1":
            s.check("LP1 CLASSIC draws LP1's look", s.read("hud.lp1Look", 0) == 1)
    s.ini("UI.HudStyle", "Combined")
    from PIL import Image, ImageDraw
    w, h = parts[0][1].size
    k = min(1.0, 1280.0 / w)
    pw, ph = int(w * k), int(h * k)
    sheet = Image.new("RGB", (pw, ph * 3 + 8 * 2), (12, 14, 18))
    labels = {"Combined": "LOST PLANET COMBINED", "LP1": "LP1 CLASSIC", "LP2": "LP2 CLASSIC"}
    for i, (key, im) in enumerate(parts):
        y = i * (ph + 8)
        sheet.paste(im.convert("RGB").resize((pw, ph)), (0, y))
        d = ImageDraw.Draw(sheet)
        d.rectangle((pw // 2 - 110, y + ph - 30, pw // 2 + 110, y + ph - 6), fill=(12, 14, 18))
        d.text((pw // 2 - 100, y + ph - 26), labels[key], fill=(240, 140, 40))
    sheet.save(os.path.join(out, "three_huds.png"))
    s.check("three_huds.png written", os.path.isfile(os.path.join(out, "three_huds.png")))
