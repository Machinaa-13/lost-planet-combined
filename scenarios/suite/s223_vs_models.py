"""VsModel 2026-11-25 (parity s223-SQ02 / s223-VI10): LP1's VS models on LP1 stages.
Both uVs00 of s223 get LP1's own model in their set-up (lp1_squadlook.cpp; data: lp1_vs08.py and
lp1_vs08.py --model vs00): the squad's uVs08 stand-in LP1's vs08, your bay uVs00 LP1's vs00 (with the open cockpit). The
models are in LP2 vs00's rigid layout, so the whole model draws (the 4-weight human layout drew nothing). Checks: both
set-ups logged with LP1's model, the live model pointers, then you board the bay VS (Board's LP1 entry) and walk it:
the model stays LP1's and the VS moves (LP2's vs00 motions drive LP1's mesh). Shots: front of the bay VS, and mid-walk."""
NAME = "s223 VS models: LP1's vs00 (bay) and vs08 (squad) drawn and animated"
NEEDS = None
TAGS = ("lp1", "s223", "vs", "vsmodel")
XFAIL = None

import math
import os
import re
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

BAY = (715, 2198, -55034)


def model_lines(s, seq):
    out = {}
    for e in s.events(seq, "lp1_log"):
        t = e.get("text", "")
        m = re.search(r"squadlook: (LP1's uVs08|a uVs00 \(LP1 vs00\)) set up (with LP1's model|WITHOUT)[^:]*: unit ([0-9A-F]+), "
                      r"mpModel ([0-9A-F]+) \(LP1 model ([0-9A-F]+)", t)
        if m:
            out[int(m.group(3), 16)] = dict(kind="vs08" if "uVs08" in m.group(1) else "vs00", ok=m.group(2).startswith("with"),
                                            model=int(m.group(5), 16))
    return out


def pos(s, tries=20):
    """your position; retried while the game camera is in a transition (no gameplay camera for a frame)"""
    for _ in range(tries):
        r = s.call("read", "player")
        if r.get("ok") and r.get("pos"):
            return r["pos"]
        s.call("write", "lp1.hintClose", 1)   # the VS hint page (1/5 after boarding) holds the game
        s.sleep(0.2)
    return s.pos()


def unit_addr(s, ref):
    r = s.call("read", "unit:%s.mQuat" % ref)
    return int(r["addr"], 16) - 0x40 if r.get("ok") else None


def layout(copy, name):
    """the first mesh's vertex format of lpc/vs/<name>/<name>_full.mod in the copy (0xC31F2014 / 0xDB7DA00D = rigid)"""
    import struct
    f = os.path.join(r"D:\Lost Planet Combined\game", copy, "nativePC", "lpc", "vs", name, name + "_full.mod")
    try:
        with open(f, "rb") as fh:
            d = fh.read()
        o_mesh = struct.unpack_from("<I", d, 0x30)[0]          # header +0x30 = mesh table
        return struct.unpack_from("<I", d, o_mesh + 0x14)[0]   # mesh +0x14 = vertex format
    except Exception:  # noqa
        return None


def run(s):
    for name in ("vs08", "vs00"):
        v = layout(s.copy, name)
        s.check("lpc/vs/%s is in LP2's rigid VS layout (lp1_vs08.py%s)" % (name, " --model vs00" if name == "vs00" else ""),
                v in (0xC31F2014, 0xDB7DA00D), vfmt=hex(v) if v else None)
    seq = s.event_seq()
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.warp("lp1 104")   # a fresh s223 load (a same-stage warp keeps a VS that walked off; Board's s223_vs_board does the same)
    seq = s.event_seq()
    Q.start(s)
    lines = model_lines(s, seq)
    kinds = sorted(v["kind"] for v in lines.values() if v["ok"])
    s.check("squad uVs08 set up with LP1's vs08", "vs08" in kinds, seen=kinds)
    s.check("bay uVs00 set up with LP1's vs00", "vs00" in kinds, seen=kinds)
    vs = [u for u in s.units("--class", "uVs00")]
    bay = min(vs, key=lambda u: math.dist(u["pos"], BAY)) if vs else None
    live = {}
    for u in vs:
        a = unit_addr(s, u["ref"])
        if a in lines:
            live[u["ref"]] = (lines[a]["kind"], s.read("@0x%X:u32" % (a + 0xE0), default=0) == lines[a]["model"])
    s.check("every uVs00's live model is the LP1 model it was set up with", live and all(v[1] for v in live.values()),
            live=live)
    s.call("write", "shot.hideHud", 1)
    s.call("freecam", "on")
    V = bay["pos"] if bay else BAY   # the bay VS (it may have walked off in an earlier run on this load)
    s.call("freecam", "pose", V[0], V[1] + 300, V[2] + 500, V[0], V[1] + 150, V[2], 60)
    s.sleep(0.8)
    shot1 = s.shot()
    s.call("freecam", "off")
    # board the bay VS from behind (Board's LP1 entry) and walk it north
    s.call("write", "lp1.hintClose", 1)
    s.teleport(V[0], V[1] + 40, V[2] - 170, settle=1.5)
    s.call("write", "dev.keys", 128)
    s.sleep(1.0)
    s.call("write", "dev.keys", 0)
    t0 = time.time()
    while time.time() - t0 < 6 and s.read("player.mActNo", default=0) >> 8 == 0x22:
        s.sleep(0.2)
    s.sleep(2.0)
    pos(s)
    cls = s.call("read", "player").get("class")
    s.check("you are in the bay VS", cls == "uVs00", cls=cls)
    p0 = pos(s)
    s.call("write", "dev.keys", 1)
    s.sleep(1.2)
    p = pos(s)
    s.call("freecam", "on")
    s.call("freecam", "pose", p[0] - 250, p[1] + 450, p[2] - 600, p[0], p[1] + 150, p[2], 60)
    s.sleep(0.3)
    shot2 = s.shot()
    s.sleep(0.5)
    s.call("write", "dev.keys", 0)
    s.call("freecam", "off")
    s.call("write", "shot.hideHud", 0)
    moved = math.dist(p0, pos(s))
    s.number("walk_cm", moved, " cm")
    s.check("the VS walks with LP1's model (W 1.7 s)", moved > 150, moved=round(moved), shots=[shot1, shot2])
    if bay:
        a = unit_addr(s, bay["ref"])
        still = a in lines and s.read("@0x%X:u32" % (a + 0xE0), default=0) == lines[a]["model"]
        s.check("after boarding and walking the bay VS still has LP1's vs00", still, unit=bay["ref"])
