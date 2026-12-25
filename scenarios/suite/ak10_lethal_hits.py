r"""Odds 2026-11-08 (leftover item 2, Ak10's open item): Green Eye's ported attacks knocked you down but took no life.
LP1 (game\LP1m, s223 Normal): group 10's lunge took 1000 of 1000 life and, with life raised to 100000, all 100000 (a
lethal hit, not a value); standing next to it while it idles / stomps took 0. LP1's damage core 0x00716950 takes the
whole life of a human for hits flagged 0x10000000 / 0x40000000 (the catwalk hits' data +0x18 = 0x90000000). LP2's
core ignores both, so lp1_odds.cpp takes the whole life after it for the lunge / catwalk volumes ([LP1Test]
Ak10Lethal=1); not with cheat god. Ak10's real lunge rarely meets you in a test (kind 9 volumes), so this uses the
test command "mission odds strike <lunge|stomp> 2 2": the same LP2 shell with LP1's converted data, at you.
Checks: stomp: life unchanged; lunge: you die ("Killed by ..." from the owner), god: you live."""
import time

from lib import ScenarioError
# Odds 2026-11-08
NAME = "Green Eye's lunge is lethal as in LP1 (LP1 attack volume data, mission odds strike)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "ak10", "odds")
XFAIL = None


def _life(s):   # your life from the unit list ("read player" has no life field); None while you have no unit
    try:
        me = [u for u in s.units() if u.get("you")]
    except ScenarioError:
        return None
    v = me[0].get("life") if me else None
    return v if isinstance(v, (int, float)) else None


def _wait_life(s, timeout=30.0):
    # Squad7 2026-12-24 (train 38: LP2q / LP2s "no player: not in gameplay" right after the warp): read player needs the
    # gameplay camera, missing for a while at a fresh copy's s105 start; the unit list doesn't. Wait for a live you.
    t0 = time.time()
    while time.time() - t0 < timeout:
        v = _life(s)
        if v is not None and v > 0:
            return v
        s.sleep(0.5)
    return None


def _you_killed(s):   # odds' event list: "<class> <ptr> (YOU) (group n) at ... killed by ..." (lp1_odds.cpp WatchHumans)
    ev = s.ok("mission", "odds").get("events") or []
    return sum(1 for e in ev if isinstance(e, str) and "(YOU)" in e and "killed by" in e)


def run(s):
    # Squad7 2026-12-24: the checks follow YOUR life. odds' lethal_hits counts every human the volume kills: on s105 the
    # AI partners (players 1-3, uHm27, with [Rules] Lp1Partners=On; party off doesn't remove them) stand next to you, so
    # one god-on lunge counted 3 partner deaths (LP2f 14:27:57) and failed "god on: the lunge is not lethal" although you
    # were never hit lethally. LP1 has no squad on s105 (notes/engine/lp1.md, squad guard).
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 105")   # any LP1 stage with an Akrid to own the volume
    life0 = _wait_life(s)
    s.call("cheat", "god", "on")
    n0 = s.ok("mission", "odds").get("lethal_hits", 0)
    k0 = _you_killed(s)
    seq = s.event_seq()   # the door's player_died event: your unit (and its life) can be gone 1 s after the death
    s.ok("mission", "odds", "strike", "lunge", "2", "2")
    s.sleep(1.0)
    life1 = _wait_life(s, 10.0)
    s.check("god on: the lunge is not lethal (your life unchanged)", life0 is not None and life1 == life0, before=life0, after=life1)
    s.call("cheat", "god", "off")
    s.ok("mission", "odds", "strike", "stomp", "2", "2")
    s.sleep(1.0)
    life2 = _wait_life(s, 10.0)
    s.check("stomp: not lethal (your life unchanged)", life2 is not None and life2 == life1, before=life1, after=life2)
    dead = False
    for i in range(4):   # a hit only lands when you are not still reeling from the last one: try a few times
        s.sleep(3.0)
        s.ok("mission", "odds", "strike", "lunge", "2", "2")
        s.sleep(1.0)
        life = _life(s)
        if (life is not None and life <= 0) or _you_killed(s) > k0 or s.events(seq, "player_died"):
            dead = True
            break
    s.number("lethal_hits_all_humans", s.ok("mission", "odds").get("lethal_hits", 0) - n0)
    s.check("lunge: lethal (LP1 takes the whole life)", dead, life=life)
    s.sleep(8.0)   # respawn at the checkpoint
