"""The dev room (Lab, 2026-11-03): our own test level for agents and Chris, generated from nothing but our writers.

python dev_room.py [--out <game>\\nativePC\\lpc] [--check]

It is an LP1-style "stage" on the borrowed aArea_1_08 (like every LP1 stage, notes\\lp1-map-test.md section 10): the
area's own script list with its entries swapped, loaded through the DLL's getResource redirect tables. Nothing of
Capcom's is edited and nothing is read from D:\\Steam: the templates are the copies in source-files\\LP2 and our own
generated LP1 files (s104's / s223's ObjSet and unit archives, which already hold LP2's own unit resources).

Writes only new files (under game\\LP2\\nativePC\\lpc\\):
  dev\\tex\\*.tex                 grid floor (1 m / 10 m lines), height-banded walls, snow, targets, pads, digits,
                                 shade lightmap, flat normal, black / white masks, the area's environment cube
  dev\\room.mod                   every visible surface (MOD v0xC5, lightmapped scenery template, one material each)
  dev\\atari_dev.sbc / tama_dev.sbc   walk / bullet collision (SBC writer lp1_sbc.py); snow has its own material
  dev\\havdev.hkx                 Havok floor for grenades / ragdolls (lp1_hkx.py)
  dev\\Navi.lnv                   partner nav mesh (lp1_lnv.py)
  dev\\ScrList.rsl, InitPos.ips, AreaHit_off.ahl, AreaSet_off.asl, Scr_aArea_1_08_windows.sdl
  dev\\ObjSet_dev.osf + dev_units.arc   spawn templates (group 100, never woken) + the data post (group 0)
  dev\\env\\*.sdl                 the "neutral" and "lp2" light presets
  dev\\devroom.txt                pads and camera poses for the DLL (work\\dll\\src\\dev\\devroom.cpp reads it)
  redirect_dev.txt               the room; redirect_devlight_<preset>.txt in front of it picks the light
                                 (neutral, lp2, 223 = LP1 s223 look, 104, 111). Names never contain "_sNNN", so
                                 the LP1 mission runtime, weather and scenery code see no stage (StageFromTables).
  dev\\manifest.json              what was written, sizes, the layout
Load: door `dev room [preset]` / `warp dev`, or F11 > Load a level > "Dev room". notes\\dev-room.md.
Units: centimetres, y up. Layout below in metres (M()).
"""
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_mod, lp1_sbc, stage_mod, build_stage
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf"))
import xfs8, osf

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
AREA = "aArea_1_08"
D = "lpc\\dev"
M = lambda m: m * 100.0       # metres -> cm
CELL = 1000.0                 # texture tile = 10 m (UVs restart in every 10 m cell: f16 precision)

# ================================================================== layout (metres; x east, z north, y up)
FLOOR = 150                   # floor x, z in [-150, 150]
PERIM_H = 5
SPAWN = (0.0, 0.0, 0.0)
STAND = dict(c=(0.0, 15.0), half=1.0, h=0.3)                      # the model stand (2 x 2 m, 30 cm)
PILLARS = [(20, 2), (30, 5), (40, 10), (50, 15), (60, 20)]       # (x centre, height), z centre 0, 4 x 4 m
STEPWALL = dict(z0=60, z1=64, x0=20, heights=[2, 5, 10, 15, 20], w=10)   # sections west -> east
STEPWALL_MARKS = [10, 15, 20, 30, 40, 50]                         # floor labels: distance to the wall face (z = 60)
PLATFORM = dict(x0=-74, x1=-26, z0=40, z1=46, h=5)
RAMPS = [(-72, -64, 15), (-60, -52, 30), (-48, -40, 45)]          # (x0, x1, degrees), rising north to the platform
STAIRS = dict(x0=-36, x1=-28, rise=0.25, run=0.35)                # 20 steps of 25 cm to 5 m
SNOW = dict(x0=-60, x1=-20, z0=-20, z1=20)
RANGE = dict(line_z=-10, x=0.0, dists=[10, 25, 50, 100])          # targets at line_z - d
VSBAY = dict(x0=-72, x1=-28, z0=-72, z1=-38, pads=[-64, -50, -36], pad_z=-55, pad_half=4)
ARENA = dict(x0=-75, x1=75, z0=80, z1=148)
MIRROR = dict(x0=30, x1=40, shiny_z=-30, matte_z=-45, h=6, t=0.5)
DATAPOST = (-8.0, 0.0, 2.0)
TEMPLATE_PEN = (135.0, -140.0)   # where the (disabled) spawn templates of ObjSet_dev sit: the far south-east corner

PADS = {  # name: (x, y, z) metres; door: spawn <class> <pad>
    "here": None, "stand": (0, 0.3, 15), "hm1": (6, 0, 8), "hm2": (-6, 0, 8), "ak1": (0, 0, 30), "ak2": (12, 0, 30),
    "arena": (0, 0, 115), "arena2": (-30, 0, 115), "vs1": (-64, 0, -55), "vs2": (-50, 0, -55), "vs3": (-36, 0, -55),
    "snow": (-40, 0, 0), "ledge20": (60, 20, 0), "platform": (-50, 5, 43),
}
for d in RANGE["dists"]:
    PADS["range%d" % d] = (RANGE["x"] + 3.0, 0, RANGE["line_z"] - d)
POSES = {  # name: (eye xyz, target xyz, fov) metres / degrees; "front/side/back/top/left/right" are player-relative (DLL)
    "overview": ((0, 60, -95), (0, 0, 20), 60), "hub": ((0, 4, -12), (0, 1.5, 10), 55),
    "ledges": ((40, 12, -38), (40, 8, 0), 55), "stepwall": ((45, 10, 20), (45, 9, 62), 60),
    "ramps": ((-50, 9, 12), (-50, 3, 40), 60), "snow": ((-40, 8, -32), (-40, 0, 0), 55),
    "range": ((0, 3, -4), (0, 1.2, -60), 40), "vsbay": ((-50, 12, -20), (-50, 0, -55), 60),
    "arena": ((0, 30, 50), (0, 0, 115), 65), "mirror": ((35, 2, -37.5), (35, 2.5, -30), 70),
    "datapost": ((-4, 2, -3), (-8, 1, 2), 50),
    "stand-front": ((0, 1.4, 19.5), (0, 1.2, 15), 40), "stand-back": ((0, 1.4, 10.5), (0, 1.2, 15), 40),
    "stand-side": ((4.5, 1.4, 15), (0, 1.2, 15), 40), "stand-top": ((0.01, 7.5, 15), (0, 0.3, 15), 40),
}


# ================================================================== textures (LP2 TEX v0x87, BC1)
_dxt1 = stage_mod._dxt1_encode


def tex_bc1(w, h, px, fmt=19, group=1, min_mip=32):
    """px(x, y) -> (r, g, b) sRGB bytes for the top level; mips by 2x2 averaging, down to min_mip (LP2's rule)."""
    lvl = [[px(x, y) for x in range(w)] for y in range(h)]
    levels = []
    while True:
        lw, lh = len(lvl[0]), len(lvl)
        out = bytearray()
        for by in range(0, lh, 4):
            for bx in range(0, lw, 4):
                out += _dxt1([lvl[min(by + j, lh - 1)][min(bx + i, lw - 1)] for j in range(4) for i in range(4)])
        levels.append(bytes(out))
        if lw <= min_mip or lh <= min_mip or lw < 8 or lh < 8:
            break
        lvl = [[tuple((lvl[2 * y][2 * x][c] + lvl[2 * y][2 * x + 1][c] + lvl[2 * y + 1][2 * x][c] +
                       lvl[2 * y + 1][2 * x + 1][c] + 2) // 4 for c in range(3)) for x in range(lw // 2)]
               for y in range(lh // 2)]
    n = len(levels)
    hdr = b"TEX\0" + struct.pack("<I", 0x87 | (group << 24))
    hdr += struct.pack("<I", 2 | (n << 4) | (1 << 9) | (w << 17)) + struct.pack("<I", h | (1 << 13))
    hdr += struct.pack("<I", fmt)
    start = len(hdr) + 4 * n
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return hdr + bytes(table) + bytes(body)


def _near(v, step, width):
    """distance in texels of v to the nearest multiple of step is below width/2"""
    r = v % step
    return min(r, step - r) < width / 2.0


def tex_grid(n=512):
    """10 m x 10 m floor tile: light grey, 1 m lines, a stronger 5 m line, a dark 10 m border."""
    s = n / 10.0
    def px(x, y):
        if _near(x, n, 7) or _near(y, n, 7):
            return (38, 40, 44)
        if _near(x, s * 5, 4) or _near(y, s * 5, 4):
            return (70, 74, 80)
        if _near(x, s, 2.5) or _near(y, s, 2.5):
            return (98, 102, 108)
        ck = ((x // int(s)) + (y // int(s))) % 2
        return (150, 153, 157) if ck else (143, 146, 150)
    return tex_bc1(n, n, px)


def tex_wall(n=512):
    """10 m x 10 m wall tile (v = 0 at the top of a 10 m band): 1 m height lines, orange 5 m / 10 m lines."""
    s = n / 10.0
    def px(x, y):
        if _near(y, n, 8):
            return (235, 120, 25)
        if _near(y, s * 5, 6):
            return (225, 150, 40)
        if _near(y, s, 3):
            return (60, 64, 74)
        if _near(x, s, 2):
            return (100, 106, 118)
        return (122, 130, 144)
    return tex_bc1(n, n, px)


def tex_snow(n=256):
    import random
    rnd = random.Random(7)
    noise = [[rnd.randint(-6, 6) for _ in range(n)] for _ in range(n)]
    def px(x, y):
        v = 236 + noise[y][x] + (4 if ((x // 32) + (y // 32)) % 2 else 0)
        return (v - 6, v - 2, min(255, v + 4))
    return tex_bc1(n, n, px)


def tex_target(n=256):
    c = (n - 1) / 2.0
    def px(x, y):
        r = math.hypot(x - c, y - c) / (n / 2.0)
        if r > 0.98:
            return (40, 40, 40)
        if r < 0.08:
            return (20, 20, 20)
        return (210, 30, 30) if int(r * 10) % 2 == 0 else (240, 240, 240)
    return tex_bc1(n, n, px)


def tex_pad(n=256):
    def px(x, y):
        e = min(x, y, n - 1 - x, n - 1 - y)
        if e < 20:
            return (230, 190, 20) if ((x + y) // 16) % 2 else (25, 25, 25)
        if abs(x - n / 2) < 4 or abs(y - n / 2) < 4:
            return (230, 190, 20)
        return (60, 62, 66)
    return tex_bc1(n, n, px)


def tex_solid(rgb, n=32, fmt=19, group=1):
    return tex_bc1(n, n, lambda x, y: rgb, fmt=fmt, group=group)


# 5 x 7 digit font
FONT = {
    "0": ["01110", "10001", "10011", "10101", "11001", "10001", "01110"],
    "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    "2": ["01110", "10001", "00001", "00010", "00100", "01000", "11111"],
    "3": ["11111", "00010", "00100", "00010", "00001", "10001", "01110"],
    "4": ["00010", "00110", "01010", "10010", "11111", "00010", "00010"],
    "5": ["11111", "10000", "11110", "00001", "00001", "10001", "01110"],
    "6": ["00110", "01000", "10000", "11110", "10001", "10001", "01110"],
    "7": ["11111", "00001", "00010", "00100", "01000", "01000", "01000"],
    "8": ["01110", "10001", "10001", "01110", "10001", "10001", "01110"],
    "9": ["01110", "10001", "10001", "01111", "00001", "00010", "01100"],
}
GLYPH_W, GLYPH_H, ATLAS_W, ATLAS_H = 40, 64, 512, 64   # glyph i at u = i * 40 / 512


def tex_digits():
    def px(x, y):
        i, gx = divmod(x, GLYPH_W)
        if i > 9:
            return (20, 22, 26)
        fx, fy = (gx - 5) // 6, (y - 11) // 6     # 5 x 7 cells of 6 px, 5 px margin
        if 0 <= fx < 5 and 0 <= fy < 7 and FONT[str(i)][fy][fx] == "1":
            return (245, 245, 240)
        return (20, 22, 26)
    return tex_bc1(ATLAS_W, ATLAS_H, px, min_mip=8)


SHADES = [255, 228, 200, 160]   # top / faces along +-z / faces along +-x / undersides (lightmap texel blocks)


def tex_shades():
    """16 x 16 lightmap: block k (4 x 4 texels, row 0) = SHADES[k]; a face samples the centre of its block."""
    return tex_bc1(16, 16, lambda x, y: (SHADES[min(3, x // 4)],) * 3, min_mip=16)


def shade_uv(k):
    return ((k * 4 + 2) / 16.0, 2 / 16.0)


# ================================================================== geometry
class Geo:
    """Triangles with a material, per-vertex uv, a shade (lightmap block), a collision kind (None = visual only)."""

    def __init__(self):
        self.tris = []   # (mat, [p0, p1, p2], [uv0, uv1, uv2], normal, tangent, shade, coll)

    def tri(self, mat, ps, uvs, n, t, shade, coll):
        a, b, c = ps
        cr = lp1_mod.ay_cross([b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)])
        if sum(cr[i] * n[i] for i in range(3)) < 0:
            ps, uvs = [a, c, b], [uvs[0], uvs[2], uvs[1]]
        self.tris.append((mat, ps, uvs, n, t, shade, coll))

    def rect(self, axis, sign, c, a0, a1, b0, b1, mat, shade=None, coll="hard", matfn=None, collfn=None):
        """Axis-aligned rectangle split at the 10 m grid. axis 'y' (plane y = c; a = x, b = z), 'x' (plane x = c;
        a = z, b = y) or 'z' (plane z = c; a = x, b = y). sign: +1 / -1 normal direction. Horizontal faces get
        u = x, v = z; vertical faces u = horizontal, v from the top of each 10 m height band."""
        if a1 <= a0 or b1 <= b0:
            return
        n = {"y": (0, sign, 0), "x": (sign, 0, 0), "z": (0, 0, sign)}[axis]
        t = (0, 0, 1) if axis == "x" else (1, 0, 0)
        if shade is None:
            shade = {"y": 0 if sign > 0 else 3, "z": 1, "x": 2}[axis]

        def cuts(lo, hi):
            out, v = [lo], (math.floor(lo / CELL) + 1) * CELL
            while v < hi - 1e-3:
                out.append(v)
                v += CELL
            return out + [hi]
        A, B = cuts(a0, a1), cuts(b0, b1)
        for i in range(len(A) - 1):
            for j in range(len(B) - 1):
                aa, ab, ba, bb = A[i], A[i + 1], B[j], B[j + 1]
                ca = math.floor((aa + ab) / 2 / CELL) * CELL
                cb = math.floor((ba + bb) / 2 / CELL) * CELL
                if axis == "y":
                    P = lambda a, b: (a, c, b)
                    U = lambda a, b: ((a - ca) / CELL, (b - cb) / CELL)
                else:
                    P = (lambda a, b: (c, b, a)) if axis == "x" else (lambda a, b: (a, b, c))
                    U = lambda a, b: ((a - ca) / CELL, (cb + CELL - b) / CELL)
                m = matfn((aa + ab) / 2, (ba + bb) / 2) if matfn else mat
                k = collfn((aa + ab) / 2, (ba + bb) / 2) if collfn else coll
                q = [(aa, ba), (ab, ba), (aa, bb), (ab, bb)]
                p = [P(*x) for x in q]
                uv = [U(*x) for x in q]
                self.tri(m, [p[0], p[1], p[2]], [uv[0], uv[1], uv[2]], n, t, shade, k)
                self.tri(m, [p[1], p[3], p[2]], [uv[1], uv[3], uv[2]], n, t, shade, k)

    def box(self, x0, y0, z0, x1, y1, z1, mat, top=None, bottom=False, coll="hard", front=None):
        """front: material for the -z face (targets)."""
        self.rect("y", 1, y1, x0, x1, z0, z1, top or mat, coll=coll)
        if bottom:
            self.rect("y", -1, y0, x0, x1, z0, z1, mat, coll=coll)
        self.rect("x", 1, x1, z0, z1, y0, y1, mat, coll=coll)
        self.rect("x", -1, x0, z0, z1, y0, y1, mat, coll=coll)
        self.rect("z", 1, z1, x0, x1, y0, y1, mat, coll=coll)
        self.rect("z", -1, z0, x0, x1, y0, y1, front or mat, coll=coll)

    def quad(self, mat, p00, p10, p01, p11, uv00, uv10, uv01, uv11, n, t, shade, coll):
        self.tri(mat, [p00, p10, p01], [uv00, uv10, uv01], n, t, shade, coll)
        self.tri(mat, [p10, p11, p01], [uv10, uv11, uv01], n, t, shade, coll)

    def decal(self, mat, x0, z0, x1, z1, u0=0.0, v0=0.0, u1=1.0, v1=1.0, y=3.0, south=False):
        """Visual-only quad 3 cm above the floor (labels, pads), readable looking north: LP2 is right-handed with y
        up, so facing +z the +x side is on your LEFT: u runs from +x to -x, v from +z (top) to -z. south: readable
        looking south (u from -x to +x, v from -z to +z)."""
        if south:
            self.quad(mat, (x0, y, z0), (x1, y, z0), (x0, y, z1), (x1, y, z1), (u0, v0), (u1, v0), (u0, v1), (u1, v1),
                      (0, 1, 0), (1, 0, 0), 0, None)
            return
        self.quad(mat, (x1, y, z1), (x0, y, z1), (x1, y, z0), (x0, y, z0), (u0, v0), (u1, v0), (u0, v1), (u1, v1),
                  (0, 1, 0), (-1, 0, 0), 0, None)

    def label(self, text, cx, cz, h=1.2, y=3.0, south=False):
        """Digits on the floor, centred on (cx, cz) cm, readable when looking north (south=True: looking south)."""
        w = h * GLYPH_W / GLYPH_H * 100.0
        sg = 1.0 if south else -1.0           # looking north the first glyph is on the +x (left) side
        x = cx - sg * w * len(text) / 2.0
        for ch in text:
            i = int(ch)
            xa, xb = sorted((x, x + sg * w))
            self.decal("digits", xa, cz - h * 50.0, xb, cz + h * 50.0, i * GLYPH_W / ATLAS_W, 0.0,
                       (i + 1) * GLYPH_W / ATLAS_W, 1.0, y, south)
            x += sg * w


def build_layout():
    g = Geo()
    F = M(FLOOR)
    snow = lambda a, b: SNOW["x0"] * 100 <= a <= SNOW["x1"] * 100 and SNOW["z0"] * 100 <= b <= SNOW["z1"] * 100
    g.rect("y", 1, 0.0, -F, F, -F, F, "grid", matfn=lambda a, b: "snow" if snow(a, b) else "grid",
           collfn=lambda a, b: "snow" if snow(a, b) else "hard")
    # perimeter wall (inner faces + top)
    t, H = 100.0, M(PERIM_H)
    g.box(-F - t, 0, -F - t, F + t, H, -F, "wall")
    g.box(-F - t, 0, F, F + t, H, F + t, "wall")
    g.box(-F - t, 0, -F, -F, H, F, "wall")
    g.box(F, 0, -F, F + t, H, F, "wall")
    # model stand
    sx, sz = M(STAND["c"][0]), M(STAND["c"][1])
    hh = M(STAND["half"])
    g.box(sx - hh, 0, sz - hh, sx + hh, M(STAND["h"]), sz + hh, "stand")
    # pillars (heights 2..20 m) with their height on the floor in front
    for x, h in PILLARS:
        g.box(M(x - 2), 0, M(-2), M(x + 2), M(h), M(2), "wall", top="grid")
        g.label(str(h), M(x), M(-4))
    # distance marks east along z = -8: 10 .. 60 m from the spawn
    for d in range(10, 70, 10):
        g.label(str(d), M(d), M(-8), h=0.8)
    # step wall: sections 2/5/10/15/20 m, distance labels to its face
    for i, h in enumerate(STEPWALL["heights"]):
        x0 = STEPWALL["x0"] + i * STEPWALL["w"]
        g.box(M(x0), 0, M(STEPWALL["z0"]), M(x0 + STEPWALL["w"]), M(h), M(STEPWALL["z1"]), "wall", top="grid")
        g.label(str(h), M(x0 + STEPWALL["w"] / 2), M(STEPWALL["z0"] - 1.5), h=0.9)
    for d in STEPWALL_MARKS:
        g.label(str(d), M(15), M(STEPWALL["z0"] - d))
    # platform with ramps (15 / 30 / 45 degrees) and stairs
    P = PLATFORM
    g.box(M(P["x0"]), 0, M(P["z0"]), M(P["x1"]), M(P["h"]), M(P["z1"]), "wall", top="grid")
    for x0, x1, deg in RAMPS:
        L = P["h"] / math.tan(math.radians(deg))
        za, zb, yh = M(P["z0"] - L), M(P["z0"]), M(P["h"])
        n = (0.0, math.cos(math.radians(deg)), -math.sin(math.radians(deg)))
        slope = math.hypot(zb - za, yh)
        segs = max(1, math.ceil(slope / CELL))
        X0, X1 = M(x0), M(x1)
        ca = math.floor(X0 / CELL) * CELL
        for s in range(segs):
            f0, f1 = s / segs, (s + 1) / segs
            pa = lambda X, f: (X, yh * f, za + (zb - za) * f)
            v0, v1 = 0.0, slope / segs / CELL
            g.quad("grid", pa(X0, f0), pa(X1, f0), pa(X0, f1), pa(X1, f1),
                   ((X0 - ca) / CELL, v1), ((X1 - ca) / CELL, v1), ((X0 - ca) / CELL, v0), ((X1 - ca) / CELL, v0),
                   n, (1, 0, 0), 0, "hard")
        for X, sg in ((X0, -1), (X1, 1)):   # triangular sides
            cz = math.floor(za / CELL) * CELL
            ps = [(X, 0.0, za), (X, 0.0, zb), (X, yh, zb)]
            g.tri("wall", ps, [((p[2] - cz) / CELL, (CELL - p[1]) / CELL) for p in ps], (sg, 0, 0), (0, 0, 1), 2, "hard")
        g.label(str(deg), M((x0 + x1) / 2), za - M(2.0))
    S = STAIRS
    nsteps = int(round(P["h"] / S["rise"]))
    for k in range(nsteps):
        z1 = M(P["z0"] - k * S["run"])
        g.box(M(S["x0"]), 0, z1 - M(S["run"]), M(S["x1"]), M(P["h"] - k * S["rise"]), z1, "wall", top="grid")
    # firing range: firing line, targets at 10 / 25 / 50 / 100 m (board 1 x 1.8 m on a 20 cm foot)
    Rz, Rx = M(RANGE["line_z"]), M(RANGE["x"])
    g.decal("line", Rx - M(6), Rz - 15, Rx + M(6), Rz + 15)
    for d in RANGE["dists"]:
        z = Rz - M(d)
        g.box(Rx - 50, 0, z - 5, Rx + 50, 200, z, "dark", top="dark")
        # the target face looks north (toward the firing line): a 10 cm plate in front, its +z face with the rings
        z1 = z + 5
        g.rect("x", 1, Rx + 50, z, z1, 20, 200, "dark")
        g.rect("x", -1, Rx - 50, z, z1, 20, 200, "dark")
        g.rect("y", 1, 200, Rx - 50, Rx + 50, z, z1, "dark")
        g.quad("target", (Rx + 50, 200, z1), (Rx - 50, 200, z1), (Rx + 50, 20, z1), (Rx - 50, 20, z1),
               (0, 0), (1, 0), (0, 1), (1, 1), (0, 0, 1), (-1, 0, 0), 1, "hard")
        g.label(str(d), Rx - M(3), z + M(2.5), h=1.0, south=True)
    # VS bay: three 8 x 8 m pads
    for i, x in enumerate(VSBAY["pads"]):
        ph = M(VSBAY["pad_half"])
        g.decal("pad", M(x) - ph, M(VSBAY["pad_z"]) - ph, M(x) + ph, M(VSBAY["pad_z"]) + ph)
        g.label(str(i + 1), M(x), M(VSBAY["pad_z"] + VSBAY["pad_half"] + 1.5), h=1.5)
    # spawn pads (2 x 2 m) for humans / Akrid, the arena centre
    for name in ("hm1", "hm2", "ak1", "ak2", "arena", "arena2", "snow"):
        x, y, z = PADS[name]
        hp = 100.0 if name.startswith("hm") else 250.0
        g.decal("pad", M(x) - hp, M(z) - hp, M(x) + hp, M(z) + hp)
    # mirror-ish wall pair (one glossy with the area's environment cube, one matte white)
    MI = MIRROR
    g.box(M(MI["x0"]), 0, M(MI["shiny_z"]), M(MI["x1"]), M(MI["h"]), M(MI["shiny_z"] + MI["t"]), "matte", front="shiny")
    g.box(M(MI["x0"]), 0, M(MI["matte_z"] - MI["t"]), M(MI["x1"]), M(MI["h"]), M(MI["matte_z"]), "matte")
    # arena corner posts (5 m) so its extent reads from the air
    for x in (ARENA["x0"], ARENA["x1"]):
        for z in (ARENA["z0"], ARENA["z1"]):
            g.box(M(x) - 50, 0, M(z) - 50, M(x) + 50, M(5), M(z) + 50, "stand")
    return g


# ================================================================== MOD
MATS = {  # name: (BM texture, MM)
    "grid": ("grid_BM", "black_MM"), "wall": ("wall_BM", "black_MM"), "snow": ("snow_BM", "black_MM"),
    "target": ("target_BM", "black_MM"), "pad": ("pad_BM", "black_MM"), "digits": ("digits_BM", "black_MM"),
    "stand": ("stand_BM", "black_MM"), "shiny": ("shiny_BM", "white_MM"), "matte": ("matte_BM", "black_MM"),
    "line": ("line_BM", "black_MM"), "dark": ("dark_BM", "black_MM"),
}


def build_model(g):
    flags, bits, vf, stride, tail = lp1_mod.TEMPLATES["lightmap"]
    T = lambda n: D + "\\tex\\" + n
    names = sorted(MATS)
    used = [m for m in names if any(t[0] == m for t in g.tris)]
    texs = ["flat_NM", "shade_LM", "area_CM", "black_MM", "white_MM"] + [MATS[m][0] for m in used]
    out = lp1_mod.Lp2Model()
    out.textures = [T(x) for x in texs]
    half = lambda f: struct.pack("<e", f)
    enc = lambda v: bytes(max(0, min(254, int(round(c * 127 + 127)))) for c in v[:3]) + b"\xff"
    vb, idx, meshes, boxes, allp = bytearray(), [], [], [], []
    out.materials = []
    for mi, m in enumerate(used):
        w = [flags, bits, 0] + [0] * 9 + list(tail)
        bm, mm = MATS[m]
        for slot, tn in ((lp1_mod.SLOT_BM, bm), (lp1_mod.SLOT_NM, "flat_NM"), (lp1_mod.SLOT_MM, mm),
                         (lp1_mod.SLOT_LM, "shade_LM"), (lp1_mod.SLOT_CM, "area_CM")):
            w[3 + slot] = texs.index(tn) + 1
        for c in range(3):
            w[20 + c] = struct.unpack("<I", struct.pack("<f", 1.0))[0]
        out.materials.append(w)
        tris = [t for t in g.tris if t[0] == m]
        # meshes of at most 60000 vertices (u16 indices relative to the run)
        for s in range(0, len(tris), 20000):
            chunk = tris[s:s + 20000]
            voff = len(vb)
            P = []
            first = len(idx)
            for (_, ps, uvs, n, t, shade, _) in chunk:
                lu, lv = shade_uv(shade)
                for p, uv in zip(ps, uvs):
                    vb += struct.pack("<3f", *p) + enc(n) + enc(t) + half(uv[0]) + half(uv[1]) + half(lu) + half(lv)
                    idx.append(len(P))
                    P.append(p)
            nv = len(P)
            meshes.append(dict(mask=0xFDF7, vcount=nv, packed=0 | (mi << 12) | (0xFF << 24), b8=1, order=0,
                               stride=stride, prim=3, vstart=0, voff=voff, vfmt=vf, istart=first, icount=len(idx) - first,
                               ibase=0, nbox=1, batch=0, imin=0, imax=nv - 1, ptr=0))
            boxes.append(lp1_mod.bounds_record(P))
            allp += P
    mn, mx, sph = lp1_mod.model_bounds(allp)
    out.groups = [struct.pack("<IIII4f", 0, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph)]
    out.vb, out.indices, out.meshes, out.boxes = bytes(vb), idx, meshes, boxes
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    data = out.encode()
    chk = lp1_mod.Lp2Model(data).check()
    return data, texs, dict(meshes=len(meshes), materials=used, triangles=len(idx) // 3, check=chk)


# ================================================================== collision
WALK_ATTR = {"hard": (0x19F8F6FF, 0xFF), "snow": (0x19F8F6FF, 0xFF)}   # snow: own material record (attribute TBD)
BULLET_ATTR = {"hard": (0x19F68BFF, 0x00), "snow": (0x19F68BFF, 0x00)}


def build_sbc(g, table):
    s = lp1_sbc.Sbc()
    kinds = ["hard", "snow"]
    s.materials = [lp1_sbc.Material(*table[k]) for k in kinds]
    weld, verts, polys = {}, [], []
    for (_, ps, _, _, _, _, coll) in g.tris:
        if not coll:
            continue
        ids = []
        for p in ps:
            key = tuple(round(x * 10) for x in p)
            if key not in weld:
                weld[key] = len(verts)
                verts.append(tuple(lp1_sbc.f32(x) for x in p))
            ids.append(weld[key])
        if len(set(ids)) == 3:
            polys.append((ids, kinds.index(coll)))
    if len(verts) > 0xFFFF or len(polys) > 0xFFFF:
        raise ValueError("split the collision into parts")
    p = lp1_sbc.Part()
    p.ptr, p.first_poly, p.first_vert, p.part_id = 0, 0, 0, -1
    p.npoly, p.nvert = len(polys), len(verts)
    s.parts = [p]
    s.verts = verts
    s.polys = [(lp1_sbc.normal(verts[a], verts[b], verts[c]), a, b, c, m) for (a, b, c), m in polys]
    s.rebuild()
    out = s.write(keep_garbage=False)
    probs = lp1_sbc.verify(lp1_sbc.Sbc.read(out))
    if probs:
        raise RuntimeError(probs[:3])
    return out, dict(polys=len(polys), verts=len(verts), snow_material=1)


# ================================================================== area files
def layout_off(cls, area=AREA):
    """The area's rAreaHitLayout / rAreaSetLayout with every zone 10 km away (as build_stage.areahit_off)."""
    p = os.path.join(SRC2, area + "_v.arc")
    e = next(e for e in mtlib.Arc(p).entries if e.type == mtlib.type_id(cls))
    j = xfs8.to_json(xfs8.XFS(e.data))
    n = 0
    for z in j["root"]["mpLayoutInfoList"]:
        if not z:
            continue
        n += 1
        z["p->mPosY"] = z["p->mPosY"] - 1000000.0
        for k in ("p->mSetPos0", "p->mSetPos1", "p->mSetPos2", "p->mSetPos3"):
            v = z[k]
            z[k] = [v[0] + 1000000.0, v[1] - 1000000.0, v[2] + 1000000.0] + list(v[3:])
    return e.name, xfs8.from_json(j), n


class _Col:   # what build_stage.build_initpos / ground_y expect (faces with an attribute, verts)
    def __init__(self, g):
        self.verts, self.faces = [], []
        for (_, ps, _, n, _, _, coll) in g.tris:
            if coll and n[1] > 0.5:
                b = len(self.verts)
                self.verts += ps
                self.faces.append((b, b + 1, b + 2, 0))


def build_objset(out_root):
    """Spawn templates (group 100: no zone or script wakes it) + the data post (group 0, spawns at load)."""
    L = out_root
    s104 = osf.to_json(open(os.path.join(L, "s104", "ObjSet_lp1.osf"), "rb").read())
    sq = osf.to_json(open(os.path.join(L, "s223", "squad", "ObjSet_squad.osf"), "rb").read())
    sets = {k: [] for k in osf.KINDS}
    picked = []

    def take(src, kind, cls, pos, yaw=0.0, group=100, pick=None, enable=0):
        recs = [r for r in src["sets"][kind] if r["unit"]["class"] == cls]
        if pick:
            recs = [r for r in recs if pick(r)] or recs
        if not recs:
            return None
        r = json.loads(json.dumps(recs[0]))
        old = r["position"]
        r["group"] = group
        r["unit"]["enable"] = enable   # 0: never created at area load; dev\spawn.cpp copies it and enables the copy
        r["position"] = [M(pos[0]), M(pos[1]), M(pos[2])]
        r["angle"] = [0.0, yaw, 0.0]
        r["parent"] = {"enable": 0, "objSetId": 0, "setNo": 0, "jntNo": -1}
        r["outline"] = {"enable": 0, "setType": 0, "setCkNum": 0, "clrType": 0, "clrCkNum": 0}
        # patrol / target points move with the record
        r["userPos"] = [[u[i] + r["position"][i] - old[i] for i in range(3)] + list(u[3:]) if any(u[:3]) else u
                        for u in r["userPos"]]
        if kind == "Vs":
            r["riderParam"], r["akRiderParam"] = -1, -1
            r["controlStatus"] = 0
            r["control"]["enable"] = 0
        r["id"] = len(sets[kind])
        r["#"] = len(sets[kind])
        sets[kind].append(r)
        picked.append("%s %s group %d at %s" % (kind, cls, group, pos))
        return r
    # Akrid from s104's LP1 ObjSet (LP2 classes with LP2 brains), placed at the Akrid pads
    for i, c in enumerate(["uAk0D", "uAk0E", "uAk09", "uAk0B", "uAk00"]):
        take(s104, "Ak", c, (TEMPLATE_PEN[0] - 4 * i, 0, TEMPLATE_PEN[1]))
    # LP1 trooper (Wayne's squad soldier: LP2's uHm41 with its LP1 look) from Squad1's s223 ObjSet
    take(sq, "Hm", "uHm41", (TEMPLATE_PEN[0], 0, TEMPLATE_PEN[1] + 6), 180.0, pick=lambda r: r["group"] == 100)
    # VS: empty uVs05 / uVsE3 (s104), uVs00 / uVs04 (s223)
    for i, (c, src) in enumerate((("uVs05", s104), ("uVsE3", s104), ("uVs00", sq), ("uVs04", sq))):
        take(src, "Vs", c, (TEMPLATE_PEN[0] - 8 * i, 0, TEMPLATE_PEN[1] + 14))
    # the data post (uOm7100), live from the start; userPos[0] = where you come back
    dp = take(s104, "Om", "uOm7100", DATAPOST, 0.0, group=0, enable=1)
    if dp:
        dp["userPos"][0] = [M(DATAPOST[0] + 2), 0.0, M(DATAPOST[2] - 2)]
    j = dict(s104)
    j["sets"] = sets
    data = osf.build(j)
    back = osf.to_json(data)
    assert osf.build(back) == data
    return data, picked


def merge_units(out_root):
    """s104's lp1_units.arc (1-08's event arcList + LP2's own autoArc archives of the Akrid / VS / objects placed
    there) + Squad1's lp1_units_squad.arc (adds uHm41 and the s223 VS), each entry once."""
    arc = mtlib.Arc()
    arc.version = 8
    seen = set()
    for p in (os.path.join(out_root, "s104", "lp1_units.arc"), os.path.join(out_root, "s223", "squad", "lp1_units_squad.arc")):
        for e in mtlib.Arc(p).entries:
            k = (e.name.lower(), e.type)
            if k in seen:
                continue
            seen.add(k)
            arc.add(e.name, e.type, e.data, e.flags)
    return arc


def neutral_env():
    return dict(sun=dict(color=[2.1, 2.08, 2.0, 0.0], dir=[0.35, 0.82, 0.45], diffuse=1.0),
                hemi=dict(color=[0.62, 0.64, 0.68], rev=[0.34, 0.32, 0.30], dir=[0.0, 1.0, 0.0]),
                shadow=dict(dir=[-0.35, -0.82, -0.45, 0.0], view_distance=6000.0),
                fog=dict(start=40000.0, end=160000.0, color=[0.62, 0.66, 0.72, 1.0]), tonemap={})


def write(path, data):
    stage_mod.write(path, data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    a = ap.parse_args()
    root = os.path.dirname(a.out)                 # ...\nativePC
    P = lambda rel: os.path.join(root, rel)       # "lpc\dev\x.ext" -> file
    man = dict(generated_by="work\\lp1-port\\dev_room.py (Lab, 2026-11-03)", files=[])

    def put(rel, data):
        write(P(rel), data)
        man["files"].append(dict(path=rel, bytes=len(data)))

    # textures
    scr2 = mtlib.Arc(os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", AREA + "_scr.arc"))
    cube, cube_src = stage_mod.area_cube_tex(scr2)
    T = D + "\\tex\\"
    texs = {
        "grid_BM": tex_grid(), "wall_BM": tex_wall(), "snow_BM": tex_snow(), "target_BM": tex_target(),
        "pad_BM": tex_pad(), "digits_BM": tex_digits(), "stand_BM": tex_solid((230, 110, 20)),
        "shiny_BM": tex_solid((200, 205, 210)), "matte_BM": tex_solid((235, 235, 235)), "line_BM": tex_solid((210, 30, 30)),
        "dark_BM": tex_solid((45, 47, 52)), "shade_LM": tex_shades(), "flat_NM": stage_mod.flat_normal_tex(),
        "black_MM": stage_mod.black_mask_tex(), "white_MM": tex_solid((255, 255, 255), fmt=25, group=2), "area_CM": cube,
    }
    for n, d in texs.items():
        put(T + n + ".tex", d)
    man["cube_from"] = cube_src
    # geometry
    g = build_layout()
    mod, tex_used, mrep = build_model(g)
    if mrep["check"]:
        raise RuntimeError("model check: %s" % mrep["check"][:3])
    put(D + "\\room.mod", mod)
    man["model"] = {k: v for k, v in mrep.items() if k != "check"}
    walk, wrep = build_sbc(g, WALK_ATTR)
    bullet, brep = build_sbc(g, BULLET_ATTR)
    put(D + "\\atari_dev.sbc", walk)
    put(D + "\\tama_dev.sbc", bullet)
    man["collision"] = dict(walk=wrep, bullet=brep, attributes=dict(
        walk={k: "%08x/%x" % v for k, v in WALK_ATTR.items()}, bullet={k: "%08x/%x" % v for k, v in BULLET_ATTR.items()}))
    import lp1_hkx, lp1_lnv
    tris, verts = lp1_hkx.triangles_of(bullet)
    hkx, st = lp1_hkx.build(tris, verts, broadphase_for=verts)
    chk = lp1_hkx.check(hkx)
    if chk["bad"]:
        raise RuntimeError("hkx: %s" % chk["bad"][:3])
    put(D + "\\havdev.hkx", hkx)
    lnv_name, lnv_tpl = lp1_lnv.template()
    nv, nt = lp1_lnv.walkable([walk], 50.0)
    nmesh = lp1_lnv.build(nv, nt, lp1_lnv.read(lnv_tpl)[0], steps=True)
    put(D + "\\Navi.lnv", lp1_lnv.write([nmesh]))
    man["navmesh"] = dict(polygons=len(nt), components=[len(c) for c in lp1_lnv.components(nmesh)][:8])
    # Scr scheduler: our model + 1-08's sky domes
    st_e = next(e for e in scr2.entries if e.name.lower() == ("tool\\scheduler\\scr\\%s_scr_windows" % AREA).lower())
    sdl, info = stage_mod.patch_scr(st_e.data, D + "\\room")
    put(D + "\\Scr_%s_windows.sdl" % AREA, sdl)
    man["scheduler"] = info
    # ObjSet + units
    ob, picked = build_objset(a.out)
    put(D + "\\ObjSet_dev.osf", ob)
    man["objset"] = picked
    arc = merge_units(a.out)
    tmp = P(D + "\\dev_units.arc") + ".tmp"
    arc.save(tmp, version=8)
    os.replace(tmp, P(D + "\\dev_units.arc"))
    man["files"].append(dict(path=D + "\\dev_units.arc", entries=len(arc.entries), bytes=os.path.getsize(P(D + "\\dev_units.arc"))))
    # trigger / spawn zones out of reach, spawn set, script list
    ah_name, ah, nah = layout_off("rAreaHitLayout")
    as_name, asl, nas = layout_off("rAreaSetLayout")
    put(D + "\\AreaHit_off.ahl", ah)
    put(D + "\\AreaSet_off.asl", asl)
    pos = tuple(M(x) for x in SPAWN)
    ips, nips = build_stage.build_initpos(build_stage.lp2_template(AREA, "rInitPosSet"), pos, _Col(g))
    put(D + "\\InitPos.ips", ips)
    tpl = build_stage.lp2_template(AREA, "rScrList")
    swap = {"scr\\Area6\\a601\\ataria601": D + "\\atari_dev", "scr\\area6\\a601\\tamaa601": D + "\\tama_dev",
            ah_name: D + "\\AreaHit_off", as_name: D + "\\AreaSet_off", "havokdata\\hava601": D + "\\havdev",
            lnv_name: D + "\\Navi", "event_lp2\\arcList\\%s" % AREA: D + "\\dev_units"}
    rsl = build_stage.edit_scrlist(tpl, tuple(int(round(x)) for x in pos), swap, drop_types=(12, 25), drop_names=("Model\\Vs\\vscc\\vscc",),
                                   initpos=D + "\\InitPos",
                                   add=[dict(mType=12, mListName=D + "\\ObjSet_dev", mPara1=0, mPara2=0, mPara3=0, mPara4=0)])
    put(D + "\\ScrList.rsl", rsl)
    rows = [r for r in xfs8.XFS(rsl).root["mpArray"] if r and r.get("mType")]
    man["scrlist"] = [(r["mType"], r.get("mListName")) for r in rows]
    # light presets
    import env_mod
    area_arc = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", AREA + ".arc"))
    sch = {e.name.lower(): e for e in area_arc.entries if e.type == mtlib.type_id("rScheduler")}
    tpl_s = lambda kind, suffix: sch["tool\\scheduler\\%s\\%s_%s" % (kind.lower(), AREA.lower(), suffix.lower())]
    lt, ft, et = tpl_s("Light", "Light_windows"), tpl_s("Filter", "Filter_windows"), tpl_s("Effect", "Efc_360")
    env = neutral_env()
    light, _ = env_mod.patch_light(lt.data, env, 1.0)
    filt, _ = env_mod.patch_filter(ft.data, env, filters="off", midgray=0.45)
    efc, _ = env_mod.patch_effect(et.data, drop_weather=True, drop_rt_demo=True)
    efc_lp2, _ = env_mod.patch_effect(et.data, drop_weather=False, drop_rt_demo=True)
    for rel, d in ((D + "\\env\\Light_neutral.sdl", light), (D + "\\env\\Filter_neutral.sdl", filt),
                   (D + "\\env\\Efc_neutral.sdl", efc), (D + "\\env\\Efc_lp2.sdl", efc_lp2)):
        stage_mod.Sdl(d)
        put(rel, d)
    # redirect tables
    crlf = lambda lines: ("\r\n".join(lines) + "\r\n").encode()
    room = ["# The dev room (Lab, 2026-11-03; work\\lp1-port\\dev_room.py, notes\\dev-room.md) on aArea_1_08.",
            "# Load with a light preset in front: lpc\\redirect_devlight_neutral.txt;lpc\\redirect_dev.txt (door: dev room).",
            "rScrList\tTool\\ScrList\\%s\t%s\\ScrList" % (AREA, D),
            "rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\t%s\\Scr_%s_windows" % (AREA, D, AREA),
            "rAreaHitLayout\t%s\t%s\\AreaHit_off" % (ah_name, D),
            "rAreaSetLayout\t%s\t%s\\AreaSet_off" % (as_name, D)]
    for cls, rel in (("rCollision", "atari_dev"), ("rCollision", "tama_dev"), ("rInitPosSet", "InitPos"),
                     ("rAreaHitLayout", "AreaHit_off"), ("rAreaSetLayout", "AreaSet_off"), ("rHkCollision", "havdev"),
                     ("rAINavigationMeshList", "Navi"), ("rObjSet", "ObjSet_dev"), ("rArchive", "dev_units"),
                     ("rModel", "room")):
        room.append("%s\t%s\\%s\t%s\\%s" % (cls, D, rel, D, rel))
    for t in tex_used:
        room.append("rTexture\t%s%s\t%s%s" % (T, t, T, t))
    put("lpc\\redirect_dev.txt", crlf(room))
    L = lambda kind, suffix, target: "rScheduler\ttool\\scheduler\\%s\\%s_%s\t%s" % (kind, AREA, suffix, target)
    presets = {
        "neutral": ["# dev room light: neutral (white sun, grey sky light, light fog, LP2 post filters off, no weather)",
                    L("Light", "Light_windows", D + "\\env\\Light_neutral"), L("Filter", "Filter_windows", D + "\\env\\Filter_neutral"),
                    L("Effect", "Efc_360", D + "\\env\\Efc_neutral")],
        "lp2": ["# dev room light: LP2's own aArea_1_08 light and filters (snowfall kept, the 1-08 cutscene effect dropped)",
                L("Effect", "Efc_360", D + "\\env\\Efc_lp2")],
    }
    for st in ("223", "104", "111"):
        src = os.path.join(a.out, "redirect_env_s%s.txt" % st)
        if os.path.exists(src):
            lines = [l for l in open(src, encoding="latin1").read().splitlines() if l and not l.startswith("#")]
            presets[st] = ["# dev room light: LP1 s%s's look (env_mod.py's lpc\\s%s\\env schedulers, as in that stage)" % (st, st)] + lines
    for k, lines in presets.items():
        put("lpc\\redirect_devlight_%s.txt" % k, crlf(lines))
    man["presets"] = sorted(presets)
    # pads and poses for the DLL
    txt = ["# dev room pads and camera poses (dev_room.py; read by work\\dll\\src\\dev\\devroom.cpp). Centimetres.",
           "# pad <name> x y z | pose <name> ex ey ez tx ty tz fov | preset <name> | start x y z"]
    txt.append("start %g %g %g" % pos)
    for k, v in PADS.items():
        if v:
            txt.append("pad %s %g %g %g" % (k, M(v[0]), M(v[1]), M(v[2])))
    for k, (e, t, f) in POSES.items():
        txt.append("pose %s %g %g %g %g %g %g %g" % ((k,) + tuple(M(x) for x in e) + tuple(M(x) for x in t) + (f,)))
    for k in sorted(presets):
        txt.append("preset %s" % k)
    put(D + "\\devroom.txt", crlf(txt))
    man["layout"] = dict(floor_m=FLOOR, pillars=PILLARS, stepwall=STEPWALL, platform=PLATFORM, ramps=RAMPS, stairs=STAIRS,
                         snow=SNOW, range=RANGE, vsbay=VSBAY, arena=ARENA, mirror=MIRROR, datapost=DATAPOST, stand=STAND,
                         pads={k: v for k, v in PADS.items() if v}, initpos=nips, zones_moved=dict(areahit=nah, areaset=nas))
    write(P(D + "\\manifest.json"), json.dumps(man, indent=1).encode())
    print("dev room: %d triangles, %d meshes, walk %d polys, nav %d polys, %d files, presets %s" % (
        mrep["triangles"], mrep["meshes"], wrep["polys"], len(nt), len(man["files"]), sorted(presets)))
    print("objset:", picked)


if __name__ == "__main__":
    main()
