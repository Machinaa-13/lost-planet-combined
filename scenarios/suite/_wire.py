"""The pirates LP1 lets down on a wire (kind 0x20), shared by m2_wire_*.py (Pirate2 2026-12-24)."""
import math
import time

SOLDIERS = ("uHm40", "uHm42", "uHm43")
WIRE = tuple((0, a) for a in range(0x42, 0x4A))      # fire, hang, reel, end
HANG = ((0, 0x42), (0, 0x43), (0, 0x44), (0, 0x47))  # on the wire
START = ((2, 0xB4), (2, 0xB5), (2, 0xB6))            # landing and the end of the start script: not a fight yet


def u32(s, a):
    return int(s.read("@0x%X:u32" % a) or 0)


def soldiers(s):
    """the soldiers that are awake: unit, group, ObjSet kind, act, position, gun act or None, shooting"""
    out = []
    for h in s.ok("mission", "bodies")["humans"]:
        if h["class"] not in SOLDIERS or h["asleep"]:
            continue
        u = int(h["addr"], 16)
        a, w = u32(s, u + 0x18), u32(s, u + 0x16A0)
        out.append(dict(u=u, group=h["group"], kind=u32(s, u + 0x1C) & 0xFF, act=((a >> 8) & 255, (a >> 16) & 255), pos=h["pos"],
                        gun=((u32(s, w + 0x18) >> 8) & 0xFFFF) if w else None, shoots=bool(u32(s, u + 0xCC0) & 0x400)))
    return out


def fights(h):
    """shoots (status 0x400, out of act 0 too) or makes a fighting move (act mode 2, not the landing)"""
    return h["shoots"] or (h["act"][0] == 2 and h["act"] not in START)


def descend(s, stage, stand, group, count, shoot=False):
    """warp, stand where the group wakes, follow its wire pirates (kind 0x20) and those that jump down (0x10): the first
    fire, hang and land; then one is killed on the wire (shoot), or you stand in front of each and he has to fight, without the grapple.
    Kind goes to 0 when the start is over, so a pirate is followed by his unit."""
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("notarget", "off")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 " + stage[1:])
    o0 = s.ok("mission", "odds")
    s.call("fxtwin", "census", "reset")
    s.teleport(*stand)
    t0, p, jump, held, shot = time.time(), {}, {}, {}, None

    def look():
        now = time.time() - t0
        for h in soldiers(s):
            u = h["u"]
            if h["group"] == group and h["kind"] == 0x10:
                jump.setdefault(u, dict(fought=False))
            if u not in p and not (h["group"] == group and h["kind"] == 0x20):
                if h["gun"] is not None:   # a new soldier has his for the moment until our pass takes it
                    held.setdefault(u, [now, now])[1] = now
                if u in jump:
                    jump[u].update(pos=h["pos"], fought=jump[u]["fought"] or (h["kind"] == 0 and fights(h)))
                continue
            q = p.setdefault(u, dict(gun0=h["gun"] is not None, y0=h["pos"][1], acts=[], t=[], land=None, again=0, fought=False))
            if not q["acts"] or q["acts"][-1] != h["act"]:
                q["acts"].append(h["act"])
                q["t"].append(round(now, 2))
            if h["act"] not in WIRE and q["land"] is None and any(a in HANG for a in q["acts"]):
                q["land"] = dict(t=round(now, 1), y=round(h["pos"][1]), drop=round(q["y0"] - h["pos"][1]))
            elif q["land"]:
                q["again"] += h["act"] in WIRE
                q["fought"] |= fights(h)
            q["pos"], q["gun"] = h["pos"], h["gun"]

    while time.time() - t0 < 15 and not shot:
        look()
        for u, q in p.items():
            if shoot and q["acts"][-1] in HANG and q["y0"] - q["pos"][1] > 100:
                shot = dict(u=u, y=round(q["pos"][1]), track=[])
                s.call("mission", "kill", group)
                break
        if p and len(p) >= count and all(q["land"] and time.time() - t0 > q["land"]["t"] + 3 for q in p.values()):
            break
        time.sleep(0.05)
    t1 = time.time()
    while shot and time.time() - t1 < 6:   # a dead body leaves the list: followed in memory while it is still a soldier
        u = shot["u"]
        if u32(s, u + 0x1C) >> 16 in (0x140, 0x142, 0x143):
            shot["track"].append((round(time.time() - t1, 1), round(float(s.read("@0x%X:f32" % (u + 0x34)) or 0)), (u32(s, u + 0x18) >> 8) & 0xFFFF))
        time.sleep(0.05)
    if not shoot:
        for q in list(p.values()) + list(jump.values()):   # 7 m in front of him, on the side you came from
            if not q.get("pos"):
                continue
            x, y, z = q["pos"]
            d = math.hypot(stand[0] - x, stand[2] - z) or 1.0
            s.teleport(x + (stand[0] - x) / d * 700, y + 60, z + (stand[2] - z) / d * 700)
            t1 = time.time()
            while time.time() - t1 < 15 and not q["fought"]:
                look()
                time.sleep(0.05)
    o = s.ok("mission", "odds")
    others = sum(b - a > 3 for a, b in held.values())
    qs = list(p.values())
    info = [dict(acts=["%d/%X@%s" % (a + (t,)) for a, t in zip(q["acts"], q["t"])][:10], land=q["land"]) for q in qs]
    s.check("%s: the %d wire pirate(s) of group %d wake with their guns" % (stage, count, group), len(qs) == count and all(q["gun0"] for q in qs), seen=len(qs))
    s.check("no other soldier has a grapple gun", others == 0, others=others)
    # the rope is an effect of the gun (uWp00::playAnchorEffect, index 0x40): asked for and not dropped by lpc\\fx\\twin
    rope = [e for e in s.ok("fxtwin", "census")["census"] if e["key"].startswith("uWp00|40|")]
    s.check("the rope is drawn, from the hand to the claw", rope and rope[0]["n"] >= 1 and all(e["twinned"] == 0 for e in rope), rope=[(e["n"], e["twinned"]) for e in rope])
    s.check("nobody fell for want of a gun", o.get("wire_falls") == o0.get("wire_falls"), falls=o.get("wire_falls"))
    return qs, list(jump.values()), shot, info, o
