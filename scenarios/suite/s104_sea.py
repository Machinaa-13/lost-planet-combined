"""Look7 (2026-12-22): LP1's water shader draws s104's sea (src\\lp1\\lp1_sea.cpp, [LP1Look] SeaShader=1,
lpc\\s104\\env\\sea.txt + sea_waves.bin written by stage_mod.py), notes\\engine\\rendering.md "s104 sea, per pixel".
  - on s104 the sea is drawn by it (sea.on 1, sea.draws rises);
  - sea below the street (route view r05): no dark blue patch. LP1 there: mean luma 243 (the baked map is darker, checked live);
  - the far edge of the sea keeps LP1's haze (LP1 208), it isn't a pure white band;
  - sea.on 0 gives the baked map back (live), and leaving for s223 the shader draws nothing."""
NAME = "s104 sea has LP1's view-angle white (no dark blue patch)"
NEEDS = None
TAGS = ("lp1", "render", "look", "sea")
XFAIL = None
# Map104's r05, LP1's own camera (work\\scratch\\map104\\route_s104.txt); LP1's picture is 32:9 with a vertical FOV of 60. On a
# narrower picture run() widens the FOV until the sides reach as far as LP1's, so a box covers the same rays: x shares stay,
# y shares shrink to the middle.
EYE, AT, FOV, ASPECT = (-3573, -17086, 9633), (-5235, -17386, 9276), 60.0, 32 / 9
# x0, y0, x1, y1 as shares of LP1's r05_lp1.jpg, and LP1's mean luma in that box
NEAR, FAR = ((0.02, 0.48, 0.24, 0.55), 242.7), ((0.02, 0.445, 0.20, 0.475), 208.0)


def picture(s):
    import os
    from PIL import Image
    p = s.shot()
    for _ in range(200):                                       # the PNG is written a moment later: wait for its end
        if os.path.exists(p) and os.path.getsize(p) > 12:
            with open(p, "rb") as f:
                f.seek(-12, 2)
                if f.read(12)[4:8] == b"IEND":
                    break
        s.sleep(0.1)
    return Image.open(p).convert("RGB"), p


def luma(s, boxes, k):
    from PIL import ImageStat
    im, p = picture(s)
    w, h = im.size
    out = []
    for (x0, y0, x1, y1), _ in boxes:
        y0, y1 = 0.5 + (y0 - 0.5) / k, 0.5 + (y1 - 0.5) / k
        m = ImageStat.Stat(im.crop((int(x0 * w), int(y0 * h), int(x1 * w), int(y1 * h)))).mean
        out.append(round(0.299 * m[0] + 0.587 * m[1] + 0.114 * m[2], 1))
    return out + [p]


def run(s):
    import math
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.ini("LP1Look.FilterGamma", 1); s.ini("LP1Look.FilterSaturation", 1); s.ok("interior", "reload")
    s.write("shot.hideHud", 1)
    s.teleport(-4257, -17406, 9486, settle=4.0)
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    size = picture(s)[0].size
    k = ASPECT / (size[0] / size[1])                           # 1 at 32:9, 2 at 16:9
    fov = 2 * math.degrees(math.atan(k * math.tan(math.radians(FOV / 2))))
    s.ok("freecam", "pose", *EYE, *AT, round(fov, 3)); s.sleep(3.0)
    d0 = s.read("sea.draws"); s.sleep(1.0)
    s.check("LP1's water shader draws the sea", s.read("sea.on") == 1 and s.read("sea.draws") > d0, draws=s.read("sea.draws") - d0)
    near, far, shot = luma(s, (NEAR, FAR), k)
    s.write("sea.on", 0); s.sleep(1.0)
    near0, _, shot0 = luma(s, (NEAR, FAR), k)
    s.write("sea.on", 1); s.sleep(1.0)
    s.number("near", near); s.number("near_baked", near0); s.number("far", far)
    s.check("sea below the street within 15 % of LP1's 243", abs(near / NEAR[1] - 1) <= 0.15, luma=near, baked=near0, file=shot)
    s.check("off gives the darker baked sea back", near0 < near - 10, baked=near0, shader=near)
    s.check("far edge within 15 % of LP1's 208 (haze, not a white band)", abs(far / FAR[1] - 1) <= 0.15, luma=far)
    s.call("freecam", "off")
    s.warp("lp1 223")
    d1 = s.read("sea.draws"); s.sleep(2.0)
    s.check("nothing drawn on a stage without a sea", s.read("sea.draws") == d1 and s.read("sea.on") == 0, draws=s.read("sea.draws") - d1)
