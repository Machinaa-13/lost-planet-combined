r"""Tough3 2026-11-25 (m01-PF14; notes\lp1-missions.md "Grenade throw arc, grenade floor, Green Eye reach (Tough3)"):
the machine gun fires at LP1's rate on LP1 stages and ejects one LP1 case per shot. LP1 (LP1h, s104 start, 3 s held):
28 cases 0.109 s apart; LP2's uWp30: 23, 0.133 s (mShootInterval 4.0 units per shot). lp1_tough.cpp scales the
interval of every uWp30 on an LP1 stage by [LP1Test] MgRateScale 0.818. Check: 3 s held at the s104 start ->
26..30 cases (uOm8201 spawns; needs lpc\model\om\om8201 from lp1_casing.py), mean gap 0.10..0.12 s."""
# Tough3 2026-11-25
NAME = "LP1 machine-gun rate on LP1 stages: 3 s = ~28 rounds / cases, 0.109 s apart (LP2: 23, 0.133 s)"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "weapons")
GAME_CLOCK = True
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
    # Regress1 2026-12-08 (m01-PF14, "the rate drops in long sessions"): the old checks timed the cases by wall clock.
    # LP2 cuts a frame's step to 2 frames (mFakeDeltaTimeMax, 15 fps), so a hitch or a starved copy late in a train
    # runs game time slower than the wall: fewer cases in 3 wall seconds (24) and longer wall gaps (0.13 s) while the
    # gun's own rate was unchanged (measured 3.31-3.40 time units per shot at steps 0.25-1.0). Now: the gap in game
    # time units from lp1_tough.cpp (door `mission tough throw` mg_gap_units, mgreset), the shots LP2 fired, the
    # cases by game seconds (event gt) and one case per shot.
    s.call("mission", "tough", "throw", "mgreset")
    st0 = s.call("mission", "tough", "throw")
    seq = s.event_seq()
    s.ok("write", "dev.fire", "1")
    s.sleep(3.0)
    s.ok("write", "dev.fire", "0")
    s.sleep(1.0)
    st = s.call("mission", "tough", "throw")
    # Turbo3 2026-12-23: the DLL's own count of the cases it made. The door's unit_spawned events miss a case that gets the
    # address of one freed since the door's last scan (91 events for 100 cases and 100 shots; 25 of 28 here, 3 trains), so
    # the events only give the times: first to last case, over the shots between them
    ev = [e for e in s.events(seq, "unit_spawned") if e.get("class") == "uOm8201"]
    t = [e.get("gt", e["t"]) for e in ev]
    n = int((st.get("cases_made") or 0) - (st0.get("cases_made") or 0))
    mean = (t[-1] - t[0]) / (n - 1) if len(t) > 1 and n > 1 else -1
    units = st.get("mg_gap_units") or 0
    shots = (st.get("mg_shots") or 0) - (st0.get("mg_shots") or 0)
    s.number("cases_3s", n)
    s.number("case_events", len(t))
    s.number("shots", shots)
    s.number("mean_gap_s", mean, "s")
    s.number("gap_units", units)
    s.check("3 s of fire: >= 20 cases (LP1 28 in 3.00 s held)", n >= 20, n=n)
    s.check("one case per shot (LP1)", shots > 0 and abs(n - shots) <= 2, cases=n, shots=shots)
    s.check("the gun's gap: 3.1..3.45 time units (LP1 3.27 = 0.109 s; LP2 4.0 = 0.133 s)", 3.1 <= units <= 3.45,
            units=round(units, 3), s=round(units / 30.0, 4))
    s.check("cases 0.10..0.12 game s apart (LP1 0.109; LP2 0.133)", 0.10 <= mean <= 0.12, mean=round(mean, 4))
