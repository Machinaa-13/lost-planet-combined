r"""Break1 2026-12-09 (s223-OB03): the group-0 NEVEC structures break with LP1's own variant (uOm8604::vfunc_08
0x008AC390, picked by userData[1]). Real LP1 (game\LP1o, work\scratch\break1\lp1\g0a, 30-fps timers):
  door 9 = variant 0 (0x008A6900): pieces come out over ~1 s (57 / 75 / 90 moving at 0.5 / 1 / 2 s), removed 7.5 s;
  door 6 = variant 1 (0x008A7260): 90 pieces at once (median 4.2 / 6.8 m at 0.5 / 1 s);
  doors 8 / 10 = variant 2 (0x008A84C0): 15 pieces, removed 3.4 s;
  door 3 = variant 3: removed at once, no pieces;
  all but 3: effect 0xCC (om860403) at timer 215 (variant 2: 95).
Ours: lp1_crumble_live.cpp's variants (door `mission break <n> break`: C = the unit, as LP1 without damage info)."""
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 break variants: s223 group-0 NEVEC structures 9 / 6 / 8 / 3 break as LP1's variants 0 / 1 / 2 / 3"
NEEDS = "lp1 223"
TAGS = ("lp1", "mission", "objects", "crumble", "break1")
XFAIL = None


def wait_host(s, n, seconds, cond):
    end = time.time() + seconds
    h = None
    while time.time() < end:
        h = C.live_host(s, n, finished=True)
        if h and cond(h):
            return h
        s.sleep(0.2)
    return h


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    C.skip_demos(s)
    s.check("the live pieces are loaded (lp1_crumble.py live)", C.live_ready(s, "uOm8604v1") and C.live_ready(s, "uOm8604v2"))
    objs = {o["n"]: o for o in C.objects(s) if o["cls"] == "uOm8604"}
    s.check("doors 3 / 6 / 8 / 9 are uOm8604", all(n in objs for n in (3, 6, 8, 9)), doors=sorted(objs))
    for n in (3, 6, 8, 9):
        s.call("mission", "break", n, "reset")
    s.wait_frames(5)

    s.ok("mission", "break", 9, "break")
    h = wait_host(s, 9, 1.0, lambda h: h.get("bodies", 0) > 0)
    s.check("door 9: variant 0, the first pieces at once", bool(h) and h.get("variant") == 0 and h["bodies"] > 0, host=h and {
        k: h.get(k) for k in ("variant", "bodies", "pushes", "spins", "failed")})
    h = wait_host(s, 9, 9.0, lambda h: h.get("bodies") == 90 and h.get("spins", 0) > 0 and h.get("fx_cc"))
    s.check("door 9: 90 pieces in the end, the late ones given LP1's velocity (Doorpush: linear), om860403",
            bool(h) and h.get("bodies") == 90 and h.get("spins", 0) > 0 and h.get("fx_cc") and h.get("failed") == 0,
            host=h and {k: h.get(k) for k in ("bodies", "pushes", "spins", "fx_cc", "failed", "spread_cm")})
    s.check("door 9: no runaway piece (max travel < 50 m)", bool(h) and (h.get("spread_cm") or 0) < 5000, spread=h and h.get("spread_cm"))

    s.ok("mission", "break", 6, "break")
    h = wait_host(s, 6, 1.0, lambda h: h.get("bodies") == 90)
    s.check("door 6: variant 1, 90 pieces pushed at once", bool(h) and h.get("variant") == 1 and h.get("bodies") == 90 and
            h.get("pushes") == 90, host=h and {k: h.get(k) for k in ("variant", "bodies", "pushes", "failed")})

    s.ok("mission", "break", 8, "break")
    h = wait_host(s, 8, 4.0, lambda h: h.get("fx_cc"))
    s.check("door 8: variant 2, 15 pieces, om860403", bool(h) and h.get("variant") == 2 and h.get("bodies") == 15 and h.get("fx_cc"),
            host=h and {k: h.get(k) for k in ("variant", "bodies", "pushes", "fx_cc", "failed")})
    h = wait_host(s, 8, 6.0, lambda h: h.get("finished"))
    s.check("door 8: removed after LP1's 100 frames (LP1: 3.4 s)", bool(h) and h.get("finished"), t=h and h.get("t"))

    s.ok("mission", "break", 3, "break")
    s.sleep(0.5)
    evs = " | ".join(C.crumble(s).get("events", [])[-10:])
    s.check("door 3: variant 3, removed at once, no live host",
            "variant 3" in evs and not C.live_host(s, 3, finished=True) and not C.door(s, 3).get("drawn"), events=evs[-300:])
    for n in (3, 6, 8, 9):
        s.call("mission", "break", n, "reset")
