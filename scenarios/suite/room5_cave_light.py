r"""Room1 2026-12-24 (d11x00 f391-785): the cave has LP1's mist, Wayne's blue-green light and the floating sparks, not plain dark brown.
Three causes, all in our effect layer:
- mist (f391, f655): the timeline gives ik_core05 a pre-run at the cuts (mLoopFrame 50 / 60); LP2 read it only at the effect's first
  update, so after a cut the cave was empty ([LP1Test] DemoLoopFrames).
- light (f655-785): ik_hm0002's three 5 m glow sprites have a depth offset of -120 .. -150 cm and the camera is 1.5 m away; LP2 shifts by
  the full amount, behind the lens. LP1's rule never gets there ([LP1Test] DemoDepthOffset; only sets marked lp1 in gpu.txt).
- sparks (f530-785): our near fade and the weather setting took ik_hm0002's sparks away (lp1_demo_fx NO_FADE_SETS, NOT_WEATHER); their
  size on the screen is LP1's whatever the lens.
Pictures at 960 x 540. The mist's puffs are random, so it is measured on the wall (0, 20)-(560, 160), not in the small dark cave mouth
(12 .. 29 in 8 runs, 9 without; LP1 33): wall 43.3 .. 49.7 in 8 runs, 36.6 .. 37.1 in 4 without the pre-run, bar 40, LP1 67 (GAP).
LP1: f700 / f725 green - red +19 / +23, blue - red +37 / +44; sparks f665 + f700 + f725 57 (ours 83 .. 113, 27 with
the old data, bar 50).
Without the changes: -4 / -3; +8 / +10; 16. FAILs with fx test demoloop 0 (mist), fx test demodepth 0 (light), or data built with
LP1FX_NO_FADE_SETS without ik_hm0002 (sparks). Data: lp1_demo_fx.py d11x00."""
import time

NAME = "d11x00: mist, blue-green light and sparks in the cave, as in LP1"
NEEDS = "lp1 111"
TAGS = ("room5", "demo")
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


def _rgb(im, box=(0, 0, 960, 540)):
    px = im.crop(box).tobytes()
    n = len(px) / 3.0
    return [sum(px[c::3]) / n for c in range(3)]


def _sparks(im):
    """Light specks: more than 25 brighter than their 15 px surroundings, 2-250 px, under 22 px wide and high; Wayne himself left out."""
    from PIL import ImageFilter
    w, h = im.size
    a, b = im.tobytes(), im.filter(ImageFilter.MedianFilter(15)).tobytes()
    on = set()
    for y in range(h):
        for x in range(w):
            if y >= 60 and 250 <= x < 750:
                continue
            i = 3 * (y * w + x)
            if max(a[i:i + 3]) - max(b[i:i + 3]) > 25:
                on.add((x, y))
    n = 0
    while on:
        todo, blob = [on.pop()], []
        while todo:
            x, y = todo.pop()
            blob.append((x, y))
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    p = (x + dx, y + dy)
                    if p in on:
                        on.discard(p)
                        todo.append(p)
        xs, ys = [p[0] for p in blob], [p[1] for p in blob]
        n += 2 <= len(blob) <= 250 and max(xs) - min(xs) < 22 and max(ys) - min(ys) < 22
    return n


def run(s):
    s.warp("lp1 111")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.ok("mission", "demo", "play", "d11x00")
    seen = {}
    for frame in (401, 665, 700, 725):
        t0, fast, fr = time.time(), False, 0
        while time.time() - t0 < 600:
            st = s.call("mission", "demo", "status")
            fr, on = st.get("frame", 0) or 0, st.get("state") == "playing"
            if on and fr < frame - 120 and not fast:
                s.call("time", "scale", 4)
                fast = True
            if on and fr >= frame - 120 and fast:
                s.call("time", "scale", 1)
                fast = False
            if on and fr >= frame - 1.5:
                break
            s.sleep(0.01 if fr > frame - 30 else 0.2)
        s.pause()
        s.sleep(0.6)
        s.number("d11x00_f%d" % frame, fr)
        seen[frame] = _image(s.shot())
        s.call("time", "resume")
    v = sum(_rgb(seen[401], (0, 20, 560, 160))) / 3.0
    mouth = sum(_rgb(seen[401], (120, 180, 200, 300))) / 3.0
    s.check("f401: mist hangs in the cave", v > 40, wall=round(v, 1), lp1=67, mouth=round(mouth, 1), lp1_mouth=33)
    for f in (700, 725):
        r, g, b = _rgb(seen[f])
        s.check("f%d: the cave is lit blue-green" % f, g - r > 8 and b - r > 24, green_red=round(g - r, 1), blue_red=round(b - r, 1))
    n = {f: _sparks(seen[f]) for f in (665, 700, 725)}
    s.check("f665-725: sparks float in the cave", sum(n.values()) >= 50, sparks=sum(n.values()), each=str(n), lp1=57)
