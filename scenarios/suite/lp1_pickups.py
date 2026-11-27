"""Pickup 2026-11-26 (Chris: "you should be allowed to pick up guns"; lp1\\lp1_pickups.cpp): on LP1 stages
(aArea_1_08) Capcom's 1_08 machine-gun rule is lifted: the MG you carry loses its rounds again (addBullets
0x00C7AA20) and a same-weapon pickup is offered as soon as you carry fewer rounds than the maximum (LP1's rule,
needsAmmo 0x00C7ACC0). Taking it gives you its gun with both stocks together (LP2's / LP1's merge). LP1's uWp08
grenade pickups are made as LP2's uWp15 (spawnWpPickup 0x00F82580). LP2 chapters keep LP2's rule.
1. s223: 3 s of MG fire takes rounds off what you carry.
2. s223 (squad drops On): a dead walkway soldier's MG pickup is offered (mpBtnActWep) while you carry an MG; a
   uWp30 pickup on the open ground (door give) is taken with rc.press 9: your new MG carries your rounds + its
   rounds (capped at the weapon maximum, param +0x34).
3. s104: the stage's grenade pickups are uWp15 (none uWp08 on the ground).
4. LP2 1-1: the fix counters don't move while you fire (LP2's own rule there)."""
NAME = "LP1 pickups: finite MG rounds, same-weapon MG pickup, grenade pickups as uWp15"
NEEDS = None
TAGS = ("lp1", "s223", "pickups")
XFAIL = None

import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def addr_of(s, slot):
    return s.read("@player+0x%X:u32" % (0x1688 + 4 * slot)) or 0


def ammo(s, a):   # (magazine, carried)
    v = s.call("read", "@0x%08X:u32" % (a + 0x20FC), unsafe=True).get("value") or 0
    return v & 0xFFFF, (v >> 16) & 0xFFFF


def max_carried(s, a):
    p = s.call("read", "@0x%08X:u32" % (a + 0x2184), unsafe=True).get("value") or 0
    v = s.call("read", "@0x%08X:u32" % (p + 0x34), unsafe=True).get("value") or 0 if p else 0
    return v & 0xFFFF


def run(s):
    Q.start(s)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ini("Rules.SquadDrops", "On")

    # 1. finite MG rounds
    mg = addr_of(s, 0)
    m0 = ammo(s, mg)
    r0 = s.read("lp1.pickupMgRounds")
    s.write("dev.fire", 1)
    s.sleep(3.0)
    s.write("dev.fire", 0)
    s.sleep(3.0)   # a reload may run
    m1 = ammo(s, mg)
    s.number("mg_rounds_used", m0[1] - m1[1], "")
    s.check("s223: firing takes rounds off the MG rounds you carry", m1[1] < m0[1], before=m0, after=m1,
            counted=s.read("lp1.pickupMgRounds") - r0)

    # 2. the dropped MG of a squad soldier: offered and taken, stocks merged
    hm = [u for u in s.units("--class", "uHm41", "--fields", "mAreaGroup") if u["pos"][1] > 1000 and u.get("life", 0) > 0
          and (u.get("fields") or {}).get("mAreaGroup") == 50]
    s.check("a group-50 walkway soldier", bool(hm), count=len(hm))
    if not hm:
        return
    u = max(hm, key=lambda x: x["pos"][2])   # the north one: you can walk up to where his weapons fall
    P = u["pos"]
    s.ok("write", "unit:%s.mLife" % u["ref"], 0, unsafe=True)
    s.sleep(3.0)
    picks = [w for w in s.call("units", "--class", "uWp30", "--fields", "mpParent", "--raw").get("units", [])
             if w.get("line") == 38 and not (w.get("fields") or {}).get("mpParent") and math.dist(w["pos"], P) < 300]
    s.check("his MG lies by the body", bool(picks), n=len(picks))
    if not picks:
        return
    pk = picks[0]
    pa = int(pk["addr"], 16)
    mine_before = ammo(s, mg)
    pick_before = ammo(s, pa)
    top = max_carried(s, pa)
    x, y, z = pk["pos"]
    tgt, stood = [], []
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-60, 0), (-40, 40)):
        s.teleport(x + dx, P[1] + 5, z + dz, settle=1.0)
        q = s.pos()
        stood.append((round(q[0]), round(q[2]), round(math.dist(q, pk["pos"]))))
        tgt = [s.read("@player+0x1FA8:u32") for _ in range(2)]
        if pa in tgt:
            break
    s.check("LP2 offers the MG pickup while you carry an MG", pa in tgt, target=[hex(t or 0) for t in tgt],
            pickup=hex(pa), stood=stood)
    # 2b. taking one: on the walkway the forced press doesn't reach LP2's pick-up there (the action goes elsewhere near
    # the uOm8317 door; not traced), so a uWp30 pickup is put on the open ground of the s223 start (door `give`)
    s.teleport(19497, 20, -49330, settle=2.0)
    mg = addr_of(s, 0)
    g = s.call("give", "uWp30", "ground")
    s.check("a uWp30 pickup on the ground (door give)", bool(g.get("ok")), give=g.get("new") or g.get("error"))
    if not g.get("ok"):
        return
    s.sleep(2.0)
    pa = int(g["unit"], 16)
    pos = [w for w in s.call("units", "--class", "uWp30", "--raw").get("units", []) if int(w["addr"], 16) == pa]
    if pos:
        q = s.pos()
        s.teleport(pos[0]["pos"][0] + 40, q[1], pos[0]["pos"][2], settle=1.5)
    mine_before = ammo(s, mg)
    pick_before = ammo(s, pa)
    top = max_carried(s, pa)
    tgt = [s.read("@player+0x1FA8:u32") for _ in range(2)]
    s.check("s223 start: the MG pickup is offered", pa in tgt, target=[hex(t or 0) for t in tgt], pickup=hex(pa))
    s.write("rc.press", 9)
    s.sleep(6.0)
    now = addr_of(s, 0)
    got = ammo(s, now) if now else (0, 0)
    want = min(top, mine_before[1] + pick_before[1]) if top else mine_before[1] + pick_before[1]
    s.check("you took it: its gun is in your hand", now == pa, hand=hex(now), pickup=hex(pa))
    s.check("your rounds and its rounds together (capped at the maximum)", got[1] == want, got=got,
            mine_before=mine_before, pickup_before=pick_before, maximum=top)

    # 3. s104: LP1's uWp08 grenade pickups are uWp15
    s.warp("lp1 104")
    ws = [w for w in s.call("units", "--class", "uWp*", "--fields", "mpParent", "--raw").get("units", [])
          if w.get("line") == 38 and not (w.get("fields") or {}).get("mpParent") and any(w["pos"])]
    g08 = [w for w in ws if w["class"] == "uWp08"]
    g15 = [w for w in ws if w["class"] == "uWp15"]
    s.check("s104: no uWp08 grenade pickup on the ground", not g08, uwp08=[w["pos"] for w in g08])
    s.check("s104: its grenade pickups are uWp15 (LP1 places 4)", len(g15) >= 4, uwp15=len(g15))

    # 4. LP2 chapters: Capcom's rules untouched
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp2 1 1")
    c0 = (s.read("lp1.pickupMgRounds"), s.read("lp1.pickupGrenades"))
    s.write("dev.fire", 1)
    s.sleep(2.0)
    s.write("dev.fire", 0)
    s.sleep(1.0)
    c1 = (s.read("lp1.pickupMgRounds"), s.read("lp1.pickupGrenades"))
    s.check("LP2 1-1: our fix stays out (counters unchanged while you fire)", c0 == c1, before=c0, after=c1)
