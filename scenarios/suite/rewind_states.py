r"""Rewind 2026-11-30: logical save-states restore the world in place, without a reload (notes\door.md "Rewind").

s223 (Mission 0), quarantine on, god + notarget. Each cycle: `state save c`, ~20 s of play (a fight with a spawned
Akrid and gunfire, a squad leg on foot, a ride in the stage's uVs04 and out again), then `time freeze`, `state load c`,
`state diff c` (every unit still there: position, act, life, base motion + frame equal to the save), your position
back, `time resume`, 2 s more: the game still answers, no new crash report, no stale write into a freed unit.
Cycles: REWIND_CYCLES (default 4; the validation run used 20)."""
import math
import os
import time

NAME = "state save / load in s223 after fights, a squad leg and a VS ride: same world (diff 0), no crash"
NEEDS = "lp1 223"   # the VS cycles warp to s104 (its uVs05 can be left; s223's bay VS can't)
TAGS = ("rewind",)
XFAIL = None


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def crash_files(s):
    d = os.path.join(s.call("status").get("game_dir", ""), "crash")
    try:
        return set(f for f in os.listdir(d) if f.endswith(".txt"))
    except OSError:
        return set()


def me(s):
    return s.call("read", "player")


def keys(s, k, secs, turn=0):
    s.call("write", "dev.keys", k)
    if turn:
        s.call("write", "dev.turn", turn)
    s.sleep(secs)
    s.call("write", "dev.keys", 0)
    s.call("write", "dev.turn", 0)


def press(s, k=128):
    s.call("write", "dev.keys", k)
    s.sleep(0.4)
    s.call("write", "dev.keys", 0)


def fight(s):
    s.call("spawn", "uAk0D")            # 3 m ahead
    s.call("write", "dev.fire", 1)
    keys(s, 64, 2.0, turn=30)            # back off while firing
    s.sleep(3.0)
    s.call("write", "dev.fire", 0)
    keys(s, 1, 6.0, turn=-40)
    s.sleep(8.0)


def squad_leg(s):
    keys(s, 1, 12.0, turn=15)
    keys(s, 1 | 4, 4.0)
    s.sleep(4.0)


def rv(s, addr, t="u32"):
    return s.read("@0x%X:%s" % (addr, t))


def vs_ride(s):
    """s104's uVs05 (LP1 lets you out of it; s223's bay VS can't be left): in, 5 s forward, out"""
    vs = [u for u in s.units("--class", "uVs05", "--raw")]
    t0 = time.time()
    inside = False
    if vs:
        vb, V = int(vs[0]["addr"], 16), vs[0]["pos"]
        q = [rv(s, vb + 0x40 + 4 * i, "f32") or 0.0 for i in range(4)]
        y = 2 * math.atan2(q[1], q[3])
        for _ in range(3):
            s.teleport(V[0] - math.sin(y) * 170, V[1] + 40, V[2] - math.cos(y) * 170, settle=2.0)
            press(s)
            t1 = time.time()
            while time.time() - t1 < 5 and me(s).get("class") != "uVs05":
                s.call("write", "lp1.hintClose", 1)
                s.sleep(0.3)
            if me(s).get("class") == "uVs05":
                inside = True
                break
    if inside:
        s.sleep(1.5)
        keys(s, 1, 5.0, turn=20)
        s.sleep(0.5)
        press(s)                          # get off
        t1 = time.time()
        while time.time() - t1 < 6 and me(s).get("class") != "uHm22":
            s.sleep(0.3)
        s.sleep(2.0)
    s.log("    vs ride: %s" % ("in and out" if inside and me(s).get("class") == "uHm22" else "in" if inside else "couldn't board"))
    s.sleep(max(0.0, 20 - (time.time() - t0)))
    return inside


def run(s):
    cycles = int(os.environ.get("REWIND_CYCLES", "4"))
    q = s.call("quarantine", "on")
    hooked = bool(q.get("ok") and q.get("on"))
    s.cleanups.append(lambda: s.call("quarantine", "off"))
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))
    s.cleanups.append(lambda: s.call("write", "dev.turn", 0))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.cleanups.append(lambda: s.call("state", "drop", "all"))
    skip_demos(s)
    s.sleep(3.0)   # the squad / their weapons settle on their move lines ~2 s after a stage load
    crash0 = crash_files(s)
    seen = len(q.get("hit_lines", []) or []) if hooked else 0
    passes, worst, bad, total_hits = 0, 0, [], 0
    acts = [fight, squad_leg, vs_ride]
    rides = 0
    for c in range(cycles):
        if acts[c % 3] is vs_ride and s.lp1_where()[0] != "s104":
            s.warp("lp1 104")
            skip_demos(s)
            s.sleep(3.0)
        elif acts[c % 3] is not vs_ride and s.lp1_where()[0] != "s223":
            s.warp("lp1 223")
            skip_demos(s)
            s.sleep(3.0)
        if os.path.exists(os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "STOP")):
            break
        skip_demos(s)
        if me(s).get("class") != "uHm22":     # still in a VS from the cycle before
            press(s)
            s.sleep(3.0)
        r = s.ok("state", "save", "c")
        saved_hash = r["save"]["hash"]
        p0 = s.pos()
        if acts[c % 3](s):
            rides += 1
        if me(s).get("class") != "uHm22":     # a load leaves you in a VS you boarded after the save: get out first
            press(s)
            s.sleep(3.5)
        moved = ((s.pos()[0] - p0[0]) ** 2 + (s.pos()[2] - p0[2]) ** 2) ** 0.5
        s.ok("time", "freeze")
        ld = s.call("state", "load", "c")
        d = s.call("state", "diff", "c", 8).get("diff", {})
        p1 = s.pos()
        back = ((p1[0] - p0[0]) ** 2 + (p1[1] - p0[1]) ** 2 + (p1[2] - p0[2]) ** 2) ** 0.5
        s.ok("time", "resume")
        s.sleep(2.0)
        alive = s.call("ping").get("ok", False)
        new = sorted(crash_files(s) - crash0)
        hits = []
        if hooked:
            ql = s.call("quarantine").get("hit_lines", []) or []
            hits, seen = ql[seen:], len(ql)
            total_hits += len(hits)
            for h in hits[:3]:
                s.log("       stale: " + h)
        L = ld.get("load", {})
        ok = ld.get("ok") and d.get("differ", 1) == 0 and back < 5 and alive and not new and not hits
        worst = max(worst, d.get("differ", 99))
        s.log("    cycle %2d %-9s moved %5.0f cm -> back %.1f cm; diff %s same / %s differ / %s gone; killed %s, recreated %s, "
              "replayed %s, line-changed %s; hash %s %s; %s" % (
                  c + 1, acts[c % 3].__name__, moved, back, d.get("same"), d.get("differ"), d.get("gone"),
                  L.get("killed_new"), L.get("recreated", 0), L.get("motions_replayed"), L.get("line_changed_kept", 0),
                  saved_hash, "==" if d.get("hash_now") == saved_hash else "!= " + str(d.get("hash_now")),
                  "ok" if ok else "BAD %s" % (ld.get("error") or d.get("list") or new or hits)))
        if L.get("line_changed_kept"):
            s.log("       left alone (move line changed since the save): %s" % L.get("line_changed_list"))
        if ok:
            passes += 1
        else:
            bad.append(c + 1)
        if not alive or new:
            break
    s.number("cycles", cycles)
    s.number("passes", passes)
    s.number("vs_rides", rides)
    s.check("every load put the world back (diff 0, you within 5 cm)", passes == cycles, bad=bad, worst_differ=worst)
    s.check("the game survived every load (door answers, no crash report)", s.call("ping").get("ok", False)
            and not (crash_files(s) - crash0))
    if hooked:
        s.check("no stale write into a freed unit (quarantine)", total_hits == 0, hits=total_hits)
