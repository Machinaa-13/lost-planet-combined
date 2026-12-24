r"""Cine9 2026-12-23. Hair and fur lost their cast shadow in single frames (all six cut-scenes): LP2's render workers keep the state
of the job before, and a shadow job that came after a material job found no shader for cut-out parts, so LP2 dropped them.
[LP1Test] ShadowClean (door lp1.shadowClean) starts both shadow passes from LP2's defaults. One paused picture of d70000, taken 40
times with the switch on: Luka's hair must have the same brightness every time. Without it 58 and 106 took turns; which job a worker
gets is chance, so that side is only reported."""
import time

NAME = "LP1 cut-scenes: hair and fur keep their shadow in every frame"
NEEDS = "lp1 111"
TAGS = ("cine9", "demo", "demoshadow")
XFAIL = None
FRAME, HAIR, SHOTS = 2440, (200, 90, 275, 160), 40


def _luma(path):
    from PIL import Image, ImageStat
    for k in range(40):   # the door writes the shot after its reply
        try:
            return ImageStat.Stat(Image.open(path).convert("L").resize((800, 450)).crop(HAIR)).mean[0]
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def run(s):
    s.cleanups.append(lambda: (s.write("lp1.shadowClean", 1), s.call("time", "resume"), s.call("time", "scale", 1),
                               s.call("mission", "demo", "skip")))
    s.warp("lp1 111")
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d70000")
    s.call("time", "scale", 6)
    t0, fr = time.time(), 0
    while time.time() - t0 < 150 and fr < FRAME - 1.5:
        fr = s.call("mission", "demo", "status").get("frame", 0) or 0
        if fr > FRAME - 75:
            s.call("time", "scale", 1)
        s.sleep(0.01 if fr > FRAME - 90 else 0.05)
    s.pause()
    s.sleep(0.6)
    v, found = {}, {}
    for on in (0, 1):
        s.write("lp1.shadowClean", on)
        s.sleep(0.4)
        n = s.read("lp1.shadowCleaned")
        v[on] = [_luma(s.shot()) for _ in range(SHOTS)]
        found[on] = s.read("lp1.shadowCleaned") - n
    s.number("spread_without", round(max(v[0]) - min(v[0]), 1))
    s.number("spread_with", round(max(v[1]) - min(v[1]), 1))
    s.check("d70000 f%d: Luka's hair is equally bright in %d pictures of one moment (off: 58 / 106 in turns)" % (FRAME, SHOTS),
            abs(fr - FRAME) < 4 and max(v[1]) - min(v[1]) < 2, low=round(min(v[1]), 1), high=round(max(v[1]), 1))
    s.check("a leftover state was met and cleared", found[1] > 0, cleared=found[1])
