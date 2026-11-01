"""QA (Thermal): quick software renders of an LP1 stage's collision, to place reference frames. Read-only, stdlib only.

python qa_render.py top  <stage> [--size 640] [--out dir]                 top-down relief (max height) + start + records
python qa_render.py view <stage> ex ey ez tx ty tz [--fov 60] [--w 480]  perspective view (flat shaded, with fog)

Uses every rCollision of the stage archive (walk 'atari' + bullet 'tama'; bullet collision follows the visible
scenery closely). LP1 units are centimetres; y is up. Output PNGs go to work\\scratch\\thermal\\render (Capcom-derived
pictures: never in git).
"""
import argparse, json, math, os, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
OUT = os.path.join(mtlib.WORK, "scratch", "thermal", "render")


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    ch = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))


_cache = {}


def tris(stage, which=("atari", "tama")):
    key = (stage, which)
    if key in _cache:
        return _cache[key]
    out = []
    for e in mtlib.Arc(os.path.join(SRC1, stage + ".arc")).entries:
        if e.type == mtlib.lp1_type_id("rCollision") and any(w in e.name.lower() for w in which):
            c = lp1_geo.Lp1Collision(e.data)
            for a, b, cc, attr in c.faces:
                out.append((c.verts[a][:3], c.verts[b][:3], c.verts[cc][:3]))
    _cache[key] = out
    return out


def floor_tris(stage, sign=1):
    """Faces whose normal points up (sign=1) or down (-1); the ceilings of caves and roofs drop out with sign=1."""
    out = []
    for A, B, C in tris(stage):
        u = [B[i] - A[i] for i in range(3)]; v = [C[i] - A[i] for i in range(3)]
        ny = u[2] * v[0] - u[0] * v[2]
        L = math.sqrt((u[1] * v[2] - u[2] * v[1]) ** 2 + ny ** 2 + (u[0] * v[1] - u[1] * v[0]) ** 2) or 1
        if sign * ny / L > 0.3:
            out.append((A, B, C))
    return out


def topdown(stage, size=640, marks=(), out=None, floor=0):
    T = floor_tris(stage, floor) if floor else tris(stage)
    xs = [v[0] for t in T for v in t]; zs = [v[2] for t in T for v in t]; ys = [v[1] for t in T for v in t]
    x0, x1, z0, z1 = min(xs), max(xs), min(zs), max(zs)
    y0, y1 = min(ys), max(ys)
    sc = (size - 1) / max(x1 - x0, z1 - z0)
    W, H = int((x1 - x0) * sc) + 1, int((z1 - z0) * sc) + 1
    hb = [-1e30] * (W * H)
    nb = [0.0] * (W * H)
    for A, B, C in T:
        u = [B[i] - A[i] for i in range(3)]; v = [C[i] - A[i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        L = math.sqrt(sum(q * q for q in n)) or 1
        shade = abs(n[1]) / L
        P = [((p[0] - x0) * sc, (z1 - p[2]) * sc, p[1]) for p in (A, B, C)]   # north (+z) up
        minx, maxx = max(0, int(min(p[0] for p in P))), min(W - 1, int(max(p[0] for p in P)) + 1)
        miny, maxy = max(0, int(min(p[1] for p in P))), min(H - 1, int(max(p[1] for p in P)) + 1)
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = P
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            for (px, py, pz) in P:
                i = int(py) * W + int(px)
                if 0 <= int(px) < W and 0 <= int(py) < H and pz > hb[i]:
                    hb[i], nb[i] = pz, shade
            continue
        for py in range(miny, maxy + 1):
            for px in range(minx, maxx + 1):
                l1 = ((by - cy) * (px + .5 - cx) + (cx - bx) * (py + .5 - cy)) / d
                l2 = ((cy - ay) * (px + .5 - cx) + (ax - cx) * (py + .5 - cy)) / d
                l3 = 1 - l1 - l2
                if l1 < -0.02 or l2 < -0.02 or l3 < -0.02:
                    continue
                z = l1 * az + l2 * bz + l3 * cz
                i = py * W + px
                if z > hb[i]:
                    hb[i], nb[i] = z, shade
    rgb = bytearray(W * H * 3)
    for i in range(W * H):
        if hb[i] < -1e29:
            rgb[i * 3:i * 3 + 3] = b"\x10\x10\x30"
            continue
        t = (hb[i] - y0) / ((y1 - y0) or 1)
        s = 0.35 + 0.65 * nb[i]
        r, g, b = (60 + 195 * t) * s, (90 + 150 * t) * s, (140 + 100 * t) * s
        rgb[i * 3:i * 3 + 3] = bytes((min(255, int(r)), min(255, int(g)), min(255, int(b))))
    def mark(p, col, rad=3):
        cx, cy = int((p[0] - x0) * sc), int((z1 - p[2]) * sc)
        for dy in range(-rad, rad + 1):
            for dx in range(-rad, rad + 1):
                if abs(dx) == rad or abs(dy) == rad or (dx == 0 or dy == 0):
                    x, y = cx + dx, cy + dy
                    if 0 <= x < W and 0 <= y < H:
                        rgb[(y * W + x) * 3:(y * W + x) * 3 + 3] = bytes(col)
    for p, col in marks:
        mark(p, col)
    out = out or os.path.join(OUT, "top_%s.png" % stage)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    png(out, W, H, rgb)
    return dict(path=out, bbox=[x0, y0, z0, x1, y1, z1], scale=sc, size=[W, H])


def view(stage, eye, target, fov=60.0, w=480, h=270, out=None, fog=(2000.0, 60000.0)):
    T = tris(stage)
    f = [target[i] - eye[i] for i in range(3)]
    L = math.sqrt(sum(q * q for q in f)); f = [q / L for q in f]
    up = (0.0, 1.0, 0.0)
    r = (f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0])
    L = math.sqrt(sum(q * q for q in r)) or 1; r = [q / L for q in r]
    u = (r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0])
    t = math.tan(math.radians(fov) / 2)   # vertical fov
    asp = w / h
    zb = [1e30] * (w * h)
    col = bytearray(b"\x40\x50\x68" * (w * h))
    light = (0.3, 0.8, 0.5)
    for A, B, C in T:
        cam = []
        for p in (A, B, C):
            d = [p[i] - eye[i] for i in range(3)]
            cam.append((sum(d[i] * r[i] for i in range(3)), sum(d[i] * u[i] for i in range(3)), sum(d[i] * f[i] for i in range(3))))
        if min(c[2] for c in cam) < 50:
            continue
        P = [((c[0] / (c[2] * t * asp) + 1) * w / 2, (1 - c[1] / (c[2] * t)) * h / 2, c[2]) for c in cam]
        minx, maxx = max(0, int(min(p[0] for p in P))), min(w - 1, int(max(p[0] for p in P)) + 1)
        miny, maxy = max(0, int(min(p[1] for p in P))), min(h - 1, int(max(p[1] for p in P)) + 1)
        if minx > maxx or miny > maxy:
            continue
        uu = [B[i] - A[i] for i in range(3)]; vv = [C[i] - A[i] for i in range(3)]
        n = (uu[1] * vv[2] - uu[2] * vv[1], uu[2] * vv[0] - uu[0] * vv[2], uu[0] * vv[1] - uu[1] * vv[0])
        Ln = math.sqrt(sum(q * q for q in n)) or 1
        lam = abs(sum(n[i] * light[i] for i in range(3))) / Ln
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = P
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-9:
            continue
        for py in range(miny, maxy + 1):
            for px in range(minx, maxx + 1):
                l1 = ((by - cy) * (px + .5 - cx) + (cx - bx) * (py + .5 - cy)) / d
                l2 = ((cy - ay) * (px + .5 - cx) + (ax - cx) * (py + .5 - cy)) / d
                l3 = 1 - l1 - l2
                if l1 < 0 or l2 < 0 or l3 < 0:
                    continue
                z = 1 / (l1 / az + l2 / bz + l3 / cz)
                i = py * w + px
                if z < zb[i]:
                    zb[i] = z
                    fg = min(1.0, max(0.0, (z - fog[0]) / (fog[1] - fog[0])))
                    s = 0.25 + 0.75 * lam
                    c = [210 * s, 220 * s, 235 * s]
                    c = [c[k] * (1 - fg) + (64, 80, 104)[k] * fg for k in range(3)]
                    col[i * 3:i * 3 + 3] = bytes(int(x) for x in c)
    out = out or os.path.join(OUT, "view_%s.png" % stage)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    png(out, w, h, col)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=("top", "view"))
    ap.add_argument("stage")
    ap.add_argument("nums", nargs="*", type=float)
    ap.add_argument("--size", type=int, default=640)
    ap.add_argument("--fov", type=float, default=60)
    ap.add_argument("--w", type=int, default=480)
    ap.add_argument("--out")
    ap.add_argument("--marks", help="json list of [[x,y,z],[r,g,b]]")
    ap.add_argument("--floor", type=int, default=0, help="1 / -1: only faces facing up / down")
    a = ap.parse_args()
    if a.mode == "top":
        marks = json.loads(a.marks) if a.marks else []
        print(json.dumps(topdown(a.stage, a.size, marks, a.out, a.floor)))
    else:
        print(view(a.stage, a.nums[:3], a.nums[3:6], a.fov, a.w, a.w * 9 // 16, a.out))


if __name__ == "__main__":
    main()
