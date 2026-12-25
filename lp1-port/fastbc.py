r"""numpy versions of stage_mod's pure-Python BC1 / BC3 block code (FastConv, 2026-12-04).

Every function here gives exactly the bytes / values of the stage_mod.py function it replaces (same integer rounding,
same first-index tie breaks, the same float64 operations in the same order). Checked by fastbc_check.py against the
pure-Python originals.

  decode_bc1(raw, n)        -> rgb (n, 16, 3) int64, alpha (n, 16) int64 (255)      = stage_mod._dxt1_block per block
  decode_bc3(raw, n)        -> rgb (n, 16, 3) int64, alpha (n, 16) int64            = stage_mod._dxt5_block per block
  encode_bc1(px)            px (n, 16, 3) int -> bytes (8 per block)                = stage_mod._dxt1_encode per block
"""
import os
import numpy as np
import bakecache

_SH = np.arange(16, dtype=np.uint64)


def _c565(c):
    """c: int64 array -> (..., 3) int64, the same as stage_mod._c565"""
    return np.stack([(c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31], axis=-1)


def _colour_part(c0, c1, bits, four_only):
    """palette (n, 4, 3) and index (n, 16) of BC colour blocks. four_only: BC3's colour half (always 4-colour mode
    in stage_mod._dxt5_block)."""
    p0, p1 = _c565(c0), _c565(c1)
    p2 = (2 * p0 + p1) // 3
    p3 = (p0 + 2 * p1) // 3
    if not four_only:
        three = (c0 <= c1)[:, None]
        p2 = np.where(three, (p0 + p1) // 2, p2)
        p3 = np.where(three, 0, p3)
    pal = np.stack([p0, p1, p2, p3], axis=1)
    idx = ((bits[:, None].astype(np.uint64) >> (2 * _SH)) & 3).astype(np.int64)
    return pal, idx


def decode_bc1(raw, n, offset=0):
    a = np.frombuffer(raw, dtype=np.uint8, count=8 * n, offset=offset).reshape(n, 8)
    c0 = a[:, 0].astype(np.int64) | (a[:, 1].astype(np.int64) << 8)
    c1 = a[:, 2].astype(np.int64) | (a[:, 3].astype(np.int64) << 8)
    bits = a[:, 4:8].copy().view("<u4").reshape(n)
    pal, idx = _colour_part(c0, c1, bits, False)
    rgb = np.take_along_axis(pal, idx[:, :, None], axis=1)
    return rgb, np.full((n, 16), 255, dtype=np.int64)


def decode_bc3(raw, n, offset=0, colour=True):
    a = np.frombuffer(raw, dtype=np.uint8, count=16 * n, offset=offset).reshape(n, 16)
    a0 = a[:, 0].astype(np.int64)
    a1 = a[:, 1].astype(np.int64)
    i = np.arange(1, 7, dtype=np.int64)
    al8 = ((7 - i) * a0[:, None] + i * a1[:, None]) // 7                       # a0 > a1
    i5 = np.arange(1, 5, dtype=np.int64)
    al6 = ((5 - i5) * a0[:, None] + i5 * a1[:, None]) // 5                     # a0 <= a1, then 0, 255
    al6 = np.concatenate([al6, np.zeros((n, 1), np.int64), np.full((n, 1), 255, np.int64)], axis=1)
    lut = np.concatenate([a0[:, None], a1[:, None], np.where((a0 > a1)[:, None], al8, al6)], axis=1)
    ab = np.zeros(n, dtype=np.uint64)
    for k in range(6):
        ab |= a[:, 2 + k].astype(np.uint64) << np.uint64(8 * k)
    aidx = ((ab[:, None] >> (3 * _SH)) & np.uint64(7)).astype(np.int64)
    alpha = np.take_along_axis(lut, aidx, axis=1)
    if not colour:
        return None, alpha
    c0 = a[:, 8].astype(np.int64) | (a[:, 9].astype(np.int64) << 8)
    c1 = a[:, 10].astype(np.int64) | (a[:, 11].astype(np.int64) << 8)
    bits = a[:, 12:16].copy().view("<u4").reshape(n)
    pal, idx = _colour_part(c0, c1, bits, True)
    rgb = np.take_along_axis(pal, idx[:, :, None], axis=1)
    return rgb, alpha


def _to565(p):
    return (((p[..., 0] * 31 + 127) // 255) << 11) | (((p[..., 1] * 63 + 127) // 255) << 5) | ((p[..., 2] * 31 + 127) // 255)


def encode_bc1(px):
    """px (n, 16, 3) integer -> BC1 bytes, block for block what stage_mod._dxt1_encode makes."""
    px = np.asarray(px, dtype=np.int64)
    n = px.shape[0]
    if n == 0:
        return b""
    lum = px[..., 0] * 3 + px[..., 1] * 6 + px[..., 2]
    rows = np.arange(n)
    lo = px[rows, np.argmin(lum, axis=1)]
    hi = px[rows, np.argmax(lum, axis=1)]
    c0, c1 = _to565(hi), _to565(lo)
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    same = c0 == c1
    if ((c0 < 0) | (c0 > 0xFFFF) | (c1 < 0) | (c1 > 0xFFFF)).any():
        raise ValueError("colour out of range for BC1 (the Python encoder's struct.pack would fail too)")
    p0, p1 = _c565(c0), _c565(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], axis=1)        # (n, 4, 3)
    d = ((px[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(axis=3)              # (n, 16, 4)
    best = np.argmin(d, axis=2).astype(np.uint64)                                 # first minimum, as min(range(4))
    bits = (best << (2 * _SH)).sum(axis=1, dtype=np.uint64)
    bits = np.where(same, np.uint64(0), bits)
    out = np.empty((n, 2), dtype="<u4")
    out[:, 0] = (c0 | (c1 << 16)).astype(np.uint32)
    out[:, 1] = bits.astype(np.uint32)
    return out.tobytes()


def _blocks_xy(nb, bw, mw, mh):
    """x, y (nb, 16) of each block texel, clamped to the mip (stage_mod's min(mw - 1, ...))"""
    k = np.arange(nb, dtype=np.int64)[:, None]
    i = np.arange(16, dtype=np.int64)[None, :]
    x = np.minimum(mw - 1, (k % bw) * 4 + i % 4)
    y = np.minimum(mh - 1, (k // bw) * 4 + i // 4)
    return x, y


_W4 = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], dtype=np.float32)
FMT_LM7 = 27      # LP2 format word 27: a BC3 slot (16-byte blocks, no decode tag, no gamma) no LP2 texture uses (15 k
                  # textures scanned); lp1_lm7.cpp points its DXGI table entry at BC7_UNORM ([LP1Look] SmoothLightmaps)


BC7_THREADS = 3   # at most three: Chris uses the PC while converters run


def encode_bc7(px, chunk=2048):
    """Look7 2026-12-22: px (n, 16, 3) float 0..255 -> BC7 mode 6 blocks (16 bytes each; endpoints 7 bits + a shared
    low bit, 16 steps). For lightmaps: BC1's 5:6:5 endpoints tint dim texels green / purple. Alpha is 254 / 255."""
    px = np.clip(np.asarray(px, dtype=np.float32), 0, 255)
    parts = [px[o:o + chunk] for o in range(0, len(px), chunk)]        # each block stands alone: any split, same bytes
    if len(parts) < 2:
        return b"".join(map(_bc7_chunk, parts))
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(BC7_THREADS) as ex:
        return b"".join(ex.map(_bc7_chunk, parts))


def _bc7_chunk(px):
    n = len(px)
    mean = px.mean(axis=1, keepdims=True)
    d = px - mean
    cov = np.einsum("nik,nil->nkl", d, d)
    ax = np.full((n, 3), 0.577, np.float32)
    for _ in range(6):
        ax = np.einsum("nkl,nl->nk", cov, ax) + 1e-6
        ax /= np.linalg.norm(ax, axis=1, keepdims=True)
    t = np.einsum("nik,nk->ni", d, ax)
    e0 = mean[:, 0] + ax * t.min(axis=1, keepdims=True)
    e1 = mean[:, 0] + ax * t.max(axis=1, keepdims=True)
    best = None
    # Turbo3 2026-12-24: one channel at a time in two kept buffers (was one (n, 16, 16, 3) array per try, 4x slower);
    # the same float32 operations in the same order, r + g + b
    ch = [np.ascontiguousarray(px[:, :, c])[:, :, None] for c in range(3)]
    err, buf = np.empty((n, 16, 16), np.float32), np.empty((n, 16, 16), np.float32)
    row = np.arange(n * 16)
    wa, wb = (64 - _W4)[None, :], _W4[None, :]
    for _ in range(2):
        for p0 in (0, 1):
            for p1 in (0, 1):
                q0 = np.clip(np.round((e0 - p0) / 2), 0, 127)
                q1 = np.clip(np.round((e1 - p1) / 2), 0, 127)
                a, b = q0 * 2 + p0, q1 * 2 + p1
                for c in range(3):
                    pal = np.floor((wa * a[:, c, None] + wb * b[:, c, None] + 32) / 64)      # (n, 16)
                    o = buf if c else err
                    np.subtract(ch[c], pal[:, None, :], out=o)
                    np.multiply(o, o, out=o)
                    if c:
                        np.add(err, buf, out=err)                                  # (n, 16 texels, 16 steps)
                i = err.argmin(axis=2)
                e = err.reshape(-1, 16)[row, i.ravel()].reshape(n, 16).sum(axis=1)
                cur = (e, q0, q1, np.full(n, p0), np.full(n, p1), i)
                if best is None:
                    best = cur
                else:
                    m = e < best[0]
                    best = tuple(np.where(m.reshape((n,) + (1,) * (x.ndim - 1)), x, y) for x, y in zip(cur, best))
        # least-squares endpoints for the indices found, then once more
        w = _W4[best[5]] / 64
        aa, bb, ab = ((1 - w) ** 2).sum(1), (w * w).sum(1), ((1 - w) * w).sum(1)
        det = aa * bb - ab * ab
        ok = det > 1e-3
        x0 = np.einsum("ni,nik->nk", 1 - w, px)
        x1 = np.einsum("ni,nik->nk", w, px)
        dv = np.where(ok, det, 1)[:, None]
        e0 = np.where(ok[:, None], (bb[:, None] * x0 - ab[:, None] * x1) / dv, e0)
        e1 = np.where(ok[:, None], (aa[:, None] * x1 - ab[:, None] * x0) / dv, e1)
    _, q0, q1, p0, p1, idx = best
    sw = idx[:, 0] >= 8                                        # the first index is stored without its top bit
    q0, q1 = np.where(sw[:, None], q1, q0).astype(np.uint64), np.where(sw[:, None], q0, q1).astype(np.uint64)
    p0, p1 = np.where(sw, p1, p0).astype(np.uint64), np.where(sw, p0, p1).astype(np.uint64)
    idx = np.where(sw[:, None], 15 - idx, idx).astype(np.uint64)
    u = np.uint64
    lo = np.full(n, 0x40, u)
    pos = 7
    for c in range(3):
        lo |= q0[:, c] << u(pos)
        lo |= q1[:, c] << u(pos + 7)
        pos += 14
    lo |= u(127) << u(49)
    lo |= u(127) << u(56)
    lo |= p0 << u(63)
    hi = p1 | (idx[:, 0] << u(1))
    for k in range(1, 16):
        hi |= idx[:, k] << u(4 * k)
    return np.stack([lo, hi], axis=1).astype("<u8").tobytes()


def decode_bc7(raw, n, offset=0):
    """mode 6 blocks (encode_bc7's own output) -> rgb (n, 16, 3) int64"""
    a = np.frombuffer(raw, dtype="<u8", count=2 * n, offset=offset).reshape(n, 2)
    lo, hi, u = a[:, 0], a[:, 1], np.uint64
    if ((lo & u(0x7F)) != 0x40).any():
        raise ValueError("not a BC7 mode 6 block")
    p0, p1 = lo >> u(63), hi & u(1)
    e0 = np.stack([((lo >> u(7 + 14 * c)) & u(127)) * u(2) + p0 for c in range(3)], 1).astype(np.int64)
    e1 = np.stack([((lo >> u(14 + 14 * c)) & u(127)) * u(2) + p1 for c in range(3)], 1).astype(np.int64)
    idx = np.stack([(hi >> u(1)) & u(7)] + [(hi >> u(4 * k)) & u(15) for k in range(1, 16)], 1).astype(np.int64)
    w = _W4.astype(np.int64)[idx][:, :, None]
    return ((64 - w) * e0[:, None] + w * e1[:, None] + 32) >> 6


def bake_lightmap(lp2_tex, scale, om=None, om_blend=0.9, add=None, bc7=False):
    """_bake_lightmap through the content cache (bakecache.py: the key holds this file's source and every argument)."""
    return bakecache.get("bake_lightmap", os.path.abspath(__file__), (lp2_tex, scale, om, om_blend, add, bc7),
                         lambda: _bake_lightmap(lp2_tex, scale, om, om_blend, add, bc7))


def _bake_lightmap(lp2_tex, scale, om=None, om_blend=0.9, add=None, bc7=False):
    """= stage_mod.bake_lightmap (same bytes). bc7: the same bake as a format FMT_LM7 texture (encode_bc7, Look7). add: {top-mip texel index: [r, g, b]} as point_light_adds returns, or
    a dense (values (h*w, 3) float64, mask (h*w,) bool) pair."""
    import struct
    a, b, c, fmt = struct.unpack_from("<IIII", lp2_tex, 4)
    mips, faces, w, h = (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt in (32, 19, 25) and (b & 15) == 2 and faces == 1, "not a 2D BC3/BC1 lightmap (format %d)" % fmt
    bc1 = fmt != 32
    offs = struct.unpack_from("<%dI" % mips, lp2_tex, 0x14)
    if om:
        ow, oh, og = om
        og = np.asarray(og, dtype=np.float64)
    if add is not None and not isinstance(add, tuple):
        add = dense_add(add, w * h)
    if add is not None:
        av, am = add
    out_levels = []
    for m in range(mips):
        mw, mh = max(1, w >> m), max(1, h >> m)
        bwm = max(1, (mw + 3) // 4)
        nb = bwm * max(1, (mh + 3) // 4)
        rgb, al = (decode_bc1 if bc1 else decode_bc3)(lp2_tex, nb, offs[m])
        x, y = _blocks_xy(nb, bwm, mw, mh)
        f = al * scale / 255.0
        occf = np.ones_like(f)
        if om:
            occ = og[np.minimum(oh - 1, y * oh // mh) * ow + np.minimum(ow - 1, x * ow // mw)] / 255.0
            occf = 1.0 + om_blend * (occ - 1.0)
            f = f * occf
        cf = rgb * f[:, :, None]
        if add is not None:
            ti = np.minimum(h - 1, y << m) * w + np.minimum(w - 1, x << m)
            hit = am[ti]
            ad = av[ti]                                               # (nb, 16, 3)
            cf = np.where(hit[:, :, None], cf + 255.0 * ad * occf[:, :, None], cf)
        if bc7:
            out_levels.append(encode_bc7(cf))
            continue
        px = np.minimum(255, np.trunc(cf).astype(np.int64))
        out_levels.append(encode_bc1(px))
    hdr = bytearray(lp2_tex[:0x14])
    struct.pack_into("<I", hdr, 0x10, FMT_LM7 if bc7 else 19)
    start = 0x14 + 4 * mips
    table, body = bytearray(), bytearray()
    for lv in out_levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def dense_add(add, size):
    av = np.zeros((size, 3), dtype=np.float64)
    am = np.zeros(size, dtype=bool)
    if add:
        k = np.fromiter(add.keys(), dtype=np.int64, count=len(add))
        av[k] = np.array(list(add.values()), dtype=np.float64)
        am[k] = True
    return av, am


def decode_grey(lp2_tex):
    """= stage_mod.decode_grey, but the grey channel as a numpy int64 array (indexing works the same)."""
    import struct
    a, b, c, fmt = struct.unpack_from("<IIII", lp2_tex, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    bc1 = fmt in (19, 20, 25, 26, 30, 41)
    bw = max(1, (w + 3) // 4)
    nb = bw * max(1, (h + 3) // 4)
    rgb, _ = (decode_bc1 if bc1 else decode_bc3)(lp2_tex, nb, off)
    k = np.arange(nb, dtype=np.int64)[:, None]
    i = np.arange(16, dtype=np.int64)[None, :]
    x = (k % bw) * 4 + i % 4
    y = (k // bw) * 4 + i // 4
    ok = (x < w) & (y < h)
    out = np.full(w * h, 255, dtype=np.int64)
    out[(y * w + x)[ok]] = rgb[:, :, 0][ok]
    return w, h, out


def lm_peak(src, scale, om, blend, q=0.999):
    """= stage_mod._lm_peak"""
    import struct
    a, b, c, fmt = struct.unpack_from("<IIII", src, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    bc1 = fmt != 32
    off = struct.unpack_from("<I", src, 0x14)[0]
    bw = max(1, (w + 3) // 4)
    nb = bw * max(1, (h + 3) // 4)
    rgb, al = (decode_bc1 if bc1 else decode_bc3)(src, nb, off)
    x, y = _blocks_xy(nb, bw, w, h)
    if bc1:
        al = np.full_like(al, 255)
    v = rgb.max(axis=2) / 255.0 * al / 255.0 * scale
    if om:
        ow, oh, og = om
        og = np.asarray(og, dtype=np.float64)
        occf = 1.0 + blend * (og[np.minimum(oh - 1, y * oh // h) * ow + np.minimum(ow - 1, x * ow // w)] / 255.0 - 1.0)
    else:
        occf = 1.0
    v = np.sort((v * occf).ravel())
    return float(v[min(len(v) - 1, int(q * len(v)))])


def max_alpha(lp2_tex):
    """= stage_mod.max_alpha"""
    import struct
    b = struct.unpack_from("<I", lp2_tex, 8)[0]
    c = struct.unpack_from("<I", lp2_tex, 12)[0]
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    o = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    n = max(1, w // 4) * max(1, h // 4)
    _, al = decode_bc3(lp2_tex, n, o, colour=False)
    return int(al.max()) if n else 0


def alpha_profile_counts(lp2_tex, off, n):
    """stage_mod.alpha_profile's sampled loop: (soft, opaque, total) counts"""
    ks = np.arange(0, n, max(1, n // 3000), dtype=np.int64)
    a = np.frombuffer(lp2_tex, dtype=np.uint8, count=16 * n, offset=off).reshape(n, 16)[ks]
    _, al = decode_bc3(a.tobytes(), len(ks), 0, colour=False)
    return int(((al >= 16) & (al < 240)).sum()), int((al >= 240).sum()), al.size


def alpha_am_body(lp2_tex, off, n):
    """stage_mod.alpha_am_tex's body: every block's alpha as grey, BC1-encoded"""
    _, al = decode_bc3(lp2_tex, n, off, colour=False)
    return encode_bc1(np.repeat(al[:, :, None], 3, axis=2))


def bgra_level_to_bc1(tex, o, mw, mh):
    """stage_mod.bgra_to_bc1's per-level loop"""
    a = np.frombuffer(tex, dtype=np.uint8, count=4 * mw * mh, offset=o).reshape(mh, mw, 4)
    bh, bw = (mh + 3) // 4, (mw + 3) // 4
    ys = np.minimum(np.arange(bh * 4), mh - 1)
    xs = np.minimum(np.arange(bw * 4), mw - 1)
    g = a[ys][:, xs]                                         # (bh*4, bw*4, 4) clamped
    g = g.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * bw, 16, 4)
    px = g[:, :, [2, 1, 0]].astype(np.int64)
    return encode_bc1(px)


def ppow(x, e):
    """x ** e exactly as Python's float ** (the C runtime's pow): numpy's power with a scalar exponent takes
    sqrt / square shortcuts that differ from pow in the last bit, an exponent array doesn't."""
    x = np.asarray(x, dtype=np.float64)
    return np.power(x, np.full(x.shape, e, dtype=np.float64))


def point_light_adds(lm_size, P, N, UV, lights, falloff, dilate=2, chunk=1 << 21):
    """= stage_mod.point_light_adds for triangles given as arrays P, N (T, 3 vertices, 3) and UV (T, 3, 2) float64.
    Returns (values (h*w, 3) float64, mask (h*w,) bool): the dict's values and keys, identical floats."""
    w, h = lm_size
    size = w * h
    av = np.zeros((size, 3), dtype=np.float64)
    am = np.zeros(size, dtype=bool)
    T = len(P)
    if T == 0 or not lights:
        return av, am
    LP = np.array([L[0] for L in lights], dtype=np.float64)          # (L, 3)
    LC = np.array([L[1] for L in lights], dtype=np.float64)
    LS = np.array([L[2] for L in lights], dtype=np.float64)
    LE = np.array([L[3] for L in lights], dtype=np.float64)
    lo, hi = P.min(axis=1), P.max(axis=1)                               # (T, 3)
    near = np.ones((T, len(lights)), dtype=bool)
    for i in range(3):
        near &= (lo[:, i, None] - LE[None, :] <= LP[None, :, i]) & (LP[None, :, i] <= hi[:, i, None] + LE[None, :])
    xs = UV[:, :, 0] * w - 0.5
    ys = UV[:, :, 1] * h - 0.5
    x0 = np.maximum(0, np.trunc(xs.min(axis=1))).astype(np.int64)
    x1 = np.minimum(w - 1, np.trunc(xs.max(axis=1)).astype(np.int64) + 1)
    y0 = np.maximum(0, np.trunc(ys.min(axis=1))).astype(np.int64)
    y1 = np.minimum(h - 1, np.trunc(ys.max(axis=1)).astype(np.int64) + 1)
    den = (ys[:, 1] - ys[:, 2]) * (xs[:, 0] - xs[:, 2]) + (xs[:, 2] - xs[:, 1]) * (ys[:, 0] - ys[:, 2])
    nx, ny = x1 - x0 + 1, y1 - y0 + 1
    ok = near.any(axis=1) & ~(np.abs(den) < 1e-9) & ~(nx * ny > 4000000) & (nx > 0) & (ny > 0)
    tri = np.nonzero(ok)[0]
    # Rows of every triangle's box (triangle, then y: the Python loop's order). Per row, the x range where the
    # triangle can pass the -0.02 barycentric test is solved from the (affine in x) barycentrics and widened by 2
    # texels; every texel in it still gets the exact test below, so the result is the full box scan's. (s413's 1024^2
    # LM_HQ-005: 350 M box texels -> a few M.)
    rt = np.repeat(tri, ny[tri])
    ry = y0[rt] + (np.arange(len(rt), dtype=np.int64) - np.repeat(np.cumsum(ny[tri]) - ny[tri], ny[tri]))
    with np.errstate(divide="ignore", invalid="ignore", over="ignore"):
        Yf = ry.astype(np.float64)
        xr, yr, dr = xs[rt], ys[rt], den[rt]
        A0, B0 = (yr[:, 1] - yr[:, 2]) / dr, (xr[:, 2] - xr[:, 1]) / dr
        A1, B1 = (yr[:, 2] - yr[:, 0]) / dr, (xr[:, 0] - xr[:, 2]) / dr
        c0 = B0 * (Yf - yr[:, 2]) - A0 * xr[:, 2]
        c1 = B1 * (Yf - yr[:, 2]) - A1 * xr[:, 2]
        lo_x, hi_x = x0[rt].astype(np.float64), x1[rt].astype(np.float64)
        empty = np.zeros(len(rt), dtype=bool)
        for a_, c_ in ((A0, c0), (A1, c1), (-(A0 + A1), 1.0 - c0 - c1)):
            bnd = (-0.02 - c_) / a_
            pad = 2.0 + 1e-6 * np.abs(bnd)
            fin = np.isfinite(bnd)
            lo_x = np.where((a_ > 0) & fin, np.maximum(lo_x, np.floor(bnd - pad)), lo_x)
            hi_x = np.where((a_ < 0) & fin, np.minimum(hi_x, np.ceil(bnd + pad)), hi_x)
            empty |= (a_ == 0) & (c_ < -0.02 - 1e-6)
    # (a row whose bound isn't finite keeps its whole box: no shortcut)
    nf = ~np.isfinite(lo_x) | ~np.isfinite(hi_x)
    lo_i = np.where(nf, x0[rt], np.clip(lo_x, -1, w).astype(np.int64))
    hi_i = np.where(nf, x1[rt], np.clip(hi_x, -1, w).astype(np.int64))
    lo_i = np.maximum(lo_i, x0[rt])
    hi_i = np.minimum(hi_i, x1[rt])
    full = ~np.isfinite(A0) | ~np.isfinite(A1) | ~np.isfinite(c0) | ~np.isfinite(c1)
    lo_i = np.where(full, x0[rt], lo_i)
    hi_i = np.where(full, x1[rt], hi_i)
    cnt_r = np.where(empty & ~full, 0, np.maximum(0, hi_i - lo_i + 1))
    starts = np.concatenate([[0], np.cumsum(cnt_r)])
    bounds = []                                           # row chunks of about `chunk` candidates
    r0 = 0
    while r0 < len(rt):
        r1 = int(np.searchsorted(starts, starts[r0] + chunk, side="right") - 1)
        r1 = min(len(rt), max(r0 + 1, r1))
        bounds.append((r0, r1))
        r0 = r1

    def evaluate(r0, r1, skip):
        """candidates of rows r0..r1 whose texel isn't in `skip`: (texel, acc, rank) of those with acc != 0;
        rank = the candidate's position in the full scan (the Python dict's insertion order)"""
        c = cnt_r[r0:r1]
        if skip.any():                                    # rows with nothing left to compute generate nothing
            cs = np.zeros((h, w + 1), dtype=np.int32)
            np.cumsum(~skip.reshape(h, w), axis=1, out=cs[:, 1:])
            rr = np.arange(r0, r1)
            lo_c = np.clip(lo_i[rr], 0, w)
            hi_c = np.clip(hi_i[rr] + 1, 0, w)
            open_ = cs[ry[rr], np.maximum(hi_c, lo_c)] - cs[ry[rr], lo_c]
            c = np.where(open_ > 0, c, 0)
        nc = int(c.sum())
        if not nc:
            return None
        rep = np.repeat(np.arange(r0, r1), c)
        local = np.arange(nc, dtype=np.int64) - np.repeat(np.cumsum(c) - c, c)
        xx = lo_i[rep] + local
        yy = ry[rep]
        rk = starts[rep] + local
        key = yy * w + xx
        keep = np.nonzero(~skip[key])[0]
        if not len(keep):
            return None
        tt, X, Y, key, rk = rt[rep[keep]], xx[keep].astype(np.float64), yy[keep].astype(np.float64), key[keep], rk[keep]
        with np.errstate(divide="ignore", invalid="ignore"):
            xs_, ys_, d_ = xs[tt], ys[tt], den[tt]
            b0 = ((ys_[:, 1] - ys_[:, 2]) * (X - xs_[:, 2]) + (xs_[:, 2] - xs_[:, 1]) * (Y - ys_[:, 2])) / d_
            b1 = ((ys_[:, 2] - ys_[:, 0]) * (X - xs_[:, 2]) + (xs_[:, 0] - xs_[:, 2]) * (Y - ys_[:, 2])) / d_
            b2 = 1.0 - b0 - b1
            sel = np.nonzero(~((b0 < -0.02) | (b1 < -0.02) | (b2 < -0.02)))[0]
            tt, b0, b1, b2, key, rk = tt[sel], b0[sel, None], b1[sel, None], b2[sel, None], key[sel], rk[sel]
            p = b0 * P[tt, 0] + b1 * P[tt, 1] + b2 * P[tt, 2]                    # (n, 3)
            n = b0 * N[tt, 0] + b1 * N[tt, 1] + b2 * N[tt, 2]
            nl = ppow(n[:, 0] * n[:, 0] + n[:, 1] * n[:, 1] + n[:, 2] * n[:, 2], 0.5)
            nl = np.where(nl == 0.0, 1.0, nl)
            acc = np.zeros((len(sel), 3), dtype=np.float64)
            nr = near[tt]
            for li in range(len(lights)):
                s_ = np.nonzero(nr[:, li])[0]
                if not len(s_):
                    continue
                dv = LP[li][None, :] - p[s_]
                d = ppow(dv[:, 0] * dv[:, 0] + dv[:, 1] * dv[:, 1] + dv[:, 2] * dv[:, 2], 0.5)
                st, en = LS[li], LE[li]
                live = ~((d >= en) | (d < 1e-3))
                att = np.where(d <= st, 1.0, ppow(np.maximum((en - d) / (en - st), 0.0), falloff))
                ndl = (n[s_, 0] * dv[:, 0] + n[s_, 1] * dv[:, 1] + n[s_, 2] * dv[:, 2]) / (nl[s_] * d)
                use = live & (ndl > 0)
                s_, ndl, att = s_[use], ndl[use], att[use]
                for i in range(3):
                    acc[s_, i] += LC[li, i] * ndl * att
        nz = (acc[:, 0] != 0) | (acc[:, 1] != 0) | (acc[:, 2] != 0)
        return key[nz], acc[nz], rk[nz]

    # 1. values: the dict keeps the LAST non-zero write per texel, so scan backwards and drop texels already settled
    #    before computing them (s413's 1024^2 lightmap: ~160 overlapping writes per texel)
    for r0, r1 in reversed(bounds):
        r = evaluate(r0, r1, am)
        if r is None or not len(r[0]):
            continue
        key, acc, rk = r
        o = np.argsort(-rk, kind="stable")                 # latest first
        u, fi = np.unique(key[o], return_index=True)
        av[u] = acc[o][fi]
        am[u] = True
    if not am.any():
        return av, am
    # 2. insertion order: only the dilation reads it, and only for texels next to an empty one (a grown texel's
    #    neighbours are those texels or texels grown before it); their FIRST write, scanning forwards
    emp = ~am.reshape(h, w)
    nb_e = np.zeros_like(emp)
    nb_e[:, :-1] |= emp[:, 1:]
    nb_e[:, 1:] |= emp[:, :-1]
    nb_e[:-1, :] |= emp[1:, :]
    nb_e[1:, :] |= emp[:-1, :]
    need = (nb_e.reshape(-1) & am)
    rank = np.full(size, -1, dtype=np.int64)
    todo = ~need                                           # skip = texels whose rank isn't needed or is known
    left = int(need.sum())
    for r0, r1 in bounds:
        if not left:
            break
        r = evaluate(r0, r1, todo)
        if r is None or not len(r[0]):
            continue
        key, acc, rk = r
        u, fi = np.unique(key, return_index=True)          # rk ascending within the chunk: first = earliest
        rank[u] = rk[fi]
        todo[u] = True
        left -= len(u)
    nxt = int(starts[-1]) + 1                              # grown texels come after every scanned candidate
    for _ in range(dilate):
        src = np.nonzero(am)[0]
        sx, sy = src % w, src // w
        props = []
        for di, (dx, dy) in enumerate(((1, 0), (-1, 0), (0, 1), (0, -1))):
            xx, yy = sx + dx, sy + dy
            inb = (xx >= 0) & (xx < w) & (yy >= 0) & (yy < h)
            g = yy[inb] * w + xx[inb]
            s = src[inb]
            free = ~am[g]
            props.append((g[free], s[free], rank[s[free]] * 4 + di))
        g = np.concatenate([p_[0] for p_ in props])
        s = np.concatenate([p_[1] for p_ in props])
        k2 = np.concatenate([p_[2] for p_ in props])
        if not len(g):
            break
        o = np.argsort(k2, kind="stable")
        g, s, k2 = g[o], s[o], k2[o]
        ug, fi = np.unique(g, return_index=True)
        win = np.sort(fi)                                  # winners in key order = the grow dict's insertion order
        av[g[win]] = av[s[win]]
        am[g[win]] = True
        rank[g[win]] = nxt + np.arange(len(win))
        nxt += len(win)
    return av, am


# ---------------------------------------------------------------- skinning / bounds (lp1_crumble.bake_frames)
def sparse_weights(W):
    """W (n, nb) -> (bones (n, K), weights (n, K)): each vertex's non-zero bones in increasing bone order, padded
    with weight 0 (a zero term adds +-0.0 to a sum that is never -0.0: no change)."""
    nz = W != 0
    K = max(1, int(nz.sum(axis=1).max()))
    n = W.shape[0]
    bones = np.zeros((n, K), dtype=np.int64)
    wts = np.zeros((n, K), dtype=np.float64)
    r, c = np.nonzero(nz)                                   # row-major: bones ascending per vertex
    slot = np.arange(len(r)) - np.searchsorted(r, r)
    bones[r, slot] = c
    wts[r, slot] = W[r, c]
    return bones, wts


def skin_points(bones, wts, P, M):
    """= np.einsum("nb,nj,bjk->nk", W, P, M) bit for bit (numpy's loop: bones outer, j inner, (W * P) * M summed in
    that order into a zero output)"""
    n = P.shape[0]
    out = np.zeros((n, M.shape[2]))
    for s in range(bones.shape[1]):
        b, w = bones[:, s], wts[:, s]
        for j in range(P.shape[1]):
            out += (w * P[:, j])[:, None] * M[b, j]
    return out


def skin_normals(bones, wts, N, R):
    """= np.einsum("nb,nsj,bjk->nsk", W, N, R) bit for bit"""
    n, S = N.shape[0], N.shape[1]
    out = np.zeros((n, S, R.shape[2]))
    for s in range(bones.shape[1]):
        b, w = bones[:, s], wts[:, s]
        for j in range(N.shape[2]):
            out += (w[:, None] * N[:, :, j])[:, :, None] * R[b, j][:, None, :]
    return out


def model_bounds(P):
    """= lp1_mod.model_bounds for an (n, 3) float64 array (math.dist kept for the farthest vertices: its result can
    differ from a plain sqrt in the last bit, so the plain one only picks the candidates)"""
    import math
    P = np.asarray(P, dtype=np.float64)
    mn = tuple(float(v) for v in P.min(axis=0))
    mx = tuple(float(v) for v in P.max(axis=0))
    c = tuple((a + b) / 2 for a, b in zip(mn, mx))
    d = np.sqrt(((P - np.array(c)) ** 2).sum(axis=1))
    cand = np.nonzero(d >= d.max() * (1 - 1e-9) - 1e-300)[0]
    r = max(math.dist(tuple(float(x) for x in P[i]), c) for i in cand)
    return mn, mx, c + (r,)
