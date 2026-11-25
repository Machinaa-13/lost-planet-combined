"""Flicker2 (2026-11-24, WP-J / parity s104-FL06): LP1's 200 m object draw range (lp1_viscull.cpp).

Real LP1 (uCharacter::vfunc_37 0x007144C0 + 0x00709930) draws a character unit only while it is within 20000 cm of the
unit the player controls. So at s104's start the warehouse's barrels, pipes and green doors are not drawn; they appear
as you come near (LP1q, 2026-11-24: player at the start vs in the hall, bisected with the uOm8653 doors at ~200 m).
Checks: player at the start -> the hall's barrels (uOm860e) and door 5 (uOm8653 stand-in) are not drawn; player in the
hall -> drawn; back at the start -> hidden again; a barrel near the start (139 m in LP1) stays drawn."""
import math

NAME = "LP1 object draw range: s104 warehouse objects drawn only within 200 m of the player"
NEEDS = "lp1 104"
TAGS = ("lp1", "s104", "render")
START = (1849, -17447, 7402)
HALL = (-13400, -17170, -11000)
HALL_BARREL = (-13966.4, -17170.4, -9011.1)
NEAR_BARREL = (-10062.0, -18335.3, 306.3)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    us = [u for u in s.ok("dev", "units")["units"] if u["class"] == "uOm860e"]
    if not s.check("s104 barrels present", len(us) >= 10, count=len(us)):
        return
    hall = min(us, key=lambda u: math.dist(u["pos"], HALL_BARREL))
    near = min(us, key=lambda u: math.dist(u["pos"], NEAR_BARREL))

    def drawn(u):
        return (int(s.read("@0x%08X:u32" % (int(u["unit"], 16) + 4))) & 0x800) != 0

    d5 = [d for d in s.ok("mission", "doors").get("doors", []) if d.get("n") == 5]
    if not s.check("s104 door 5 (uOm8653 stand-in) placed", bool(d5) and d5[0].get("unit", "0") not in ("0", "00000000"), doors=len(d5)):
        return
    d5u = int(d5[0]["unit"], 16)

    def door5():   # the uScr's own draw bit (mission doors' "drawn" is the door logic's state)
        return (int(s.read("@0x%08X:u32" % (d5u + 4))) & 0x800) != 0

    for tag, pos, want in (("start", START, False), ("hall", HALL, True), ("start again", START, False)):
        s.teleport(*pos, settle=1.5)
        s.sleep(0.5)
        hb, d5, nb = drawn(hall), door5(), drawn(near)
        s.check("%s: hall barrel %s" % (tag, "drawn" if want else "not drawn"), hb == want, drawn=hb,
                dist_m=round(math.dist(hall["pos"], pos) / 100))
        s.check("%s: green door (door 5) %s" % (tag, "drawn" if want else "not drawn"), d5 == want, drawn=d5)
        if tag == "start":
            s.check("start: barrel 139 m away drawn (LP1: drawn)", nb, drawn=nb)
