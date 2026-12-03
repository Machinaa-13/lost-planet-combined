r"""Crumble7 2026-12-02 (s104-EN03): the s104 roof burst's LP1 sets (lp1_audit: s10425 x3, s10415, s10422) are drawn
without LP2's sprite depth shift. LP2's shift moved s10422's big white puffs (bias -1000 cm, 4 m above the roof) in front
of the roof beams: a white haze that hid the glass shard models and the Akrid (LP1: behind the beams, shards and Akrid in
view: game\LP1o rec_roof shots). Checks: the burst spawns s10422 and its units are on lp1_fx's no-shift list."""
import time
NAME = "s104 roof burst: LP1's entrance sets drawn without LP2's depth shift (no haze over the shards)"
NEEDS = "lp1 104"
TAGS = ("lp1", "crumble", "crumble7", "effects")
XFAIL = None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.teleport(-14437, -17140, -9693, settle=0.5)   # zone s10 wakes the roof Akrid
    t0, burst, st = time.time(), None, {}
    while time.time() - t0 < 14 and burst is None:
        if s.ok("mission", "crumble").get("roof_piece") != "-":
            burst = round(time.time() - t0, 2)
            st = s.call("fx", "status")
        s.sleep(0.1)
    s.check("the roof burst came (13/1)", burst is not None, at=burst)
    who = s.call("who", "efl", "s10422")
    n = len(who.get("matches", [])) if isinstance(who, dict) else 0
    s.check("s10422 (glass shards + puffs) was spawned", n >= 1, starts=n)
    s.check("LP1 event units drawn without the depth shift (s10422 + s10415 + s10425s)",
            st.get("event_units_noshift", 0) >= 2, noshift=st.get("event_units_noshift"), depth_rule=st.get("lp1_depth_offset"))
