r"""Room1 2026-12-23: the texture formats LP2's lightmap scenery material needs, whatever format LP1 stored.

LP2 draws nothing for a mesh whose material has ONE texture in another format: base map (slot 0) 19 / 23, normal map
(slot 1) 31, mask (slot 2) 25. LP1 has no such rule. Its s411 and s621 store most base maps as DXT1 without the "colour"
mark (-> 25), masks as DXT5 (-> 23), s621 also its normal maps as plain DXT1 (-> 25): 98 % of s411's and 99 % of s621's
triangles were missing in LP2 (grey void, black players) since their first conversion, plus single meshes in s105 s106
s121 s131 s132. All three slots have to be right, fixing one alone still shows nothing.
  base map 25 -> 19   the same bytes, other format number (LP1's s411_BM-02 exists with both marks and equal colours)
  normal   25 -> 31   X from red to alpha, Y stays in green, red = blue = 255 (LP1's own DXT5 normal maps' layout)
  mask     23 -> 25   lp1_tex.mask_to_bc1 (colours unchanged)

    python lp1_scenery_formats.py [s411 ... | all]                   fix game\LP2's own files (the install)
    python lp1_scenery_formats.py [s411 ... | all] --out <folder>    write the changed textures there (lpc layout)
    python lp1_scenery_formats.py [s411 ... | all] --check           list what's wrong in game\LP2, write nothing
stage_mod.py calls fix() after writing a stage's models, so a new conversion is right by itself. The files come from
<folder> when they're there, else from the lpc folder beside it (the merge train's nativePC\lpc-train-data), else from
game\LP2. Only changed files are written (new file + rename: never through a hard link), so a second
run writes nothing."""
import argparse, glob, os, struct

import lp1_mod, lp1_tex, mtlib

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
BM, NM, MM = 0, 1, 2
WANT = {BM: (19, 20, 23, 39), NM: (31,), MM: (25, 26)}
FIRST_SLOT = 3                                          # material word of slot 0


# Lumen2's BC3 block writers (2026-11-04)
def _alpha_block(vals):
    a0, a1 = max(vals), min(vals)
    if a0 == a1:
        return bytes((a0, a1)) + b"\0" * 6
    pal = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    bits = 0
    for k, v in enumerate(vals):
        best = min(range(8), key=lambda i: abs(pal[i] - v))
        bits |= best << (3 * k)
    return bytes((a0, a1)) + bits.to_bytes(6, "little")


def _green_block(vals):
    g0, g1 = max(vals), min(vals)
    c0 = (31 << 11) | ((g0 * 63 + 127) // 255 << 5) | 31
    c1 = (31 << 11) | ((g1 * 63 + 127) // 255 << 5) | 31
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    q = lambda c: ((c >> 5) & 63) * 255 // 63
    p0, p1 = q(c0), q(c1)
    pal = [p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3]
    bits = 0
    for k, v in enumerate(vals):
        best = min(range(4), key=lambda i: abs(pal[i] - v))
        bits |= best << (2 * k)
    return struct.pack("<HHI", c0, c1, bits)


def _nm_block(b):
    """BC1 normal block (X red, Y green) -> BC3 with X in alpha, Y in green, R = B = 255."""
    c0, c1, idx = struct.unpack("<HHI", b)
    p, q = lp1_tex._rgb565(c0), lp1_tex._rgb565(c1)
    if c0 > c1:
        pal = [p, q, [(2 * x + y) / 3 for x, y in zip(p, q)], [(x + 2 * y) / 3 for x, y in zip(p, q)]]
    else:                                               # BC1's three-colour kind; the fourth is "transparent black"
        mid = [(x + y) / 2 for x, y in zip(p, q)]
        pal = [p, q, mid, mid]
    px = [pal[(idx >> (2 * i)) & 3] for i in range(16)]
    return _alpha_block([round(c[0]) for c in px]) + _green_block([round(c[1]) for c in px])


def normal_to_bc3(tex):
    """A 2D BC1 texture (format 25) -> format 31, every mip."""
    w1, w2 = struct.unpack_from("<II", tex, 8)
    mips, w, h = (w1 >> 4) & 31, w1 >> 17, w2 & 0x1FFF
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    head = bytearray(tex[:0x14])
    struct.pack_into("<I", head, 0x10, lp1_tex.FMT_DXT5_NORMAL)
    table, body, start, seen = bytearray(), bytearray(), 0x14 + 4 * mips, {}
    for m, o in enumerate(offs):
        table += struct.pack("<I", start + len(body))
        for k in range(o, o + lp1_tex.mip_size(max(1, w >> m), max(1, h >> m), 8), 8):
            b = tex[k:k + 8]
            if b not in seen:
                seen[b] = _nm_block(b)
            body += seen[b]
    return bytes(head + table + body)


def fmt(tex):
    return struct.unpack_from("<I", tex, 0x10)[0]


def fixed(tex, slot):
    """The texture in a format its slot can use; unchanged when it is already (or when we know no conversion)."""
    if tex[:4] != b"TEX\0" or fmt(tex) in WANT[slot] or struct.unpack_from("<I", tex, 8)[0] & 15 != 2:
        return tex
    if slot == BM and fmt(tex) == lp1_tex.FMT_DXT1_LINEAR:
        return tex[:0x10] + struct.pack("<I", lp1_tex.FMT_DXT1_COLOUR) + tex[0x14:]
    if slot == NM and fmt(tex) == lp1_tex.FMT_DXT1_LINEAR:
        return normal_to_bc3(tex)
    if slot == MM:
        return lp1_tex.mask_to_bc1(tex)
    return tex


def slots(model):
    """{texture path: slot} of a scenery model's lit materials (unlit skies have only a base map)."""
    m, out = lp1_mod.Lp2Model(model), {}
    for w in m.materials:
        for s in WANT:
            t = w[FIRST_SLOT + s]
            if t and w[FIRST_SLOT + NM]:
                out.setdefault(m.textures[t - 1], s)
    return out


def fix(models, read, write=None):
    """models: the bytes of .mod files; read(path) -> bytes or None; write(path, bytes). -> [(texture, slot, format before,
    format after)] of every texture in a wrong format; after == before when there is no conversion for it."""
    done = {}
    for data in models:
        for t, s in slots(data).items():
            tex = read(t + ".tex")
            if t in done or tex is None or fmt(tex) in WANT[s]:
                continue
            new = fixed(tex, s)
            if new != tex and write:
                write(t + ".tex", new)
            done[t] = (t, s, fmt(tex), fmt(new))
    return list(done.values())


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stages", nargs="*", default=["all"])
    ap.add_argument("--out", help="lpc folder (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--check", action="store_true", help="only list what's wrong in game\\LP2, write nothing")
    a = ap.parse_args(argv)
    if a.check and a.out:
        ap.error("--check looks at game\\LP2 and writes nothing: leave --out away")
    out = os.path.abspath(a.out or GAME_LPC)
    dirs = [out, os.path.join(os.path.dirname(out), "lpc"), GAME_LPC]

    def find(rel):
        return next((p for p in (os.path.join(d, rel) for d in dirs) if os.path.exists(p)), None)

    def read(path):
        p = find(path.split("\\", 1)[1])
        return open(p, "rb").read() if p else None

    def write(path, data):
        import stage_mod
        stage_mod.write(os.path.join(out, path.split("\\", 1)[1]), data)

    names = sorted({os.path.relpath(p, d) for d in dirs for p in glob.glob(os.path.join(d, "scr", "stage*", "s*", "*.mod"))})
    if a.stages != ["all"]:
        names = [n for n in names if n.split(os.sep)[2] in a.stages]
    if not names:
        ap.error("no converted scenery for %s" % " ".join(a.stages))
    left = total = 0
    for n in names:
        r = fix([open(find(n), "rb").read()], read, None if a.check else write)
        total += len(r)
        bad = [x for x in r if x[2] == x[3]]
        left += len(bad)
        if r:
            print("%-28s %d textures in a format LP2 can't use%s" % (n, len(r), "" if a.check else ", %d fixed" % (len(r) - len(bad))))
        for x in bad:
            print("   no conversion for", x)
    print("total %d%s" % (total, "" if a.check else ", left %d" % left))
    return 1 if (a.check and total) or left else 0


if __name__ == "__main__":
    raise SystemExit(main())
