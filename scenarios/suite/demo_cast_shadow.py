r"""Cine9 2026-12-23 (m01-CS20). LP1's cast shadows (uShadow, keyed per cut) in the Mission 0 / 1 cut-scenes: ours had none. lp1_demo
writes LP2's uEventLightSpaceShadow with LP1's direction, range and strength per cut (shadow_fields, shadow_ambient_fields).
Each check is shadow / lit surface beside it in ONE picture (boxes in 800 x 450), so overall brightness can't pass or fail it:
d22x00 f1841 the arm on the floor (the set has a pose there: without BAKE_POSE it takes no shadow; mShadowType 4 = one map, not off),
d22x02 f728 the VS on the road, d70000 f2308 the lantern on the wall, d70000 f4545 the laptop on the table, d11x00 f913 the bars.
Numbers: LP1 (work\scratch\cine2\audit), before, now at neutral grade. Fails on data built with LP1DEMO_SHADOW="".
Data: lp1_demo.py build d11x00 d22x00 d22x02 d70000."""
import time

NAME = "LP1's cast shadows in the cut-scenes (arm on the floor, VS on the road, lantern on the wall, laptop, window bars)"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "demoshadow")
XFAIL = None
# demo: [(frame, what, shadow box, lit box, limit for shadow / lit, LP1's, before)]
SHOTS = {
    "d22x00": [(1841, "the arm on the floor", (139, 366, 151, 378), (125, 396, 150, 415), 0.78, 0.63, 0.88)],
    "d22x02": [(728, "the VS on the road", (160, 420, 200, 440), (600, 380, 640, 400), 1.0, 0.67, 1.5)],
    "d70000": [(2308, "the lantern on the wall", (762, 222, 782, 240), (735, 120, 765, 150), 0.6, 0.34, 0.80),
               (4545, "the laptop on the table", (380, 340, 420, 360), (340, 385, 470, 405), 0.85, 0.58, 0.98)],
    "d11x00": [(913, "the window bars on the table", (392, 230, 404, 240), (355, 230, 370, 240), 0.85, 0.70, 1.02)],
}


# d11x00 f913, back wall: LP1's shadow stops at its box around the camera's target (1.45 x 4 m), so no bars there. (beside a bar, on it)
WALL = (285, 58, 305, 66), (312, 58, 342, 66)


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
    def idle():
        for i in range(80):
            st = s.call("mission", "demo", "status").get("state")
            if st == "idle":
                return
            if st == "playing":
                s.call("mission", "demo", "skip")
            s.sleep(0.5)

    def upto(frame):
        """fast far away, normal speed for the last 75 frames, then paused"""
        s.call("time", "resume")
        t0, fr, fast, off = time.time(), 0, None, 0
        while time.time() - t0 < 150:
            st = s.call("mission", "demo", "status")
            fr = st.get("frame", 0) or 0
            off = 0 if st.get("state") == "playing" else off + 1   # one odd answer is not the end (d70000 stopped at 2408 of 4545 once)
            if off > 40 and fr > 0 or fr >= frame - 1.5:
                break
            if fast != (fr < frame - 75):
                fast = fr < frame - 75
                s.call("time", "scale", 6 if fast else 1)
            s.sleep(0.01 if fr > frame - 90 else 0.05)
        s.pause()
        s.sleep(0.6)
        return s.call("mission", "demo", "status").get("frame", 0) or 0, s.shot()

    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    for demo, shots in SHOTS.items():
        s.call("time", "resume")
        s.call("time", "scale", 1)
        idle()
        s.ok("mission", "demo", "play", demo)
        for frame, what, dark, lit, limit, lp1, before in shots:
            fr, p = upto(frame)
            a, b = _luma(p, dark), _luma(p, lit)
            s.number("%s_f%d_shadow" % (demo, frame), round(a, 1))
            s.number("%s_f%d_lit" % (demo, frame), round(b, 1))
            s.check("%s f%d: %s casts a shadow (shadow / lit < %.2f; LP1 %.2f, without shadows %.2f)" % (demo, frame, what, limit, lp1, before),
                    abs(fr - frame) < 4 and a < limit * b, frame=round(fr, 1), ratio=round(a / max(b, 1), 2))
            if frame == 913:
                a, b = _luma(p, WALL[1]), _luma(p, WALL[0])
                s.check("d11x00 f913: no bars on the back wall (> 0.85; LP1 1.0, shadow on every face 0.72)", a > 0.85 * b, ratio=round(a / max(b, 1), 2))
