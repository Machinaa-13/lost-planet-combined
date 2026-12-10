r"""VsDetail 2026-12-09 (parity s223-SQ05, m01-PF24, m01-PF11): three LP1 details of Mission 0 / 1.
  - s223 leader's gun (Chris: "looks messed up"): it hung on his LEFT wrist (LP2's uHm04 attach table 0x014D7518 is in
    LP1's joint IDs: gun 19; on LP2's skeleton 19 is the left wrist). LP1 (LP1p): his uWp01 hangs at LP1 ID 19 = his
    right weapon hand, frame = the hand's. Ours now: uHm41's table (gun 20 = right hand), lp1_squadlook.cpp
    LeaderGunJoint ([LP1Test] Lp1LeaderGunJoint). Check: parent joint 20, the gun's frame = joint 20's.
  - s104 get-off height: LP1 puts the pilot 242 cm above the VS root (board3\lp1_exit_s104b.json), LP2's get-off joint
    199; lp1_vspilot.cpp lifts him by [LP1Test] VsExitLift (43). Check: 225..260 cm.
  - s111 east dip over door 2 (uOm8300, tilted 35 deg): after you let go of the stick LP1's uVs04 stays where it stopped
    (1595 -> 1577 cm, then still); ours slid back down the tilted face ~70 cm/s. lp1_doors.cpp PushVsCylinder holds a
    standing VS (act 0) at its last x / z when that's no deeper in the face. Check: < 15 cm drift in the 1.2 s after
    release."""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vs_exit_lp1 as X  # noqa: E402

NAME = "VsDetail: the s223 leader's gun in his right hand, LP1's get-off height, no slide off s111's door 2"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "s111", "vs", "vsdetail")
XFAIL = None
HM41_TABLE = 0x014D7548
EAST = (-640, 1580, -31330, 90)


def settle_player(s, seconds=12.0):
    """Train fix 2026-12-09 (train 20261209-103551, LP2t / LP2p: "teleport ...: not available now (player)"): on a fresh
    copy the first boarding brings LP1's VS hint page 3 ("GTF-11", after LP1's delay), which holds the game until A; the
    door finds the player through the control camera, fresh only while it updates, so every teleport was refused. Wait
    out LP1's delay, close the page when it is up, and go on once the player reads 4 times in a row with no page."""
    t0 = time.time()
    calm = 0
    while time.time() - t0 < seconds:
        st = s.call("read", "lp1.hintState").get("value")
        if st == 2:
            s.call("write", "lp1.hintClose", 1)
            calm = 0
        elif st in (1, 3):
            calm = 0
        else:
            calm = calm + 1 if s.call("read", "player.pos").get("ok") else 0
            if calm >= 4:
                return True
        time.sleep(0.25)
    return False


def joint_world(s, unit, jid):
    r = s.call("vsmodel", "joints", "0x%X" % unit)
    for e in r.get("joints", []):
        if int(e[0]) == jid:
            return e[6:22]
    return None


def leader_gun(s):
    s.warp("lp1 223", fresh=True)
    X.skip_demos(s)
    s.sleep(3.0)
    seq = s.event_seq()
    ld = [m for m in s.call("mission", "squad").get("members", []) if m.get("leader")]
    s.check("s223: the leader is there", bool(ld))
    if not ld:
        return
    u = int(ld[0]["unit"], 16)
    s.sleep(1.0)
    tbl = X.rv(s, u + 0x16A8)
    gun = X.rv(s, u + 0x1688)
    pj = X.rv(s, gun + 0x28) if gun else None
    s.check("s223: leader's attach table = uHm41's (LP2 skeleton IDs)", tbl == HM41_TABLE, table=hex(tbl or 0))
    s.check("s223: leader's gun on joint 20 (right weapon hand; LP1's ID 19)", pj == 20, parent_joint=pj)
    s.call("time", "pause")
    try:
        H = joint_world(s, u, 20)
        G = joint_world(s, gun, 0) if gun else None
    finally:
        s.call("time", "resume")
    if H and G:
        d = math.sqrt(sum((H[12 + k] - G[12 + k]) ** 2 for k in range(3)))
        dot = sum(H[8 + k] * G[8 + k] for k in range(3)) / max(1e-6, math.sqrt(sum(H[8 + k] ** 2 for k in range(3))) * math.sqrt(sum(G[8 + k] ** 2 for k in range(3))))
        s.number("leader_gun_offset", d, " cm from joint 20")
        s.check("s223: the gun sits in the right hand with its frame (LP1: identity at the hand)", d < 2.0 and dot > 0.99,
                offset=round(d, 2), axis_dot=round(dot, 3))
    r = s.wait_event("lp1_log", since=seq, timeout=1, text="*weapon joints from uHm41's table*")
    s.log("    log line: %s" % bool(r.get("ok")))


def exit_height(s):
    s.warp("lp1 104")
    X.skip_demos(s)
    s.sleep(2.0)
    vb, hb = X.board(s, "uVs05", lambda u: True)
    s.check("s104: in uVs05", hb is not None)
    if not hb:
        return
    s.sleep(1.5)
    settle_player(s)
    s.write("dev.keys", 128)
    t0 = time.time()
    first = None
    released = False
    while time.time() - t0 < 3.0:
        if not released and time.time() - t0 > 0.3:
            s.write("dev.keys", 0)
            released = True
        if X.act(s, hb) == 0x322:
            p = [X.rv(s, hb + 0x30 + 4 * k, "f32") for k in range(3)]
            v = [X.rv(s, vb + 0x30 + 4 * k, "f32") for k in range(3)]
            if all(x is not None for x in p + v) and abs(p[0]) + abs(p[2]) > 1:
                first = p[1] - v[1]
                break
        time.sleep(0.01)
    s.write("dev.keys", 0)
    s.check("s104: the pilot got out", first is not None)
    if first is not None:
        s.number("exit_height", first, " cm above the VS root (LP1 242)")
        s.check("s104: pilot put 225..260 cm above the VS root at the get-off (LP1 242, LP2's joint 199)", 225 <= first <= 260,
                dy=round(first, 1))
    s.sleep(2.0)


def east_hold(s):
    s.warp("lp1 111")
    X.skip_demos(s)
    s.sleep(2.0)
    vb, hb = X.board(s, "uVs04", lambda u: True)
    s.check("s111: in uVs04", hb is not None)
    if not hb:
        return
    s.sleep(1.0)
    s.check("s111: the game runs on in the VS (hint pages closed)", settle_player(s))
    x, y, z, yaw = EAST
    for _ in range(2):
        s.teleport(x, y, z, settle=0.8)
    t0 = time.time()
    while time.time() - t0 < 8:
        c = s.call("read", "camera")
        p, t = c.get("pos"), c.get("target")
        ec = (math.degrees(math.atan2(t[0] - p[0], t[2] - p[2])) - yaw + 180) % 360 - 180
        if abs(ec) < 0.7:
            break
        s.call("write", "dev.turn", max(-150, min(150, 4 * ec)))
        time.sleep(0.03)
    s.call("write", "dev.turn", 0)
    s.sleep(0.6)
    s.teleport(x, y, z, settle=1.0)
    s.write("dev.keys", 1)
    s.sleep(2.5)
    s.write("dev.keys", 0)
    s.sleep(0.3)
    a = s.call("read", "player").get("pos")
    s.sleep(1.2)
    b = s.call("read", "player").get("pos")
    drift = math.sqrt(sum((a[k] - b[k]) ** 2 for k in range(3)))
    s.number("east_drift", drift, " cm in 1.2 s after release (LP1 ~0)")
    s.check("s111: the VS stays where it stopped on door 2 (< 15 cm in 1.2 s; before: slid ~70 cm/s)", drift < 15,
            stop=[round(v) for v in a], later=[round(v) for v in b])


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("write", "dev.turn", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    leader_gun(s)
    exit_height(s)
    east_hold(s)
