r"""Tough3 2026-11-25 (m01 hand grenade, notes\lp1-missions.md "Grenade throw arc and floor (Tough3)",
notes\engine\weapons.md "Hand grenade throw and blast"): on LP1 stages your grenade flies LP1's arc and blows up on
LP1's fuse (lp1_tough.cpp hkShell52 on uShell01::vfunc_52 0x00DF11A0).
Measured (s104 start, LP1h rig vs LP2x, work\scratch\tough3\*_gren_path_*.json): LP1 throws along the camera's yaw with
camera forward + 0.145 up (pitch 0 -> 8.3 deg), same speed as LP2 (shell table 80), blast 2.02 s after the body appears.
LP2 alone: 17.5 deg and 3 deg off the camera yaw, blast after 2.67 s; at 7 m a Dongo took 2 of 6 (LP1 6 of 6).
Checks: one throw at the s104 start; the hook turned LP2's velocity into camera forward + lift (length kept, yaw = the
camera's), the fuse is 60; the body's first 0.1 s rises at the expected angle; the blast (uShellA3) comes 1.8-2.3 s
after the body; a level throw passes 4.5 m at 150-200 cm over your feet (LP1 172). Then a pinned Dongo 7 m ahead,
camera level and turned onto it: at least one of 5 blasts takes life (the count is a number: the bounce varies)."""
# Tough3 2026-11-25
import math
import time

NAME = "LP1 hand-grenade arc and fuse on LP1 stages (camera forward + 0.145 up, 2.0 s), Dongo at 7 m"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "tough", "grenade", "damage")
XFAIL = None


def refill(s):
    g = s.read("@player+0x168C:u32", 0)
    if g:
        v = s.read("@0x%08X+0x20FC:u32" % g, 0)
        s.write("@0x%08X+0x20FC:u32" % g, str((v & 0xFFFF0000) | 3), unsafe=True, undo=False)


def shells(s, cls):
    return s.ok("units", "--kind", "all", "--class", cls, "--limit", "4", "--raw")["units"]


def throw(s):
    s.ok("write", "dev.fire", "2")
    s.sleep(0.12)
    s.ok("write", "dev.fire", "0")


def cam(s):
    c = s.ok("read", "camera")
    p, q = c["pos"], c["target"]
    return math.degrees(math.atan2(q[0] - p[0], q[2] - p[2])), \
        math.degrees(math.atan2(q[1] - p[1], math.hypot(q[0] - p[0], q[2] - p[2]))), p


def settle(s, field, err, tol, n=60):
    sign = None
    for k in range(n):
        e = err()
        if abs(e) < tol:
            return e
        rate = max(-150.0, min(150.0, 3.0 * e)) * (sign or 1)
        s.ok("write", field, "%.1f" % rate)
        s.sleep(0.15)
        s.ok("write", field, "0")
        if sign is None:
            sign = -1 if abs(err()) > abs(e) else 1
    return err()


def run(s):
    # Tough3 2026-11-26: leave the copy as the next scenario expects it (god / notarget off, party on); god left on
    # here made lp1_partners_rule.py's `mission die` fail in train 20261125-171609
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("mission", "tough", "pin", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.warp("lp1 104")
    st = s.call("mission", "tough", "throw")
    if not st.get("hooked"):
        s.check("[LP1Test] GrenadeThrow hook installed (uShell01::vfunc_52)", False, status=st)
        return
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.ok("party", "off")
    s.teleport(1849.3, -17447.2, 7403.8, settle=1.5)
    n0 = st.get("throws", 0)
    settle(s, "dev.turnY", lambda: -cam(s)[1], 0.5, 40)   # camera level
    start = s.pos()
    refill(s)
    throw(s)
    t0 = time.time()
    body = blast = None
    path = []
    while time.time() - t0 < 5.0:
        b = shells(s, "uShell01H")
        now = time.time() - t0
        if b:
            if body is None:
                body = now
            path.append((now, b[0]["pos"]))
        if body is not None and blast is None and shells(s, "uShellA3"):
            blast = now
            break
        s.sleep(0.01)
    st = s.call("mission", "tough", "throw")
    s.check("your throw went through the LP1 throw", st.get("throws", 0) > n0, throws=st.get("throws"), seen=st.get("seen"))
    vin, vout, f = st.get("last_in") or [0, 0, 0], st.get("last_out") or [0, 0, 0], st.get("last_cam") or [0, 0, 0]
    lin = math.sqrt(sum(x * x for x in vin)) or 1.0
    w = [f[0], f[1] + st.get("lift", 0.145), f[2]]
    want_elev = math.degrees(math.atan2(w[1], math.hypot(w[0], w[2])))
    lout = math.sqrt(sum(x * x for x in vout)) or 1.0
    elev = math.degrees(math.asin(max(-1.0, min(1.0, vout[1] / lout))))
    lp2_elev = math.degrees(math.asin(max(-1.0, min(1.0, vin[1] / lin))))
    iyaw = math.degrees(math.atan2(vin[0], vin[2]))
    tyaw = math.degrees(math.atan2(vout[0], vout[2]))
    s.number("throw_elev_deg", elev, "deg")
    s.number("lp2_elev_deg", lp2_elev, "deg")
    s.number("throw_speed", lout)
    s.check("elevation = LP1's (camera forward + 0.145 up)", abs(elev - want_elev) < 0.2, elev=round(elev, 2),
            want=round(want_elev, 2), lp2=round(lp2_elev, 2))
    s.check("speed and yaw kept (LP2's: shell speed 80, hand -> reticle point)", abs(lout - lin) < 0.01 * lin and
            abs((tyaw - iyaw + 540) % 360 - 180) < 0.2, speed_in=round(lin, 2), speed_out=round(lout, 2), yaw_in=round(iyaw, 2),
            yaw_out=round(tyaw, 2))
    s.check("fuse 60 (LP1 2.0 s; LP2 80)", abs((st.get("last_fuse_out") or 0) - 60) < 0.01, fuse_in=st.get("last_fuse_in"),
            fuse_out=st.get("last_fuse_out"))
    fuse = (blast - body) if body is not None and blast is not None else -1
    s.number("fuse_s", fuse, "s")
    s.check("blast 1.8-2.3 s after the body appears (LP1 2.02; LP2 2.67)", 1.8 <= fuse <= 2.3, fuse=round(fuse, 3))
    # the arc: height over your feet where it passes 4.5 m (LP1 at camera pitch 0: ~172 cm; LP2's own throw ~255)
    h45 = None
    for t_, p in path:
        if math.hypot(p[0] - start[0], p[2] - start[2]) >= 450:
            h45 = p[1] - start[1]
            break
    s.number("height_at_4m5_cm", h45 if h45 is not None else -1, "cm")
    s.check("level throw passes 4.5 m at 150-200 cm over your feet (LP1 172; LP2's throw ~255)",
            h45 is not None and 150 <= h45 <= 200, h45=h45, pitch=round(cam(s)[1], 1))
    # Dongo 7 m ahead (s104 group 2, woken by its zone), pinned; camera level and turned onto it
    s.teleport(-12342.8, -17250, -14985.7, settle=3.0)
    us = [u for u in s.ok("units", "--class", "uAk09", "--limit", "20", "--raw")["units"] if (u.get("life") or 0) > 0]
    if not us:
        s.check("a Dongo woke (group 2)", False)
        return
    us.sort(key=lambda u: u.get("dist", 0))
    t, tp = us[0], us[0]["pos"]
    s.ok("mission", "tough", "pin", t["addr"], tp[0], tp[1], tp[2])
    me = s.pos()
    dx, dz = me[0] - tp[0], me[2] - tp[2]
    d = math.hypot(dx, dz) or 1.0
    px, pz = tp[0] + dx / d * 700, tp[2] + dz / d * 700

    def life():
        u = [x for x in s.ok("units", "--class", "uAk09", "--limit", "20", "--raw")["units"] if x["ref"] == t["ref"]]
        return u[0].get("life") if u else None

    hits = 0
    for k in range(5):
        s.teleport(px, tp[1] + 30, pz, settle=1.2)
        yerr = lambda: ((lambda c: (math.degrees(math.atan2(tp[0] - c[2][0], tp[2] - c[2][2])) - c[0] + 540) % 360 - 180)(cam(s)))
        settle(s, "dev.turn", yerr, 1.0)
        settle(s, "dev.turnY", lambda: -cam(s)[1], 0.5, 40)
        settle(s, "dev.turn", yerr, 1.0, 10)
        refill(s)
        l0 = life()
        throw(s)
        s.sleep(3.0)
        l1 = life()
        hit = l0 is not None and (l1 is None or l1 < l0 - 1)
        hits += hit
        if l1 is None:
            break
    s.number("dongo_7m_hits", hits)   # a number only: the bounce off the Dongo varies (ours 6/7, 3/5, 2/5; LP2's throw 2/6)
    s.check("a Dongo 7 m ahead (camera level): at least one blast hit it", hits >= 1, hits=hits)
