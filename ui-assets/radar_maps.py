"""Area map pictures for the hold-Tab map (Atrium, 2026-11-02). Notes: notes\\ingame-menu.md "Tab: scoreboard + map".

Reads the player's own LP2 files and writes, per radar map movie, PNG tiles plus one index file:
  <out>\\<texture>.png      decoded map textures (flash\\cockpit\\mapdds\\RADER_MAP_*), RGBA
  <out>\\maps.txt           one line per tile: movie <TAB> png <TAB> x0 y0 x1 y1 (movie clip coordinates)

Source: each area archive nativePC\\arcXmlTmpPC\\aArea_<ep>_<ch>.arc holds its radar movie
flash\\cockpit\\radermap\\rader_map_<a>_<b> (rFlash, "CFX" = zlib GFx/SWF) and the textures it imports. In the movie a
DefineShape (tag 2) with a clipped bitmap fill (type 0x41) whose matrix places the texture: x0 = translate x, x1 = x0 +
texture width * scale x (twips / 20), same for y; the shape is placed at depth 1 with an identity matrix, so these are
the radar clip's coordinates. The game puts a world point (cm) at clip (x * s * -0.01, z * s * -0.01), s = the radar
table's scale (0x017E3D10, 0x18 per entry: area id ep<<8|area, scale, scale2, flag, movie name, angle); see
notes\\engine\\hud-flash.md "Radar / map".
Texture format 42 = BC3 holding YCbCr (alpha = Y, red = Cr, blue = Cb), 23 = BC3 RGBA (as in chapter_pictures.py).

The PNGs are derived from Capcom content: never commit them. Stdlib only.
  python -I radar_maps.py [--lp2 <nativePC>] [--out <dir>] [--force]
Stops cleanly between archives when work\\STOP exists.
"""
import argparse, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.append(os.path.join(WORK, "lp1-port"))
import lpcio  # noqa: E402
TEXTURE, FLASH = 0x241F5DEB, 0x20FA758C


def arc_entries(path, want):
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"ARC\0":
        return {}
    out = {}
    for i in range(struct.unpack_from("<H", d, 6)[0]):
        o = 8 + 0x50 * i
        name = d[o:o + 64].split(b"\0")[0].decode("latin1")
        typ, csize, size, off = struct.unpack_from("<IIII", d, o + 64)
        if not want(name, typ):
            continue
        raw = d[off:off + csize]
        try:
            out[(name, typ)] = zlib.decompress(raw)
        except zlib.error:
            out[(name, typ)] = raw
    return out


def _c565(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def bc3_decode(d, off, w, h):
    px = bytearray(w * h * 4)
    bw = (w + 3) // 4
    for by in range((h + 3) // 4):
        for bx in range(bw):
            o = off + (by * bw + bx) * 16
            a0, a1 = d[o], d[o + 1]
            abits = int.from_bytes(d[o + 2:o + 8], "little")
            ap = [a0, a1] + ([((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)] if a0 > a1 else
                             [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255])
            c0, c1, bits = struct.unpack_from("<HHI", d, o + 8)
            p0, p1 = _c565(c0), _c565(c1)
            pal = [p0, p1, tuple((2 * a + b) // 3 for a, b in zip(p0, p1)), tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))]
            for k in range(16):
                x, y = bx * 4 + (k & 3), by * 4 + (k >> 2)
                if x < w and y < h:
                    i = (y * w + x) * 4
                    px[i:i + 3] = bytes(pal[(bits >> (2 * k)) & 3])
                    px[i + 3] = ap[(abits >> (3 * k)) & 7]
    return px


def bc1_decode(d, off, w, h):
    px = bytearray(w * h * 4)
    bw = (w + 3) // 4
    for by in range((h + 3) // 4):
        for bx in range(bw):
            o = off + (by * bw + bx) * 8
            c0, c1, bits = struct.unpack_from("<HHI", d, o)
            p0, p1 = _c565(c0), _c565(c1)
            if c0 > c1:
                pal = [p0 + (255,), p1 + (255,), tuple((2 * a + b) // 3 for a, b in zip(p0, p1)) + (255,),
                       tuple((a + 2 * b) // 3 for a, b in zip(p0, p1)) + (255,)]
            else:
                pal = [p0 + (255,), p1 + (255,), tuple((a + b) // 2 for a, b in zip(p0, p1)) + (255,), (0, 0, 0, 0)]
            for k in range(16):
                x, y = bx * 4 + (k & 3), by * 4 + (k >> 2)
                if x < w and y < h:
                    i = (y * w + x) * 4
                    px[i:i + 4] = bytes(pal[(bits >> (2 * k)) & 3])
    return px


def _np_blocks(d, off, w, h, bs):
    import numpy as np
    bw, bh = (w + 3) // 4, (h + 3) // 4
    return np, bw, bh, np.frombuffer(d, dtype=np.uint8, count=bw * bh * bs, offset=off).reshape(bw * bh, bs)


def _np_pal(np, a, three):
    """palette (n, 4, 4) rgba of BC colour halves a (n, 8); three: BC1's 3-colour mode (c0 <= c1)"""
    c0 = a[:, 0].astype(np.int64) | (a[:, 1].astype(np.int64) << 8)
    c1 = a[:, 2].astype(np.int64) | (a[:, 3].astype(np.int64) << 8)
    c565 = lambda c: np.stack([((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31], -1)
    p0, p1 = c565(c0), c565(c1)
    p2, p3 = (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3
    a255 = np.full((len(a), 1), 255, np.int64)
    pal = np.stack([np.concatenate([p, a255], 1) for p in (p0, p1, p2, p3)], 1)
    if three:
        m = (c0 <= c1)
        pal[m, 2, :3] = (p0[m] + p1[m]) // 2
        pal[m, 3] = 0
    bits = a[:, 4:8].copy().view("<u4").reshape(-1).astype(np.int64)
    idx = (bits[:, None] >> (2 * np.arange(16))) & 3
    return np.take_along_axis(pal, idx[:, :, None], axis=1)          # (n, 16, 4)


def _np_unblock(np, px, w, h, bw, bh):
    g = px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w]
    return bytearray(np.ascontiguousarray(g, dtype=np.uint8).tobytes())


def bc3_decode_np(d, off, w, h):
    """= bc3_decode (FastConv 2026-12-04: numpy, same bytes)"""
    np, bw, bh, a = _np_blocks(d, off, w, h, 16)
    px = _np_pal(np, a[:, 8:16], False)
    a0, a1 = a[:, 0].astype(np.int64)[:, None], a[:, 1].astype(np.int64)[:, None]
    i7, i5 = np.arange(1, 7), np.arange(1, 5)
    n = len(a)
    lut = np.where(a0 > a1, np.concatenate([a0, a1, ((7 - i7) * a0 + i7 * a1) // 7], 1),
                   np.concatenate([a0, a1, ((5 - i5) * a0 + i5 * a1) // 5, np.zeros((n, 1), np.int64),
                                   np.full((n, 1), 255, np.int64)], 1))
    ab = np.zeros(n, np.int64)
    for k in range(6):
        ab |= a[:, 2 + k].astype(np.int64) << (8 * k)
    px[:, :, 3] = np.take_along_axis(lut, (ab[:, None] >> (3 * np.arange(16))) & 7, axis=1)
    return _np_unblock(np, px, w, h, bw, bh)


def bc1_decode_np(d, off, w, h):
    """= bc1_decode (numpy, same bytes)"""
    np, bw, bh, a = _np_blocks(d, off, w, h, 8)
    return _np_unblock(np, _np_pal(np, a, True), w, h, bw, bh)


def ycbcr_np(px):
    """= tex_rgba's format-42 loop (numpy, same bytes)"""
    import numpy as np
    a = np.frombuffer(bytes(px), dtype=np.uint8).reshape(-1, 4).astype(np.int64)
    cr, lum, cb = a[:, 0] - 128, a[:, 3], a[:, 2] - 128
    cl = lambda v: np.where(v < 0, 0, np.where(v > 255, 255, np.trunc(np.clip(v, 0, 255)))).astype(np.uint8)
    out = np.stack([cl(lum + 1.402 * cr), cl(lum - 0.344 * cb - 0.714 * cr), cl(lum + 1.772 * cb),
                    np.full(len(a), 255, np.uint8)], 1)
    return bytearray(out.tobytes())


try:   # FastConv 2026-12-04: numpy when there is one (build_all / the kit); the loops above otherwise
    if os.environ.get("LPC_PURE_PYTHON") == "1":
        raise ImportError
    import numpy  # noqa: F401
    _FAST = True
except ImportError:
    _FAST = False


def tex_rgba(tex):
    a, b, fmt = struct.unpack_from("<III", tex, 8)
    w, h = (a >> 17) & 0x1FFF, b & 0x1FFF
    off = struct.unpack_from("<I", tex, 0x14)[0]
    if fmt not in (42, 23, 21, 19, 20):
        raise ValueError("texture format %d not handled" % fmt)
    if len(tex) - off < w * h:  # half a byte per pixel: BC1 (DXT1); seen as format 21
        px = (bc1_decode_np if _FAST else bc1_decode)(tex, off, w, h)
        return w, h, px
    px = (bc3_decode_np if _FAST else bc3_decode)(tex, off, w, h)
    if fmt == 42 and _FAST:
        return w, h, ycbcr_np(px)
    if fmt == 42:
        cl = lambda v: 0 if v < 0 else 255 if v > 255 else int(v)
        for i in range(0, len(px), 4):
            cr, lum, cb = px[i] - 128, px[i + 3], px[i + 2] - 128
            px[i:i + 4] = bytes((cl(lum + 1.402 * cr), cl(lum - 0.344 * cb - 0.714 * cr), cl(lum + 1.772 * cb), 255))
    return w, h, px


def write_png(path, w, h, px):
    raw = b"".join(b"\0" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    with lpcio.open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


class Bits:
    def __init__(s, d, p): s.d, s.p = d, p * 8
    def u(s, n):
        v = 0
        for _ in range(n):
            v = (v << 1) | ((s.d[s.p >> 3] >> (7 - (s.p & 7))) & 1); s.p += 1
        return v
    def s(s, n):
        v = s.u(n)
        return v - (1 << n) if n and v & (1 << (n - 1)) else v
    def byte(s): return (s.p + 7) >> 3


def rect(b):
    n = b.u(5)
    return [b.s(n) / 20 for _ in range(4)]


def matrix(b):
    sx = sy = 1.0
    if b.u(1):
        n = b.u(5); sx = b.s(n) / 65536; sy = b.s(n) / 65536
    if b.u(1):
        n = b.u(5); b.s(n); b.s(n)  # rotate/skew: not used by the map movies
    n = b.u(5)
    return sx, sy, b.s(n) / 20, b.s(n) / 20


def movie_tiles(gfx):
    """[(texture file name, x0, y0, x1, y1)] in clip coordinates (bitmap pixel = (scale/20) units)."""
    body = zlib.decompress(gfx[8:]) if gfx[:1] == b"C" else gfx[8:]
    b = Bits(body, 0); rect(b); p = b.byte() + 4
    images, tiles = {}, []
    while p < len(body):
        cl = struct.unpack_from("<H", body, p)[0]; p += 2
        code, ln = cl >> 6, cl & 0x3F
        if ln == 0x3F:
            ln = struct.unpack_from("<I", body, p)[0]; p += 4
        t = body[p:p + ln]
        if code == 0:
            break
        if code == 1001:  # GFx DefineExternalImage2: id, ..., names
            cid = struct.unpack_from("<H", t, 0)[0]
            s = t.split(b"\\")[-1].split(b"\0")[0].decode("latin1", "replace")
            images[cid] = s.rsplit(".", 1)[0]
        elif code in (2, 22, 32, 83):
            bb = Bits(t, 2); rect(bb); q = bb.byte()
            for _ in range(t[q] if t[q] != 0xFF else 0):
                ft = t[q + 1]; q += 2
                if ft in (0x40, 0x41, 0x42, 0x43):
                    bid = struct.unpack_from("<H", t, q)[0]
                    mb = Bits(t, q + 2); sx, sy, tx, ty = matrix(mb); q = mb.byte() - 1
                    if bid in images:
                        tiles.append((images[bid], sx / 20, sy / 20, tx, ty))
                elif ft == 0:
                    q += 4 if code >= 32 else 3
                    q -= 1
                else:
                    break
        p += ln
    return tiles


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lp2", default=os.path.join(ROOT, "game", "LP2", "nativePC"))
    ap.add_argument("--out", default=None)
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    out = a.out or os.path.join(a.lp2, "lpc", "ui", "maps")
    os.makedirs(out, exist_ok=True)
    src = os.path.join(a.lp2, "arcXmlTmpPC")
    lines, done = [], set()
    for f in sorted(os.listdir(src)):
        if not (f.startswith("aArea_") and f.endswith(".arc")):
            continue
        if os.path.exists(os.path.join(WORK, "STOP")):
            print("STOP file: stopping"); break
        ents = arc_entries(os.path.join(src, f), lambda n, t: ("radermap" in n and t == FLASH) or ("mapdds" in n and t == TEXTURE))
        texs = {n.split("\\")[-1].upper(): d for (n, t), d in ents.items() if t == TEXTURE}
        for (n, t), d in ents.items():
            if t != FLASH:
                continue
            movie = n.split("\\")[-1]
            if movie in done:
                continue
            for name, sx, sy, tx, ty in movie_tiles(d):
                tex = texs.get(name.upper())
                if not tex:
                    continue
                try:
                    w, h, px = tex_rgba(tex)
                except ValueError as e:
                    print("%s: %s skipped (%s)" % (movie, name, e)); continue
                png = name + ".png"
                if a.force or not os.path.exists(os.path.join(out, png)):
                    write_png(os.path.join(out, png), w, h, px)
                lines.append("%s\t%s\t%.1f %.1f %.1f %.1f" % (movie, png, tx, ty, tx + w * sx, ty + h * sy))
                done.add(movie)
                print("%s: %s %dx%d at %.0f,%.0f scale %.3f,%.3f (%s)" % (movie, name, w, h, tx, ty, sx, sy, f))
    with lpcio.open(os.path.join(out, "maps.txt"), "w") as fh:
        fh.write("# movie\tpng\tx0 y0 x1 y1 (radar clip coordinates; world cm -> clip: x * scale * -0.01, z * scale * -0.01)\n")
        fh.write("\n".join(lines) + "\n")
    print("%d tiles from %d movies -> %s" % (len(lines), len(done), out))


if __name__ == "__main__":
    main()
