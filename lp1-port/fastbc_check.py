r"""Check fastbc.py against stage_mod.py's pure-Python originals (FastConv, 2026-12-04): byte-identical outputs.

    python fastbc_check.py [stage ...] [--lp1 <folder with <stage>.arc>] [--max N]

Converts each stage's LP1 lightmaps / textures with lp1_tex.convert (in memory) and compares, per texture:
bake_lightmap (plain, with an _OM, with a point-light add), decode_grey, _lm_peak, max_alpha, alpha_profile,
alpha_am_tex, bgra_to_bc1, plus point_light_adds on synthetic triangles. Writes nothing. Exit 1 on any difference.
"""
import argparse, os, random, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import numpy as np
import mtlib, lp1_tex, fastbc
import stage_mod as sm

PY = {}


def py_funcs():
    """the pure-Python originals (stage_mod may already route to fastbc)"""
    return dict(bake=getattr(sm, "_py_bake_lightmap", sm.bake_lightmap), grey=getattr(sm, "_py_decode_grey", sm.decode_grey),
                peak=getattr(sm, "_py_lm_peak", sm._lm_peak), maxa=getattr(sm, "_py_max_alpha", sm.max_alpha),
                prof=getattr(sm, "_py_alpha_profile", sm.alpha_profile), am=getattr(sm, "_py_alpha_am_tex", sm.alpha_am_tex),
                bgra=getattr(sm, "_py_bgra_to_bc1", sm.bgra_to_bc1), pla=getattr(sm, "_py_point_light_adds", sm.point_light_adds))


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
                t0 = time.perf_counter(); y = fastbc.bake_lightmap(raw, *args); tnp += time.perf_counter() - t0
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
