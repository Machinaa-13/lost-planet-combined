r"""GreenEye 2026-11-24 (Chris: "Green Eye in cutscenes does not look right"). LP1's ak10 model (93,297 vertices) has
two LOD sets (mesh +5: 0x01 near, 0xFE far) and, from mesh 58 on, a per-mesh vertex base (+0x24 = 65458). The demo
converter read neither: both sets were drawn and the far meshes took other meshes' vertices, so long shards of
stretched skin hung across the Green Eye in d22x01 / d22x02. Now only the near set is converted, with its vertex base.
Checks:
  data: lpc\demo\model\ak10.mod has no shard triangles (bind pose: no edge over 10 m; the old file had 1,778 over 6 m),
        and the demos no longer ask for the second part ak10_p2;
  game: d22x01 and d22x02 play; at a Green Eye cut the actor that draws lpc\demo\model\ak10 is there, and in d22x02
        it hides LP1's groups 18-25 and 27-41 (PartsDisp words 0x0403FFFF / 0xFFFFFC00); a shot of each for the eye."""
import json
import math
import os
import struct
import sys
import time

NAME = "Green Eye in the cut-scenes: one near-LOD model, no shards, LP1's hidden parts (d22x01 / d22x02)"
NEEDS = "lp1 223"
TAGS = ("lp1", "demo", "s223", "ak10", "greeneye")
XFAIL = None

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))     # D:\Lost Planet Combined
PORT = os.path.join(os.path.dirname(os.path.dirname(HERE)), "lp1-port")


def shard_edges(path, limit=1000.0):
    """(triangles, triangles with an edge over limit cm) of an LP2 skinned MOD in bind pose"""
    sys.path.insert(0, PORT)
    import lp1_char
    m = lp1_char.Lp2Skin(open(path, "rb").read())
    n = bad = 0
    for me in m.meshes:
        if me["vfmt"] != lp1_char.VF_SKIN4:
            continue
        for t in m.tris(me):
            p = [m.vertex(me, k)["p"] for k in t]
            n += 1
            if max(math.dist(p[0], p[1]), math.dist(p[1], p[2]), math.dist(p[0], p[2])) > limit:
                bad += 1
    return n, bad


def model_path(s, addr):
    """the rModel path of a model unit (uBaseModel +0xE0 -> rModel, path inline at +4)"""
    m = s.read("@%s+0xE0:u32" % addr, 0)
    if not m:
        return ""
    raw = b"".join(struct.pack("<I", s.read("@0x%X+%d:u32" % (m, 4 + 4 * i), 0)) for i in range(8))
    return raw.split(b"\0")[0].decode("latin1")


def play_to(s, demo, frame, timeout=120.0):
    for i in range(120):   # the stage's opening demos after a warp are skipped first
        if s.call("mission", "demo", "status").get("state") == "idle":
            break
        if i % 5 == 4:
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", demo)
    t0 = time.time()
    fr = -1
    while time.time() - t0 < timeout:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", -1)
        if d.get("state") == "playing" and fr >= frame:
            s.pause()
            return fr
        s.sleep(0.05)
    return fr


def run(s):
    nat = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "demo")
    mod = os.path.join(nat, "model", "ak10.mod")
    s.check("lpc\\demo\\model\\ak10.mod converted", os.path.exists(mod))
    if os.path.exists(mod):
        n, bad = shard_edges(mod)
        s.number("ak10_triangles", n)
        s.number("ak10_shard_triangles", bad)
        s.check("no shard triangles (edge > 10 m) in the demo's ak10", bad == 0, triangles=n, shards=bad)
    for demo in ("d22x01", "d22x02"):
        dj = os.path.join(nat, demo, "demo.json")
        txt = open(dj, encoding="utf-8", errors="replace").read() if os.path.exists(dj) else ""
        s.check("%s converted" % demo, bool(txt))
        s.check("%s: ak10 in one part (no ak10_p2)" % demo, "ak10_p2" not in txt)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("mission", "demo", "skip")))
    for demo, frame, parts in (("d22x01", 839, None), ("d22x02", 341, (0x0403FFFF, 0xFFFFFC00))):
        fr = play_to(s, demo, frame)
        s.check("%s reached frame %d" % (demo, frame), fr >= frame, frame=fr)
        found = None
        for u in s.ok("units", "--class", "uActorModel", "--kind", "all", "--raw", "--limit", "0")["units"]:
            if model_path(s, u["addr"]).lower() == "lpc\\demo\\model\\ak10":
                found = u["addr"]
                break
        s.check("%s: the Green Eye actor draws lpc\\demo\\model\\ak10" % demo, found is not None)
        if found and parts:
            w = (s.read("@%s+0x158:u32" % found, 0), s.read("@%s+0x15C:u32" % found, 0))
            s.check("%s: LP1's hidden parts (groups 18-25, 27-41)" % demo, w == parts,
                    got="0x%08X 0x%08X" % w, want="0x%08X 0x%08X" % parts)
        f = s.shot()
        if f:
            s.log("   %s f%.0f shot: %s" % (demo, fr, f))
        s.resume()
        s.call("mission", "demo", "skip")
        s.sleep(3.0)
