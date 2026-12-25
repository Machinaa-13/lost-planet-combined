"""Lumen2 2026-11-04: a base map for LP1's OceanWater plane drawn on LP2's unlit template (no lighting, no
reflection there): LP1's wave normal map (e.g. s104 scr\\stage1\\s104\\waves2, 256 px BGRA8) shaded into colour so the
sea keeps LP1's look from its fresnel reflection: mostly LP1's reflection colour x its HDR multiplier (bright, the
frozen-lake white-blue of real LP1 s104), with the waves' slope darkening toward the water's deep colour.
ocean_base_tex(lp1_tex_bytes, deep, reflection, bright, contrast) -> LP2 TEX (BC1, format 19, mips to 32 px)."""
import types, struct
import lp1_tex, stage_mod


def ocean_base_tex(waves, deep, reflection, bright=1.0, contrast=0.6, light=(0.55, 0.75, 0.37)):
    out, info = lp1_tex.convert(waves, "ocean_waves")
    if info["lp2_format"] != lp1_tex.FMT_BGRA8:
        raise ValueError("expected an uncompressed normal map, got format %d" % info["lp2_format"])
    d = bytearray(out)
    n = (struct.unpack_from("<I", d, 8)[0] >> 4) & 31
    table = struct.unpack_from("<%dI" % n, d, 0x14)
    w = (struct.unpack_from("<I", d, 8)[0] >> 17) & 0x1FFF
    L = light
    ln = sum(c * c for c in L) ** 0.5
    L = [c / ln for c in L]
    for m in range(n):
        mw = max(1, w >> m)
        o = table[m]
        for k in range(mw * mw):
            p = o + 4 * k
            b, g, r = d[p], d[p + 1], d[p + 2]
            nx, ny, nz = (r / 127.5 - 1.0), (g / 127.5 - 1.0), (b / 127.5 - 1.0)
            ndl = max(0.0, nx * L[0] + nz * L[1] + ny * L[2])      # tangent space: z = up (B channel ~248)
            t = max(0.0, min(1.0, 1.0 - contrast * (1.0 - ndl)))
            col = [max(0.0, min(1.0, (deep[c] + (reflection[c] * bright - deep[c]) * t))) for c in range(3)]
            d[p], d[p + 1], d[p + 2], d[p + 3] = (int(col[2] * 255), int(col[1] * 255), int(col[0] * 255), 255)
    return stage_mod.bgra_to_bc1(bytes(d))


# ---------------------------------------------------------------------------------------------------------------------
# Lumen6 2026-11-26: LP1's look of the near sea (s104 s6 / shore views: a bright blue-white sea with crisp dark-outlined
# wave cells and white rims; ours was a soft grey blotch texture). From LP1's XfWater ocean pixel shader (shader10.arc
# XfWater, the PS with XfWaterNormalMapSampler + XfWaterCubeMapSampler): the normal is the SUM of three samples of the
# wave map, one at the texture scale and two at 4x (vertex shader: o5.zw / o6.xy = 4 x uv + scroll), and the colour is
# mostly the reflection of LP1's sky cube along reflect(view, normal) x reflection colour x amount x (1 + HDR). Where a
# wave tilts the reflected ray under the horizon the cube gives the dark lower half (the crisp dark outlines); right at
# the horizon the bright haze band (the white rims). A static base map can't follow the view, so this bakes that
# reflection for one typical view (OCEAN_VIEW_ELEV degrees down, the height of the s104 shore / roof views over the sea)
# at 4x the wave map's resolution (the 4x octaves need it). Old bake: ocean_base_tex (LP1_OCEAN_LOOK=0 in stage_mod).
OCEAN_VIEW_ELEV = 9.0
OCEAN_SKY_TINT = (0.86, 0.97, 1.12)   # LP1's sky cube is blue-white where its reflection colour is grey (0.67 / 0.69 / 0.73)
# Lumen14 2026-12-02: LP1's far sea is white. Real LP1 s104 r03 (40 m over the sea, looking along it; LP1t, the camera
# weather, all effects and LP1's fog each switched off in the same paused frame): the sea 150-400 m out is (244, 251, 254)
# with or without fog or weather (its fresnel reflection of the bright sky at a grazing view); ours (one bake for a 9 deg
# view) stayed blue (149, 195, 229), so the teal icebergs stood out against blue water where LP1's sit in white. A static
# base map can't follow the view angle, but the GPU's mip level follows the distance (a mip-colour test: s6's shore =
# mip 0, r03's sea at 50 / 100 / 200 / 400 m = mips 1 / 2 / 3 / 4-5 at 1600x900): mip m is blended toward OCEAN_FAR_COLOUR
# by OCEAN_FAR_W[m] (mip 0 unchanged = Lumen6's near sea). LPC_OCEAN_FAR=0 = off.
OCEAN_FAR_COLOUR = (0.90, 0.96, 1.0)
OCEAN_FAR_W = (0.0, 0.4, 0.7, 0.85, 0.95)


# Look7 2026-12-22: the constants of the DLL's sea shader (dll/src/lp1/lp1_sea.cpp: LP1's XfWater formula per pixel on
# our plane; the bakes below are only what shows with [LP1Look] SeaShader=0). Geometry, repeats, bump height and speed are
# LP1's own; the colours are in LP2's pre-fog space, fitted to real LP1 at s104 s6 (near, player on the ledge) and r03 (far).
SEA_LOOK = dict(fresnel=(0.1, 0.0, 0.05, 0.1),            # F.x, F.y, horizon band half width, rim gain
                deep=(0.30, 0.37, 0.44), shallow=(0.30, 0.37, 0.44),
                sky=(0.95, 1.02, 1.1), low=(0.36, 0.42, 0.50))
# Look9 2026-12-24: Mission 2's water (m20_s100: s102 s105 s106). LP1: mDeepColor / mShallowColor black, mFresnelPower 2 (s104: 10),
# mReflectionAmount x (1 + Hdr) 0.4 x 3 of a cube LP1 renders live (system\texture\XfEnvCube), so the buildings are mirrored in it:
# ours traces them (sea_map). haze = LP1's mFogStart / mFogEnd and the density of its mFogColor (0.70 0.72 0.74, 0.3). The fresnel
# factor (s104's 0.1 x 2 / 10) and the two reflected colours and the walls' gain are fitted to LP1's pictures there
# (s105 s6, s102 s14 / s7: mirrored walls 41 69 88 at that level, the mirrored sky white).
SEA_LOOK_CITY = dict(fresnel=(0.02, 0.0, 0.05, 0.0), deep=(0.01, 0.015, 0.02), shallow=(0.01, 0.015, 0.02),
                     sky=(1.0, 1.06, 1.12), low=(0.015, 0.016, 0.018), haze=(2500, 17500, 0.3), wall=(0.4,))


def sea_files(waves, oc):
    """(sea.txt, sea_waves.bin) for lp1_sea.cpp from LP1's wave map (rTexture bytes) and env_mod.lp1_ocean's dict."""
    import numpy as np
    out, info = lp1_tex.convert(waves, "ocean_waves")
    if info["lp2_format"] != lp1_tex.FMT_BGRA8 or info["w"] != 256:
        raise ValueError("sea: expected a 256 px uncompressed wave map, got format %d, %d px" % (info["lp2_format"], info["w"]))
    img = np.frombuffer(out, np.uint8, 256 * 256 * 4, struct.unpack_from("<I", out, 0x14)[0]).reshape(256, 256, 4)
    L = SEA_LOOK_CITY if oc["pack"].lower().startswith("m20_") else SEA_LOOK
    txt = ["# LP1's OceanWater for lp1_sea.cpp (stage_mod.py / lp1_ocean_tex.sea_files, Look7)",
           "plane %g %g %g %g" % (oc["x0"], oc["z0"], oc["y"], oc["bump"]),
           "tile %.9g %.9g" % (oc["tex_scale"][0] / (oc["x1"] - oc["x0"]), oc["tex_scale"][1] / (oc["z1"] - oc["z0"])),
           "speed %g %g" % tuple(oc["bump_speed"]), "fresnel %g %g %g %g" % L["fresnel"]]
    txt += ["%s %s" % (k, " ".join("%g" % x for x in L[k])) for k in ("deep", "shallow", "sky", "low", "haze", "wall") if k in L]
    return ("\n".join(txt) + "\n").encode(), img[..., [2, 1]].tobytes()


UP_SIGN = 1.0     # winding of our converted scenery: +1 = a floor's normal points up


def _tex_rgb(data, small):
    """an LP2 TEX's colours 0..1 (BC1 / BC3 / BC7): the mean of its smallest level (small) or its first level (h, w, 3); None =
    another format. BC3 = LP1's light maps: colour x alpha"""
    import numpy as np
    import fastbc
    h = lp1_tex.parse_lp2(data)
    w, hh, f, mips = h["w"], h["h"], h["format"], (struct.unpack_from("<I", data, 8)[0] >> 4) & 31
    if f not in (19, 20, 25, 26, 23, 24, 27, 31, 32):
        return None
    lv = max(0, mips - 1) if small else 0
    off = struct.unpack_from("<I", data, 0x14 + 4 * lv)[0]
    w, hh = max(4, w >> lv), max(4, hh >> lv)
    bw, bh = (w + 3) // 4, (hh + 3) // 4
    if f == 27:
        q = fastbc.decode_bc7(data, bw * bh, off)
    elif f in (23, 24, 31, 32):
        c, a = fastbc.decode_bc3(data, bw * bh, off)
        q = c * (a[:, :, None] / 255.0) if not small else c
    else:
        q = fastbc.decode_bc1(data, bw * bh, off)[0]
    q = np.asarray(q, float).reshape(bh, bw, 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 3) / 255.0
    return q.mean((0, 1)) if small else q


def sea_map(models, water, size=1024, max_extent=60000.0, read=None):
    """sea_map.bin for lp1_sea.cpp (Look9 2026-12-24): what stands around the water, so its shader can trace the reflected ray.
    LP1 mirrors a cube it renders live; we keep, per cell of a top view, the lowest and the highest scenery above the water
    (half floats, cm above it): lowest 0 = solid down to the water, > 0 = open underneath (a bridge). Meshes of max_extent and
    more are sky domes and are left out. Then the cell's colour (RGBA8, square root): the walls' mean base colour x their light
    map x its scale (read = path -> TEX bytes or None; grey 0.25 where a texture can't be read). Header: 'SEA2', size, x0, z0,
    1 / width, 1 / depth, highest point; then size x size x 2 half floats, size x size x 4 bytes."""
    import numpy as np
    import lp1_lightocc
    f32 = lambda u: struct.unpack("<f", struct.pack("<I", u))[0]
    cache = {}

    def tex(name, small):
        if (name, small) not in cache:
            d = read(name) if read else None
            cache[name, small] = _tex_rgb(d, small) if d else None
        return cache[name, small]
    parts, cols = [], []
    for mdl in models:
        for me in mdl.meshes:                           # mesh by mesh: a dome's top is made of small triangles
            t = lp1_lightocc.stage_triangles([types.SimpleNamespace(meshes=[me], indices=mdl.indices, vb=mdl.vb)])
            if not len(t) or (t.max((0, 1)) - t.min((0, 1))).max() >= max_extent:
                continue
            parts.append(t)
            w = mdl.materials[(me["packed"] >> 12) & 0xFFF]
            base = tex(mdl.textures[w[3] - 1], True) if w[3] else None
            lm = tex(mdl.textures[w[6] - 1], False) if w[6] else None
            c = np.tile(base if base is not None else np.full(3, 0.4), (len(t), 1))
            if lm is not None and me["stride"] >= 28:
                idx = np.asarray(mdl.indices[me["istart"]:me["istart"] + me["icount"]], np.int64)
                idx = idx[:len(idx) // 3 * 3]
                ks, inv = np.unique(idx, return_inverse=True)
                uv = np.array([struct.unpack_from("<2e", mdl.vb, me["voff"] + me["stride"] * int(k) + 24) for k in ks])[inv].reshape(-1, 3, 2)
                L = np.zeros((len(t), 3))
                for a in ((4, 1, 1), (1, 4, 1), (1, 1, 4), (2, 2, 2)):      # four points of every triangle
                    q = np.nan_to_num(np.einsum("v,tvc->tc", np.array(a) / 6.0, uv)) % 1.0
                    L += lm[(q[:, 1] * lm.shape[0]).astype(int).clip(0, lm.shape[0] - 1),
                            (q[:, 0] * lm.shape[1]).astype(int).clip(0, lm.shape[1] - 1)] / 4
                c = c * L * np.array([f32(w[20 + k]) for k in range(3)])
            else:
                c = c * 0.6
            cols.append(c)
    T, C = np.concatenate(parts), np.concatenate(cols)
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    ny = n[:, 1] / np.maximum(1e-6, np.linalg.norm(n, axis=1))
    lo_xz, hi_xz = T[:, :, [0, 2]].min((0, 1)) - 200, T[:, :, [0, 2]].max((0, 1)) + 200
    ext = hi_xz - lo_xz
    step = ext.min() / size * 0.7                       # sample spacing on a triangle, a little under a cell
    k = np.ceil(np.linalg.norm(T - np.roll(T, 1, 1), axis=2).max(1) / step).astype(int).clip(1, 600)
    lo = np.full(size * size, np.inf); hi = np.full(size * size, -np.inf); up = np.zeros(size * size)
    col = np.zeros((size * size, 3)); cw = np.zeros(size * size)
    for m in np.unique(k):
        i, j = np.meshgrid(np.arange(m + 1), np.arange(m + 1), indexing="ij")
        q = i + j <= m
        a, b = i[q] / m, j[q] / m
        w = np.stack([1 - a - b, a, b], 1)
        sel = np.nonzero(k == m)[0]
        for c in range(0, len(sel), max(1, 4000000 // len(w))):
            t = sel[c:c + max(1, 4000000 // len(w))]
            P = np.einsum("wc,tcd->twd", w, T[t]).reshape(-1, 3)
            y, f = P[:, 1] - water, np.repeat(ny[t], len(w))
            cell = ((P[:, [0, 2]] - lo_xz) / ext * size).astype(int).clip(0, size - 1)
            cell = cell[:, 1] * size + cell[:, 0]
            np.maximum.at(hi, cell, y)
            o = np.argsort(-y)                          # the lowest sample is written last
            low = np.full(size * size, np.inf); fl = np.zeros(size * size)
            low[cell[o]] = y[o]; fl[cell[o]] = f[o]
            better = low < lo
            lo[better] = low[better]; up[better] = fl[better]
            wall = 1.05 - np.abs(f)                     # the water sees walls, hardly roofs
            cw += np.bincount(cell, wall, size * size)
            for d in range(3):
                col[:, d] += np.bincount(cell, wall * np.repeat(C[t, d], len(w)), size * size)
    empty = hi <= 5                                     # nothing above the water
    lo[(lo < 5) | (np.abs(up) > 0.2) & (up * UP_SIGN > 0)] = 0     # reaches the water, or ground: nothing to see under it
    f = ~empty.reshape(size, size)

    def blocks(g, n):                                   # the cells of g that belong to a full n x n block
        q = np.ones((size - n + 1, size - n + 1), bool)
        for a in range(n):
            for b in range(n):
                q &= g[a:size - n + 1 + a, b:size - n + 1 + b]
        out = np.zeros_like(g)
        for a in range(n):
            for b in range(n):
                out[a:size - n + 1 + a, b:size - n + 1 + b] |= q
        return out
    # thin things (icicles, cables, poles) fall between the ray's steps and showed as dashes: a hanging part needs 3 cells
    # each way, one that stands in the water 2
    empty |= ~(blocks(f, 3) | (blocks(f, 2) & (lo.reshape(size, size) == 0))).ravel()
    lo[empty], hi[empty] = 0, -1
    d = np.stack([lo, hi], 1).astype(np.float16)
    rgba = np.full((size * size, 4), 255, np.uint8)
    rgba[:, :3] = (np.sqrt(np.clip(col / np.maximum(cw, 1e-6)[:, None], 0, 1)) * 255 + 0.5).astype(np.uint8)
    return b"SEA2" + struct.pack("<I5f", size, lo_xz[0], lo_xz[1], 1 / ext[0], 1 / ext[1], max(0.0, float(hi.max()))) + d.tobytes() + rgba.tobytes()


def _tex_bgra_levels(levels, like):
    """LP2 TEX format 39 from BGRA8 levels (bytes, largest first, square), header fields copied from `like` (a format-39
    TEX made by lp1_tex.convert)."""
    n = len(levels)
    size = int((len(levels[0]) // 4) ** 0.5)
    a, b, c, fmt = struct.unpack_from("<IIII", like, 4)
    b = (b & ~((31 << 4) | (0x1FFF << 17))) | (n << 4) | (size << 17)
    c = (c & ~0x1FFF) | size
    hdr = bytearray(like[:0x14])
    struct.pack_into("<III", hdr, 8, b, c, 39)
    start = 0x14 + 4 * n
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return bytes(hdr + table + body)


def ocean_lp1_tex(waves, deep, reflection, bright=1.0, size=1024, elev=None, mips=9):
    """BC1 base map (size x size, one texture repeat) with LP1's 3-octave wave normal and a sky reflection baked for a
    view `elev` degrees down. bright = LP1's reflection colour multiplier (the plane is unlit: this is the final colour
    before LP2's look). deep = the colour the reflected ray sees under the horizon."""
    import numpy as np
    out, info = lp1_tex.convert(waves, "ocean_waves")
    if info["lp2_format"] != lp1_tex.FMT_BGRA8:
        raise ValueError("expected an uncompressed normal map, got format %d" % info["lp2_format"])
    w = info["w"]
    off = struct.unpack_from("<I", out, 0x14)[0]
    img = np.frombuffer(out, np.uint8, w * w * 4, off).reshape(w, w, 4).astype(np.float32) / 255.0
    nx = (img[..., 2] - 0.517647) * 2.0          # LP1 PS: (r, g) - (0.517647, 0.509804), x 2; z = sqrt(1 - x^2 - y^2)
    ny = (img[..., 1] - 0.509804) * 2.0

    def sample(u, v, ch):                         # bilinear, wrapping (u, v in texels of the 256 map)
        u0 = np.floor(u).astype(np.int64); v0 = np.floor(v).astype(np.int64)
        fu, fv = u - u0, v - v0
        u0 %= w; v0 %= w; u1 = (u0 + 1) % w; v1 = (v0 + 1) % w
        return (ch[v0, u0] * (1 - fu) * (1 - fv) + ch[v0, u1] * fu * (1 - fv) + ch[v1, u0] * (1 - fu) * fv
                + ch[v1, u1] * fu * fv)

    t = (np.arange(size, dtype=np.float32) + 0.5) / size
    U, V = np.meshgrid(t, t)
    sx = sy = sz = 0.0
    for k, (du, dv) in ((1, (0.0, 0.0)), (4, (0.37, 0.61)), (4, (0.71, 0.13))):
        u, v = (U * k + du) * w, (V * k + dv) * w
        x, y = sample(u, v, nx), sample(u, v, ny)
        z = np.sqrt(np.maximum(0.0, 1.0 - x * x - y * y))
        sx, sy, sz = sx + x, sy + y, sz + z
    ln = np.sqrt(sx * sx + sy * sy + sz * sz)
    N = (sx / ln, sz / ln, sy / ln)               # world: y up
    e = np.radians(OCEAN_VIEW_ELEV if elev is None else elev)
    Vx, Vy, Vz = 0.0, np.sin(e), -np.cos(e)       # toward the eye
    d = N[0] * Vx + N[1] * Vy + N[2] * Vz
    Ry = 2 * d * N[1] - Vy                        # reflected ray, up component
    # LP1's sky cube seen from the sea: overcast white-blue above, a bright haze band at the horizon, the cube's darker
    # lower half below. Where the reflected ray crosses the horizon LP1 shows a thin dark-blue line with a white rim on
    # the sky side (s6 / shore views): drawn as such (dark line +-RIM_DARK, white band RIM_WHITE above it); under the
    # horizon only a little darker than the sky (the cube's lower half is the bright snow / fog, not a black sea).
    rim = np.exp(-((Ry - 0.03) / 0.03) ** 2)
    line = np.exp(-(Ry / 0.010) ** 2)
    col = []
    for c in range(3):
        sky = reflection[c] * bright * OCEAN_SKY_TINT[c]
        hi = sky * (1.0 + 0.45 * rim)
        lo = deep[c] + (sky - deep[c]) * 0.75
        base = np.where(Ry > 0, hi, lo)
        col.append(base + (deep[c] - base) * line)
    rgb = np.clip(np.stack(col, -1), 0, 1)
    levels = []
    cur = rgb
    import os
    far = os.environ.get("LPC_OCEAN_FAR", "1") != "0"
    for m in range(mips):
        lv = cur
        if far:
            wm = OCEAN_FAR_W[min(m, len(OCEAN_FAR_W) - 1)]
            lv = cur + (np.array(OCEAN_FAR_COLOUR, np.float32) - cur) * wm
        bgra = np.concatenate([lv[..., ::-1], np.ones(cur.shape[:2] + (1,), np.float32)], -1)
        levels.append((bgra * 255 + 0.5).astype(np.uint8).tobytes())
        if cur.shape[0] <= 4:
            break
        cur = cur.reshape(cur.shape[0] // 2, 2, cur.shape[1] // 2, 2, 3).mean((1, 3))
    return stage_mod.bgra_to_bc1(_tex_bgra_levels(levels, out))
