r"""Lumen11 2026-12-02 (s111-VI03): LP1's type-7 lens flares in screen space (lp1_fx.cpp FlareRecords).
- s111's fx.txt lists s11102's 20 flare sub-sprites (lp1_effects.py 'flare' lines) and lp1_fx loads them.
- At the core view b04 (-1200 2900 -26200 -> -1200 2600 -30700) the flare is drawn (fx status flare_drawn > 0) and it
  is what lights the lower core in front of the light (LP1 b04's orange wash there): with `fx test flare 0` the
  lower-centre band (x 25..75 %, y 66..100 % of the 16:9 middle) is darker (b04 measured 50 -> 97 red with it).
Data: lp1_effects.py --stage s111 (train --data)."""
NAME = "s111 LP1 lens flares drawn in screen space (core glow)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "lp1flares")
XFAIL = None


def _warm(path):
    from PIL import Image
    im = Image.open(path).convert("RGB")
    w, h = im.size
    cw = int(h * 16 / 9)
    x0 = (w - cw) // 2
    c = im.crop((x0 + cw // 4, 2 * h // 3, x0 + 3 * cw // 4, h)).resize((160, 60))
    px = list(c.getdata())
    return sum(0.299 * r + 0.587 * g + 0.114 * b for r, g, b in px) / float(len(px))


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("fx", "test", "flare", "1"))
    st = s.call("fx", "status")
    s.number("flares", st.get("flares", -1))
    s.check("s111's flare sub-sprites are listed (fx.txt 'flare' lines: s11100 + s11102, 20 each)", (st.get("flares") or 0) >= 20,
            flares=st.get("flares"), screen=st.get("flare_screen"))
    s.teleport(120, 1568, -31865, settle=2.0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", -1200, 2900, -26200, -1200, 2600, -30700, 50)
    s.sleep(2.0)
    s.call("fx", "status")   # reset the per-read counters
    s.sleep(0.5)
    st = s.call("fx", "status")
    s.number("flare_drawn", st.get("flare_drawn", -1))
    s.check("the core flare is drawn at b04", (st.get("flare_drawn") or 0) > 0, drawn=st.get("flare_drawn"),
            hidden=st.get("flare_hidden"))
    on = s.shot()
    s.sleep(1.0)
    s.call("fx", "test", "flare", "0")
    s.sleep(1.0)
    off = s.shot()
    s.sleep(1.0)
    s.call("fx", "test", "flare", "1")
    try:
        w_on, w_off = _warm(on), _warm(off)
    except Exception as e:
        s.check("shots readable", False, error=str(e))
        return
    s.number("luma_on", round(w_on, 1))
    s.number("luma_off", round(w_off, 1))
    s.check("the flare lights the lower core (lower-centre luma +5 or more with it)", w_on > w_off + 5.0,
            luma_on=round(w_on, 1), luma_off=round(w_off, 1), on=on, off=off)
