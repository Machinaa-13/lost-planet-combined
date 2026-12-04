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
import re
import time
import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
from _flow import skip_demos  # Flow3 2026-11-25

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
    # Flow3 2026-11-25: LP1 builds your character anew at a continue: T-ENG 1000 (ours had LP2's stage value)
    s.check("Retry: T-ENG 1000 (LP1 loadContinue: new character)", abs(s.read("player.mEnergy", -1) - 1000) < 30,
            teng=s.read("player.mEnergy", -1))
    # Restart: LP1 result 4 goes back to the first row of the mission's group (Mission 1: d70000 -> InterMission01 ->
    # s104); ours reloads the first stage, then plays the rows over it (Flow3 2026-11-25)
    s.ok("mission", "flag", 13, 30, 1)
    die_and_pick(s, 2, "s104 restart")
    demos = skip_demos(s, 60)
    s.check("Restart: LP1's d70000 plays before the mission (as LP1's flow row 4)", "d70000" in demos, demos=demos)
    w = s.wait("ui.intermission", "==", 1, timeout=20)
    s.check("Restart: then the InterMission screen for Mission 1", w.get("met"), took=w.get("elapsed_s"))
    s.ok("write", "ui.intermissiontyped", 1)
    s.sleep(0.5)
    s.ok("write", "ui.intermissionstart", 1)
    w = s.wait("ui.intermission", "==", 0, timeout=15)
    s.check("Restart: START closes it (s104 is in)", w.get("met"))
    s.sleep(1.5)   # the player reads "not in gameplay" for a moment after the unpause
    s.check("Restart: T-ENG 1000 at the mission start", abs(s.read("player.mEnergy", -1) - 1000) < 30, teng=s.read("player.mEnergy", -1))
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


# ---- Flow3 2026-11-25 (m01-FL21, Play): LP1's continue clears every unit and makes the stage's base set again; zones
# fire again (s104's h1 radio 40 after each of 6 continues, s111's radio 50 after each of 3, 10.4 s after the arrival);
# Akrid come back as their zones wake the groups again. Ours: Retry reloads the stage (Lp1MissionRestartNow), the zones
# are new (unfired), the radio done bits come from the checkpoint's flag snapshot.
def group_classes(s, g):
    """alive units of LP1 group g by class (unit +0xCD1 = the group byte, as mission status counts them)"""
    out = {}
    for u in s.units("--kind", "all", "--raw", "--limit", "0"):
        if u.get("you") or (u.get("life") is not None and u["life"] <= 0):
            continue
        if not re.match(r"^u(Ak|Hm|Vs)[0-9A-F]{2}$", u["class"]):   # enemies only (effects / parts can carry the byte)
            continue
        if s.read("@%d:u8" % (int(u["addr"], 16) + 0xCD1), default=-1) == g:
            out[u["class"]] = out.get(u["class"], 0) + 1
    return out


def watch_group(s, g, seconds=6.0, every=0.75):
    t0, samples = time.time(), []
    while time.time() - t0 < seconds:
        samples.append(group_classes(s, g))
        s.sleep(every)
    return samples


def group_rule(samples):
    """Fix2 2026-12-02: s104 group 41 is 1 uAk00 + 2 uAk0E nests, placed at the wake; the nests then make Sepias
    (uAk0B) in waves (+2 at ~1.1 s, ~3.4 s, ~6.8 s). The old check compared one count 1.5 s after the wake (5 or 6 by
    the nests' timing). Placed = classes whose count never changes after they appear; spawned = classes that grow."""
    seen = [x for x in samples if x]
    if not seen:
        return {}, set()
    classes = set(k for x in seen for k in x)
    placed = {}
    spawned = set()
    for c in classes:
        vals = [x.get(c, 0) for x in seen]
        first = next(i for i, v in enumerate(vals) if v)
        if len(set(vals[first:])) == 1:
            placed[c] = vals[first]
        elif max(vals) > vals[first]:
            spawned.add(c)
    return placed, spawned


def alive(s, g):
    return s.ok("mission", "status")["group_units"].get(str(g), {}).get("alive", 0)


def base_set(s):
    """the stage's placed objects and VSs (uOm* / uVs* in the door's per-line class count); group 0's unit count also
    holds effects and shots, which come and go"""
    import re
    txt = s.ok("units").get("units", "")
    return sum(int(n) for c, n in re.findall(r"\b(u(?:Om|Vs)[0-9A-Fa-f]+) (\d+)", txt))


def rebuild(s):
    s.warp("lp1 104")
    s.sleep(2.0)
    base = base_set(s)
    seq = s.event_seq()
    s.teleport(588.4, -18357.4 + 50, 7832.9, settle=1.0)
    e = s.wait_event("lp1_log", since=seq, timeout=8, text="*zone h1 fired*")
    s.check("s104: h1 (radio 40) fires at the first visit", e.get("ok"))
    s.ok("mission", "fire", "s7")
    placed0, spawned0 = group_rule(watch_group(s, 41))
    s.log("    group 41 at the first wake: placed %s, made by them %s" % (placed0, sorted(spawned0)))
    s.check("s104: s7 wakes group 41's placed members", bool(placed0), placed=placed0)
    g41 = alive(s, 41)
    s.ok("mission", "kill", 41)
    s.sleep(2.0)
    left = alive(s, 41)
    s.check("s104: group 41 killed before the death", left < g41, before=g41, after=left)
    for n in range(2):   # LP1: every continue (Play: radio 40 after each of 6)
        die_and_pick(s, 1, "s104 rebuild retry %d" % (n + 1))
        now = base_set(s)
        s.check("s104 retry %d: the stage's base set made again (uOm / uVs: %d, fresh load %d)" % (n + 1, now, base),
                base > 0 and now == base, now=now, base=base)
        z = [x for x in s.ok("mission", "zones")["zones"] if x["zone"] == "h1"][0]
        s.check("s104 retry %d: h1 armed again" % (n + 1), not z["fired"], zone=z)
        seq = s.event_seq()
        s.teleport(588.4, -18357.4 + 50, 7832.9, settle=1.0)
        e = s.wait_event("lp1_log", since=seq, timeout=8, text="*zone h1 fired*")
        s.check("s104 retry %d: h1 (radio 40) fires again" % (n + 1), e.get("ok"))
        s.ok("mission", "fire", "s7")
        samples = watch_group(s, 41)
        placed, spawned = group_rule(samples)
        seen = set(k for x in samples for k in x)
        # LP1: a continue makes the stage anew and the zone wakes the group's whole placed set again; its nests then
        # make their Akrid again (Fix2 2026-12-02: was `alive 1.5 s after s7 >= the first count`, 5 or 6 by timing)
        s.check("s104 retry %d: group 41's placed Akrid are all back when s7 wakes it" % (n + 1), placed == placed0,
                placed=placed, first=placed0)
        s.check("s104 retry %d: its nests make their Akrid again" % (n + 1), spawned0 <= seen, made=sorted(spawned0),
                seen=sorted(seen))
        s.ok("mission", "kill", 41)
        s.sleep(1.0)
    # s111: radio 50 after the arrival, again after a Retry
    seq = s.event_seq()
    s.warp("lp1 111")
    e = s.wait_event("lp1_log", since=seq, timeout=25, text="*radio 33:50*")
    s.check("s111: radio 50 after the arrival", e.get("ok"))
    s.sleep(2.0)
    seq = s.event_seq()
    die_and_pick(s, 1, "s111 retry")
    e = s.wait_event("lp1_log", since=seq, timeout=25, text="*radio 33:50*")
    s.check("s111 retry: radio 50 again (LP1: after each of 3 continues)", e.get("ok"))


_run_continue = run


def restart_m0(s):
    """Mission 0's Restart: LP1's group-0 rows are d22x06 -> d22x00 -> Mission00 (flow table rows 0..2); a fresh s223
    plays both itself (lp1_demo.cpp), so the restart needs no flow entry"""
    s.warp("lp1 223")
    skip_demos(s, 40)
    s.sleep(1.0)
    die_and_pick(s, 2, "s223 restart")
    demos = skip_demos(s, 40)
    s.check("s223 Restart: LP1's rows 0..1 play again (d22x06, d22x00)", demos[:2] == ["d22x06", "d22x00"], demos=demos)
    s.check("s223 Restart: no InterMission screen (Mission 0 has none)", s.read("ui.intermission", 0) == 0)
    st = s.ok("mission", "status")
    # the stage start's own continue zone h30 may already have fired (it sits on the start point)
    s.check("s223 Restart: s223 from its start", st["stage"] == "s223" and st["checkpoint"].get("from") in ("stage start", "h30"), cp=st["checkpoint"])


def run(s):   # noqa: F811  (Flow3: Continue's checks, then the stage rebuild and Mission 0's restart)
    _run_continue(s)
    rebuild(s)
    restart_m0(s)
