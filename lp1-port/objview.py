"""Top-down (X/Z) height-shaded PNG of one or more OBJ files, for a quick visual check of converted geometry.
python objview.py out.png size a.obj [b.obj ...]   (each file gets its own panel, side by side). Stdlib only."""
import struct, sys, zlib


def load(path):
    vs, fs = [], []
    for line in open(path):
        if line.startswith("v "):
            vs.append(tuple(map(float, line.split()[1:4])))
        elif line.startswith("f "):
            fs.append(tuple(int(p.split("/")[0]) - 1 for p in line.split()[1:4]))
    return vs, fs


def render(vs, fs, n, bb):
    x0, z0, x1, z1, y0, y1 = bb
    s = (n - 1) / max(x1 - x0, z1 - z0)
    img = [[None] * n for _ in range(n)]
    for a, b, c in fs:
        pts = [((vs[i][0] - x0) * s, (vs[i][2] - z0) * s, vs[i][1]) for i in (a, b, c)]
        minx, maxx = int(max(0, min(p[0] for p in pts))), int(min(n - 1, max(p[0] for p in pts)))
        miny, maxy = int(max(0, min(p[1] for p in pts))), int(min(n - 1, max(p[1] for p in pts)))
        (ax, ay, ah), (bx, by, bh), (cx, cy, ch) = pts
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-9:
            continue
        for py in range(miny, maxy + 1):
            for px in range(minx, maxx + 1):
                w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / den
                w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / den
                w2 = 1 - w0 - w1
                if w0 >= -0.01 and w1 >= -0.01 and w2 >= -0.01:
                    h = w0 * ah + w1 * bh + w2 * ch
                    if img[py][px] is None or h > img[py][px]:
                        img[py][px] = h
    rows = []
    for r in img:
        row = bytearray()
        for h in r:
            if h is None:
                row += b"\x20\x20\x28"
            else:
                t = max(0.0, min(1.0, (h - y0) / max(1e-6, y1 - y0)))
                row += bytes((int(40 + 215 * t), int(60 + 190 * t), int(90 + 160 * t)))
        rows.append(row)
    return rows


def main():
    out, n = sys.argv[1], int(sys.argv[2])
    meshes = [load(p) for p in sys.argv[3:]]
    allv = [v for vs, _ in meshes for v in vs]
    bb = (min(v[0] for v in allv), min(v[2] for v in allv), max(v[0] for v in allv), max(v[2] for v in allv),
          min(v[1] for v in allv), max(v[1] for v in allv))
    panels = [render(vs, fs, n, bb) for vs, fs in meshes]
    raw = bytearray()
    for y in range(n):
        raw += b"\0" + b"".join(p[y] for p in panels)
    w = n * len(panels)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, n, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    open(out, "wb").write(png)
    print("wrote", out, w, "x", n, "faces", [len(fs) for _, fs in meshes])


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
