r"""Steps3 2026-12-08 (s104-VI19 / s223 hm__00: your own snow steps). LP1 makes your steps on the IK foot events
(uCharacter::footContacts 0x00715A80: a down-bit edge with the ray 50 up / 15 + heel x 1.25 + 1 down hitting = plant,
2 x hm__00; no movement needed), so a foot plants when you turn in place, land from a fall and walk (LP1 s104 walk: 5
plants in 1.34 s). Steps3 round 2 (2026-12-09, LP1 per frame in the s223 tour): a teleport 26-30 cm over the floor
sinks LP1's body with the feet on it, no edge (the tour's one-foot re-plants all come with a 177 deg turn in place,
a tour artifact); ours ignores LP2's edges during that snap ([LP1Test] SnowIkSnap=1). LP2's own contacts (uHuman::vfunc_236 0x00C76760) are a timer that needs >= 1 cm
of movement per frame: ours made 0 hm__00 in the s223 tour (LP1 12..40). lp1_snowfeel.cpp chains your class's slot 236
([LP1Test] SnowIkFeet=1, SnowIkSettle=0.03, SnowIkLate=0.6; door `snowfeel ik ...`).
Checks on s104 (you alone, god): standing still makes no plant; three 26 cm teleport drops make none (LP1 0); a 3 s walk
makes 2.5..4.5 plants per second (LP1 3.7); every plant is 2 hm__00 (a lift on raw material 0 one more); no spawn fails."""
# Steps3 2026-12-08
NAME = "your snow steps on LP1's IK foot rule: none standing, none on a teleport settle, LP1's walking rate (s104)"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "steps3", "s104")
XFAIL = None


def ik(s):
    return s.ok("snowfeel", "status")


def run(s):
    st = ik(s)
    if not st.get("loaded") or not st.get("ik_on"):
        s.check("snowfeel loaded on s104 with the IK foot rule ([LP1Test] SnowFeel=1, SnowIkFeet=1)", False, status=st)
        return
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.write("dev.keys", 0))
    s.sleep(2.0)
    s.ok("snowfeel", "ik", "reset")
    s.sleep(3.0)
    a = ik(s)
    s.number("stand_plants", a.get("ik_plants", 0))
    s.check("standing still 3 s: no plant", a.get("ik_plants", 0) == 0, ik_raw=a.get("ik_raw"), plants=a.get("ik_plants"))
    drops = []
    for i in range(3):
        s.ok("snowfeel", "ik", "reset")
        p = s.ok("read", "player")["pos"]
        s.ok("teleport", p[0], p[1] + 26.0, p[2])
        s.sleep(2.0)
        d = ik(s)
        drops.append(d.get("ik_plants", 0))
    s.number("drop_plants", sum(drops))
    s.check("a 26 cm teleport settle plants no foot (LP1 0 without a turn; Steps3 round 2)", all(n == 0 for n in drops), drops=drops,
            snaps=d.get("ik_snaps"), snap_edges=d.get("ik_snap_edges"))
    s.ok("snowfeel", "ik", "reset")
    s.write("dev.keys", 1); s.sleep(3.0); s.write("dev.keys", 0); s.sleep(0.6)
    w = ik(s)
    rate = w.get("ik_plants", 0) / 3.0
    s.number("walk_plants_per_s", round(rate, 2))
    s.check("walking: 2.5..4.5 plants per second (LP1 3.7)", 2.5 <= rate <= 4.5, plants=w.get("ik_plants"),
            raw=w.get("ik_raw"), miss=w.get("ik_miss"))
    sets = w.get("sets", {})
    s.check("2 hm__00 per plant (+1 per lift on raw material 0)", sets.get("hm__00", 0) == 2 * w.get("ik_plants", 0) + w.get("ik_lifts", 0),
            hm__00=sets.get("hm__00", 0), plants=w.get("ik_plants"), lifts=w.get("ik_lifts"))
    s.check("LP2's contacts make no step effect for you (sound only)", w.get("steps", 0) == w.get("ik_plants", 0),
            steps=w.get("steps"), plants=w.get("ik_plants"), lp2_contacts=w.get("lp2_contacts_you"))
    s.check("no effect failed to spawn", w.get("spawn_failed", 0) == a.get("spawn_failed", 0), failed=w.get("spawn_failed"))
