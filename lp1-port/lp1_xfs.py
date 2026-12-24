"""LP1 XFS (version 4) -> LP2 XFS (version 8). Python 3 stdlib only.

The two versions share one binary layout (header, class definitions with 24-byte property records, object stream;
tools\\xfs\\xfs8.py reads both). What differs:
  - header u16 version 4 -> 8
  - each class definition starts with the class type ID, which LP1 computes with its MT19937 hash and LP2 with
    CRC32 (see mtlib.lp1_type_id / mtlib.type_id). We map LP1 ID -> class name -> LP2 ID.
Object data refers to classes by index, so it needs no change.

This is only a *format* conversion. Whether LP2 can use the result depends on the class: the property list of the
same-named LP2 class must match (report() compares against an LP2 sample when one is given), and the meaning of
the values may differ (e.g. rScrList mType numbers). For the stage test we build LP2's files from LP2 templates
instead (build_stage.py); this tool is for the later conversion of mission data.

python lp1_xfs.py <lp1 file> <out file> [<lp2 sample of the same class>]
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lpcio
import mtlib

_names = None


def lp1_names():
    global _names
    if _names is None:
        _names = {k: v["name"] for k, v in mtlib.lp1_classes().items()}
    return _names


def class_defs(d):
    _, ver, _, ncls, defsize = struct.unpack_from("<4sHHII", d, 0)
    offs = struct.unpack_from("<%dI" % ncls, d, 0x10)
    out = []
    for o in offs:
        p = 0x10 + o
        h, npr = struct.unpack_from("<II", d, p)
        props = []
        for k in range(npr):
            no, t, attr, sz = struct.unpack_from("<IBBH", d, p + 8 + 24 * k)
            e = d.index(b"\0", 0x10 + no)
            props.append((d[0x10 + no:e].decode("latin1"), t, attr, sz))
        out.append((p, h, props))
    return ver, out


def convert(d):
    if d[:4] != b"XFS\0":
        raise ValueError("not XFS")
    ver, defs = class_defs(d)
    if ver != 4:
        raise ValueError("expected LP1 XFS v4, got v%d" % ver)
    out = bytearray(d)
    struct.pack_into("<H", out, 4, 8)
    names = []
    for p, h, props in defs:
        name = lp1_names().get(h)
        if name is None:
            raise ValueError("unknown LP1 class id %08x" % h)
        struct.pack_into("<I", out, p, mtlib.type_id(name))
        names.append(name)
    return bytes(out), names


def report(lp1, lp2_sample=None):
    _, d1 = class_defs(lp1)
    names = [lp1_names().get(h, "%08x" % h) for _, h, _ in d1]
    lines = []
    if lp2_sample:
        _, d2 = class_defs(lp2_sample)
        by = {h: props for _, h, props in d2}
        for n, (_, _, props) in zip(names, d1):
            p2 = by.get(mtlib.type_id(n))
            if p2 is None:
                lines.append("%s: not in the LP2 sample" % n)
            elif [(a, b) for a, b, _, _ in props] == [(a, b) for a, b, _, _ in p2]:
                lines.append("%s: same %d properties" % (n, len(props)))
            else:
                s1 = {(a, b) for a, b, _, _ in props}
                s2 = {(a, b) for a, b, _, _ in p2}
                lines.append("%s: differs; LP1 only %s; LP2 only %s" % (n, sorted(s1 - s2), sorted(s2 - s1)))
    return names, lines


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    src = open(sys.argv[1], "rb").read()
    out, names = convert(src)
    lpcio.write(sys.argv[2], out)
    print("classes:", names)
    if len(sys.argv) > 3:
        for l in report(src, open(sys.argv[3], "rb").read())[1]:
            print(" ", l)
