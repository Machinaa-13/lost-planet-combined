r"""Tough2 2026-11-25 (m01 enemy toughness / weapons, notes\lp1-missions.md "Hits-to-kill, grenades, Akrid melee
(Tough2)"): on LP1 stages every enemy takes LP1's hits to kill. Both games' machine gun: LP1 100 per body hit, ours 10,
so ours life must be LP1 life / 10 (lp1_tough.cpp [Life] in lpc\lp1_toughness.ini). Weak spot: LP1 x5 (500), ours
uAk09 back shape 0 50 ([Weak] 0.83338 x LP2's x6). Grenade: LP1 1300 per blast flat (6 to kill a Dongo), ours [Blast]
uShellA3@120=130. Measured kills (work\scratch\tough2\ours_ttk2_*.json): uAk09 75 body / 13 weak (Guns1; x6), uAk0E 15, uAk0B 2,
uAk01 1, grenade 6. This scenario checks the table and the lives (deterministic); the live kills are in the notes.
Checks (s104 after the warp, groups woken by their zones): Dongo 750, Sepia 18, nest uAk0E 150, nest uAk0D 150,
Trilid 3, Chryatis 1800 (LP1 18000), rules [Weak] uAk09, [Blast] uShellA3@120=130, [Melee] uAk09 / uAk0B / uAk01."""
# Tough2 2026-11-25
NAME = "LP1 hits-to-kill on LP1 stages: lives = LP1 / 10, weak spot, grenade blast and melee rules loaded"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "damage")
XFAIL = None

WANT = {"uAk09": 750, "uAk0B": 18, "uAk0E": 150, "uAk0D": 150, "uAk01": 3, "uAk00": 1800}   # LP1 life / 10


def lives(s):
    seen = {}
    for x in s.units("--kind", "A", "--limit", "400"):
        if x["class"] in WANT and x.get("lifeMax") is not None and x["lifeMax"] > 1:
            seen.setdefault(x["class"], set()).add(round(x["lifeMax"]))
    return seen


def run(s):
    # Tough3 2026-11-26: god / notarget off again at the end (they stayed on for the next scenario)
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    # Fix2 2026-12-02: LP1 / 10 is the SOLO life. Test copies take Chris's [Rules] Lp1Partners=On (ini_sync), so the 3 AI
    # partners count in the co-op health factor (lp1_tough.cpp: 1 + 0.5 x (0 + 0.5 x 3) = x1.75: uAk09 1312, not 750).
    # Force the solo factor as s223_ak10_weakspot does, and give the copy's own rule back afterwards.
    s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    s.ok("mission", "tough", "humans", "1", "bots", "0")
    s.sleep(1.5)   # the factor is applied in the mission frame (living enemies keep their life fraction)
    st = s.call("mission", "tough")
    if not st.get("ttk"):
        s.check("lpc/lp1_toughness.ini installed (python lp1-port/lp1_toughness.py)", False, status=st)
        return
    # Guns1 2026-12-23: was "LP1 x5". Real LP1 (LP1b, s104, pinned Dongo): 600 on 13 of 13 machine gun hits on its back from
    # 3.6-9 m = x6, LP2's own factor. The old single 500 was a hit from ~11 m, already cut by the distance falloff.
    s.check("[Weak] uAk09 on shape 0 (LP1 x6 = 60 per MG hit on its back)", str(st.get("weak", {}).get("uAk09", "")).startswith("1.000"),
            weak=st.get("weak"))
    s.check("[Blast] and [Melee] rules loaded", (st.get("blast_rules") or 0) >= 1 and (st.get("melee_rules") or 0) >= 3,
            blast=st.get("blast_rules"), melee=st.get("melee_rules"))
    # wake the s104 groups by their zones (s1 Dongos, s3 nests / Trilids, s4 Sepias, s7 Chryatis)
    for x, y, z in ((-12342.8, -17250, -14985.7), (-5746.6, -17950, 2156), (-2780.4, -17550, 9803.5)):
        s.ok("teleport", x, y, z)
        s.sleep(2.5)
    seen = lives(s)
    s.ok("teleport", -3836.2, -9800, -28571.4)   # the nests' group: its Trilids
    s.sleep(3.0)
    for k, v in lives(s).items():
        seen.setdefault(k, set()).update(v)
    for k, want in WANT.items():
        got = sorted(seen.get(k, []))
        s.number("life_%s" % k, got[0] if got else -1)
        if got:
            s.check("%s life %d (LP1 %d / 10 = LP1's MG hits to kill)" % (k, want, want * 10), got == [want], got=got)
