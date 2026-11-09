r"""Odds 2026-11-08 (leftover item 3): LP2 gives every human the anchor uWp00 (hand slot 6, +0x16A0); LP1's enemy
soldiers have none (every ours uHm43 added a uWp00 unit to its group in Mirror's / Fence's compares). lp1_odds.cpp
takes it from enemy humans on LP1 stages ([LP1Test] EnemyAnchors=0). Checks: s124 woken groups, a fight with the
partners on (god on, you targeted) for ~40 s: only the party's anchors are left (you + partners), anchors were
removed, no crash."""
# Odds 2026-11-08
NAME = "LP1 enemy soldiers carry no anchor (uWp00) - s124 fight"
NEEDS = None
TAGS = ("lp1", "mission", "s124", "odds")
XFAIL = None

ZONES = [(-16313.0, -12280.0, 78508.0), (-17733.0, -11807.0, 87400.0), (-16069.0, -12718.0, 82445.0)]


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 124")
    pr = s.ok("read", "party")
    party = len(pr.get("party", []) if isinstance(pr, dict) else pr)
    for z in ZONES:
        s.teleport(*z)
        s.sleep(12.0)
    o = s.ok("mission", "odds")
    w = [u for u in s.units("--class", "uWp00") if u.get("class") == "uWp00"]
    h = [u for u in s.units("--class", "uHm43") if u.get("class") == "uHm43"]
    s.number("uwp00_left", len(w))
    s.number("anchors_removed", o.get("enemy_anchors_removed", 0))
    s.check("anchors were taken from enemy soldiers", o.get("enemy_anchors_removed", 0) > 0)
    s.check("only the party's anchors are left (<= party + you)", len(w) <= max(4, party + 1), uwp00=len(w), uhm43=len(h), party=party)
    s.check("still in s124", s.ok("mission", "status").get("stage") == "s124")
