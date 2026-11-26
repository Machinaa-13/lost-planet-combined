r"""Akfix 2026-11-24: co-op enemy health (notes\coop-scaling.md, Chris) and the LP1-only rule ("is that gonna affect
lp2?"). lp1_tough.cpp rescales each enemy unit on LP1 stages: max = LP2 class max x LP1 time-to-kill factor
(lpc\lp1_toughness.ini) x co-op (1 + 0.5 x (humans - 1 + 0.5 x bots); host rules CoopHealthPerPlayer / CoopBotWeight);
a change keeps each living enemy's life fraction. Players / bots forced with `mission tough humans N bots N`.
Checks (s104 Dongo uAk09): solo = class max; 2 humans x1.5; a half-life Dongo stays at half after 3 humans + 2 bots
(x2.5); back to auto = class max. LP2 chapter 1-1 with 3 humans forced: uAk01 / uAk0D / uAk0E keep LP2's values."""
# Akfix 2026-11-24
NAME = "co-op enemy health on LP1 stages only (forced players / bots), LP2 1-1 untouched"
NEEDS = None
TAGS = ("lp1", "coop", "tough", "akfix")
XFAIL = None


def dongos(s):
    return [u for u in s.units("--class", "uAk09")]


def run(s):
    s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    s.warp("lp1 104")
    s.ok("mission", "tough", "auto")
    s.sleep(1.5)
    d = dongos(s)
    s.check("s104 has Dongos", len(d) > 0, n=len(d))
    if not d:
        return
    base = d[0]["lifeMax"]
    s.number("dongo_max_solo", base)
    # Tough3 2026-11-26: only enemies are scaled; your own life / max stay LP2's at any player count
    me_max, me_life = s.read("@player+0x18D4:f32", -1), s.read("player.mLife", -1)
    ttk = s.call("mission", "tough").get("ttk", {})
    if "uAk09" in ttk:   # lpc\lp1_toughness.ini installed: LP1's machine-gun hits-to-kill (LP1 7500 / 100 = 75 x ours 10)
        s.check("Dongo max = LP1 7500 / 10 (75 MG body hits as LP1)", abs(base - 750) < 1, max=base)
    s.ok("mission", "tough", "humans", 2, "bots", 0)
    s.sleep(1.5)
    m2 = dongos(s)[0]["lifeMax"]
    s.check("2 humans: x1.5", abs(m2 - 1.5 * base) < 1, max=m2, want=1.5 * base)
    ref = d[0]["ref"]
    s.write("unit:%s.mLife" % ref, str(m2 / 2), unsafe=True)
    s.sleep(0.5)
    s.ok("mission", "tough", "humans", 3, "bots", 2)
    s.sleep(1.5)
    u = [x for x in dongos(s) if x["ref"] == ref]
    ok = bool(u) and abs(u[0]["lifeMax"] - 2.5 * base) < 1 and abs(u[0]["life"] - 1.25 * base) < 2
    s.check("3 humans + 2 bots: x2.5, the half-life Dongo keeps half", ok, unit=u[:1], want_max=2.5 * base)
    me_max2, me_life2 = s.read("@player+0x18D4:f32", -1), s.read("player.mLife", -1)
    s.check("your own life is not scaled (enemies only)", me_max > 0 and abs(me_max2 - me_max) < 0.01 and
            abs(me_life2 - me_life) < 0.01, max=(me_max, me_max2), life=(me_life, me_life2))
    s.ok("mission", "tough", "auto")
    s.sleep(1.5)
    s.check("auto (solo, no bots): class max again", abs(dongos(s)[0]["lifeMax"] - base) < 1)
    s.warp("lp2 1 1", timeout=120)
    s.ok("mission", "tough", "humans", 3, "bots", 3)
    s.sleep(3.0)
    seen = {}
    for x in s.units("--kind", "A", "--limit", "400"):
        if x["class"] in ("uAk01", "uAk0D", "uAk0E"):
            seen.setdefault(x["class"], set()).add(x.get("lifeMax"))
    want = {"uAk01": {3}, "uAk0D": {240}, "uAk0E": {300}}   # LP2's own class values (measured in 1-1, 2026-11-24)
    s.check("LP2 1-1 keeps LP2's life values with 3 humans forced", all(seen.get(k, v) == v for k, v in want.items()) and bool(seen),
            seen={k: sorted(v) for k, v in seen.items()})
