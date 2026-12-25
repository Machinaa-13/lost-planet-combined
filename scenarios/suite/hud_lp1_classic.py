"""LP1's classic HUD (HudArt 2026-12-24, lead: "both builds, new scenario with pictures"). Drawing: ui_hud_lp1.cpp,
values: the block at the end of ui_hud.cpp; look and numbers: notes\\hud-lp1-classic.md. Switched by [UI] HudStyle; needs the
files of lp1-port\\lp1_hud.py (nativePC\\lpc\\ui\\hud1).
Checks on the pixels at LP1's own places (1280 x 720 units):
  1. style on: life bar in LP1's green at LP1's place, radar ring top right; style off: not there (our normal HUD)
  2. life 50 % shortens the bar to half; under 30 % it blinks to yellow
  3. T-ENG 0: red digits
  4. a gun on the ground: LP1's blue pickup panel; picked up: the panel is gone, the old gun small above the new one
  5. HUD SCALE 1.5: the life bar grows, but no further than where the groups of one side would meet; 0.75: shorter
  6. settings that must work in this look too: COLOR-BLIND MODE (life white, a sight on an enemy orange with corners),
     HIGH CONTRAST (darker panels), LOW HEALTH VIGNETTE and DATA POST NOTICE on / off, a picked cross instead of LP1's
     reticle, and positions (HudPosVitals): one paused moment, only the setting changes between two pictures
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
    s.ini("UI.HudStyle", "LP1")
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
    s.ini("UI.HudStyle", "Combined")
    s.sleep(1.8)
    off = _share(take("off"), (118, 54, 278, 66), green)
    s.check("style off: our normal HUD, no LP1 bar", off < 0.3, share=off)
    s.ini("UI.HudStyle", "LP1")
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
    s.ini("UI.HudScale", "1.0")
    s.sleep(1.2)

    # 6. settings that must work in this look too. Time stands still, so only the setting changes the picture
    # (time.sleep: the game clock stands)
    ck = s.read("@0x%X:u32" % (s.read("@0x01852078:u32") + 0x6BC)) + 0xF4   # the cockpit's sight state: 1 nothing, 2 enemy
    s.pause()
    time.sleep(0.3)

    def held(case, **ini):
        for k, v in ini.items():
            s.ini("UI." + k, v)
        time.sleep(0.6)
        return take(case, paused=False)

    def ice(r, g, b):
        return min(r, g, b) > 140 and max(r, g, b) - min(r, g, b) < 45

    def orange(r, g, b):
        return r > 150 and 90 < g < 190 and b < 70 and r > g + 40

    life, sight, plate = (118, 54, 278, 66), (610, 330, 670, 390), (1005, 612, 1210, 682)
    s.write("@0x%X:u32" % ck, 2, unsafe=True)
    a = held("set_normal", HudColorBlind=0, HudContrast=0)
    b = held("set_colorblind", HudColorBlind=1)
    r = [round(_share(a, life, ice), 3), round(_share(b, life, ice), 3), round(_share(a, sight, orange), 4), round(_share(b, sight, orange), 4)]
    s.check("COLOR-BLIND MODE: the life bar is white, the sight on an enemy orange", r[1] > 0.9 and r[0] < 0.1 and r[3] > r[2] + 0.01, normal_life=r[0], life=r[1], normal_sight=r[2], sight=r[3])
    c = held("set_contrast", HudColorBlind=0, HudContrast=1)
    k, x0 = a.size[1] / 720.0, (a.size[0] - 1280 * a.size[1] / 720.0) / 2      # the gun's panel, without what is bright on it
    pair = sorted((sum(p), sum(q)) for p, q in zip(*[im.crop((int(x0 + plate[0] * k), int(plate[1] * k), int(x0 + plate[2] * k), int(plate[3] * k))).getdata() for im in (a, c)]))
    pair = pair[len(pair) // 5: len(pair) * 3 // 5]
    light = [sum(p[i] for p in pair) for i in (0, 1)]
    s.check("HIGH CONTRAST: the panel behind the gun is darker", light[1] < light[0] * 0.75, normal=light[0], contrast=light[1])
    d = held("set_cross", HudContrast=0, HudReticleLp1="Cross")
    arm = (630, 360, 634, 361)             # the left arm of our cross; LP1's sight has nothing there
    warm = lambda r, g, b: r > 180 and g < 130 and b < 120
    s.check("RETICLE STYLE Cross: our cross instead of LP1's reticle", _share(d, arm, warm) > 0.3 > _share(a, arm, warm), lp1=_share(a, arm, warm), cross=_share(d, arm, warm))
    s.write("@0x%X:u32" % ck, 1, unsafe=True)
    e = held("set_moved", HudReticleLp1="LP1", HudPosVitals="100,150")   # 72 and 108 units
    s.check("a moved life bar is where the setting says", _share(e, (190, 162, 350, 174), green) > 0.9, share=_share(e, (190, 162, 350, 174), green))
    s.write("player.mLife", full * 0.2, unsafe=True)
    f, g = held("set_vignette", HudPosVitals="0,0", HudVignette=1), held("set_no_vignette", HudVignette=0)
    edge = [sum(p[0] - p[1] for p in im.crop((0, int(im.size[1] * 0.4), int(im.size[1] * 0.05), int(im.size[1] * 0.6))).getdata()) for im in (f, g)]
    s.check("LOW HEALTH VIGNETTE: red edges, and none when switched off", edge[0] > edge[1] * 1.3 + 1000, on=edge[0], off=edge[1])
    s.write("player.mLife", full, unsafe=True)
    gm = s.read("@0x018520C0:u32")
    if s.read("@0x%X:u32" % (gm + 0x52E0)):    # a data post turns ours
        post = "@0x%X:i32" % (s.read("@0x%X:u32" % (gm + 0x52A0)) + 0x20AC)
        was = s.read(post)
        text = lambda r, g, b: b > 190 and g > 150 and b > r + 50
        n = []
        for case, on in (("set_notice", 1), ("set_no_notice", 0)):
            s.write(post, -1, unsafe=True)
            s.ini("UI.ObjectiveNotice", on)
            s.ini("UI.HudVignette", 1)         # a Hud key makes the door read all of them again
            time.sleep(2.2)
            s.write(post, 0, unsafe=True)
            time.sleep(0.35)
            n.append(round(_share(take(case, paused=False), (560, 80, 720, 125), text), 4))
        s.write(post, was, unsafe=True)
        s.check("DATA POST NOTICE: the line comes, and doesn't when switched off", n[0] > n[1] + 0.01, on=n[0], off=n[1])
    s.resume()
