r"""QA (Shell, 2026-11-04): LP2 unit textures in formats LP2's object shader doesn't draw, for unit classes our LP1
stages place and LP2 itself never places. Read-only on game data; writes new files only.

python qa_objfmt.py [--out <game>\nativePC\lpc] [--dry] [--all]

Why: Chris's "transparency on the cars" (s104, s102). LP2 still ships the LP1 cars (uOm8613 "car2" and others) but
never places them, and some of their textures carry formats no placed LP2 unit uses: _NM in format 30 (BC1 with the
normal in RGB), _MM in format 23 (BC3). LP2 skips the materials that use them, so the car body isn't drawn:
in the s104 garage only its shadow showed, outside only the untextured part (white). Every LP2 unit LP2 does place
uses _NM 31 (BC3: X in alpha, Y in green, R = B = 1) and _MM 25 (BC1). Tested in game\LP2x: the same uOm8613 with
format-31 / format-25 textures draws (notes\lp1-visual-qa.md "Cars").

What it does, per class placed by our ObjSet_lp1 files (qa_objmask.placed_classes) and absent from every LP2 ObjSet
(source-files\LP2 *.711BD05E; --all = every placed class):
  material slot 1 (_NM) in format 30      -> format 31 (decode BC1, X = R into alpha, Y = G into green, R = B = 255)
  material slot 2 (_MM) in format 23      -> format 25 (BC3 colour block -> BC1; the alpha is dropped)
Every mip and face is rewritten; the header (size shift, sizes, mips) is kept apart from the format word.
Outputs lpc\objfmt\<LP2 path>.tex, the table lpc\redirect_lp1_objfmt.txt, and the same lines as a marked block at the
end of lpc\redirect_lp1_objmasks.txt (the table every LP1 stage already loads through [LP1Test] ExtraRedirect;
qa_objmask.py keeps that block when it rewrites its table). Report: lpc\objfmt\objfmt_report.json.
Reads LP2 archives from game\LP2\nativePC (never from the Steam folder).
"""
import argparse, collections, glob, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import mtlib, lp1_tex, qa_objmask
from stage_mod import _dxt1_block, _dxt5_block, _dxt1_encode
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf")); import osf
B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
AUTO = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcLp2Xml", "autoArc")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
BLOCK_START = "# --- objfmt (Shell, qa_objfmt.py): unit textures in formats LP2's object shader skips ---"
NM_FIX = (30,)      # format 25 in the _NM slot is a mask on purpose (uVs40 mat 6: vs40-00_MM)
MM_FIX = (23,)


def lp2_placed_classes():
    out = set()
    for f in glob.glob(os.path.join(SRC2, "**", "*.711BD05E"), recursive=True):
        p = osf.parse(open(f, "rb").read())
        for k in osf.KINDS:
            for r in p["sets"][k]:
                out.add(str(r["unit"]["class"]))
    return out


def model_slots(d):
    """LP2 MOD v0xC5 -> [(material, flags, {slot: texture path})] (skinned models too; header layout as lp1_mod)."""
    if d[:4] != b"MOD\0":
        return []
    (ver, nbone, nmesh, nmat, nvert, nidx, ntri, vbsize, ntex, ngroup, o_bone, o_group, o_tex, o_mesh, o_vb, o_ib,
     r3c) = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    names = [d[o_tex + 64 * i:o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(ntex)]
    out = []
    for i in range(nmat):
        w = struct.unpack_from("<40I", d, o_tex + 64 * ntex + 0xA0 * i)
        out.append((i, w[0], {k: names[s - 1] for k, s in enumerate(w[3:10]) if s and s <= len(names)}))
    return out


def _alpha_block(vals):
    hi, lo = max(vals), min(vals)
    if hi == lo:
        return bytes((hi, lo)) + bytes(6)
    pal = [hi, lo] + [((7 - i) * hi + i * lo) // 7 for i in range(1, 7)]
    bits = 0
    for i, v in enumerate(vals):
        bits |= min(range(8), key=lambda k: abs(pal[k] - v)) << (3 * i)
    return bytes((hi, lo)) + bits.to_bytes(6, "little")


def _color_block_4(px):
    """BC1/BC3 colour block that decodes the same in both (4-colour mode, c0 > c1, or one flat colour)."""
    blk = _dxt1_encode(px)
    c0, c1 = struct.unpack_from("<HH", blk, 0)
    if c0 == c1:                       # flat: index 0 everywhere
        return struct.pack("<HHI", c0, c1, 0)
    return blk


def nm_block(b8):
    px = [rgb for rgb, a in _dxt1_block(b8)]
    return _alpha_block([r for r, g, b in px]) + _color_block_4([(255, g, 255) for r, g, b in px])


def mm_block(b16):
    c0, c1 = struct.unpack_from("<HH", b16, 8)
    if c0 > c1:
        return b16[8:16]
    return _color_block_4([rgb for rgb, a in _dxt5_block(b16)])


def transcode(d, new_fmt):
    """LP2 TEX v0x87 (2D or cube) -> the same texture in new_fmt (31 from BC1 normals, 25 from BC3 masks)."""
    a, b, c, fmt = struct.unpack_from("<IIII", d, 4)
    typ, mips, faces, w, h = b & 15, (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF, c & 0x1FFF
    tbl = 0x14 + (0x6C if typ == 6 else 0)
    offs = list(struct.unpack_from("<%dI" % (mips * faces), d, tbl))
    ends = offs[1:] + [len(d)]
    levels = []
    for o, e in zip(offs, ends):
        chunk = d[o:e]
        if new_fmt == 31:
            levels.append(b"".join(nm_block(chunk[i:i + 8]) for i in range(0, len(chunk) - 7, 8)))
        else:
            levels.append(b"".join(mm_block(chunk[i:i + 16]) for i in range(0, len(chunk) - 15, 16)))
    hdr = bytearray(d[:tbl])
    struct.pack_into("<I", hdr, 0x10, new_fmt)
    start = tbl + 4 * len(levels)
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--all", action="store_true", help="every placed class, also those LP2 places itself")
    a = ap.parse_args()
    placed = qa_objmask.placed_classes(a.out)
    lp2_own = set() if a.all else lp2_placed_classes()
    report, lines, done = [], [], {}
    for c in sorted(placed, key=str.lower):
        src = os.path.join(AUTO, c + ".arc")
        if c in lp2_own or not os.path.exists(src) or os.path.getsize(src) <= 8:
            continue
        arc = mtlib.Arc(src)
        tex = {e.name.lower(): e for e in arc.entries if e.type == mtlib.type_id("rTexture")}
        for e in arc.entries:
            if e.type != mtlib.type_id("rModel"):
                continue
            for i, flags, slots in model_slots(e.data):
                for k, path in slots.items():
                    t = tex.get(path.lower())
                    if t is None:
                        continue
                    fmt = lp1_tex.parse_lp2(t.data)["format"]
                    nm = t.name.lower()
                    new = 31 if k == 1 and fmt in NM_FIX and "_nm" in nm else                         25 if k == 2 and fmt in MM_FIX and "_mm" in nm else None
                    if new is None:
                        continue
                    rel = "lpc" + B + "objfmt" + B + t.name
                    report.append(dict(cls=c, placements=placed[c], model=e.name, material=i, flags="%08x" % flags,
                                       slot=k, texture=t.name, fmt=fmt, new_fmt=new, rel=rel))
                    if t.name.lower() in done:
                        continue
                    done[t.name.lower()] = rel
                    if not a.dry:
                        p = os.path.join(a.out, "objfmt", t.name + ".tex")      # (was ROOT\game\LP2: ignored --out)
                        os.makedirs(os.path.dirname(p), exist_ok=True)
                        with open(p + ".tmp", "wb") as fh:
                            fh.write(transcode(t.data, new))
                        os.replace(p + ".tmp", p)
                    lines.append("rTexture\t%s\t%s" % (t.name, rel))
    head = ["# LP2 unit textures re-encoded to the formats LP2's object shader draws (_NM 31, _MM 25) for classes our LP1",
            "# stages place and LP2 never places (Shell, work" + B + "lp1-port" + B + "qa_objfmt.py). Scope = RedirectScene (aArea_1_08).",
            "# Also appended as a block to redirect_lp1_objmasks.txt, which every LP1 stage loads (ExtraRedirect)."]
    if not a.dry:
        with open(os.path.join(a.out, "redirect_lp1_objfmt.txt"), "wb") as fh:
            fh.write(("\r\n".join(head + lines) + "\r\n").encode())
        append_block(a.out, lines)
        os.makedirs(os.path.join(a.out, "objfmt"), exist_ok=True)
        json.dump(report, open(os.path.join(a.out, "objfmt", "objfmt_report.json"), "w"), indent=1)
    print("textures re-encoded:", len(lines), "| classes:", sorted({r["cls"] for r in report}))
    for r in report:
        print("  %-8s %3d placed  %s mat %d (%s) slot %d  %s  %d -> %d" % (r["cls"], r["placements"], r["model"].split(B)[-1],
              r["material"], r["flags"], r["slot"], r["texture"].split(B)[-1], r["fmt"], r["new_fmt"]))


def objfmt_lines(out):
    """The objfmt table's redirect lines (empty if qa_objfmt.py hasn't run). Used by qa_objmask.py."""
    p = os.path.join(out, "redirect_lp1_objfmt.txt")
    if not os.path.exists(p):
        return []
    return [l for l in open(p, encoding="latin1").read().splitlines() if l and not l.startswith("#")]


def append_block(out, lines):
    """(Re)write the objfmt block at the end of redirect_lp1_objmasks.txt, keeping everything before it."""
    p = os.path.join(out, "redirect_lp1_objmasks.txt")
    old = open(p, "rb").read().decode("latin1") if os.path.exists(p) else ""
    keep = old.split(BLOCK_START)[0].rstrip("\r\n")
    text = (keep + "\r\n" if keep else "") + "\r\n".join([BLOCK_START] + lines) + "\r\n"
    if text != old:
        with open(p + ".tmp", "wb") as fh:
            fh.write(text.encode("latin1"))
        os.replace(p + ".tmp", p)


if __name__ == "__main__":
    main()
