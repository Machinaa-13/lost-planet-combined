r"""Cine8 2026-11-26 (parity m01-CS25 / CS26 / CS27). LP1 grades its cut-scenes with a uLevelCorrectFilter keyed in
the demo (t = sat((x - inBlack) / (inWhite - inBlack) x (outWhite - outBlack) + outBlack), out = t ^ (1 / gamma)); we
used tone curves fitted on matched frames and shaped at half saturation, which left the troopers' trousers purple
(LP1: navy, d22x00's gamma 0.5 / 0.58 / 0.565 crushes red), clipped highlights to pure white and lifted d22x01 by a
fitted guess. lp1_demo_grade.py writes LP1's own keys ("grade lp1" + "lc" lines), lp1_interior.cpp turns them into the
tone curves per frame. Checks in d22x01 at f560: the DLL runs LP1's grade with 2 keys, outBlack is LP1's 50 (keyed 30
-> 50 over 0..146), and the live red curve starts at LP1's black (50 / 255) ^ (1 / 0.5) = 0.038. Also: d22x01's
troopers C / D have their frozen copy (lp1_demo_freeze.py: mFreezeSet 474 / 485 .. 515), hm41_ice.mod is there.
Data: lp1_demo_fog.py (lp1_look.txt for the six demos), lp1_demo.py build d22x01."""
import json as _json, os as _os, time

NAME = "LP1 cut-scene grade (level correct per frame) and d22x01's frozen troopers"
NEEDS = "lp1 223"
TAGS = ("cine8", "demo")
XFAIL = None
_HERE = _os.path.dirname(_os.path.abspath(__file__))
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def run(s):
    game = _os.path.join(ROOT, "game", s.copy, "nativePC")
    look = _os.path.join(game, "lpc", "demo", "d22x00", "lp1_look.txt")
    txt = open(look).read() if _os.path.exists(look) else ""
    s.check("d22x00's lp1_look.txt carries LP1's grade", "grade lp1" in txt and "\nlc 0 0 0 0 0 200 190 180 0.5" in txt)
    dj = _os.path.join(game, "lpc", "demo", "d22x01", "demo.json")
    objs = _json.load(open(dj)).get("objects", []) if _os.path.exists(dj) else []
    s.check("d22x01: troopers C / D have a frozen copy", sum("frozen copy" in o for o in objs) == 2)
    s.check("hm41_ice.mod converted", _os.path.exists(_os.path.join(game, "lpc", "demo", "model", "hm41_ice.mod")))
    s.warp("lp1 223")
    for i in range(80):   # a fresh s223 plays its opening demos first
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 120:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 500:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 558:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(0.5)
    s.number("frame", fr)
    st = s.call("interior", "status")
    s.check("the DLL runs LP1's grade (2 level-correct keys)", st.get("lp1_grade") is True and st.get("lp1_grade_keys") == 2,
            grade=st.get("lp1_grade"), keys=st.get("lp1_grade_keys"))
    lc = st.get("grade_lc") or []
    s.check("outBlack at f560 is LP1's 50", len(lc) == 15 and abs(lc[9] - 50.0) < 0.5, out_black=lc[9] if len(lc) == 15 else None)
    r0 = None
    for c in st.get("curves") or []:
        if c.startswith("R y "):
            r0 = float(c.split()[2])
    s.number("curve_R_y0", r0 if r0 is not None else -1)
    s.check("red curve starts at LP1's black (0.038)", r0 is not None and abs(r0 - 0.0384) < 0.004, r_y0=r0)
