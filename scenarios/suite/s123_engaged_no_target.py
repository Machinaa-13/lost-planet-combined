r"""Squad7 2026-12-24 (team/vs31): engaged enemies whose target goes away mid-think don't crash the game.
Train 36 (LP2p 20261224-135034) and LP2d (20261108-170219) crashed in cThinkEmVs31::vfunc_137_engaged+0x1C (read of
0x1F: getTarget(0) = null) right after `cheat notarget on` in s123: the door switches notarget in the area update while
the uVs31 thinks run on LP2's move workers. Here the target is taken away and given back 150 times while s123's uVs31s
are engaged (their detection range is 500 m); the game must stay up and the uVs31s keep thinking.
[General] EngagedTargetGuard=1 (src\engagedguard.cpp); door `read engaged.guarded` = ticks that found no target."""
NAME = "s123: engaged uVs31 survive their target vanishing mid-think (notarget flipped 150 times)"
NEEDS = "lp1 123"
TAGS = ("lp1", "s123", "crash", "think")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    st = s.call("units", "--class", "uVs31", "--limit", "8", "--raw") or {}
    n31 = len(st.get("units") or [])
    s.number("uVs31", n31)
    s.check("s123's uVs31s are there", n31 > 0)
    g0 = s.read("engaged.guarded", 0) or 0
    alive = 0
    for i in range(150):
        s.call("cheat", "notarget", "on")
        s.sleep(0.05 + 0.03 * (i % 4))
        s.call("cheat", "notarget", "off")
        s.sleep(0.12)
        if i % 25 == 24:
            r = s.call("status")
            alive += 1 if r else 0
    g1 = s.read("engaged.guarded", 0) or 0
    s.number("guarded_ticks", g1 - g0)
    s.check("the game kept answering through 150 flips (no crash)", alive == 6, answers=alive)
    st = s.call("units", "--class", "uVs31", "--limit", "8", "--raw") or {}
    s.check("the uVs31s are still there", len(st.get("units") or []) > 0, n=len(st.get("units") or []))
