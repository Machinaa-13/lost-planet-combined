r"""Hybrid1 2026-12-08 (parity m01-PF12, CLAUDE.md "Movement default: Hybrid (LP2 mobility, LP1-style fewer
knockdowns)"). lp1_knock.cpp rules your hit reactions: under [Rules] Movement=Hybrid (the default) and LP1, a hit that
LP2's standing branch (0x009210F0) turns into a knock-down plays what LP1's cThinkPlHm::vfunc_14 0x006D8A00 picks for
the same hit; under Movement=LP2 LP2's choice stays. Here the same set of made-up hits (door `mission knock test`: the
unit flags the damage core leaves + the hit record's flag words, through the real LP2 selector, nothing played) under
each preset, counted as knock-downs vs milder reactions, against LP1's picks for them (LP1h traces 2026-12-08,
work\scratch\hybrid1\lp1_knock_*.jsonl):
  Dongo ram (record flags 0x20, gauges A and B emptied): LP1 3 (knock-down), LP2 0x1E (bitten down)
  Giant Dongo drop (0x800, B emptied, flags3 0x80000000): LP1 3, LP2 0x1E
  shove (0x10030, no gauge): LP1 0xB stagger = LP2 0x11 in both
  gauge A only (0x20): LP1 2 flinch B, both
  plain hit (0): LP1 1 flinch, both
  LP2-only record bits (flags3 0x40 blown off, 0x800, 0x2000000): LP1 1 flinch, LP2 knock-downs 4 / 0xC / 0xD
Pass: Hybrid and LP1 knock down exactly where LP1 does (fewer than LP2), LP2 keeps LP2's knock-downs."""
NAME = "Hybrid movement: knock-downs follow LP1's rule (LP1 / Hybrid), LP2's under Movement=LP2"
NEEDS = None
TAGS = ("lp1", "knock", "movement", "hybrid1")
XFAIL = None

KD = (3, 4, 5, 0xC, 0x1E)
# name, unit bits (0x08 hit, 0x10 gauge A emptied, 0x20 gauge B emptied), flags, flags2, flags3, LP1 knock-down?
HITS = [
    ("dongo_ram", 0x38, 0x20, 0, 0x80000000, True),
    ("boss_drop", 0x28, 0x800, 0, 0x80000000, True),
    ("shove", 0x08, 0x10030, 0, 0x80000000, False),
    ("gauge_a", 0x18, 0x20, 0, 0, False),
    ("plain", 0x08, 0, 0, 0, False),
    ("knock_flag", 0x08, 0x2000000, 0, 0, True),
    ("lp2_blowoff", 0x08, 0, 0, 0x40, False),
    ("lp2_f3_800", 0x08, 0, 0, 0x800, False),
    ("lp2_f3_2000000", 0x08, 0, 0, 0x2000000, False),
]


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("mission", "knock", "rule", "auto")
    st = s.ok("mission", "knock")
    s.check("knock-down rule hook on", st.get("on") and st.get("hooked"), st=st)
    s.check("default rule is LP1's (Movement=Hybrid)", st.get("rule") == "LP1", source=st.get("source"))
    lp1_kd = sum(1 for h in HITS if h[5])
    for preset in ("Hybrid", "LP1", "LP2"):
        s.ini("Rules.Movement", preset)
        s.sleep(1.3)   # the rule is re-read once a second
        kd = mild = 0
        for name, bits, fl, fl2, fl3, lp1 in HITS:
            r = s.ok("mission", "knock", "test", hex(bits), hex(fl), hex(fl2), hex(fl3))
            e = r.get("result") or {}
            fin, lp2 = e.get("final"), e.get("lp2")
            k = fin in KD
            kd += k
            mild += not k
            if preset == "LP2":
                s.check("%s %s: LP2's own choice played" % (preset, name), fin == lp2, lp2=lp2, final=fin)
            else:
                s.check("%s %s: knock-down %s as in LP1" % (preset, name, "yes" if lp1 else "no"), k == lp1,
                        lp2=lp2, lp1=e.get("lp1"), final=fin)
        s.number("knockdowns_" + preset, kd)
        s.number("milder_" + preset, mild)
        if preset != "LP2":
            s.check("%s: %d knock-downs = LP1's %d" % (preset, kd, lp1_kd), kd == lp1_kd)
        else:
            s.check("LP2: more knock-downs than LP1's rule (%d > %d)" % (kd, lp1_kd), kd > lp1_kd)
