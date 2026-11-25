r"""Crumble 2026-11-24 (WP-Q, s104-WC02 / WC03): the s104 roof Akrid. Real LP1 (game\LP1o): created hidden at group 42's
wake, drawn only at step 5 when it breaks through the glass (+4.3 s); 2.3 s after 13/1 its landing has broken the
group-0 uOm8601 at (-13081, -17254, -11037). Ours: the Akrid hidden until step 5 (lp1_audit hook), LP2's uOm8601 there
given life 0 2.3 s after 13/1 (its own break)."""
import time
NAME = "LP1 break sequence: s104 roof Akrid hidden until it breaks through; its landing breaks the uOm8601"
NEEDS = "lp1 104"
TAGS = ("lp1", "mission", "objects", "crumble")
XFAIL = None


def raw(s, ref, off):
    """u32 at a unit (door ref) + off; None when the unit is gone"""
    try:
        at = s.call("read", "unit:%s+0x4:u32" % ref)["value"]["at"]
        return int(s.call("read", "@%s+0x%X:u32" % (at, off))["value"])
    except (KeyError, TypeError, ValueError):
        return None


def drawn(s, ref):
    """cUnit +4 bit 0x800 (Draw) of a unit by door ref"""
    try:
        at = s.call("read", "unit:%s+0x4:u32" % ref)["value"]["at"]
        mask = int(s.call("read", "@%s+0x158:u32" % at)["value"]) | int(s.call("read", "@%s+0x15C:u32" % at)["value"])
        return bool(int(s.call("read", "@%s+0x4:u32" % at)["value"]) & 0x800) and mask != 0   # draw bit + mesh-group mask
    except (KeyError, TypeError, ValueError):
        return None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    piece0 = [u for u in s.units("--class", "uOm8601", "--limit", "0") if u["class"] == "uOm8601"
              and abs(u["pos"][0] + 13081) < 150 and abs(u["pos"][2] + 11037) < 150]
    s.check("LP2's uOm8601 stands at LP1's place", len(piece0) == 1, n=len(piece0))
    rno0 = raw(s, piece0[0]["ref"], 0x18) if piece0 else None
    s.teleport(-14437, -17140, -9693, settle=0.5)   # into the warehouse: zone s10 wakes group 42
    seen, t0 = [], time.time()
    while time.time() - t0 < 14:
        broke = s.ok("mission", "crumble").get("roof_piece") != "-"   # 13/1 seen (LP1 step 5 sets 13/0 + 13/1)
        for u in s.units("--class", "uAk00", "--limit", "0"):
            if u["class"] == "uAk00" and u["pos"][1] > -16500:
                seen.append((round(time.time() - t0, 1), drawn(s, u["ref"]), round(u["pos"][1]), broke))
        s.sleep(0.25)
    early = [x for x in seen if x[1] and not x[3]]   # drawn before the glass broke
    s.check("the roof Akrid is not drawn on the glass before it breaks through", bool(seen) and not early and any(x[1] is not None for x in seen),
            early=early[:4], seen=seen[:8])
    s.check("and drawn once it is through (LP1 step 5)", any(x[1] for x in seen), seen=seen[-4:])
    c = s.ok("mission", "crumble")
    s.check("the uOm8601 under the landing broke 2.3 s after 13/1", c.get("roof_piece") == "done" and
            any("uOm8601" in e and "requested" in e for e in c.get("events", [])), events=c.get("events", [])[-4:])
    if piece0:
        rno1 = raw(s, piece0[0]["ref"], 0x18)
        s.check("its act changed (LP1: rno 0x00010301 -> act (3, x); ours LP2 +0x18)", rno1 != rno0,
                before=None if rno0 is None else hex(rno0), after=None if rno1 is None else hex(rno1))
