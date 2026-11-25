r"""Crumble 2026-11-24 (WP-Q, s104-WC04): the uAk00 coming out of the snow by the parking passage (zone s7, group 41).
Real LP1 (game\LP1o, close capture): hidden until it comes out, then uAk00::state05 plays effect 0x04000043 =
sl_AK\ak0013 (snow: 13 model chunks + 13 sprites: the snow slab bursting) with SE 0x9B. LP2's port (0x00A03210) plays
LP2's own material effect; lp1_crumble adds LP1's ak0013 at the unit."""
import time
NAME = "LP1 break sequence: s104 mound Akrid bursts out with LP1's ak0013 snow burst"
NEEDS = "lp1 104"
TAGS = ("lp1", "mission", "objects", "crumble")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    m0 = s.ok("mission", "crumble").get("mounds", 0)
    s.teleport(-2780, -17449, 9804, settle=1.0)      # zone s7 (group 41)
    s.teleport(-5747, -17975, 2156, settle=0.5)      # 11 m from the mound, as in the LP1 capture
    t0 = time.time()
    c = {}
    while time.time() - t0 < 20:
        c = s.ok("mission", "crumble")
        if c.get("mounds", 0) > m0:
            break
        s.sleep(0.25)
    s.number("mound_emerge_s", round(time.time() - t0, 1), " s")
    evs = " | ".join(c.get("events", [])[-4:])
    s.check("the mound Akrid came out of the snow (LP2 state 5)", c.get("mounds", 0) > m0, events=evs[-300:])
    s.check("LP1's ak0013 spawned there", "ak0013" in evs and "spawned" in evs, events=evs[-300:])
