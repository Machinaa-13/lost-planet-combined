r"""Thermal 2026-11-24 (WP-P, parity row m01-PF05): Modifiers > THERMAL ENERGY = "LP1 drain" gives your character LP1's
T-ENG rules (src\lp1\lp1_teng.cpp). Checked against real LP1 (game\LP1n, Normal, s104 start, its 120 fps cap;
work\scratch\thermal\lp1\run1.jsonl / run2.jsonl / run3_diff.json):
  drain at rest     3.0 T-ENG / s (Easy 2.0, Hard / Extreme 7.5)
  heal, life >= 30% +840 of 1000 life / s (84 % of max / s), 140 T-ENG / s; starts 0.33 s after the life drop
  heal, life < 30%  +240 of 1000 / s (24 % / s), 15 T-ENG / s
  empty gauge       -3.75 of 1000 life / s (0.375 % of max / s); it kills
Also: "Normal" (LP2, the default) has no drain; "Infinite" holds the gauge at its max. Rates use game time
(time.gameTime, 29.97 units / s), so a slow frame doesn't skew them. LP2's life max is 100 (LP1: 1000): life numbers
are per cent of max."""
# Thermal 2026-11-24
NAME = "T-ENG: LP1 drain mode = LP1's drain, heal and empty-gauge rates"
NEEDS = "lp1 104"
TAGS = ("lp1", "teng", "thermal", "rules")
XFAIL = None

LP1_DRAIN = {0: 2.0, 1: 3.0, 2: 7.5, 3: 7.5}   # per s, by LP1 level (timer steps at 120 fps)
LP1_HEAL_HI = 84.0      # % of max life / s
LP1_HEAL_HI_E = 140.0   # T-ENG / s
LP1_HEAL_LO = 24.0
LP1_HEAL_LO_E = 15.0
LP1_HEAL_DELAY = 10 / 30.0
LP1_EMPTY = 0.375       # % of max life / s
TOL = 0.12


def run(s):
    s.call("cheat", "god", "off")
    s.call("cheat", "energy", "off")
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    lmax = s.read("player.mLifeMax")
    emax = s.read("player.mEnergyMax")
    s.number("life_max", lmax)
    s.number("energy_max", emax)

    def gt():
        return s.read("time.gameTime") / 29.97

    def fields(*names):
        return {n: s.read("teng." + n) for n in names}

    # ---- Normal (LP2): no drain
    s.ini("Rules.ThermalEnergy", "Normal")
    s.sleep(1.5)
    s.check("Normal: rule read", s.read("teng.mode") == 0, mode=s.read("teng.mode"))
    s.write("player.mEnergy", 5000, unsafe=True)
    s.sleep(0.3)
    e0, d0, t0 = s.read("player.mEnergy"), s.read("teng.drained"), gt()
    s.sleep(4.0)
    e1, d1, t1 = s.read("player.mEnergy"), s.read("teng.drained"), gt()
    s.number("normal_drain_per_s", (e0 - e1) / (t1 - t0), " /s")
    s.check("Normal: no drain (LP2's rule)", abs(e1 - e0) < 1.0 and d1 == d0, e0=e0, e1=e1)

    # ---- LP1 drain: at rest
    s.ini("Rules.ThermalEnergy", "LP1 drain")
    s.sleep(1.5)
    s.check("LP1 drain: rule read", s.read("teng.mode") == 1, mode=s.read("teng.mode"))
    level = int(s.read("teng.level"))
    s.number("lp1_level", level)
    want = LP1_DRAIN.get(level, 3.0)
    s.write("player.mEnergy", 5000, unsafe=True)
    s.sleep(0.5)
    e0, t0 = s.read("player.mEnergy"), gt()
    s.sleep(10.0)
    e1, t1 = s.read("player.mEnergy"), gt()
    rate = (e0 - e1) / (t1 - t0)
    s.number("drain_per_s", rate, " /s")
    s.check("drain at rest = LP1 (%.1f / s)" % want, abs(rate - want) <= want * TOL, rate=rate, want=want)

    # ---- heal from 50 % (>= 30 %): delay, rate, T-ENG cost
    def heal_run(start_pct, until_pct, secs):
        s.write("player.mEnergy", 5000, unsafe=True)
        s.sleep(0.2)
        f0 = fields("healLife", "healEnergy")
        s.write("player.mLife", lmax * start_pct / 100.0, unsafe=True)
        tset = gt()
        rows = s.sample(lambda: (gt(), s.read("player.mLife") * 100.0 / lmax), secs, every=0.03)
        f1 = fields("healLife", "healEnergy")
        vals = [v for _, v in rows if v and v[1] is not None]
        rise = next((t for t, p in vals if p > start_pct + 0.5), None)
        cross = next((t for t, p in vals if p >= until_pct), None)
        return tset, rise, cross, f1["healLife"] - f0["healLife"], f1["healEnergy"] - f0["healEnergy"]

    tset, rise, cross, hl, he = heal_run(50.0, 99.5, 2.5)
    s.check("heal >= 30 %: started and reached full", rise is not None and cross is not None, rise=rise, cross=cross)
    if rise is not None and cross is not None:
        delay = rise - tset
        s.number("heal_delay_s", delay, " s")
        s.check("heal starts ~0.33 s after the drop (LP1 10 ticks)", 0.15 <= delay <= 0.6, delay=delay)
        hrate = 49.5 / max(cross - rise, 1e-3)
        s.number("heal_hi_pct_per_s", hrate, " %/s")
        s.check("heal >= 30 %%: LP1's %.0f %% of max / s" % LP1_HEAL_HI, abs(hrate - LP1_HEAL_HI) <= LP1_HEAL_HI * 0.25, rate=hrate)
    epp = he / max(hl * 100.0 / lmax, 1e-3)   # T-ENG per % of max life
    want_epp = LP1_HEAL_HI_E / LP1_HEAL_HI
    s.number("heal_hi_teng_per_pct", epp)
    s.check("heal >= 30 %%: LP1's T-ENG cost (%.2f per %% of life)" % want_epp, abs(epp - want_epp) <= want_epp * 0.2, epp=epp, healLife=hl, healEnergy=he)

    # ---- heal from 5 % (< 30 %): slower, cheaper until 30 %
    tset, rise, cross, hl, he = heal_run(5.0, 29.0, 2.5)
    s.check("heal < 30 %: started and reached 29 %", rise is not None and cross is not None, rise=rise, cross=cross)
    if rise is not None and cross is not None:
        lrate = 23.5 / max(cross - rise, 1e-3)
        s.number("heal_lo_pct_per_s", lrate, " %/s")
        s.check("heal < 30 %%: LP1's %.0f %% of max / s" % LP1_HEAL_LO, abs(lrate - LP1_HEAL_LO) <= LP1_HEAL_LO * 0.25, rate=lrate)
    s.sleep(1.5)   # let it finish

    # ---- empty gauge: life drains at LP1's rate
    s.write("player.mLife", lmax, unsafe=True)
    s.write("player.mEnergy", 0, unsafe=True)
    s.sleep(0.5)
    l0, t0 = s.read("player.mLife"), gt()
    s.sleep(10.0)
    l1, t1 = s.read("player.mLife"), gt()
    erate = (l0 - l1) * 100.0 / lmax / (t1 - t0)
    s.number("empty_pct_per_s", erate, " %/s")
    s.check("empty gauge: LP1's %.3f %% of max life / s" % LP1_EMPTY, abs(erate - LP1_EMPTY) <= LP1_EMPTY * TOL, rate=erate)
    s.check("empty gauge: no heal without T-ENG", s.read("player.mEnergy") == 0, e=s.read("player.mEnergy"))

    # ---- Infinite
    s.ini("Rules.ThermalEnergy", "Infinite")
    s.sleep(1.5)
    s.write("player.mEnergy", 100, unsafe=True)
    s.sleep(0.5)
    s.check("Infinite: gauge back at its max", s.read("player.mEnergy") >= emax - 0.5, e=s.read("player.mEnergy"), max=emax)

    # ---- empty gauge kills (LP1: life 0 -> MISSION FAILED; ours: LP2's death / respawn)
    s.ini("Rules.ThermalEnergy", "LP1 drain")
    s.sleep(1.5)
    s.write("player.mEnergy", 0, unsafe=True)
    s.write("player.mLife", lmax * 0.008, unsafe=True)   # 0.8 % -> ~2 s
    rows = s.sample(lambda: s.read("player.mLife"), 5.0, every=0.1)
    s.check("empty gauge kills (life reaches 0)", any(v is not None and v <= 0 for _, v in rows), last=[v for _, v in rows[-3:]])
    s.sleep(3.0)
