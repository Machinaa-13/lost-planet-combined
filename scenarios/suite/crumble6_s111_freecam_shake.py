r"""Crumble6 2026-11-29 (s111-VI21, the "black slab" at the hive entry): LP2's camera shake (0x008F3BD0, end of
uCtrlCamera::vfunc_06) scales the quake by |camera - your character| / PosDist. The free camera of the tours / review
stood 160 m from you while uAk40 stomped in the boss room: its eye moved +-4 m and went under the hive floor, so the
z_entry shots showed the underside of the ground as a flat black slab (2 of 5 captures; 4 of 25 shots in LP2y, one 19 %
black). The free camera now holds its pose through a shake (rebuild.cpp hkQuake -> FreeCamQuakeAfter): with the boss
awake and you in its room, the posed eye never moves and `freecam read` counts the shake frames it undid."""
import time
NAME = "s111: the free camera stays still through the boss's camera shake (no black slab at the hive entry)"
NEEDS = "lp1 111"
TAGS = ("lp1", "crumble6", "hivelook", "freecam")
XFAIL = None
POSE = (900, 600, -15200, 400, 300, -18500)   # views\s111.txt z_entry


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.ok("mission", "fire", "s0")                      # group 6: uAk40 wakes (LP1 zone s0)
    s.teleport(331, 1582, -31727, settle=3.0)          # into the boss room: it comes for you, stomps, rocks rain
    held0 = s.ok("freecam", "read").get("quakeHeld", 0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *POSE, 50)
    s.sleep(0.5)
    # door reads run on the pipe thread: now and then one lands between the game's camera update and the free camera's
    # write in the same frame and shows the game's own camera (your character's, 160 m away): those are left out
    # (> 20 m); a shake moves the posed eye by centimetres to ~4 m
    worst, n, race, t0 = 0.0, 0, 0, time.time()
    while time.time() - t0 < 40:
        c = s.ok("read", "camera")
        p = c.get("pos") or [0, 0, 0]
        d = max(abs(p[i] - POSE[i]) for i in range(3))
        if d > 2000.0:
            race += 1
        else:
            worst = max(worst, d)
        n += 1
        held = s.ok("freecam", "read").get("quakeHeld", 0) - held0
        if held > 60 and time.time() - t0 > 10:
            break
        s.sleep(0.05)
    held = s.ok("freecam", "read").get("quakeHeld", 0) - held0
    s.number("shake frames undone", held)
    s.number("worst eye offset from the pose", round(worst, 2), "cm")
    s.check("the boss shook the camera while we watched (else the test saw nothing)", held > 0, held=held, reads=n)
    s.check("the posed eye never moved (was +-4 m, under the floor)", worst < 1.0 and race < n // 4, worst_cm=round(worst, 2),
            reads=n, mid_frame_reads=race)
    s.ok("freecam", "off")
