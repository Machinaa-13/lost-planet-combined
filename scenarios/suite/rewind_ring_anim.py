r"""Rewind 2026-11-30: time freeze / step / slow (Clock aliases), anim frame / release / replay / scrub on your character
and a squad member, and the 30 s history (`rewind on`, play, `rewind 5`: you are back where you were 5 game seconds
ago; the spawned Akrid that came later is gone). notes\door.md "Rewind"."""
import math
import time

NAME = "time freeze/step/slow, anim frame/replay/scrub, rewind 5 s from the history ring (s223)"
NEEDS = "lp1 223"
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


def pos(s, wait=5.0):
    """your position; None while there is no gameplay camera (an s223 event camera / hint for a moment)"""
    t0 = time.time()
    while True:
        p = s.call("read", "player")
        if p.get("available") and p.get("pos"):
            return p["pos"]
        if time.time() - t0 > wait:
            return None
        time.sleep(0.1)


def layer0(s, ref):
    r = s.call("anim", ref)
    L = [l for l in (r.get("layers") or []) if l.get("layer") == 0]
    return L[0] if L else {}


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("write", "dev.turn", 0))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.cleanups.append(lambda: s.call("time", "scale", 1))
    s.cleanups.append(lambda: s.call("rewind", "off"))
    s.cleanups.append(lambda: s.call("anim", "you", "release"))
    skip_demos(s)
    s.sleep(1.5)

    # 1. time aliases
    s.ok("time", "freeze")
    s.sleep(0.2)
    f0 = s.read("time.updates")
    s.sleep(0.5)
    f1 = s.read("time.updates")
    s.ok("time", "step", 3)
    f2 = s.read("time.updates")
    s.ok("time", "unfreeze")
    s.ok("time", "slow", 0.5)
    sc = s.read("time.scale")
    s.ok("time", "slow", 1)
    s.check("time freeze holds the game, step 3 runs 3 updates, slow sets the scale",
            f1 == f0 and f2 - f1 == 3 and abs(sc - 0.5) < 1e-3, frozen=(f0, f1), stepped=f2 - f1, scale=sc)

    # 2. anim on you: hold frame 5, release, replay from 0
    L = layer0(s, "you")
    s.check("anim you: layer 0 has a motion", bool(L.get("motion")), layer=L)
    s.ok("anim", "you", "frame", 5)
    s.wait("time.updates", ">=", s.read("time.updates") + 15)
    held = layer0(s, "you")
    s.ok("anim", "you", "release")
    s.check("anim frame 5: held at 5 for 15 updates", abs(held.get("frame", -1) - 5) < 0.01 and held.get("held"), layer=held)
    r = s.ok("anim", "you", "replay")
    fr = [l for l in r.get("layers", []) if l.get("layer") == 0]
    s.check("anim replay: the motion starts again from frame 0", bool(fr) and fr[0]["frame"] < 1.0, layer=fr[:1])

    # scrub a squad member (uHm27) 0 -> 12 at 0.5 frames per update
    sq = [u for u in s.units("--class", "uHm27", "--raw")]
    if sq:
        ref = sq[0]["ref"]
        t0 = time.time()
        r = s.call("anim", ref, "scrub", 0, 12, 0.5)
        dt = time.time() - t0
        L = layer0(s, ref)
        s.check("anim scrub 0 -> 12 on %s: done in ~24 updates, ends at 12" % ref,
                r.get("ok") and 0.4 < dt < 6 and abs(L.get("frame", 99) - 12) < 1.5 and not L.get("held"),
                seconds=round(dt, 2), layer=L, err=r.get("error"))
    else:
        s.check("a squad member to scrub", False)

    # 3. history: rewind 5 s
    s.ok("rewind", "on")
    s.sleep(2.0)
    samples = []
    s.call("write", "dev.keys", 1)
    s.call("write", "dev.turn", 25)
    t0 = time.time()
    spawned = False
    while time.time() - t0 < 9:
        p = pos(s, 0)
        if p:
            samples.append((time.time(), p))
        if not spawned and time.time() - t0 > 6:
            s.call("spawn", "uAk0D")
            spawned = True
        s.sleep(0.2)
    s.call("write", "dev.keys", 0)
    s.call("write", "dev.turn", 0)
    st = s.call("rewind", "status")
    s.check("history holds the last seconds", st.get("seconds", 0) >= 8, status=st)
    akrid_before = len(s.units("--class", "uAk0D", "--raw"))
    t_end = time.time()
    s.ok("time", "freeze")
    r = s.call("rewind", 5)
    rw = r.get("rewind", {})
    got = rw.get("rewound_s", 0)
    want_t = t_end - got
    best = min(samples, key=lambda x: abs(x[0] - want_t))
    p = pos(s) or [1e9, 1e9, 1e9]
    err = math.sqrt(sum((p[i] - best[1][i]) ** 2 for i in range(3)))
    s.ok("time", "unfreeze")
    s.sleep(1.0)
    akrid_after = len(s.units("--class", "uAk0D", "--raw"))
    s.check("rewind 5: back ~5 game seconds, you where you were then (within 1.5 m, sampled every 0.2 s)",
            r.get("ok") and 4.5 < got < 5.5 and err < 150, rewound=got, err_cm=round(err), answer=rw or r.get("error"))
    s.check("rewind 5: the Akrid spawned 3 s ago is gone", akrid_before >= 1 and akrid_after < akrid_before,
            before=akrid_before, after=akrid_after)
    s.check("the game runs on after the rewind", s.call("ping").get("ok") and s.read("time.paused") == 0)
    s.number("ring_cost_ms_avg", st.get("cost_ms_avg", 0), "ms")
    s.number("ring_units", st.get("units_last", 0))
