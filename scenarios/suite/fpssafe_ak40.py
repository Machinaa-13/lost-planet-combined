"""Turbo3 2026-12-23: the fight counter of s111's boss (uAk40, Mission 1). cThinkEmAk40::vfunc_07 (0x0095DE10; the Ak15 /
Ak95 bosses 0x0095D8C0) adds 1 per call, and above +0x2204 (900 at the start) the boss charges: every 15 s at 60 fps,
every 7.5 s at 120. fpssafe.cpp adds whole steps by the frame time."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _fpssafe as F  # noqa: E402

NAME = "s111 boss: the counter to its charge runs as fast at 240 fps as at 60"
TAGS = ("fpssafe", "lp1", "s111", "akrid", "boss")
XFAIL = None


def run(s):
    r = F.Raw(s)
    s.warp("lp1 111", fresh=True)
    s.teleport(874, 1579, -32286, settle=1.0)
    s.wait("fps.bossThink", ">", 0, timeout=20)
    s.sleep(6)                                    # its entrance; the fight mode 0x83 / 0x85 counts
    r.pause()
    t = int(s.read("fps.bossThink"))
    for _ in range(40):
        if r.rd(t + 0x220, "u8") in (0x83, 0x85):
            break
        r.step(60, 15)
    s.check("the boss's think is in its fight mode", r.rd(t + 0x220, "u8") in (0x83, 0x85), mode=r.rd(t + 0x220, "u8"))

    def per_second(fps):
        r.wr(t + 0x2200, 100, "i32")              # far below the charge
        r.step(fps, fps)
        return r.rd(t + 0x2200, "i32") - 100

    s.write("fps.lp1Scripts", 0, undo=False)      # the plain 60 fps reference (LP2's); LP1's own rate: lp1_script_rate.py
    s.cleanups.append(lambda: s.write("fps.lp1Scripts", 1, undo=False))
    F.compare(s, r, "ak40_counter", "per second", per_second, off=3.5, tol=0.02)
