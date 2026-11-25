"""Cine2 2026-11-08: minimal DXT1 / DXT5 (BC1 / BC3) decoder and encoder for small UI pictures (Python 3 stdlib).
decode(fourcc, w, h, data) -> bytearray RGBA (w*h*4); encode_dxt5(w, h, rgba) -> bytes (simple min/max endpoints)."""
import struct


def _565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return (r * 255 // 31, g * 255 // 63, b * 255 // 31)


def _colour_block(b, out, w, x0, y0, dxt1):
    c0, c1, bits = struct.unpack_from("<HHI", b, 0)
    p0, p1 = _565(c0), _565(c1)
    if c0 > c1 or not dxt1:
        pal = [p0 + (255,), p1 + (255,), tuple((2 * a + c) // 3 for a, c in zip(p0, p1)) + (255,),
               tuple((a + 2 * c) // 3 for a, c in zip(p0, p1)) + (255,)]
    else:
        pal = [p0 + (255,), p1 + (255,), tuple((a + c) // 2 for a, c in zip(p0, p1)) + (255,), (0, 0, 0, 0)]
    for i in range(16):
        x, y = x0 + (i & 3), y0 + (i >> 2)
        o = (y * w + x) * 4
        if 0 <= o < len(out):
            out[o:o + 4] = bytes(pal[(bits >> (2 * i)) & 3])


def _alpha_block(b, out, w, x0, y0):
    a0, a1 = b[0], b[1]
    bits = int.from_bytes(b[2:8], "little")
    if a0 > a1:
        pal = [a0, a1] + [((6 - k) * a0 + (1 + k) * a1) // 7 for k in range(6)]
    else:
        pal = [a0, a1] + [((4 - k) * a0 + (1 + k) * a1) // 5 for k in range(4)] + [0, 255]
    for i in range(16):
        x, y = x0 + (i & 3), y0 + (i >> 2)
        o = (y * w + x) * 4 + 3
        if 0 <= o < len(out):
            out[o] = pal[(bits >> (3 * i)) & 7]


def decode(fourcc, w, h, data):
    out = bytearray(w * h * 4)
    dxt1 = fourcc in ("DXT1", 19, 25)
    bs = 8 if dxt1 else 16
    k = 0
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            blk = data[k:k + bs]
            k += bs
            if len(blk) < bs:
                return out
            if dxt1:
                _colour_block(blk, out, w, bx, by, True)
            else:
                _colour_block(blk[8:], out, w, bx, by, False)
                _alpha_block(blk[:8], out, w, bx, by)
    return out


def _to565(p):
    return ((p[0] * 31 + 127) // 255) << 11 | ((p[1] * 63 + 127) // 255) << 5 | ((p[2] * 31 + 127) // 255)


def encode_dxt5(w, h, rgba):
    """DXT5 blocks (w, h multiples of 4): colour endpoints = the brightest / darkest opaque-ish pixel, alpha min / max."""
    out = bytearray()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            px = [rgba[((by + (i >> 2)) * w + bx + (i & 3)) * 4:((by + (i >> 2)) * w + bx + (i & 3)) * 4 + 4] for i in range(16)]
            al = [p[3] for p in px]
            a0, a1 = max(al), min(al)
            if a0 == a1:
                abits = 0
            else:
                pal = [a0, a1] + [((6 - k) * a0 + (1 + k) * a1) // 7 for k in range(6)]
                abits = 0
                for i, a in enumerate(al):
                    j = min(range(8), key=lambda q: abs(pal[q] - a))
                    abits |= j << (3 * i)
            lum = [p[0] * 3 + p[1] * 6 + p[2] for p in px]
            hi, lo = px[lum.index(max(lum))], px[lum.index(min(lum))]
            c0, c1 = _to565(hi), _to565(lo)
            if c0 < c1:
                c0, c1, hi, lo = c1, c0, lo, hi
            cpal = [_565(c0), _565(c1)]
            cpal += [tuple((2 * a + c) // 3 for a, c in zip(cpal[0], cpal[1])), tuple((a + 2 * c) // 3 for a, c in zip(cpal[0], cpal[1]))]
            cbits = 0
            if c0 != c1:
                for i, p in enumerate(px):
                    j = min(range(4), key=lambda q: sum((p[t] - cpal[q][t]) ** 2 for t in range(3)))
                    cbits |= j << (2 * i)
            out += bytes([a0, a1]) + abits.to_bytes(6, "little") + struct.pack("<HHI", c0, c1, cbits)
    return bytes(out)
