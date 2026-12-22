r"""Hive6 2026-12-22 (s111-VI03): LP1's type-12 glow sprites fade with the view (lp1_fx.cpp ConeRecords): alpha x
(1 - 2 acos(axis . to camera) / cone), hidden past it. s111's 7 hive glows (s11104) point into the boss chamber: seen from
the front (b04, LP1's dark sac holes) they are hidden; always on, they filled the holes with pink haze.
- fx.txt lists the 7 ('cone' lines) and at b04 they are hidden (fx status cone_hidden > 0).
- With time paused, the lower-right sac hole is darker with the fade than without (`fx test cone 0`).
- Inside the chamber (boss_uAk40) some still shine, faded (cone_faded > 0): not simply switched off.
Data: lp1_effects.py --stage s111 (train --data)."""
NAME = "s111 LP1 glow sprites fade with the view (dark sac holes)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "hivelook", "glarecone")
XFAIL = None
HOLE = (0.665, 0.53, 0.695, 0.58)   # of the 16:9 middle, at b04


def _luma(path, box):
    from PIL import Image
    im = Image.open(path).convert("L")
    w, h = im.size
    cw = min(w, int(h * 16 / 9))
    x0 = (w - cw) // 2
    c = im.crop((int(x0 + box[0] * cw), int(box[1] * h), int(x0 + box[2] * cw), int(box[3] * h)))
    px = list(c.getdata())
    return sum(px) / float(len(px))


def _counts(s):
    s.call("fx", "status")   # the counters reset on read
    s.sleep(0.5)
    return s.call("fx", "status")


def run(s):
    for cheat in ("god", "notarget"):
        s.call("cheat", cheat, "on")
        s.cleanups.append(lambda c=cheat: s.call("cheat", c, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("fx", "test", "cone", "1"))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.call("fx", "test", "cone", "1")
    st = s.call("fx", "status")
    s.check("s111's 7 glow sprites are listed (fx.txt 'cone' lines)", (st.get("cones") or 0) == 7, cones=st.get("cones"))
    s.ok("freecam", "on")
    s.ok("freecam", "pose", 978, 3934, -31880, -222, 3234, -30680, 50)
    s.sleep(2.0)
    st = _counts(s)
    s.check("inside the chamber some still shine, faded", (st.get("cone_faded") or 0) > 0, faded=st.get("cone_faded"),
            hidden=st.get("cone_hidden"))
    s.ok("freecam", "pose", -1200, 2900, -26200, -1200, 2600, -30700, 50)
    s.sleep(2.0)
    st = _counts(s)
    s.check("from the front they are hidden", (st.get("cone_hidden") or 0) > 0, hidden=st.get("cone_hidden"),
            faded=st.get("cone_faded"))
    s.call("time", "pause")
    s.sleep(0.5)
    on = s.shot()
    s.sleep(1.0)
    s.call("fx", "test", "cone", "0")
    s.sleep(1.0)
    off = s.shot()
    s.sleep(1.0)
    a, b = _luma(on, HOLE), _luma(off, HOLE)
    s.number("hole_luma_fade", round(a, 1))
    s.number("hole_luma_always_on", round(b, 1))
    s.check("the sac hole is darker with the fade (10 or more)", a < b - 10.0, fade=round(a, 1), always_on=round(b, 1), on=on, off=off)
