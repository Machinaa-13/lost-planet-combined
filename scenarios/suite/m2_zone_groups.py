r"""Squad7 2026-12-24 (Mods1's Mission 2 survey, item B): enemy counts of two Mission 2 groups as LP1.
s102 group 12: LP1 1 uAk80 at (-3647, -17195, -1023), woken by zone 19 at (-1353, -17344, -256). The record lies one 4 m
cell outside s102's footprint, so the converter put it in s105 only and s102's zone 19 woke an empty group.
lp1_osf.py's zone-group rule (Squad7 2026-12-24) gives s102 the record (lpc\s102\objset_manifest.json
report.zone_groups_added {"12": 1}).
s105 group 11: LP1 30 uAk01 (generators 10 + 20). Ours makes 30 too; the survey's 23 were our AI partners shooting them
right after the load (party on: 27, then 26; parked before the load: 30). So the partners are parked before the
first warp, as LP1 has none.
Checks: s102 after zone 19: 1 awake uAk80 of group 12 that stays on the ground; s105: 30 uAk01 of group 11."""
# Squad7 2026-12-24

NAME = "Mission 2 group counts as LP1: s102 group 12 uAk80, s105 group 11 uAk01"
NEEDS = None
TAGS = ("lp1", "mission", "s102", "s105", "m2", "zone_groups")
XFAIL = None


def _group_units(s, cls):
    r = s.call("units", "--class", cls, "--kind", "all", "--limit", "0", "--raw")
    out = []
    for u in r.get("units", []):
        g = s.read("@%s+0xCD1:u8" % u["addr"])
        d = s.read("@%s+0xD80:u32" % u["addr"])
        out.append({"group": g, "dormant": bool(d is not None and (int(d) >> 21) & 1), "life": u.get("life") or 0,
                    "pos": u.get("pos")})
    return out


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 102", fresh=True)
    s.call("cheat", "god", "on")
    s.call("notarget", "on")
    s.sleep(3.0)
    s.teleport(-1352.6, -17343.8, -256.4)
    peak, last = 0, []
    for _ in range(8):
        s.sleep(1.0)
        last = [u for u in _group_units(s, "uAk80") if u["group"] == 12 and not u["dormant"] and u["life"] > 0]
        peak = max(peak, len(last))
    s.number("s102_g12_uAk80", peak)
    s.check("s102 group 12: 1 uAk80 after zone 19 (LP1 1)", peak == 1, peak=peak)
    if last:
        y = last[0]["pos"][1]
        s.check("s102 group 12 uAk80 stays on the ground", -17400 < y < -17000, y=round(y))
    s.warp("lp1 105", fresh=True)
    s.call("cheat", "god", "on")
    s.call("notarget", "on")
    s.sleep(3.0)
    s.teleport(3705.7, -17170.0, 548.1)
    n = 0
    for _ in range(5):
        s.sleep(1.0)
        n = max(n, sum(1 for u in _group_units(s, "uAk01") if u["group"] == 11 and not u["dormant"] and u["life"] > 0))
    s.number("s105_g11_uAk01", n)
    s.check("s105 group 11: 30 uAk01 (LP1 30)", n == 30, count=n)
