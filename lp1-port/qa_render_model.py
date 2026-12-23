"""QA (Thermal): software render of an LP1 stage's *scenery models* (not collision), coloured by each material's _BM
average x the lightmap block under the face's lightmap UV. Good enough to match a reference frame's layout and
light/dark pattern. Read-only, stdlib only.

python qa_render_model.py <stage> ex ey ez tx ty tz [fov=55] [out.png] [fog_start fog_end]

LP1 units are centimetres, y up. Output defaults to work\\scratch\\thermal\\render\\model_<stage>.png (never in git).
"""
import collections, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_mod
from qa_render import png, OUT, SRC1


def _c565(c):
    return ((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31


class TexSampler:
    """Average colour of an LP1 TEX (sampled) and the block colour (mean of the DXT endpoints) at a UV."""
    def __init__(self, d):
        self.ok = d[:4] == b"TEX\0"
        if not self.ok:
            return
        self.w, self.h = struct.unpack_from("<HH", d, 0x0C)
        self.fourcc = d[0x14:0x18]
        self.scale = struct.unpack_from("<f", d, 0x18)[0] or 1.0
        cube = (d[6] & 15) == 3
        self.off = struct.unpack_from("<I", d, 0x28 + (0x6C if cube else 0))[0]
        self.d = d
        self.raw = self.fourcc not in (b"DXT1", b"DXT5")
        self.bs = 8 if self.fourcc == b"DXT1" else 16
        self.bw, self.bh = max(1, self.w // 4), max(1, self.h // 4)
        n = self.bw * self.bh
        step = max(1, n // 256)
        cs = [self._block(i) for i in range(0, n, step)]
        self.avg = tuple(sum(c[k] for c in cs) / len(cs) for k in range(3)) if cs else (128, 128, 128)

    def _block(self, i):
        if self.raw:
            y, x = divmod(i, self.bw)
            o = self.off + 4 * ((y * 4) * self.w + x * 4)
            if o + 4 > len(self.d):
                return (128, 128, 128)
            return (self.d[o + 2], self.d[o + 1], self.d[o])
        o = self.off + self.bs * i + (8 if self.bs == 16 else 0)
        if o + 4 > len(self.d):
            return (128, 128, 128)
        c0, c1 = struct.unpack_from("<HH", self.d, o)
        a, b = _c565(c0), _c565(c1)
        return tuple((a[k] + b[k]) / 2 for k in range(3))

    def at(self, u, v):
        if not (math.isfinite(u) and math.isfinite(v)):
            return self.avg
        x = int((u % 1.0) * self.bw) % self.bw
        y = int((v % 1.0) * self.bh) % self.bh
        return self._block(y * self.bw + x)


def model_tris(stage, names=None):
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    byname = {}
    for e in arc.entries:
        byname.setdefault((e.name.lower(), e.type), e)
    TT, TM = mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rModel")
    if names is None:
        names = []
        for e in arc.entries:
            if e.type == mtlib.lp1_type_id("rScrList"):
                names += [r["mListName"] for r in xfs8.XFS(e.data).root["mpArray"] if r and r.get("mType") == 1]
    texc = {}

    def tex(name):
        k = name.lower()
        if k not in texc:
            e = byname.get((k, TT))
            texc[k] = TexSampler(e.data) if e is not None else None
            if texc[k] is not None and not texc[k].ok:
                texc[k] = None
        return texc[k]
    out = []
    for nm in names:
        e = byname.get((nm.lower(), TM))
        if e is None:
            continue
        m = lp1_geo.Lp1Model(e.data)
        mats = lp1_mod.lp1_materials(m)
        for n, me in enumerate(m.meshes):
            if me["stride"] != 32 or me["prim"] != 6 or not (me["lod"] & 1):
                continue
            mat = mats[me["material"]] if me["material"] < len(mats) else None
            bm = tex(m.textures[mat["slots"][0] - 1]) if mat and mat["slots"][0] else None
            lm = tex(m.textures[mat["slots"][3] - 1]) if mat and mat["slots"][3] else None
            base = bm.avg if bm else (160, 160, 160)
            vbase = (m.o_vb + struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x14)[0]
                     + 32 * struct.unpack_from("<I", m.d, m.o_mesh + 0x34 * n + 0x24)[0])
            for a, b, c in m.triangles(me):
                P, L = [], [0.0, 0.0, 0.0]
                for k in (a, b, c):
                    v = m.d[vbase + 32 * k:vbase + 32 * k + 32]
                    P.append(struct.unpack_from("<3f", v, 0))
                    if lm:
                        lu, lv = struct.unpack_from("<HH", v, 24)
                        s = lm.at(lp1_geo.half(lu), lp1_geo.half(lv))
                        for q in range(3):
                            L[q] += s[q] / 3
                if lm:
                    k = 1.4 * lm.scale / 255.0
                    rgb = [base[q] * L[q] * k for q in range(3)]
                else:
                    rgb = list(base)
                # relief: a little directional shading so white snow shows its shape
                ux, uy, uz = P[1][0] - P[0][0], P[1][1] - P[0][1], P[1][2] - P[0][2]
                vx, vy, vz = P[2][0] - P[0][0], P[2][1] - P[0][1], P[2][2] - P[0][2]
                nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
                ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                lam = abs(0.45 * nx + 0.75 * ny + 0.48 * nz) / ln
                sh = 0.55 + 0.45 * lam
                out.append((P[0], P[1], P[2], tuple(min(255.0, c * sh) for c in rgb)))
    return out


_tri_cache = {}


def view_model(stage, eye, target, fov=55.0, w=480, h=270, out=None, fog=(3000.0, 40000.0), fogc=(150, 160, 175), names=None):
    key = (stage, tuple(names) if names else None)
    if key not in _tri_cache:
        _tri_cache[key] = model_tris(stage, names)
    T = _tri_cache[key]
    f = [target[i] - eye[i] for i in range(3)]
    L = math.sqrt(sum(q * q for q in f)); f = [q / L for q in f]
    r = (-f[2], 0.0, f[0])                          # f x up(0,1,0)
    L = math.sqrt(r[0] ** 2 + r[2] ** 2) or 1; r = (r[0] / L, 0.0, r[2] / L)
    u = (r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0])
    t = math.tan(math.radians(fov) / 2)
    asp = w / h
    zb = [1e30] * (w * h)
    col = bytearray(bytes(fogc) * (w * h))
    for A, B, C, rgb in T:
        cam = []
        for p in (A, B, C):
            d0, d1, d2 = p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]
            cam.append((d0 * r[0] + d2 * r[2], d0 * u[0] + d1 * u[1] + d2 * u[2], d0 * f[0] + d1 * f[1] + d2 * f[2]))
        if cam[0][2] < 30 or cam[1][2] < 30 or cam[2][2] < 30:
            continue
        P = [((c[0] / (c[2] * t * asp) + 1) * w / 2, (1 - c[1] / (c[2] * t)) * h / 2, c[2]) for c in cam]
        minx, maxx = max(0, int(min(p[0] for p in P))), min(w - 1, int(max(p[0] for p in P)) + 1)
        miny, maxy = max(0, int(min(p[1] for p in P))), min(h - 1, int(max(p[1] for p in P)) + 1)
        if minx > maxx or miny > maxy:
            continue
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = P
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-9:
            continue
        zc = (az + bz + cz) / 3
        fg = min(1.0, max(0.0, (zc - fog[0]) / (fog[1] - fog[0])))
        c = bytes(int(rgb[k] * (1 - fg) + fogc[k] * fg) for k in range(3))
        for py in range(miny, maxy + 1):
            e1 = (cx - bx) * (py + .5 - cy)
            e2 = (ax - cx) * (py + .5 - cy)
            for px in range(minx, maxx + 1):
                l1 = ((by - cy) * (px + .5 - cx) + e1) / d
                if l1 < 0:
                    continue
                l2 = ((cy - ay) * (px + .5 - cx) + e2) / d
                l3 = 1 - l1 - l2
                if l2 < 0 or l3 < 0:
                    continue
                z = 1 / (l1 / az + l2 / bz + l3 / cz)
                i = py * w + px
                if z < zb[i]:
                    zb[i] = z
                    col[i * 3:i * 3 + 3] = c
    out = out or os.path.join(OUT, "model_%s.png" % stage)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    png(out, w, h, col)
    return out


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    a = sys.argv[1:]
    nums = [float(x) for x in a[1:7]]
    fov = float(a[7]) if len(a) > 7 else 55.0
    out = a[8] if len(a) > 8 and a[8] != "-" else None
    fog = (float(a[9]), float(a[10])) if len(a) > 10 else (3000.0, 40000.0)
    print(view_model(a[0], nums[:3], nums[3:6], fov, out=out, fog=fog))
