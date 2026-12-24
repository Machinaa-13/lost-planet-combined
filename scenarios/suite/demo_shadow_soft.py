r"""Cine9 2026-12-23 (m01-CS34). LP1 darkens the finished surface by its cast shadow; LP2's materials leave the soft light (spherical
harmonics) out, and LP1's scenes light people almost only with it: people stood fully lit in their own shadow. The DLL's twins of LP2's
material shaders ([LP1Test] DemoShadowSoft, lp1_demoshadow.cpp) dim it too. One paused picture each with the switch off and on:
d11x00 f272 Wayne's fur collar, f1483 Luka's face, d70000 f2308 Yuri; the wall beside them must not change. Before that,
every material shader that was loaded must have its twin.
Numbers: LP1 (work\scratch\cine2\audit) and ours at neutral grade. Data: lp1_demo.py build d11x00 d70000."""
import time

NAME = "LP1 cut-scenes: people are dark in their own shadow, as in LP1 (soft light)"
NEEDS = "lp1 111"
TAGS = ("cine9", "demo", "demoshadow")
XFAIL = None
# (demo, frame, what, box in 800 x 450, LP1's mean there, ours with the switch off, limit, wall or rock beside it)
SHOTS = [
    ("d11x00", 272, "Wayne's fur collar", (215, 150, 300, 240), 40, 96, 60, (560, 20, 700, 120)),
    ("d11x00", 1483, "Luka's face", (330, 140, 390, 220), 129, 210, 160, (640, 40, 780, 120)),
    ("d70000", 2308, "Yuri", (405, 90, 460, 190), 113, 185, 145, (20, 30, 180, 130)),
]


def _luma(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L").resize((800, 450))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    h = im.crop(box).histogram()
    return sum(i * n for i, n in enumerate(h)) / float(sum(h))


def run(s):
    s.cleanups.append(lambda: (s.write("lp1.demoShadowSoft", 1), s.call("time", "resume"), s.call("time", "scale", 1),
                               s.call("mission", "demo", "skip")))
    s.warp("lp1 111")
    s.write("shot.hideParty", 1)
    n = s.read("lp1.demoShadowTwins")
    s.check("every loaded material with soft light has its LP1 twin (negative: so many have none)", n > 500, twins=n)
    demo = None
    for d, frame, what, box, lp1, off, limit, wall in SHOTS:
        if d != demo:
            s.call("time", "resume")
            s.call("time", "scale", 1)
            for _ in range(80):
                st = s.call("mission", "demo", "status").get("state")
                if st == "idle":
                    break
                if st == "playing":
                    s.call("mission", "demo", "skip")
                s.sleep(0.5)
            s.ok("mission", "demo", "play", d)
            demo = d
        s.call("time", "resume")
        t0, fr, fast, odd = time.time(), 0, None, 0
        while time.time() - t0 < 150:
            st = s.call("mission", "demo", "status")
            fr = st.get("frame", 0) or 0
            odd = 0 if st.get("state") == "playing" else odd + 1
            if odd > 40 and fr > 0 or fr >= frame - 1.5:
                break
            if fast != (fr < frame - 75):
                fast = fr < frame - 75
                s.call("time", "scale", 6 if fast else 1)
            s.sleep(0.01 if fr > frame - 90 else 0.05)
        s.pause()
        s.sleep(0.6)
        v = {}
        for on in (0, 1):
            s.write("lp1.demoShadowSoft", on)
            s.sleep(0.5)
            p = s.shot()
            v[on] = _luma(p, box), _luma(p, wall)
        s.number("%s_f%d" % (d, frame), round(v[1][0], 1))
        s.check("%s f%d: %s (< %d; LP1 %d, without the soft shadow %d)" % (d, frame, what, limit, lp1, off),
                abs(fr - frame) < 4 and v[1][0] < limit < v[0][0], frame=round(fr, 1), on=round(v[1][0], 1), off=round(v[0][0], 1))
        s.check("%s f%d: the wall keeps its light (switch off / on within 6 %%)" % (d, frame), abs(v[1][1] / max(v[0][1], 1) - 1) < 0.06,
                on=round(v[1][1], 1), off=round(v[0][1], 1))
