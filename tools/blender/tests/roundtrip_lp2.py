"""Round-trip test of the add-on's LP2 MOD code over the player's own LP2 models (no Blender needed).

  python roundtrip_lp2.py <nativePC folder or .arc> [...] [--limit N] [--only substr] [--verbose]

For every rModel (deduplicated by name + size):
  A  raw:     Model(d).encode() == d
  B  hints:   decode -> build with every vertex's own bytes as hint == d
  C  blender: values pushed through what Blender stores (metres, z-up float32, unit normals, flipped float32 uv,
              weights as an unordered float32 dict) -> build with hints == d    (what an unmodified import/export gives)
  D  fresh:   the same values, NO hints (as if every vertex were edited) -> a valid model whose decode matches the
              original within the quantisation step (positions, normals, uv, weights)
Writes nothing. Exit code 1 if A, B or C fail anywhere.
"""
import collections, math, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "io_lostplanet", "formats"))
import arc, mod2, layouts

f32 = mod2.f32


def models(paths):
    seen = set()
    for p in paths:
        files = []
        if os.path.isdir(p):
            for dp, dn, fn in os.walk(p):
                if os.sep + "lpc" in dp + os.sep:
                    continue
                files += [os.path.join(dp, f) for f in fn if f.lower().endswith((".arc", ".mod"))]
        else:
            files.append(p)
        for f in sorted(files):
            if f.lower().endswith(".mod"):
                d = open(f, "rb").read()
                yield f, d
                continue
            try:
                a = arc.Arc(f)
            except (ValueError, OSError):
                continue
            for e in a.of_type(arc.T_MODEL2):
                k = (e.name.lower(), e.dsize)
                if k in seen:
                    continue
                seen.add(k)
                yield os.path.basename(f) + "|" + e.name, e.data


def to_blender(v, scale=0.01):
    """What survives a trip through Blender's float32 storage (import transform: x, -z, y; metres)."""
    x, y, z = v["pos"]
    bx, by, bz = f32(x * scale), f32(-z * scale), f32(y * scale)
    out = dict(v)
    out["pos"] = (f32(bx / scale), f32(bz / scale), f32(-by / scale))
    if "nrm" in v:
        n = v["nrm"]
        L = math.sqrt(sum(a * a for a in n)) or 1.0
        out["nrm"] = tuple(f32(a / L) for a in n)
    if "tan" in v:
        out["tan"] = tuple(f32(a) for a in v["tan"])
    if "uv" in v:
        out["uv"] = {k: (f32(u), f32(1.0 - f32(1.0 - vv))) for k, (u, vv) in v["uv"].items()}
    if "skin" in v:
        d = collections.OrderedDict()
        for j, w in v["skin"]:
            if w > 0:
                d[j] = d.get(j, 0.0) + w
        out["skin"] = sorted(((j, f32(w)) for j, w in d.items()), key=lambda x: x[0])   # order lost
    return out


def compare_fresh(orig_prims, d2, q):
    """Decode the fresh build and measure the largest differences against the original values."""
    m2 = mod2.Model(d2)
    p2 = m2.primitives()
    err = collections.Counter()
    worst = collections.defaultdict(float)
    for a, b in zip(orig_prims, p2):
        if a.tris != b.tris:
            err["tris differ"] += 1
        for va, vb in zip(a.verts, b.verts):
            worst["pos"] = max(worst["pos"], max(abs(x - y) for x, y in zip(va["pos"], vb["pos"])))
            if "nrm" in va:
                worst["nrm"] = max(worst["nrm"], max(abs(x - y) for x, y in zip(va["nrm"], vb["nrm"])))
            for k, uv in va.get("uv", {}).items():
                worst["uv"] = max(worst["uv"], max(abs(x - y) for x, y in zip(uv, vb["uv"][k])))
            if "skin" in va:
                da, db = collections.Counter(), collections.Counter()
                sa = sum(w for _, w in va["skin"]) or 1.0
                for j, w in va["skin"]:
                    da[j] += w / sa
                for j, w in vb["skin"]:
                    db[j] += w
                worst["skin"] = max(worst["skin"], max(abs(da[j] - db[j]) for j in set(da) | set(db)))
    return err, worst


def main():
    args = sys.argv[1:]
    limit = int(args[args.index("--limit") + 1]) if "--limit" in args else None
    only = args[args.index("--only") + 1].lower() if "--only" in args else None
    verbose = "--verbose" in args
    paths = [a for i, a in enumerate(args) if not a.startswith("--") and (i == 0 or args[i - 1] not in ("--limit", "--only"))]
    tot = collections.Counter()
    fails = collections.defaultdict(list)
    worst_all = collections.defaultdict(float)
    by_fmt = collections.Counter()
    t0 = time.time()
    n = 0
    for name, d in models(paths):
        if only and only not in name.lower():
            continue
        if limit and n >= limit:
            break
        n += 1
        try:
            m = mod2.Model(d)
        except ValueError as ex:
            tot["skipped (%s)" % str(ex)[:40]] += 1
            continue
        tot["models"] += 1
        tot["skinned" if m.bones else "static"] += 1
        # A
        if m.encode() == d:
            tot["A raw identical"] += 1
        else:
            fails["A"].append(name)
        prims = m.primitives()
        if any(p.layout is None for p in prims):
            fails["unknown layout"].append(name)
            continue
        for p in prims:
            by_fmt[p.layout.name] += 1
        # B
        for p in prims:
            p.unchanged = True
        try:
            b = mod2.build(m, prims)
        except Exception as ex:   # noqa
            fails["B"].append("%s EXC %s" % (name, ex))
            continue
        if b == d:
            tot["B hints identical"] += 1
        else:
            first = next((i for i in range(min(len(b), len(d))) if b[i] != d[i]), min(len(b), len(d)))
            fails["B"].append("%s @0x%x (%d vs %d)" % (name, first, len(b), len(d)))
        # C
        cp = []
        for p in prims:
            q = mod2.Prim()
            q.__dict__.update(p.__dict__) if hasattr(p, "__dict__") else None
            q.rec, q.layout, q.tris, q.run, q.boxes, q.raw = p.rec, p.layout, p.tris, p.run, p.boxes, p.raw
            q.verts = [to_blender(v) for v in p.verts]
            q.unchanged = True
            cp.append(q)
        try:
            c = mod2.build(m, cp)
        except Exception as ex:   # noqa
            fails["C"].append("%s EXC %s" % (name, ex))
            continue
        if c == d:
            tot["C blender identical"] += 1
        else:
            first = next((i for i in range(min(len(c), len(d))) if c[i] != d[i]), min(len(c), len(d)))
            fails["C"].append("%s @0x%x" % (name, first))
        # D
        for q in cp:
            q.raw = None
            q.unchanged = False
        try:
            e = mod2.build(m, cp, qmode="refit")
            err, worst = compare_fresh(prims, e, m.quant())
            for k, v in worst.items():
                worst_all[k] = max(worst_all[k], v)
                if verbose and v > dict(pos=0.5, nrm=0.02, uv=1e-3, skin=0.01)[k]:
                    print("   D %s %s %.4f" % (name, k, v))
            if err:
                fails["D"].append("%s %s" % (name, dict(err)))
            else:
                tot["D fresh valid"] += 1
        except Exception as ex:      # noqa
            fails["D"].append("%s %s" % (name, ex))
        if verbose:
            print(name, "ok" if b == d and c == d else "DIFF")
    print("models read: %d in %.0f s" % (n, time.time() - t0))
    for k, v in sorted(tot.items()):
        print("  %-24s %d" % (k, v))
    print("  D worst differences (fresh encode vs original):",
          {k: round(v, 5) for k, v in worst_all.items()})
    print("  layouts seen:", dict(by_fmt))
    for k, v in fails.items():
        print("FAIL %s: %d" % (k, len(v)))
        for x in v[:12]:
            print("    ", x)
    return 0 if not (fails.get("A") or fails.get("B") or fails.get("C")) else 1


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main())
