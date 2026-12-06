r"""Cine10 2026-12-03 (parity m01-CS09, d22x01's green noise haze): LP1's uVolumeNoiseFilter as LP1's own pixel shader
(XfFilter 0x79e0) in our Present pass (src\lp1\lp1_demopost.cpp, pass `vn`; data lp1_demo_post.py `vn` lines).
LP1: out = lerp(frame, mColor.rgb, max(fbm(view ray x 0.4 + offset) + bias, 0) x ease(depth) x mColor.a); d22x01 keys
it on at f0-206, 345-381, 515-665, 878-995 (alpha 0.5 / 0.7 / 0.31 / 0.4). The depth term reads LP2's scene depth:
LP2 unbinds it before Present and its texture can't be sampled (R24G8, bind 0x40), so the DLL watches
OMSetRenderTargets for the back-buffer-sized depth target and copies it each Present.
Checks at d22x01 f363 (the troopers from above, LP1 mean (80, 95, 99), ours without the pass (90, 103, 111)): the vn
pass is active with the depth copy and the camera; on vs off on the same paused frame, the frame moves toward LP1's
grey-green (mean blue drops >= 5, and the result is within 6 of LP1's mean per channel).
Data: lp1_demo_post.py d22x01."""
import time

NAME = "d22x01 f363: LP1's volume-noise haze (depth from LP2's depth target)"
NEEDS = "lp1 223"
TAGS = ("cine10", "demo")
XFAIL = None
LP1_MEAN = (80.0, 94.7, 98.7)   # work\scratch\cine2\audit\d22x01\lp1_f0363.png at 160 x 90


def _mean(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("RGB").resize((160, 90))
            break
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)
    px = list(im.getdata())
    return tuple(sum(p[i] for p in px) / float(len(px)) for i in range(3))


def run(s):
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: (s.call("demopost", "tune", "vn", 1), s.call("time", "resume"), s.call("time", "scale", 1),
                               s.call("mission", "demo", "skip")))
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 180:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 300:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 362.5:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(1.0)
    s.number("frame", fr)
    st = s.call("demopost")
    kinds = [a.get("kind") for a in st.get("active", [])]
    s.check("vn pass active (lp1_post.txt vn lines)", "vn" in kinds, active=kinds)
    s.check("depth: LP2's depth target copied each Present", st.get("vn_depth") == 1, info=st.get("vn_depth_info"))
    s.check("camera axes read from the demo's viewport camera", bool(st.get("vn_camera_ok")))
    on = _mean(s.shot())
    s.call("demopost", "tune", "vn", 0)
    s.sleep(0.5)
    off = _mean(s.shot())
    s.call("demopost", "tune", "vn", 1)
    for n, m in (("on", on), ("off", off)):
        s.number("mean_%s" % n, round(sum(m) / 3.0, 1))
    s.check("the haze moves the frame toward LP1's grey-green (blue -5 or more)", off[2] - on[2] >= 5.0,
            on=[round(x, 1) for x in on], off=[round(x, 1) for x in off])
    s.check("with the haze the frame is within 6 of LP1's mean per channel",
            all(abs(a - b) <= 6.0 for a, b in zip(on, LP1_MEAN)), on=[round(x, 1) for x in on], lp1=LP1_MEAN)
