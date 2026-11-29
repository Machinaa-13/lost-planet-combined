r"""Crumble4 2026-11-28 (Chris: "some buildings and bridges aren't breaking apart when Green Eye is in contact"): real LP1
(game\LP1o, work\scratch\crumble2b\ge_tour1*): the group-100 Green Eye's foot shape 0x3E (capsule up at joint 9, entry
8 / 6, target bit 31) kills both uOm8637 catwalk bridges (life 1) at +64.6 s (6515, 2535, -58477) and +85.1 s
(3034, 2538, -55432) after its wake; they break (action 4), sink and are removed 6.7 s later. Ours had them as
flag-only breakables (13/24). Now lp1_break gives them LP1's life 1, only an Akrid's bit-31 hit shape takes it (shots
only wobble them in LP1). Checks: wake group 100 at the tour's point, park at the tour's last spot: both bridges break by
the Green Eye's shape 0x3E within 6 s of LP1's times; NEVEC doors 13 / 12 and 11 / 4 break too (LP1 +62.7 / +93.8)."""
NAME = "Green Eye breaks the s223 bridges uOm8637 (shape 0x3E) and the far structures at LP1's times"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "nevec", "crumble4")
XFAIL = None


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223", fresh=True)
    t = 0.0
    while t < 10.0:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "off")
    s.teleport(6515, 2400, -60050, settle=1.0)
    seq = s.event_seq()
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    s.sleep(3.0)
    s.teleport(3000, 86, -50250, settle=0.5)   # Retour's last tour spot (LP1 run parked there)
    t = 0.0
    while t < 100.0:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(1.0)
        t += 1.0
    wl = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*ak10 #2: script 5*", "--limit", "100")
    wake = [e["t"] for e in wl.get("events", [])]
    s.check("the group-100 Green Eye woke", bool(wake))
    w = wake[0] if wake else 0.0
    kills = {}
    for e in s.events(seq, "unit_killed"):
        if e.get("standin"):
            kills[e.get("ref")] = round(e["t"] - w, 2)
    gl = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*hit by the Green Eye*", "--limit", "4000")
    texts = [e.get("text", "") for e in gl.get("events", [])]
    for ref, lp1 in (("door15", 64.6), ("door16", 85.1)):
        got = kills.get(ref)
        s.number(ref + "_s", got if got is not None else -1, " s")
        s.check("bridge %s breaks %.1f s after the wake (LP1 %.1f +- 6)" % (ref, got if got is not None else -1, lp1),
                got is not None and abs(got - lp1) <= 6.0, got=got)
    shape = [x for x in texts if "(uOm8637) hit by the Green Eye" in x]
    s.check("by LP1's shape 0x3E", any("shape 0x3E" in x for x in shape), hits=shape[:2])
    for ref, lp1 in (("door13", 62.7), ("door12", 62.7), ("door11", 93.8), ("door4", 93.8)):
        got = kills.get(ref)
        s.check("%s breaks (LP1 +%.1f s; ours follows its acts, +- 6)" % (ref, lp1), got is not None and abs(got - lp1) <= 6.0, got=got)
