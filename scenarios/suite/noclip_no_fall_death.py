"""Hover 2026-11-08 (Chris: "remove the timer when noclipping - if you're in the air for a certain amount of time it
kills you"). While dev fly is on, LP2's fall death never fires; fly off, LP2's own fall death still works.

LP2's airborne kill (notes\\engine\\units-and-characters.md "Falling and the abyss death"): cJump (uCharacterBase
+0x17BC) counts frames at the -200 fall-speed cap (+0x24) and frames there without the height changing (+0x28);
either > 300 (10 s) sets mInsuranceAbyss (+0x32) and uCharacterBase::checkAbyss 0x009BB350 starts the death. Fly
held you still in the air, so you died ~13 s after `fly on`. Fix: dev.cpp holds the timers / speed at 0 while flying
and the check answers "no" for the flying character (and for yours with god mode on).

Per stage (env NOFALL_STAGES, ';' list of warp targets, default "lp1 104;lp2 1 1"; NOFALL_HOLD seconds high up,
default 120 = Chris's 2 minutes; NOFALL_UNDER seconds under the floor, default 30):
  1. fly on, 50 m above the start, NOFALL_HOLD s: alive, no death event, cJump timers stay 0
  2. 30 m under the start (below the map floor), NOFALL_UNDER s: alive
  3. back 3 m above the start, fly off: lands (cJump state 1), alive 12 s later
  4. fly on, 20 m up, fly off in the air: falls, lands, alive
  5. god mode on, fly off, into the void 100 m under the start: alive and not half-dead (no abyss death flags), then
     fly back, god off
  6. fly off, into the void 100 m under the start (= falling off the map): LP2's own death within 25 s
"""
import os
import time

NAME = "noclip: no fall death while flying (s104, LP2 1-1); LP2's own fall death without fly"
TAGS = ("dev", "fly")

STAGES = [x.strip() for x in os.environ.get("NOFALL_STAGES", "lp1 104;lp2 1 1").split(";") if x.strip()]
HOLD = float(os.environ.get("NOFALL_HOLD", "120"))
UNDER = float(os.environ.get("NOFALL_UNDER", "30"))

J = 0x17BC  # uCharacterBase::mJump (cJump)
FIELDS = {"rno": "+0x%X:i32" % (J + 4), "spd": "+0x%X:f32" % (J + 8), "fallCont": "+0x%X:f32" % (J + 0x24),
          "noMove": "+0x%X:f32" % (J + 0x28), "abyss": "+0x%X:u8" % (J + 0x32)}


def jump(s):
    out = {k: s.read("@player" + v, default=-1) for k, v in FIELDS.items()}
    out["life"] = s.read("player.mLife", default=-1)
    return out


def hold(s, label, seconds, every=2.0):
    """sample cJump / life for `seconds`; (worst sample dict, deaths seen)"""
    seq = s.event_seq()
    worst = {"life_min": 1e9, "fallCont_max": 0.0, "noMove_max": 0.0, "abyss_max": 0, "samples": 0}
    t0 = time.time()
    while time.time() - t0 < seconds:
        j = jump(s)
        if j["life"] != -1:
            worst["life_min"] = min(worst["life_min"], j["life"])
            worst["fallCont_max"] = max(worst["fallCont_max"], j["fallCont"])
            worst["noMove_max"] = max(worst["noMove_max"], j["noMove"])
            worst["abyss_max"] = max(worst["abyss_max"], j["abyss"])
            worst["samples"] += 1
        time.sleep(every)
    deaths = len(s.events(seq, "player_died"))
    s.log("    %s: %s, deaths %d" % (label, worst, deaths))
    return worst, deaths


def landed(s, seconds=12.0):
    """after fly off: (cJump state at the end, life at the end, deaths)"""
    seq = s.event_seq()
    t0 = time.time()
    rno = -1
    while time.time() - t0 < seconds:
        rno = s.read("@player" + FIELDS["rno"], default=-1)
        time.sleep(1.0)
    return rno, s.read("player.mLife", default=-1), len(s.events(seq, "player_died"))


def stage(s, where):
    tag = where.replace(" ", "")
    s.warp(where)
    s.ok("write", "cheat.god", "0")
    s.ok("fly", "off")
    time.sleep(1.0)
    x, y, z = s.pos()
    s.log("    %s start (%.0f, %.0f, %.0f)" % (where, x, y, z))

    # 1. high above
    s.ok("fly", "on")
    s.teleport(x, y + 5000, z)
    w, d = hold(s, "high", HOLD)
    s.check("%s: %0.0f s 50 m up with fly: alive" % (tag, HOLD), w["life_min"] > 0 and d == 0 and w["samples"] > 0,
            life_min=w["life_min"], deaths=d)
    s.check("%s: fall timers held at 0 while flying" % tag,
            w["fallCont_max"] < 30 and w["noMove_max"] < 30 and w["abyss_max"] == 0,
            fallCont_max=w["fallCont_max"], noMove_max=w["noMove_max"], abyss=w["abyss_max"], want="< 30 (300 kills)")
    s.number("%s_high_s" % tag, HOLD, " s")

    # 2. under the map floor
    s.teleport(x, y - 3000, z)
    w, d = hold(s, "under", UNDER)
    s.check("%s: %0.0f s 30 m under the floor with fly: alive" % (tag, UNDER), w["life_min"] > 0 and d == 0,
            life_min=w["life_min"], deaths=d)

    # 3. back to the start, fly off: an ordinary landing
    s.teleport(x, y + 300, z)
    s.ok("fly", "off")
    rno, life, d = landed(s)
    s.check("%s: fly off 3 m above the start: landed, alive" % tag, rno == 1 and life > 0 and d == 0,
            state=rno, life=life, deaths=d, want="state 1 (on the ground)")

    # 4. fly off in the air (20 m)
    s.ok("fly", "on")
    s.teleport(x, y + 2000, z)
    time.sleep(3.0)
    s.ok("fly", "off")
    rno, life, d = landed(s)
    s.check("%s: fly off 20 m up: falls, lands, alive" % tag, rno == 1 and life > 0 and d == 0,
            state=rno, life=life, deaths=d)

    # 5. god mode: falling off the map keeps you alive, and not half-dead
    seq = s.event_seq()
    s.ok("write", "cheat.god", "1")
    s.teleport(x, y - 10000, z)
    time.sleep(20.0)
    flags = s.read("@player+0xD7C:u32", default=0)  # uCharacter::mUCharFlag0; the abyss death sets 0x8004
    life = s.read("player.mLife", default=-1)
    act = s.read("player.mActMode", default=-1)
    d = len(s.events(seq, "player_died"))
    s.check("%s: god mode, 20 s falling off the map: alive, no abyss death flags" % tag,
            life > 0 and d == 0 and act != 4 and not (flags & 0x8004),
            life=life, act=act, deaths=d, flags="0x%08X" % flags)
    s.ok("fly", "on")
    s.teleport(x, y + 300, z)
    s.ok("fly", "off")
    s.ok("write", "cheat.god", "0")
    rno, life, d = landed(s, 8.0)
    s.check("%s: fly back + god off: landed, alive" % tag, rno == 1 and life > 0 and d == 0, state=rno, life=life)

    # 6. no fly, no god: falling off the map still kills (LP2's own death)
    seq = s.event_seq()
    t0 = time.time()
    s.teleport(x, y - 10000, z)
    r = s.wait_event("player_died", since=seq, timeout=25)
    took = time.time() - t0
    s.check("%s: without fly, falling off the map kills (LP2's own death)" % tag, r.get("ok"), took=round(took, 1),
            want="player_died within 25 s (~13 s: 10 s at the fall-speed cap)")
    s.number("%s_plain_death_s" % tag, took, " s")
    if where.startswith("lp1"):
        s.call("mission", "restart")
        time.sleep(6.0)


def run(s):
    s.cleanups.append(lambda: s.call("fly", "off"))
    s.cleanups.append(lambda: s.call("write", "cheat.god", "0"))
    for where in STAGES:
        stage(s, where)
