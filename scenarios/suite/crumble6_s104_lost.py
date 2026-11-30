r"""Crumble6 2026-11-30 (s104-WC03 / AU06 over-breaking): LP1's enemy brain drops a lost target that it still can't see
(cThinkEnemy state 0x84 -> dropTarget 0x006FDDB0); LP2's goes back to "engaged" every time and never lets you go. On
s104 every uAk09 you passed (homes up to 190 m away) ended in the warehouse after Retour's tour (LP1: none, 4 / 4), bit
the drums by the uOm8653 panels, and the drum blasts broke the panels, drums, roof pieces. lp1_lost.cpp gives LP2's
lost state LP1's rule ([LP1Test] Lp1LostTarget=1): wake the uAk09s at the canyon, go 190 m away to the warehouse, and
they stay home."""
import math
import time
NAME = "s104: Akrids you left behind give you up (LP1's lost-target rule): the canyon uAk09s stay away from the warehouse"
NEEDS = "lp1 104"
TAGS = ("lp1", "crumble6", "breakables", "akrid")
XFAIL = None
CANYON = (-7230, -12654, -26767)       # views\s104.txt h8 / s8: groups 3 / 44 wake round here
WAREHOUSE = (-14093, -17170, -10440)


def ak09(s):
    return [u for u in s.units("--class", "uAk09", "--limit", "0") if u["class"] == "uAk09"]


def go(s, p, settle):
    """teleport, retried while your character is busy (knocked down by an Akrid: 'not available now')"""
    for k in range(20):
        try:
            return s.teleport(*p, settle=settle)
        except Exception:  # noqa: BLE001
            if k == 19:
                raise
            s.sleep(0.5)


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "off")
    s.party(False); s.cleanups.append(lambda: s.party(True))
    d0 = s.ok("mission", "lost").get("drops", 0)
    for p in ((-11743, -16820, -14386), (-11316, -17137, -17252), (-11073, -16446, -18007), (-9466, -14648, -21215),
              (-7955, -13567, -24795)):   # Retour's tour (views\s104.txt): the zones on the way wake groups 2 / 3 / 43 / 44
        go(s, p, 4.0)
    go(s, CANYON, 2.0)   # they see you, come for you
    t0, refs = time.time(), set()
    while time.time() - t0 < 30 and not refs:
        for u in ak09(s):
            if math.dist(u["pos"], CANYON) < 6000:
                t = s.call("read", "unit:%s.mpTarget" % u["ref"]).get("value")
                if "uHm" in str(t):
                    refs.add(u["ref"])
        s.sleep(0.5)
    s.check("a canyon uAk09 has you as its target", len(refs) >= 1, n=len(refs))
    go(s, WAREHOUSE, 1.0)
    t0, came = time.time(), []
    while time.time() - t0 < 45:
        came = [u for u in ak09(s) if u["ref"] in refs and math.dist(u["pos"], WAREHOUSE) < 6000]
        if came:
            break
        s.sleep(1.0)
    left = [u for u in ak09(s) if u["ref"] in refs]
    s.number("closest canyon uAk09 to the warehouse after 45 s",
             round(min((math.dist(u["pos"], WAREHOUSE) for u in left), default=0) / 100), "m")
    d = s.ok("mission", "lost").get("drops", 0) - d0
    s.number("lost targets dropped", d)
    s.check("none of them came to the warehouse (LP1: they stay; LP2's rule: they come 190 m)", not came,
            came=[(u["ref"], [round(v) for v in u["pos"]]) for u in came])
    s.check("LP1's drop ran (mission lost drops > 0)", d > 0, drops=d)
