r"""Construct's building-block kit (Forge2, 2026-12-08; notes\construct.md "Building blocks").

python lp1-port\construct_kit.py --out <game>\nativePC\lpc        (default: game\LP2\nativePC\lpc)

Our own geometry, nothing of Capcom's: simple concrete / metal pieces that players stand on and are blocked by.
Every piece is written in MODEL space (origin = the middle of its footprint on the ground, +z = its front / the way a
ramp or stairs rise, y up, centimetres). The DLL (work\dll\src\dev\construct_kit.cpp) places them at run time:
  <name>.sbc   walk + bullet collision (one file, registered with sPlanetCollision::loadCollisionSlot mode 3 and moved
               with setPartMatrixNow: LP2's own object-collision path, notes\engine\collision.md)
  <name>.mod   the look (MOD v0xC5, lightmapped scenery template). A scenery uScr only draws at the origin, so the DLL
               writes a world-space copy per placed piece (vertex positions / normals / tangents and bounds turned and
               moved) under lpc\construct\live\ and shows it with a runtime uScr (as lp1_doors.cpp does)
  <name>.hkx   Havok fixed body in model space (grenades, debris): reserved, see the note
  tex\*.tex    concrete, metal, shade lightmap, flat normal, masks, the 1-08 environment cube
  kit.txt      what the DLL reads: one line per piece (name, size, kind, vertex buffer offset / count / stride,
               bounds offsets), plus the texture list
Forge10 (2026-12-23), the solid look: every piece also comes as a lit OBJECT model per surface style
  <name>_<style>.mod  LP2's one-joint object layout (as lp1_casing.py: vertex 0x01CB8011, Om8250's lit material),
               model space. The DLL shows it on a plain uPlanetModel at the piece's position and rotation (as
               lp1_crumble_live.cpp's break pieces): the stage's own lights shade it per pixel, it casts a shadow
               like other props, and it is in the depth buffer (the scenery copy above is not: effects, characters
               and the post fog draw over it, which is why the pieces looked pale and see-through)
  tex\s_<style>_BM / _NM / _MM  our own surfaces: concrete, metal, wood, snow (snow-covered: snow on top, concrete
               with a snow cap on the sides); normal maps from the seams, planks, rivets
  kit.txt      + 'style <id> <label>' and 'look <piece> <style> <model path>' lines; a piece line's kind is its
               default style
Units: centimetres.
"""
import argparse, json, math, os, random, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(WORK, "lp1-port"))
import mtlib, lp1_mod, lp1_sbc, stage_mod, dev_room   # noqa: E402

ROOT = mtlib.ROOT
GAME_LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
SRC2 = os.path.join(ROOT, "source-files", "LP2")
K = "lpc\\construct\\kit"
TILE = 200.0                    # texture repeats every 2 m
SBC_ATTR = (0x19FEFFFF, 3)      # the attribute most LP2 object SBCs use (walk + bullet; om832a, a walkable object)

# name: (label, kind, builder args). Origin: footprint centre on the ground; +z = front (ramps / stairs rise to +z)
PIECES = {
    "floor":    ("Floor 4 x 4",            "concrete", ("box", 400, 20, 400)),
    "platform": ("Platform 4 x 4, 1 m",    "concrete", ("box", 400, 100, 400)),
    "platform2": ("Platform 4 x 4, 2 m",   "concrete", ("box", 400, 200, 400)),
    "ramp":     ("Ramp to 1 m",            "concrete", ("ramp", 400, 100, 400)),
    "ramp2":    ("Ramp to 2 m",            "concrete", ("ramp", 400, 200, 600)),
    "stairs":   ("Stairs to 1 m",          "concrete", ("stairs", 200, 100, 5, 40)),
    "wall":     ("Wall 4 x 3",             "metal",    ("box", 400, 300, 25)),
    "wall_low": ("Low wall 4 x 1",         "metal",    ("box", 400, 100, 25)),
    "column":   ("Column 1 x 4",           "metal",    ("box", 100, 400, 100)),
    "block":    ("Block 1 m",              "metal",    ("box", 100, 100, 100)),
}
MATS = {"concrete": ("concrete_BM", "black_MM"), "metal": ("metal_BM", "black_MM")}   # white_MM: too bright / mirror-like
# Forge10: surface styles of the object look (id, label); a piece's default is its kind above
STYLES = [("concrete", "Concrete"), ("metal", "Metal"), ("wood", "Wood"), ("snow", "Snow-covered")]
TILE_SNOWSIDE = 400.0           # the snow-capped side texture repeats every 4 m down, its cap at the top edge


# ------------------------------------------------------------------ textures (ours)
def tex_concrete(n=256):
    rnd = random.Random(11)
    noise = [[rnd.randint(-9, 9) for _ in range(n)] for _ in range(n)]
    def px(x, y):
        v = noise[y][x]
        if dev_room._near(x, n, 3) or dev_room._near(y, n, 3):       # a seam every 2 m
            v -= 46
        elif dev_room._near(x, n / 2, 2) or dev_room._near(y, n / 2, 2):   # a faint 1 m line
            v -= 16
        return (132 + v, 122 + v, 104 + v)                              # warm sand concrete: apart from grey floors
                                                                        # (darker than it looks: maps light it up a lot)
    return dev_room.tex_bc1(n, n, px)


def tex_metal(n=256):
    rnd = random.Random(5)
    noise = [[rnd.randint(-4, 4) for _ in range(n)] for _ in range(n)]
    def px(x, y):
        v = noise[y][x]
        if dev_room._near(x, n, 4) or dev_room._near(y, n, 4):
            return (52, 56, 62)
        if dev_room._near(x, n / 2, 2):                                 # panel seams every 1 m
            return (78, 83, 92)
        r = (x % 32 in (6, 7)) and (y % 32 in (6, 7))                   # rivets
        b = 66 + v + (20 if r else 0)
        return (b - 8, b, b + 12)                                         # dark blue steel
    return dev_room.tex_bc1(n, n, px)


# ------------------------------------------------------------------ Forge10: surfaces for the object look
def _vnoise(w, h, cells, seed):
    """tileable value noise, smooth (cosine-blended lattice of cells x cells), -1..1"""
    rnd = random.Random(seed)
    cw, ch = cells, max(1, cells * h // w)
    lat = [[rnd.uniform(-1, 1) for _ in range(cw)] for _ in range(ch)]
    out = []
    for y in range(h):
        fy = y * ch / h
        y0 = int(fy) % ch
        ty = (1 - math.cos((fy - int(fy)) * math.pi)) / 2
        row = []
        for x in range(w):
            fx = x * cw / w
            x0 = int(fx) % cw
            tx = (1 - math.cos((fx - int(fx)) * math.pi)) / 2
            a = lat[y0][x0] + (lat[y0][(x0 + 1) % cw] - lat[y0][x0]) * tx
            b = lat[(y0 + 1) % ch][x0] + (lat[(y0 + 1) % ch][(x0 + 1) % cw] - lat[(y0 + 1) % ch][x0]) * tx
            row.append(a + (b - a) * ty)
        out.append(row)
    return out


def _clamp(v):
    return max(0, min(255, int(round(v))))


def surf_concrete(w=256, h=256, seed=21):
    """poured concrete, 2 m formwork panels: blotches, fine grain, panel seams, tie holes (colour, height)"""
    rnd = random.Random(seed)
    big, mid = _vnoise(w, h, 4, seed), _vnoise(w, h, 16, seed + 1)
    col, hgt = [], []
    for y in range(h):
        cr, hr = [], []
        for x in range(w):
            v = 112 + big[y][x] * 10 + mid[y][x] * 5 + rnd.randint(-5, 5)
            d = 0.0
            if dev_room._near(x, w, 3) or dev_room._near(y, h, 3):
                v, d = v - 40, -1.0
            elif dev_room._near(y, h / 2, 2):
                v, d = v - 12, -0.4
            for cx, cy in ((w // 4, h // 4), (3 * w // 4, h // 4), (w // 4, 3 * h // 4), (3 * w // 4, 3 * h // 4)):
                if (x - cx) ** 2 + (y - cy) ** 2 <= 9:
                    v, d = v - 45, -1.0
            cr.append((_clamp(v), _clamp(v), _clamp(v - 4)))
            hr.append(d + mid[y][x] * 0.15)
        col.append(cr)
        hgt.append(hr)
    return col, hgt


def surf_metal(w=256, h=256, seed=5):
    """painted steel plate, 1 m panels with rivets, brushed along x, worn edges"""
    rnd = random.Random(seed)
    wear = _vnoise(w, h, 8, seed)
    streak = [rnd.uniform(-1, 1) for _ in range(h)]
    col, hgt = [], []
    for y in range(h):
        cr, hr = [], []
        for x in range(w):
            v = 74 + streak[y] * 4 + rnd.randint(-3, 3) + wear[y][x] * 6
            d = 0.0
            if dev_room._near(x, w / 2, 3) or dev_room._near(x, w, 3) or dev_room._near(y, h, 3):
                v, d = v - 26, -1.0
            else:
                for cx in (8, w // 2 - 8, w // 2 + 8, w - 8):
                    for cy in range(16, h, 32):
                        r2 = (x - cx) ** 2 + (y - cy) ** 2
                        if r2 <= 9:
                            v, d = v + 26 - r2 * 2, 1.0 - r2 / 10.0
            cr.append((_clamp(v - 6), _clamp(v), _clamp(v + 6)))
            hr.append(d)
        col.append(cr)
        hgt.append(hr)
    return col, hgt


def surf_wood(w=256, h=256, seed=9):
    """rough boards, 25 cm wide (8 per 2 m), staggered end joints, grain along the board"""
    rnd = random.Random(seed)
    n = 8
    ph = h // n
    boards = [(rnd.uniform(-14, 14), rnd.randrange(w), rnd.uniform(0, 6.28)) for _ in range(n)]
    fine = _vnoise(w, h, 32, seed)
    col, hgt = [], []
    for y in range(h):
        k = y // ph
        tint, joint, phase = boards[k]
        cr, hr = [], []
        for x in range(w):
            g = math.sin(x / w * 6.28 * 3 + (y % ph) / ph * 2.2 + phase + fine[y][x] * 1.6)
            v = 112 + tint + g * 9 + rnd.randint(-4, 4)
            d = g * 0.12
            if y % ph < 2 or min((x - joint) % w, (joint - x) % w) < 1:
                v, d = v - 55, -1.0
            cr.append((_clamp(v), _clamp(v * 0.72), _clamp(v * 0.47)))
            hr.append(d)
        col.append(cr)
        hgt.append(hr)
    return col, hgt


def surf_snow(w=256, h=256, seed=13):
    """packed snow on top of a piece: soft drifts, a little sparkle"""
    rnd = random.Random(seed)
    big, mid = _vnoise(w, h, 4, seed), _vnoise(w, h, 12, seed + 3)
    col, hgt = [], []
    for y in range(h):
        cr, hr = [], []
        for x in range(w):
            v = 222 + big[y][x] * 8 + mid[y][x] * 5 + (12 if rnd.random() < 0.004 else 0)
            cr.append((_clamp(v - 8), _clamp(v - 3), _clamp(v + 4)))
            hr.append(big[y][x] * 0.5 + mid[y][x] * 0.3)
        col.append(cr)
        hgt.append(hr)
    return col, hgt


def surf_snowside(w=256, h=512, seed=17):
    """2 m x 4 m: concrete under a snow cap at the top edge (v = 0 at the piece's top), frost fading down"""
    ccol, chgt = surf_concrete(w, h // 2, seed)
    edge = _vnoise(w, 8, 8, seed + 5)[0]
    rnd = random.Random(seed)
    col, hgt = [], []
    for y in range(h):
        cr, hr = [], []
        for x in range(w):
            cap = 24 + edge[x] * 10
            c, d = ccol[y % (h // 2)][x], chgt[y % (h // 2)][x]
            if y < cap:
                v = 220 + rnd.randint(-5, 5)
                c, d = (_clamp(v - 8), _clamp(v - 3), _clamp(v + 4)), 0.6
            elif y < cap + 40:
                f = 1 - (y - cap) / 40.0
                c = tuple(_clamp(c[i] + (205 - c[i]) * f * f * 0.75) for i in range(3))
            cr.append(c)
            hr.append(d)
        col.append(cr)
        hgt.append(hr)
    return col, hgt


def tex_from(col):
    h, w = len(col), len(col[0])
    return dev_room.tex_bc1(w, h, lambda x, y: col[y][x])


def _bc3_normal_block(ax, gy):
    """one BC3 block: X in the alpha part (8 levels), Y in green (R = B = 255)"""
    a0, a1 = max(ax), min(ax)
    if a0 == a1:
        out = bytes((a0, a1)) + b"\0" * 6
    else:
        pal = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
        bits = 0
        for k, v in enumerate(ax):
            bits |= min(range(8), key=lambda i: abs(pal[i] - v)) << (3 * k)
        out = bytes((a0, a1)) + bits.to_bytes(6, "little")
    g0, g1 = max(gy), min(gy)
    c0 = (31 << 11) | ((g0 * 63 + 127) // 255 << 5) | 31
    c1 = (31 << 11) | ((g1 * 63 + 127) // 255 << 5) | 31
    if c0 == c1:
        return out + struct.pack("<HHI", c0, c1, 0)
    q = lambda c: ((c >> 5) & 63) * 255 // 63
    p0, p1 = q(c0), q(c1)
    pal = [p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3]
    bits = 0
    for k, v in enumerate(gy):
        bits |= min(range(4), key=lambda i: abs(pal[i] - v)) << (2 * k)
    return out + struct.pack("<HHI", c0, c1, bits)


def _bc3_normal(xs, ys, w, h):
    out = bytearray()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            idx = [(by + j) * w + bx + i for j in range(4) for i in range(4)]
            out += _bc3_normal_block([xs[p] for p in idx], [ys[p] for p in idx])
    return bytes(out)


def _half(v, w, h):
    return [(v[(2 * y) * w + 2 * x] + v[(2 * y) * w + 2 * x + 1] + v[(2 * y + 1) * w + 2 * x] + v[(2 * y + 1) * w + 2 * x + 1] + 2) // 4
            for y in range(h // 2) for x in range(w // 2)]


def tex_normal(hgt, k=1.6):
    """LP2 normal map (format 31: BC3, X in alpha, Y in green) from a height field (texel units), mips to 32 px"""
    h, w = len(hgt), len(hgt[0])
    xs, ys = [], []
    for y in range(h):
        for x in range(w):
            dx = (hgt[y][(x + 1) % w] - hgt[y][x - 1]) * k
            dy = (hgt[(y + 1) % h][x] - hgt[y - 1][x]) * k
            l = math.sqrt(dx * dx + dy * dy + 1.0)
            xs.append(_clamp((-dx / l * 0.5 + 0.5) * 255))
            ys.append(_clamp((-dy / l * 0.5 + 0.5) * 255))
    chunks, cw, ch = [], w, h
    while True:
        chunks.append(_bc3_normal(xs, ys, cw, ch))
        if cw <= 32 or ch <= 32:
            break
        xs, ys = _half(xs, cw, ch), _half(ys, cw, ch)
        cw, ch = cw // 2, ch // 2
    hdr = bytearray(b"TEX\0") + struct.pack("<I", 0x87 | (1 << 24))
    hdr += struct.pack("<I", 2 | (len(chunks) << 4) | (1 << 9) | (w << 17)) + struct.pack("<I", h | (1 << 13))
    hdr += struct.pack("<I", 31)
    start = len(hdr) + 4 * len(chunks)
    table, body = bytearray(), bytearray()
    for c in chunks:
        table += struct.pack("<I", start + len(body))
        body += c
    return bytes(hdr + table + body)


# style: (surface for up-facing faces, for the rest, mask colour); surfaces: name -> (builder, tile cm u, tile cm v)
SURFACES = {"concrete": (surf_concrete, TILE, TILE), "metal": (surf_metal, TILE, TILE), "wood": (surf_wood, TILE, TILE),
            "snow": (surf_snow, TILE, TILE), "snowside": (surf_snowside, TILE, TILE_SNOWSIDE)}
STYLE_MATS = {"concrete": ("concrete", "concrete", (0, 0, 0)), "metal": ("metal", "metal", (70, 70, 70)),
              "wood": ("wood", "wood", (0, 0, 0)), "snow": ("snow", "snowside", (0, 0, 0))}


# ------------------------------------------------------------------ geometry
class Mesh:
    def __init__(self, mat):
        self.mat = mat
        self.tris = []     # ([p0, p1, p2], [uv..], normal, tangent, shade)

    def tri(self, ps, uvs, n, t, shade):
        a, b, c = ps
        cr = lp1_mod.ay_cross([b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)])
        if sum(cr[i] * n[i] for i in range(3)) < 0:
            ps, uvs = [a, c, b], [uvs[0], uvs[2], uvs[1]]
        self.tris.append((ps, uvs, n, t, shade))

    def quad(self, p, n, shade=None):
        """p: 4 corners in order around the quad; uv from the two axes the normal doesn't use"""
        n = _unit(n)
        ax = max(range(3), key=lambda i: abs(n[i]))
        if shade is None:
            shade = (0 if n[1] > 0.3 else 3) if ax == 1 else (1 if ax == 2 else 2)
        if ax == 1:
            uvf = lambda q: (q[0] / TILE, q[2] / TILE)
            t = (1, 0, 0)
        elif ax == 0:
            uvf = lambda q: (q[2] / TILE, -q[1] / TILE)
            t = (0, 0, 1)
        else:
            uvf = lambda q: (q[0] / TILE, -q[1] / TILE)
            t = (1, 0, 0)
        if ax == 1 and abs(n[1]) < 0.999:   # a slope: tangent along x still
            t = (1, 0, 0)
        uv = [uvf(q) for q in p]
        self.tri([p[0], p[1], p[2]], [uv[0], uv[1], uv[2]], n, t, shade)
        self.tri([p[0], p[2], p[3]], [uv[0], uv[2], uv[3]], n, t, shade)

    def box(self, x0, y0, z0, x1, y1, z1):
        self.quad([(x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1)], (0, 1, 0))
        self.quad([(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)], (0, -1, 0))
        self.quad([(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)], (1, 0, 0))
        self.quad([(x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1)], (-1, 0, 0))
        self.quad([(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], (0, 0, 1))
        self.quad([(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0)], (0, 0, -1))


def _unit(v):
    l = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / l for c in v)


def build_piece(spec, mat):
    m = Mesh(mat)
    kind = spec[0]
    if kind == "box":
        _, w, h, d = spec
        m.box(-w / 2, 0, -d / 2, w / 2, h, d / 2)
    elif kind == "ramp":
        _, w, h, d = spec
        x0, x1, z0, z1 = -w / 2, w / 2, -d / 2, d / 2
        m.quad([(x0, 0, z0), (x1, 0, z0), (x1, h, z1), (x0, h, z1)], (0, d, -h), shade=0)        # slope
        m.quad([(x0, 0, z0), (x1, 0, z0), (x1, 0, z1), (x0, 0, z1)], (0, -1, 0))                 # bottom
        m.quad([(x0, 0, z1), (x1, 0, z1), (x1, h, z1), (x0, h, z1)], (0, 0, 1))                  # back
        for x, s in ((x0, -1), (x1, 1)):                                                         # sides
            n = (s, 0, 0)
            m.tri([(x, 0, z0), (x, 0, z1), (x, h, z1)], [(z0 / TILE, 0), (z1 / TILE, 0), (z1 / TILE, -h / TILE)],
                  n, (0, 0, 1), 2)
    elif kind == "stairs":
        _, w, h, steps, run = spec
        rise = h / steps
        d = steps * run
        for i in range(steps):
            m.box(-w / 2, 0, -d / 2 + i * run, w / 2, (i + 1) * rise, -d / 2 + (i + 1) * run)
    return m


def encode_model(m, tex_paths):
    """one mesh, one material; returns (bytes, info for the DLL)"""
    flags, bits, vf, stride, tail = lp1_mod.TEMPLATES["lightmap"]
    out = lp1_mod.Lp2Model()
    out.textures = list(tex_paths)
    bm, mm = MATS[m.mat]
    names = [p.split("\\")[-1] for p in tex_paths]
    w = [flags, bits, 0] + [0] * 9 + list(tail)
    for slot, tn in ((lp1_mod.SLOT_BM, bm), (lp1_mod.SLOT_NM, "flat_NM"), (lp1_mod.SLOT_MM, mm),
                     (lp1_mod.SLOT_LM, "shade_LM"), (lp1_mod.SLOT_CM, "area_CM")):
        w[3 + slot] = names.index(tn) + 1
    for c in range(3):
        w[20 + c] = struct.unpack("<I", struct.pack("<f", 1.0))[0]
    out.materials = [w]
    half = lambda f: struct.pack("<e", f)
    enc = lambda v: bytes(max(0, min(254, int(round(c * 127 + 127)))) for c in v[:3]) + b"\xff"
    vb, idx, P = bytearray(), [], []
    for (ps, uvs, n, t, shade) in m.tris:
        lu, lv = dev_room.shade_uv(shade)
        for p, uv in zip(ps, uvs):
            vb += struct.pack("<3f", *p) + enc(n) + enc(t) + half(uv[0]) + half(uv[1]) + half(lu) + half(lv)
            idx.append(len(P))
            P.append(p)
    nv = len(P)
    out.meshes = [dict(mask=0xFDF7, vcount=nv, packed=0 | (0 << 12) | (0xFF << 24), b8=1, order=0, stride=stride, prim=3,
                       vstart=0, voff=0, vfmt=vf, istart=0, icount=len(idx), ibase=0, nbox=1, batch=0, imin=0,
                       imax=nv - 1, ptr=0)]
    out.boxes = [lp1_mod.bounds_record(P)]
    mn, mx, sph = lp1_mod.model_bounds(P)
    out.groups = [struct.pack("<IIII4f", 0, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph)]
    out.vb, out.indices = bytes(vb), idx
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    data = out.encode()
    chk = lp1_mod.Lp2Model(data).check()
    if chk:
        raise RuntimeError("model check: %s" % chk[:3])
    h = struct.unpack_from("<HHHHIIIIIIIIIIIII", data, 4)
    o_mesh, o_vb = h[13], h[14]
    info = dict(vb=o_vb, vcount=nv, stride=stride, box=o_mesh + 0x30 + 4, group=0x80, bmin=mn, bmax=mx)
    assert data[o_vb:o_vb + len(vb)] == bytes(vb)
    return data, info


# Forge10: the object look (lp1_casing.py's one-joint layout; Om8250's lit material)
VF_RIGID = 0x01CB8011
TAIL_LIT = [0x3F800000, 0x89, 0x7752C098, 0x26AC32E8, 0xBCF5C28F, 0x3FA00000, 0x41800000, 0x3E000000, 0x3F800000,
            0x3F800000, 0x3F800000, 0, 0x3F000000, 0x41200000, 0, 0x3F000000, 0x3F800000, 0, 0, 0, 0, 0, 0,
            0x3E4CCCCD, 0, 8, 0, 0]
IDENT = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]


def object_tris(m, style):
    """the piece's triangles with the style's surfaces: [(surface, [p0, p1, p2], [uv..], normal, tangent)]. UVs are
    planar by the face's main axis; sides count v down from the piece's top (the snow cap sits on the top edge)."""
    top_s, side_s, _ = STYLE_MATS[style]
    top = max(p[1] for (ps, *_r) in m.tris for p in ps)
    out = []
    for (ps, _uv, n, _t, _sh) in m.tris:
        ax = max(range(3), key=lambda i: abs(n[i]))
        surf = top_s if (ax == 1 and n[1] > 0.3) else side_s
        _, tu, tv = SURFACES[surf]
        if ax == 1:
            uvf, t = (lambda q: (q[0] / tu, q[2] / tv)), (1, 0, 0)
        elif ax == 0:
            uvf, t = (lambda q: (q[2] / tu, (top - q[1]) / tv)), (0, 0, 1)
        else:
            uvf, t = (lambda q: (q[0] / tu, (top - q[1]) / tv)), (1, 0, 0)
        out.append((surf, ps, [uvf(q) for q in ps], n, t))
    return out


def encode_object(m, style, tex_index):
    """one-joint object MOD in model space; tex_index: texture path -> 1-based index in the model's list"""
    import lp1_char
    tris = object_tris(m, style)
    surfs = []
    for t in tris:
        if t[0] not in surfs:
            surfs.append(t[0])
    mask_tex = "s_%s_MM" % style
    textures = sorted(tex_index, key=lambda p: tex_index[p])
    names = [p.split("\\")[-1] for p in textures]
    materials = []
    for s in surfs:
        w = [0x80000043, 0x4881, 0] + [0] * 9 + TAIL_LIT
        w[3 + lp1_mod.SLOT_BM] = names.index("s_%s_BM" % s) + 1
        w[3 + lp1_mod.SLOT_NM] = names.index("s_%s_NM" % s) + 1
        w[3 + lp1_mod.SLOT_MM] = names.index(mask_tex) + 1
        materials.append(w)
    P = [p for t in tris for p in t[1]]
    mn = tuple(min(p[a] for p in P) for a in range(3))
    mx = tuple(max(p[a] for p in P) for a in range(3))
    S = max(max(b - a for a, b in zip(mn, mx)), 1.0)
    centre = tuple((a + b) / 2 for a, b in zip(mn, mx))
    radius = max(math.dist(p, centre) for p in P)
    q = lambda p: tuple(max(0, min(32767, int(round((p[a] - mn[a]) / S * 32767)))) for a in range(3))
    qp = lambda p: tuple(mn[a] + c / 32767 * S for a, c in enumerate(q(p)))
    u8 = lambda v: bytes(lp1_char.u8n(c) for c in v[:3])
    vb, indices, mrecs, boxes, nv = bytearray(), [], [], [], 0
    for k, s in enumerate(surfs):
        mine = [t for t in tris if t[0] == s]
        first, istart = nv, len(indices)
        for (_, ps, uvs, n, tg) in mine:
            for p, uv in zip(ps, uvs):
                vb += struct.pack("<3hH", *q(p), 0) + u8(n) + b"\x7f" + u8(tg) + b"\xff"
                vb += struct.pack("<HH", lp1_char.f16(uv[0]), lp1_char.f16(uv[1]))
                indices.append(nv)
                nv += 1
        boxes.append(lp1_char.bounds_box([qp(p) for (_, ps, *_r) in mine for p in ps], 0))
        mrecs.append(dict(mask=0xFFFF, vcount=nv - first, packed=0 | (k << 12) | (0xFF << 24), b8=0x09, order=0,
                          stride=20, prim=3, vstart=first, voff=0, vfmt=VF_RIGID, istart=istart,
                          icount=len(indices) - istart, ibase=0, nbox=1, batch=k, imin=first, imax=nv - 1, ptr=0))
    groups = [struct.pack("<4I", 0, 0, 0, 0) + struct.pack("<4f", *(centre + (radius,)))]
    furthest = max(math.dist(p, (0.0, 0.0, 0.0)) for p in P)
    deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, mn[0], mn[1], mn[2], 1]
    remap = bytearray(b"\xff" * 256)
    remap[0] = 0
    bones = struct.pack("<BBBBff3f", 0, 255, 0, 0, furthest, 0.0, 0.0, 0.0, 0.0) + struct.pack("<16f", *IDENT)
    bones += struct.pack("<16f", *deq) + bytes(remap)
    o_bone = 0x80
    o_group = o_bone + len(bones)
    o_tex = o_group + 32 * len(groups)
    o_mesh = o_tex + 64 * len(textures) + 0xA0 * len(materials)
    o_vb = o_mesh + 0x30 * len(mrecs) + 4 + 0x90 * len(boxes)
    o_ib = o_vb + len(vb)
    out = bytearray(b"MOD\0")
    out += struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, 1, len(mrecs), len(materials), nv, len(indices),
                       len(indices) // 3, len(vb), len(textures), len(groups), o_bone, o_group, o_tex, o_mesh,
                       o_vb, o_ib, 0)
    out += struct.pack("<4f", *(centre + (radius,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,))) + struct.pack("<4I", 1000, 3000, 3, 0)
    out += bones
    for g in groups:
        out += g
    for t in textures:
        out += t.encode("latin1").ljust(64, b"\0")
    for w in materials:
        out += struct.pack("<40I", *w)
    for r in mrecs:
        out += lp1_char._MESH.pack(*[r[k] for k in lp1_char.MESH_FIELDS])
    out += struct.pack("<I", len(boxes))
    for b in boxes:
        out += b
    out += vb + struct.pack("<%dH" % len(indices), *indices)
    return bytes(out), dict(triangles=len(indices) // 3, materials=len(materials))


def encode_sbc(m):
    s = lp1_sbc.Sbc()
    s.materials = [lp1_sbc.Material(*SBC_ATTR)]
    weld, verts, polys = {}, [], []
    for (ps, _, _, _, _) in m.tris:
        ids = []
        for p in ps:
            key = tuple(round(x * 10) for x in p)
            if key not in weld:
                weld[key] = len(verts)
                verts.append(tuple(lp1_sbc.f32(x) for x in p))
            ids.append(weld[key])
        if len(set(ids)) == 3:
            polys.append(ids)
    p = lp1_sbc.Part()
    p.ptr, p.first_poly, p.first_vert, p.part_id = 0, 0, 0, -1
    p.npoly, p.nvert = len(polys), len(verts)
    s.parts = [p]
    s.verts = verts
    s.polys = [(lp1_sbc.normal(verts[a], verts[b], verts[c]), a, b, c, 0) for (a, b, c) in polys]
    s.rebuild()
    out = s.write(keep_garbage=False)
    probs = lp1_sbc.verify(lp1_sbc.Sbc.read(out))
    if probs:
        raise RuntimeError(probs[:3])
    return out, len(polys)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC, help="<game>\\nativePC\\lpc")
    a = ap.parse_args()
    root = os.path.dirname(a.out)
    P = lambda rel: os.path.join(root, rel)
    files = []

    def put(rel, data):
        stage_mod.write(P(rel), data)
        files.append(rel)

    T = K + "\\tex\\"
    scr2 = mtlib.Arc(os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", "aArea_1_08_scr.arc"))
    cube, _ = stage_mod.area_cube_tex(scr2)
    texs = {"concrete_BM": tex_concrete(), "metal_BM": tex_metal(), "shade_LM": dev_room.tex_shades(),
            "flat_NM": stage_mod.flat_normal_tex(), "black_MM": stage_mod.black_mask_tex(),
            "white_MM": dev_room.tex_solid((255, 255, 255), fmt=25, group=2), "area_CM": cube}
    # Forge10: the object look's surfaces (BM / NM per surface, one mask per style)
    for s, (fn, _tu, _tv) in SURFACES.items():
        col, hgt = fn()
        texs["s_%s_BM" % s] = tex_from(col)
        texs["s_%s_NM" % s] = tex_normal(hgt)
    for st, (_a, _b, mm) in STYLE_MATS.items():
        texs["s_%s_MM" % st] = dev_room.tex_solid(mm, fmt=25, group=2)
    for n, d in texs.items():
        put(T + n + ".tex", d)
    tex_paths = [T + n for n in ("flat_NM", "shade_LM", "area_CM", "black_MM", "white_MM", "concrete_BM", "metal_BM")]
    obj_texs = [T + n for n in texs if n.startswith("s_")]
    obj_index = {p: i + 1 for i, p in enumerate(obj_texs)}
    lines = ["# Construct building-block kit (work\\lp1-port\\construct_kit.py, Forge2 2026-12-08). Read by dev\\construct_kit.cpp.",
             "# piece <name> <kind> <sx> <sy> <sz> <vb offset> <vertex count> <stride> <mesh box offset> <group offset> <label>",
             "# tex <path> (load before the model: the model asks cache-only)"]
    for t in tex_paths + obj_texs:
        lines.append("tex %s" % t)
    lines.append("# style <id> <label>; look <piece> <style> <object model> (Forge10: the lit object look)")
    for sid, label in STYLES:
        lines.append("style %s %s" % (sid, label))
    rep = {}
    for name, (label, mat, spec) in PIECES.items():
        m = build_piece(spec, mat)
        mod, info = encode_model(m, tex_paths)
        sbc, npoly = encode_sbc(m)
        put(K + "\\" + name + ".mod", mod)
        put(K + "\\" + name + ".sbc", sbc)
        size = [info["bmax"][i] - info["bmin"][i] for i in range(3)]
        lines.append("piece %s %s %g %g %g %d %d %d %d %d %s" % (name, mat, size[0], size[1], size[2], info["vb"],
                     info["vcount"], info["stride"], info["box"], info["group"], label))
        rep[name] = dict(triangles=len(m.tris), collision_polys=npoly, size=size)
        for sid, _label in STYLES:
            om, _info = encode_object(m, sid, obj_index)
            put(K + "\\" + name + "_" + sid + ".mod", om)
            lines.append("look %s %s %s" % (name, sid, K + "\\" + name + "_" + sid))
    put(K + "\\kit.txt", ("\r\n".join(lines) + "\r\n").encode())
    print("kit: %d pieces, %d files -> %s" % (len(PIECES), len(files), a.out))
    for k, v in rep.items():
        print("  %-10s %3d tris, %3d collision polys, size %s" % (k, v["triangles"], v["collision_polys"],
                                                                 " x ".join("%g" % s for s in v["size"])))


if __name__ == "__main__":
    main()
