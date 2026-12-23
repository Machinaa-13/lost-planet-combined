r"""Cine9 2026-12-22 (Chris, d22x06: "the bridge in the cutscene has black"). LP1 stages borrow LP2's chapter 1-08, and its
rOccluder (tool\Occluder\aArea_1_08_occ: 5 invisible walls, up to 1970 m long) stayed active: LP2 skipped whatever lay
behind them. In d22x06's town flight that was the building behind the bridge's arch (s221_C mesh 8) and the third VS.
lp1_viscull.cpp: sOccluder::mUseOccluder (+0x20) off on LP1 stages, back on when the stage goes. [LP1Test] LP2Occluders=1 =
the old behaviour. Checks: the flag on an LP1 stage, the arch at f656 (median luma of the gap), the flag on an LP2 chapter."""
import time

NAME = "LP2's occluder walls are off on LP1 stages (d22x06: the building behind the bridge) and on in LP2 chapters"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo", "occluders")
XFAIL = None
GAP = (404, 238, 422, 249)   # 800 x 450: under the arch


def _use(s):
    o = s.call("read", "@0x018DE844:u32").get("value")   # g_sOccluder
    return s.call("read", "@0x%X:u8" % (o + 0x20)).get("value")


def _median(path, box):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            v = sorted(Image.open(path).convert("L").resize((800, 450)).crop(box).tobytes())
            return v[len(v) // 2]
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def run(s):
    s.warp("lp1 223")
    s.check("LP1 stage: LP2's occluder walls are off", _use(s) == 0, use=_use(s))
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d22x06")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", "1"), s.call("mission", "demo", "skip")))
    t = time.time()
    while time.time() - t < 90:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) if d.get("state") == "playing" else 0
        s.call("time", "scale", "6" if fr < 560 else "1")
        if fr >= 654:
            break
        time.sleep(0.01 if fr > 600 else 0.1)
    s.call("time", "pause")
    s.sleep(0.6)
    m = _median(s.call("shot")["file"], GAP)
    s.number("d22x06_f656_arch", m)
    s.check("d22x06 f656: a wall behind the bridge's arch, not black (median luma > 18; before 6, LP1 22)", m > 18, frame=fr, median=m)
    s.call("time", "resume")
    s.call("time", "scale", "1")
    s.call("mission", "demo", "skip")
    s.warp("lp2 1 1", timeout=120)
    s.cleanups.append(lambda: s.warp("dev"))
    s.check("LP2 chapter: the occluder walls are on again", _use(s) == 1, use=_use(s))
