"""Forge4 (2026-12-09): AI partners come along to the play-test start (notes/construct.md "Round 4"). In the dev room,
door only: with the partners following you at one end of the room, play-test starts at a player spawn 18 m away; every
partner further than 8 m lands 2.5 m behind the spawn on the floor and stays there (doesn't fall); a second start with
the partners already near moves nobody. Also a weapon set to 5 rounds keeps them once you pick it up (a plain one has
the game's own count). Construct is off by default: the scenario turns it on for the session."""
import math

NAME = "construct: partners come to the play-test start; a picked-up weapon keeps its set ammo (dev room)"
NEEDS = "dev"
TAGS = ("construct",)


def partners(s):
    return [h for h in s.ok("construct", "humans")["humans"] if h["line"] == 13 and not h["me"]]


def flat(a, b):
    return math.hypot(a[0] - b[0], a[2] - b[2])


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.party(True)
    s.ok("construct", "new")
    s.ok("construct", "off")
    s.teleport(0, 30, -300, settle=1.5)
    s.sleep(2.0)
    P0 = partners(s)
    s.check("partners are here to test with", len(P0) >= 1, partners=[h["pos"] for h in P0])
    if not P0:
        return
    SP = (-800, 0, 1500)
    sp = int(s.ok("construct", "place", "spawn", SP[0], SP[1], SP[2], 0)["new"].split()[0][1:])
    far = [h for h in P0 if flat(h["pos"], SP) > 800]
    s.ok("construct", "play", sp, "nobake")
    st = s.ok("construct", "status")
    P1 = partners(s)
    d1 = [round(flat(h["pos"], SP)) for h in P1]
    s.check("every partner further than 8 m came along (2.5 m behind the spawn)", st.get("gathered") == len(far)
            and all(d < 400 for d in d1), gathered=st.get("gathered"), far=len(far), dist_cm=d1)
    s.sleep(3.0)
    P2 = partners(s)
    s.check("and they stand on the floor there 3 s later", all(flat(h["pos"], SP) < 800 and h["pos"][1] > -50 for h in P2),
            pos=[[round(v) for v in h["pos"]] for h in P2])
    s.ok("construct", "edit")
    s.sleep(0.5)
    s.ok("construct", "play", sp, "nobake")
    s.check("a second start with them near moves nobody", s.ok("construct", "status").get("gathered") == 0)

    # a weapon with a set amount keeps it in your hands (rocket launcher: 5, a plain one has the game's own)
    # (LP2 adds a pickup of the class you already carry to yours: start with the machine gun in hand)
    s.ok("give", "mg")
    s.ok("construct", "new")
    s.ok("construct", "place", "spawn", 0, 0, -600, 0)
    rl = int(s.ok("construct", "place", "uWp33", 0, 0, -540, 0)["new"].split()[0][1:])
    plain = int(s.ok("construct", "place", "uWp33", 400, 0, -540, 0)["new"].split()[0][1:])
    s.ok("construct", "prop", rl, "ammo", 5)
    s.ok("construct", "play", "nobake")
    s.cleanups.append(lambda: s.call("give", "mg"))   # don't leave the rocket launcher in your hands for the next one
    s.sleep(1.5)
    L = {i["id"]: i for i in s.ok("construct", "list")["items"]}
    own = L[plain].get("rounds")
    s.ok("write", "rc.press", 9)
    held = None
    t = s.gnow() + 4.0
    while s.gnow() < t and not held:
        s.sleep(0.25)
        i = {i["id"]: i for i in s.ok("construct", "list")["items"]}[rl]
        held = i if i.get("held") else None
    s.check("picked up: in your hands with its 5 rounds (the plain one has %s)" % own,
            held is not None and held.get("rounds") == 5 and own not in (None, 5), item=held, plain=own)
    s.ok("construct", "off")
