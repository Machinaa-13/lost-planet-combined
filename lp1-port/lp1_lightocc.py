#!/usr/bin/env python3
r"""Occluded point-light bake for LP1 stages (Map, 2026-11-25). numpy only.

stage_mod.point_light_adds bakes LP1's scenery point lights into the lightmaps with N.L and LP1's start..end falloff but
no shadows: Lumen4 (notes\lp1-look.md WP-L) found s111's light 0 lighting the sac's outer skin through the hive wall.
This module adds the occlusion with one shadow cube map per light:

  - the stage's own triangles (every mesh of the stage's models, positions = f32 xyz at vertex +0) inside the light's
    reach are rasterised into a 6-face depth cube around the light (1/z interpolated, nearest surface kept);
  - each lightmap texel (the same texel centres and barycentric test as point_light_adds) is moved 2 cm along its
    normal and compared against the cube with a slope-scaled bias; a 3 x 3 percentage-closer filter gives a soft
    edge (visibility 0..1), which multiplies that light's term.

The idea of testing each texel against the stage's own triangles, starting the shadow ray a little off the surface,
follows lp2-mapedit's lp2bake.py / lp2lightmap.py (MIT, (c) 2026 FlawedOberron; notes\third-party.md). Theirs ray traces
with Embree (the embreex package); this is a dependency-free shadow cube instead, so the shell can run it on a
player's PC with numpy alone. No code was copied.

  point_light_adds(lm_size, tris, lights, occluders=None, falloff=2.0, dilate=2, occlude=None)
    -> {texel index: [r, g, b]} like stage_mod.point_light_adds (the format bake_lightmap takes).
    occluders: float array (M, 3, 3) of triangles (cm) or None (no shadows: the old bake, numpy version);
    occlude: set of light indices that get shadows (None = all).
"""
import numpy as np

RES = 1024          # cube face size (light 0's reach 4410 cm: ~7 cm per pixel at the edge of its reach)
NEAR = 1.0          # cm
NORMAL_OFFSET = 2.0 # cm: the shadow ray starts this far off the surface (lp2bake.py's EPS)
BIAS = 3.0          # cm, plus BIAS_REL of the distance and the slope term
BIAS_REL = 0.01
PCF = 1             # (2 * PCF + 1)^2 taps

# cube faces: forward, right, up
FACES = [np.array(f, np.float64) for f in (
    ((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
    ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
    ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0)))]


def _clip_near(poly):
    """polygon [(x, y, z)] in face space clipped to z >= NEAR"""
    out = []
    n = len(poly)
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        ia, ib = a[2] >= NEAR, b[2] >= NEAR
        if ia:
            out.append(a)
        if ia != ib:
            t = (NEAR - a[2]) / (b[2] - a[2])
            out.append(a + t * (b - a))
    return out


class ShadowCube:
    def __init__(self, pos, reach, tris, res=RES):
        self.pos, self.res = np.asarray(pos, np.float64), res
        self.inv = np.zeros((6, res, res), np.float32)   # 1/z of the nearest surface; 0 = nothing
        if tris is None or not len(tris):
            return
        T = np.asarray(tris, np.float64) - self.pos
        # only triangles that can reach into the light's sphere
        lo, hi = T.min(1), T.max(1)
        near = np.all(lo <= reach, 1) & np.all(hi >= -reach, 1)
        T = T[near]
        for f, (fw, rt, up) in enumerate(FACES):
            Z, X, Y = T @ fw, T @ rt, T @ up                          # (m, 3) each
            keep = (Z.max(1) > NEAR)
            keep &= ~np.all(X > Z, 1) & ~np.all(-X > Z, 1) & ~np.all(Y > Z, 1) & ~np.all(-Y > Z, 1)
            for i in np.nonzero(keep)[0]:
                tri = np.stack([X[i], Y[i], Z[i]], 1)
                poly = [tri[0], tri[1], tri[2]] if Z[i].min() >= NEAR else _clip_near([tri[0], tri[1], tri[2]])
                for k in range(1, len(poly) - 1):
                    self._raster(f, poly[0], poly[k], poly[k + 1])

    def _raster(self, f, a, b, c):
        res = self.res
        P = np.array([a, b, c])
        iz = 1.0 / P[:, 2]
        sx = (P[:, 0] * iz + 1.0) * 0.5 * res - 0.5
        sy = (P[:, 1] * iz + 1.0) * 0.5 * res - 0.5
        x0, x1 = max(0, int(np.floor(sx.min()))), min(res - 1, int(np.ceil(sx.max())))
        y0, y1 = max(0, int(np.floor(sy.min()))), min(res - 1, int(np.ceil(sy.max())))
        if x0 > x1 or y0 > y1:
            return
        den = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2])
        if abs(den) < 1e-12:
            return
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1, dtype=np.float64), np.arange(y0, y1 + 1, dtype=np.float64))
        b0 = ((sy[1] - sy[2]) * (gx - sx[2]) + (sx[2] - sx[1]) * (gy - sy[2])) / den
        b1 = ((sy[2] - sy[0]) * (gx - sx[2]) + (sx[0] - sx[2]) * (gy - sy[2])) / den
        b2 = 1.0 - b0 - b1
        e = -1e-4
        m = (b0 >= e) & (b1 >= e) & (b2 >= e)
        if not m.any():
            return
        v = (b0 * iz[0] + b1 * iz[1] + b2 * iz[2]).astype(np.float32)
        tile = self.inv[f, y0:y1 + 1, x0:x1 + 1]
        np.maximum(tile, np.where(m, v, 0.0).astype(np.float32), out=tile)

    def visibility(self, P, N):
        """P, N (n, 3): texel positions / unit normals -> visibility 0..1 (n,)"""
        n = len(P)
        vis = np.ones(n, np.float64)
        if not self.inv.any():
            return vis
        Q = P + N * NORMAL_OFFSET - self.pos
        A = np.abs(Q)
        ax = np.argmax(A, 1)
        face = np.where(ax == 0, np.where(Q[:, 0] > 0, 0, 1), np.where(ax == 1, np.where(Q[:, 1] > 0, 2, 3),
                                                                        np.where(Q[:, 2] > 0, 4, 5)))
        Fw = np.stack([FACES[k][0] for k in range(6)])[face]
        Rt = np.stack([FACES[k][1] for k in range(6)])[face]
        Up = np.stack([FACES[k][2] for k in range(6)])[face]
        z = np.einsum("ij,ij->i", Q, Fw)
        sx = (np.einsum("ij,ij->i", Q, Rt) / z + 1.0) * 0.5 * self.res - 0.5
        sy = (np.einsum("ij,ij->i", Q, Up) / z + 1.0) * 0.5 * self.res - 0.5
        d = np.linalg.norm(Q, axis=1)
        L = -Q / np.maximum(d, 1e-6)[:, None]
        ndl = np.clip(np.einsum("ij,ij->i", N, L), 0.05, 1.0)
        tan = np.sqrt(1.0 - ndl * ndl) / ndl
        bias = BIAS + BIAS_REL * z + np.minimum(tan, 10.0) * z * (2.0 / self.res) * 1.5
        lit, taps = np.zeros(n), 0
        ix0, iy0 = np.rint(sx).astype(np.int64), np.rint(sy).astype(np.int64)
        for dy in range(-PCF, PCF + 1):
            for dx in range(-PCF, PCF + 1):
                ix = np.clip(ix0 + dx, 0, self.res - 1)
                iy = np.clip(iy0 + dy, 0, self.res - 1)
                occ = self.inv[face, iy, ix].astype(np.float64)
                zocc = np.where(occ > 0, 1.0 / np.maximum(occ, 1e-12), np.inf)
                lit += (z <= zocc + bias)
                taps += 1
        return lit / taps


def texels(lm_size, tris):
    """the texel centres point_light_adds bakes, every triangle's in order (a texel can repeat): -> (index (n,),
    P (n, 3), N (n, 3))"""
    w, h = lm_size
    out_i, out_p, out_n = [], [], []
    for P, Nn, UV in tris:
        P, Nn, UV = np.asarray(P, np.float64), np.asarray(Nn, np.float64), np.asarray(UV, np.float64)
        xs, ys = UV[:, 0] * w - 0.5, UV[:, 1] * h - 0.5
        x0, x1 = max(0, int(xs.min())), min(w - 1, int(xs.max()) + 1)
        y0, y1 = max(0, int(ys.min())), min(h - 1, int(ys.max()) + 1)
        den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(den) < 1e-9 or (x1 - x0 + 1) * (y1 - y0 + 1) > 4000000 or x0 > x1 or y0 > y1:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1, dtype=np.float64), np.arange(y0, y1 + 1, dtype=np.float64))
        gx, gy = gx.ravel(), gy.ravel()
        b0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
        b1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
        b2 = 1.0 - b0 - b1
        m = (b0 >= -0.02) & (b1 >= -0.02) & (b2 >= -0.02)
        if not m.any():
            continue
        B = np.stack([b0[m], b1[m], b2[m]], 1)
        out_i.append((gy[m] * w + gx[m]).astype(np.int64))
        out_p.append(B @ P)
        out_n.append(B @ Nn)
    if not out_i:
        return np.zeros(0, np.int64), np.zeros((0, 3)), np.zeros((0, 3))
    return np.concatenate(out_i), np.concatenate(out_p), np.concatenate(out_n)


def point_light_adds(lm_size, tris, lights, occluders=None, falloff=2.0, dilate=2, occlude=None, cubes=None, log=None):
    """numpy point_light_adds with optional shadows (see the module doc). cubes: {light index: ShadowCube} cache."""
    w, h = lm_size
    I, P, N = texels(lm_size, tris)
    if not len(I):
        return {}
    nl = np.linalg.norm(N, axis=1)
    nl[nl == 0] = 1.0
    Nu = N / nl[:, None]
    acc = np.zeros((len(I), 3))
    for li, (lp, col, st, en) in enumerate(lights):
        lp = np.asarray(lp, np.float64)
        dv = lp - P
        d = np.linalg.norm(dv, axis=1)
        m = (d < en) & (d >= 1e-3)
        if not m.any():
            continue
        att = np.where(d <= st, 1.0, np.clip((en - d) / (en - st), 0.0, None) ** falloff)
        ndl = np.einsum("ij,ij->i", Nu, dv) / np.maximum(d, 1e-3)
        m &= ndl > 0
        if not m.any():
            continue
        term = np.where(m, ndl * att, 0.0)
        if occluders is not None and (occlude is None or li in occlude):
            cube = (cubes or {}).get(li)
            if cube is None:
                cube = ShadowCube(lp, en, occluders)
                if cubes is not None:
                    cubes[li] = cube
            idx = np.nonzero(m)[0]
            vis = cube.visibility(P[idx], Nu[idx])
            term[idx] *= vis
            if log:
                log("  light %d: %d texels in reach, mean visibility %.3f" % (li, len(idx), vis.mean()))
        acc += term[:, None] * np.asarray(col[:3], np.float64)[None, :]
    nz = np.nonzero(np.any(acc != 0, 1))[0]
    # a texel several triangles reach: the last one that lights it wins (point_light_adds' dict)
    _, last = np.unique(I[nz][::-1], return_index=True)
    nz = nz[len(nz) - 1 - last]
    img = np.zeros((h * w, 3))
    have = np.zeros(h * w, bool)
    img[I[nz]] = acc[nz]
    have[I[nz]] = True
    img, have = img.reshape(h, w, 3), have.reshape(h, w)
    for _ in range(dilate):   # unlit neighbours take a lit texel's value (bilinear filtering at chart edges)
        grow_v, grow_m = np.zeros_like(img), np.zeros_like(have)
        for dy, dx in ((0, -1), (0, 1), (-1, 0), (1, 0)):   # from the left / right / above / below neighbour
            src_m = np.zeros_like(have)
            src_v = np.zeros_like(img)
            ys0, ys1 = max(0, dy), h + min(0, dy)
            xs0, xs1 = max(0, dx), w + min(0, dx)
            src_m[ys0:ys1, xs0:xs1] = have[ys0 - dy:ys1 - dy, xs0 - dx:xs1 - dx]
            src_v[ys0:ys1, xs0:xs1] = img[ys0 - dy:ys1 - dy, xs0 - dx:xs1 - dx]
            take = src_m & ~have & ~grow_m
            grow_v[take] = src_v[take]
            grow_m |= take
        img[grow_m] = grow_v[grow_m]
        have |= grow_m
    flat, fm = img.reshape(-1, 3), have.ravel()
    return {int(k): flat[k].tolist() for k in np.nonzero(fm)[0]}


def stage_triangles(models):
    """every triangle of the stage's models (LP2 MOD, lp1_mod.Lp2Model) -> (M, 3, 3) cm; triangle-list meshes"""
    import struct
    out = []
    for mdl in models:
        for me in mdl.meshes:
            idx = np.asarray(mdl.indices[me["istart"]:me["istart"] + me["icount"]], np.int64)
            if len(idx) < 3:
                continue
            idx = idx[:len(idx) // 3 * 3]
            ks = np.unique(idx)
            pos = np.array([struct.unpack_from("<3f", mdl.vb, me["voff"] + me["stride"] * int(k)) for k in ks])
            remap = np.searchsorted(ks, idx)
            out.append(pos[remap].reshape(-1, 3, 3))
    return np.concatenate(out) if out else np.zeros((0, 3, 3))
