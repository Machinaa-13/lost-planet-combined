r"""Tank 2026-12-23: s104's Vital Suit has LP1's life, and its tanks lose thermal energy hit by hit as in LP1.
Real LP1 (LP1b, s104): uVs05 5000 / 5000 life (ours LP1 / 10 = 500; LP2's own class life is 600). Tank uOm8607 900 life,
350 T-ENG: every machine gun hit of 100 takes 38.89 T-ENG = the share of life lost, thrown out as pickups; 9 hits empty it.
LP2's code has the tank rule itself (uCharacterBase::loseEnergyByDamage 0x009D2A50), so that half only guards it.
The life half fails without the change ([LP1Test] VsLifeLp1=0 or no uVs05 row in lpc\lp1_toughness.ini)."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s104_parking_lot as P  # noqa: E402
import vs_exit_lp1 as X  # noqa: E402

NAME = "s104: the Vital Suit has LP1's life; a tank loses its thermal energy hit by hit as LP1's"
NEEDS = None
TAGS = ("lp1", "s104", "tough", "vs", "teng")
XFAIL = None
TANK = (1484.2, -17506.9, 8704.5)


def run(s):
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.warp("lp1 104", fresh=True)
    X.skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.party(False)
    s.sleep(2.0)
    s.player()

    def units():
        return s.units("list", "--raw", "--limit", "900")

    vs = [(u.get("life"), u.get("lifeMax")) for u in units() if u["class"] == "uVs05"]
    s.check("the Vital Suit has LP1's life (500 of 500; LP2's 600)", vs == [(500, 500)], got=vs)

    # the suit changes hands (control status +0xCD0: 3 = enemy) at half life: LP1's life stays, nothing scaled twice or healed
    s.write("unit:%s.mLife" % [u for u in units() if u["class"] == "uVs05"][0]["ref"], 250, unsafe=True)
    side = "@0x%X:u8" % (int([u for u in units() if u["class"] == "uVs05"][0]["addr"], 16) + 0xCD0)
    own, hands = s.read(side), []
    for who in (3, own, 3, own):
        s.write(side, who, unsafe=True)
        s.sleep(0.6)
        hands.append((s.read(side), [(u.get("life"), u.get("lifeMax")) for u in units() if u["class"] == "uVs05"]))
    s.check("the suit changed hands four times", [h[0] for h in hands] == [3, own, 3, own], got=[h[0] for h in hands])
    s.check("it keeps its 250 of 500 whoever has it", all(h[1] == [(250, 500)] for h in hands), got=hands)

    tank = [u for u in units() if u["class"] == "uOm8607" and math.dist(u["pos"], TANK) < 100]
    if not s.check("the tank by the start is there", len(tank) == 1, n=len(tank)):
        return
    at = int(tank[0]["addr"], 16) + 0x18E4
    seen = []

    def look():
        u = [u for u in units() if u["ref"] == tank[0]["ref"]]
        if u and u[0].get("life"):
            seen.append((round(u[0]["life"], 1), round(float(s.read("@0x%X:float" % at)), 2)))
            return True
        return False

    def drops():
        return sum(1 for u in units() if u["class"] == "uOm7000")

    s.ok("give", "mg")
    s.teleport(TANK[0], -17460, 7900, settle=1.0)
    P.turn_to(s, (TANK[0], 0, TANK[2]), tol=2.0)
    s.sleep(0.3)
    look()
    before = most = drops()
    for _ in range(26):   # the first taps only raise the gun
        s.call("write", "dev.fire", "1")
        s.sleep(0.12)
        s.call("write", "dev.fire", "0")
        s.sleep(0.5)
        most = max(most, drops())
        if not look() or seen[-1][0] < 45:
            break
    s.number("tank_life_and_energy", seen)
    s.check("the tank starts with LP1's life / 10 and T-ENG (90, 350)", bool(seen) and seen[0] == (90, 350), got=seen[:1])
    off = [abs(e - 350.0 * l / 90.0) for l, e in seen]
    s.check("every hit takes the same share of its T-ENG as of its life (LP1)", len(set(seen)) > 2 and max(off) < 1.0, worst=round(max(off or [1e9]), 2))
    s.check("the lost T-ENG lies there as pickups", most > before, before=before, most=most)
