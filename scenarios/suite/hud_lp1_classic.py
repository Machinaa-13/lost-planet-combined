"""LP1's classic HUD (HudArt 2026-12-24, lead: "both builds, new scenario with pictures"). Drawing: ui_hud_lp1.cpp,
values: the block at the end of ui_hud.cpp; look and numbers: notes\\hud-lp1-classic.md. Needs [UI] NewHud=1 and the
files of lp1-port\\lp1_hud.py (nativePC\\lpc\\ui\\hud1).
Checks on the pixels at LP1's own places (1280 x 720 units):
  1. style on: life bar in LP1's green at LP1's place, radar ring top right; style off: not there (our normal HUD)
  2. life 50 % shortens the bar to half; under 30 % it blinks to yellow
  3. T-ENG 0: red digits
  4. a gun on the ground: LP1's blue pickup panel; picked up: the panel is gone, the old gun small above the new one
  5. HUD SCALE 1.5: the life bar grows, but no further than where the groups of one side would meet; 0.75: shorter
Pictures: work\\scratch\\hudclassic\\scenario\\<case>.png (HUD1_OUT = another folder)."""
import os
import shutil
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui

NAME = "LP1 classic HUD: life, T-ENG, weapons, pickup and radar in LP1's look at LP1's places"
NEEDS = "lp2 1 3"
TAGS = ("hud", "hudlp1", "lp1")
XFAIL = None
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))


def _load(p):
    from PIL import Image
    for k in range(40):
        try:
            return Image.open(p).convert("RGB")
        except Exception:
            time.sleep(0.1)
    raise RuntimeError("no picture " + p)


def _share(im, box, test):
    """share of the pixels in box (LP1 units, middle 16:9) for which test(r, g, b) is true"""
    k = im.size[1] / 720.0
    ox = (im.size[0] - 1280 * k) / 2
    a = im.crop((int(ox + box[0] * k), int(box[1] * k), int(ox + box[2] * k), int(box[3] * k)))
    px = list(a.getdata())
    return sum(1 for p in px if test(*p)) / max(1, len(px))


def _length(im):
    """longest run of the life bar's green in the top left corner, in pixels"""
    w, h = im.size
    best = 0
    for y in range(int(h * 0.05), int(h * 0.16), 2):
        run = 0
        for x in range(0, int(w * 0.42)):
            run = run + 1 if green(*im.getpixel((x, y))) else 0
            best = max(best, run)
    return best


def green(r, g, b):
    return g > 130 and g > r and b < 70 and r > 90


def yellow(r, g, b):
    return r > 190 and g > 120 and r > g and b < 70


def red(r, g, b):
    return r > 150 and g < 60 and b < 60


def run(s):
    out = os.environ.get("HUD1_OUT", os.path.join(ROOT, "work", "scratch", "hudclassic", "scenario"))
    os.makedirs(out, exist_ok=True)
    files = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "ui", "hud1", "hud1.json")
    s.check("LP1's HUD files are there (lp1_hud.py)", os.path.exists(files), file=files)

    def take(case, paused=True):
        if paused:
            s.pause()
            s.sleep(0.2)
        f = shotui(s, "hud1_" + case)
        if paused:
            s.resume()
        if not f:
            raise RuntimeError("no screenshot with our UI")
        shutil.copyfile(f, os.path.join(out, case + ".png"))
        return _load(f)

    s.cleanups.append(lambda: s.call("time", "resume"))
    s.warp("lp2 1 3")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.ini("Dev.HudLp1", 1)
    full = s.read("player.mLifeMax")       # a warp keeps life, T-ENG and guns
    s.write("player.mLife", full, unsafe=True)
    s.write("player.mEnergy", 1500, unsafe=True)
    # 1-3 opens with LP2's briefing, which hides every HUD: wait until the life bar is really there
    t0 = time.time()
    while time.time() - t0 < 150:
        s.sleep(2.0)
        if _share(take("start", paused=False), (118, 54, 278, 66), green) > 0.9:
            break
    s.number("hud_after", round(time.time() - t0, 1), " s")

    # 1. on / off
    s.sleep(1.0)
    on = take("on")
    bar = _share(on, (118, 54, 278, 66), green)
    s.number("life_bar_green", round(bar, 3))
    s.check("the full life bar is LP1's green at LP1's place", bar > 0.9, share=bar)
    n = _share(on, (1000, 20, 1230, 250), lambda r, g, b: r > 150 and g < 90 and b < 90)
    s.check("the radar's red N is there", n > 0.0003, share=round(n, 5))
    s.ini("Dev.HudLp1", 0)
    s.sleep(1.8)
    off = _share(take("off"), (118, 54, 278, 66), green)
    s.check("style off: our normal HUD, no LP1 bar", off < 0.3, share=off)
    s.ini("Dev.HudLp1", 1)
    s.sleep(1.8)

    # 2. life
    s.write("player.mLife", full * 0.5, unsafe=True)
    s.sleep(4.5)                          # the red trail runs out (30 units a second)
    im = take("life_50")
    l, r = _share(im, (118, 54, 194, 66), green), _share(im, (202, 54, 278, 66), green)
    s.check("life 50 %: the left half green, the right half empty", l > 0.9 and r < 0.1, left=l, right=r)
    s.write("player.mLife", full * 0.2, unsafe=True)
    s.sleep(3.0)
    seen = set()
    for i in range(14):
        im = take("life_20")
        for name, t in (("green", green), ("yellow", yellow)):
            if _share(im, (118, 54, 142, 66), t) > 0.8:
                seen.add(name)
        if len(seen) == 2:
            break
        s.sleep(0.05 + 0.03 * i)
    s.check("life 20 %: the bar blinks green and yellow", len(seen) == 2, seen=sorted(seen))
    s.write("player.mLife", full, unsafe=True)

    # 3. T-ENG 0
    s.write("player.mEnergy", 0, unsafe=True)
    s.sleep(0.6)
    d = _share(take("teng_0"), (168, 88, 282, 118), red)
    s.write("player.mEnergy", 1500, unsafe=True)
    s.number("teng0_red", round(d, 3))
    s.check("T-ENG 0: red digits", d > 0.15, share=d)

    # 4. pickup and change
    hand = s.read("@player+0x1688:u32")
    gun = "uWp31" if hand and (s.read("@0x%X+0x1C:u32" % hand) >> 16) & 0xFF == 0x33 else "uWp33"   # one you don't hold
    g = s.ok("give", gun, "ground")
    x, y, z = [float(v) for v in g["new"].split(" at ")[1].split()[:3]]
    s.teleport(x, y, z, settle=1.5)
    offer = s.read("@player+0x17B4:u32")
    a = take("pickup")
    s.check("the gun on the ground is offered", bool(offer), offer=offer)
    strip = (1122, 507, 1158, 521)        # the panel's name strip, right of the name
    blue = _share(a, strip, lambda r, g, b: b > r + 8)
    s.number("offer_blue", round(blue, 3))
    s.check("LP1's blue pickup panel", blue > 0.8, share=blue)
    s.write("rc.press", 9, undo=False)
    s.sleep(2.5)
    gone = _share(take("picked"), strip, lambda r, g, b: b > r + 8)
    now = s.read("@player+0x17B4:u32")    # two guns carried: LP2 drops the old one, which is then offered (blue again)
    s.check("picked up: a blue panel only if another gun is offered", (gone > 0.8) if now else (gone < 0.4), share=gone, offer=now)
    s.check("picked up: new gun in the hand, the old one stowed or on the ground", s.read("@player+0x1688:u32") == offer
            and hand in (s.read("@player+0x16A4:u32"), now))

    # 5. size
    s.ini("UI.HudScale", "1.5")
    s.sleep(1.2)
    big = take("size_150")
    n1, n15 = _length(on), _length(big)   # growth stops where the groups of one side would meet: below 1.5 here
    s.number("bar_growth_at_150", round(n15 / max(1, n1), 2))
    s.check("HUD SCALE 1.5: the bar grows, up to the no-overlap limit", 1.25 < n15 / max(1, n1) <= 1.52, at100=n1, at150=n15)
    s.ini("UI.HudScale", "0.75")
    s.sleep(1.2)
    n75 = _length(take("size_75"))
    s.check("HUD SCALE 0.75: the bar is three quarters as long", abs(n75 / max(1, n1) - 0.75) < 0.03, at100=n1, at75=n75)
