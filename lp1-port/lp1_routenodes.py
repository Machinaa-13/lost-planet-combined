r"""LP1's route nodes with their marks, every LP1 stage -> lpc\route\route_nodes.bin (Squad7, 2026-12-23; job
"routemarks", notes\engine\ai-and-think.md "LP1's marked route nodes").

LP1's soldiers and the s223 squad leader run to MARKED route nodes: rRouteNode (tool\route\route_<stage>, one per
stage; s502 has three) holds nodes with a box (minpos / maxpos, 100 cm), links and an attribute word. LP1 code:
  condition 0x60000001 (cThink::condRouteNodeExists 0x006C4080; NPC scripts' condition 6 with a register) = some node
    whose attribute has ALL the mask's bits exists (sPathFind::nearestNodeMask 0x00678C50 -> 0x009D75B0 with the
    filter 0x009D6E90: (attr & mask) == mask; no distance limit),
  command 0x60000019 (cThink::pointNearestNodeMask 0x006C59A0) = path goal (+0x1160) := the nearest such node,
  command 0x6000001A (0x006C5A00) = the same for mask 0x1000000.
LP2 has the code paths in its scripts but no case for them (cThink::vfunc_30 / vfunc_31 go to the default), and our
stage build never converted rRouteNode. lp1_akai.cpp answers them from this file on LP1 stages.

File (little endian): "LPRN", u32 version 1, u32 stage count; per stage: u32 stage number (0x121 for s121), u32 node
count, then per node: u32 attribute, f32 x, y, z (the box's centre in x / z, its bottom in y: the floor, 100 cm boxes;
LP1 = our stage coordinates). Unmarked nodes are
left out (nothing asks for attribute 0).

    python lp1_routenodes.py [--out <game>\nativePC\lpc] [--list [stage]] [--dry]
"""
import argparse
import glob
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8  # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
OUT_NAME = os.path.join("route", "route_nodes.bin")


def nodes_of(root):
    if isinstance(root, list):
        return [y for x in root for y in nodes_of(x)]
    if hasattr(root, "keys"):
        if "attribute" in root and "minpos" in root:
            return [root]
        return [y for x in root.values() for y in nodes_of(x)]
    return []


def read_all(src=SRC1):
    """{stage number: [(attr, x, y, z), ...]} for every LP1 stage archive with an rRouteNode."""
    t = mtlib.lp1_type_id("rRouteNode")
    out = {}
    for p in sorted(glob.glob(os.path.join(src, "s*.arc"))):
        name = os.path.basename(p)[1:-4]
        try:
            no = int(name, 16)
        except ValueError:
            continue
        nodes = []
        for e in mtlib.Arc(p).entries:
            if e.type != t:
                continue
            for n in nodes_of(xfs8.XFS(e.data).root):
                a = int(n["attribute"] or 0)
                if not a:
                    continue
                c = [(lo + hi) / 2.0 for lo, hi in zip(n["minpos"][:3], n["maxpos"][:3])]
                c[1] = float(n["minpos"][1])   # the box's floor: LP2's path search (uFighter 0x00FB8EA0) wants walk points
                nodes.append((a & 0xFFFFFFFF, c[0], c[1], c[2]))
        if nodes:
            out[no] = nodes
    return out


def build(stages):
    blob = bytearray(b"LPRN" + struct.pack("<II", 1, len(stages)))
    for no in sorted(stages):
        blob += struct.pack("<II", no, len(stages[no]))
        for a, x, y, z in stages[no]:
            blob += struct.pack("<I3f", a, x, y, z)
    return bytes(blob)


def out_path(out):
    out = os.path.normpath(out)
    if os.path.basename(out).lower() == "nativepc":
        out = os.path.join(out, "lpc")
    elif os.path.isdir(os.path.join(out, "nativePC")):
        out = os.path.join(out, "nativePC", "lpc")
    return os.path.join(out, OUT_NAME)


def write(out, dry=False):
    stages = read_all()
    blob = build(stages)
    print("route nodes: %d stages with marked nodes, %d marked nodes, %d bytes" %
          (len(stages), sum(len(v) for v in stages.values()), len(blob)))
    path = out_path(out)
    if dry:
        print("dry: would write %s" % path)
        return path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == blob:
        print("unchanged %s" % path)
        return path
    tmp = path + ".tmp"   # a new file: pool copies hard-link lpc files to game\LP2, never write one in place
    open(tmp, "wb").write(blob)
    os.replace(tmp, path)
    print("wrote %s" % path)
    return path


def main():
    ap = argparse.ArgumentParser(description="LP1 marked route nodes -> lpc\\route\\route_nodes.bin")
    ap.add_argument("--out", default=GAME2, help="the game's nativePC\\lpc folder")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--list", nargs="?", const="all", help="print the marked nodes (all stages or one, e.g. s121)")
    a = ap.parse_args()
    if a.list:
        for no, nodes in sorted(read_all().items()):
            if a.list != "all" and a.list.lower() != "s%x" % no:
                continue
            marks = {}
            for n in nodes:
                marks.setdefault(n[0], []).append(n[1:])
            print("s%x: %d marked nodes" % (no, len(nodes)))
            for m in sorted(marks):
                print("   0x%08X x%-3d %s" % (m, len(marks[m]), " ".join("(%.0f %.0f %.0f)" % p for p in marks[m][:4])))
        return
    write(a.out, a.dry)


if __name__ == "__main__":
    main()
