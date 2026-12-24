"""LP1 TEX (version 0x70) -> LP2 TEX (version 0x87). Python 3 stdlib only.

Pixel data is copied unchanged (both games store plain DXT1/DXT5 blocks, mip-major per face, offsets from the file
start). Only the header is rewritten.

LP1 v0x70 header (LostPlanetDX10.exe rTexture load 0x004B9420 checks 'TEX\\0' and version 0x70):
  +00 'TEX\\0'  +04 u16 version 0x70  +06 u8 type (low nibble 2 = 2D, 3 = cube; high nibble 0 linear, 2 colour, 3 normal)
  +07 u8 0  +08 u8 mipCount  +09 u8 faceCount  +0A u16 0  +0C u16 width  +0E u16 height  +10 u32 depth (0)
  +14 FourCC ('DXT1' / 'DXT5')  +18 f32[4] colour scale (1,1,1,1 normally; lightmaps carry an intensity, e.g. 0.83)
  +28 (cube only) 0x6C bytes of spherical-harmonics floats   then u32 offsets[mip * face], then data.

LP2 v0x87 header (LP2DX11.exe rTexture load 0x00544870 accepts 0x85/0x86/0x87):
  +00 'TEX\\0'
  +04 u32: version 0x87 | u8 0 << 16 | u8 group << 24   (group: 1 scenery colour/normal/lightmap, 2 MM masks, 0 small/ui)
  +08 u32: type:4 (2 = 2D, 6 = cube) | mips:5 << 4 | faces:8 << 9 | width:13 << 17
  +0C u32: height:13 | depth:13 << 13 (1)
  +10 u32 format (see FORMATS)
  +14 (cube only) 0x6C bytes SH floats   then u32 offsets[mip * face], then data.
LP2 mip chains stop at 32 px (1024 -> 6 levels); we keep the same rule.
"""
import math, os, struct, sys
import lpcio

# LP2 format codes, inferred from LP2 samples by size-per-pixel, block contents and name suffix
# (19/23/25/31/32 cover every scenery texture in aArea_1_01). Ask the main session to confirm against the
# LP2 format table if anything renders wrong (see notes\lp1-map-test.md, questions).
FMT_DXT1_COLOUR = 19   # *_BM, DXT1, sRGB colour
FMT_DXT5_COLOUR = 23   # *_BM with alpha
FMT_DXT1_LINEAR = 25   # *_MM / *_AM / *_SM masks
FMT_DXT5_NORMAL = 31   # *_NM, DXT5 with X in alpha, Y in green (R = B = 1 in both games)
FMT_DXT5_LIGHT = 32    # *_LM lightmaps and *_CM cube maps
FMT_BGRA8 = 39         # uncompressed D3DFMT_A8R8G8B8 (FourCC field = 21), e.g. s211's sky; DXGI B8G8R8A8 (job 06)
D3DFMT_A8R8G8B8 = struct.pack("<I", 21)


def lp2_format(fourcc, attr, name):
    kind = attr >> 4
    n = name.upper()
    if fourcc == D3DFMT_A8R8G8B8:
        return FMT_BGRA8
    if fourcc == b"DXT1":
        return FMT_DXT1_COLOUR if kind == 2 else FMT_DXT1_LINEAR
    if fourcc == b"DXT5":
        if kind == 3:
            return FMT_DXT5_NORMAL
        if "_LM" in n or (attr & 15) == 3:
            return FMT_DXT5_LIGHT
        return FMT_DXT5_COLOUR
    if fourcc == b"DXT3":                       # Cine2 2026-11-06: transcoded to BC3 in convert (dxt3_to_dxt5)
        return FMT_DXT5_LIGHT if "_LM" in n else FMT_DXT5_COLOUR   # as DXT5 below (no DXT3 normal maps in LP1)
    raise ValueError("unsupported LP1 texture format %r attr %02x" % (fourcc, attr))


# Cine2 2026-11-06 (d11x00 / d70000's omc701_MM): LP1 has a few DXT3 (BC2, explicit 4-bit alpha) textures; we write BC3:
# the colour block is the same, the alpha block uses a0 = 255, a1 = 0 (8-step mode: 255, 0, 6 steps between) with each
# 4-bit alpha mapped to the nearest step (error <= 18 of 255).
_BC3_STEPS = [255, 0] + [((7 - i) * 255) // 7 for i in range(1, 7)]


def _dxt3_block_to_dxt5(b):
    a64 = int.from_bytes(b[0:8], "little")
    idx = 0
    for k in range(16):
        v = ((a64 >> (4 * k)) & 15) * 17
        best = min(range(8), key=lambda i: abs(_BC3_STEPS[i] - v))
        idx |= best << (3 * k)
    return bytes([255, 0]) + idx.to_bytes(6, "little") + b[8:16]


def dxt3_to_dxt5(chunk):
    return b"".join(_dxt3_block_to_dxt5(chunk[o:o + 16]) for o in range(0, len(chunk) - 15, 16))


def group_for(name, w, h):
    n = name.upper()
    if max(w, h) <= 16:
        return 0
    if "_MM" in n:
        return 2
    return 1


def block_bytes(fourcc):
    if fourcc == D3DFMT_A8R8G8B8:
        return 64          # a 4x4 "block" of 4-byte pixels, so mip_size gives w * h * 4
    return 8 if fourcc == b"DXT1" else 16


def mip_size(w, h, bb):
    return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * bb


# Shell 2026-11-03 (s111's invisible hive dome): LP2 draws nothing for a scenery mesh whose material's environment cube
# (_CM slot) is a BC1 cube map (format 19/25). LP1 has DXT1 cubes (s111's `cube_CM`, 64 px); every LP2 cube is BC3
# (format 32). So DXT1 cubes become BC3: an opaque alpha block in front of each colour block. Colour blocks in
# 4-colour mode (c0 > c1) mean the same in BC3; 3-colour blocks (c0 <= c1) are decoded and re-encoded.
def _rgb565(c):
    return ((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def _bc1_to_bc3_block(b):
    c0, c1, bits = struct.unpack_from("<HHI", b, 0)
    alpha = b"\xff\xff" + bytes(6)                      # a0 = a1 = 255, all indices 0: opaque
    if c0 > c1:
        return alpha + b[:8]
    p0, p1 = _rgb565(c0), _rgb565(c1)
    pal = [p0, p1, tuple((x + y) // 2 for x, y in zip(p0, p1)), (0, 0, 0)]
    px = [pal[(bits >> (2 * i)) & 3] for i in range(16)]
    if len(set(px)) == 1:
        return alpha + struct.pack("<HHI", c0, c0, 0)
    lum = [r * 3 + g * 6 + bb for r, g, bb in px]
    hi, lo = px[lum.index(max(lum))], px[lum.index(min(lum))]
    to565 = lambda r, g, bb: ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((bb * 31 + 127) // 255)
    e0, e1 = to565(*hi), to565(*lo)
    if e0 < e1:
        e0, e1 = e1, e0
    if e0 == e1:
        return alpha + struct.pack("<HHI", e0, e1, 0)
    q0, q1 = _rgb565(e0), _rgb565(e1)
    qp = [q0, q1, tuple((2 * x + y) // 3 for x, y in zip(q0, q1)), tuple((x + 2 * y) // 3 for x, y in zip(q0, q1))]
    nb = 0
    for i, (r, g, bb) in enumerate(px):
        nb |= min(range(4), key=lambda k: (qp[k][0] - r) ** 2 + (qp[k][1] - g) ** 2 + (qp[k][2] - bb) ** 2) << (2 * i)
    return alpha + struct.pack("<HHI", e0, e1, nb)


def bc1_to_bc3(data):
    return b"".join(_bc1_to_bc3_block(data[i:i + 8]) for i in range(0, len(data) - 7, 8))


def mask_to_bc1(tex):
    """Hair1 2026-12-22 (Gale had no hair in d22x00 / d22x01 / d22x02): a converted mask (_MM) in DXT5 (format 23) -> BC1
    (format 25, what LP2's own masks and every other LP1 character's use). LP2 draws nothing for a see-through
    material (word 0 low byte 0x03) with a format-23 mask, whatever its alpha (tested on hm84 with alpha 255 everywhere:
    still nothing; the same mask on an opaque material 0x43 draws). Colours stay the same: a BC3 colour block is
    always the 4-colour kind, so the end points are ordered c0 > c1 with the indices swapped to match. Other formats come back unchanged."""
    if tex[:4] != b"TEX\0" or struct.unpack_from("<I", tex, 0x10)[0] != FMT_DXT5_COLOUR:
        return tex
    w1, w2 = struct.unpack_from("<II", tex, 8)
    if w1 & 15 != 2:                                      # 2D textures only
        return tex
    mips, w, h = (w1 >> 4) & 31, w1 >> 17, w2 & 0x1FFF
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    out = bytearray(tex[:0x14])
    struct.pack_into("<I", out, 0x10, FMT_DXT1_LINEAR)
    table, body = bytearray(), bytearray()
    start = 0x14 + 4 * mips
    for m, o in enumerate(offs):
        table += struct.pack("<I", start + len(body))
        for b in range(o, o + mip_size(max(1, w >> m), max(1, h >> m), 16), 16):
            c0, c1, idx = struct.unpack_from("<HHI", tex, b + 8)
            if c0 < c1:
                c0, c1, idx = c1, c0, idx ^ 0x55555555    # 0 <-> 1, 2 <-> 3
            elif c0 == c1:
                idx = 0                                   # one colour (index 3 would be black in BC1's 3-colour kind)
            body += struct.pack("<HHI", c0, c1, idx)
    return bytes(out + table + body)


def fix_clear_masks(files):
    """files: {file name: bytes} of one converted model folder (.mod and .tex). The masks its see-through materials use
    become BC1 (mask_to_bc1), in place. Returns the names changed."""
    done = []
    for d in [v for k, v in files.items() if k.lower().endswith(".mod")]:
        h = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)     # h[3] materials, h[8] textures, h[12] their offset
        nt, o = h[8], h[12]
        names = [d[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(nt)]
        for k in range(h[3]):
            w = struct.unpack_from("<12I", d, o + 64 * nt + 0xA0 * k)
            if (w[0] & 0xFF) not in (0x03, 0x83):
                continue
            for t in w[3:12]:
                fn = names[t - 1].split("\\")[-1] + ".tex" if 0 < t <= nt else ""
                if "_MM" in fn.upper() and fn in files and mask_to_bc1(files[fn]) != files[fn]:
                    files[fn] = mask_to_bc1(files[fn])
                    done.append(fn)
    return done


def convert(d, name=""):
    if d[:4] != b"TEX\0" or struct.unpack_from("<H", d, 4)[0] != 0x70:
        raise ValueError("not an LP1 v0x70 texture")
    attr, _, mips, faces = struct.unpack_from("<BBBB", d, 6)
    w, h, depth = struct.unpack_from("<HHI", d, 12)
    fourcc = d[20:24]
    scale = struct.unpack_from("<4f", d, 24)
    cube = (attr & 15) == 3
    p = 0x28
    sh = b""
    if cube:
        sh = d[p:p + 0x6C]
        p += 0x6C
    offs = struct.unpack_from("<%dI" % (mips * faces), d, p)
    bb = block_bytes(fourcc)
    fmt = lp2_format(fourcc, attr, name)
    # LP2 rule: chain ends at 32 px; cube maps keep one level
    want = 1 if cube else max(1, int(math.log2(max(w, h))) - 4)
    want = min(want, mips)
    # gather per face, per mip
    chunks = []
    for f in range(faces):
        for m in range(want):
            o = offs[f * mips + m]
            chunks.append(d[o:o + mip_size(max(1, w >> m), max(1, h >> m), bb)])
    if fourcc == b"DXT3":                                 # Cine2 2026-11-06
        chunks = [dxt3_to_dxt5(c) for c in chunks]
    cube_bc1 = cube and fourcc == b"DXT1"
    if cube_bc1:                                         # Shell 2026-11-03: LP2 can't use BC1 cubes (see bc1_to_bc3)
        chunks = [bc1_to_bc3(c) for c in chunks]
        fmt = FMT_DXT5_LIGHT
    hdr = bytearray(b"TEX\0")
    hdr += struct.pack("<I", 0x87 | ((0 if cube or want == 1 else group_for(name, w, h)) << 24))  # LP2 cube maps and one-mip (NOMIP) textures use size shift 0
    hdr += struct.pack("<I", (6 if cube else 2) | (want << 4) | (faces << 9) | (w << 17))
    hdr += struct.pack("<I", h | (max(1, depth) << 13))
    hdr += struct.pack("<I", fmt)
    hdr += sh
    data_start = len(hdr) + 4 * len(chunks)
    table, body = bytearray(), bytearray()
    for c in chunks:
        table += struct.pack("<I", data_start + len(body))
        body += c
    info = dict(w=w, h=h, mips_in=mips, mips_out=want, faces=faces, fourcc=fourcc.decode("latin1") if fourcc[:3].isalnum() else "A8R8G8B8", attr="%02x" % attr,
                lp2_format=fmt, scale=[round(s, 4) for s in scale], scale_lost=scale[:3] != (1.0, 1.0, 1.0),
                cube_bc1_to_bc3=cube_bc1)
    return bytes(hdr + table + body), info


def parse_lp2(d):
    """Minimal LP2 header reader (used to self-check converter output)."""
    a, b, c, fmt = struct.unpack_from("<IIII", d, 4)
    return dict(version=a & 0xFFFF, group=a >> 24, type=b & 15, mips=(b >> 4) & 31, faces=(b >> 9) & 0xFF,
                w=(b >> 17) & 0x1FFF, h=c & 0x1FFF, depth=(c >> 13) & 0x1FFF, format=fmt)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    # python lp1_tex.py in.tex out.tex   (raw LP1 rTexture file -> LP2 file)
    src, dst = sys.argv[1], sys.argv[2]
    out, info = convert(open(src, "rb").read(), os.path.basename(src))
    lpcio.write(dst, out)
    print(info, parse_lp2(out))
