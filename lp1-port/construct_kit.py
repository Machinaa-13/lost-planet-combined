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
    for n, d in texs.items():
        put(T + n + ".tex", d)
    tex_paths = [T + n for n in ("flat_NM", "shade_LM", "area_CM", "black_MM", "white_MM", "concrete_BM", "metal_BM")]
    lines = ["# Construct building-block kit (work\\lp1-port\\construct_kit.py, Forge2 2026-12-08). Read by dev\\construct_kit.cpp.",
             "# piece <name> <kind> <sx> <sy> <sz> <vb offset> <vertex count> <stride> <mesh box offset> <group offset> <label>",
             "# tex <path> (load before the model: the model asks cache-only)"]
    for t in tex_paths:
        lines.append("tex %s" % t)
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
    put(K + "\\kit.txt", ("\r\n".join(lines) + "\r\n").encode())
    print("kit: %d pieces, %d files -> %s" % (len(PIECES), len(files), a.out))
    for k, v in rep.items():
        print("  %-10s %3d tris, %3d collision polys, size %s" % (k, v["triangles"], v["collision_polys"],
                                                                 " x ".join("%g" % s for s in v["size"])))


if __name__ == "__main__":
    main()
