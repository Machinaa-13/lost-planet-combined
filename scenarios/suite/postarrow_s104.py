r"""PostArrow 2026-12-23: LP1's HUD arrow to the next data post (uIdCockpit00 0x0094C860 -> 0x0094C740). In LP1h,
s104: capturing post 0 (-12346, -18335, -76) puts a yellow chevron on the radar ring pointing at post 1 (-10871,
-16198, -18375), alpha 0xE0, gone (8 / 255 a frame) more than 100 m from post 0, back when you return
(work\scratch\postarrow\r2_s104.json, r2_radar.png). Ours draws it under the compass strip (ui_postarrow.cpp, rule
from lpc\lp1_postarrow.json: LP1's own post numbers). Checks: nothing before the capture; after it last taken 0, next 1,
full alpha within ~0.6 s; > 100 m away it fades out; back in range it returns."""
import time

NAME = "s104 data post 0 taken: LP1's arrow to post 1 (in range: shown, > 100 m: faded)"
NEEDS = None
TAGS = ("hud", "post", "lp1", "postarrow")
XFAIL = None

POST0 = (-12346.3, -18335.3, -76.0)
POST1 = (-10870.9, -16198.1, -18375.2)


def run(s):
    s.warp("lp1 104", fresh=True)
    s.sleep(1.0)
    s.check("lpc\\lp1_postarrow.json loaded (python lp1-port\\lp1_postarrow.py --copy LP2<x>)",
            s.read("hud.postArrowData", 0) == 1)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    s.teleport(POST0[0], POST0[1] + 135, POST0[2] - 170, settle=1.5)
    s.check("no arrow before any post is taken", s.read("hud.postArrow", 1) == 0 and s.read("hud.postArrowNext", 0) == -1,
            alpha=s.read("hud.postArrow", 1), nxt=s.read("hud.postArrowNext", 0))
    t0 = time.time()
    while time.time() - t0 < 16 and s.read("hud.postArrowLast", -1) < 0:
        s.write("dev.keys", 128, undo=False)
        time.sleep(0.05)
        s.write("dev.keys", 0, undo=False)
        time.sleep(0.05)
        if s.read("lp1.hintState", 0) == 2:
            s.write("lp1.hintClose", 1, undo=False)
    s.sleep(1.0)
    if s.read("lp1.hintState", 0) == 2:
        s.write("lp1.hintClose", 1, undo=False)
        s.sleep(1.0)
    last, nxt, alpha = s.read("hud.postArrowLast", -9), s.read("hud.postArrowNext", -9), s.read("hud.postArrow", 0)
    s.check("post 0 taken: the arrow points at post 1 at full strength (0xE0 / 255)",
            last == 0 and nxt == 1 and alpha > 0.85, last=last, nxt=nxt, alpha=round(alpha, 3),
            dist=round(s.read("hud.postArrowDist", 0), 1))
    s.log("shot taken: %s" % s.shot())
    # > 100 m from post 0, away from post 1
    dx, dz = POST0[0] - POST1[0], POST0[2] - POST1[2]
    n = (dx * dx + dz * dz) ** 0.5
    s.teleport(POST0[0] + dx / n * 11000, POST0[1] + 300, POST0[2] + dz / n * 11000, settle=1.0)
    a_far, last_far = s.read("hud.postArrow", 1), s.read("hud.postArrowLast", -9)
    s.check("more than 100 m away: no taken post in range, the arrow has faded out", a_far == 0 and last_far == -1,
            alpha=round(a_far, 3), last=last_far)
    s.teleport(POST0[0], POST0[1] + 135, POST0[2] - 170, settle=1.0)
    a_back = s.read("hud.postArrow", 0)
    s.check("back at post 0: the arrow is back", a_back > 0.85 and s.read("hud.postArrowNext", -9) == 1,
            alpha=round(a_back, 3))
    s.log("shot back: %s" % s.shot())
