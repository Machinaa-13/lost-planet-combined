r"""Hair1 2026-12-22 (m01-CS15): Gale's hair in the cut-scenes (d22x00, d22x01, d22x02). LP1 hangs a black fringe and side
strands (model hm84, moved by uCloth) from under his cap; ours had none:
  - hm94-02_MM, the strands' mask map, was a DXT5 texture (format 23): LP2 draws nothing for a see-through material
    with such a mask (lp1_demo.CLEAR_MASK_BC1, lp1_tex.mask_to_bc1);
  - lp1_cloth.cpp limited the strands to the wrong side (LP1 0x004CAA30; [LP1Test] DemoClothLimits).
Checks: data: no see-through demo material has a DXT5 mask; game, d22x00 f5851 (cockpit close-up) paused: the picture
changes over his face when the hair unit is hidden (invisible hair changes nothing), and the fringe slants to LP1's
side.
Data: lp1_demo.py build d22x00."""
import glob
import os
import struct
import time

NAME = "Gale's hair in the cut-scenes: drawn, and hangs to LP1's side (hm84)"
NEEDS = "lp1 223"
TAGS = ("hair1", "demo")
XFAIL = None

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FRAME = 5851
DXT5_COLOUR = 0x17
UNIT_DRAW = 0x800                                                  # cUnit flags +4


def see_through_dxt5_masks(nat):
    """[(model, texture)] of the demo models' see-through materials (word 0 low byte 03 / 83) with a DXT5 _MM"""
    bad, seen = [], 0
    for p in glob.glob(os.path.join(nat, "lpc", "demo", "model", "*.mod")):
        d = open(p, "rb").read()
        h = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)        # h[3] materials, h[8] textures, h[12] their offset
        nt, o = h[8], h[12]
        names = [d[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(nt)]
        for k in range(h[3]):
            w = struct.unpack_from("<40I", d, o + 64 * nt + 0xA0 * k)
            if (w[0] & 0xFF) not in (0x03, 0x83):
                continue
            seen += 1
            for t in w[3:12]:
                if not 0 < t <= nt or "_MM" not in names[t - 1].upper():
                    continue
                q = os.path.join(nat, names[t - 1] + ".tex")
                if os.path.exists(q) and struct.unpack_from("<I", open(q, "rb").read(0x14), 0x10)[0] == DXT5_COLOUR:
                    bad.append((os.path.basename(p), names[t - 1]))
    return bad, seen


def changed(a, b):
    """pixels of the middle of the picture (his face) that differ by more than 12 of 255, in % of that area"""
    from PIL import ImageChops
    ims = []
    for im in (a, b):
        w, h = im.size
        ims.append(im.crop((w // 2 - h // 5, 0, w // 2 + h * 2 // 5, h * 7 // 12)).resize((360, 350)))
    d = ImageChops.difference(*ims).convert("L").histogram()
    return 100.0 * sum(d[13:]) / sum(d)


def picture(s):
    """a shot as (file, image in memory). Shot files are named by the second: a second shot in the same second replaces
    the first, so each one is read at once and the next waits"""
    from PIL import Image
    f = s.shot()
    for _ in range(50):
        try:
            im = Image.open(f).convert("RGB")
            s.sleep(1.2)
            return f, im
        except (OSError, SyntaxError):
            s.sleep(0.1)
    raise RuntimeError("shot not readable: %s" % f)


def run(s):
    bad, seen = see_through_dxt5_masks(os.path.join(ROOT, "game", s.copy, "nativePC"))
    s.check("no see-through cut-scene material has a DXT5 mask (LP2 would not draw it)", seen > 0 and not bad,
            materials=seen, bad=bad)
    s.warp("lp1 223")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d22x00")
    s.call("time", "scale", 8)
    t0, fr, slow, d = time.time(), 0, False, {}
    while time.time() - t0 < 240:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= FRAME - 150 and not slow:
            s.call("time", "scale", 1)
            slow = True
        if d.get("state") == "playing" and fr >= FRAME - 2:
            break
        s.sleep(0.03)
    s.pause()
    s.sleep(0.6)
    s.number("frame", fr)
    s.check("paused in the close-up", FRAME - 5 <= fr < 5866, frame=fr)
    hair = [u for u in s.call("mission", "demo", "status").get("units", []) if u.get("model", "").endswith("\\hm84")]
    s.check("the hair unit is there", len(hair) == 1, units=hair)
    if len(hair) != 1:
        return
    act = [a for a in s.call("cloth").get("actors", []) if a.get("model") == "hm84"]
    s.check("its cloth runs", bool(act) and act[0].get("live") and act[0]["chains_built"] == act[0]["chains"], actor=act)
    tip = act[0].get("tip0") if act else None
    if tip:
        for i, k in enumerate("xyz"):
            s.number("fringe_tip_" + k, round(tip[i], 2))
        # this frame: 3.6 .. 3.9 with LP1's limits (slanting over the cheek as LP1), 0.5 with the sides swapped (straight down)
        s.check("the fringe slants to LP1's side (tip x > 2 cm from the face joint)", tip[0] > 2.0, tip=tip)
    at = "@0x%s+0x4:u32" % hair[0]["unit"]
    flags = s.read(at)
    a, b = picture(s), picture(s)
    s.write(at, flags & ~UNIT_DRAW, unsafe=True)
    s.sleep(0.4)
    c = picture(s)
    s.write(at, flags, unsafe=True)
    noise, hid = changed(a[1], b[1]), changed(a[1], c[1])
    s.number("noise_pct", round(noise, 2))
    s.number("hair_pct", round(hid, 2))
    s.log("   with hair %s, hidden %s" % (a[0], c[0]))
    # measured 2026-12-22 on LP2g: 2.7 with the hair (6.5 on main fe582f27), 0.0 with the old mask, noise 0.0
    s.check("hiding the hair changes the picture over his face (> 1 % of it, and 5 x the still picture's noise)",
            hid > 1.0 and hid > 5 * noise, hair=hid, noise=noise)
