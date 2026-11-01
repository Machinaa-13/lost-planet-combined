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
    raise ValueError("unsupported LP1 texture format %r attr %02x" % (fourcc, attr))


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
                lp2_format=fmt, scale=[round(s, 4) for s in scale], scale_lost=scale[:3] != (1.0, 1.0, 1.0))
    return bytes(hdr + table + body), info


def parse_lp2(d):
    """Minimal LP2 header reader (used to self-check converter output)."""
    a, b, c, fmt = struct.unpack_from("<IIII", d, 4)
    return dict(version=a & 0xFFFF, group=a >> 24, type=b & 15, mips=(b >> 4) & 31, faces=(b >> 9) & 0xFF,
                w=(b >> 17) & 0x1FFF, h=c & 0x1FFF, depth=(c >> 13) & 0x1FFF, format=fmt)


if __name__ == "__main__":
    # python lp1_tex.py in.tex out.tex   (raw LP1 rTexture file -> LP2 file)
    src, dst = sys.argv[1], sys.argv[2]
    out, info = convert(open(src, "rb").read(), os.path.basename(src))
    open(dst, "wb").write(out)
    print(info, parse_lp2(out))
