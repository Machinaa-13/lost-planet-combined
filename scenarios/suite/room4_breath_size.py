r"""Room1 2026-12-24 (m01-CS31): Gale's breath in d70000 is a small puff in front of the mask, not a cloud over the whole picture.
LP1's effect d70000_05_w carries its size in key curve 6 (0.04 -> 0.15 = 10 -> 38 cm over the particle's life); the size field itself says 1.0
(2.56 m). We read only the field, so at every one of the 13 breaths (f3399 ... f4270) 11 puffs of 2.56 m whited Gale and the capsule out.
lp1_effects SIZE_CURVE writes LP1's curve into LP2's own size curve (draw +0x34). Boxes at 960 x 540, mean of the three channels.
LP1: f3549 helmet dark, f4065 helmet dark and a grey puff in front of the mask.
FAILs with data built with LP1FX_SIZE_CURVE=0. Data: lp1_demo_fx.py d70000."""
import time

NAME = "d70000: Gale's breath is a small puff, as in LP1"
NEEDS = "lp1 223"
TAGS = ("room4", "demo")
XFAIL = None


def _image(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            return Image.open(path).convert("RGB").resize((960, 540), Image.LANCZOS)
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _mean(im, box):
    px = im.crop(box).tobytes()
    return round(sum(px) / float(len(px)), 1)


def run(s):
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.ok("mission", "demo", "play", "d70000")
    seen = {}
    for frame in (3549, 4065):
        t0, fast, fr = time.time(), False, 0
        while time.time() - t0 < 600:
            st = s.call("mission", "demo", "status")
            fr, on = st.get("frame", 0) or 0, st.get("state") == "playing"
            if on and fr < frame - 200 and not fast:
                s.call("time", "scale", 4)
                fast = True
            if on and fr >= frame - 200 and fast:   # real speed from before the breath's first puff
                s.call("time", "scale", 1)
                fast = False
            if on and fr >= frame - 1.5:
                break
            s.sleep(0.01 if fr > frame - 30 else 0.2)
        s.pause()
        s.sleep(0.6)
        s.number("d70000_f%d" % frame, fr)
        seen[frame] = _image(s.shot())
        s.call("time", "resume")
    # share of light pixels (> 150): LP1 0.05, the cloud 1.00, now 0.06. Not the mean: ours is 91, LP1 75, because our helmet is
    # lighter there without any cloud too (GAP); the mean stays as a number
    px = seen[3549].crop((540, 185, 600, 240)).tobytes()
    light = sum(1 for k in range(0, len(px), 3) if sum(px[k:k + 3]) > 450) / (len(px) / 3.0)
    s.number("f3549_helmet_mean", _mean(seen[3549], (540, 185, 600, 240)))
    s.check("f3549: Gale's helmet is dark, not under a white cloud", light < 0.3, light=round(light, 2))
    v = _mean(seen[4065], (440, 50, 530, 110))
    s.check("f4065: Gale's helmet is dark, not under a white cloud", v < 90, helmet=v)
    # the old cloud burnt the snow left of him out to 254; LP1 238
    v = _mean(seen[4065], (300, 60, 390, 130))
    s.check("f4065: the snow beside him is not burnt out", v < 248, snow=v)
    # LP1 -33 (a grey puff there); ours is white and nearer the mask: GAP, only a number
    puff, snow = _mean(seen[4065], (350, 135, 378, 175)), _mean(seen[4065], (270, 135, 310, 175))
    s.number("f4065_puff_minus_snow", round(puff - snow, 1))
