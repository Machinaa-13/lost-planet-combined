"""Look8 (2026-12-22): cast shadows on s104's snow keep LP1's share of the light instead of going near black
(src\\lp1\\lp1_interior.cpp, "shadow" line of lpc\\s104\\env\\lp1_look.txt = LP1's uShadow mShadowColor, [LP1Look] LP1Shadow),
notes\\lp1-rules\\look.md 4. Game camera, because a free camera away from the player leaves the snowfall and is too bright.
Three shadows of fixed things (Eyes1's same-spot LP1 pictures); measured = shadow luma / luma of the sunlit snow beside it:
  - with the rule on, that share is closer to LP1's than with it off, and the shadow is no darker than 85 % of LP1's luma;
  - LP1Shadow=0 gives LP2's dark shadow back (live); on s223, which has no "shadow" line, nothing runs.
Known gap, 2026-12-22: ours are lighter than LP1's (LP1 113 / 160 / 152, ours 178 / 174 / 173). At the car the share misses
LP1's by as much with the rule as without it, on the other side (0.75 and 0.42, LP1 0.58): the "closer" check FAILED there and
lives unchanged in s104_snow_shade_car.py as a known failure. Here the car is only judged on "not near black"."""
NAME = "s104 snow: cast shadows keep LP1's share of the light (not black)"
NEEDS = None
TAGS = ("lp1", "render", "look", "snowshade")
XFAIL = None
# name: player, yaw, shadow box centre, sunlit box centre (480 x 270 picture), LP1 shadow luma, LP1 share
VIEWS = {"car": ((-2780, -17449, 9804), -12.15, (265, 166), (300, 215), 113.0, 0.58),
         "tanks": ((-7211, -17465, 8850), 77.66, (410, 193), (330, 235), 160.0, 0.81),
         "tank_legs": ((-7211, -17465, 8850), -12.34, (40, 195), (330, 195), 152.0, 0.69)}

SHOTS = 12                                                     # median of these: haze drifting past moves one picture's
                                                               # shadow a lot (the car without the rule: 77 to 146)


def aim(s, yaw, pitch=-4.0):
    import math
    e = 180.0
    for _ in range(80):
        c = s.ok("read", "camera")
        p, t = c.get("pos"), c.get("target")
        if p and t:
            y = math.degrees(math.atan2(t[0] - p[0], t[2] - p[2]))
            q = math.degrees(math.atan2(t[1] - p[1], math.hypot(t[0] - p[0], t[2] - p[2])))
            e, ep = (yaw - y + 180) % 360 - 180, pitch - q
            if abs(e) < 3 and abs(ep) < 4:
                break
            s.write("dev.turn", max(-300, min(300, -e * 5))); s.write("dev.turnY", max(-100, min(100, -ep * 4)))
        s.sleep(0.05)
    s.write("dev.turn", 0); s.write("dev.turnY", 0)
    return abs(e) < 8


def share(s, shade, sun):
    from PIL import Image, ImageStat
    p = s.shot()
    for n in range(100):                                       # the game writes the PNG in the background: until it decodes
        try:
            im = Image.open(p).convert("RGB")
            break
        except (OSError, SyntaxError):
            if n == 99:
                raise
            s.sleep(0.1)
    w, h = im.size
    if w * 9 > h * 16:                                         # wider than 16:9: the middle 16:9 has the same view
        c = h * 16 // 9
        im = im.crop(((w - c) // 2, 0, (w + c) // 2, h))
    im = im.resize((480, 270), Image.BOX)
    v = []
    for x, y in (shade, sun):
        m = ImageStat.Stat(im.crop((x - 6, y - 3, x + 7, y + 4))).median
        v.append(0.299 * m[0] + 0.587 * m[1] + 0.114 * m[2])
    return v[0], v[0] / max(v[1], 1.0), p


def run(s, views=None, closer=("tanks", "tank_legs")):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.call("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.ini("LP1Look.FilterGamma", 1); s.ini("LP1Look.FilterSaturation", 1); s.ini("LP1Look.LP1Shadow", 1)
    s.write("cfg.fov", 50); s.write("shot.hideHud", 1)
    for n, (pos, yaw, shade, sun, lp1, lp1share) in (views or VIEWS).items():
        s.teleport(*pos, settle=3.0)
        s.check("%s: camera at LP1's direction" % n, aim(s, yaw))
        got = {}
        for on in (0, 1):
            s.ini("LP1Look.LP1Shadow", on); s.ok("interior", "reload"); s.sleep(3.0)
            s.check("%s: LP1Shadow=%d is live" % (n, on), bool(s.ok("interior", "status").get("lp1_shadow")) == bool(on))
            v = []
            for _ in range(SHOTS):
                v.append(share(s, shade, sun)); s.sleep(0.4)
            got[on] = tuple(sorted(x[k] for x in v)[SHOTS // 2] for k in (0, 1)) + (v[-1][2],)
            s.number("%s_shadow_%s" % (n, "on" if on else "off"), round(got[on][0], 1))
            s.number("%s_share_%s" % (n, "on" if on else "off"), round(got[on][1], 3))
        (l0, r0, _), (l1, r1, p) = got[0], got[1]
        if n in closer:
            s.check("%s: share of the light closer to LP1's %.2f than without the rule" % (n, lp1share),
                    abs(r1 - lp1share) < abs(r0 - lp1share), on=round(r1, 3), off=round(r0, 3), file=p)
        s.check("%s: not near black (at least 85 %% of LP1's %.0f)" % (n, lp1), l1 >= 0.85 * lp1, luma=round(l1, 1))
        s.check("%s: LP1Shadow=0 brings LP2's darker shadow back" % n, l0 < 0.8 * l1, off=round(l0, 1), on=round(l1, 1))
    s.warp("lp1 223"); s.sleep(2.0)
    s.check("s223: the rule doesn't run", not s.ok("interior", "status").get("lp1_shadow"))
