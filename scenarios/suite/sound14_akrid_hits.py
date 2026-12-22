r"""Sound14 2026-12-22 (parity m01-AU10, s111-AU04): LP1's hit sounds on Akrid that ours never played. You shoot each one
with the MG; the engine's sound requests (door events cue_se) at the hits must be LP1's for that class (AK_COMMON_00):
  uAk00 (big mound Akrid) 2 on armour, else 4 + 0 / 4 + 10  (LP1 0x00726EC0)
  uAk0E nest 10                                             (LP1 0x0076E2C0)
  uAk40 (hive boss) 0 / 13, glowing plate 5 + AK_1500 0x5A  (LP1 0x0079D8B0)
  uAk10 (Green Eye) weak point 5 + 0, else 2                (LP1 0x007741C0)
Nobody listens; this proves which request plays (at most one event a second per request). Code: lp1_aksound.cpp ([LP1Test] AkridCodeSe)."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NAME = "audio: MG hits on Akrid ask for LP1's hit sounds (uAk00, nest, hive boss, Green Eye)"
NEEDS = None
TAGS = ("audio", "sound", "lp1", "akrid", "boss", "sound14")
XFAIL = None


def go(s, x, y, z):
    """teleport; just after a warp you may not be there yet: try for 20 s"""
    for _ in range(40):
        if s.call("teleport", x, y, z).get("ok"):
            return
        s.sleep(0.5)
    s.ok("teleport", x, y, z)


def cues(s, seq):
    ev = s.call("events", "since", str(seq), "--kind", "cue_se", "--limit", "8000").get("events", [])
    return [(e.get("path", "").split("\\")[-1], e.get("request"), e.get("pos")) for e in ev]


def first(s, cls, near=None):
    us = [u for u in (s.units("--class", cls, "--raw") or []) if (u.get("life") or 0) > 0]
    if near:
        us.sort(key=lambda u: math.dist(u["pos"], near))
    return us[0] if us else None


def shoot_at(s, cls, up, away, near=None, bursts=6, hangs=False):
    """stand `away` cm from the unit, aim at its root + up, fire short bursts; returns the sound requests.
    hangs: a nest hangs from rock: hover along its own up axis, or the rock is in the way"""
    u = first(s, cls, near)
    if not u:
        return None, []
    s.call("give", "mg")
    p, me = u["pos"], s.pos()
    d = math.hypot(me[0] - p[0], me[2] - p[2]) or 1.0
    s.ok("fly", "on")   # hover: no floor needed at the spot
    ax = [0.0, 1.0, 0.0]
    if hangs:
        q = [s.read("@%s+0x%X:f32" % (u["addr"], 0x40 + 4 * i)) for i in range(4)]
        ax = [2 * (q[0] * q[1] - q[3] * q[2]), 1 - 2 * (q[0] ** 2 + q[2] ** 2), 2 * (q[1] * q[2] + q[3] * q[0])]
        s.ok("teleport", p[0] + ax[0] * away + 150, p[1] + ax[1] * away, p[2] + ax[2] * away)
    else:
        s.ok("teleport", p[0] + (me[0] - p[0]) / d * away, p[1] + up + 100, p[2] + (me[2] - p[2]) / d * away)
    s.sleep(1.0)
    err, seq = None, s.event_seq()
    for _ in range(bursts):
        v = first(s, cls, p)
        if not v:
            break
        q = v["pos"]
        err = _aim.aim(s, [q[i] + ax[i] * up for i in range(3)], tol=1.0, timeout=4.0)
        _aim.shoot(s, 0.5)
        s.sleep(0.3)
    v = first(s, cls, p)
    s.log("    %s life %s -> %s, camera error %s" % (cls, u.get("life"), v and v.get("life"), err))
    s.call("fly", "off")
    return u, cues(s, seq)


def judge(s, what, u, c, sets, own=()):
    """sets: the AK_COMMON_00 requests LP1 may ask for this class's hits; at least one must come while you shoot"""
    s.check("%s there" % what, u is not None)
    if not u:
        return
    r = [q for b, q, _ in c if b == "AK_COMMON_00"]
    n = {q: r.count(q) for q in sorted(set(r))}
    s.number("%s_requests" % what.replace(" ", "_"), str(n))
    s.check("%s: hits ask for LP1's sounds %s" % (what, sorted(sets)), any(q in sets for q in r), got=n,
            own=[(b, q) for b, q, _ in c if b in own][:8])


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.party(False)
    s.cleanups.append(lambda: s.call("fly", "off"))
    for f in (("write", "dev.fire", 0), ("cheat", "notarget", "off"), ("cheat", "god", "off")):
        s.cleanups.append(lambda f=f: s.call(*f))
    s.cleanups.append(lambda: s.party(True))

    s.warp("lp1 104", fresh=True)
    s.call("cheat", "notarget", "off")   # the big Akrid leaves its mound only for a target
    go(s, -6168, -17900, 2125)
    s.ok("mission", "fire", "s7")        # group 41: the mound uAk00, two uAk0E nests
    s.sleep(8.0)
    judge(s, "uAk00", *shoot_at(s, "uAk00", 250, 1200), sets={0, 2, 4, 10})
    s.call("cheat", "notarget", "on")
    judge(s, "nest uAk0E", *shoot_at(s, "uAk0E", 40, 700, near=(-7149, -16607, 6283), bursts=3, hangs=True), sets={10})

    s.warp("lp1 111", fresh=True)
    s.teleport(874, 1579, -32286, settle=0.5)      # wakes the hive boss
    s.sleep(12.0)
    judge(s, "hive boss", *shoot_at(s, "uAk40", 300, 1500), sets={0, 13, 5}, own=("AK_1500",))

    s.warp("lp1 223", fresh=True)
    for _ in range(16):
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    go(s, 12476.8, 102.1, -54292.2)
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    for _ in range(12):
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    judge(s, "Green Eye", *shoot_at(s, "uAk20", 500, 1800, near=s.pos()), sets={0, 2, 5})
