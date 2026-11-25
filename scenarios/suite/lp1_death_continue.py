"""Continue 2026-11-25 (Play: ours respawned after 38.3 s; LP1 shows MISSION FAILED and Retry is back in ~2 s): LP1's
death -> MISSION FAILED -> Retry / Restart on LP1 stages (ui\\ui_lp1continue.cpp, notes\\lp1-missions.md "Death and
MISSION FAILED as LP1 (Continue)"). Real LP1 (game\\LP1e, work\\scratch\\continue\\run1..5): the screen 2.27-2.38 s after
the death, Retry -> control 2.1-2.3 s later at the last continue point with the checkpoint's flag snapshot (flags,
zones and groups after it are undone), no countdown, nothing moves behind the screen.
  s104: checkpoint h7 (the start) -> wake group 41 (set zone s7) + flag 13/30 -> move 30 m -> die: screen at 2.0-2.8 s,
        the game held behind it (paused, LP2 doesn't respawn you); Retry: control in < 3.5 s, at h7, alive, group 41
        asleep again, 13/30 cleared. Then Restart: the mission's first stage again, flags reset.
  s223: checkpoint h31 (fired by the door) -> 13/30 -> die at the start: Retry puts you at h31's continue point
        (407, 2197, -55358), 13/23 (set by h31) kept, 13/30 cleared."""
import math

NAME = "LP1 death: MISSION FAILED screen, Retry from the checkpoint with LP1's state rules, Restart (s104, s223)"
NEEDS = None
TAGS = ("continue",)


def flagword(s, kind):
    return int(s.ok("mission", "flags")["mission"][kind - 8], 16)


def die_and_pick(s, pick, tag):
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    r1 = s.wait("ui.lp1continue", ">=", 1, timeout=5)
    s.check("%s: death seen (phase 1 = dying)" % tag, r1.get("ok"))
    r2 = s.wait("ui.lp1continue", "==", 2, timeout=15)
    s.check("%s: MISSION FAILED screen" % tag, r2.get("ok"))
    s.sleep(3.0)
    s.check("%s: the stage holds behind the screen (paused)" % tag, s.read("ui.paused", -1) == 1, paused=s.read("ui.paused", -1))
    s.check("%s: still on the screen, no LP2 respawn" % tag, s.read("ui.lp1continue", -1) == 2 and s.read("player.mLife", -1) <= 0,
            life=s.read("player.mLife", -1))
    s.ok("write", "ui.lp1continue", pick)
    r3 = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.check("%s: back in play" % tag, r3.get("ok"))
    s.sleep(1.0)
    return s.read("ui.lp1continuescreen", -1), s.read("ui.lp1continuecontrol", -1)


def dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


def run(s):
    s.ini("LP1Test.Lp1Continue", 1)
    s.ini("Rules.BattleGauge", 0)
    # ---- s104: Retry from h7 undoes what came after it
    s.warp("lp1 104")
    cp = s.ok("mission", "status")["checkpoint"]
    s.check("s104 checkpoint h7 at the load", cp.get("valid") and cp.get("from") == "h7", cp=cp)
    s.ok("mission", "fire", "s7")
    s.ok("mission", "flag", 13, 30, 1)
    s.sleep(1.0)
    awake = s.ok("mission", "status")["groups_awake"]
    s.check("group 41 awake after s7", 41 in awake, awake=awake)
    s.teleport(-2780.4, -17449.0, 9803.5, settle=1.5)
    scr, ctl = die_and_pick(s, 1, "s104 retry")
    s.number("s104_screen_s", scr, " s")
    s.number("s104_retry_control_s", ctl, " s")
    s.check("screen 2.0-2.8 s after the death (LP1 2.27-2.38)", 2.0 <= scr <= 2.8, screen=scr)
    s.check("Retry -> control < 3.5 s (LP1 2.1-2.3)", 0 < ctl < 3.5, control=ctl)
    p = s.pos()
    s.check("at the checkpoint h7", dist(p, cp["pos"]) < 300, pos=p, cp=cp["pos"])
    s.check("alive", s.read("player.mLife", -1) > 0)
    st = s.ok("mission", "status")
    s.check("group 41 (woken after the checkpoint) asleep again", 41 not in st["groups_awake"], awake=st["groups_awake"])
    w = flagword(s, 13)
    s.check("13/30 (set after the checkpoint) cleared", not (w & 0x2), word=hex(w))
    # Restart: the mission's first stage, flags reset
    s.ok("mission", "flag", 13, 30, 1)
    die_and_pick(s, 2, "s104 restart")
    st = s.ok("mission", "status")
    s.check("Restart: s104 again, checkpoint from its start", st["stage"] == "s104" and st["checkpoint"].get("valid"), stage=st["stage"],
            cp=st["checkpoint"])
    s.check("Restart: flags reset", flagword(s, 13) & 0x2 == 0, word=hex(flagword(s, 13)))
    # ---- s223: Retry at h31's continue point, its flag kept
    s.warp("lp1 223")
    for _ in range(60):   # a fresh start plays LP1's opening cut-scenes (a death waits for them): skip as a player would
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(1.0)
    s.ok("mission", "fire", "h31")
    s.sleep(0.5)
    cp = s.ok("mission", "status")["checkpoint"]
    s.check("s223 checkpoint h31", cp.get("from") == "h31", cp=cp)
    s.ok("mission", "flag", 13, 30, 1)
    s.teleport(19497.0, 10.0, -49331.0, settle=1.5)
    scr, ctl = die_and_pick(s, 1, "s223 retry")
    s.number("s223_retry_control_s", ctl, " s")
    p = s.pos()
    s.check("at h31's continue point (407, 2197, -55358)", dist(p, [407.0, 2197.0, -55358.0]) < 300, pos=p)
    w = flagword(s, 13)
    s.check("13/23 (h31's own flag) kept, 13/30 cleared", (w & 0x100) and not (w & 0x2), word=hex(w))
