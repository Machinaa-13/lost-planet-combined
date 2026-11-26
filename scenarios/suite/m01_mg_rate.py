r"""Tough3 2026-11-25 (m01-PF14; notes\lp1-missions.md "Grenade throw arc, grenade floor, Green Eye reach (Tough3)"):
the machine gun fires at LP1's rate on LP1 stages and ejects one LP1 case per shot. LP1 (LP1h, s104 start, 3 s held):
28 cases 0.109 s apart; LP2's uWp30: 23, 0.133 s (mShootInterval 4.0 units per shot). lp1_tough.cpp scales the
interval of every uWp30 on an LP1 stage by [LP1Test] MgRateScale 0.818. Check: 3 s held at the s104 start ->
26..30 cases (uOm8201 spawns; needs lpc\model\om\om8201 from lp1_casing.py), mean gap 0.10..0.12 s."""
# Tough3 2026-11-25
NAME = "LP1 machine-gun rate on LP1 stages: 3 s = ~28 rounds / cases, 0.109 s apart (LP2: 23, 0.133 s)"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "weapons")
XFAIL = None


def run(s):
    # Tough3 2026-11-26: leave the copy as the next scenario expects it (god / notarget off, party on); god left on
    # here made lp1_partners_rule.py's `mission die` fail in train 20261125-171609
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.warp("lp1 104")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.ok("give", "mg")
    s.teleport(1849.3, -17447.2, 7403.8, settle=1.5)
    seq = s.event_seq()
    s.ok("write", "dev.fire", "1")
    s.sleep(3.0)
    s.ok("write", "dev.fire", "0")
    s.sleep(1.0)
    t = [e["t"] for e in s.events(seq, "unit_spawned") if e.get("class") == "uOm8201"]
    g = [b - a for a, b in zip(t, t[1:])]
    mean = sum(g) / len(g) if g else -1
    s.number("cases_3s", len(t))
    s.number("mean_gap_s", mean, "s")
    s.check("3 s of fire: 26..30 cases (LP1 28; LP2's rate 23)", 26 <= len(t) <= 30, n=len(t))
    s.check("one shot every 0.10..0.12 s (LP1 0.109; LP2 0.133)", 0.10 <= mean <= 0.12, mean=round(mean, 4))
