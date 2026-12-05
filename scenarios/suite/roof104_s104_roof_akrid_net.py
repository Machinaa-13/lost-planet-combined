r"""Roof104 2026-12-04 (Chris: "let the roof akrid wander"; replaces map104_s104_roof_akrid_stays). The s104 roof Akrid
(uAk00 variant 5, group 42) is no longer held in the warehouse hall ([LP1Test] RoofAkridStay=0 by default), and a safety
net that is always on (lp1_audit.cpp RoofNetOnFrame, [LP1Test] RoofAkridNet=1) puts it back on the ground it last stood
on when it drops under s104's lowest walkable floor (-18470; net at -18800), leaves the walkable box or stays airborne
for 4 s. Without the net it once walked off the plateau's open edge south-west of the hall (x -15000..-14000,
z ~-15350: LP1's cliff over the sea, closed further west only by probe walls 0x40004000) and fell into the sea at
(-15276, -21348, -15714): its dtor set 13/2 (the s104 -> s111 flag) 80 s early.
Checks: (1) it may leave the hall: put outside the hall box, it is not pulled back; (2) put under the floor at the
south door, it is rescued at once; (3) put over the sea past the open edge, it falls and is rescued before the sea
(-21000); (4) it is alive all along and 13/2 never comes."""
NAME = "s104: the roof Akrid may leave the hall; a fall out of the map puts it back (no early 13/2)"
NEEDS = "lp1 104"
TAGS = ("lp1", "roof104", "akrid")
XFAIL = None
HALL = (-14952, -12934, -13375, -9793)          # Map104's hold box (inner walls less 3 m)
OUTSIDE = (-12343, -17298, -14986)              # s1, outside the south door (ground)
UNDER_DOOR = (-12343, -19600, -14986)           # the same spot, 23 m under the floor
OVER_SEA = (-14800, -17150, -16000)             # past the open plateau edge, over the sea (no floor within 7 m: grid.py)
SEA_Y = -21000


def roof(s):
    for u in s.call("dev", "units").get("units", []):
        if u.get("class") == "uAk00" and u.get("group") == 42 and not u.get("dormant"):
            return u
    return None


def put(s, u, p):
    s.write("@0x%s+0x30:vec3" % u["unit"], "%.1f,%.1f,%.1f" % p, unsafe=True, undo=False)


def in_hall(p):
    return HALL[0] <= p[0] <= HALL[1] and HALL[2] <= p[2] <= HALL[3]


def rescues(s, seq):
    return [e.get("text", "") for e in s.events(seq, "lp1_log") if "roof Akrid" in e.get("text", "") and "rescued" in e.get("text", "")]


def flag13_2(s, seq):
    return [e.get("text", "") for e in s.events(seq, "lp1_log") if "flag kind 13 no 2 set" in e.get("text", "")]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    seq0 = s.event_seq()
    s.teleport(-14093, -17170, -10440, settle=1.0)
    s.ok("mission", "fire", "s10")                  # wakes group 42: the roof entrance (LP1 ~7 s to the landing)
    w = s.wait_event("lp1_log", since=seq0, timeout=10, text="*group 42 woken*")
    s.check("s10 wakes the roof Akrid (group 42)", w.get("ok"))
    s.teleport(-11316, -17137, -17252, settle=0.5)  # s11, away from the hall
    u = None
    for i in range(40):
        s.sleep(0.5)
        u = roof(s)
        if u and u["pos"][1] < -16500 and u.get("state") in (1, 2):
            break
    s.sleep(3.0)
    u = roof(s)
    s.check("the roof Akrid is down in the hall", bool(u) and u["pos"][1] < -16500 and in_hall(u["pos"]), pos=u and u.get("pos"))
    if not u:
        return
    addr = u["unit"]

    # 1. it may leave the hall: no hold pulls it back (RoofAkridStay=0)
    put(s, u, OUTSIDE)
    s.sleep(0.5)
    u = roof(s)
    s.check("put outside the hall it stays outside (no hold)", bool(u) and not in_hall(u["pos"]) and abs(u["pos"][0] - OUTSIDE[0]) < 400,
            pos=u and u.get("pos"))
    s.sleep(2.0)                                    # it stands on the ground there: the net keeps this spot

    # 2. under the floor at the south door: rescued at once
    seq = s.event_seq()
    u = roof(s)
    put(s, u, UNDER_DOOR)
    s.sleep(1.0)
    u = roof(s)
    r = rescues(s, seq)
    s.check("under the floor at the door: rescued", bool(r), log=r[:2])
    s.check("... back on the ground, alive", bool(u) and u["unit"] == addr and u["pos"][1] > -17800, pos=u and u.get("pos"))

    # 3. over the sea past the open plateau edge: it falls and comes back before the sea
    s.sleep(2.0)
    seq = s.event_seq()
    u = roof(s)
    put(s, u, OVER_SEA)
    ys = []
    for t, v in s.sample(lambda: roof(s), 4.0, every=0.05):
        if v:
            ys.append(v["pos"][1])
    u = roof(s)
    r = rescues(s, seq)
    s.number("lowest y while falling", min(ys) if ys else 0.0, "cm")
    s.check("over the sea: it fell and was rescued", bool(r) and ys and min(ys) < -17400, log=r[:2], low=min(ys) if ys else None)
    s.check("... never reached the sea (-21000)", ys and min(ys) > SEA_Y, low=min(ys) if ys else None)
    s.check("... back on the plateau, alive", bool(u) and u["unit"] == addr and u["pos"][1] > -17800, pos=u and u.get("pos"))

    # 4. free roaming for a while; 13/2 never came
    pos = []
    for i in range(6):
        s.sleep(2.5)
        u = roof(s)
        if u:
            pos.append([round(c) for c in u["pos"]])
    s.number("positions after the rescues", str(pos))
    s.check("still alive and on the stage after 15 s", bool(u) and u["unit"] == addr and u["pos"][1] > -18800, pos=u and u.get("pos"))
    f = flag13_2(s, seq0)
    s.check("13/2 not set (the roof Akrid's dtor never ran)", not f, log=f[:1])
