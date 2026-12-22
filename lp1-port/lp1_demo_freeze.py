"""LP1 freeze look for cut-scene actors (Cine8, 2026-11-26). Python 3 stdlib only. Used by lp1_demo.py build.

LP1: uPlanetActorModel.mFreezeSet (d22x01: hm41_GaleTrp_D 474..515, _C 485..515, the troopers the Green Eye's breath
freezes). uPlanetActorModel::vfunc_06 0x006A60E0 starts the freeze (0x006A5590: the ice textures model\\ice_BM-01 /
_NM-01 / _MM-01 from core.arc, fresnel 0.05 / -0.9, specular power 16, normal factor 15) and ramps mIceTransparency
0 -> 1 over mFreezeTimeMax (5 frames, 0x006A5660); vfunc_09 0x006A6EB0 then draws the model normally and once more
with cMaterialFreeze (0x006A65E0, shader10.arc XfMaterialFreeze): the ice map's colour + the environment reflection
through the ice mask, blended over the body with the ice map's alpha (0.75..0.95) x the transparency ramp.

LP2 has no freeze shader, so the frozen actor is a second copy of the model whose base maps carry the ice already
(lp1_demo.py writes it as an extra part of the actor, shown while mFreezeSet is on, the plain model hidden):
frozen colour = base x (1 - a) + ice x a per DXT block endpoint (a = the ice alpha x FREEZE_STRENGTH), the ice map tiled
at one ice texel per base-map texel (both 256..1024 px atlases). The blocks' own texel pattern stays (the ice is
averaged per 4 x 4 block), so creases and seams of the uniform still show through, as in LP1's f476.
LP1DEMO_FREEZE=0 = no frozen copy (the old behaviour); LP1DEMO_FREEZE_STRENGTH (default 1.0)."""
import os, struct

import lp1_texdec

B = "\\"
ENABLED = os.environ.get("LP1DEMO_FREEZE", "1") == "1"
STRENGTH = float(os.environ.get("LP1DEMO_FREEZE_STRENGTH", "1.0"))
# LP1 draws the ice unlit (XfMaterialFreeze: ice colour + reflection), our frozen copy is lit by the demo's hm41 lights
# (1.0 .. 2.6 at 474..515): the ice colour goes in at this share so the lit result lands near LP1's grey-blue (f476)
# Dead3 2026-12-22 (m01-CS28): 0.45 -> 1.0: the troopers read dark teal inside the cloud (body luma 82 at f476, LP1's
# frozen body 178 in its own framing, white-icy in Diff2's shot); 1.0 lifts it to 106 (work\scratch\dead3\cs28_b.png)
ICE_LIGHT = float(os.environ.get("LP1DEMO_FREEZE_ICE", "1.0"))
SUFFIX = "_ice"
ICE_MAP = "ice_BM-01"    # LP1 core.arc model\ice_BM-01 (uPlanetActorModel ctor 0x006A52C0)
_grid = None


def ice_grid(d):
    """The ice map (the LP1 rTexture bytes of core.arc's model\\ice_BM-01, 256 x 256 DXT5) as 4 x 4 block means:
    [by][bx] = (r, g, b, a)."""
    global _grid
    if _grid is not None:
        return _grid
    if d is None:
        raise FileNotFoundError("model\\ice_BM-01 not in LP1's core.arc")
    w, h = struct.unpack_from("<HH", d, 12)
    mips, faces = d[8], d[9]
    off = struct.unpack_from("<I", d, 0x28)[0]
    px = lp1_texdec.decode(d[20:24].decode("latin1"), w, h, d[off:off + w * h])
    gw, gh = w // 4, h // 4
    g = []
    for by in range(gh):
        row = []
        for bx in range(gw):
            acc = [0, 0, 0, 0]
            for i in range(16):
                o = ((by * 4 + (i >> 2)) * w + bx * 4 + (i & 3)) * 4
                for c in range(4):
                    acc[c] += px[o + c]
            row.append(tuple(x / 16.0 for x in acc))
        g.append(row)
    _grid = g
    return g


def _565(c):
    return ((c >> 11) & 31) * 255.0 / 31, ((c >> 5) & 63) * 255.0 / 63, (c & 31) * 255.0 / 31


def _to565(r, g, b):
    q = lambda v, n: max(0, min(n, int(round(v * n / 255.0))))
    return q(r, 31) << 11 | q(g, 63) << 5 | q(b, 31)


SWAP4 = [1, 0, 3, 2]   # 4-colour mode (c0 > c1): endpoints and the two mixes swap
SWAP3 = [1, 0, 2, 3]   # 3-colour mode: the midpoint and the transparent index stay


def frozen_texture(tex, grid):
    """An LP2 v0x87 BC1 / BC3 colour texture (lp1_tex output) with the ice blended into every block's endpoints."""
    fmt = struct.unpack_from("<I", tex, 0x10)[0]
    if fmt not in (19, 23, 25):
        return None
    b = struct.unpack_from("<I", tex, 8)[0]
    h = struct.unpack_from("<I", tex, 0x0C)[0] & 0x1FFF
    w, mips, faces = (b >> 17) & 0x1FFF, (b >> 4) & 31, (b >> 9) & 0xFF
    if (b & 15) != 2 or faces != 1:
        return None
    bs = 8 if fmt in (19, 25) else 16
    cofs = 0 if bs == 8 else 8
    offs = struct.unpack_from("<%dI" % mips, tex, 0x14)
    out = bytearray(tex)
    gh, gw = len(grid), len(grid[0])
    for m in range(mips):
        mw, mh = max(1, w >> m), max(1, h >> m)
        nbx, nby = (mw + 3) // 4, (mh + 3) // 4
        o = offs[m]
        for by in range(nby):
            for bx in range(nbx):
                p = o + (by * nbx + bx) * bs + cofs
                ir, ig, ib, ia = grid[(by << m) % gh][(bx << m) % gw]
                ir, ig, ib = ir * ICE_LIGHT, ig * ICE_LIGHT, ib * ICE_LIGHT
                a = min(1.0, ia / 255.0 * STRENGTH)
                c0, c1, bits = struct.unpack_from("<HHI", out, p)
                four = c0 > c1
                n0 = _to565(*[x * (1 - a) + y * a for x, y in zip(_565(c0), (ir, ig, ib))])
                n1 = _to565(*[x * (1 - a) + y * a for x, y in zip(_565(c1), (ir, ig, ib))])
                if bs == 8 and four != (n0 > n1):
                    # BC1: the blend flipped the endpoint order (or made them equal): swap them and remap the indices
                    # so the block keeps its mode (BC3's colour block is always 4-colour: no order to keep)
                    if n0 == n1 and four:
                        bits = 0                              # one colour: all texels endpoint 0
                    else:
                        sw = SWAP4 if four else SWAP3
                        bits = sum(sw[(bits >> (2 * i)) & 3] << (2 * i) for i in range(16))
                        n0, n1 = n1, n0
                struct.pack_into("<HHI", out, p, n0, n1, bits)
    return bytes(out)


def ice_model(mod, rename):
    """A copy of an LP2 MOD v0xC5 with its texture names renamed ({old: new}, names without extension)."""
    d = bytearray(mod)
    n, o = struct.unpack_from("<I", d, 0x1C)[0], struct.unpack_from("<I", d, 0x2C)[0]
    for i in range(n):
        nm = d[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1")
        if nm in rename:
            new = rename[nm].encode("latin1")
            assert len(new) < 64, new
            d[o + 64 * i:o + 64 * i + 64] = new + b"\0" * (64 - len(new))
    return bytes(d)


def base_maps(mod):
    """Texture names (without extension) of an LP2 MOD that are base maps (_BM)."""
    n, o = struct.unpack_from("<I", mod, 0x1C)[0], struct.unpack_from("<I", mod, 0x2C)[0]
    names = [mod[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(n)]
    return [x for x in names if "_BM" in x.upper().rsplit(B, 1)[-1]]
