"""LP1 cut-scene cloth (uCloth + rCloth "CDF" v3) -> nativePC\\lpc\\demo\\<demo>\\cloth.txt (Cine9, 2026-12-02).
Python 3 stdlib only.

  python lp1_cloth.py [d22x00 ...] [--out LP2x]     (default: the six Mission 0/1 demos, game\\LP2)
  python lp1_cloth.py [d22x00 ...] --out <folder>   (the merge train's data folder, lpc layout)
  python lp1_cloth.py --list [demo ...]             print what would be written, write nothing

LP1 demos place uCloth records (Cloth_hmc0 / hm84 / hm80 / hm01 / hm02): mpModel = the record index of the actor whose
joints the cloth drives, mpInfoFile = an rCloth (model\\hm\\<m>\\<m>, binary "CDF" v3), Move (the cloth runs), mResetScene
(re-built from the animated pose and settled with mResetIteration steps that tick; keyed 1 over most cuts), all as
LP2 has no uCloth class: src\\lp1\\lp1_cloth.cpp runs LP1's chain solver (notes\\engine\\lp1.md "LP1 cloth (Cine9)").

rCloth (LP1 rCloth::load 0x0048D980; the file is a packed stream, each chain 16-aligned):
  +0 "CDF" 03, +4 u32 chains, +8 u32 0x10, +0xC 0
  chain: u8 flags (low nibble type 0 spring chain / 3 fixed axis, bits 4-6 axis table, bit 7 world inertia), u8 0, u8 0,
         u8 joints (n), u8 constraints, u8 substeps; f32 unused (1.0); f32 gravity scale; f32 tip length (cm);
         u32 / u32 (the loaded struct's index / constraint offsets); 2 pad; n x u32 joint ids (LP1 bone ids, chain order
         root -> tip); pad to 16; constraints x 32 bytes: u8 particle, u8 type (0 pin to the animated joint, 1 limit
         against the particle b2's segment, 2 limit against joint id b2's world up axis), u8 b2, u8 0, f32 min x y z,
         f32 max x y z (degrees, clamped as quaternion components sin(a / 2) in the reference frame), u32 0.
Lines written:
  actor <a> <model base> <record name>
  chain <a> <flags> <substeps> <gravity> <tip> <ids...>
  con <a> <chain> <particle> <type> <b2> <min x y z> <max x y z>
  move <a> <frame> <0|1>        reset <a> <frame> <0|1>   (Move / mResetScene keys, held to the next key)
"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_demo, lp1_demo_fog

B = "\\"
STOP = os.path.join(mtlib.WORK, "STOP")


def parse_cdf(d):
    """rCloth CDF v3 -> [dict(flags, substeps, gravity, tip, ids, cons=[(particle, type, b2, mins, maxs)])]"""
    if d[:4] != b"CDF\x03":
        raise ValueError("not an rCloth CDF v3")
    n = struct.unpack_from("<I", d, 4)[0]
    out, o = [], 0x10
    for _ in range(n):
        o = (o + 15) & ~15
        flags, _a, _b, nidx, ncon, sub = d[o:o + 6]
        _one, grav, tip = struct.unpack_from("<3f", d, o + 6)
        o2 = o + 6 + 20 + 2
        ids = list(struct.unpack_from("<%dI" % nidx, d, o2))
        o2 = (o2 + 4 * nidx + 15) & ~15
        cons = []
        for _ in range(ncon):
            p, t, b2 = d[o2], d[o2 + 1], d[o2 + 2]
            f = struct.unpack_from("<6f", d, o2 + 4)
            cons.append((p, t, b2, f[:3], f[3:]))
            o2 += 32
        out.append(dict(flags=flags, substeps=sub, gravity=grav, tip=tip, ids=ids, cons=cons))
        o = o2
    return out


def cloth_lines(name):
    src = lp1_demo.Source(name)
    s = lp1_demo.Sdl9(src.get("event" + B + name + B + name, b"SDL\0"))
    tcl = mtlib.lp1_type_id("rCloth")
    objs = s.objects()
    lines, a = [], 0
    for i in objs:
        if s.cls(i) != "uCloth":
            continue
        mv, _ = s.field(i, "mpModel")
        fv, _ = s.field(i, "mpInfoFile")
        if not mv or not fv or not isinstance(fv[0], tuple):
            continue
        actor = mv[0]
        if not isinstance(actor, int) or actor < 0 or actor >= s.n:
            continue
        am, _ = s.field(actor, "mpModel")
        model = am[0][1].split(B)[-1] if am and isinstance(am[0], tuple) else None
        data = src.get(fv[0][1], typ=tcl)
        if data is None or model is None:
            lines.append("# %s: actor %s model %s / cloth %s not found" % (s.name(i), actor, model, fv[0][1]))
            continue
        chains = parse_cdf(data)
        lines.append("actor %d %s %s" % (a, model, s.name(actor)))
        for k, c in enumerate(chains):
            lines.append("chain %d %d %d %.6g %.6g %s" % (a, c["flags"], c["substeps"], c["gravity"], c["tip"],
                                                        " ".join(str(x) for x in c["ids"])))
            for p, t, b2, mn, mx in c["cons"]:
                lines.append("con %d %d %d %d %d %s %s" % (a, k, p, t, b2, " ".join("%.6g" % x for x in mn),
                                                          " ".join("%.6g" % x for x in mx)))
        # bool tracks: hold each key's value to the next key (a lerp flag on a bool track interpolates nothing)
        for fld, kind in (("Move", "move"), ("mResetScene", "reset")):
            tr = lp1_demo_fog.track(s, i, fld) or [(0, False, 1 if fld == "Move" else 0)]
            for f, _lerp, v in tr:
                lines.append("%s %d %d %d" % (kind, a, f, 1 if v else 0))
        a += 1
    return lines, s.frames


def main(argv):
    out_copy = None
    if "--out" in argv:
        k = argv.index("--out")
        out_copy = argv[k + 1]
        del argv[k:k + 2]
    listing = "--list" in argv
    names = [x for x in argv if not x.startswith("--")] or lp1_demo.MISSION0
    base = os.path.join(mtlib.ROOT, "game", out_copy or "LP2", "nativePC", "lpc", "demo")
    train = False
    if out_copy and os.path.isabs(out_copy):
        chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
        assert not os.path.abspath(out_copy).lower().startswith(chris.lower()), "--out never into game\\LP2"
        base, train = os.path.join(os.path.abspath(out_copy), "demo"), True
    elif out_copy:
        assert out_copy != "LP2" and out_copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z) or a folder"
    for n in names:
        if os.path.exists(STOP):
            print("STOP file: stopping before", n)
            return 1
        try:
            lines, frames = cloth_lines(n)
        except FileNotFoundError as e:
            print("%s: %s" % (n, e))
            continue
        if listing:
            print("== %s (%d frames)" % (n, frames))
            print("\n".join(lines) if lines else "(no cloth)")
            continue
        d = os.path.join(base, n)
        if train:
            os.makedirs(d, exist_ok=True)
        if not os.path.isdir(d):
            print("%s: %s missing (convert the demo first: lp1_demo.py build %s)" % (n, d, n))
            continue
        p = os.path.join(d, "cloth.txt")
        body = ("# LP1 cloth of %s (lp1_cloth.py; src\\lp1\\lp1_cloth.cpp)\n" % n) + "\n".join(lines) + "\n"
        with open(p + ".tmp", "w", newline="\n") as f:
            f.write(body)
        os.replace(p + ".tmp", p)   # a new file identity: never write through a hard link into another copy
        print("%s: %d cloth lines -> %s" % (n, len(lines), p))
    return 0


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
