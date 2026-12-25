r"""Check fastbc.py against stage_mod.py's pure-Python originals (FastConv, 2026-12-04): byte-identical outputs.

    python fastbc_check.py [stage ...] [--lp1 <folder with <stage>.arc>] [--max N]

Converts each stage's LP1 lightmaps / textures with lp1_tex.convert (in memory) and compares, per texture:
bake_lightmap (plain, with an _OM, with a point-light add), decode_grey, _lm_peak, max_alpha, alpha_profile,
alpha_am_tex, bgra_to_bc1, plus point_light_adds on synthetic triangles. encode_bc7 (against its first version) and
bakecache.py on made-up data. Writes nothing. Exit 1 on any difference.
"""
import argparse, os, random, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import numpy as np
import lpcio, mtlib, lp1_tex, fastbc
import stage_mod as sm

PY = {}


def py_funcs():
    """the pure-Python originals (stage_mod may already route to fastbc)"""
    return dict(bake=getattr(sm, "_py_bake_lightmap", sm.bake_lightmap), grey=getattr(sm, "_py_decode_grey", sm.decode_grey),
                peak=getattr(sm, "_py_lm_peak", sm._lm_peak), maxa=getattr(sm, "_py_max_alpha", sm.max_alpha),
                prof=getattr(sm, "_py_alpha_profile", sm.alpha_profile), am=getattr(sm, "_py_alpha_am_tex", sm.alpha_am_tex),
                bgra=getattr(sm, "_py_bgra_to_bc1", sm.bgra_to_bc1), pla=getattr(sm, "_py_point_light_adds", sm.point_light_adds))


def bc7_reference(px):
    """fastbc.encode_bc7 as it was until 2026-12-24 (Look7's own version, one array per try); same blocks wanted"""
    W = fastbc._W4
    px = np.clip(np.asarray(px, dtype=np.float32), 0, 255)
    n = len(px)
    mean = px.mean(axis=1, keepdims=True)
    d = px - mean
    cov = np.einsum("nik,nil->nkl", d, d)
    ax = np.full((n, 3), 0.577, np.float32)
    for _ in range(6):
        ax = np.einsum("nkl,nl->nk", cov, ax) + 1e-6
        ax /= np.linalg.norm(ax, axis=1, keepdims=True)
    t = np.einsum("nik,nk->ni", d, ax)
    e0 = mean[:, 0] + ax * t.min(axis=1, keepdims=True)
    e1 = mean[:, 0] + ax * t.max(axis=1, keepdims=True)
    best = None
    for _ in range(2):
        for p0 in (0, 1):
            for p1 in (0, 1):
                q0 = np.clip(np.round((e0 - p0) / 2), 0, 127)
                q1 = np.clip(np.round((e1 - p1) / 2), 0, 127)
                a, b = q0 * 2 + p0, q1 * 2 + p1
                pal = np.floor(((64 - W)[None, :, None] * a[:, None] + W[None, :, None] * b[:, None] + 32) / 64)
                err = ((px[:, :, None] - pal[:, None]) ** 2).sum(axis=3)
                i = err.argmin(axis=2)
                e = np.take_along_axis(err, i[:, :, None], axis=2)[:, :, 0].sum(axis=1)
                cur = (e, q0, q1, np.full(n, p0), np.full(n, p1), i)
                if best is None:
                    best = cur
                else:
                    m = e < best[0]
                    best = tuple(np.where(m.reshape((n,) + (1,) * (x.ndim - 1)), x, y) for x, y in zip(cur, best))
        w = W[best[5]] / 64
        aa, bb, ab = ((1 - w) ** 2).sum(1), (w * w).sum(1), ((1 - w) * w).sum(1)
        det = aa * bb - ab * ab
        ok = det > 1e-3
        x0 = np.einsum("ni,nik->nk", 1 - w, px)
        x1 = np.einsum("ni,nik->nk", w, px)
        dv = np.where(ok, det, 1)[:, None]
        e0 = np.where(ok[:, None], (bb[:, None] * x0 - ab[:, None] * x1) / dv, e0)
        e1 = np.where(ok[:, None], (aa[:, None] * x1 - ab[:, None] * x0) / dv, e1)
    _, q0, q1, p0, p1, idx = best
    sw = idx[:, 0] >= 8
    out = bytearray()
    for k in range(n):
        x, y, bx, by, ii = (q1[k], q0[k], p1[k], p0[k], 15 - idx[k]) if sw[k] else (q0[k], q1[k], p0[k], p1[k], idx[k])
        v, pos = 0x40, 7
        for c in range(3):
            v |= int(x[c]) << pos | int(y[c]) << (pos + 7)
            pos += 14
        v |= 127 << 49 | 127 << 56 | int(bx) << 63 | int(by) << 64 | int(ii[0]) << 65
        for j in range(1, 16):
            v |= int(ii[j]) << (64 + 4 * j)
        out += v.to_bytes(16, "little")
    return bytes(out)


def check_bc7(same):
    """odd block counts (one block, around the chunk size) and hard cases: flat, black, over range, steps, noise"""
    rng = np.random.default_rng(7)
    sets = [("noise", rng.uniform(-20, 300, (5000, 16, 3))), ("dim", rng.uniform(0, 9, (4097, 16, 3))),
            ("flat", np.repeat(rng.uniform(0, 255, (2049, 1, 3)), 16, axis=1)), ("black", np.zeros((3, 16, 3))),
            ("two tones", np.where(rng.random((2048, 16, 1)) < 0.5, 12.0, 200.0) * rng.uniform(0, 1.2, (2048, 1, 3))),
            ("one", rng.uniform(0, 255, (1, 16, 3))), ("ints", rng.integers(0, 256, (2047, 16, 3)))]
    for name, px in sets:
        same("encode_bc7 %s (%d blocks)" % (name, len(px)), bc7_reference(px), fastbc.encode_bc7(px))


def check_cache(same):
    """bakecache: a hit gives the made bytes; any other argument, a damaged entry or no folder bakes again"""
    import bakecache, tempfile
    old = os.environ.get("LPC_BAKE_CACHE")
    with tempfile.TemporaryDirectory() as d:
        os.environ["LPC_BAKE_CACHE"] = d
        n = []

        def make(v):
            return lambda: (n.append(1), v)[1]

        me = os.path.abspath(__file__)
        arg = (b"src", 1.25, None, 0.9, {3: [1.0, 2.0, 3.0]}, True)
        same("cache: first", bakecache.get("t", me, arg, make(b"A" * 99)), b"A" * 99)
        same("cache: hit", bakecache.get("t", me, arg, make(b"B")), b"A" * 99)
        for i, other in enumerate(((b"srd",) + arg[1:], (b"src", 1.250001) + arg[2:], (b"src", 1.25, (1, 1, np.zeros(1))) + arg[3:],
                                   arg[:3] + (0.8,) + arg[4:], arg[:4] + ({3: [1.0, 2.0, 3.5]},) + arg[5:], arg[:5] + (False,))):
            same("cache: other argument %d" % i, bakecache.get("t", me, other, make(b"C%d" % i)), b"C%d" % i)
        same("cache: other kind", bakecache.get("u", me, arg, make(b"D")), b"D")
        same("cache: other code", bakecache.get("t", fastbc.__file__, arg, make(b"E")), b"E")
        p = bakecache._path(d, bakecache.key("t", me, arg))
        with open(p, "rb") as f:
            raw = f.read()
        with lpcio.open(p, "wb") as f:
            f.write(raw[:60] + b"x" + raw[61:])
        same("cache: damaged entry", bakecache.get("t", me, arg, make(b"F")), b"F")
        same("cache: written again", bakecache.get("t", me, arg, make(b"G")), b"F")
        k = len(n)
        same("cache: unknown argument", bakecache.get("t", me, (object(),), make(b"H")), b"H")
        os.environ["LPC_BAKE_CACHE"] = os.path.join(p, "no-folder")
        same("cache: folder not writable", bakecache.get("t", me, arg, make(b"I")), b"I")
        os.environ["LPC_BAKE_CACHE"] = "0"
        same("cache: off", bakecache.get("t", me, arg, make(b"J")), b"J")
        same("cache: baked each time", str(len(n) - k), "3")
    if old is None:
        os.environ.pop("LPC_BAKE_CACHE", None)
    else:
        os.environ["LPC_BAKE_CACHE"] = old


def synth_tris(rng, w, h, n):
    P, N, UV = [], [], []
    for _ in range(n):
        c = [rng.uniform(-2000, 2000) for _ in range(3)]
        Pt = tuple(tuple(c[i] + rng.uniform(-300, 300) for i in range(3)) for _ in range(3))
        Nt = tuple(tuple((rng.randrange(256) - 127) / 127.0 for _ in range(3)) for _ in range(3))
        u0, v0 = rng.random(), rng.random()
        s = rng.choice((0.002, 0.02, 0.1))
        UVt = [(min(1.2, max(-0.2, u0 + rng.uniform(-s, s))), min(1.2, max(-0.2, v0 + rng.uniform(-s, s)))) for _ in range(3)]
        k = rng.randrange(6)
        if k == 0:                                   # horizontal / vertical edges (an affine coefficient is 0)
            UVt[1] = (UVt[1][0], UVt[0][1])
            UVt[2] = (UVt[0][0], UVt[2][1])
        elif k == 1:                                 # sliver: the third vertex almost on the first edge
            t_ = rng.random()
            UVt[2] = (UVt[0][0] + t_ * (UVt[1][0] - UVt[0][0]) + 1e-5, UVt[0][1] + t_ * (UVt[1][1] - UVt[0][1]))
        elif k == 2:                                 # big: half the map
            UVt = [(rng.random(), rng.random()) for _ in range(3)]
        UVt = tuple(UVt)
        P.append(Pt); N.append(Nt); UV.append(UVt)
    return list(zip(P, N, UV))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*", default=["s111", "s223", "s104"])
    ap.add_argument("--lp1", default=os.path.join(mtlib.ROOT, "source-files", "LP1"))
    ap.add_argument("--max", type=int, default=40, help="textures per stage per test (0 = all)")
    a = ap.parse_args()
    f = py_funcs()
    bad = 0
    tpy = tnp = 0.0

    def same(what, x, y):
        nonlocal bad
        if isinstance(x, tuple) and len(x) == 3 and not isinstance(x[2], (int, float)):
            x = (x[0], x[1], list(x[2]))
            y = (y[0], y[1], [int(v) for v in y[2]])
        if x != y:
            bad += 1
            print("DIFFERS", what)

    check_bc7(same)
    check_cache(same)
    rng = random.Random(7)
    for st in a.stages:
        arc = mtlib.Arc(os.path.join(a.lp1, st + ".arc"))
        texs = []
        for e in arc.entries:
            if e.type != mtlib.lp1_type_id("rTexture"):
                continue
            try:
                out, info = lp1_tex.convert(e.data, e.name)
            except Exception:
                continue
            texs.append((e.name, out, info))
        lms = [t for t in texs if "_LM" in t[0].upper() and t[2]["lp2_format"] in (32, 19, 25) and t[2]["faces"] == 1]
        bc3 = [t for t in texs if t[2]["lp2_format"] in (31, 32, 23) and t[2]["faces"] == 1]
        oms = [t for t in texs if "_OM" in t[0].upper()]
        bgra = [t for t in texs if t[2]["lp2_format"] == lp1_tex.FMT_BGRA8]
        cap = (lambda L: L[:a.max]) if a.max else (lambda L: L)
        print(st, len(texs), "textures,", len(lms), "lightmaps,", len(oms), "_OM,", len(bgra), "BGRA8")
        for name, raw, info in cap(lms):
            om = None
            if oms:
                og = oms[rng.randrange(len(oms))][1]
                t0 = time.perf_counter(); om_py = f["grey"](og); tpy += time.perf_counter() - t0
                t0 = time.perf_counter(); om_np = fastbc.decode_grey(og); tnp += time.perf_counter() - t0
                same("decode_grey " + name, om_py, om_np)
                om = om_py
            b, c = struct.unpack_from("<II", raw, 8)
            w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
            sc = rng.uniform(0.8, 2.0)
            add = {}
            for _ in range(min(w * h, 2000)):
                add[rng.randrange(w * h)] = [rng.uniform(0, 0.6) for _ in range(3)]
            for args in ((sc,), (sc, om, 0.9), (sc, None, 0.0, add), (sc, om, 0.7, add)):
                t0 = time.perf_counter(); x = f["bake"](raw, *args); tpy += time.perf_counter() - t0
                t0 = time.perf_counter(); y = fastbc._bake_lightmap(raw, *args); tnp += time.perf_counter() - t0
                same("bake_lightmap %s %d args" % (name, len(args)), x, y)
            for blend in (0.0, 0.8):
                same("lm_peak " + name, f["peak"](raw, sc, om, blend), fastbc.lm_peak(raw, sc, om, blend))
            if info["lp2_format"] == 32:
                same("max_alpha " + name, f["maxa"](raw), fastbc.max_alpha(raw))
        for name, raw, info in cap(bc3):
            same("alpha_profile " + name, f["prof"](raw), sm.alpha_profile(raw))
            same("alpha_am_tex " + name, f["am"](raw), sm.alpha_am_tex(raw))
        for name, raw, info in bgra:
            if info["faces"] == 1:
                same("bgra_to_bc1 " + name, f["bgra"](raw), sm.bgra_to_bc1(raw))
    # point lights on synthetic triangles (both falloffs; lights near and far)
    for falloff in (2.0, 1.0):
        sm.POINT_LIGHT_FALLOFF = falloff
        for w, h, n in ((64, 64, 40), (256, 128, 300), (512, 512, 200), (1024, 1024, 60)):
            tris = synth_tris(rng, w, h, n)
            lights = [((rng.uniform(-2000, 2000), rng.uniform(-2000, 2000), rng.uniform(-2000, 2000)),
                       (rng.uniform(0, 3), rng.uniform(0, 3), rng.uniform(0, 3)), rng.choice((0.0, 200.0)), rng.uniform(800, 4000))
                      for _ in range(6)]
            t0 = time.perf_counter(); d = f["pla"]((w, h), tris, lights); tpy += time.perf_counter() - t0
            t0 = time.perf_counter()
            P = np.array([t[0] for t in tris], dtype=np.float64)
            N = np.array([t[1] for t in tris], dtype=np.float64)
            UV = np.array([t[2] for t in tris], dtype=np.float64)
            av, am = fastbc.point_light_adds((w, h), P, N, UV, lights, falloff)
            tnp += time.perf_counter() - t0
            keys = sorted(d)
            ok = keys == list(np.nonzero(am)[0]) and all(list(av[k]) == d[k] for k in keys)
            print("point_light_adds %dx%d %d tris falloff %g: %d texels %s" % (w, h, n, falloff, len(d), "identical" if ok else "DIFFERS"))
            bad += not ok
    print("pure Python %.1f s, numpy %.1f s" % (tpy, tnp))
    print("ALL IDENTICAL" if not bad else "%d DIFFERENCES" % bad)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
