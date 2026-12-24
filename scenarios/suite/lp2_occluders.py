r"""Cine9 2026-12-22 (Chris, d22x06: "the bridge in the cutscene has black"). LP1 stages borrow LP2's chapter 1-08, and its
rOccluder (tool\Occluder\aArea_1_08_occ: 5 invisible walls, up to 1970 m long) stayed active: LP2 skipped whatever lay
behind them. In d22x06's town flight that was the building behind the bridge's arch (s221_C mesh 8) and the third VS.
lp1_viscull.cpp: sOccluder::mUseOccluder (+0x20) off on LP1 stages, back on when the stage goes. [LP1Test] LP2Occluders=1 =
the old behaviour (the DLL then leaves the switch alone).
Checks: (1) the switch is off on an LP1 stage, also in the middle of d22x06; (2) that is what shows the building: with
LP2Occluders=1 the test sets the switch itself at the paused f656, and the gap under the arch must change between walls off
and walls on; (3) the switch is on in an LP2 chapter.
Cine14 2026-12-24: (2) was "gap brighter than 0.12 x the snow yard". Clouds and snow are random per play, so that ratio ran
from 0.118 to 0.353 with the building there and stopped a train. Now measured: share of the gap's pixels that change by 2
levels or more: 0.94-0.96 (4 plays) when the switch flips, 0.06-0.26 from the snow of the one or two time steps alone."""
import time

NAME = "LP2's occluder walls are off on LP1 stages (d22x06: the building behind the bridge) and on in LP2 chapters"
NEEDS = "lp1 223"
TAGS = ("cine9", "cine15", "demo", "occluders")
XFAIL = None
GAP = (404, 238, 422, 249)   # 800 x 450: under the arch


def _addr(s):
    return "@0x%X:u8" % (s.call("read", "@0x018DE844:u32").get("value") + 0x20)   # g_sOccluder


def _use(s):
    return s.call("read", _addr(s)).get("value")


def _gap(path):
    from PIL import Image
    for k in range(40):   # the door writes the shot after its reply
        try:
            im = Image.open(path).convert("L")
            w = im.height * 16 // 9   # the 16:9 middle
            x0 = (im.width - w) // 2
            return im.crop((x0, 0, x0 + w, im.height)).resize((800, 450)).crop(GAP).tobytes()
        except Exception:
            if k == 39:
                raise
            time.sleep(0.1)


def _changed(a, b):
    return round(sum(abs(x - y) >= 2 for x, y in zip(a, b)) / len(a), 3)


def _demo_at_arch(s):
    """d22x06 paused at f655"""
    quiet = 0
    for i in range(160):   # the stage's own opening scenes
        st = s.call("mission", "demo", "status").get("state")
        quiet = quiet + 1 if st == "idle" else 0
        if quiet >= 6:
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d22x06")
    t, fr = time.time(), 0
    while time.time() - t < 90:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) if d.get("state") == "playing" else 0
        s.call("time", "scale", "6" if fr < 560 else "1")
        if fr >= 654:
            break
        time.sleep(0.01 if fr > 600 else 0.1)
    s.call("time", "pause")
    s.sleep(0.6)
    return fr


def _go(s):
    s.call("time", "resume")
    s.call("time", "scale", "1")
    s.call("mission", "demo", "skip")


def run(s):
    s.warp("lp1 223")
    s.cleanups.append(lambda: _go(s))
    s.check("LP1 stage: LP2's occluder walls are off", _use(s) == 0, use=_use(s))
    fr = _demo_at_arch(s)
    s.check("d22x06 at the bridge: they are still off", fr >= 654 and _use(s) == 0, frame=fr, use=_use(s))
    _go(s)
    # the same picture with and without the walls: the DLL lets go of the switch only when the stage is loaded with this on
    s.cleanups.append(lambda: s.write("ini:LP1Test.LP2Occluders", 0))
    s.write("ini:LP1Test.LP2Occluders", 1)
    s.warp("lp1 223")
    fr = _demo_at_arch(s)

    def shot(use):   # culling runs only when time moves
        s.ok("write", _addr(s), str(use), unsafe=True)
        s.call("time", "step", "1")
        s.sleep(0.4)
        return _gap(s.call("shot")["file"])
    shot(0)
    off, off2, on = shot(0), shot(0), shot(1)
    snow, wall = _changed(off, off2), _changed(off2, on)
    s.number("d22x06_f656_arch_changed", wall)
    s.number("d22x06_f656_snow_only", snow)
    s.check("d22x06 f656: the building behind the bridge's arch is drawn with the walls off and gone with them on (share of changed pixels)",
            fr >= 654 and wall > 0.7, frame=fr, wall=wall, snow_only=snow)
    s.write("ini:LP1Test.LP2Occluders", 0)
    _go(s)
    s.warp("lp2 1 1", timeout=120)
    s.cleanups.append(lambda: s.warp("dev"))
    s.check("LP2 chapter: the occluder walls are on again", _use(s) == 1, use=_use(s))
