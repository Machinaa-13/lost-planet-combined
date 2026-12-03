"""Fx4 (2026-12-03): on an LP1 stage your character breathes LP1's hm0000 group 0 every 60 ticks (LP1
uHuman::vfunc_548 0x0083D160 -> uHm00::vfunc_547), and every human / Akrid character's foot-contact range is raised to
LP1's 25 m (LP2's uHm41 mFootDispRange is 12 m: the squad's steps were lost beyond it). lp1_fxtwin.cpp BreathFrame /
FootRangeFrame; notes\\engine\\effects.md "Bullet hits on the scene, foot-contact range ... (Fx4)".
Needs: python lp1-port/lp1_fxtwin.py (lpc\\fx\\twin: hm0000_g0.efl, twin.txt "breath" line)."""
import re
import time

NAME = "LP1 breath on your character, LP1 foot-contact range (s223)"
NEEDS = "lp1 223"
TAGS = ("lp1", "fx", "fx4")
XFAIL = None


def breaths(st):
    for f in st.get("feet", []):
        m = re.match(r"breath \S+ .*\((\d+) ok, (\d+) failed\)", f)
        if m:
            return int(m.group(1)), int(m.group(2))
    return None, None


def run(s):
    st = s.ok("fxtwin", "status")
    if st.get("stage") != "s223":
        s.warp("lp1 223")
        st = s.ok("fxtwin", "status")
    b0, f0 = breaths(st)
    s.check("twin.txt has the breath line (python lp1-port/lp1_fxtwin.py)", b0 is not None, feet=st.get("feet"))
    time.sleep(5.0)
    st = s.ok("fxtwin", "status")
    b1, f1 = breaths(st)
    s.number("breaths_5s", (b1 or 0) - (b0 or 0))
    s.number("foot_ranged", st.get("foot_ranged") or 0)
    s.check("a breath puff every 2 s of game time (5 s: at least 1)", b1 is not None and b0 is not None and b1 - b0 >= 1,
            before=b0, after=b1)
    s.check("no breath set failed to spawn", (f1 or 0) == 0, failed=f1)
    s.check("foot-contact range at LP1's 2500 cm", st.get("foot_range") == 2500, range=st.get("foot_range"))
    s.check("characters' ranges raised (the squad is on the stage)", (st.get("foot_ranged") or 0) > 0,
            ranged=st.get("foot_ranged"))
