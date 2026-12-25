"""Stage the visible part of an LP1 stage in LP2 (track B, job 05): converted scenery model, a patched Scr scheduler
that places it in the borrowed LP2 area, neutral helper textures, and DLL redirect tables. Python 3 stdlib only.

python stage_mod.py [--stage s112] [--area aArea_1_08] [--out <game>\\nativePC\\lpc] [--keep-lp2] [--selftest]

Reads (never writes) source-files\\LP1\\<stage>.arc and the LP2 area's scenery archive copy
source-files\\LP2\\nativePC\\arcLp2Xml\\autoArc\\<area>_scr.arc. Writes only new files under game\\LP2\\nativePC\\lpc\\:

  lpc\\scr\\stage1\\<stage>\\<stage>.mod        LP1 scenery model as LP2 MOD v0xC5 (lp1_mod.convert)
  lpc\\scr\\stage1\\<stage>\\lpc_flat_NM.tex    flat normal map  (for LP1 materials without one; LP2's template wants it)
  lpc\\scr\\stage1\\<stage>\\lpc_black_MM.tex   black mask map   (no specular)
  lpc\\scr\\stage1\\<stage>\\*_LM*_lpcbake.tex  LP1 HDR lightmaps (rgb * alpha * range) baked to LP2 DXT1 lightmaps
                                              (cached; --raw-lightmaps uses the plain converted ones instead)
  lpc\\<stage>\\Scr_<area>_windows.sdl         the area's Scr scheduler with the LP2 terrain models replaced by the LP1
                                              model (sky domes kept; --keep-lp2 keeps every LP2 model as well)
  lpc\\redirect_visible.txt                   scheduler + model + texture redirects (format: class<TAB>LP2 path<TAB>new)
  lpc\\redirect_visible_min.txt               fallback: no scheduler swap, only a601_00 -> LP1 model + textures
  lpc\\<stage>\\manifest_mod.json              conversion report

Idempotent; re-running rewrites the same outputs. The texture .tex files themselves come from build_stage.py (track A
/ job 04) and must already exist under lpc\\scr\\stage1\\<stage>\\.
"""
import argparse, hashlib, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib, lp1_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with lpcio.open(path, "wb") as f:
        f.write(data)


# ------------------------------------------------------------------ neutral textures (LP2 TEX v0x87)
def tex_solid(fmt, group, block, size=32):
    """One-mip size x size LP2 texture filled with one DXT block (header layout: lp1_tex.py)."""
    n = (size // 4) * (size // 4)
    hdr = b"TEX\0" + struct.pack("<I", 0x87 | (group << 24))
    hdr += struct.pack("<I", 2 | (1 << 4) | (1 << 9) | (size << 17)) + struct.pack("<I", size | (1 << 13))
    hdr += struct.pack("<I", fmt)
    return hdr + struct.pack("<I", len(hdr) + 4) + block * n


def flat_normal_tex():
    # LP2 normal maps: format 31 (BC3), X in alpha, Y in green, R = B = 1. Flat = (0.5, 0.5).
    alpha = bytes([128, 128, 0, 0, 0, 0, 0, 0])
    c = (31 << 11) | (32 << 5) | 31
    return tex_solid(31, 1, alpha + struct.pack("<HHI", c, c, 0))


def black_mask_tex():
    # format 25 (BC1, masks), group 2 like LP2's _MM: all black = no specular
    return tex_solid(25, 2, struct.pack("<HHI", 0, 0, 0))


# ------------------------------------------------------------------ LP1 HDR lightmaps -> LP2 DXT1 lightmaps
# LP1 lightmaps (_LM, _LM_HQ) are DXT5 with near-white RGB and the intensity in alpha, plus a per-texture range in the
# LP1 header's colour scale (0.83 .. 1.96, w = 0): light = rgb * alpha * scale. LP2 lightmaps are plain DXT1 colour
# (format 19). Ignoring alpha would light every LP1 surface fully (no baked shadows), so we bake rgb * a * scale into
# DXT1, clamped to 1.

def _c565(c):
    return ((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def _dxt5_block(b):
    a0, a1 = b[0], b[1]
    if a0 > a1:
        al = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    else:
        al = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
    abits = int.from_bytes(b[2:8], "little")
    c0, c1, cb = struct.unpack_from("<HHI", b, 8)
    p0, p1 = _c565(c0), _c565(c1)
    pal = [p0, p1, tuple((2 * x + y) // 3 for x, y in zip(p0, p1)), tuple((x + 2 * y) // 3 for x, y in zip(p0, p1))]
    return [(pal[(cb >> (2 * i)) & 3], al[(abits >> (3 * i)) & 7]) for i in range(16)]


def _dxt1_block(b):
    c0, c1, cb = struct.unpack_from("<HHI", b, 0)
    p0, p1 = _c565(c0), _c565(c1)
    if c0 > c1:
        pal = [p0, p1, tuple((2 * x + y) // 3 for x, y in zip(p0, p1)), tuple((x + 2 * y) // 3 for x, y in zip(p0, p1))]
    else:
        pal = [p0, p1, tuple((x + y) // 2 for x, y in zip(p0, p1)), (0, 0, 0)]
    return [(pal[(cb >> (2 * i)) & 3], 255) for i in range(16)]


def _to565(r, g, b):
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def _dxt1_encode(px):
    lum = [r * 3 + g * 6 + b for r, g, b in px]
    lo, hi = px[lum.index(min(lum))], px[lum.index(max(lum))]
    c0, c1 = _to565(*hi), _to565(*lo)
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    if c0 < c1:
        c0, c1 = c1, c0
    p0, p1 = _c565(c0), _c565(c1)
    pal = [p0, p1, tuple((2 * x + y) // 3 for x, y in zip(p0, p1)), tuple((x + 2 * y) // 3 for x, y in zip(p0, p1))]
    bits = 0
    for i, (r, g, b) in enumerate(px):
        best = min(range(4), key=lambda k: (pal[k][0] - r) ** 2 + (pal[k][1] - g) ** 2 + (pal[k][2] - b) ** 2)
        bits |= best << (2 * i)
    return struct.pack("<HHI", c0, c1, bits)


def _py_decode_grey(lp2_tex):
    """Top mip of an LP2 BC1/BC3 texture -> (w, h, red channel 0-255 row by row). For LP1's _OM occlusion maps."""
    a, b, c, fmt = struct.unpack_from("<IIII", lp2_tex, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    bc1 = fmt in (19, 20, 25, 26, 30, 41)
    bs = 8 if bc1 else 16
    bw = max(1, (w + 3) // 4)
    out = [255] * (w * h)
    for k in range(bw * max(1, (h + 3) // 4)):
        blk = (_dxt1_block if bc1 else _dxt5_block)(lp2_tex[off + bs * k:off + bs * k + bs])
        bx, by = (k % bw) * 4, (k // bw) * 4
        for i, ((r, g, bb), al) in enumerate(blk):
            x, y = bx + i % 4, by + i // 4
            if x < w and y < h:
                out[y * w + x] = r
    return w, h, out


# Lumen4 2026-11-24 (WP-L, s111-VI03..05): stage -> {index of an LP1 group-2 point light: [lightmap name parts] or
# None (everywhere)} NOT to bake (A/B: --drop-point-light N), and per-stage falloff (A/B: --point-light-falloff).
# s111, measured on 14 look views + Eye's views against real LP1 (notes\lp1-look.md "WP-L"):
#   - light 0 by the sac (-1092, 2075, -29429; 2.65 / 2.12 / 2.43; end 4410) lit the sac's outer skin pink-white and
#     washed out the hive core: b05 +25 % -> -2 %, b04 +38 % -> +20 % without it;
#   - lights 1 / 2 (the boss chamber, end 8138) with LP1's linear falloff (1.0) instead of 2.0: the chamber was 40-50 %
#     too dark (b07 -40 %, cp2 45 vs 75, s0 43 vs 82); now b07 +12 %, cp2 79, s0 82. Look error 10.2 -> 9.0.
POINT_LIGHT_DROP = {"s111": {0: None}}
POINT_LIGHT_FALLOFF_STAGES = {"s111": 1.0}
# Map 2026-11-25: stage -> LP1 point lights baked WITH shadows (lp1_lightocc: a shadow cube per light against the stage's
# own triangles). A/B: --occlude-point-light N (implies baking N even if POINT_LIGHT_DROP drops it). LP1's point lights
# are unshadowed at runtime, so only lights whose unshadowed bake leaks through walls go here (s111's light 0 by the sac:
# its outer skin; lights 1 / 2 sit above the roof / inside a rock pocket and would go dark with shadows).
POINT_LIGHT_OCCLUDE = {}
POINT_LIGHT_FALLOFF_DEFAULT = POINT_LIGHT_FALLOFF = 2.0   # (1 - (d - start) / (end - start)) ** this; LP1's own curve isn't traced (1.0 washed s111 out)


def _py_point_light_adds(lm_size, tris, lights, dilate=2):
    """Horizon (2026-11-02, s111's hive core): LP1's point lights as a lightmap add. LP1's XfMaterialStandard adds
    the dynamic lights to the lightmap term (lp1-look.md §1: light = LM... + dynamicLights * AO); LP2's lightmapped
    scenery shader takes no point lights (an in-game test with every mGroup changed nothing), so they are baked.
    tris = [((P0, P1, P2), (N0, N1, N2), (uv0, uv1, uv2))] in lightmap uv; lights = [(pos, colour rgb, start, end)];
    per texel: sum colour * max(0, N.L) * linear falloff start..end. Returns {texel index: [r, g, b]} for the top mip
    (dilated by `dilate` texels so bilinear filtering doesn't pull unlit texels in at triangle edges)."""
    w, h = lm_size
    add = {}
    for P, N, UV in tris:
        lo = [min(p[i] for p in P) for i in range(3)]
        hi = [max(p[i] for p in P) for i in range(3)]
        near = [L for L in lights if all(lo[i] - L[3] <= L[0][i] <= hi[i] + L[3] for i in range(3))]
        if not near:
            continue
        xs = [uv[0] * w - 0.5 for uv in UV]
        ys = [uv[1] * h - 0.5 for uv in UV]
        x0, x1 = max(0, int(min(xs))), min(w - 1, int(max(xs)) + 1)
        y0, y1 = max(0, int(min(ys))), min(h - 1, int(max(ys)) + 1)
        den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(den) < 1e-9 or (x1 - x0 + 1) * (y1 - y0 + 1) > 4000000:
            continue
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                b0 = ((ys[1] - ys[2]) * (x - xs[2]) + (xs[2] - xs[1]) * (y - ys[2])) / den
                b1 = ((ys[2] - ys[0]) * (x - xs[2]) + (xs[0] - xs[2]) * (y - ys[2])) / den
                b2 = 1.0 - b0 - b1
                if b0 < -0.02 or b1 < -0.02 or b2 < -0.02:
                    continue
                p = [b0 * P[0][i] + b1 * P[1][i] + b2 * P[2][i] for i in range(3)]
                n = [b0 * N[0][i] + b1 * N[1][i] + b2 * N[2][i] for i in range(3)]
                nl = (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) ** 0.5 or 1.0
                acc = [0.0, 0.0, 0.0]
                for lp, col, st, en in near:
                    dv = [lp[i] - p[i] for i in range(3)]
                    d = (dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]) ** 0.5
                    if d >= en or d < 1e-3:
                        continue
                    att = 1.0 if d <= st else ((en - d) / (en - st)) ** POINT_LIGHT_FALLOFF
                    ndl = (n[0] * dv[0] + n[1] * dv[1] + n[2] * dv[2]) / (nl * d)
                    if ndl > 0:
                        for i in range(3):
                            acc[i] += col[i] * ndl * att
                if acc[0] or acc[1] or acc[2]:
                    add[y * w + x] = acc
    for _ in range(dilate):
        grow = {}
        for k, v in add.items():
            x, y = k % w, k // w
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < w and 0 <= yy < h and (yy * w + xx) not in add and (yy * w + xx) not in grow:
                    grow[yy * w + xx] = v
        add.update(grow)
    return add


def _py_bake_lightmap(lp2_tex, scale, om=None, om_blend=0.9, add=None):
    """Converted LP1 lightmap (LP2 TEX, format 32 = BC3) -> LP2 DXT1 lightmap (format 19) with rgb * a * scale baked.
    Job 06: some LP1 lightmaps are DXT1 (s106: LP2 format 19/25, no alpha); those get rgb * scale.
    om = (w, h, grey) of the paired LP1 _OM occlusion map (material slot 8): LP1's XfMaterialStandard multiplies the
    lightmap by lerp(1, OM.r, material +0x6C) (Lumen, notes\\lp1-look.md §1); it is applied here, before the clamp,
    sampled nearest at each mip's texel position (the _OM normally has the lightmap's size)."""
    a, b, c, fmt = struct.unpack_from("<IIII", lp2_tex, 4)
    mips, faces, w, h = (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt in (32, 19, 25) and (b & 15) == 2 and faces == 1, "not a 2D BC3/BC1 lightmap (format %d)" % fmt
    bc1 = fmt != 32
    offs = struct.unpack_from("<%dI" % mips, lp2_tex, 0x14)
    out_levels = []
    for m in range(mips):
        mw, mh = max(1, w >> m), max(1, h >> m)
        nb = max(1, (mw + 3) // 4) * max(1, (mh + 3) // 4)
        o = offs[m]
        lvl = bytearray()
        bwm = max(1, (mw + 3) // 4)
        for k in range(nb):
            px = []
            blk = (_dxt1_block(lp2_tex[o + 8 * k:o + 8 * k + 8]) if bc1 else
                   _dxt5_block(lp2_tex[o + 16 * k:o + 16 * k + 16]))
            for i, ((r, g, bb), al) in enumerate(blk):
                f = al * scale / 255.0
                x = min(mw - 1, (k % bwm) * 4 + i % 4)
                y = min(mh - 1, (k // bwm) * 4 + i // 4)
                occf = 1.0
                if om:
                    ow, oh, og = om
                    occ = og[min(oh - 1, y * oh // mh) * ow + min(ow - 1, x * ow // mw)] / 255.0
                    occf = 1.0 + om_blend * (occ - 1.0)
                f *= occf
                if add:
                    # Horizon: LP1 point lights (light units, 1.0 = white), sampled at the top-mip texel, times AO
                    ad = add.get(min(h - 1, y << m) * w + min(w - 1, x << m))
                    if ad:
                        px.append(tuple(min(255, int(c * f + 255.0 * ad[j] * occf)) for j, c in enumerate((r, g, bb))))
                        continue
                px.append((min(255, int(r * f)), min(255, int(g * f)), min(255, int(bb * f))))
            lvl += _dxt1_encode(px)
        out_levels.append(bytes(lvl))
    hdr = bytearray(lp2_tex[:0x14])
    struct.pack_into("<I", hdr, 0x10, 19)
    start = 0x14 + 4 * mips
    table, body = bytearray(), bytearray()
    for lv in out_levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def _py_max_alpha(lp2_tex):
    """Largest decoded alpha of a BC3 LP2 texture's top mip (Horizon: HQ sky normalisation)."""
    b = struct.unpack_from("<I", lp2_tex, 8)[0]
    c = struct.unpack_from("<I", lp2_tex, 12)[0]
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    o = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    best = 0
    for k in range(max(1, w // 4) * max(1, h // 4)):
        best = max(best, max(al for _, al in _dxt5_block(lp2_tex[o + 16 * k:o + 16 * k + 16])))
        if best == 255:
            break
    return best


def texel(lp2_tex, u, v):
    """sRGB-byte (r, g, b) of an LP2 texture's top mip at uv (nearest, wrapped). BC1/BC3/B8G8R8A8."""
    a, b, c, fmt = struct.unpack_from("<IIII", lp2_tex, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    o = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    x, y = int((u % 1.0) * w) % w, int((v % 1.0) * h) % h
    if fmt == 39:
        q = o + 4 * (y * w + x)
        return lp2_tex[q + 2], lp2_tex[q + 1], lp2_tex[q]
    bc1 = fmt in (19, 20, 25, 26, 30, 41)
    bs = 8 if bc1 else 16
    k = (y // 4) * max(1, w // 4) + x // 4
    blk = lp2_tex[o + bs * k:o + bs * k + bs]
    px = _dxt1_block(blk) if bc1 else _dxt5_block(blk)
    return px[(y % 4) * 4 + x % 4][0]


def sky_rim_colours(root, mdl, frac=0.04):
    """Horizon: for each unlit (sky) mesh of a model: (rim height, width, mean colour in sRGB bytes) along its lowest
    rim (vertices in the bottom `frac` of its height), sampled from its base map. Meshes whose texture can't be read
    are left out."""
    out = []
    for me in mdl.meshes:
        if me["mask"] != 0xFCE3 or me["stride"] != 24 or not me["icount"]:
            continue
        idx = set(mdl.indices[me["istart"]:me["istart"] + me["icount"]])
        ys = [struct.unpack_from("<f", mdl.vb, me["voff"] + 24 * k + 4)[0] for k in idx]
        xs = [struct.unpack_from("<f", mdl.vb, me["voff"] + 24 * k)[0] for k in idx]
        y0, hgt, width = min(ys), max(ys) - min(ys), max(xs) - min(xs)
        mi = (me["packed"] >> 12) & 0xFFF
        w = mdl.materials[mi] if mi < len(mdl.materials) else mdl.materials[0]
        t = mdl.textures[w[3] - 1] if w[3] else None
        src = os.path.join(root, t + ".tex") if t else None
        if not src or not os.path.exists(src):
            continue
        tex = open(src, "rb").read()
        acc, n = [0.0, 0.0, 0.0], 0
        for k in idx:
            base = me["voff"] + 24 * k
            if struct.unpack_from("<f", mdl.vb, base + 4)[0] > y0 + frac * hgt:
                continue
            u, v = struct.unpack_from("<2e", mdl.vb, base + 16)
            c = texel(tex, u, v)
            for i in range(3):
                acc[i] += (c[i] / 255.0) ** 2.2
            n += 1
        if n:
            out.append((y0, width, tuple(round(255 * (acc[i] / n) ** (1 / 2.2)) for i in range(3))))
    return out


def solid_bm_tex(rgb):
    """Plain BC1 colour map from sRGB bytes (like fog_sky_tex, which takes linear colour)."""
    r, g, b = rgb
    c = ((r * 31 + 127) // 255 << 11) | ((g * 63 + 127) // 255 << 5) | ((b * 31 + 127) // 255)
    return tex_solid(19, 1, struct.pack("<HHI", c, c, 0))


def srgb_bytes(colour):
    """Linear RGB (LP1 fog colour, may exceed 1) -> clamped sRGB bytes."""
    def enc(x):
        x = max(0.0, min(1.0, x))
        return 12.92 * x if x <= 0.0031308 else 1.055 * x ** (1 / 2.4) - 0.055
    return tuple(round(255 * enc(c)) for c in colour[:3])


def backdrop_tex(top, bottom, rows=64, fade=0.15):
    """Horizon: 4 x rows BC1 colour map for make_backdrop_model (v = 0 top pole, 0.5 horizon, 1 bottom pole): `top`
    (sRGB bytes) down to the horizon, then a blend to `bottom` over `fade` of v (27 degrees) below it."""
    hdr = b"TEX\0" + struct.pack("<I", 0x87)
    hdr += struct.pack("<I", 2 | (1 << 4) | (1 << 9) | (4 << 17)) + struct.pack("<I", rows | (1 << 13))
    hdr += struct.pack("<I", 19) + struct.pack("<I", 0x18)
    body = bytearray()
    for r in range(rows // 4):
        v = (r * 4 + 2) / rows
        t = max(0.0, min(1.0, (v - 0.5) / fade))
        c = tuple(round(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        c565 = ((c[0] * 31 + 127) // 255 << 11) | ((c[1] * 63 + 127) // 255 << 5) | ((c[2] * 31 + 127) // 255)
        body += struct.pack("<HHI", c565, c565, 0)
    return hdr + bytes(body)


def lp1_tex_scale(lp1_tex):
    return struct.unpack_from("<f", lp1_tex, 24)[0]


# ------------------------------------------------------------------ SDL v20 (rScheduler), the subset Scr uses
class Sdl:
    """'SDL\\0' u16 0x14, u16 recordCount, u32 hash, u32 frames, u32 0, u32 stringOffset, records 0x18 each from 0x18
    (record 0 = Root), data blocks, string table (resource refs = u32 class ID + path).
    Record: u32 kind, u32 owner (field records: object record index), u32 nameOff, u32 classHash, u32 keyOff, u32 valOff.
    Object records (kind 2) have keyOff = valOff = 0; field kind 0x0001800B = resource ref (value = string offset),
    0x00010606 = int."""

    def __init__(self, d):
        if d[:4] != b"SDL\0" or struct.unpack_from("<H", d, 4)[0] != 0x14:
            raise ValueError("not an LP2 SDL v20")
        self.n = struct.unpack_from("<H", d, 6)[0]
        self.hash, self.frames, self.r10, self.o_str = struct.unpack_from("<IIII", d, 8)
        self.recs = [list(struct.unpack_from("<6I", d, 0x18 + 0x18 * i)) for i in range(self.n)]
        self.data_start = 0x18 + 0x18 * self.n
        offs = sorted({o for r in self.recs for o in r[4:6] if o} | {self.o_str})
        self.blocks = {o: d[o:offs[i + 1]] for i, o in enumerate(offs[:-1])}
        assert min(self.blocks) == self.data_start if self.blocks else True
        self.strings = d[self.o_str:]

    def s(self, off):
        e = self.strings.index(b"\0", off)
        return self.strings[off:e]

    def name(self, r):
        return self.s(r[2]).decode("latin1")

    def resref(self, r):
        """(class ID, path) of a resource-ref field (its value block holds the string-table offset)."""
        off = struct.unpack_from("<I", self.blocks[r[5]], 0)[0]
        cls = struct.unpack_from("<I", self.strings, off)[0]
        return cls, self.s(off + 4).decode("latin1")

    def encode(self, recs=None, setref=None, setval=None):
        """Rebuild with `recs` (list of original record indices to keep, Root first) and `setref`
        {record index: (classID, path)} replacing resource values.
        A `recs` item may also be a dict(src=<record to clone>, owner=<original object record>, val=<bytes>) to add a
        field the template object doesn't have. `setval` {record index: bytes} replaces value blocks.
        The original string table is kept as is (Capcom's tool shares suffixes and sometimes duplicates names, which
        we can't reproduce in general); new resource paths are appended. Unchanged files rebuild byte for byte."""
        keep = list(range(self.n)) if recs is None else recs
        setref = setref or {}
        setval = setval or {}
        newidx = {o: i for i, o in enumerate(keep) if isinstance(o, int)}
        pool = bytearray(self.strings)
        seen = {}

        def add(b):
            if b not in seen:
                seen[b] = len(pool)
                pool.extend(b + b"\0")
            return seen[b]
        src = [o if isinstance(o, int) else o.get("src") for o in keep]
        out_recs, data = [], bytearray()
        start = 0x18 + 0x18 * len(keep)
        for i, o in enumerate(keep):
            if isinstance(o, dict) and "foreign" in o:
                # a record copied from another scheduler (job 06: uPointLight objects from 4-10's Light scheduler):
                # its name goes to the end of our string pool; a field's owner is given as an output position
                other, ri = o["foreign"]
                r = list(other.recs[ri])
                r[2] = add(o["name"].encode("latin1") if "name" in o else other.s(r[2]))   # Lumen10: name / class
                if "cls" in o:                                                              # overrides (uSpotLight
                    r[3] = o["cls"]                                                         # made from a uPointLight)
                if r[0] not in (1, 2):
                    r[1] = o["owner_pos"]
                    nkey = r[0] >> 16
                    ka = start + len(data) if r[4] else 0
                    data += other.blocks.get(r[4], b"")[:4 * nkey]
                    if r[5]:
                        data += b"\0" * (-(start + len(data)) % 16)
                    va = start + len(data) if r[5] else 0
                    v = o.get("val", other.blocks.get(r[5], b""))
                    if "ref" in o:          # a resource reference: (class ID, path) -> new string, offset as value
                        v = struct.pack("<I", add(struct.pack("<I", o["ref"][0]) + o["ref"][1].encode("latin1")))
                    assert len(v) == len(other.blocks.get(r[5], b"")), "value size must not change"
                    data += v
                    r[4], r[5] = ka, va
                out_recs.append(r)
                continue
            r = list(self.recs[src[i]])
            if r[0] != 2 and r[0] != 1:
                r[1] = newidx[r[1] if isinstance(o, int) else o["owner"]]
                # key block = keyCount x u32 (frame | interpolation << 24); the value block is 16-byte aligned, the
                # gap is zero padding (what looked like 8/12/16-byte key blocks)
                nkey = r[0] >> 16
                ka = start + len(data) if r[4] else 0
                data += self.blocks.get(r[4], b"")[:4 * nkey]
                if r[5]:
                    data += b"\0" * (-(start + len(data)) % 16)
                va = start + len(data) if r[5] else 0
                if isinstance(o, dict) and "val" in o:
                    v = o["val"]
                else:
                    v = setval.get(o, self.blocks.get(r[5], b"")) if isinstance(o, int) else self.blocks.get(r[5], b"")
                assert len(v) == len(self.blocks.get(r[5], b"")), "value size must not change"
                data += v
                r[4], r[5] = ka, va
            out_recs.append(r)
        # changed resource references get new strings appended to the pool
        blob = bytearray(data)
        for i, o in enumerate(keep):
            r = out_recs[i]
            o = src[i]
            if o is None:
                continue
            if r[0] not in (1, 2) and (r[0] & 0xFF) == 0x0B and o in setref and setref[o] != self.resref(self.recs[o]):
                cls, path = setref[o]
                off = add(struct.pack("<I", cls) + path.encode("latin1"))
                struct.pack_into("<I", blob, r[5] - start, off)
        o_str = start + len(blob)
        hdr = b"SDL\0" + struct.pack("<HHIIII", 0x14, len(keep), self.hash, self.frames, self.r10, o_str)
        body = b"".join(struct.pack("<6I", *r) for r in out_recs)
        return hdr + body + bytes(blob) + bytes(pool)

    def objects(self):
        """[(object record index, name, [field record indices])]"""
        out = []
        for i, r in enumerate(self.recs):
            if r[0] == 2:
                out.append((i, self.name(r), [j for j, f in enumerate(self.recs) if f[0] not in (1, 2) and f[1] == i]))
        return out


def patch_scr(template, model_path, keep_lp2=False, keep_names=("_01", "_04"), sky_path=None, extra_models=()):
    """Scr scheduler: object 0's model -> model_path; other objects kept only if their model name ends with one of
    keep_names (a601_01 / a601_04 are the sky domes) unless keep_lp2. With sky_path (an LP1 sky model, job 06), the
    first sky-dome object shows the LP1 sky instead and the other LP2 domes are dropped. extra_models (job 06, stages
    made of several models): each gets a copy of object 0 (uScr: mpModel + mLightGroup) pointing at it."""
    s = Sdl(template)
    rm = mtlib.type_id("rModel")
    keep, setref, info = [0], {}, []
    objs = s.objects()
    sky_used = False
    for k, (oi, name, fields) in enumerate(objs):
        ref = next((f for f in fields if (s.recs[f][0] & 0xFF) == 0x0B), None)
        cls, path = s.resref(s.recs[ref]) if ref is not None else (None, None)
        if k == 0:
            setref[ref] = (rm, model_path)
            info.append(dict(object=name, lp2=path, now=model_path))
        elif sky_path and path and path.endswith(keep_names):
            if sky_used:
                info.append(dict(object=name, lp2=path, now=None))
                continue
            setref[ref] = (rm, sky_path)
            sky_used = True
            info.append(dict(object=name, lp2=path, now=sky_path))
        elif keep_lp2 or (path and path.endswith(keep_names)):
            info.append(dict(object=name, lp2=path, now=path))
        else:
            info.append(dict(object=name, lp2=path, now=None))
            continue
        keep += [oi] + fields
    oi0, name0, fields0 = objs[0]
    for mp in extra_models:
        pos = len(keep)
        keep.append(dict(foreign=(s, oi0)))
        for f in fields0:
            item = dict(foreign=(s, f), owner_pos=pos)
            if (s.recs[f][0] & 0xFF) == 0x0B:
                item["ref"] = (rm, mp)
            keep.append(item)
        info.append(dict(object=name0 + " (copy)", lp2=None, now=mp))
    return s.encode(keep, setref), info


def lp1_scenery(arc, stage):
    """Which models an LP1 stage shows as scenery: rScrList mType 1 (static models), the uModelSky of its scr
    schedulers (sky), and plain uModel objects in its own tool\\missionXX\\sNNNscr* schedulers (lava, lights, signs;
    LP1 animates some of them, we place them static). Objects (om_set), event actors and effect models are not
    scenery. Returns (static [names], sky name or None, animated [names])."""
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    static, sky, anim = [], None, []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") == 1 and r["mListName"] not in static:
                    static.append(r["mListName"])
    ids = {}
    for e in arc.entries:
        if e.type != mtlib.lp1_type_id("rScheduler") or ("%sscr" % stage) not in e.name.lower():
            continue
        d = e.data
        n = struct.unpack_from("<H", d, 6)[0]
        so = struct.unpack_from("<I", d, 0x10)[0]
        strs = d[so:]
        recs = [struct.unpack_from("<6I", d, 0x14 + 0x18 * i) for i in range(n)]
        cur = None
        for r in recs:
            nm = strs[r[2]:strs.index(b"\0", r[2])]
            if r[0] == 2:
                cur = r[3]
            elif nm == b"mpModel" and (r[0] & 0xFF) == 0x0B and r[0] >> 16:
                o = struct.unpack_from("<I", d, r[5])[0]
                path = strs[o + 4:strs.index(b"\0", o + 4)].decode("latin1")
                if cur == mtlib.lp1_type_id("uModelSky"):
                    sky = sky or path
                elif cur == mtlib.lp1_type_id("uModel") and path not in static and path not in anim:
                    anim.append(path)
            elif nm == b"mpBaseMap" and cur == mtlib.lp1_type_id("uModelSky") and (r[0] & 0xFF) == 0x0B and r[0] >> 16:
                o = struct.unpack_from("<I", d, r[5])[0]
                SKY_BASEMAP[stage.lower()] = strs[o + 4:strs.index(b"\0", o + 4)].decode("latin1")
    return static, sky, anim


# LP1 uModelSky.mpBaseMap per stage (filled by lp1_scenery). LP1's sky shows this texture (s211: the bright
# 2048x512 s211sky), not its material's _BM (S211_BM-16, a dark one); mLerp 0 = base map only.
SKY_BASEMAP = {}

# Horizon: colour of the fog domes / backdrop where LP1's stage fog is off (density 0), linear RGB
NO_FOG_COLOUR = (0.015, 0.015, 0.018, 0.0)


# Tex 2026-11-08 (visual review P5: s111's void taupe, LP1 black). LP1 clears every stage to black
# (sCamera::Viewport mClearColor = 0xFF000000, read live in s104, s111 and s123; the ctor default 0xFF404040 is
# overwritten). Where nothing is drawn LP1 shows black in s111 (fog density = mFogColor alpha 0.25) but a pale fog-
# coloured sky in s123 (density 1.0). So stages without an LP1 sky whose fog is thin (density < VOID_DENSE) get a
# black void (domes + backdrop: LP1's clear colour); dense-fog stages keep the fog colour (as before).
# Thin: s111 0.25, s412 0.2 (s121 / s222 / s612 have black fog anyway). Unchecked in LP1: s113 0.625, s411 0.7.
VOID_FOG_DENSITY = True
VOID_DENSE = 0.5
# Lumen9 2026-11-29 (s223-VI, Retour2's "s3 lights walls LP1 leaves black"): indoor stages whose void is LP1's black clear
# colour although their fog is dense. s223 (fog density 0.92): real LP1 (LP1r, review view s3, 2026-11-29) shows pure
# black past the catwalk's edge where nothing is drawn; ours showed the teal fog-coloured backdrop there (63 / 83 / 86).
# s123's pale fog sky (Tex) is an outdoor stage; s223 has no sky at all. Black void textures alone are not enough
# (LP2 fogs the sky pass: 0 / 0 / 0 domes still drew teal), so these stages get no backdrop and no LP2 domes (main()).
VOID_BLACK_STAGES = {"s223"}
# lead 2026-11-08: Tex's lit _HQ base-map bake (used below, never defined in Tex's commit); LPC_LIT_HQ=0 turns it off
LIT_HQ_BASEMAPS = os.environ.get("LPC_LIT_HQ", "1") != "0"


def void_colour(fc, stage=None):
    """Linear RGB of the void in a stage without an LP1 sky (fog colour fc, alpha = density)."""
    if fc[3] <= 0:
        return NO_FOG_COLOUR
    if (VOID_FOG_DENSITY and fc[3] < VOID_DENSE) or (stage or "").lower() in VOID_BLACK_STAGES:
        return (0.0, 0.0, 0.0, fc[3])                 # LP1's clear colour
    return tuple(fc[:4])

# Shell 2026-11-03: LP1 scenery models whose LOD masks are mapped (lp1_mod.convert lp1_lod=True: LP1's near meshes
# only). Only models whose near set covers the far set (checked with work\scratch\shell\lodcover.py: no far triangle
# more than 2 m from near geometry). s111_s = the hive dome: with both sets drawn, the far shell lay over the near
# one (pinwheel of triangles on the inside walls). LP1 models with LOD masks: s102_10, s104 (11 models), s111_s,
# s113, s121; s104 / s102 / s121 have far-only geometry, so they keep both sets.
LP1_LOD_MODELS = {"scr\\stage1\\s111\\s111_s", "scr\\stage1\\s113\\s113"}
# Hive3 2026-11-26: of those, models converted with LP1's near set only (far meshes left out, near meshes on every LP2
# LOD level): LP2 picked the far set for s111_s at every s111 view (lp1_mod.convert lp1_lod="near" note).
LP1_NEAR_ONLY_MODELS = {"scr\\stage1\\s111\\s111_s"}
# Drift2 2026-11-08: post-passes on the written models (run at the end of main(), after the manifest):
#  - lp1_lodcull.py: far-LOD (0xFE) triangles that lie within 6 m of near geometry are not drawn. s104's far snow
#    (zimen2 mesh 8) bulged up to 2.8 m over the near snow in front of the parking passage: Chris's "hill at the
#    entrance". Every s104 far triangle is within 6 m of near geometry (no far-only geometry there after all).
#  - lp1_deepsnow.py (Match): the drift snow drawn at LP1's deep-snow walk height, as a smooth drop field.
# Candidates not switched on (unchecked against LP1): lodcull s102 / s121, deepsnow s102 s105 s106 s123 s124 s141 ...
LODCULL_STAGES = {"s104", "s102", "s121"}   # Look9 2026-12-24: s121 (black wedges on the track bed: the far set has its own, darker light map places), s102
DEEPSNOW_STAGES = {"s104"}

# Lumen2 2026-11-03: stages whose LP1 scenery point lights (group 2) are NOT baked into the lightmaps. s223: real LP1
# (reference shots from game\LP1run at matched views, notes\lp1-look.md "s223 lighting (Lumen2)") shows no light at
# all from its three magenta "mura" lights (e.g. the far wall of the start room); our bake painted magenta pools there.
# --point-lights forces the bake anyway.
NO_POINT_LIGHT_STAGES = {"s223", "s111", "s102", "s105", "s106", "s121", "s123", "s124"}   # Look9 2026-12-24: Mission 2 the same way (s121's wagons and pillars were lit white)
# Hive3 2026-11-26 (s111-VI rows): s111 too. Real LP1 (LP1r, door pokes of the three uPointLight units, group 2, colour
# x0 and x30, 8 matched views): the rock, floor, walls and ceiling don't change at all; only units (egg pods, VSs, the
# sac) do. LP1's scenery is lit by its lightmaps alone; the bake of lights 1 / 2 (pink, from above the boss chamber,
# unshadowed) was what made ours pinker, brighter and lit the insides of the nest holes. Evidence:
# work\scratch\hive3\lp1exp\sheet_lp1_base_boost1_boost0.jpg, notes\lp1-look.md "s111 hive look (Hive3)".

# Lumen2 2026-11-03: stages whose LP1 _OM occlusion is baked into the lightmaps by default (--om). s104: real LP1 at 8
# matched views is far darker inside (open hall grating, garage) than our unoccluded bake; with the _OM the interiors
# match and the outdoor views match after the measured grade (env_mod LP1_LOOK_TUNE). --no-om turns it off.
# Lumen15 2026-12-03: + s223 (every s223 material has an _OM, blend 0.65: Lumen13). It is the r08 / r09 "teal void"
# (r08 top right LP1 (8, 21, 21), main (23, 54, 49), now (5, 24, 22)); s223's look refitted on --om shots in the same
# change (lp1_look_fit.json s223, 64 views): route views closer (r01 12.9 -> 6.0, r03 10.7 -> 5.4, s0 15.7 -> 9.7 |dY|).
OM_STAGES = {"s104", "s223", "s102", "s105", "s106", "s121", "s123", "s124"}   # Look9 2026-12-24: Mission 2 with LP1's own light and exposure

# Lumen13 2026-12-02 (s104 garage ceiling lamps, Map104's garage_lamps.jpg: LP1 lamp with a large white halo and star
# streaks, ceiling / pillar around it glowing; ours a white panel behind the grey grille, no halo). The lamp panels are
# uwamono6 mesh 43, material 22 = s104-05_BM + light_LM (drawn: RenderDoc eid 3671, fLightMapScale 1.2). LP1's halo is
# its bloom (s104 threshold 0.8, soft knee); ours has the bloom off on s104 (filters off), and LP2's hard-knee bloom at
# LP1's level (0.32 in LP2 units) blows the outside snow white (Map104, Lumen13). So the lamp lightmaps get a gain that
# puts the panels far above the snow, and s104's look gets a bloom threshold between them (lp1_look.py LOOK_EXTRA):
# only the lamps bloom. LPC_LAMP_GAIN=1 = off.
# Lumen17 2026-12-04: the halo was never LP1's bloom (real LP1 LP1t: the tone-map bloom adds +0.06 levels in the garage;
# the halo, streaks and pillar light are effect set s10400, one field per lamp, now converted at the lamps by
# lp1_effects). With s10400 hidden LP1's lamp is a plain grey-white grille, so the gain is off (x1); LPC_LAMP_GAIN=8 =
# Lumen13's stopgap.
LAMP_LM_GAIN = {st: {"light_lm": float(os.environ.get("LPC_LAMP_GAIN", "1.0"))} for st in ("s104",)}

# Gloss 2026-11-24 (parity s223-VI03, WP-N): LP1's mirror floors. LP1 renders s223's two glossy floors with planar
# uMirror render targets (their 40-byte stubs mirror512c_AM / mirror512s224a_AM sit in the floor materials' _AM slot)
# and adds  mirror * mask * AO * (1 - saturate((1 - N.V)^5 * F.x + F.y)),  F = LP1 material +0x40 / +0x44. LP2's
# scenery shader has no mirror sampler but the same term with its cube map (cube / a * fEnvMapPower * mask.g * ...,
# fFresnelFactor / fFresnelBias / fEnvMapPower = material +0x40 / +0x44 / +0x4C, read back from a RenderDoc capture).
# So a material whose LP1 _AM is one of these targets gets a cube captured in our game at that mirror
# (lp1_mirror.py capture / build -> lpc\scr\stage2\<stage>\lpc_<target>_CM) in its _CM slot, LP1's own fresnel
# words, and fEnvMapPower = MIRROR_GAIN (matched against real LP1 at 8 views, notes\lp1-missions.md "Gloss").
# Skipped (old matte floor) while the cube file doesn't exist. --no-mirror-floors turns it off.
MIRROR_FLOOR_STAGES = {"s223"}
MIRROR_GAIN = float(os.environ.get("LPC_MIRROR_GAIN", "4.0"))   # 1 / 6 / 4 tried; 4 with the 256 / gamma 1.8 cube
# Cine9 2026-12-02: per mirror target (d22x00's s222 corridor floor, mirror512_AM: gain 4 drew the floor 3x LP1's
# brightness at f6938; the slanted walls b / d keep 4). LPC_MIRROR_GAIN_FLOOR222 overrides it for tests.
MIRROR_GAIN_TARGET = {"mirror512_AM": float(os.environ.get("LPC_MIRROR_GAIN_FLOOR222", "1.0"))}


def mirror_floor_materials(mdl, rep, stage, root):
    """Set the cube / fresnel words of the converted model's mirror-floor materials (see MIRROR_FLOOR_STAGES).
    rep["materials"][i]["textures"] lists LP1's texture names (fix_slots order) of LP2 material i. Returns
    [(material, target, cube)] changed."""
    done = []
    for i, (w, mr) in enumerate(zip(mdl.materials, rep["materials"])):
        rt = next((t.split("\\")[-1] for t in mr["textures"] if t.lower().split("\\")[-1].startswith("mirror")
                   and t.lower().endswith("_am")), None)
        if not rt or mr["kind"] == "unlit":
            continue
        cube = "lpc\\scr\\stage2\\%s\\lpc_%s_CM" % (stage, rt)
        if not os.path.exists(os.path.join(root, cube + ".tex")):
            continue
        if cube not in mdl.textures:
            mdl.textures.append(cube)
        w[3 + lp1_mod.SLOT_CM] = mdl.textures.index(cube) + 1
        lp1w = mr.get("lp1_raw")
        if lp1w:
            w[16], w[17] = lp1w[16], lp1w[17]          # LP1 gXfFresnelFactor .x / .y -> fFresnelFactor / fFresnelBias
            # LP1's lightmap scale (+0x50..+0x58) relative to its usual 1.0: the start-room floor has 0.5 (a darker
            # floor under its reflection; ours was 2x LP1's at the steep view), the raised room 1.0. Our template's
            # 1.2 stands for LP1's 1.0 (Lumen, lp1-look.md §3), so x 1.2.
            for c in range(3):
                f = struct.unpack("<f", struct.pack("<I", lp1w[20 + c]))[0]
                if stage in LP1_MATERIAL_LM_STAGES:   # Lumen10 2026-12-02: the per-material bake already holds LP1's scale
                    f = 1.0
                if 0.05 < f < 8.0:
                    w[20 + c] = struct.unpack("<I", struct.pack("<f", 1.2 * f))[0]
        w[19] = struct.unpack("<I", struct.pack("<f", MIRROR_GAIN_TARGET.get(rt, MIRROR_GAIN)))[0]   # fEnvMapPower
        done.append((i, rt, cube))
    return done


# Lumen20 2026-12-08: LP1's scenery reflection, measured in real LP1 (LP1t, s223, lp1_matscan.py + lp1door poke of every
# cMaterialStandard's env power +0x8C to 0): XfMaterialStandard adds
#   cube x mask x AO x _SM x fEnvPower x (1 - saturate((1 - N.V)^5 x F.x + F.y)),  F / power = LP1 material +0x40 / +0x44 / +0x4C
# and a material WITHOUT a _CM samples LP1's default cube system\texture\XfEnvCube (engine\lp1.md) -- it is not "no
# reflection" (job 06's assumption). On s223 that term is 15-20 % of the picture: env power 0 took the stairwell s7
# 53.5 -> 45.8 luma, s6 53.1 -> 44.0, v04 54.4 -> 47.4, v05 62.8 -> 54.8, v06 35.3 -> 30.2, v07 26.8 -> 24.4, and the
# bright end most (s7 p90 91 -> 72): ours (black cube) looked like LP1 without it. LP2's scenery shader has the same term
# (cube / a x fEnvMapPower x lightmap.g x fresnel x mask.g; fFresnelFactor / fFresnelBias / fEnvMapPower = material +0x40 /
# +0x44 / +0x4C, Gloss), so:
# - LP1_ENV_CUBE_STAGES {stage: gain}: materials without an LP1 _CM get a neutral cube (flat_cube_tex, LP1_ENV_CUBE_RGB;
#   LP1's XfEnvCube acts like neutral white on the s104 VS, VsModel2) instead of the black one, LP1's F / bias, and
#   fEnvMapPower = LP1's +0x4C x gain (the gain stands for LP2's lightmap.g factor against LP1's AO x _SM; fitted).
# - LP1_FRESNEL_STAGES: materials WITH an LP1 _CM (s111: RoomHDRcm_2_CM / cube_CM) get LP1's F / bias. lp1_mod keeps
#   a601's template words (F 0, bias 0 = factor 1 at every angle), so s111's floors reflected at full strength where LP1's
#   term is 0 (both shaders take V from the eye: looking down at a floor 1 - N.V ~ 2, 0.1 x 32 - 0.25 > 1): the nests'
#   floor / bridge +21..+32 (s111-VI06). fEnvMapPower stays the template's 0.8 unless LPC_FRESNEL_POWER says otherwise
#   ("lp1" = LP1's +0x4C, or a number). Measured (1600x900, same poses as real LP1, lp1_look_fit s111 refitted on paired
#   pixels for it): mean |luma| over 14 views 7.5 -> 5.0, nests a / n / z +11.4 / +9.5 / +7.0 -> -3.1 / -4.0 / -3.6.
# - s223 at gain 0.3 (lp1_look_fit s223 refitted for it): the stairwell s7 47.5 -> 55.0 (LP1 53.5), v04..v07 within
#   0.3-1.5 of LP1 (v05 55 vs 63 stays); route |dY| 13.3 -> 11.9. Gain 1.0 was twice LP1's reflection share.
# - Look7 2026-12-22: s223 0.3 -> 0.15. The 0.3 above was tuned in a test copy whose redirect_env_full_s223.txt had no row
#   for the cube, so the cube never loaded; installed with its row, s223 came out too bright (Guard1). With the cube
#   loading (1600x900, full look, through s104 first), s7 in Guard1's box: 0.3 64.0, 0.15 50.2, 0.1 45.0, LP1 47.5; whole
#   picture 67.2 / 53.5 / 48.7, LP1 52.0; v01..v10 mean |err| to LP1 4.8 / 3.4 / 4.5. At 0.15 every view is back on the
#   look fit's prediction, so lp1_look_fit s223 stays. Test a cube only with its table row, and visit another stage first.
# Mirror-floor materials (their own captured cube) are left alone. LPC_ENV_CUBE_STAGES="" / LPC_FRESNEL_STAGES="" = off.
LP1_ENV_CUBE_STAGES = {k: float(v) for k, v in (x.split(":") for x in
                       os.environ.get("LPC_ENV_CUBE_STAGES", "s223:0.15").split(",") if x)}
LP1_ENV_CUBE_RGB = tuple(float(x) for x in os.environ.get("LPC_ENV_CUBE_RGB", "1,1,1").split(","))
LP1_FRESNEL_STAGES = set(s for s in os.environ.get("LPC_FRESNEL_STAGES", "s111").split(",") if s)
LP1_FRESNEL_POWER = os.environ.get("LPC_FRESNEL_POWER", "")


def lp1_fresnel_materials(mdl, lp1_data, power=None, env_cube=None, env_gain=1.0, black_cm=None):
    """Copy LP1's fresnel words (+0x40 / +0x44, optionally +0x4C) into the converted model's materials whose LP1
    material has a cube (_CM); with env_cube (a texture path), materials without an LP1 _CM whose cube slot is the
    stage's black cube (black_cm) get env_cube, LP1's fresnel words and fEnvMapPower = LP1 +0x4C x env_gain.
    LP2 material i = LP1 material i (lp1_mod.convert keeps the order). Returns [(i, F, bias, power, own cube)] changed."""
    m1 = lp1_mod.lp1_geo.Lp1Model(lp1_data)
    mats1 = lp1_mod.lp1_materials(m1)
    if len(mats1) != len(mdl.materials):
        raise ValueError("material count LP1 %d vs LP2 %d" % (len(mats1), len(mdl.materials)))
    f32 = lambda u: struct.unpack("<f", struct.pack("<I", u))[0]
    u32 = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
    done = []
    for i, (w, m) in enumerate(zip(mdl.materials, mats1)):
        names = lp1_mod.fix_slots([m1.textures[k - 1] if k else None for k in m["slots"]])
        ci = w[3 + lp1_mod.SLOT_CM]
        if not ci:
            continue
        raw = m["raw"]
        if names[lp1_mod.SLOT_CM]:
            if power is None and env_cube:
                continue
            w[16], w[17] = raw[0x40 // 4], raw[0x44 // 4]
            if power == "lp1":
                w[19] = raw[0x4C // 4]
            elif power:
                w[19] = u32(float(power))
            done.append((i, round(f32(w[16]), 3), round(f32(w[17]), 3), round(f32(w[19]), 3), True))
        elif env_cube and black_cm and mdl.textures[ci - 1].lower() == black_cm.lower():
            if env_cube not in mdl.textures:
                mdl.textures.append(env_cube)
            w[3 + lp1_mod.SLOT_CM] = mdl.textures.index(env_cube) + 1
            w[16], w[17] = raw[0x40 // 4], raw[0x44 // 4]
            w[19] = u32(f32(raw[0x4C // 4]) * env_gain)
            done.append((i, round(f32(w[16]), 3), round(f32(w[17]), 3), round(f32(w[19]), 3), False))
    return done

# Lumen2 2026-11-04: stages whose LP1 OceanWater becomes the unlit, wave-textured bright sea (step 1b); --flat-ocean
# keeps the old flat lightmap plane (which draws black in game)
OCEAN_LOOK_STAGES = {"s104", "s102", "s105", "s106"}   # Look9 2026-12-24: the city's water was black
OCEAN_BRIGHT = 0.5   # matched to real LP1's near sea (bottom of the s104 shore views); dark end 0.4 x this; the far sea is LP2's fog
# Lumen6 2026-11-26: s104's near sea (s6 / shore views) looked like a soft grey blotch texture; LP1 shows a bright
# blue-white sea with crisp dark-outlined wave cells and white rims. lp1_ocean_tex.ocean_lp1_tex bakes LP1's XfWater
# look (three summed wave-map octaves 1x / 4x / 4x, the sky reflection crossing the horizon) at 4x resolution, bright
# end OCEAN_LP1_BRIGHT x LP1's reflection colour. LP1_OCEAN_OLD=1 = Lumen2's ocean_base_tex.
OCEAN_LP1_STAGES = {"s104", "s102", "s105", "s106"}
OCEAN_LP1_BRIGHT = 0.62


def sdl_selftest(d):
    s = Sdl(d)
    return s.encode() == d


def black_cube_tex(size=8):
    """Neutral cube map for LP1 materials without _CM (LP2's scenery template has an environment-map slot):
    LP2 TEX v0x87 type 6, 6 faces, one mip, format 32 (BC3) all black, size shift 0, zero SH block."""
    n = (size // 4) * (size // 4)
    block = bytes(8) + struct.pack("<HHI", 0, 0, 0)
    hdr = b"TEX\0" + struct.pack("<I", 0x87) + struct.pack("<I", 6 | (1 << 4) | (6 << 9) | (size << 17))
    hdr += struct.pack("<I", size | (1 << 13)) + struct.pack("<I", 32) + b"\0" * 0x6C
    face = block * n
    start = len(hdr) + 4 * 6
    return hdr + b"".join(struct.pack("<I", start + len(face) * i) for i in range(6)) + face * 6


def _bc1_min_size(hdr, b, c, w, h):
    """Room1 2026-12-24: a block texture under 4 pixels (s710's 2x2 light_LM, d71000) is refused by DX11
    (CreateTexture2D E_INVALIDARG: the game ends). Its one block is a whole 4x4 already: the header says 4."""
    if 0 < w < 4 or 0 < h < 4:
        struct.pack_into("<II", hdr, 8, (b & 0x1FFFF) | (max(4, w) << 17), (c & ~0x1FFF) | max(4, h))


def _py_bgra_to_bc1(tex):
    """LP2 TEX format 39 (B8G8R8A8, from LP1 A8R8G8B8) -> format 19 (BC1), every mip, same header otherwise."""
    a, b, c, fmt = struct.unpack_from("<IIII", tex, 4)
    mips, faces, w, h = (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt == 39 and faces == 1 and (b & 15) == 2
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    levels = []
    for m in range(mips):
        mw, mh = max(1, w >> m), max(1, h >> m)
        o = offs[m]
        lvl = bytearray()
        for by in range(0, mh, 4):
            for bx in range(0, mw, 4):
                px = []
                for y in range(by, by + 4):
                    for x in range(bx, bx + 4):
                        q = o + 4 * (min(y, mh - 1) * mw + min(x, mw - 1))
                        px.append((tex[q + 2], tex[q + 1], tex[q]))       # B G R A in memory
                lvl += _dxt1_encode(px)
        levels.append(bytes(lvl))
    hdr = bytearray(tex[:0x14])
    struct.pack_into("<I", hdr, 0x10, 19)
    _bc1_min_size(hdr, b, c, w, h)
    start = 0x14 + 4 * mips
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def area_cube_tex(scr2):
    """The borrowed area's own environment cube (1-08: scr\\Area6\\a601\\field_CM-00), copied as is. Its SH block is
    the scenery shader's ambient light: job 06's black cube (SH all zero) rendered s211 black."""
    for e in scr2.entries:
        if e.type == mtlib.type_id("rTexture") and e.name.upper().endswith(("_CM-00", "_CM")):
            return e.data, e.name
    return black_cube_tex(), None


def noreflect_cube_tex(cube):
    """Job 06 (s102's white windows): the area cube with black faces and its SH block untouched. LP1 materials
    without a _CM have no environment reflection; with the borrowed area's cube, glass and other high-_MM texels
    (s102's windows: _MM ~210 against ~65 on the walls) reflected 1-08's sky at full strength. The SH block is the
    scenery ambient and stays (an all-zero cube rendered s211 black)."""
    import lp1_tex
    h = lp1_tex.parse_lp2(cube)
    tbl = 0x14 + (0x6C if h["type"] == 6 else 0)
    first = struct.unpack_from("<I", cube, tbl)[0]
    bc1 = h["format"] in (19, 20, 25, 26, 30, 41)
    blk = bytes(8) if bc1 else b"\xff\xff" + bytes(14)
    n = (len(cube) - first) // len(blk)
    return cube[:first] + blk * n + cube[first + n * len(blk):]


def flat_cube_tex(cube, rgb):
    """Lumen20 2026-12-08: the area cube with every face texel one colour (rgb 0..1, BC3 / BC1 565) and its SH block
    untouched (the scenery ambient, see noreflect_cube_tex): LP1's default env cube for materials without a _CM."""
    import lp1_tex
    h = lp1_tex.parse_lp2(cube)
    tbl = 0x14 + (0x6C if h["type"] == 6 else 0)
    first = struct.unpack_from("<I", cube, tbl)[0]
    bc1 = h["format"] in (19, 20, 25, 26, 30, 41)
    r, g, b = [max(0, min(1, x)) for x in rgb]
    c = (int(round(r * 31)) << 11) | (int(round(g * 63)) << 5) | int(round(b * 31))
    col = struct.pack("<HHI", c, c, 0)
    blk = col if bc1 else b"\xff\xff" + bytes(6) + col
    n = (len(cube) - first) // len(blk)
    return cube[:first] + blk * n + cube[first + n * len(blk):]


def sky_extent(mdl):
    """Largest extent of a model's sky-pass (unlit, mask 0xFCE3) meshes, 0 if it has none."""
    best = 0.0
    for me in mdl.meshes:
        if me["mask"] != 0xFCE3:
            continue
        idx = mdl.indices[me["istart"]:me["istart"] + me["icount"]]
        P = [struct.unpack_from("<3f", mdl.vb, me["voff"] + me["stride"] * k) for k in set(idx)]
        if P:
            best = max(best, max(max(p[i] for p in P) - min(p[i] for p in P) for i in range(3)))
    return best


def lp2_model_textures(scr2, model_path):
    """Texture paths of one of the borrowed area's own models (a601_01: its two sky textures)."""
    for e in scr2.entries:
        if e.type == mtlib.type_id("rModel") and e.name.lower() == model_path.lower():
            return list(lp1_mod.Lp2Model(e.data).textures)
    return []


def fog_sky_tex(colour):
    """Plain BC1 colour map (format 19; the "_BM" in its name makes LP2 read it as a colour texture) in LP1's fog
    colour, sRGB-encoded, for the sky domes of stages without an LP1 sky."""
    def enc(x):
        x = max(0.0, min(1.0, x))
        return 12.92 * x if x <= 0.0031308 else 1.055 * x ** (1 / 2.4) - 0.055
    r, g, b = [round(255 * enc(c)) for c in colour[:3]]
    c = ((r * 31 + 127) // 255 << 11) | ((g * 63 + 127) // 255 << 5) | ((b * 31 + 127) // 255)
    return tex_solid(19, 1, struct.pack("<HHI", c, c, 0))


def _py_alpha_profile(lp2_tex):
    """(soft, opaque) shares of an LP2 BC3 texture's top-mip alpha (soft = 16..239); None for BC1."""
    import lp1_tex
    h = lp1_tex.parse_lp2(lp2_tex)
    if h["format"] in (19, 20, 25, 26, 30, 41):
        return None
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    n = max(1, h["w"] // 4) * max(1, h["h"] // 4)
    soft = opaque = tot = 0
    for k in range(0, n, max(1, n // 3000)):
        for _, a in _dxt5_block(lp2_tex[off + 16 * k: off + 16 * k + 16]):
            tot += 1
            soft += 16 <= a < 240
            opaque += a >= 240
    return soft / tot, opaque / tot


def _py_alpha_am_tex(lp2_tex):
    """BC3 base map -> LP2 alpha-mask layer texture (format 25 BC1, group 1 like LP2's _AM): grey = base map alpha."""
    import lp1_tex
    h = lp1_tex.parse_lp2(lp2_tex)
    w, hh = h["w"], h["h"]
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    bw = max(1, w // 4)
    body = bytearray()
    for k in range(bw * max(1, hh // 4)):
        px = [(a, a, a) for _, a in _dxt5_block(lp2_tex[off + 16 * k: off + 16 * k + 16])]
        body += _dxt1_encode(px)
    hdr = b"TEX\0" + struct.pack("<I", 0x87 | (1 << 24))
    hdr += struct.pack("<I", 2 | (1 << 4) | (1 << 9) | (w << 17)) + struct.pack("<I", hh | (1 << 13)) + struct.pack("<I", 25)
    return hdr + struct.pack("<I", len(hdr) + 4) + bytes(body)


ALT_STATE_SUFFIXES = ("_koware",)

# Horizon (2026-11-02): LP1's scripted scenery switches (per-stage cScr update code, Forge's list in
# notes\lp1-missions.md; decompiled in LP1's exe). LP1 sets / clears unit flag 0x800 (= Draw: LP2 cUnit Draw setter
# 0x00460360 does the same) on its script-list rows. Cases are tried in order, the first that matches applies:
#   ("flag", k, mask, {model: draw})   mission word [k] & mask != 0   (LP1 +0x10414 + 4k; Forge's g_flags.mission[k])
#   ("x>", v, {..}) / ("y>", v, {..})   the player's position (LP1: the controlled unit's +0x30 / +0x34)
#   ("else", {..})
# Written as lpc\<stage>\scr_rules.txt for work\dll\src\lp1_scenery.cpp.
SCR_RULES = {
    # cScr104 0x009C4C70: bit clear (the start) -> row 0 tenzyou drawn, row 1 tenzyou_koware hidden; set -> swapped
    "s104": [("flag", 5, 0x80000000, {"tenzyou": 0, "tenzyou_koware": 1}),
             ("else", {"tenzyou": 1, "tenzyou_koware": 0})],
    # cScr204 0x009C5C50: x > -21130 -> row 1 on, rows 2 and 4 off; else y > 7300 -> row 1 off, 2 and 4 on;
    # else rows 1 and 2 on, row 4 off (thresholds [0x00C23664] / [0x00C23660])
    "s204": [("x>", -21130.0, {"s204_1": 1, "s204_2": 0, "s204sky_2": 0}),
             ("y>", 7300.0, {"s204_1": 0, "s204_2": 1, "s204sky_2": 1}),
             ("else", {"s204_1": 1, "s204_2": 1, "s204sky_2": 0})],
}


def write_scr_rules(path, stage, model_paths):
    """lpc\\<stage>\\scr_rules.txt: 'case <cond> | <model path>=<0|1> ...' lines (cond: 'flag K MASK', 'x> V',
    'y> V', 'else'), model names resolved to our converted paths. Returns the number of cases (0 = no file)."""
    rules = SCR_RULES.get(stage.lower())
    if not rules:
        if os.path.exists(path):
            os.remove(path)
        return 0
    byname = {p.split("\\")[-1].lower(): p for p in model_paths}
    lines = ["# LP1 %s scripted scenery (stage_mod.SCR_RULES): first matching case sets each model's Draw flag" % stage]
    for case in rules:
        kind, sets = case[0], case[-1]
        cond = {"flag": lambda c: "flag %d 0x%08X" % (c[1], c[2]), "x>": lambda c: "x> %.1f" % c[1],
                "y>": lambda c: "y> %.1f" % c[1], "else": lambda c: "else"}[kind](case)
        parts = ["%s=%d" % (byname[m.lower()], v) for m, v in sets.items() if m.lower() in byname]
        lines.append("case %s | %s" % (cond, " ".join(parts)))
    write(path, ("\r\n".join(lines) + "\r\n").encode())
    return len(rules)


def convert_textures(arc1, root, man):
    """Every LP1 texture of the stage -> lpc\\<path>.tex (lp1_tex.convert; the same files build_stage.py writes)."""
    import lp1_tex
    n = 0
    for e in arc1.entries:
        if e.type != mtlib.lp1_type_id("rTexture"):
            continue
        out, info = lp1_tex.convert(e.data, e.name)
        if info["lp2_format"] == lp1_tex.FMT_BGRA8:
            out = bgra_to_bc1(out)          # job 06: s211's sky; LP2's sky textures are BC1 (format 19)
            man.setdefault("bc1_from_bgra8", []).append(e.name)
        dst = os.path.join(root, "lpc", e.name + ".tex")
        if not (os.path.exists(dst) and open(dst, "rb").read() == out):
            write(dst, out)
        n += 1
    man["textures_converted"] = n


_OM_PAIRS = {}


def lightmap_om_pairs(arc1):
    """{lpc\\<LP1 lightmap>: (lpc\\<its _OM>, blend)} from every LP1 material of the stage: slot 8 = _OM, material
    +0x6C = blend; when several materials share a lightmap, the most common (OM, blend) wins (Lumen's rule)."""
    import collections
    key = id(arc1)
    if key in _OM_PAIRS:
        return _OM_PAIRS[key]
    pairs = collections.defaultdict(collections.Counter)
    for e in arc1.entries:
        if e.type != mtlib.lp1_type_id("rModel"):
            continue
        try:
            m = lp1_mod.lp1_geo.Lp1Model(e.data)
        except Exception:
            continue
        for mt in lp1_mod.lp1_materials(m):
            names = [m.textures[k - 1] if k else None for k in mt["slots"]]
            lm = lp1_mod.fix_slots(names)[3]
            om = names[8] if len(names) > 8 else None
            if lm and om and "_OM" in om.upper():
                blend = struct.unpack("<f", struct.pack("<I", mt["raw"][0x6C // 4]))[0]
                pairs["lpc\\" + lm][("lpc\\" + om, round(blend, 3))] += 1
    _OM_PAIRS[key] = {lm: c.most_common(1)[0][0] for lm, c in pairs.items()}
    return _OM_PAIRS[key]


# Look7 2026-12-22 (s104-VI04, purple / green blotches on snow and in the dark halls): BC1's 5:6:5 endpoints tint every
# dim lightmap texel (praking1_LM: tint sd 0.016 in LP1's data, 0.177 baked; BC7 0.027) and darken it ~6 %. Every baked
# lightmap gets a BC7 twin <name>_7.tex (LP2 format word fastbc.FMT_LM7) and lpc\lm7\<stage>.txt names them;
# the DLL (lp1_lm7.cpp, [LP1Look] SmoothLightmaps=1) makes LP2 load the twins. An older DLL keeps using the BC1 files.
def save_cache(path, cache):
    write(path, json.dumps(cache, indent=0).encode())      # whole file at once: two stages may bake at the same time


def lm7(dst):
    return dst[:-4] + "_7.tex"


def lm7_fresh(dst):
    return fastbc is None or (os.path.exists(lm7(dst)) and os.path.exists(dst)
                              and os.path.getmtime(lm7(dst)) >= os.path.getmtime(dst))


def write_baked(dst, src, scale, om, blend, add=None):
    write(dst, bake_lightmap(src, scale, om, blend, add=add))
    if fastbc is not None:
        write(lm7(dst), fastbc.bake_lightmap(src, scale, om, blend, add=add, bc7=True))


def write_lm7_table(out, name, rels, root, find=None):
    """lpc\\lm7\\<name>.txt: rTexture lines from each baked lightmap (nativePC-relative, no extension) to its twin.
    find(rel + ".tex") -> the file (default: under root)."""
    find = find or (lambda r: os.path.join(root, r))
    rels = sorted({r for r in rels if os.path.exists(lm7(find(r + ".tex")))})
    write(os.path.join(out, "lm7", name + ".txt"),
          "".join("rTexture\t%s\t%s_7\r\n" % (r, r) for r in rels).encode())
    return len(rels)


BAKE_INFO = {}   # baked lightmap path -> how it was baked (Horizon: the point-light pass re-bakes with an add)


def bake_point_lights(a, root, model_paths, man):
    """Horizon (2026-11-02): add the stage's LP1 scenery point lights (env_mod.lp1_stage_lights: uPointLight objects of
    the stage's obj scheduler at the start frame, groups with bit 2 = scenery) into every baked lightmap they reach
    (point_light_adds). Re-bakes those lightmaps from their source with the add; the cache key gets '|pl:<hash>'."""
    import env_mod, hashlib
    pts = env_mod.lp1_stage_lights(a.stage, env_mod.lp1_env(a.stage)["frame"])["points"]
    lights = [(tuple(p["mPos"][:3]), tuple(p["mColor"][:3]), float(p.get("mStart", (0.0,))[0]), float(p.get("mEnd", (0.0,))[0]))
              for p in pts if int(p.get("mGroup", (2,))[0]) & 2]
    lights = [L for L in lights if L[3] > L[2] >= 0 and max(L[1]) > 0]
    # Lumen4 2026-11-24 (WP-L): POINT_LIGHT_DROP[stage] = {light index: [lightmap name parts] or None (= everywhere)}
    drop = dict(POINT_LIGHT_DROP.get(a.stage, {}))
    for i in getattr(a, "drop_point_light", None) or []:
        drop[i] = None
    # Map 2026-11-25: lights baked with shadows (POINT_LIGHT_OCCLUDE / --occlude-point-light)
    occl = set(POINT_LIGHT_OCCLUDE.get(a.stage, set())) | set(getattr(a, "occlude_point_light", None) or [])
    for i in occl:
        drop.pop(i, None)
    def lights_for(lm):
        n = lm.lower()
        return [L for i, L in enumerate(lights) if not (i in drop and (drop[i] is None or any(x.lower() in n for x in drop[i])))]
    man["point_lights_baked"] = dict(lights=len(lights), of=len(pts), lightmaps={}, dropped={str(k): v for k, v in drop.items()})
    if not lights:
        return
    tag = hashlib.md5((repr(lights) + repr(POINT_LIGHT_FALLOFF) + (repr(sorted(drop.items(), key=str)) if drop else "")
                       + ("|occ" + repr(sorted(occl)) if occl else "")).encode()).hexdigest()[:10]
    occ_tris, occ_cubes = None, {}
    if occl:
        man["point_lights_baked"]["occluded"] = sorted(occl)
    cache_p = os.path.join(mtlib.WORK, "scratch", "lp1port-B", "bake_cache.json")
    os.makedirs(os.path.dirname(cache_p), exist_ok=True)  # lead 2026-12-04: clean checkouts (train steps, build_all) have no scratch\
    cache = json.load(open(cache_p)) if os.path.exists(cache_p) else {}
    by_lm = {}
    for mp in model_paths:
        f = os.path.join(root, mp + ".mod")
        if not os.path.exists(f):
            continue
        mdl = lp1_mod.Lp2Model(open(f, "rb").read())
        if occl:   # Map: every model's triangles shadow the occluded lights
            import lp1_lightocc
            t = lp1_lightocc.stage_triangles([mdl])
            occ_tris = t if occ_tris is None else lp1_lightocc.np.concatenate([occ_tris, t])
        for me in mdl.meshes:
            if me["vfmt"] not in (lp1_mod.VF_LM, lp1_mod.VF_LM_AM):
                continue
            w = mdl.materials[(me["packed"] >> 12) & 0xFFF]
            lm = mdl.textures[w[3 + lp1_mod.SLOT_LM] - 1] if w[3 + lp1_mod.SLOT_LM] else None
            if lm not in BAKE_INFO:
                continue
            lmo = 24 if me["vfmt"] == lp1_mod.VF_LM else 28
            idx = mdl.indices[me["istart"]:me["istart"] + me["icount"]]
            V = {}
            for k in set(idx):
                o = me["voff"] + me["stride"] * k
                P = struct.unpack_from("<3f", mdl.vb, o)
                N = tuple((b - 127) / 127.0 for b in mdl.vb[o + 12:o + 15])
                UV = struct.unpack_from("<2e", mdl.vb, o + lmo)
                V[k] = (P, N, UV)
            tris = by_lm.setdefault(lm, [])
            for t in range(0, len(idx) - 2, 3):
                A, B, C = V[idx[t]], V[idx[t + 1]], V[idx[t + 2]]
                tris.append(((A[0], B[0], C[0]), (A[1], B[1], C[1]), (A[2], B[2], C[2])))
    for lm, tris in sorted(by_lm.items()):
        info = BAKE_INFO[lm]
        src = open(info["src"], "rb").read()
        b, c = struct.unpack_from("<II", src, 8)
        size = ((b >> 17) & 0x1FFF, c & 0x1FFF)
        key = info["key"] + "|pl:" + tag
        if cache.get(info["dst"]) == key and os.path.exists(info["dst"]):
            man["point_lights_baked"]["lightmaps"][lm] = "cached"
            continue
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            sys.exit("work\\STOP present: stopped before the point-light pass of %s (re-run to resume)" % lm)
        if occl:   # Map: shadows for the lights in occl (indices into lights, before lights_for's drop)
            import lp1_lightocc
            keep = lights_for(lm)
            idx = [lights.index(L) for L in keep]
            add = lp1_lightocc.point_light_adds(size, tris, keep, occ_tris, falloff=POINT_LIGHT_FALLOFF,
                                                occlude={j for j, i in enumerate(idx) if i in occl},
                                                cubes=occ_cubes.setdefault(tuple(idx), {}))
        else:
            add = point_light_adds(size, tris, lights_for(lm))
        if not add:
            continue
        om = decode_grey(open(info["omp"], "rb").read()) if info["omp"] else None
        write_baked(info["dst"], src, info["scale"], om, info["blend"], add=add)
        cache[info["dst"]] = key
        save_cache(cache_p, cache)
        man["point_lights_baked"]["lightmaps"][lm] = len(add)
        print("point lights baked into", lm, len(add), "texels")


def bake_all(arc1, root, textures, a, man):
    """Bake LP1's HDR lightmaps (rgb * alpha * range) into LP2-style DXT1 lightmaps; cached per file and settings.
    Job 06 (Lumen): with --om (default) the paired _OM occlusion is multiplied in before the clamp; with
    --lm-headroom the bake is halved (the material's lightmap scale is doubled in lp1_mod instead).
    Returns {LP1 lightmap path: baked path}."""
    lp1_tex = {"lpc\\" + e.name: e.data for e in arc1.entries if e.type == mtlib.lp1_type_id("rTexture")}
    pairs = lightmap_om_pairs(arc1) if a.om else {}
    cache_p = os.path.join(mtlib.WORK, "scratch", "lp1port-B", "bake_cache.json")
    os.makedirs(os.path.dirname(cache_p), exist_ok=True)  # lead 2026-12-04: see above
    cache = json.load(open(cache_p)) if os.path.exists(cache_p) else {}
    baked = {}
    for t in textures:
        if "_LM" not in t.upper() or t not in lp1_tex or t in baked:
            continue
        src = os.path.join(root, t + ".tex")
        dst_rel = t + "_lpcbake"
        dst = os.path.join(root, dst_rel + ".tex")
        om, blend = pairs.get(t, (None, None))
        omp = os.path.join(root, om + ".tex") if om else None
        if omp and not os.path.exists(omp):
            om = omp = None
        scale = lp1_tex_scale(lp1_tex[t]) * a.lm_gain * (0.5 if a.lm_headroom else 1.0)
        key = "%s|%s|%s|%.4f|%s" % (dst, om, blend, scale, os.path.getmtime(src))
        cached = cache.get(dst) == key or (not a.no_point_lights and str(cache.get(dst, "")).startswith(key + "|pl:"))
        if not (os.path.exists(dst) and cached and lm7_fresh(dst)):
            if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
                sys.exit("work\\STOP present: stopped before baking %s (re-run to resume)" % t)
            print("baking", t, "scale %.3f" % scale, "OM %s blend %s" % (om.split("\\")[-1], blend) if om else "")
            write_baked(dst, open(src, "rb").read(), scale, decode_grey(open(omp, "rb").read()) if om else None, blend or 0.0)
            cache[dst] = key
            save_cache(cache_p, cache)
        if om:
            man.setdefault("om_baked", {})[t] = [om, blend]
        BAKE_INFO[dst_rel] = dict(src=src, dst=dst, scale=scale, omp=omp, blend=blend or 0.0, key=key, lp1=t)
        baked[t] = dst_rel
        man["files"].append(dst_rel + ".tex")
    return baked


# Hive3 2026-11-26 (s111 look): stages whose lightmaps are baked per LP1 material, with LP1's own lightmap term:
#   LM.rgb * LM.a * range * gXfLightMapScale (material +0x50) * lerp(1, OM, material +0x6C)   (lp1-look.md §1 / §3)
# instead of one bake per lightmap at a601's flat 1.2. s111's materials sharing s111_03_LM_HQ go from x0.8 (sac,
# chamber walls) to x3.0 / x3.5 (the boss chamber floor and the core glow), the cave is x0.74 / x0.82. The material's
# LP2 scale stays the template's (1.2, x the headroom below), so the stage keeps its overall level for the look fit.
# Headroom (off: LP1_MATERIAL_LM_HEADROOM_MAX 1.0): a variant whose p99.9 texel is above 1 can be baked divided by it
# (BC1 holds 0..1) with the material's +0x50 multiplied by it. Baking the scale into the texels also keeps low values'
# colour (s111's chamber lightmap is ~0.12 before x3.5: BC1 turned
# (255, 243, 222) x 0.12 grey). The _OM term only with --om / OM_STAGES, as for the shared bake: s111 A/B (25 views,
# fitted look, LP2m): without it mean |luma - LP1| 7.6, with it 9.2 (start tunnel darker, BC1 speckle in the chamber).
LP1_MATERIAL_LM_STAGES = set(os.environ.get("LPC_LP1MAT_STAGES", "s111,s223,s104,s102,s105,s106,s121,s123,s124").split(","))   # Lumen10 2026-12-02: s223-04 (start rooms, shutters) is 0.5 in LP1, the rest 1.0
                                            # (and one 0.8): a601's flat 1.2 made the start rooms 2x too bright vs the halls
# Lumen15 2026-12-03: s104's garage materials (praking1-4, s104-33: LP1 x1.35; tanks / lamps x1.5) were 2x too dark
# (r14 luma 28.7, LP1 38.9); the per-material bake fixes them (r14 39.1, r15 36 -> 50 (LP1 52)). s104's outdoor look
# (lp1_look lp1grade) was fitted on a601's flat 1.0, and LP1's outdoor scales below 1 (s104-25 x0.68, turara x0.82,
# 0.9s) made r12 / r42 darker than LP1 there: on s104 only materials with a scale above 1 get their own lightmap (the rest
# keep the shared bake the look was fitted on).
LP1_MATERIAL_LM_FLOOR = {"s104": 1.0}
# Headroom cap: A/B in LP2m (fitted look, 12 views): 1.0 -> mean |luma - LP1| 7.0, 2.5 -> 7.6, 5.0 -> 7.4; above 1 the
# chamber floor (0.12 x 3.5 = 0.42) is stored lower and BC1 paints green / purple blotches into it; the clipped core
# texels (x3.5 up to 4.9) didn't make LP1's glowing ceiling patch any brighter either (bloom / effects). So 1.0 = off.
LP1_MATERIAL_LM_HEADROOM_MAX = 1.0
# Look9 2026-12-23 (s104-VI28, the too bright sunlit snow): stages whose scenery takes LP1's own light: every material's
# scale = LP1's gXfLightMapScale, not a601's 1.2 (s104: 1.0 on 130 of 157 materials), and the baked light keeps its top.
# A bake holds 0..1, so LP1's light above 1 was cut (zimen_LM, the snow: 32 % of the texels, p99 1.53). Here the bake is
# divided by its own highest value and the material's scale multiplied by it (the shader multiplies the two before
# shadow and reflection, so nothing else changes). Goes with lp1_look.LP1_EXPOSURE (the exposure that belongs to it).
# LPC_LP1_OWN_LM="" = off (the shared bake at 1.2 and the per-material bakes above).
LP1_OWN_LM_STAGES = set(x for x in os.environ.get("LPC_LP1_OWN_LM", "s104,s102,s105,s106,s121,s123,s124").split(",") if x)
TEMPLATE_LM_SCALE = 1.2   # a601's, lp1_mod.TEMPLATES word 20..22
# The one place for this scale (agreed with Hive10 2026-12-23). Today s111's rock gets its level from lp1_scnshine.py (absolute
# words 20..22). When s111 joins the list above, lp1_scnshine must read these words (its word 19 depends on them) and no longer
# write them. Joining changes the light only: the exposure has its own list, lp1_look.LP1_OWN_LIGHT_LOOK.
# Stages whose own bake leaves LP1's _OM out of the light: s111 is 9.2 % off LP1 with it, 5.6 % without (Hive10, 20 views).
LP1_OWN_LM_NO_OM = {"s111"}


def _py_lm_peak(src, scale, om, blend, q=0.999):
    """q-quantile of rgb * a * scale * occ over the top mip of a converted LP1 lightmap (BC3 / BC1)"""
    a, b, c, fmt = struct.unpack_from("<IIII", src, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    bc1 = fmt != 32
    off = struct.unpack_from("<I", src, 0x14)[0]
    bs = 8 if bc1 else 16
    bw = max(1, (w + 3) // 4)
    vals = []
    for k in range(bw * max(1, (h + 3) // 4)):
        blk = (_dxt1_block if bc1 else _dxt5_block)(src[off + bs * k:off + bs * k + bs])
        bx, by = (k % bw) * 4, (k // bw) * 4
        for i, ((r, g, bb), al) in enumerate(blk):
            x, y = min(w - 1, bx + i % 4), min(h - 1, by + i // 4)
            occf = 1.0
            if om:
                ow, oh, og = om
                occf = 1.0 + blend * (og[min(oh - 1, y * oh // h) * ow + min(ow - 1, x * ow // w)] / 255.0 - 1.0)
            vals.append(max(r, g, bb) / 255.0 * (al if not bc1 else 255) / 255.0 * scale * occf)
    vals.sort()
    return vals[min(len(vals) - 1, int(q * len(vals)))]


def lp1_material_lightmaps(e, mdl, rep, root, a, man):
    """Hive3 2026-11-26: per-material lightmaps for LP1_MATERIAL_LM_STAGES (see above). Returns the new model bytes."""
    m1 = lp1_mod.lp1_geo.Lp1Model(e.data)
    mats1 = lp1_mod.lp1_materials(m1)
    f32 = lambda u: struct.unpack("<f", struct.pack("<I", u))[0]
    u32 = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
    cache_p = os.path.join(mtlib.WORK, "scratch", "lp1port-B", "bake_cache.json")
    os.makedirs(os.path.dirname(cache_p), exist_ok=True)
    cache = json.load(open(cache_p)) if os.path.exists(cache_p) else {}
    done, rows = {}, man.setdefault("lp1_material_lightmaps", {})
    own = a.stage.lower() in LP1_OWN_LM_STAGES
    for w2, mr in zip(mdl.materials, rep["materials"]):
        li = w2[3 + lp1_mod.SLOT_LM]
        t = mdl.textures[li - 1] if li else None
        if mr["kind"] == "unlit" or not t or t not in BAKE_INFO:
            continue
        info = BAKE_INFO[t]
        raw1 = mats1[mr["lp1"]]["raw"]
        names = [m1.textures[k - 1] if k else None for k in mats1[mr["lp1"]]["slots"]]
        s = f32(raw1[0x50 // 4])
        om = names[8] if len(names) > 8 and names[8] and "_OM" in names[8].upper() and a.om \
            and not (own and a.stage.lower() in LP1_OWN_LM_NO_OM) else None
        omp = os.path.join(root, "lpc", om + ".tex") if om else None
        if omp and not os.path.exists(omp):
            om = omp = None
        blend = f32(raw1[0x6C // 4]) if om else 0.0
        if not (0.01 < s < 50.0):
            s = 1.0
        if not own and s <= LP1_MATERIAL_LM_FLOOR.get(a.stage.lower(), -1.0):   # Lumen15 2026-12-03: keep the shared bake
            continue
        word = s / TEMPLATE_LM_SCALE if own else 1.0   # own: LP1's scale sits in the material, one bake serves them all
        key = (t, 0 if own else round(s, 4), om, round(blend, 4))
        if key not in done:
            src = open(info["src"], "rb").read()
            omg = decode_grey(open(omp, "rb").read()) if omp else None
            scale = info["scale"] * (1.0 if own else s)
            ck = "%s|%s|%s|%.4f|%.4f|%s|%g|lp1mat2" % (info["src"], om, os.path.getmtime(info["src"]), scale, blend,
                                                     os.path.getmtime(omp) if omp else 0, LP1_MATERIAL_LM_HEADROOM_MAX)
            if own:
                ck += "|own"
            dst_rel = "%s_m%s" % (t, hashlib.md5(ck.encode()).hexdigest()[:6])
            dst = os.path.join(root, dst_rel + ".tex")
            if cache.get(dst, {}).get("key") == ck and os.path.exists(dst) and lm7_fresh(dst):
                hr = cache[dst]["headroom"]
            else:
                if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
                    sys.exit("work\\STOP present: stopped before the per-material bake of %s (re-run to resume)" % t)
                hr = max(1.0, _lm_peak(src, scale, omg, blend, 1.0)) if own else \
                    min(LP1_MATERIAL_LM_HEADROOM_MAX, max(1.0, _lm_peak(src, scale, omg, blend)))
                write_baked(dst, src, scale / hr, omg, blend)
                cache[dst] = dict(key=ck, headroom=hr)
                save_cache(cache_p, cache)
                print("per-material lightmap", dst_rel, "LP1 scale %.3f OM %s blend %.2f headroom %.2f" % (s, om, blend, hr))
            done[key] = (dst_rel, hr)
            man["files"].append(dst_rel + ".tex")
        dst_rel, hr = done[key]
        if dst_rel not in mdl.textures:
            mdl.textures.append(dst_rel)
        w2[3 + lp1_mod.SLOT_LM] = mdl.textures.index(dst_rel) + 1
        for c in range(3):
            w2[20 + c] = u32(f32(w2[20 + c]) * hr * word)
        rows["%s#%d" % (e.name, mr["lp1"])] = dict(lightmap=dst_rel, lp1_scale=round(s, 3), om=om, blend=round(blend, 3),
                                                  headroom=round(hr, 3))
    # lightmaps no material uses any more stay listed (harmless); the model's texture table only gains entries
    mdl.tex_raw = None
    return mdl.encode()


# ------------------------------------------------------------------ numpy fast paths (FastConv 2026-12-04)
# The pure-Python pixel loops above stay as the reference (_py_*); with numpy (build_all needs it anyway) the names
# below run fastbc.py's versions, which give the same bytes (fastbc_check.py compares them). s413's scenery: 302 s ->
# see notes\shell.md "build_all". LPC_PURE_PYTHON=1 forces the reference code.
try:
    if os.environ.get("LPC_PURE_PYTHON") == "1":
        raise ImportError("LPC_PURE_PYTHON=1")
    import fastbc
except ImportError:
    fastbc = None


def _np_alpha_profile(lp2_tex):
    import lp1_tex
    h = lp1_tex.parse_lp2(lp2_tex)
    if h["format"] in (19, 20, 25, 26, 30, 41):
        return None
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    soft, opaque, tot = fastbc.alpha_profile_counts(lp2_tex, off, max(1, h["w"] // 4) * max(1, h["h"] // 4))
    return soft / tot, opaque / tot


def _np_alpha_am_tex(lp2_tex):
    import lp1_tex
    h = lp1_tex.parse_lp2(lp2_tex)
    w, hh = h["w"], h["h"]
    off = struct.unpack_from("<I", lp2_tex, 0x14)[0]
    body = fastbc.alpha_am_body(lp2_tex, off, max(1, w // 4) * max(1, hh // 4))
    hdr = b"TEX\0" + struct.pack("<I", 0x87 | (1 << 24))
    hdr += struct.pack("<I", 2 | (1 << 4) | (1 << 9) | (w << 17)) + struct.pack("<I", hh | (1 << 13)) + struct.pack("<I", 25)
    return hdr + struct.pack("<I", len(hdr) + 4) + bytes(body)


def _np_bgra_to_bc1(tex):
    a, b, c, fmt = struct.unpack_from("<IIII", tex, 4)
    mips, faces, w, h = (b >> 4) & 31, (b >> 9) & 0xFF, (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt == 39 and faces == 1 and (b & 15) == 2
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    levels = [fastbc.bgra_level_to_bc1(tex, offs[m], max(1, w >> m), max(1, h >> m)) for m in range(mips)]
    hdr = bytearray(tex[:0x14])
    struct.pack_into("<I", hdr, 0x10, 19)
    _bc1_min_size(hdr, b, c, w, h)
    start = 0x14 + 4 * mips
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def _np_point_light_adds(lm_size, tris, lights, dilate=2):
    """the same {texel: [r, g, b]} dict as _py_point_light_adds (insertion order aside, which nothing reads)"""
    import numpy as np
    av, am = fastbc.point_light_adds(lm_size, np.array([t[0] for t in tris], dtype=np.float64).reshape(-1, 3, 3),
                                     np.array([t[1] for t in tris], dtype=np.float64).reshape(-1, 3, 3),
                                     np.array([t[2] for t in tris], dtype=np.float64).reshape(-1, 3, 2),
                                     lights, POINT_LIGHT_FALLOFF, dilate)
    k = np.nonzero(am)[0]
    return dict(zip(k.tolist(), av[k].tolist()))


if fastbc is not None:
    decode_grey = fastbc.decode_grey
    bake_lightmap = fastbc.bake_lightmap
    max_alpha = fastbc.max_alpha
    _lm_peak = fastbc.lm_peak
    alpha_profile = _np_alpha_profile
    alpha_am_tex = _np_alpha_am_tex
    bgra_to_bc1 = _np_bgra_to_bc1
    point_light_adds = _np_point_light_adds
else:
    decode_grey, bake_lightmap, max_alpha, _lm_peak = _py_decode_grey, _py_bake_lightmap, _py_max_alpha, _py_lm_peak
    alpha_profile, alpha_am_tex, bgra_to_bc1 = _py_alpha_profile, _py_alpha_am_tex, _py_bgra_to_bc1
    point_light_adds = _py_point_light_adds


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s112")
    ap.add_argument("--area", default="aArea_1_08")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--keep-lp2", action="store_true")
    ap.add_argument("--raw-lightmaps", action="store_true", help="use LP1's lightmaps as converted (alpha ignored)")
    ap.add_argument("--cube-reflect", action="store_true",
                    help="keep the borrowed area's cube faces (environment reflection) for materials without an LP1 _CM")
    ap.add_argument("--lm-gain", type=float, default=1.0,
                    help="extra factor on baked lightmaps (1.0: LP1 range as is; baked averages then match LP2's)")
    ap.add_argument("--selftest", action="store_true", help="also round-trip every LP2 model / SDL of the area")
    # job 06 look fixes (Lumen, notes\lp1-look.md); each can be switched off
    # Chris's A/B (2026-11-01): the _OM bake turned s104's cliff nearly black, so it and LP1's material constants
    # (only tested together with it) are off by default
    ap.add_argument("--om", action="store_true",
                    help="multiply LP1's _OM occlusion (material slot 8) into the baked lightmaps (unproven: A/B too dark)")
    ap.add_argument("--lp1-consts", action="store_true",
                    help="LP1's per-material lightmap scale +0x50..+0x58 instead of a601's 1.2 (unproven)")
    ap.add_argument("--no-alpha-blend", dest="alpha_blend", action="store_false",
                    help="keep LP1's soft-alpha flag-0x100 materials alpha tested instead of blended")
    ap.add_argument("--keep-alt-states", action="store_true",
                    help="also place alternate-state models (s104 tenzyou_koware, the broken warehouse roof)")
    ap.add_argument("--no-ocean", dest="ocean", action="store_false",
                    help="leave out LP1's OceanWater sea plane (s104/s102/s105/s106/s131/s141)")
    ap.add_argument("--lm-headroom", action="store_true",
                    help="bake lightmaps at half scale and double the material's lightmap scale (needs LP2's +0x50 to "
                         "multiply the lightmap; off until an in-game A/B shows it)")
    ap.add_argument("--no-point-lights", action="store_true",
                    help="don't bake LP1's scenery point lights into the lightmaps (Horizon: LP2's scenery shader has none)")
    ap.add_argument("--no-backdrop", action="store_true",
                    help="leave out the fog-coloured backdrop sphere (Horizon: fills the voids past LP1's domes/edges)")
    ap.add_argument("--raw-hq-sky", action="store_true",
                    help="keep LP1 _HQ sky textures as plain colour maps (s621/s622: green) instead of baking rgb*a")
    ap.add_argument("--both-lods", action="store_true",
                    help="draw LP1's near and far LOD meshes together for every model (before 2026-11-03), "
                         "ignoring LP1_LOD_MODELS")
    ap.add_argument("--flat-ocean", action="store_true", help="old flat lightmap sea plane even for OCEAN_LOOK_STAGES")
    ap.add_argument("--no-lodcull", action="store_true", help="keep LP1 far-LOD triangles for LODCULL_STAGES (Drift2)")
    ap.add_argument("--no-deepsnow", action="store_true", help="don't lower the deep-snow drifts for DEEPSNOW_STAGES (Drift2)")
    ap.add_argument("--drop-point-light", type=int, action="append", help="index of an LP1 point light not to bake (A/B)")
    ap.add_argument("--occlude-point-light", type=int, action="append",
                    help="index of an LP1 point light to bake with shadows (Map 2026-11-25, lp1_lightocc; A/B)")
    ap.add_argument("--point-light-falloff", type=float, default=None, help="A/B: POINT_LIGHT_FALLOFF for this run (default 2.0)")
    ap.add_argument("--no-mirror-floors", dest="mirror_floors", action="store_false",
                    help="leave LP1's mirror floors matte (MIRROR_FLOOR_STAGES; Gloss 2026-11-24)")
    ap.add_argument("--no-om", action="store_true", help="don't bake _OM for OM_STAGES (Lumen2 2026-11-03)")
    ap.add_argument("--no-lp1-material-lm", action="store_true",
                    help="LP1_MATERIAL_LM_STAGES: one bake per lightmap at a601's scale, as before (Hive3 2026-11-26)")
    ap.add_argument("--point-lights", action="store_true",
                    help="bake LP1's scenery point lights even for NO_POINT_LIGHT_STAGES (Lumen2 2026-11-03)")
    a = ap.parse_args()
    if a.stage in NO_POINT_LIGHT_STAGES and not a.point_lights:   # Lumen2 2026-11-03
        a.no_point_lights = True
    global POINT_LIGHT_FALLOFF   # Lumen4 2026-11-24 (WP-L): per stage / A/B
    if a.point_light_falloff is not None:
        POINT_LIGHT_FALLOFF = a.point_light_falloff
    else:   # (also when main() runs for several stages in one process: convert_all)
        POINT_LIGHT_FALLOFF = POINT_LIGHT_FALLOFF_STAGES.get(a.stage, POINT_LIGHT_FALLOFF_DEFAULT)
    if a.stage in OM_STAGES and not a.no_om:   # Lumen2 2026-11-03
        a.om = True

    arc1 = mtlib.Arc(os.path.join(SRC1, a.stage + ".arc"))
    scr2 = mtlib.Arc(os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.area + "_scr.arc"))
    man = dict(stage=a.stage, area=a.area, files=[], redirects={}, models=[])
    root = os.path.dirname(a.out)                                            # ...\nativePC

    if a.selftest:
        ok = lp1_mod.selftest([os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.area + "_scr.arc")])
        for e in scr2.entries:
            if e.type == mtlib.type_id("rScheduler"):
                print("SDL round-trip", e.name, "identical" if sdl_selftest(e.data) else "DIFFERS")
        man["selftest_models_identical"] = ok

    # 0. textures (job 06: the stage's own; job 05 relied on build_stage.py)
    convert_textures(arc1, root, man)

    # 1. models: what LP1 shows as scenery (rScrList mType 1, the scr schedulers' uModelSky and uModel)
    by_name = {e.name.lower(): e for e in arc1.entries if e.type == mtlib.lp1_type_id("rModel")}
    static, sky, anim = lp1_scenery(arc1, a.stage)
    wanted = [n for n in static + ([sky] if sky else []) + anim if n.lower() in by_name]
    # job 06 (s104's hanging beams): LP1 lists the broken version of a model next to the intact one (tenzyou /
    # tenzyou_koware, the warehouse roof) and swaps them on a mission event we don't run; the start state is intact
    # Horizon (2026-11-02): models a scenery rule switches (SCR_RULES) are always kept; the DLL shows the right one
    ruled = {m.lower() for case in SCR_RULES.get(a.stage.lower(), []) for m in case[-1]}
    if not a.keep_alt_states:
        alt = [n for n in wanted if n.lower().endswith(ALT_STATE_SUFFIXES)
               and any(n.lower() == o.lower() + sfx for o in wanted for sfx in ALT_STATE_SUFFIXES)
               and n.split("\\")[-1].lower() not in ruled]
        wanted = [n for n in wanted if n not in alt]
        man["alternate_states_left_out"] = alt
    man["lp1_scenery"] = dict(static=static, sky=sky, animated_placed_static=anim,
                              missing=[n for n in static + ([sky] if sky else []) + anim if n.lower() not in by_name])
    main_m = by_name[wanted[0].lower()]
    stage_dir = "lpc\\" + main_m.name.rsplit("\\", 1)[0]                    # lpc\scr\stage1\s112
    flat_nm, black_mm, black_cm = stage_dir + "\\lpc_flat_NM", stage_dir + "\\lpc_black_MM", stage_dir + "\\lpc_area_CM"
    write(os.path.join(root, flat_nm + ".tex"), flat_normal_tex())
    write(os.path.join(root, black_mm + ".tex"), black_mask_tex())
    cube, cube_src = area_cube_tex(scr2)
    if not a.cube_reflect:
        cube = noreflect_cube_tex(cube)
        cube_src = (cube_src or "") + " (faces black, SH kept: no environment reflection, as LP1 without _CM)"
    write(os.path.join(root, black_cm + ".tex"), cube)
    env_cm = None
    if a.stage.lower() in LP1_ENV_CUBE_STAGES:   # Lumen20 2026-12-08: LP1's default env cube (see LP1_ENV_CUBE_STAGES)
        env_cm = stage_dir + "\\lpc_lp1env_CM"
        write(os.path.join(root, env_cm + ".tex"), flat_cube_tex(area_cube_tex(scr2)[0], LP1_ENV_CUBE_RGB))
        man["files"].append(env_cm + ".tex")
    # A/B (job 06): the borrowed area's cube as it is, for redirect_env_full_cubereflect_<stage>.txt (env_mod.py)
    write(os.path.join(root, black_cm + "_reflect.tex"), area_cube_tex(scr2)[0])
    man["cube"] = black_cm
    man["files"].append(black_cm + "_reflect.tex")
    man["neutral_cube_from"] = cube_src
    man["files"] += [flat_nm + ".tex", black_mm + ".tex", black_cm + ".tex"]
    all_tex, model_paths, sky_path, scenery_sky = [], [], None, []
    # job 06 (s104's warehouse roof): soft-alpha base maps of LP1 flag-0x100 materials -> blended layer with an AM
    # made from the alpha; lit materials without a lightmap get a white one (LP1's NullWhite)
    soft_alpha = {}
    white_lm = stage_dir + "\\lpc_white_LM"
    write(os.path.join(root, white_lm + ".tex"), tex_solid(19, 1, struct.pack("<HHI", 0xFFFF, 0xFFFF, 0)))
    man["files"].append(white_lm + ".tex")
    if a.alpha_blend:
        for wn in wanted:
            m1 = lp1_mod.lp1_geo.Lp1Model(by_name[wn.lower()].data)
            for mt in lp1_mod.lp1_materials(m1):
                bm = m1.textures[mt["slots"][0] - 1] if mt["flags"] & 0x100 and mt["slots"][0] else None
                if not bm or bm in soft_alpha:
                    continue
                src = os.path.join(root, "lpc", bm + ".tex")
                prof = alpha_profile(open(src, "rb").read()) if os.path.exists(src) else None
                if prof and prof[0] > 0.3:
                    am = "lpc\\" + bm + "_lpcalpha_AM"
                    write(os.path.join(root, am + ".tex"), alpha_am_tex(open(src, "rb").read()))
                    man["files"].append(am + ".tex")
                    soft_alpha[bm] = am
        man["soft_alpha"] = soft_alpha
    for wn in wanted:
        e = by_name[wn.lower()]
        path = "lpc\\" + e.name
        data, rep = lp1_mod.convert(e.data, "lpc\\", flat_nm=flat_nm, black_mm=black_mm, black_cm=black_cm,
                                    lp1_consts=a.lp1_consts, lm_scale_mult=2.0 if a.lm_headroom else 1.0,
                                    soft_alpha=soft_alpha, white_lm=white_lm, lm_gain_by_tex=LAMP_LM_GAIN.get(a.stage.lower()),
                                    lp1_lod=("near" if not a.both_lods and e.name.lower() in LP1_NEAR_ONLY_MODELS else
                                             (not a.both_lods and e.name.lower() in LP1_LOD_MODELS) or None))
        mdl = lp1_mod.Lp2Model(data)
        if not a.raw_lightmaps:
            baked = bake_all(arc1, root, mdl.textures, a, man)
            mdl.textures = [baked.get(t, t) for t in mdl.textures]
            mdl.tex_raw = None
            data = mdl.encode()
            if a.stage.lower() in LP1_MATERIAL_LM_STAGES and not a.no_lp1_material_lm:   # Hive3 2026-11-26
                data = lp1_material_lightmaps(e, mdl, rep, root, a, man)
                mdl = lp1_mod.Lp2Model(data)
        if a.stage.lower() in MIRROR_FLOOR_STAGES and a.mirror_floors:   # Gloss 2026-11-24 (s223-VI03)
            mats1 = lp1_mod.lp1_materials(lp1_mod.lp1_geo.Lp1Model(e.data))
            for mr in rep["materials"]:
                mr["lp1_raw"] = mats1[mr["lp1"]]["raw"]
            mf = mirror_floor_materials(mdl, rep, a.stage.lower(), root)
            for mr in rep["materials"]:
                mr.pop("lp1_raw", None)
            if mf:
                mdl.tex_raw = None
                data = mdl.encode()
                man.setdefault("mirror_floors", {})[e.name] = [dict(material=i, lp1_target=rt, cube=c)
                                                               for i, rt, c in mf]
        st_l = a.stage.lower()
        if st_l in LP1_FRESNEL_STAGES or st_l in LP1_ENV_CUBE_STAGES:   # Lumen20 2026-12-08 (see LP1_ENV_CUBE_STAGES)
            fr = []
            if st_l in LP1_FRESNEL_STAGES:
                fr += lp1_fresnel_materials(mdl, e.data, LP1_FRESNEL_POWER or None)
            if st_l in LP1_ENV_CUBE_STAGES:
                fr += lp1_fresnel_materials(mdl, e.data, None, env_cube=env_cm, env_gain=LP1_ENV_CUBE_STAGES[st_l],
                                            black_cm=black_cm)
            if fr:
                mdl.tex_raw = None
                data = mdl.encode()
                man.setdefault("lp1_fresnel", {})[e.name] = fr
        # LP2's texture loader treats a path containing "_BM" as a colour map (format 19 -> its colour twin 20).
        # LP1 sky textures are named after the model (s211sky): give the sky material's base map a "_BM" copy.
        if sky and e.name.lower() == sky.lower() and SKY_BASEMAP.get(a.stage.lower()):
            bm = "lpc\\" + SKY_BASEMAP[a.stage.lower()]
            for w in mdl.materials:              # the sky material's base map -> the scheduler's mpBaseMap
                if w[3]:
                    mdl.textures[w[3] - 1] = bm
            mdl.tex_raw = None
            data = mdl.encode()
            man["sky_basemap"] = bm
        if any(x["kind"] == "unlit" for x in rep["materials"]) and not a.raw_hq_sky:
            # Horizon (2026-11-02): LP1 "_HQ" colour maps (s621/s622's sky s621_BM_HQ-28 = s622_BM_HQ-17) are HDR
            # like LP1's lightmaps: hue in rgb (max channel ~255), intensity in alpha, header scale 0.439. Read as a
            # plain colour map the rgb alone is a saturated green-cyan (s621's green sky, s622's bright green band).
            # Baked to BC1 as rgb * alpha / max(alpha): LP1's shape and hue, brightest texel at full range (LP1's
            # absolute sky brightness after its own tone mapping is not known; the 0.439 scale alone made it dim).
            hq = {}
            for w, mr in zip(mdl.materials, rep["materials"]):
                # sky (unlit) materials only: lit materials with _HQ base maps (s201/s202 s202_BM_HQ-*) are left as
                # they were until LP1's base-map scale for them is checked (rgb*a*0.439 vs normalised differ 2.3x)
                t = mdl.textures[w[3] - 1] if w[3] and mr["kind"] == "unlit" else None
                if t and "_HQ" in t.upper() and "_LM" not in t.upper() and t not in hq:
                    src = os.path.join(root, t + ".tex")
                    raw = open(src, "rb").read() if os.path.exists(src) else b""
                    if raw and struct.unpack_from("<I", raw, 0x10)[0] in (23, 32):
                        amax = max_alpha(raw)
                        dst = t + "_lpchdr"
                        # bake_lightmap reads format 32 as BC3; 23 (BC3 colour) has the same block layout
                        bc3 = raw[:0x10] + struct.pack("<I", 32) + raw[0x14:]
                        write(os.path.join(root, dst + ".tex"), bake_lightmap(bc3, 255.0 / max(1, amax)))
                        hq[t] = dst
                        man["files"].append(dst + ".tex")
                        man.setdefault("hq_sky_baked", {})[t] = dict(to=dst, alpha_max=amax)
            if hq:
                mdl.textures = [hq.get(t, t) for t in mdl.textures]
                mdl.tex_raw = None
                data = mdl.encode()
        if LIT_HQ_BASEMAPS:
            # Tex 2026-11-08 (visual review P1: s106's broken concrete wall / rubble drawn as a flat pinkish-white slab,
            # LP1: dark frosty concrete). LP1 "_HQ" base maps of lit materials are HDR like its lightmaps: rgb near
            # white, the picture in alpha (s106_BM-009_HQ_: rgb mean 240-252, alpha 57-180), header scale 1.0 (0.84 /
            # 0.85 / 0.87 on a few s20x / s61x ones). Read as a plain colour map only the white rgb was left. Baked to
            # BC1 as rgb * alpha * scale, the same decode as LP1's lightmaps. Used in s105 s106 s201 s202 s204 s402
            # s413 s601 s611 s612 (survey 2026-11-08); unlit sky maps keep Horizon's normalised bake above.
            lit_hq = {}
            lp1_texs = None
            for w, mr in zip(mdl.materials, rep["materials"]):
                t = mdl.textures[w[3] - 1] if w[3] and mr["kind"] != "unlit" else None
                if not t or "_HQ" not in t.upper() or "_LM" in t.upper() or t in lit_hq or t.endswith("_lpchdr"):
                    continue
                src = os.path.join(root, t + ".tex")
                raw = open(src, "rb").read() if os.path.exists(src) else b""
                if not raw or struct.unpack_from("<I", raw, 0x10)[0] not in (23, 32):
                    continue
                if lp1_texs is None:
                    lp1_texs = {"lpc\\" + x.name.lower(): x.data for x in arc1.entries
                                if x.type == mtlib.lp1_type_id("rTexture")}
                d1 = lp1_texs.get(t.lower())
                sc = lp1_tex_scale(d1) if d1 else 1.0
                dst = t + "_lpcalb"
                bc3 = raw[:0x10] + struct.pack("<I", 32) + raw[0x14:]
                write(os.path.join(root, dst + ".tex"), bake_lightmap(bc3, sc))
                lit_hq[t] = dst
                man["files"].append(dst + ".tex")
                man.setdefault("hq_base_baked", {})[t] = dict(to=dst, scale=round(sc, 4))
            if lit_hq:
                mdl.textures = [lit_hq.get(t, t) for t in mdl.textures]
                mdl.tex_raw = None
                data = mdl.encode()
        if any(x["kind"] == "unlit" for x in rep["materials"]):
            ren = {}
            for w in mdl.materials:
                t = mdl.textures[w[3] - 1] if w[3] else None
                if t and "_BM" not in t.upper() and t not in ren:
                    src = os.path.join(root, t + ".tex")
                    if os.path.exists(src):
                        write(os.path.join(root, t + "_BM.tex"), open(src, "rb").read())
                        ren[t] = t + "_BM"
                        man["files"].append(t + "_BM.tex")
            if ren:
                mdl.textures = [ren.get(t, t) for t in mdl.textures]
                mdl.tex_raw = None
                data = mdl.encode()
        rep["textures"] = list(mdl.textures)
        chk = lp1_mod.Lp2Model(data)
        assert chk.encode() == data and not chk.check(), chk.check()
        write(os.path.join(root, path + ".mod"), data)
        man["files"].append(path + ".mod")
        kinds = {x["kind"] for x in rep["materials"]}
        if sky and e.name.lower() == sky.lower():
            sky_path = path
        model_paths.append(path)
        if sky_extent(mdl) >= lp1_mod.SKY_EXTENT:
            scenery_sky.append(path)
        all_tex += [t for t in rep["textures"] if t not in all_tex]
        man["models"].append(dict(lp1=e.name, lp2=path, totals=rep["totals"], dropped=dict(rep["dropped"]),
                                  warnings=rep["warnings"], materials=rep["materials"], meshes=rep["meshes"]))
        print("model", path, rep["totals"], "| dropped", dict(rep["dropped"]), "| kinds", sorted(kinds))
    # Room1 2026-12-23 (s411, s621: no scenery at all): one texture in a format LP2 can't use hides the whole mesh
    import lp1_scenery_formats
    rd = lambda p: open(os.path.join(root, p), "rb").read() if os.path.exists(os.path.join(root, p)) else None
    fx = lp1_scenery_formats.fix([rd(p + ".mod") for p in model_paths], rd, lambda p, d: write(os.path.join(root, p), d))
    if fx:
        man["texture_formats_fixed"] = fx
        print("texture formats fixed:", len(fx))
    if not a.no_point_lights and not a.raw_lightmaps:
        bake_point_lights(a, root, [p for p in model_paths if p != sky_path], man)
    missing = [t for t in all_tex if not os.path.exists(os.path.join(root, t + ".tex"))]
    man["missing_textures"] = missing

    # 1b. LP1's OceanWater (job 06, s104's "pit"): a flat sea plane from the pack's env scheduler, as one more model
    sea_map = None
    if a.ocean:
        import env_mod
        oc = env_mod.lp1_ocean(a.stage)
        if oc:
            ocean_bm, ocean_lm = stage_dir + "\\lpc_ocean_BM", stage_dir + "\\lpc_white_LM"
            write(os.path.join(root, ocean_bm + ".tex"), fog_sky_tex(oc["colour"]))
            write(os.path.join(root, ocean_lm + ".tex"), tex_solid(19, 1, struct.pack("<HHI", 0xFFFF, 0xFFFF, 0)))
            path = stage_dir + "\\lpc_ocean"
            # s141's is 80 million units wide: clip it (job 06: +-500k)
            # Horizon: clip at +-2.5 M (inside the 3 M backdrop) instead of +-500k, so the sea's edge sits at the
            # horizon instead of a visible straight line under it (s141)
            cl = lambda v: max(-2500000.0, min(2500000.0, v))
            if a.stage in OCEAN_LOOK_STAGES and oc.get("normal") and not a.flat_ocean:
                # Lumen2 2026-11-04 (Chris: "missing the frozen lake in Mission 1"): the lightmap plane below draws black
                # in game (s104's dark band; even a red base map stayed black, cause not traced). LP1's sea is bright:
                # its OceanWater shader is mostly a fresnel reflection of the sky (reflection colour x amount x HDR,
                # s104 0.67-0.73 x 0.3 x 5) over the wave normal map. So the plane goes on the unlit template with a
                # base map shaded from LP1's own wave normal map (lp1_ocean_tex), repeated as LP1's mTextureScale.
                # Matched to real LP1 at s104 sea views (work\scratch\lumen2\seatest.sh, seareg.py): bright end
                # OCEAN_BRIGHT x LP1's reflection colour, dark end 0.4 x that, contrast 1 (x amount x HDR / 1.5).
                import lp1_ocean_tex
                pk = mtlib.Arc(os.path.join(SRC1, oc["pack"]))
                wv = next(x.data for x in pk.entries if x.name == oc["normal"] and x.type == mtlib.lp1_type_id("rTexture"))
                k = OCEAN_BRIGHT * oc["amounts"][1] * oc["amounts"][2] / 1.5
                if a.stage in OCEAN_LP1_STAGES and os.environ.get("LP1_OCEAN_OLD") != "1":   # Lumen6 2026-11-26
                    k = OCEAN_LP1_BRIGHT
                    write(os.path.join(root, ocean_bm + ".tex"), lp1_ocean_tex.ocean_lp1_tex(
                        wv, [c * k * 0.45 for c in oc["reflection"]], oc["reflection"], k))
                    # Look7 2026-12-22: LP1's own water maths per pixel (lp1_sea.cpp) from these two files
                    sea_dir = "lpc\\%s\\env\\" % a.stage
                    for nm, data in zip(("sea.txt", "sea_waves.bin"), lp1_ocean_tex.sea_files(wv, oc)):
                        write(os.path.join(root, sea_dir + nm), data)
                        man["files"].append(sea_dir + nm)
                    if oc["pack"].lower().startswith("m20_"):   # Look9 2026-12-24: the town mirrored in Mission 2's water
                        sea_map = (sea_dir + "sea_map.bin", oc["y"])    # baked last, from the finished models
                        man["files"].append(sea_map[0])
                else:
                    write(os.path.join(root, ocean_bm + ".tex"), lp1_ocean_tex.ocean_base_tex(
                        wv, [c * 0.4 * k for c in oc["reflection"]], oc["reflection"], k, 1.0))
                sx = (cl(oc["x1"]) - cl(oc["x0"])) / (oc["x1"] - oc["x0"])
                sz = (cl(oc["z1"]) - cl(oc["z0"])) / (oc["z1"] - oc["z0"])
                data = lp1_mod.make_plane_model(cl(oc["x0"]), cl(oc["z0"]), cl(oc["x1"]), cl(oc["z1"]), oc["y"], ocean_bm,
                                                flat_nm, black_mm, ocean_lm, black_cm, unlit=True,
                                                uv_tiles=(oc["tex_scale"][0] * sx, oc["tex_scale"][1] * sz))
                man["ocean_look"] = dict(unlit=True, normal=oc["normal"], bright=k)
            else:
                data = lp1_mod.make_plane_model(cl(oc["x0"]), cl(oc["z0"]), cl(oc["x1"]), cl(oc["z1"]), oc["y"], ocean_bm,
                                                flat_nm, black_mm, ocean_lm, black_cm)
            chk = lp1_mod.Lp2Model(data)
            assert chk.encode() == data and not chk.check(), chk.check()
            write(os.path.join(root, path + ".mod"), data)
            man["files"] += [path + ".mod", ocean_bm + ".tex", ocean_lm + ".tex"]
            model_paths.append(path)
            all_tex += [t for t in (ocean_bm, ocean_lm) if t not in all_tex]
            man["ocean"] = oc
            print("ocean", path, oc)

    # 1c. Horizon (2026-11-02, edges and voids): a closed sphere in LP1's fog colour behind everything (sky pass,
    # radius 30 km, inside LP2's 40 km far plane). LP1's sky domes are open hemispheres placed in the world, not around
    # the camera; above their rim, past the edge of the backdrop models, or outside LP2's 349k domes (stages far from
    # the origin) LP2 showed its black clear colour where LP1 shows its own (sCamera::Viewport mClearColor).
    # Lumen9 2026-11-29: VOID_BLACK_STAGES get neither the backdrop nor LP2's domes (below): LP2's material fog paints
    # any sky-pass geometry in the fog colour (s223 density 0.92: a black-textured backdrop still came out teal), and
    # LP2 clears to black, as LP1 does.
    void_black = a.stage.lower() in VOID_BLACK_STAGES
    if void_black:
        man["void"] = "black (VOID_BLACK_STAGES): no backdrop, no LP2 sky domes; LP2's black clear colour shows"
    if not a.no_backdrop and not void_black:
        import env_mod
        fc = env_mod.lp1_env(a.stage)["fog"]["color"]
        # colour: with an LP1 sky, the mean colour along the sky dome's lowest rim (the void then continues the
        # horizon instead of cutting it with a band); without one, LP1's fog colour (LP2's fog-coloured domes);
        # with LP1's fog off (density 0: s601-s603, s611), near-black instead of a meaningless fog colour (s611's
        # pale 0.81/0.87/0.73 drew the white block seen through the hangar's gaps).
        rims = [r for sp in ([sky_path] if sky_path else []) + scenery_sky
                for r in sky_rim_colours(root, lp1_mod.Lp2Model(open(os.path.join(root, sp + ".mod"), "rb").read()))]
        # the dome whose rim borders the void: among the big ones (>= 1 km wide), the rim nearest the stage's start
        # height (s204: the sunset band, not the high cloud cap or the cloud sea far below)
        wm0 = os.path.join(a.out, a.stage, "manifest.json")
        y_start = json.load(open(wm0)).get("lp1_start", {}).get("pos", [0, 0, 0])[1] if os.path.exists(wm0) else 0.0
        big = [r for r in rims if r[1] >= 100000.0] or rims
        rim = min(big, key=lambda r: abs(r[0] - y_start))[2] if big else None
        if rim and max(rim) < 40:
            # a near-black rim keeps only its brightness (s622: the HQ sky's dark rim is green-tinted, (0, 21, 0))
            l = round(0.299 * rim[0] + 0.587 * rim[1] + 0.114 * rim[2])
            rim = (l, l, l)
        bd_bm = stage_dir + "\\lpc_backdrop_BM"
        # below the horizon it blends into LP1's fog colour (when LP1's fog is on), so voids under the horizon read
        # as distant haze
        fog_b = srgb_bytes(fc) if fc[3] > 0 else srgb_bytes(NO_FOG_COLOUR)
        if not (sky_path or scenery_sky):             # no LP1 sky: LP1's void (Tex 2026-11-08, void_colour)
            fog_b = srgb_bytes(void_colour(fc, a.stage))
        top = rim or fog_b
        if rim and fc[3] > 0 and max(fog_b) < 24:
            # black LP1 fog (s141) under a lit sky: a black lower half reads as a hole; use the rim colour, darker
            fog_b = tuple(round(c * 0.6) for c in rim)
            below_how = "LP1 fog is black: rim colour x0.6"
        else:
            below_how = "fog colour" if fc[3] > 0 else "no LP1 fog: near-black"
        bd_tex = backdrop_tex(top, fog_b)
        bd_how = "top %s (%s), below the horizon %s (%s)" % (top, "LP1 sky rim" if rim else "fog colour" if fc[3] > 0 else
                                                             "no LP1 fog: near-black", fog_b, below_how)
        write(os.path.join(root, bd_bm + ".tex"), bd_tex)
        wm = os.path.join(a.out, a.stage, "manifest.json")
        centre = (0.0, 0.0, 0.0)
        if os.path.exists(wm):
            centre = tuple(float(x) for x in json.load(open(wm)).get("lp1_start", {}).get("pos", centre))
        path = stage_dir + "\\lpc_backdrop"
        data = lp1_mod.make_backdrop_model(centre, lp1_mod.BACKDROP_RADIUS, bd_bm)
        chk = lp1_mod.Lp2Model(data)
        assert chk.encode() == data and not chk.check(), chk.check()
        write(os.path.join(root, path + ".mod"), data)
        man["files"] += [path + ".mod", bd_bm + ".tex"]
        model_paths.append(path)
        all_tex += [bd_bm] if bd_bm not in all_tex else []
        man["backdrop"] = dict(model=path, texture=bd_bm, centre=centre, radius=lp1_mod.BACKDROP_RADIUS, fog_colour=fc,
                               colour=bd_how)
        print("backdrop", path, centre, bd_how)

    # 2. Scr scheduler
    tpl = next(e for e in scr2.entries if e.type == mtlib.type_id("rScheduler")
               and e.name.lower() == ("tool\\scheduler\\scr\\%s_scr_windows" % a.area).lower())
    # Sky (job 06, s102's zenith): an LP1 uModelSky takes the first LP2 dome's place (as before); an LP1 sky dome
    # inside a scenery model (now unlit) makes LP2's domes redundant, so they go; with no LP1 sky at all, LP2's
    # domes stay but their two textures are redirected to one plain texture in LP1's fog colour (a601_01's pole cap
    # drew the dark disc and wedge at the zenith; 1-08's own dense fog normally hides it).
    sky_mode = "lp1_sky_model" if sky_path else "lp1_sky_in_scenery" if scenery_sky else "fog_dome"
    keep_names = ("\0",) if (sky_mode == "lp1_sky_in_scenery" or void_black) else ("_01", "_04")   # Lumen9: + void_black
    sdl, info = patch_scr(tpl.data, model_paths[0], a.keep_lp2, keep_names=keep_names, sky_path=sky_path,
                          extra_models=[mp for mp in model_paths[1:] if mp != sky_path])
    sky_lines = []
    if sky_mode == "fog_dome" and not a.keep_lp2:
        import env_mod
        fc = env_mod.lp1_env(a.stage)["fog"]["color"]
        fog_tex = stage_dir + "\\lpc_fogsky_BM"
        # Horizon: LP1 fog off (density 0) -> near-black, not the unused fog colour (s611's white block)
        write(os.path.join(root, fog_tex + ".tex"), fog_sky_tex(void_colour(fc, a.stage)))   # Tex 2026-11-08 (Lumen9: + stage)
        man["files"].append(fog_tex + ".tex")
        for o in info:
            if o["now"] and o["lp2"] and o["now"] == o["lp2"]:
                for t in lp2_model_textures(scr2, o["lp2"]):
                    sky_lines.append("rTexture\t%s\t%s" % (t, fog_tex))
        man["fog_sky"] = dict(texture=fog_tex, lp1_fog_colour=fc, replaced=[l.split("\t")[1] for l in sky_lines])
    man["sky_mode"] = dict(mode=sky_mode, uModelSky=sky_path, in_scenery=scenery_sky)
    sdl_path = "lpc\\%s\\Scr_%s_windows" % (a.stage, a.area)
    write(os.path.join(root, sdl_path + ".sdl"), sdl)
    man["files"].append(sdl_path + ".sdl")
    man["scheduler"] = dict(template=tpl.name, objects=info)
    s = Sdl(sdl)  # parse back
    man["scheduler"]["check"] = [(n, s.resref(s.recs[f[0]])[1]) for _, n, f in s.objects()]

    # 3. redirect tables (s112 keeps its job-05 names; other stages get _<stage>)
    lp2_models = [o["lp2"] for o in info if o["lp2"]]
    hdr = ["# LPC resource redirects (track B, jobs 05/06): LP1 %s scenery in %s. class<TAB>LP2 path<TAB>new path." % (a.stage, a.area),
           "# Generated by work\\lp1-port\\stage_mod.py. Identity lines (same path twice) force a load from the loose file:",
           "# the model asks for its textures cache-only (getResource flag 0x80); the DLL turns redirected requests into",
           "# file loads ((flags & ~0x80) | 0x01)."]
    common = ["rModel\t%s\t%s" % (p, p) for p in model_paths]
    common += ["rTexture\t%s\t%s" % (t, t) for t in all_tex]
    if sky_lines:
        common += ["# no LP1 sky: LP2's sky domes stay, both their textures -> one plain texture in LP1's fog colour"] + sky_lines
    # Only the area's own scheduler name is redirected, so nothing here fires in other areas. (The first build also
    # redirected the shared terrain model a601_00 itself; 1-14 uses the same a601 models through its own, byte-
    # identical scheduler, so that line would have put LP1's model into 1-14 as well. Removed 2026-10-30.)
    full = hdr + ["rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\t%s" % (a.area, sdl_path)] + common
    mini = hdr + ["# minimal: keep LP2's scheduler (all a601 models stay), swap only the main terrain model.",
                  "# WARNING: a601 models are shared with other areas (1-14); this line applies there too.",
                  "rModel\t%s\t%s" % (lp2_models[0], model_paths[0])] + common
    sfx = "" if a.stage == "s112" else "_" + a.stage
    write(os.path.join(a.out, "redirect_visible%s.txt" % sfx), ("\r\n".join(full) + "\r\n").encode())
    write(os.path.join(a.out, "redirect_visible_min%s.txt" % sfx), ("\r\n".join(mini) + "\r\n").encode())
    man["redirects"] = {"redirect_visible%s.txt" % sfx: len([l for l in full if not l.startswith("#")]),
                        "redirect_visible_min%s.txt" % sfx: len([l for l in mini if not l.startswith("#")])}
    man["scr_rules"] = write_scr_rules(os.path.join(a.out, a.stage, "scr_rules.txt"), a.stage, model_paths)
    # Look7 2026-12-22: the BC7 twins (see write_baked)
    lms = [f[:-4] for f in man["files"] if "_lpcbake" in f.lower() and f.lower().endswith(".tex")]
    man["lm7"] = write_lm7_table(a.out, a.stage, lms, root)
    man["files"] += [r + "_7.tex" for r in lms if os.path.exists(os.path.join(root, r + "_7.tex"))]
    write(os.path.join(a.out, a.stage, "manifest_mod.json"), json.dumps(man, indent=1).encode())
    print("textures converted", man["textures_converted"], "| missing", missing)
    print("scheduler", man["scheduler"]["check"])
    print("redirects", man["redirects"])
    # Drift2 2026-11-08: post-passes (they read the manifest written above)
    if a.stage.lower() in LODCULL_STAGES and not a.no_lodcull:
        import lp1_lodcull
        r = lp1_lodcull.cull_stage(a.stage, a.out)
        print("lodcull", {k: v for k, v in r.items() if k != "models"})
    if sea_map:   # after lodcull: the far set stands elsewhere
        read = lambda t: next((open(f, "rb").read() for f in [os.path.join(root, t + ".tex")] if os.path.exists(f)), None)
        write(os.path.join(root, sea_map[0]), lp1_ocean_tex.sea_map(
            [lp1_mod.Lp2Model(open(os.path.join(root, m["lp2"] + ".mod"), "rb").read()) for m in man["models"]], sea_map[1], read=read))
    import lp1_scnshine   # Hive10 2026-12-22 (s111-VI26): LP1's _SM shine and light level per material
    if a.stage.lower() in lp1_scnshine.SHINE_STAGES:
        r = lp1_scnshine.run(a.stage.lower(), a.out, a.out, log=lambda *x: None)
        print("rock shine", {k.split("\\")[-1]: len(v) for k, v in r.items()})
    if a.stage.lower() in DEEPSNOW_STAGES and not a.no_deepsnow:
        import lp1_deepsnow
        r = lp1_deepsnow.convert_stage(a.stage, a.out, force=True)
        print("deepsnow", {k: v for k, v in r.items() if k not in ("models", "hashes")})


if __name__ == "__main__":
    main()
