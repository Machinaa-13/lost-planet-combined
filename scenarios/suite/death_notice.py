"""Obit 2026-11-06: the death notice says who / what killed you (ui\\ui_obit.cpp, ui\\enemy_names.cpp; notes\\engine\\
hud-flash.md "Who killed you"). Chris: "when getting killed by an enemy, even a regular one, it doesn't specify what enemy
it is". For each case your life is set to 1 next to the killer (god / notarget off, partners parked), you die, and:
  - LPC.log's "obit:" line names the killer (LP2's own death record 0x00912590 + our attacker resolve),
  - the notice (hud-tap.log "DROPPED notice" / "OBIT notice", what our toast shows) carries that name, not LP2's
    generic "Enemy Akrid" / "Enemy VS" / "Enemy Soldier",
  - a screenshot ~1.2 s after the death (the toast shows 0.6-3.6 s after the notice) -> game\\<copy>\\shots\\.
Cases (env DEATH_CASES, comma list; default all): s104 (a Dongo, uAk09), s111 (the boss uAk40 or its rock rain),
s223 (Green Eye, LP1 uAk10 on a uAk20 body), lp2 (LP2 1-3 jungle pirate), fall (s104, dropped off the map).
Needs [UI] NewHud=1 + HudDebug=1 in the copy (hud-tap.log) and lpc\\enemy_names.ini (lp1_enemy_names.py).
"""
import os
import re
import subprocess
import time

WINSHOT = r"D:\Lost Planet Combined\work\scratch\forge\winshot.ps1"   # PrintWindow: includes our ImGui HUD


def winshot(s, tag):
    """door `shot` is taken before our overlay draws (no toast in it): capture the window instead"""
    out = os.path.join(r"D:\Lost Planet Combined\game", s.copy, "shots",
                       "death_%s_%s.png" % (re.sub(r"\W+", "_", tag), time.strftime("%H%M%S")))
    subprocess.run(["powershell", "-ExecutionPolicy", "Bypass", "-File", WINSHOT, "-Copy", s.copy, "-Out", out],
                   capture_output=True, timeout=30)
    return out if os.path.exists(out) else None

NAME = "death notice names the killer (s104 Dongo, s111 boss, s223 Green Eye, LP2 1-3 pirate, a fall)"
TAGS = ("hud", "notice")
CASES = [x.strip() for x in os.environ.get("DEATH_CASES", "s104,s111,s223,lp2,fall").split(",") if x.strip()]
GENERIC = ("Enemy Akrid", "Enemy VS", "Enemy Soldier")

def kill(s, u):
    """life 0 for a unit from `units` (Fix2 2026-11-30: the old s.call("write", ..., "--unsafe") sent "--unsafe" as a
    positional argument, the door refused every write, and nothing was ever killed; door.call takes unsafe=True)"""
    s.call("write", "unit:%s.mLife" % u["ref"], "0", unsafe=True)


def _tail(path, n0):
    try:
        with open(path, "rb") as f:
            f.seek(n0)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def _size(path):
    try:
        return os.path.getsize(path)
    except OSError:
        return 0


def die(s, tag, want, setup, timeout=60.0, during=None, known_gap=None, poll=1.0):
    """setup() puts you next to the killer; life 1; wait for the death (during() each second while waiting); check the
    obit line + the notice"""
    game = os.path.join(r"D:\Lost Planet Combined\game", s.copy)
    log = os.path.join(game, "LPC.log")
    s.write("cheat.god", 0)
    s.write("cheat.notarget", 0)
    setup()
    n_log = _size(log)
    seq = s.event_seq()
    s.write("player.mLife", 1, unsafe=True, undo=False)
    t0, ev = time.time(), {}
    while time.time() - t0 < timeout:
        ev = s.wait_event("player_died", since=seq, timeout=poll)
        if ev.get("met"):
            break
        if during:
            during()
    if not ev.get("met"):
        if known_gap:   # a killer that can't kill yet: logged, not a failure of the notice
            s.log("    %s: no death in %.0f s (known gap: %s)" % (tag, timeout, known_gap))
            s.number(tag.replace(" ", "_") + "_died", 0)
            return
        s.check(tag + ": you died", False, after_s=timeout)
        return
    s.sleep(1.3)
    shot = winshot(s, tag)
    s.sleep(1.2)
    txt = _tail(log, n_log)
    obits = re.findall(r"obit: (.*?) killed by (.*?) \[(.*?)\]", txt)
    # the notice we hand LP2 / our toast (LPC.log; hud-tap.log is block-buffered): LP2's rewritten line, or ours when
    # LP2 posted none. LP2's notices are multi-line ("Killed by / <red>Enemy Akrid</red> / Battle Gauge: -500")
    notices = re.findall(r'obit: notice ".*?" -> "(.*?)"\r?\n(?=\[)', txt, re.S)
    notices += re.findall(r'obit: LP2 posted no notice for .*? ours "(.*?)"\r?\n', txt)
    plain = [" ".join(re.sub(r"<[^>]*>", "", x).split()) for x in notices]
    s.log("    %s: obit %s, notices %s, shot %s" % (tag, obits, plain, shot))
    killer = obits[-1][1] if obits else ""
    s.check(tag + ": death record names the killer", bool(re.search(want, killer)), killer=killer, want=want)
    hit = [p for p in plain if re.search(want, p)]
    s.check(tag + ": notice names it", bool(hit), notices=plain, want=want)
    s.check(tag + ": no generic label left", not any(g in p for p in hit for g in GENERIC), notices=plain)
    s.sleep(4)   # the respawn


def case_s104(s):
    s.warp("lp1 104")
    def setup():
        s.ok("spawn", "uAk09")   # a Dongo 3 m ahead
        s.sleep(1.0)
    die(s, "s104", r"Dongo", setup)


def case_s111(s):
    s.warp("lp1 111")
    def only_the_boss():
        # Fix2 2026-11-30: the hive's swarm (uAk01 Trilid from the nest pods uAk0D / uAk0E, uAk0B Sepia) targets you
        # from all over the room (notarget.py: 39 of them at once), so killing only those within 25 m once a second
        # let a Trilid kill you first in every run since the scenario was written ("Killed by Trilid": right, but not
        # the boss case). The nests go first (no new swarm), then every other Akrid on the stage, 4x a second.
        for u in s.units("--kind", "A", "--limit", "0"):
            if u["class"] not in ("uAk40",) and (u.get("life") or 0) > 0:
                kill(s, u)
    def setup():
        # Fix2 2026-11-30: (-925, 600, -28500) is not the arena: you fall to y -1730 under it, 38 m below the floor the
        # boss crawls / drops on (y ~1600-2200), so it could never reach you. The arena spot hive2_boss_lp1.py wakes it
        # from (its zone s0): its first drop lands on you ~5 s after the wake.
        s.teleport(874, 1579, -32286, settle=0.5)
        s.call("mission", "fire", "s0")             # group 6: uAk40 (already woken by the zone: harmless)
        for _ in range(8):                          # the nests' last swarm dies with them
            only_the_boss()
            s.sleep(0.25)
    die(s, "s111", r"Giant Dongo|Falling Rock", setup, timeout=150, during=only_the_boss, poll=0.25)


def case_s223(s):
    s.warp("lp1 223")
    t0 = time.time()
    while time.time() - t0 < 20:   # the fresh-start demos
        d = s.call("mission", "demo")
        if d.get("state") in ("playing", "fade out"):
            s.call("mission", "demo", "skip")
            s.sleep(2)
            continue
        if time.time() - t0 > 6:
            break
        s.sleep(0.5)
    def setup():
        s.write("player.mLife", 1, unsafe=True, undo=False)   # before h0: the lunge comes ~1 s after it
        s.ok("mission", "fire", "h0")
        s.teleport(14446, 150, -58700, settle=1.0)   # where the Green Eye's lunge lands (LPC.log: (14446, 733, -58723))
        s.ok("mission", "fire", "s0")
    die(s, "s223", r"Green Eye", setup, timeout=40,
        known_gap="the ported Green Eye's attack volumes knock you down but take no life yet (Ak10, lp1-missions.md)")


def case_lp2(s):
    s.warp("lp2 1 3")
    s.sleep(3)
    st = {"hs": [], "i": 0, "t": 0.0}
    def no_vs():
        # Fix2 2026-11-30: 1-3's pirates ride VSs (uVsEa) too; one of them shot you first in most runs ("Killed by
        # Enemy VS": LP2's own label for an unnamed VS, right, but not the case on foot), or nobody fired in 60 s.
        # Every VS but yours goes (life 0), so the killer is a pirate on foot.
        for u in s.units("--kind", "V", "--limit", "0"):
            if not u.get("you") and (u.get("life") or 0) > 0:
                kill(s, u)
    def hostile_humans():
        us = s.units("--kind", "H", "--raw", "--limit", "0")
        me = next(u for u in us if u.get("you"))
        mt = s.read("@%d:u8" % (int(me["addr"], 16) + 0xCE2), default=-1)
        return [u for u in us if not u.get("you") and (u.get("life") or 1) > 0 and
                s.read("@%d:u8" % (int(u["addr"], 16) + 0xCE2), default=-1) not in (mt, -1)]
    def next_to_pirate():
        while st["i"] < min(len(st["hs"]), 8):   # next to a pirate on ground (one 4 m off was over a drop: a fall)
            e = st["hs"][st["i"]]
            st["i"] += 1
            x, y, z = e["pos"]
            s.teleport(x + 150, y + 30, z, settle=1.0)
            if abs(s.pos()[1] - y) < 300:
                s.log("    hostile human %s %s at %s" % (e["ref"], e["class"], e["pos"]))
                st["t"] = time.time()
                return True
        return False
    def setup():
        no_vs()
        st["hs"], st["i"] = hostile_humans(), 0
        next_to_pirate()
    def during():
        no_vs()
        if time.time() - st["t"] > 20:   # this one isn't firing: the next pirate
            next_to_pirate()
    die(s, "lp2 1-3", r"Jungle Pirate", setup, timeout=90, during=during)


def case_fall(s):
    s.warp("lp1 104")
    def setup():
        x, y, z = s.pos()
        s.teleport(x, -90000, z, settle=0.0)   # off the map: LP2 has no fall damage; its kill height is ~ -1100 m
    die(s, "fall", r"a fall|A fall", setup, timeout=30)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    for c in CASES:
        {"s104": case_s104, "s111": case_s111, "s223": case_s223, "lp2": case_lp2, "fall": case_fall}[c](s)
