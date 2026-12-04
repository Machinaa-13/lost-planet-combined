r"""LP1 look matching, image side (Lumen3, 2026-11-07; pure Python): screenshots (PNG / BMP) -> 320x180 'small' (box
filter, cached in work\scratch\lookcache), LP1 HUD mask (Lumen2's), metrics (mean luma, channel means, percentiles,
clip / black %, saturation, top band = sky / far), per-channel fits ours -> LP1 (CDF match / paired median), curve
apply, contact sheets. Used by lp1_look.py's fitting tool and work\scenarios\suite\lp1_look_match.py."""
import os, struct, zlib, hashlib
W, H = 320, 180
CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scratch", "lookcache")


def _png(d):
    i, idat = 8, []
    while i < len(d):
        if i + 8 > len(d):   # Lumen10 2026-12-02: a shot still being written ("unpack requires a buffer of 8 bytes")
            raise ValueError("truncated PNG (%d bytes, no IEND)" % len(d))
        n, t = struct.unpack(">I4s", d[i:i + 8]); c = d[i + 8:i + 8 + n]; i += 12 + n
        if t == b"IHDR": w, h, bd, ct = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT": idat.append(c)
        elif t == b"IEND": break
    bpp = {2: 3, 6: 4}[ct]
    raw = zlib.decompress(b"".join(idat))
    stride = w * bpp
    prev = bytearray(stride); rows = []; o = 0
    for y in range(h):
        f = raw[o]; line = bytearray(raw[o + 1:o + 1 + stride]); o += 1 + stride
        if f == 1:
            for x in range(bpp, stride): line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif f == 3:
            for x in range(stride): line[x] = (line[x] + ((line[x - bpp] if x >= bpp else 0) + prev[x]) // 2) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0; b = prev[x]; c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        prev = line
        rows.append(bytes(line) if bpp == 3 else bytes(b for k, b in enumerate(line) if k % 4 != 3))
    return w, h, rows


def _bmp(d):
    off = struct.unpack_from("<I", d, 10)[0]
    w, h = struct.unpack_from("<ii", d, 18)
    bpp = struct.unpack_from("<H", d, 28)[0] // 8
    row = (w * bpp + 3) & ~3
    flip = h > 0; h = abs(h); rows = []
    for y in range(h):
        yy = (h - 1 - y) if flip else y
        r = d[off + yy * row: off + yy * row + w * bpp]
        rows.append(bytes(b for k in range(0, len(r), bpp) for b in (r[k + 2], r[k + 1], r[k])))
    return w, h, rows


def small(path):
    """320x180 list of (r, g, b), cached"""
    st = os.stat(path)
    key = hashlib.md5(("%s|%d|%d" % (os.path.abspath(path), st.st_size, st.st_mtime_ns)).encode()).hexdigest()
    cp = os.path.join(CACHE, key + ".sm")
    if os.path.exists(cp):
        b = open(cp, "rb").read()
        return [tuple(b[i:i + 3]) for i in range(0, len(b), 3)]
    d = open(path, "rb").read()
    w, h, rows = _png(d) if d[:4] == b"\x89PNG" else _bmp(d)
    out = []
    for y in range(H):
        y0, y1 = y * h // H, (y + 1) * h // H
        for x in range(W):
            x0, x1 = x * w // W, (x + 1) * w // W
            s0 = s1 = s2 = n = 0
            for yy in range(y0, y1):
                r = rows[yy]
                for o in range(x0 * 3, x1 * 3, 3):
                    s0 += r[o]; s1 += r[o + 1]; s2 += r[o + 2]; n += 1
            out.append((round(s0 / n), round(s1 / n), round(s2 / n)))
    os.makedirs(CACHE, exist_ok=True)
    open(cp, "wb").write(bytes(c for p in out for c in p))
    return out


def hud_mask():
    """True = usable (outside LP1's HUD: life / T-ENG, compass, weapon, grenade, reticle; Lumen2's mask)"""
    m = []
    for y in range(H):
        for x in range(W):
            u, v = x / W, y / H
            bad = (u < 0.24 and v < 0.17) or (u > 0.76 and v < 0.36) or (u < 0.24 and v > 0.83) or \
                  (u > 0.74 and v > 0.84) or (0.44 < u < 0.56 and 0.3 < v < 0.75)
            m.append(not bad)
    return m


MASK = hud_mask()


def luma(p):
    return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]


def sat(p):
    mx, mn = max(p), min(p)
    return 0.0 if mx <= 0 else (mx - mn) / mx


def metrics(px):
    q = [p for p, k in zip(px, MASK) if k]
    n = len(q)
    L = sorted(luma(p) for p in q)
    top = [luma(p) for i, p in enumerate(px) if MASK[i] and i // W < H * 0.25]
    return dict(luma=round(sum(L) / n, 1), rgb=[round(sum(p[c] for p in q) / n, 1) for c in range(3)],
                p5=round(L[n // 20]), p25=round(L[n // 4]), p50=round(L[n // 2]), p75=round(L[n * 3 // 4]),
                p95=round(L[n * 19 // 20]), clip=round(100.0 * sum(1 for p in q if max(p) >= 250) / n, 1),
                black=round(100.0 * sum(1 for p in q if max(p) <= 8) / n, 1),
                sat=round(sum(sat(p) for p in q) / n, 3), top=round(sum(top) / max(1, len(top)), 1))


XS = [0.0, 0.04, 0.10, 0.20, 0.33, 0.50, 0.72, 1.0]   # curve x points (display 0-1), shared by every fitted curve


def fit(pairs, xs=XS):
    """pairs: [(ours_small, lp1_small)]; per channel CDF match ours -> LP1 over all masked pixels -> 8-point curves
    [(xs, ys)] x3, ys increasing"""
    out = []
    for c in range(3):
        ha = [0] * 256; hb = [0] * 256
        for a, b in pairs:
            for pa, pb, k in zip(a, b, MASK):
                if k:
                    ha[pa[c]] += 1; hb[pb[c]] += 1
        na, nb = float(sum(ha)), float(sum(hb))
        ca, cb, s = [], [], 0
        for v in ha: s += v; ca.append(s / na)
        s = 0
        for v in hb: s += v; cb.append(s / nb)

        def qa(v):   # percentile (mid-rank) of value v in ours
            i = int(v); f = v - i
            lo = ca[i - 1] if i else 0.0
            a0 = (lo + ca[i]) / 2
            if i >= 255: return a0
            a1 = (ca[i] + ca[i + 1]) / 2
            return a0 + (a1 - a0) * f

        def inv(q):  # LP1 value at percentile q (mid-rank, interpolated)
            prev_v, prev_q = 0.0, 0.0
            for v in range(256):
                lo = cb[v - 1] if v else 0.0
                m = (lo + cb[v]) / 2
                if m >= q:
                    return prev_v + (v - prev_v) * ((q - prev_q) / (m - prev_q) if m > prev_q else 0.0)
                if cb[v] > lo:
                    prev_v, prev_q = float(v), m
            return 255.0
        ys = [inv(qa(x * 255.0)) / 255.0 for x in xs]
        for i in range(1, len(ys)):
            ys[i] = max(ys[i], ys[i - 1] + 1e-4)
        out.append((list(xs), [min(1.0, max(0.0, y)) for y in ys]))
    return out


def regularize(curves, smin=0.08, smax=3.0, smin_top=0.0):
    """limit every segment's slope (LP2 draws a Hermite through the 8 points: steep jumps next to flat runs
    overshoot); the middle point (x 0.33) is kept, the rest re-chained outward from it"""
    out = []
    for xs, ys in curves:
        ys = list(ys)
        m = xs.index(0.33) if 0.33 in xs else len(xs) // 2
        for i in range(m, len(xs) - 1):
            d = xs[i + 1] - xs[i]
            ys[i + 1] = min(max(ys[i + 1], ys[i] + smin * d), ys[i] + smax * d)
        for i in range(m, 0, -1):
            d = xs[i] - xs[i - 1]
            ys[i - 1] = max(min(ys[i - 1], ys[i] - smin * d), ys[i] - smax * d)
        if smin_top > 0:   # Lumen3 2026-11-08: highlights keep a gradient (no flat white snow): from x = 1 down to 0.5
            ys[-1] = min(ys[-1], 1.0)
            for i in range(len(xs) - 1, 0, -1):
                if xs[i - 1] < 0.5: break
                ys[i - 1] = min(ys[i - 1], ys[i] - smin_top * (xs[i] - xs[i - 1]))
        out.append((list(xs), [min(1.0, max(0.0, y)) for y in ys]))
    return out


def weights(pxs, xs=XS):
    """pixel mass of the zone's images at the curve points (each pixel's luma split between its two neighbouring x
    points, linearly): sum(w_i m(x_i)) is then the mean output luma of a piecewise-linear luma curve m"""
    w = [0.0] * len(xs)
    n = 0
    for px in pxs:
        for p, k in zip(px, MASK):
            if not k: continue
            v = luma(p) / 255.0
            for i in range(len(xs) - 1):
                if v <= xs[i + 1]:
                    t = (v - xs[i]) / (xs[i + 1] - xs[i]); w[i] += 1 - t; w[i + 1] += t; break
            n += 1
    return [x / max(1, n) for x in w]


def shape(curves, gamma=0.5, saturation=0.5, w=None):
    """[LP1Look] FilterGamma / FilterSaturation exactly as the DLL (lp1_interior.cpp ShapeCurves): luma curve
    m = 0.2126 R + 0.7152 G + 0.0722 B per x point; m' = x (m / x)^gamma, then raised to a power p so the zone's mean
    output luma (weights w, lp1_look.txt "w out|in") stays the full filter's (brightness unchanged, no new clipping);
    channel c' = m' (c / m)^saturation.
    1 / 1 returns the curves."""
    xs = curves[0][0]
    w = w or [1.0 / len(xs)] * len(xs)
    y = [[_at(c, x) for x in xs] for c in curves]
    m = [0.2126 * y[0][i] + 0.7152 * y[1][i] + 0.0722 * y[2][i] for i in range(len(xs))]
    mh0 = [x * (mi / x) ** gamma if x > 1e-4 and mi > 1e-5 else mi * gamma for x, mi in zip(xs, m)]
    # brightness: a power p on m' (keeps 0 and 1, so nothing new clips) with the zone's mean output luma = the full
    # filter's; bisection (the mean falls as p grows)
    target = sum(a * b for a, b in zip(w, m))
    mh0 = [min(1.0, max(0.0, v)) for v in mh0]
    lo, hi = 0.2, 5.0
    for _ in range(30):
        p = (lo + hi) / 2
        got = sum(a * (b ** p if b > 0 else 0.0) for a, b in zip(w, mh0))
        if got > target: lo = p
        else: hi = p
    p = (lo + hi) / 2
    mh = []
    for i in range(len(mh0)):
        v = mh0[i] ** p if mh0[i] > 0 else 0.0
        if i and v < mh[-1]: v = mh[-1]
        mh.append(v)
    out = []
    for c in range(3):
        ys = []
        for i in range(len(xs)):
            if m[i] > 1e-5:
                v = mh[i] * max(y[c][i] / m[i], 1e-4) ** saturation
            else:
                v = y[c][i] * saturation
            v = min(1.0, max(0.0, v))
            if i and v < ys[-1]: v = ys[-1]
            ys.append(v)
        out.append((list(xs), ys))
    return out


def _at(curve, x):
    xs, ys = curve
    if x <= xs[0]: return ys[0]
    for i in range(len(xs) - 1):
        if x <= xs[i + 1]:
            d = xs[i + 1] - xs[i]
            return ys[i] + (ys[i + 1] - ys[i]) * (x - xs[i]) / d if d > 1e-6 else ys[i + 1]
    return ys[-1]


def fit_hybrid(pairs, xs=XS, split=0.55):
    """Lumen3 2026-11-08 (Eye: snow blown out flat white): CDF match in the darks and mids, paired pixels in the
    highlights. The CDF pairs our brightest pixels (lit snow) with LP1's brightest (its clipped white sky), so lit snow
    went white; the paired median maps them to what LP1 shows at the same spot (blue-white snow, R well below B)."""
    a, b = fit(pairs, xs), fit_paired(pairs, xs)
    out = []
    for (x1, y1), (x2, y2) in zip(a, b):
        ys = [ya if x <= split else yb for x, ya, yb in zip(x1, y1, y2)]
        for i in range(1, len(ys)):
            ys[i] = max(ys[i], ys[i - 1] + 1e-4)
        out.append((list(x1), [min(1.0, y) for y in ys]))
    return out


def lut(curves):
    t = []
    for xs, ys in curves:
        row = []
        for v in range(256):
            x = v / 255.0
            y = ys[-1]
            for i in range(len(xs) - 1):
                if x <= xs[i + 1]:
                    y = ys[i] + (ys[i + 1] - ys[i]) * (x - xs[i]) / (xs[i + 1] - xs[i]); break
            row.append(max(0, min(255, round(y * 255))))
        t.append(row)
    return t


def apply(px, curves):
    t = lut(curves)
    return [(t[0][p[0]], t[1][p[1]], t[2][p[2]]) for p in px]


def lerp_curves(a, b, w):
    return [(list(XS), [ya + (yb - ya) * w for ya, yb in zip(ca[1], cb[1])]) for ca, cb in zip(a, b)]


IDENT = [(list(XS), list(XS))] * 3


def write_png(path, rows_rgb, w, h):
    raw = b"".join(b"\x00" + bytes(r) for r in rows_rgb)
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def sheet(path, rows):
    """rows: [[small px or None, ...]] -> PNG grid of 320x180 tiles with 4 px gaps"""
    cols = max(len(r) for r in rows)
    w, h = cols * (W + 4), len(rows) * (H + 4)
    canvas = [bytearray(b"\x18" * (w * 3)) for _ in range(h)]
    for ri, r in enumerate(rows):
        for ci, px in enumerate(r):
            if not px: continue
            for y in range(H):
                row = canvas[ri * (H + 4) + y]
                o0 = ci * (W + 4) * 3
                row[o0:o0 + W * 3] = bytes(c for p in px[y * W:(y + 1) * W] for c in p)
    write_png(path, canvas, w, h)


def fit_paired(pairs, xs=XS, nb=32):
    """paired pixels (same pose): per channel, LP1 median per ours-value bin, made monotone (pool adjacent
    violators, weighted by pixel count), sampled at xs. More robust than a CDF match when content differs in parts."""
    out = []
    for c in range(3):
        bins = [[] for _ in range(nb)]
        for a, b in pairs:
            for pa, pb, k in zip(a, b, MASK):
                if k:
                    bins[min(nb - 1, pa[c] * nb // 256)].append(pb[c])
        pts = []
        for i, v in enumerate(bins):
            if len(v) >= 20:
                v.sort()
                pts.append([(i + 0.5) * 256.0 / nb, v[len(v) // 2], float(len(v))])
        # pool adjacent violators
        blocks = []
        for x, y, w in pts:
            blocks.append([x * w, y * w, w])
            while len(blocks) > 1 and blocks[-2][1] / blocks[-2][2] > blocks[-1][1] / blocks[-1][2]:
                b2 = blocks.pop(); b1 = blocks[-1]
                b1[0] += b2[0]; b1[1] += b2[1]; b1[2] += b2[2]
        px = [b[0] / b[2] for b in blocks]; py = [b[1] / b[2] for b in blocks]
        def slope(i, j):
            return (py[j] - py[i]) / (px[j] - px[i]) if len(px) > 1 and px[j] > px[i] else 1.0
        y0 = max(0.0, py[0] - slope(0, 1) * px[0])                       # extend the first / last segment
        y1 = min(255.0, py[-1] + slope(-2, -1) * (255.0 - px[-1]))
        px = [0.0] + px + [255.0]; py = [y0] + py + [max(py[-1], y1)]
        ys = []
        for x in xs:
            v = x * 255.0
            for i in range(len(px) - 1):
                if v <= px[i + 1]:
                    t = (v - px[i]) / (px[i + 1] - px[i]) if px[i + 1] > px[i] else 0.0
                    ys.append((py[i] + (py[i + 1] - py[i]) * t) / 255.0); break
            else:
                ys.append(py[-1] / 255.0)
        ys[0] = max(0.0, min(ys[0], ys[1]))
        for i in range(1, len(ys)):
            ys[i] = max(ys[i], ys[i - 1] + 1e-4)
        out.append((list(xs), [min(1.0, max(0.0, y)) for y in ys]))
    return out
