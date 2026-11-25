r"""Crumble 2026-11-24 (WP-Q, s104-WC07): the warehouse door panel uOm8653 falls as in LP1. LP1 vfunc_63 0x008E2B20: effect
0x124 (om865300), SE 12, one Havok body pushed along the hit, 200 frames, then alpha - 0.02 per frame, removed. Ours: the
panel tips over away from the shooter (22 frames at 15 fps, computed rigid fall), lies, hidden at the fade's middle
(about 7.5 s); doorway free at once; om865300."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 break sequence: s104 warehouse panel falls away from you, lies, goes"
NEEDS = "lp1 104"
TAGS = ("lp1", "mission", "objects", "crumble")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seqs = [q for q in C.crumble(s).get("sequences", []) if q["cls"] == "uOm8653"]
    s.check("both panels have two fall directions", len(seqs) == 4, seqs=[(q["n"], q["dir"]) for q in seqs])
    if not seqs:
        return
    n = seqs[0]["n"]
    d = C.door(s, n)
    m, pos = d["matrix"], d["pos"]
    stand = [pos[0] - 200 * m[0] + 900 * m[8], pos[1] + 20, pos[2] - 200 * m[2] + 900 * m[10]]   # 9 m in front (+z)
    s.teleport(*stand, settle=1.0)
    s.call("mission", "break", n, "reset")
    s.wait_frames(5)
    s.ok("mission", "break", n, "break")
    w = C.watch(s, n, 2.0, every=0.1)
    frames = [f for _, f, _, _ in w if f is not None]
    s.check("it falls (frames advance) and the doorway is free at once", bool(frames) and max(frames) >= 15 and all(not bl for _, f, dr, bl in w),
            frames=frames)
    evs = " | ".join(C.crumble(s).get("events", [])[-6:])
    s.check("falls away from you (to -z: you stand on +z)", "falls to -z" in evs, events=evs[-300:])
    s.check("LP1's om865300 spawned", "om865300" in evs and "spawned" in evs)
    s.sleep(6.0)
    s.check("gone after LP1's 200 frames + half the fade", not C.door(s, n).get("drawn"))
    s.call("mission", "break", n, "reset")
