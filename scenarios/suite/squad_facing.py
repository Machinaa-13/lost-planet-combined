"""Gait 2026-11-08 (Chris: "the NPCs looking straight while moving"): a squad member that our driver moves (brain
paused) faces the way it runs with its whole body: legs (mQuat vs velocity) and torso / gun (uHuman's aim layer,
uCharacterBase::mShootTargetPos, which only LP2's brain wrote: with it paused the gun stayed on the old point).
Real LP1 (game\\LP1s, top-down shots lp1_run_*.png): the squad runs with body, head and gun forward.
notes\\lp1-missions.md "s223 doors and NPC facing (Gait, 2026-11-08)"."""
NAME = "squad facing: a driven member's body and gun face the way it runs"
NEEDS = None
TAGS = ("lp1", "s223", "squad")
XFAIL = None

import math


def member(s, rid):
    for m in s.call("mission", "squad").get("members", []):
        if m.get("id") == rid and not m.get("vs"):
            return m
    return {}


def yaw_of(q):
    x, y, z, w = q
    return math.degrees(math.atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y)))


def wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # Runner 2026-11-28: always a fresh s223 (it used to keep whatever s223 state an earlier scenario left: after one
    # that ended past h31 the squad was spent / asleep); lib.warp makes a same-stage warp a mission start
    s.warp("lp1 223")
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    # Squad12 2026-12-02: member #3, not #2: #2's LP1 script now holds it in its (2, 0x10) idle at the lock door every frame
    # (SquadHandSignals=2) and takes it back from a door move; #3's script only says ACT 0 there
    s.ok("mission", "squad", "wake", "#3")
    s.sleep(1.0)
    m = member(s, 3)
    s.check("member #3 is there and awake", m.get("present") and m.get("awake"), m=m.get("pos"))
    if not m.get("awake"):
        return
    # Squad3 2026-11-24: member #2 spawns between the closed lock door (z -50290) and a wall 1.1 m north of it: the run
    # north was into that wall (it only passed through the stuck teleport, off by default now). Put it on the long
    # straight walkway south of the door (the player's h4..h9 tour line) and run 9 m south and back there.
    s.ok("mission", "squad", "tp", "#3", "17448", "1490", "-51200", "180")
    s.sleep(1.0)
    p0 = [17448.0, 1490.0, -51200.0]
    s.teleport(p0[0], p0[1] + 30, p0[2] + 400, settle=1.0)   # behind its run, on the same walkway
    ref = None
    want = int(str(m.get("unit", "0")), 16)
    for u in s.units("--kind", "H", "--limit", "0", "--raw"):
        if int(str(u.get("addr", "0")), 16) == want:
            ref = u["ref"]
    s.check("found its unit", ref is not None)
    if not ref:
        return
    worst_body = worst_aim = 0.0
    moving = 0
    bodies = []
    for leg, dz in ((1, -900.0), (2, 900.0)):   # run 9 m one way, then back (Squad3 2026-11-24: south first)
        goal = (p0[0], p0[1], p0[2] + dz if leg == 1 else p0[2])
        s.ok("mission", "squad", "move", "#3", "%.0f" % goal[0], "%.0f" % goal[1], "%.0f" % goal[2])
        last = None
        for t, v in s.sample(lambda: s.call("units", "--kind", "H", "--class", "uHm41", "--near", "30", "--limit", "0",
                                            "--fields", "mQuat,mShootTargetPos").get("units", []), 3.5, every=0.15):
            u = next((x for x in v if x["ref"] == ref), None)
            if not u:
                continue
            pos = u["pos"]
            if last:
                dx, dz2 = pos[0] - last[0], pos[2] - last[2]
                if math.hypot(dx, dz2) > 40:   # moving (> 2.6 m/s at 0.15 s)
                    moving += 1
                    head = math.degrees(math.atan2(dx, dz2))
                    body = yaw_of(u["fields"]["mQuat"])
                    a = u["fields"]["mShootTargetPos"]
                    aim = math.degrees(math.atan2(a[0] - pos[0], a[2] - pos[2]))
                    bodies.append(abs(wrap(body - head)))
                    worst_body = max(worst_body, abs(wrap(body - head)))
                    worst_aim = max(worst_aim, abs(wrap(aim - body)))
            last = pos
    s.number("moving_samples", moving)
    s.number("worst_body_vs_heading", worst_body, " deg")
    s.number("worst_aim_vs_body", worst_aim, " deg")
    med = sorted(bodies)[len(bodies) // 2] if bodies else 999.0
    s.number("median_body_vs_heading", med, " deg")
    s.check("it ran (both ways)", moving >= 6, moving=moving)
    s.check("legs: body yaw follows the run (median < 15 deg; the worst is the 180 turn)", med < 15, median=med, worst=worst_body)
    s.check("torso / gun: the aim point is straight ahead of the body (< 10 deg; before: the old point, up to 180)",
            worst_aim < 10, worst=worst_aim)
    st = s.call("mission", "npcaim").get("status", "")
    s.check("npcaim on and aiming driven members", "npcaim on" in st, status=st)
