r"""Doorpush 2026-12-23 (s223-OB03): uOm8604 variant 0 (door 9, LP1 0x008A6900): the pieces made at timer <= 200 get no
push, only LP1 0x00660DB0 with (C - unit pos) x 0.0025. That is sHavok::setBodyLinearVelocity (LP1 motion slot 0x54 =
LP2 slot 0x40, LP2's wrapper 0x00808670), not the angular one (LP2 slot 0x44) Break1 used.
LP1 (work\scratch\break1\lp1\g0a\rec_g0a.bin, work\scratch\doorpush\lp1_late2.py, 30 late joints of door 9, first
0.4 s): horizontal drift median 85 cm/s towards C (cos 0.65; |C - pos| x 0.0025 = 0.91 m/s, Havok in metres), turn 26 deg/s.
Ours with slot 0x44 (Break1): 48 cm/s in no particular direction (cos 0.05), turn 29 deg/s; with slot 0x40: 95 cm/s,
cos 0.98, turn 12 deg/s.
Ours: the break centre is put where LP1's was (C - pos = -307 -76 -178, the Green Eye's side) with a door hit at that
point; lp1_crumble_live measures each late piece 0.4 s after its body is made (`mission crumble` live.hosts[].late)."""
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "LP1 door break: s223 door 9 (variant 0) late pieces get LP1's linear velocity, not a spin"
NEEDS = "lp1 223"
TAGS = ("lp1", "mission", "objects", "crumble", "doorpush")
XFAIL = None
LP1_C_MINUS_POS = (-307.0, -76.0, -178.0)


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    C.skip_demos(s)
    s.check("the live pieces are loaded (lp1_crumble.py live)", C.live_ready(s, "uOm8604v1"))
    door = next((o for o in C.objects(s) if o["n"] == 9), None)
    s.check("door 9 is a uOm8604", bool(door) and door.get("cls") == "uOm8604", door=door)
    if not door:
        return
    s.call("mission", "break", 9, "reset")
    s.wait_frames(5)
    p = door["pos"]
    at = [p[i] + LP1_C_MINUS_POS[i] for i in range(3)]
    s.ok("mission", "break", 9, "hit", 99999, "%.0f" % at[0], "%.0f" % at[1], "%.0f" % at[2])
    end = time.time() + 9.0
    h = None
    while time.time() < end:
        h = C.live_host(s, 9, finished=True)
        if h and (h.get("late") or {}).get("n", 0) >= 10:
            break
        s.sleep(0.2)
    late = (h or {}).get("late") or {}
    s.check("door 9: variant 0, late pieces made and measured", bool(h) and h.get("variant") == 0 and h.get("spins", 0) > 0 and
            late.get("n", 0) >= 10, host=h and {k: h.get(k) for k in ("variant", "bodies", "pushes", "spins", "failed")}, late=late)
    s.check("the late pieces' velocity goes to the linear setter (motion slot 0x40; [LP1Test] CrumbleLateSlot)", late.get("slot") == 0x40, late=late)
    # LP1 door 9's late joints (lp1_late2.py): horizontal drift median 85 cm/s, cos with (C - pos) 0.65, turn 26 deg/s;
    # ours with the angular slot (Break1): 48 cm/s, cos 0.05, turn 29; with the linear slot: 95 cm/s, cos 0.98, turn 12
    s.check("the late pieces drift towards C at LP1's speed (median cos > 0.5, 50..200 cm/s)",
            late.get("n", 0) >= 10 and late.get("cos_to_c", 0) > 0.5 and 50 < late.get("speed_cm_s", 0) < 200, late=late)
    s.check("no runaway piece (max travel < 50 m)", bool(h) and (h.get("spread_cm") or 0) < 5000, spread=h and h.get("spread_cm"))
    s.call("mission", "break", 9, "reset")
