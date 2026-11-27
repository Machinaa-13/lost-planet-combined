"""Gait 2026-11-08 (Chris: "doors in mission 0 - the scripting"): s223's doors in LP1's order, against real LP1
(game\\LP1s, work\\scratch\\gait\\tour_*_lp1.json, walkdoor_lp1.json; notes\\lp1-missions.md "s223 doors and NPC facing").
  1. Start: the leader runs ahead to the grapple foot (LP1 act (2, 0) -> npc_move[1] 17148 71 -48424) and waits.
  2. h2 (13/2): he grapples up and walks on (LP1 act 0x2800 -> 0x7800) to his spot above the lock (16707 1226 -50115).
  3. h3 (13/3): he goes to the door lock (17250 1487 -50100), works it, 14/0: the mode-0 door (17431 1488 -50290) rises
     5 m, with LP1's OM_8317 motor (request 12) and clunk (13). LP1: 14/0 5.0 s after 13/3 (ours was 2.0 s).
  4. 14/0 -> he runs on (act (2, 2)) and waits short of the closed glass hatch (LP1 17444 1489 -53609).
  5. h5 clears 14/0: the door shuts again (sound).
  6. A mode-1 door (8125 1857 -60641) slams down once you walk past it (LP1: you ~1.3 m past, 0.6 s, same here).
Needs the door SE banks (work\\lp1-port\\lp1_doorsfx.py) in the copy for the "played" checks."""
NAME = "s223 doors: leader works the lock, mode-0 door 14/0 + sounds, mode-1 door slams behind you"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "doors")
XFAIL = None

import math
import time


def leader(s):
    r = s.call("mission", "squad")
    for m in r.get("members", []):
        if m.get("leader") and not m.get("vs"):
            m.setdefault("pos", [0.0, 0.0, 0.0])
            return m
    return {"pos": [0.0, 0.0, 0.0]}


def door_y(s, x, z):
    for u in s.units("--kind", "O", "--class", "uOm8317", "--limit", "0"):
        if abs(u["pos"][0] - x) < 50 and abs(u["pos"][2] - z) < 50:
            return u["pos"][1], u["ref"]
    return None, None


def log_since(s, seq, text):
    return [e for e in s.events(seq, "lp1_log") if text in e.get("text", "")]


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 223", fresh=True)   # Flow4 2026-11-26: a mission start, also after a scenario that left a later checkpoint
    for _ in range(40):   # a fresh start plays LP1's opening cut-scenes: skip them as a player would
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(6.0)
    m = leader(s)
    s.check("1. the leader waits at the grapple foot (LP1 npc_move[1])", math.hypot(m["pos"][0] - 17148, m["pos"][2] + 48424) < 300,
            pos=m.get("pos"))
    seq = s.event_seq()
    s.teleport(17855, 90, -49192, settle=12.0)   # h2
    m = leader(s)
    s.check("2. after h2 he climbs and walks to his spot above the lock", math.hypot(m["pos"][0] - 16707, m["pos"][2] + 50115) < 250
            and m["pos"][1] > 1100, pos=m.get("pos"))
    y0, ref = door_y(s, 17431, -50290)
    s.check("mode-0 door closed before h3", y0 is not None and abs(y0 - 1488) < 20, y=y0)
    seq = s.event_seq()
    t0 = time.time()
    s.teleport(17064, 1473, -50021)              # h3
    f = s.wait_event("lp1_flag", since=seq, timeout=15, fkind=14, no=0, value=1)
    took = time.time() - t0
    s.number("h3_to_14_0_s", took, " s")
    s.check("3. 14/0 3.5-7 s after h3 (LP1 5.0 s: walk to the lock + hand work)", f.get("ok") and 3.5 <= took <= 7.0, took=took)
    m = leader(s)
    s.check("3. the leader is at the lock when the door opens", math.hypot(m["pos"][0] - 17250, m["pos"][2] + 50100) < 200, pos=m.get("pos"))
    s.sleep(1.5)
    s.check("3. the door rose 5 m (its joint: LP1 uOm8317 mode 0 on [6] 0x80000000)", bool(log_since(s, seq, "(mode 0) stopped at 500 cm")))
    st = s.call("mission", "doorsfx").get("status", "")
    played = log_since(s, seq, "OM_8317 request 12 played") and log_since(s, seq, "OM_8317 request 13 played")
    s.check("3. LP1's motor (12) and clunk (13) played", bool(played), status=st[:200])
    s.sleep(3.0)
    m = leader(s)
    s.check("4. the leader heads for the glass hatch (act (2, 2))", bool(log_since(s, seq, "leader act (2, 2)")), pos=m.get("pos"))
    seq = s.event_seq()
    s.teleport(17448, 1518, -52000)              # h5: 14/0 clear -> the door shuts
    s.wait_event("lp1_flag", since=seq, timeout=5, fkind=14, no=0, value=0)
    s.sleep(2.0)
    s.check("5. h5 shuts it again, with its sounds", bool(log_since(s, seq, "stopped at 0 cm: OM_8317 request 13")))
    # 6. a mode-1 door: walk past it (dev.keys W + dev.turn steering toward -x)
    yA, refA = door_y(s, 8125, -60641)
    s.check("mode-1 door A starts raised (LP1: +500 at set-up)", yA is not None and yA > 1857 + 400, y=yA)
    seq = s.event_seq()
    s.teleport(8900, 1890, -60640, settle=1.5)
    s.write("dev.turn", 0)
    t0 = time.time()
    s.write("dev.keys", 1)
    s.cleanups.append(lambda: s.write("dev.keys", 0))
    slammed_at = None
    while time.time() - t0 < 8:
        p = s.pos()
        cam = s.read("camera") or {}
        if cam.get("pos") and cam.get("target"):   # keep heading -x
            yaw = math.degrees(math.atan2(cam["target"][0] - cam["pos"][0], cam["target"][2] - cam["pos"][2]))
            err = ((-90 - yaw) + 180) % 360 - 180
            s.write("dev.turn", round(max(-200, min(200, -err * 3)), 1))
        y, _ = door_y(s, 8125, -60641)
        if y is not None and y < 1857 + 450 and slammed_at is None:
            slammed_at = p
        if p[0] < 7500:
            break
        s.sleep(0.1)
    s.write("dev.keys", 0)
    s.write("dev.turn", 0)
    s.sleep(1.5)
    yA2, _ = door_y(s, 8125, -60641)
    s.check("6. mode-1 door A slammed shut behind you", yA2 is not None and abs(yA2 - 1857) < 10, y=yA2, you_at_slam=slammed_at)
    s.check("6. it started with you just past it (LP1: x 7992, 1.3 m past)", slammed_at is not None and 7700 < slammed_at[0] < 8125,
            you_at_slam=slammed_at)
    s.check("6. its sounds played", bool(log_since(s, seq, "(mode 1) stopped at 0 cm: OM_8317 request 13 played")))
