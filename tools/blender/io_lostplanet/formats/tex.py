"""LP2 / LP1 rTexture (TEX) read / write, BC1 / BC3 decode and encode, PNG and DDS files. Pure Python; uses numpy
when it is there (Blender ships it) for speed.

LP2 v0x87 header (LP2DX11.exe rTexture load 0x00544870; work\\lp1-port\\lp1_tex.py):
  +00 'TEX\\0'  +04 u32 version 0x87 (low 12 bits; 0x1000 flag on a few) | group << 24 (1 colour/normal/lightmap,
  2 masks, 0 small / UI)  +08 u32 type:4 (2 = 2D, 6 = cube, 3 = volume) | mips:5 << 4 | faces:8 << 9 | width:13 << 17
  +0C u32 height:13 | depth:13 << 13  +10 u32 format  +14 (cube) 0x6C bytes of SH floats, then u32 offsets
  [face * mips + mip] from the file start, then the data.
Formats (by block size and use; the 3 marked ? decode as BC3 and are UI / effect textures only):
  19 BC1 colour (sRGB)  23 BC3 colour (sRGB)  25 BC1 linear (masks)  30 BC1 normal  31 BC3 normal (X in alpha,
  Y in green)  32 BC3 linear (lightmaps, cubes)  37? 21? 42? 8 bpp  39 B8G8R8A8  2 RGBA16F
LP1 v0x70 header: +06 u8 type (low nibble 2 = 2D, 3 = cube; high nibble 0 linear, 2 colour, 3 normal), +08 u8 mips,
  +09 u8 faces, +0C u16 width, +0E u16 height, +14 FourCC ('DXT1' / 'DXT5' / 'DXT3' / 21 = A8R8G8B8), +18 f32[4]
  colour scale, +28 (cube) 0x6C SH, then u32 offsets, data.
"""
import math, struct, zlib

try:
    import numpy as np
except ImportError:      # pragma: no cover
    np = None

BC1_FORMATS = {19, 25, 30}
BC3_FORMATS = {23, 31, 32, 37, 21, 42}
FMT_NAMES = {19: "BC1 colour", 23: "BC3 colour", 25: "BC1 linear", 30: "BC1 normal", 31: "BC3 normal (xy in a/g)",
             32: "BC3 linear", 39: "BGRA8", 2: "RGBA16F", 21: "8bpp (BC3?)", 37: "8bpp (BC3?)", 42: "8bpp (BC3?)"}
SRGB_FORMATS = {19, 23}


class Texture:
    def __init__(self):
        self.game = 2
        self.width = self.height = 0
        self.depth = 1
        self.mips = 1
        self.faces = 1
        self.type = 2
        self.format = 19
        self.group = 1
        self.version = 0x87
        self.sh = b""
        self.levels = []          # [face][mip] -> bytes
        self.fourcc = None        # LP1
        self.scale = (1.0, 1.0, 1.0, 1.0)

    @property
    def cube(self):
        return self.type in (6, 3) and self.faces == 6 or (self.game == 1 and self.type == 3)

    def block_bytes(self):
        if self.format in BC1_FORMATS:
            return 8
        if self.format in BC3_FORMATS:
            return 16
        return None

    def level_size(self, w, h):
        bb = self.block_bytes()
        if bb:
            return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * bb
        if self.format == 39:
            return w * h * 4
        if self.format == 2:
            return w * h * 8
        raise ValueError("format %d" % self.format)


def parse(d):
    if d[:4] != b"TEX\0":
        raise ValueError("not a TEX file")
    t = Texture()
    v16 = struct.unpack_from("<H", d, 4)[0]
    if v16 == 0x70:
        return _parse_lp1(d)
    a, b, c, fmt = struct.unpack_from("<IIII", d, 4)
    t.version = a & 0xFFFFFF
    if (a & 0xFFF) not in (0x85, 0x86, 0x87):
        raise ValueError("TEX version 0x%X not supported" % (a & 0xFFF))
    t.group = a >> 24
    t.type, t.mips, t.faces, t.width = b & 15, (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF
    t.height, t.depth = c & 0x1FFF, (c >> 13) & 0x1FFF
    t.format = fmt
    p = 0x14
    if t.type == 6:
        t.sh = d[p:p + 0x6C]
        p += 0x6C
    offs = struct.unpack_from("<%dI" % (t.mips * t.faces), d, p)
    for f in range(t.faces):
        lv = []
        for m in range(t.mips):
            w, h = max(1, t.width >> m), max(1, t.height >> m)
            o = offs[f * t.mips + m]
            n = t.level_size(w, h) * (max(1, t.depth >> m) if t.type == 3 else 1)
            lv.append(d[o:o + n])
        t.levels.append(lv)
    return t


def _parse_lp1(d):
    t = Texture()
    t.game = 1
    attr, _, t.mips, t.faces = struct.unpack_from("<BBBB", d, 6)
    t.width, t.height = struct.unpack_from("<HH", d, 12)
    t.fourcc = d[20:24]
    t.scale = struct.unpack_from("<4f", d, 24)
    kind = attr >> 4
    cube = (attr & 15) == 3
    t.type = 6 if cube else 2
    if t.fourcc == b"DXT1":
        t.format = 30 if kind == 3 else (19 if kind == 2 else 25)
    elif t.fourcc in (b"DXT5", b"DXT3"):
        t.format = 31 if kind == 3 else (23 if kind == 2 else 32)
    elif t.fourcc == struct.pack("<I", 21):
        t.format = 39
    else:
        raise ValueError("LP1 texture format %r" % t.fourcc)
    p = 0x28
    if cube:
        t.sh = d[p:p + 0x6C]
        p += 0x6C
    offs = struct.unpack_from("<%dI" % (t.mips * t.faces), d, p)
    for f in range(t.faces):
        lv = []
        for m in range(t.mips):
            w, h = max(1, t.width >> m), max(1, t.height >> m)
            o = offs[f * t.mips + m]
            n = t.level_size(w, h)
            chunk = d[o:o + n]
            if t.fourcc == b"DXT3":
                chunk = _dxt3_to_dxt5(chunk)
            lv.append(chunk)
        t.levels.append(lv)
    return t


def _dxt3_to_dxt5(chunk):
    steps = [255, 0] + [((7 - i) * 255) // 7 for i in range(1, 7)]
    out = bytearray()
    for o in range(0, len(chunk) - 15, 16):
        a64 = int.from_bytes(chunk[o:o + 8], "little")
        idx = 0
        for k in range(16):
            v = ((a64 >> (4 * k)) & 15) * 17
            idx |= min(range(8), key=lambda i: abs(steps[i] - v)) << (3 * k)
        out += bytes([255, 0]) + idx.to_bytes(6, "little") + chunk[o + 8:o + 16]
    return bytes(out)


def write_lp2(t):
    """Texture -> LP2 v0x87 bytes."""
    hdr = bytearray(b"TEX\0")
    hdr += struct.pack("<I", (t.version if t.game == 2 else 0x87) | (t.group << 24))
    typ = t.type if t.game == 2 else (6 if t.faces == 6 else 2)
    hdr += struct.pack("<I", typ | (t.mips << 4) | (t.faces << 9) | (t.width << 17))
    hdr += struct.pack("<I", t.height | (max(1, t.depth) << 13))
    hdr += struct.pack("<I", t.format)
    if typ == 6:
        hdr += (t.sh or bytes(0x6C)).ljust(0x6C, b"\0")
    n = t.faces * t.mips
    start = len(hdr) + 4 * n
    table, body = bytearray(), bytearray()
    for f in range(t.faces):
        for m in range(t.mips):
            table += struct.pack("<I", start + len(body))
            body += t.levels[f][m]
    return bytes(hdr + table + body)


# ------------------------------------------------------------------ block decode
def _c565(c):
    return ((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


def decode_level(fmt, w, h, data):
    """One level -> RGBA bytes (w * h * 4), rows top to bottom."""
    if fmt == 39:
        out = bytearray(w * h * 4)
        out[0::4], out[1::4], out[2::4], out[3::4] = data[2::4][:w * h], data[1::4][:w * h], data[0::4][:w * h], data[3::4][:w * h]
        return bytes(out)
    if fmt == 2:
        vals = struct.unpack("<%de" % (w * h * 4), data[:w * h * 8])
        return bytes(max(0, min(255, int(round(_lin_to_srgb(x) * 255)))) if (i % 4) != 3 else
                     max(0, min(255, int(round(x * 255)))) for i, x in enumerate(vals))
    if fmt in BC1_FORMATS:
        return _decode_bc(w, h, data, bc1=True)
    if fmt in BC3_FORMATS:
        return _decode_bc(w, h, data, bc1=False)
    raise ValueError("texture format %d not supported" % fmt)


def _lin_to_srgb(x):
    x = max(0.0, x)
    return 12.92 * x if x <= 0.0031308 else 1.055 * x ** (1 / 2.4) - 0.055


def _decode_bc(w, h, data, bc1):
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    bs = 8 if bc1 else 16
    if np is not None:
        return _decode_bc_np(w, h, data, bc1, bw, bh, bs)
    out = bytearray(bw * 4 * bh * 4 * 4)
    W = bw * 4
    k = 0
    for by in range(bh):
        for bx in range(bw):
            blk = data[k:k + bs]
            k += bs
            if len(blk) < bs:
                break
            cb = blk if bc1 else blk[8:]
            c0, c1, bits = struct.unpack_from("<HHI", cb, 0)
            p0, p1 = _c565(c0), _c565(c1)
            if c0 > c1 or not bc1:
                pal = [p0 + (255,), p1 + (255,), tuple((2 * a + c) // 3 for a, c in zip(p0, p1)) + (255,),
                       tuple((a + 2 * c) // 3 for a, c in zip(p0, p1)) + (255,)]
            else:
                pal = [p0 + (255,), p1 + (255,), tuple((a + c) // 2 for a, c in zip(p0, p1)) + (255,), (0, 0, 0, 0)]
            if not bc1:
                a0, a1 = blk[0], blk[1]
                ab = int.from_bytes(blk[2:8], "little")
                apal = ([a0, a1] + [((6 - j) * a0 + (1 + j) * a1) // 7 for j in range(6)] if a0 > a1 else
                        [a0, a1] + [((4 - j) * a0 + (1 + j) * a1) // 5 for j in range(4)] + [0, 255])
            for i in range(16):
                x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                o = (y * W + x) * 4
                px = pal[(bits >> (2 * i)) & 3]
                out[o:o + 4] = bytes(px)
                if not bc1:
                    out[o + 3] = apal[(ab >> (3 * i)) & 7]
    if W != w or bh * 4 != h:
        out = b"".join(out[(y * W) * 4:(y * W + w) * 4] for y in range(h))
    return bytes(out)


def _decode_bc_np(w, h, data, bc1, bw, bh, bs):
    n = bw * bh
    raw = np.frombuffer(data[:n * bs].ljust(n * bs, b"\0"), dtype=np.uint8).reshape(n, bs)
    cb = raw if bc1 else raw[:, 8:]
    c0 = cb[:, 0].astype(np.uint32) | (cb[:, 1].astype(np.uint32) << 8)
    c1 = cb[:, 2].astype(np.uint32) | (cb[:, 3].astype(np.uint32) << 8)
    bits = (cb[:, 4].astype(np.uint32) | (cb[:, 5].astype(np.uint32) << 8) | (cb[:, 6].astype(np.uint32) << 16)
            | (cb[:, 7].astype(np.uint32) << 24))

    def rgb(c):
        return np.stack([((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31], 1).astype(np.int32)

    p0, p1 = rgb(c0), rgb(c1)
    four = (c0 > c1) if bc1 else np.ones(n, bool)
    p2 = np.where(four[:, None], (2 * p0 + p1) // 3, (p0 + p1) // 2)
    p3 = np.where(four[:, None], (p0 + 2 * p1) // 3, 0)
    pal = np.stack([p0, p1, p2, p3], 1)                         # n, 4, 3
    alpha = np.full((n, 4), 255, np.int32)
    if bc1:
        alpha[:, 3] = np.where(four, 255, 0)
    idx = (bits[:, None] >> (2 * np.arange(16, dtype=np.uint32))[None, :]) & 3   # n, 16
    rows = np.arange(n)[:, None]
    col = pal[rows, idx]                                         # n, 16, 3
    a = alpha[rows, idx]
    if not bc1:
        a0 = raw[:, 0].astype(np.int32)
        a1 = raw[:, 1].astype(np.int32)
        ab = np.zeros(n, np.uint64)
        for j in range(6):
            ab |= raw[:, 2 + j].astype(np.uint64) << np.uint64(8 * j)
        j = np.arange(1, 7)
        big = a0 > a1
        ap = np.zeros((n, 8), np.int32)
        ap[:, 0], ap[:, 1] = a0, a1
        ap[:, 2:8] = np.where(big[:, None], ((7 - j)[None, :] * a0[:, None] + j[None, :] * a1[:, None]) // 7, 0)
        j5 = np.arange(1, 5)
        small = ((5 - j5)[None, :] * a0[:, None] + j5[None, :] * a1[:, None]) // 5
        ap[:, 2:6] = np.where(big[:, None], ap[:, 2:6], small)
        ap[:, 6] = np.where(big, ap[:, 6], 0)
        ap[:, 7] = np.where(big, ap[:, 7], 255)
        aidx = ((ab[:, None] >> (np.uint64(3) * np.arange(16, dtype=np.uint64))[None, :]) & np.uint64(7)).astype(np.int64)
        a = ap[rows, aidx]
    img = np.concatenate([col, a[:, :, None]], 2).astype(np.uint8)  # n, 16, 4
    img = img.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)
    return img[:h, :w].tobytes()


def to_rgba(t, face=0, mip=0, normal_to_rgb=True):
    """Decode a level to (w, h, RGBA bytes). Normal maps of format 31 (X in alpha, Y in green) become ordinary
    tangent-space normal maps (R = X, G = Y, B = reconstructed Z, A = 255) when normal_to_rgb."""
    w, h = max(1, t.width >> mip), max(1, t.height >> mip)
    px = decode_level(t.format, w, h, t.levels[face][mip])
    if normal_to_rgb and t.format == 31:
        px = _nm_unpack(px)
    return w, h, px


def _nm_unpack(px):
    if np is not None:
        a = np.frombuffer(px, np.uint8).reshape(-1, 4).astype(np.float32)
        x = a[:, 3] / 127.5 - 1.0
        y = a[:, 1] / 127.5 - 1.0
        z = np.sqrt(np.clip(1.0 - x * x - y * y, 0.0, 1.0))
        out = np.stack([a[:, 3], a[:, 1], np.round((z + 1.0) * 127.5), np.full(len(a), 255.0)], 1)
        return np.clip(out, 0, 255).astype(np.uint8).tobytes()
    out = bytearray(len(px))
    for i in range(0, len(px), 4):
        x, y = px[i + 3] / 127.5 - 1, px[i + 1] / 127.5 - 1
        z = math.sqrt(max(0.0, 1 - x * x - y * y))
        out[i:i + 4] = bytes((px[i + 3], px[i + 1], max(0, min(255, int(round((z + 1) * 127.5)))), 255))
    return bytes(out)


def _nm_pack(px):
    """ordinary normal map RGBA -> LP2 format-31 layout (X in alpha, Y in green, R = B = 255)."""
    if np is not None:
        a = np.frombuffer(px, np.uint8).reshape(-1, 4).copy()
        out = np.stack([np.full(len(a), 255, np.uint8), a[:, 1], np.full(len(a), 255, np.uint8), a[:, 0]], 1)
        return out.tobytes()
    out = bytearray(len(px))
    for i in range(0, len(px), 4):
        out[i:i + 4] = bytes((255, px[i + 1], 255, px[i]))
    return bytes(out)


# ------------------------------------------------------------------ block encode (range fit, good enough for mods)
def encode_level(fmt, w, h, rgba):
    if fmt == 39:
        out = bytearray(w * h * 4)
        out[0::4], out[1::4], out[2::4], out[3::4] = rgba[2::4], rgba[1::4], rgba[0::4], rgba[3::4]
        return bytes(out)
    if fmt in BC1_FORMATS:
        return _encode_bc(w, h, rgba, bc1=True)
    if fmt in BC3_FORMATS:
        return _encode_bc(w, h, rgba, bc1=False)
    raise ValueError("can't encode texture format %d" % fmt)


def _blocks_np(w, h, rgba):
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    img = np.frombuffer(rgba, np.uint8).reshape(h, w, 4)
    pad = np.zeros((bh * 4, bw * 4, 4), np.uint8)
    pad[:h, :w] = img
    if h < bh * 4:
        pad[h:, :w] = img[h - 1:h, :, :]
    if w < bw * 4:
        pad[:, w:] = pad[:, w - 1:w]
    return pad.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * bw, 16, 4).astype(np.int32), bw, bh


def _encode_bc(w, h, rgba, bc1):
    if np is None:
        return _encode_bc_py(w, h, rgba, bc1)
    blk, bw, bh = _blocks_np(w, h, rgba)
    n = len(blk)
    rgb = blk[:, :, :3]
    # endpoints: the block's min / max along the luminance-weighted principal colour axis (bounding box ends)
    mn, mx = rgb.min(1), rgb.max(1)
    inset = (mx - mn) // 16
    mn, mx = np.clip(mn + inset, 0, 255), np.clip(mx - inset, 0, 255)
    # pick the diagonal of the box that best follows the colours (flip channels whose covariance is negative)
    c = rgb - rgb.mean(1, keepdims=True)
    lum = c[:, :, 0] * 2 + c[:, :, 1] * 4 + c[:, :, 2]
    for ch in (0, 2):
        cov = (c[:, :, ch] * lum).sum(1)
        flip = cov < 0
        a, b = mn[:, ch].copy(), mx[:, ch].copy()
        mn[:, ch] = np.where(flip, b, a)
        mx[:, ch] = np.where(flip, a, b)
    e0 = ((mx[:, 0] * 31 + 127) // 255 << 11) | ((mx[:, 1] * 63 + 127) // 255 << 5) | ((mx[:, 2] * 31 + 127) // 255)
    e1 = ((mn[:, 0] * 31 + 127) // 255 << 11) | ((mn[:, 1] * 63 + 127) // 255 << 5) | ((mn[:, 2] * 31 + 127) // 255)
    swap = e0 < e1
    e0, e1 = np.where(swap, e1, e0), np.where(swap, e0, e1)
    eq = e0 == e1
    alpha_cut = bc1 & (blk[:, :, 3] < 128).any(1) if bc1 else np.zeros(n, bool)

    def rgb565(e):
        return np.stack([((e >> 11) & 31) * 255 // 31, ((e >> 5) & 63) * 255 // 63, (e & 31) * 255 // 31], 1)

    q0, q1 = rgb565(e0), rgb565(e1)
    pal = np.stack([q0, q1, (2 * q0 + q1) // 3, (q0 + 2 * q1) // 3], 1)             # 4-colour mode
    pal3 = np.stack([q1, q0, (q0 + q1) // 2, np.zeros_like(q0)], 1)                 # 3-colour (transparent)
    use3 = alpha_cut
    P = np.where(use3[:, None, None], pal3, pal)
    d = ((rgb[:, :, None, :] - P[:, None, :, :]) ** 2).sum(3)                        # n, 16, 4
    if bc1:
        d[:, :, 3] = np.where(use3[:, None], 1 << 30, d[:, :, 3])
    idx = d.argmin(2)
    idx = np.where(eq[:, None], 0, idx)
    if bc1:
        idx = np.where(use3[:, None] & (blk[:, :, 3] < 128), 3, idx)
    bits = np.zeros(n, np.uint64)
    for i in range(16):
        bits |= idx[:, i].astype(np.uint64) << np.uint64(2 * i)
    c_lo = np.where(use3, e1, e0).astype(np.uint32)
    c_hi = np.where(use3, e0, e1).astype(np.uint32)
    colour = np.zeros((n, 8), np.uint8)
    colour[:, 0], colour[:, 1] = c_lo & 255, c_lo >> 8
    colour[:, 2], colour[:, 3] = c_hi & 255, c_hi >> 8
    for j in range(4):
        colour[:, 4 + j] = ((bits >> np.uint64(8 * j)) & np.uint64(255)).astype(np.uint8)
    if bc1:
        return colour.tobytes()
    a = blk[:, :, 3]
    a0, a1 = a.max(1), a.min(1)
    steps = np.stack([a0, a1] + [((7 - j) * a0 + j * a1) // 7 for j in range(1, 7)], 1)  # n, 8
    ai = np.abs(a[:, :, None] - steps[:, None, :]).argmin(2)
    ai = np.where((a0 == a1)[:, None], 0, ai)
    ab = np.zeros(n, np.uint64)
    for i in range(16):
        ab |= ai[:, i].astype(np.uint64) << np.uint64(3 * i)
    alpha = np.zeros((n, 8), np.uint8)
    alpha[:, 0], alpha[:, 1] = a0, a1
    for j in range(6):
        alpha[:, 2 + j] = ((ab >> np.uint64(8 * j)) & np.uint64(255)).astype(np.uint8)
    return np.concatenate([alpha, colour], 1).tobytes()


def _encode_bc_py(w, h, rgba, bc1):
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    out = bytearray()
    to565 = lambda p: ((p[0] * 31 + 127) // 255) << 11 | ((p[1] * 63 + 127) // 255) << 5 | ((p[2] * 31 + 127) // 255)
    for by in range(bh):
        for bx in range(bw):
            px = []
            for i in range(16):
                x, y = min(w - 1, bx * 4 + (i & 3)), min(h - 1, by * 4 + (i >> 2))
                o = (y * w + x) * 4
                px.append(tuple(rgba[o:o + 4]))
            lum = [p[0] * 2 + p[1] * 4 + p[2] for p in px]
            hi, lo = px[lum.index(max(lum))], px[lum.index(min(lum))]
            e0, e1 = to565(hi), to565(lo)
            if e0 < e1:
                e0, e1 = e1, e0
            q0, q1 = _c565(e0), _c565(e1)
            pal = [q0, q1, tuple((2 * a + b) // 3 for a, b in zip(q0, q1)), tuple((a + 2 * b) // 3 for a, b in zip(q0, q1))]
            bits = 0
            if e0 != e1:
                for i, p in enumerate(px):
                    bits |= min(range(4), key=lambda k: sum((pal[k][c] - p[c]) ** 2 for c in range(3))) << (2 * i)
            col = struct.pack("<HHI", e0, e1, bits)
            if bc1:
                out += col
                continue
            al = [p[3] for p in px]
            a0, a1 = max(al), min(al)
            st = [a0, a1] + [((7 - j) * a0 + j * a1) // 7 for j in range(1, 7)]
            ab = 0
            if a0 != a1:
                for i, a in enumerate(al):
                    ab |= min(range(8), key=lambda k: abs(st[k] - a)) << (3 * i)
            out += bytes((a0, a1)) + ab.to_bytes(6, "little") + col
    return bytes(out)


def _downsample(w, h, rgba):
    w2, h2 = max(1, w // 2), max(1, h // 2)
    if np is not None:
        a = np.frombuffer(rgba, np.uint8).reshape(h, w, 4).astype(np.uint32)
        if w > 1 and h > 1:
            a = (a[0::2, 0::2][:h2, :w2] + a[1::2, 0::2][:h2, :w2] + a[0::2, 1::2][:h2, :w2] + a[1::2, 1::2][:h2, :w2] + 2) // 4
        elif w > 1:
            a = (a[:, 0::2][:, :w2] + a[:, 1::2][:, :w2] + 1) // 2
        elif h > 1:
            a = (a[0::2][:h2] + a[1::2][:h2] + 1) // 2
        return w2, h2, a.astype(np.uint8).tobytes()
    out = bytearray(w2 * h2 * 4)
    for y in range(h2):
        for x in range(w2):
            for c in range(4):
                s = 0
                for dy in (0, 1):
                    for dx in (0, 1):
                        xx, yy = min(w - 1, 2 * x + dx), min(h - 1, 2 * y + dy)
                        s += rgba[(yy * w + xx) * 4 + c]
                out[(y * w2 + x) * 4 + c] = (s + 2) // 4
    return w2, h2, bytes(out)


def from_rgba(w, h, rgba, fmt=19, mips=None, group=None, like=None, normal_from_rgb=True):
    """RGBA (top row first) -> LP2 Texture. mips: count (None = LP2's rule: the chain stops at 32 px, or the count of
    `like`, the texture this one replaces, when the size matches). Normal maps (fmt 31) take an ordinary RGB
    normal map and pack X into alpha (normal_from_rgb)."""
    t = Texture()
    t.width, t.height, t.format = w, h, fmt
    t.type, t.faces = 2, 1
    if like is not None and like.width == w and like.height == h and like.game == 2:
        t.mips = like.mips if mips is None else mips
        t.group = like.group if group is None else group
        t.version = like.version
    else:
        t.mips = mips or max(1, int(math.log2(max(w, h))) - 4)
        t.group = group if group is not None else (0 if max(w, h) <= 16 else 1)
    if fmt == 31 and normal_from_rgb:
        rgba = _nm_pack(rgba)
    lv = []
    cw, ch, cur = w, h, rgba
    for m in range(t.mips):
        lv.append(encode_level(fmt, cw, ch, cur))
        if m + 1 < t.mips:
            cw, ch, cur = _downsample(cw, ch, cur)
    t.levels = [lv]
    return t


# ------------------------------------------------------------------ PNG / DDS files
def write_png(path, w, h, rgba):
    raw = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def read_png(path):
    """8-bit RGB / RGBA / grey(+alpha) / palette PNG, non-interlaced -> (w, h, RGBA bytes)."""
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    p, idat, plte, trns = 8, b"", None, None
    while p < len(d):
        n = struct.unpack_from(">I", d, p)[0]
        tag = d[p + 4:p + 8]
        body = d[p + 8:p + 8 + n]
        if tag == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat += body
        elif tag == b"PLTE":
            plte = body
        elif tag == b"tRNS":
            trns = body
        p += 12 + n
    if depth != 8 or inter:
        raise ValueError("only 8-bit non-interlaced PNGs (save as 8-bit RGBA)")
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * ch
    rows, prev = [], bytearray(stride)
    o = 0
    for _ in range(h):
        ft = raw[o]
        line = bytearray(raw[o + 1:o + 1 + stride])
        o += 1 + stride
        for i in range(stride):
            a = line[i - ch] if i >= ch else 0
            b = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if ft == 1:
                line[i] = (line[i] + a) & 255
            elif ft == 2:
                line[i] = (line[i] + b) & 255
            elif ft == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif ft == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    px = b"".join(rows)
    out = bytearray(w * h * 4)
    for i in range(w * h):
        if ctype == 6:
            out[4 * i:4 * i + 4] = px[4 * i:4 * i + 4]
        elif ctype == 2:
            out[4 * i:4 * i + 4] = px[3 * i:3 * i + 3] + b"\xff"
        elif ctype == 0:
            out[4 * i:4 * i + 4] = bytes((px[i],) * 3) + b"\xff"
        elif ctype == 4:
            out[4 * i:4 * i + 4] = bytes((px[2 * i],) * 3) + px[2 * i + 1:2 * i + 2]
        else:
            k = px[i]
            out[4 * i:4 * i + 4] = plte[3 * k:3 * k + 3] + bytes((trns[k] if trns and k < len(trns) else 255,))
    return w, h, bytes(out)


def write_dds(path, t, face=0):
    """The texture's own blocks in a DDS (legacy DXT1 / DXT5 header; one face), for tools that edit DDS directly."""
    fourcc = b"DXT1" if t.format in BC1_FORMATS else b"DXT5" if t.format in BC3_FORMATS else None
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000
    lin = len(t.levels[face][0])
    if fourcc:
        pf = struct.pack("<II4s5I", 32, 0x4, fourcc, 0, 0, 0, 0, 0)
    elif t.format == 39:
        pf = struct.pack("<II4s5I", 32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    else:
        raise ValueError("format %d has no plain DDS form" % t.format)
    hdr = b"DDS " + struct.pack("<7I", 124, flags, t.height, t.width, lin, 0, t.mips) + bytes(44) + pf
    hdr += struct.pack("<5I", 0x1000 | (0x400008 if t.mips > 1 else 0), 0, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(hdr)
        for m in range(t.mips):
            f.write(t.levels[face][m])


def read_dds(path):
    """DXT1 / DXT5 / A8R8G8B8 DDS -> (format code guess, width, height, [mip bytes])."""
    d = open(path, "rb").read()
    if d[:4] != b"DDS ":
        raise ValueError("not a DDS")
    h, w = struct.unpack_from("<II", d, 12)
    mips = max(1, struct.unpack_from("<I", d, 28)[0])
    pfflags, fourcc = struct.unpack_from("<I4s", d, 80)
    if fourcc == b"DXT1":
        fmt, bb = 19, 8
    elif fourcc in (b"DXT5", b"DXT4"):
        fmt, bb = 23, 16
    elif pfflags & 0x40:
        fmt, bb = 39, None
    else:
        raise ValueError("DDS %r: save as DXT1 / DXT5 / A8R8G8B8" % fourcc)
    o, lv = 128, []
    for m in range(mips):
        cw, ch = max(1, w >> m), max(1, h >> m)
        n = max(1, (cw + 3) // 4) * max(1, (ch + 3) // 4) * bb if bb else cw * ch * 4
        lv.append(d[o:o + n])
        o += n
    return fmt, w, h, lv
