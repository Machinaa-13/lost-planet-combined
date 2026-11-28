"""VsModel2 2026-11-26 (parity s104-VI17 / s223-VI10 / m01-PF22): LP1's uVs05 / uVs04 / uVsE3 models with all their bones.
uVs05 (s104, your Mission 1 VS), uVs04 (s223 squad, s111 yours) and uVsE3 (wrecks) get LP1's models in their class
set-up (src\\lp1\\lp1_vsmodels.cpp; data lp1_vs08.py --model vs05 / vs04 / vse3). The models carry LP2's class
skeleton plus LP1's extra bones (feet, struts, pistons, arm joints), and LP2's own code / motions drive them as LP1's
do (measured in real LP1, notes\\engine\\rendering.md "VS models: LP1's extra bones"):
  - arm joints 18 / 22 follow the motion tracks LP2's vs05 / vs04 motion lists already carry (they turn while you walk);
  - uVs04's leg pistons 29/30 + 33/34 are aimed at each other after the motion (uVitalSuit::vfunc_88 0x00B672C0);
  - the feet 44..46 / 50..52 keep their bind pose under the shin (LP1: 0.00 deg in every sample).
Checks per stage: the set-up log line, the joint table (LP1 bone IDs present), then you board the VS and walk:
arm joints turn, feet stay rigid, (s111) the pistons turn, the VS moves."""
NAME = "M0/M1 VS models: LP1's vs05 / vs04 / vse3 with LP1's extra bones, driven like LP1 (walk)"
NEEDS = None
TAGS = ("lp1", "s104", "s111", "vs", "vsmodel2")
XFAIL = None

import math
import os
import re
import struct
import sys
import time


def rd(s, k):
    return s.call("read", k).get("value")


def set_up_lines(s, seq):
    out = []
    for e in s.events(seq, "lp1_log"):
        m = re.search(r"vsmodels: (uVs0[45]|uVsE3) ([0-9A-F]+) set up (with LP1's model|WITHOUT)", e.get("text", ""))
        if m:
            out.append((m.group(1), m.group(3).startswith("with")))
    return out


def joints(s, addr):
    r = s.call("vsmodel", "joints", addr)
    return {int(e[0]): dict(q=e[2:6], world=e[6:22]) for e in r.get("joints", [])}, r


def mul(a, b):
    return [sum(a[4 * i + k] * b[4 * k + j] for k in range(4)) for i in range(4) for j in range(4)]


def inv(m):
    r = [m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0]
    sc = [sum(m[4 * i + k] ** 2 for k in range(3)) or 1.0 for i in range(3)]
    for i in range(3):
        for k in range(3):
            r[4 * k + i] /= sc[i]
    t = m[12:15]
    r += [-sum(t[k] * r[4 * k + j] for k in range(3)) for j in range(3)] + [1]
    return r


def rel_angle(J0, J1, b, p):
    """rotation (deg) of bone b relative to its parent p between two samples"""
    a = mul(J0[b]["world"], inv(J0[p]["world"]))
    c = mul(J1[b]["world"], inv(J1[p]["world"]))
    tr = 0.0
    for i in range(3):
        ra, rc = a[4 * i:4 * i + 3], c[4 * i:4 * i + 3]
        na, nc = math.sqrt(sum(x * x for x in ra)) or 1, math.sqrt(sum(x * x for x in rc)) or 1
        tr += sum(x * y for x, y in zip(ra, rc)) / na / nc
    return math.degrees(math.acos(max(-1.0, min(1.0, (tr - 1) / 2))))


def quat_change(J0, J1, b):
    return max(abs(x - y) for x, y in zip(J0[b]["q"], J1[b]["q"]))


def board(s, cls):
    us = s.call("units", "list", "--kind", "V", "--class", cls).get("units", [])
    if not us:
        return None
    u = min(us, key=lambda x: math.dist(x["pos"], s.pos()))
    v = u["pos"]
    q = s.call("read", "unit:%s.mQuat" % u["ref"]).get("value") or [0, 0, 0, 1]
    yaw = 2 * math.atan2(q[1], q[3])
    for off in (170, -170, 110, 230):
        s.teleport(v[0] - off * math.sin(yaw), v[1] + 40, v[2] - off * math.cos(yaw), settle=1.5)
        s.call("write", "dev.keys", 128)
        t0 = time.time()
        try:
            while time.time() - t0 < 3 and "Vs" not in str(s.call("read", "player").get("class")):
                time.sleep(0.03)
        finally:
            s.call("write", "dev.keys", 0)
        if "Vs" in str(s.call("read", "player").get("class")):
            break
    t0 = time.time()
    while time.time() - t0 < 8 and rd(s, "player.mActNo") != 0:
        if rd(s, "lp1.hintState") == 2:
            s.call("write", "lp1.hintClose", 1)
        s.sleep(0.1)
    s.sleep(1.0)
    for _ in range(3):
        if rd(s, "lp1.hintState") == 2:
            s.call("write", "lp1.hintClose", 1)
            s.sleep(0.5)
    return s.call("read", "player").get("class")


def walk_samples(s, addr, secs=1.6, n=8):
    out = []
    s.call("write", "dev.keys", 1)
    try:
        for _ in range(n):
            s.sleep(secs / n)
            s.call("time", "pause")
            try:
                J, _ = joints(s, addr)
                out.append(J)
            finally:
                s.call("time", "resume")
    finally:
        s.call("write", "dev.keys", 0)
    return out


def swaps(s, cls):
    for c in s.call("vsmodel").get("classes", []):
        if c.get("class") == cls:
            return c.get("swaps", 0)
    return 0


def stage(s, st, cls, want_ids, pistons):
    seq = s.event_seq()
    e3, mine = swaps(s, "uVsE3"), swaps(s, cls)
    s.warp("lp1 223" if st == "104" else "lp1 104")   # a fresh load of the stage below
    s.warp("lp1 %s" % st)
    for _ in range(60):   # skip an entry cut-scene
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    lines = set_up_lines(s, seq)
    s.check("s%s: %s set up with LP1's model (lp1_vsmodels.cpp)" % (st, cls), swaps(s, cls) > mine,
            swaps=swaps(s, cls) - mine, log=lines[-6:])
    if st == "104":
        n = swaps(s, "uVsE3") - e3   # the set-up log stops after 6 per class; the door counts every swap
        s.check("s104: the two uVsE3 wrecks set up with LP1's model", n >= 2, swaps=n)
    if board(s, cls) != cls:
        s.check("s%s: boarded %s" % (st, cls), False)
        return
    J0, r = joints(s, "you")
    s.check("s%s: your %s wears LP1's model with LP1's bones" % (st, cls),
            bool(r.get("lp1_model")) and all(b in J0 for b in want_ids), joints=len(J0),
            missing=[b for b in want_ids if b not in J0])
    addr = r.get("unit")
    p0 = s.pos()
    rows = walk_samples(s, addr)
    moved = math.dist(p0, s.pos())
    s.check("s%s: the VS walks" % st, moved > 200, cm=round(moved))
    arm = max(max(quat_change(rows[0], J, 18), quat_change(rows[0], J, 22)) for J in rows)
    s.check("s%s: arm joints 18 / 22 turn with the motion (LP1: up to 0.05 quaternion)" % st, arm > 0.01, change=round(arm, 3))
    foot = max(rel_angle(rows[0], J, b, p) for J in rows for b, p in ((44, 4), (45, 4), (46, 4), (50, 9), (51, 9), (52, 9)))
    knee = max(rel_angle(rows[0], J, 4, 3) for J in rows)
    s.check("s%s: the feet stay rigid under the shin while the knee bends (LP1)" % st, foot < 0.5 and knee > 5,
            foot_deg=round(foot, 2), knee_deg=round(knee, 1))
    if pistons:
        pist = max(rel_angle(rows[0], J, b, p) for J in rows for b, p in ((29, 2), (30, 4), (33, 7), (34, 9)))
        s.check("s%s: the leg pistons 29/30 + 33/34 are aimed after the motion (LP1: up to 180 deg)" % st, pist > 5,
                deg=round(pist, 1))


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("time", "resume"))
    st = s.call("vsmodel")
    s.check("door vsmodel answers (lp1_vsmodels.cpp installed, Lp1VsModels=1)", st.get("ok") and st.get("enabled") == 1, status=st)
    stage(s, "104", "uVs05", (17, 18, 21, 22, 29, 30, 44, 45, 46, 50, 51, 52), pistons=False)
    stage(s, "111", "uVs04", (17, 18, 21, 22, 29, 30, 33, 34, 44, 45, 46, 50, 51, 52, 60, 61), pistons=True)
