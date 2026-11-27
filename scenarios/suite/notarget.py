"""Ghost 2026-11-06: `cheat notarget` (dev\\cheats.cpp; notes\\door.md "Cheats through the door"). With it on, enemies
stand next to you for HOLD seconds and you take no damage and no hit reaction, and no enemy has you as its target
(uCharacterBase::mpTarget +0x1194); off again, they target / hit you within OFF_MAX seconds.

Stages (env NOTARGET_STAGES, comma list; default all): s104 (LP1 Akrid pack, group 5: uAk0B / uAk0E), s111 (LP1 boss
uAk40, group 6), s223 (LP1 Green Eye uAk10, group 10's lunge, zones h0 + s0, you in its path: attack volumes skipped while on),
lp2 (LP2 1-3: pirate humans uHmA0-A2 and their VS; 1-1 has no hostile humans). NOTARGET_HOLD = seconds with notarget on (default 60). Partners are parked (party off),
god mode stays off: life is the damage measure.
"""
import os
import re
import time

NAME = "notarget: enemies don't target / hurt you (s104, s111, s223, LP2 1-3), off = they do again"
TAGS = ("cheat", "ai")

HOLD = float(os.environ.get("NOTARGET_HOLD", "60"))
OFF_MAX = 40.0
STAGES = [x.strip() for x in os.environ.get("NOTARGET_STAGES", "s104,s111,s223,lp2").split(",") if x.strip()]


def _addr(v):
    if isinstance(v, list):
        v = v[0] if v else None
    if not v:
        return 0
    m = re.match(r"0x([0-9A-Fa-f]+)", str(v))
    return int(m.group(1), 16) if m else 0


def look(s, radius):
    """(my life, my act mode, enemies within radius, enemies whose mpTarget[0] is you, my address)"""
    r = s.call("units", "--kind", "AHV", "--near", str(radius), "--fields", "mpTarget", "--raw", "--limit", "60")
    us = r.get("units", []) if r.get("ok") else []   # none during a cut-scene (no character to measure from)
    me = next((u for u in us if u.get("you")), None)
    mine = _addr(me.get("addr")) if me else 0
    near = [u for u in us if not u.get("you") and u.get("class") not in ("uHm27",) and (u.get("life") or 0) > 0]
    tgt = [u for u in near if mine and _addr((u.get("fields") or {}).get("mpTarget")) == mine]
    life = s.read("player.mLife", default=-1)
    act = s.read("player.mActMode", default=-1)
    return life, act, near, tgt, mine


def phase(s, label, seconds, radius, stop_when_hit=False):
    """sample for `seconds`; returns dict(life0, life_min, hit_reactions, near_max, targeting_max, t_first)"""
    r = {"life0": None, "life_min": 1e9, "hits": 0, "near_max": 0, "tgt_max": 0, "t_first": None, "classes": set(),
         "samples": 0, "tgt_samples": 0, "tgt_who": {}}
    t0 = time.time()
    while time.time() - t0 < seconds:
        life, act, near, tgt, mine = look(s, radius)
        if not mine:          # a cut-scene: nothing to measure
            time.sleep(0.5)
            continue
        if r["life0"] is None:
            r["life0"] = life
        r["life_min"] = min(r["life_min"], life)
        if act == 3:
            r["hits"] += 1
        r["near_max"] = max(r["near_max"], len(near))
        r["tgt_max"] = max(r["tgt_max"], len(tgt))
        r["samples"] += 1
        if tgt:
            r["tgt_samples"] += 1
            for u in tgt:
                k = "%s %s@%.0fs" % (u["ref"], u["class"], time.time() - t0)
                r["tgt_who"][u["ref"] + " " + u["class"]] = r["tgt_who"].get(u["ref"] + " " + u["class"], 0) + 1
        r["classes"].update(u["class"] for u in near)
        hurt = (r["life0"] is not None and life < r["life0"]) or act == 3 or tgt
        if hurt and r["t_first"] is None:
            r["t_first"] = time.time() - t0
        if stop_when_hit and hurt and (life < r["life0"] or act == 3 or time.time() - t0 > 5):
            break
        if life <= 0:
            break
        time.sleep(0.5)
    r["classes"] = ",".join(sorted(r["classes"]))
    s.log("    %s: %s" % (label, r))
    return r


def on_off(s, tag, radius, setup_off=None):
    s.write("cheat.notarget", 1)
    hits0 = s.read("cheat.notargetHits", default=0)
    s.sleep(1.0)   # targets enemies had before are cleared on the 10th camera update after the switch
    on = phase(s, tag + " on", HOLD, radius)
    hits = s.read("cheat.notargetHits", default=0) - hits0
    s.number(tag + "_filtered", hits)
    s.check(tag + ": enemies near you with notarget on", on["near_max"] > 0, near=on["near_max"], classes=on["classes"])
    s.check(tag + ": no damage, no hit reaction for %.0f s" % HOLD,
            on["life_min"] >= on["life0"] and on["hits"] == 0, life0=on["life0"], life_min=on["life_min"], hits=on["hits"])
    s.check(tag + ": nobody targets you", on["tgt_max"] == 0, targeting=on["tgt_max"])
    s.write("cheat.notarget", 0)
    if setup_off:
        setup_off()
    off = phase(s, tag + " off", OFF_MAX, radius, stop_when_hit=True)
    s.check(tag + ": off -> they target / hit you again", off["t_first"] is not None,
            after_s=off["t_first"], targeting=off["tgt_max"], life=off["life_min"], hits=off["hits"])
    if off["t_first"] is not None:
        s.number(tag + "_off_first_s", off["t_first"], " s")
    return on, off


def fresh(s, where):
    s.write("cheat.notarget", 0)
    s.warp(where)
    s.party(False)


def stage_s104(s):
    fresh(s, "lp1 104")
    s.teleport(-11000, -18250, 500, settle=1.0)
    s.ok("mission", "fire", "s4")       # group 5: the uAk0B / uAk0E pack around you
    on_off(s, "s104", 25)


def boss(s):
    us = s.units("--class", "uAk40", "--limit", "2", "--dead")
    return us[0] if us else None


def stage_s111(s):
    fresh(s, "lp1 111")
    s.teleport(-925, 600, -28500, settle=3.0)   # the hive floor under the boss's ceiling
    s.ok("mission", "fire", "s0")       # group 6: uAk40 (crawls on the ceiling; lp1_boss.cpp drops it every 12 s)
    s.sleep(2)
    b = boss(s)
    s.check("s111: uAk40 there", b is not None)
    if not b:
        return
    s.log("    uAk40 at %s, %.0f m from you" % (b["pos"], b.get("dist", -1)))
    on_off(s, "s111", 70)


def lunge(s):
    """h0 (flag 13/12), stand in the lunge's path (LP1: x 14446, z -60605 -> -57639, facing +z), s0 wakes group 10"""
    s.ok("mission", "fire", "h0")
    s.teleport(14446, 150, -56900, settle=1.5)
    s.ok("mission", "fire", "s0")


def stage_s223(s):
    fresh(s, "lp1 223")
    t0 = time.time()
    while time.time() - t0 < 20:   # the fresh-start demos d22x06 / d22x00 (a warp or zone during them is unsafe)
        d = s.call("mission", "demo")
        if d.get("state") in ("playing", "fade out"):
            s.call("mission", "demo", "skip")
            s.sleep(2)
            continue
        if time.time() - t0 > 6:
            break
        s.sleep(0.5)
    log = os.path.join(r"D:\Lost Planet Combined\game", s.copy, "LPC.log")
    n0 = os.path.getsize(log)
    s.write("cheat.notarget", 1)
    lunge(s)
    on = phase(s, "s223 on", 15, 60)
    with open(log, "rb") as f:
        f.seek(n0)
        txt = f.read().decode("utf-8", "replace")
    skipped = len(re.findall(r"ak10 #\d+: attack .*skipped \(cheat notarget\)", txt))
    spawned = len(re.findall(r"ak10 #\d+: attack .*LP2 shell", txt))
    s.check("s223: Green Eye attacks skipped with notarget on", skipped > 0 and spawned == 0, skipped=skipped, spawned=spawned)
    s.check("s223: no damage, no hit reaction", on["life_min"] >= on["life0"] and on["hits"] == 0,
            life0=on["life0"], life_min=on["life_min"], hits=on["hits"])
    # off: the stage again from its checkpoint, h0 again
    s.write("cheat.notarget", 0)
    for _ in range(20):
        d = s.call("mission", "demo")
        if d.get("state") not in ("playing", "fade out"):
            break
        s.call("mission", "demo", "skip")
        s.sleep(2)
    # Flow4 2026-11-26: a fresh s223, not `mission restart`: the lunge spot lies in h29, whose checkpoint is then taken
    # after group 10's wake, and a continue doesn't make a group again that was awake at its checkpoint (LP1's restored
    # enemy-set bits; mission.cpp ContinueSpentGroups)
    s.warp("lp1 223", fresh=True)
    t0 = time.time()
    while time.time() - t0 < 20:   # the fresh-start demos again
        d = s.call("mission", "demo")
        if d.get("state") in ("playing", "fade out"):
            s.call("mission", "demo", "skip")
            s.sleep(2)
            continue
        if time.time() - t0 > 6:
            break
        s.sleep(0.5)
    n1 = os.path.getsize(log)
    lunge(s)
    off = phase(s, "s223 off", 15, 60)
    with open(log, "rb") as f:
        f.seek(n1)
        txt = f.read().decode("utf-8", "replace")
    spawned = len(re.findall(r"ak10 #\d+: attack .*LP2 shell", txt))
    s.check("s223: off -> the Green Eye's attacks spawn again", spawned > 0, spawned=spawned, hits=off["hits"])
    for _ in range(20):
        d = s.call("mission", "demo")
        if d.get("state") not in ("playing", "fade out"):
            break
        s.call("mission", "demo", "skip")
        s.sleep(2)


def team(s, addr):
    return s.read("@%d:u8" % (int(addr, 16) + 0xCE2), default=-1)   # uCharacter +0xCE2 team (1 = the players')


def stage_lp2(s):
    # LP2 1-1 has no hostile humans (its uHmDa are team 1, on your side); 1-3 has the jungle pirates uHmA0 / A1 / A2
    # (team 2) and their VS (uVsEa, uVs21, uVsE9)
    fresh(s, "lp2 1 3")
    s.sleep(3)
    us = s.units("--kind", "HV", "--raw", "--limit", "0")
    me = next(u for u in us if u.get("you"))
    mt = team(s, me["addr"])
    hs = [u for u in us if not u.get("you") and u["k"] == "H" and team(s, u["addr"]) not in (mt, -1)]
    s.check("lp2 1-3: hostile humans there", bool(hs), classes=",".join(sorted({u["class"] for u in hs})))
    if not hs:
        return
    e = hs[0]
    x, y, z = e["pos"]
    s.log("    nearest hostile human %s %s at %s (%.0f m)" % (e["ref"], e["class"], e["pos"], e.get("dist", -1)))
    s.teleport(x + 500, y + 50, z, settle=1.0)
    on_off(s, "lp2", 30)


def run(s):
    s.cleanups.append(lambda: s.party(True))
    for st in STAGES:
        {"s104": stage_s104, "s111": stage_s111, "s223": stage_s223, "lp2": stage_lp2}[st](s)
