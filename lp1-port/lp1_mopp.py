#!/usr/bin/env python3
# Portions adapted from lp2-mapedit (https://github.com/FlawedOberron/lp2-mapedit), tools/hkpack.py, tools/lp2mopp.py
# and tools/lp2havok.py, commit 1d8b666:
#   MIT License. Copyright (c) 2026 FlawedOberron
#   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
#   documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
#   rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
#   persons to whom the Software is furnished to do so, subject to the following conditions:
#   The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
#   Software.
#   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
#   WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
#   COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
#   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
# (notes	hird-party.md; our changes: one module, renamed hk_read / hav_read / hav_write, our CLI and broadphase step.)
r"""LP1 stage Havok physics (havokdata\havNNN, Havok 4 packfile) -> LP2 area rHkCollision (Havok 6.6) with ONE fixed
body and a MOPP tree, instead of lp1_hkx.py's chunked bodies built from the bullet SBC (Map, 2026-11-25).

  python lp1_mopp.py hav <stage> <out.hkx> [--rebuild]   LP1's own havNNN mesh + LP1's MOPP (or a rebuilt one)
  python lp1_mopp.py sbc <out.hkx> <lp1 sbc ...>          triangles of SBC files (lp1_hkx.triangles_of) + a new MOPP
  python lp1_mopp.py check <file.hkx|LP1 hav>             mesh / MOPP summary; every triangle found by a MOPP query

Facts (lp2-mapedit, verified here by check): LP1's and LP2's map physics are the same shape tree (one fixed rigid body,
hkMoppBvTreeShape -> hkSimpleMeshShape + hkMoppCode, metres, Y up, stage space); MOPP bytecode is the same in Havok 4
and 6.6, so LP1's own code can be copied. The writer keeps every template object (hava601) and swaps the mesh and
the MOPP. Template: lp1_hkx.TEMPLATE. The broadphase is widened like lp1_hkx.build for stages beyond +-500 m.
"""
import os, struct, sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

FULL = (1 << 24) - 1
TOL = 0.1    # metres each triangle's box grows by (shape radius, queries' own slack)


# ---------------------------------------------------------------- adapted: lp2-mapedit tools/hkpack.py
def hk_read(b):
    magic = b[:8]
    if magic != bytes.fromhex("57e0e05710c0c010"):
        raise ValueError("not a Havok packfile")
    E = "<" if b[0x11] else ">"  # layout rules: little endian (0 on Xbox 360)
    ver, = struct.unpack_from(E + "I", b, 0x0C)
    nsec, = struct.unpack_from(E + "I", b, 0x14)
    hsize = 0x30
    secs = []
    for i in range(nsec):
        o = 0x40 + i * hsize
        tag = b[o:o + 19].split(b"\0")[0].decode()
        start, lf, gf, vf, ex, im, end = struct.unpack_from(E + "7I", b, o + 20)
        secs.append(dict(tag=tag, start=start, local=lf, glob=gf, virt=vf, exports=ex, imports=im, end=end))
    def pairs(s, a, z, n):
        out = []
        for o in range(s["start"] + a, min(s["start"] + z, len(b) - 4 * n + 1), 4 * n):
            v = struct.unpack_from(f"{E}{n}I", b, o)
            if v[0] != 0xFFFFFFFF:
                out.append(v)
        return out
    for s in secs:
        s["locals"] = pairs(s, s["local"], s["glob"], 2)
        s["globals"] = pairs(s, s["glob"], s["virt"], 3)
        # v2 (Havok 4) marks absent tables with -1: the virtual fixups then run to the next present offset
        vend = next(x for x in (s["exports"], s["imports"], s["end"]) if x != 0xFFFFFFFF)
        s["virtuals"] = pairs(s, s["virt"], vend, 3)
    names = secs[0]
    def cname(sec, off):
        o = secs[sec]["start"] + off
        return b[o:b.index(b"\0", o)].decode()
    data = next(s for s in secs if s["tag"] == "__data__")
    objs = sorted((src, cname(sec, off)) for src, sec, off in data["virtuals"])
    return dict(E=E, version=ver, sections=secs, objects=objs, data=data)


# ---------------------------------------------------------------- adapted: lp2-mapedit tools/lp2mopp.py
def build(verts, tris):
    """verts (n, 3) metres, tris (m, 3) indices -> (info (x, y, z, scale), code bytes)"""
    V = np.asarray(verts, np.float64).reshape(-1, 3)
    T = np.asarray(tris, np.int64).reshape(-1, 3)
    P = V[T]
    lo_m, hi_m = P.min(1) - TOL, P.max(1) + TOL
    off = lo_m.min(0) - 0.01
    scale = FULL / ((hi_m.max(0) - off).max() + 0.01)
    lo = np.clip(np.floor((lo_m - off) * scale), 0, FULL).astype(np.int64)
    hi = np.clip(np.floor((hi_m - off) * scale), 0, FULL).astype(np.int64)
    cen = lo + hi

    def term(i):
        if i < 32:
            return bytes([0x30 + i])
        n = 1 if i < 0x100 else 2 if i < 0x10000 else 3
        return bytes([0x4F + n]) + i.to_bytes(n, "big")

    def bounds(vl, vh):
        return b"".join(bytes([0x26 + a, int(vl[:, a].min()), int(vh[:, a].max())]) for a in range(3))

    def emit(idx, o, s):
        vl, vh = (lo[idx] - o) >> s, (hi[idx] - o) >> s
        if len(idx) == 1:
            return term(int(idx[0]))
        mn, span = vl.min(0), (vh.max(0) - vl.min(0) + 1).max()
        k = 0
        while k < 4 and k < s and span << (k + 1) <= 256:
            k += 1
        if k:   # zoom in: more precision for this subtree
            return bounds(vl, vh) + bytes([k, *(int(x) for x in mn)]) + emit(idx, o + (mn << s), s - k)
        c = cen[idx]
        ax = int(np.argmax(c.max(0) - c.min(0)))
        idx = idx[np.argsort(c[:, ax], kind="stable")]
        h = len(idx) // 2
        L, R = idx[:h], idx[h:]
        a, b = int(((hi[L, ax] - o[ax]) >> s).max()), int(((lo[R, ax] - o[ax]) >> s).min())
        head = bounds(vl, vh) if len(idx) <= 4 else b""
        lc, rc = emit(L, o, s), emit(R, o, s)
        if len(lc) <= 0xFF:
            return head + bytes([0x10 + ax, a, b, len(lc)]) + lc + rc
        jl = b"\x06" + len(rc).to_bytes(2, "big") if len(rc) <= 0xFFFF else b"\x07" + len(rc).to_bytes(3, "big")
        return head + bytes([0x10 + ax, a, b, len(jl)]) + jl + rc + lc

    sys.setrecursionlimit(10000)
    idx = np.arange(len(T))
    o = np.zeros(3, np.int64)
    root = bounds((lo - o) >> 16, (hi - o) >> 16)
    return (float(off[0]), float(off[1]), float(off[2]), float(scale)), root + emit(idx, o, 16)


def query(code, q):
    """terminals a quantised point q (x, y, z) reaches"""
    out, stack = set(), [(0, 0, (0, 0, 0), 16)]
    while stack:
        pc, base, o, s = stack.pop()
        while True:
            op = code[pc]
            v = lambda a: (q[a] - o[a]) >> s
            if 0x01 <= op <= 0x04:
                o = tuple(o[i] + (code[pc + 1 + i] << s) for i in range(3))
                s -= op
                pc += 4
            elif op in (5, 6, 7):
                n = op - 4
                pc += 1 + n + int.from_bytes(code[pc + 1:pc + 1 + n], "big")
            elif op in (9, 10):
                n = op - 8
                base += int.from_bytes(code[pc + 1:pc + 1 + n], "big")
                pc += 1 + n
            elif op == 0x0B:
                base = int.from_bytes(code[pc + 1:pc + 5], "big")
                pc += 5
            elif 0x10 <= op <= 0x1C:
                if op <= 0x12:
                    x = v(op - 0x10)
                    go_l, go_r = x <= code[pc + 1], x >= code[pc + 2]
                else:
                    go_l = go_r = True     # diagonal: both (a superset is still a correct check)
                if go_r:
                    stack.append((pc + 4 + code[pc + 3], base, o, s))
                if not go_l:
                    break
                pc += 4
            elif 0x20 <= op <= 0x22:
                stack.append((pc + 3 + code[pc + 2], base, o, s))
                pc += 3
            elif 0x23 <= op <= 0x25:
                x = v(op - 0x23)
                if x >= code[pc + 2]:
                    stack.append((pc + 7 + int.from_bytes(code[pc + 5:pc + 7], "big"), base, o, s))
                if x > code[pc + 1]:
                    break
                pc += 7 + int.from_bytes(code[pc + 3:pc + 5], "big")
            elif 0x26 <= op <= 0x28:
                x = v(op - 0x26)
                if x < code[pc + 1] or x > code[pc + 2]:
                    break
                pc += 3
            elif 0x30 <= op <= 0x4F:
                out.add(base + op - 0x30)
                break
            elif 0x50 <= op <= 0x53:
                n = op - 0x4F
                out.add(base + int.from_bytes(code[pc + 1:pc + 1 + n], "big"))
                break
            else:
                raise ValueError(f"unknown MOPP opcode {op:#x} at {pc}")
    return out


def check(verts, tris, info, code, sample=None):
    """(found, tested): queries at triangle centroids that reach their own triangle"""
    V = np.asarray(verts, np.float64).reshape(-1, 3)
    T = np.asarray(tris, np.int64).reshape(-1, 3)
    ids = range(len(T)) if sample is None else np.random.default_rng(1).choice(len(T), min(sample, len(T)), replace=False)
    found = 0
    for i in ids:
        q = tuple(int(x) for x in np.floor((V[T[i]].mean(0) - info[:3]) * info[3]))
        found += int(i) in query(code, q)
    return found, len(ids)


# ---------------------------------------------------------------- adapted: lp2-mapedit tools/lp2havok.py
def obj(p, cls):
    return next(o for o, c in p["objects"] if c == cls)


def arr(b, at, E="<"):
    return struct.unpack_from(E + "I", b, at + 4)[0]  # hkArray: ptr, size, capacity | flags


def pad16(x, fill=b"\0"):
    return x + fill * (-len(x) % 16)


def hav_read(b):
    """an LP1 (v2) or LP2 (v7) physics file -> (vertices [(x, y, z)], triangles [(a, b, c)], MOPP info, code)"""
    p = hk_read(b)
    E, d = p["E"], p["data"]["start"]  # Colonies maps only exist as Xbox 360 (big-endian) files
    if p["version"] == 2:
        m = d + obj(p, "hkSimpleMeshShape")
        nv, nt, vo, ts = arr(b, m + 0x10, E), arr(b, m + 0x1C, E), m + 0x40, 12
        c = d + obj(p, "hkMoppCode")
    else:
        m = d + obj(p, "hkpSimpleMeshShape")
        nv, nt, vo, ts = arr(b, m + 0x18, E), arr(b, m + 0x24, E), m + 0x50, 16
        c = d + obj(p, "hkpMoppCode")
    verts = [struct.unpack_from(E + "3f", b, vo + 16 * i) for i in range(nv)]
    tris = [struct.unpack_from(E + "3i", b, vo + 16 * nv + ts * i) for i in range(nt)]
    info = struct.unpack_from(E + "4f", b, c + 0x10)
    code = bytes(b[c + 0x30:c + 0x30 + arr(b, c + 0x20, E)])
    if tris and max(max(x) for x in tris) >= nv:
        raise SystemExit("triangle index out of range: layout guess is wrong")
    return verts, tris, info, code


def hav_write(t, verts, tris, info, code):
    """the LP2 template file t with this mesh and MOPP -> bytes"""
    pt = hk_read(t)
    if pt["version"] < 6:
        raise SystemExit("expected an LP2 (v7) template")
    dt = pt["data"]["start"]
    objs_t = [c for _, c in pt["objects"]]
    if objs_t[-2:] != ["hkpMoppCode", "hkpSimpleMeshShape"]:
        raise SystemExit(f"template objects end with {objs_t[-2:]}, expected MOPP code then the mesh")
    nv, nt = len(verts), len(tris)
    vbytes = b"".join(struct.pack("<4f", *v[:3], 0) for v in verts)

    # template objects up to the MOPP code stay as they are (the BV tree's code info copy is 0 in the
    # stock files: filled in at load)
    code_at = obj(pt, "hkpMoppCode")
    head = bytes(t[dt:dt + code_at])
    # MOPP code object
    cobj = bytearray(t[dt + code_at:dt + code_at + 0x30])
    cobj[0x10:0x20] = struct.pack("<4f", *info)
    struct.pack_into("<II", cobj, 0x24, len(code), len(code) | 0xC0000000)
    cobj[0x2C] = 2
    mopp = pad16(bytes(cobj) + code)
    mesh_at = code_at + len(mopp)
    # mesh object
    mt = obj(pt, "hkpSimpleMeshShape")
    mobj = bytearray(t[dt + mt:dt + mt + 0x50])
    struct.pack_into("<II", mobj, 0x1C, nv, nv | 0xC0000000)
    struct.pack_into("<II", mobj, 0x28, nt, nt | 0xC0000000)
    tri_bytes = b"".join(struct.pack("<3iH2x", *x, 0) for x in tris)
    mesh = bytes(mobj) + vbytes + tri_bytes
    data = pad16(bytes(head) + mopp + mesh)

    # fixups: template ones before the MOPP code keep their offsets; the code / mesh ones move
    sec = pt["data"]
    locals_ = [(s, d) for s, d in sec["locals"] if s < code_at]
    locals_ += [(code_at + 0x20, code_at + 0x30), (mesh_at + 0x18, mesh_at + 0x50), (mesh_at + 0x24, mesh_at + 0x50 + 16 * nv)]
    globals_ = [(s, ds, mesh_at if (ds == 2 and d == mt) else d) for s, ds, d in sec["globals"]]
    virt = []
    for s, cs, co in sec["virtuals"]:
        virt.append((mesh_at if s == mt else s, cs, co))
    lf = pad16(b"".join(struct.pack("<2I", *x) for x in locals_), b"\xff")
    gf = pad16(b"".join(struct.pack("<3I", *x) for x in globals_), b"\xff")
    vf = pad16(b"".join(struct.pack("<3I", *x) for x in virt), b"\xff")
    body = data + lf + gf + vf
    o_lf = len(data)
    o_gf, o_vf = o_lf + len(lf), o_lf + len(lf) + len(gf)
    end = len(body)

    out = bytearray(t[:dt]) + body
    idx = [s["tag"] for s in pt["sections"]].index("__data__")
    h = 0x40 + idx * 0x30 + 20
    struct.pack_into("<7I", out, h, dt, o_lf, o_gf, o_vf, end, end, end)
    hk_read(bytes(out))  # self-check: it reads back
    return bytes(out)


# ---------------------------------------------------------------- ours
def widen_broadphase(hkx, verts_m):
    """hava601's hkpWorldCinfo broadphase is +-500 m (data +0xB0 / +0xC0, lp1_hkx.T_WCINFO + 0x30 / 0x40)"""
    import lp1_hkx
    p = hk_read(hkx)
    at = p["data"]["start"] + obj(p, "hkpWorldCinfo") + 0x30
    lo, hi = struct.unpack_from("<3f", hkx, at), struct.unpack_from("<3f", hkx, at + 0x10)
    m = float(np.abs(np.asarray(verts_m)).max()) if len(verts_m) else 0.0
    if m > min(min(-x for x in lo), min(hi)) - 10.0:
        b = bytearray(hkx)
        r = float(int(m) + 100)
        struct.pack_into("<3f", b, at, -r, -r, -r)
        struct.pack_into("<3f", b, at + 0x10, r, r, r)
        return bytes(b)
    return hkx


def lp1_hav(stage):
    """LP1's havokdata/havNNN packfile (type 0x3C3D0C05) of a stage archive"""
    import mtlib
    a = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", stage + ".arc"))
    for e in a.entries:
        if e.name.lower().startswith("havokdata" + chr(92) + "hav") and e.data[:8] == bytes.fromhex("57e0e05710c0c010"):
            return e.data
    raise SystemExit("no havokdata packfile in " + stage)


def from_hav(hav, rebuild=False):
    import lp1_hkx
    verts, tris, info, code = hav_read(hav)
    if rebuild:
        info, code = build(verts, tris)
    out = hav_write(open(lp1_hkx.TEMPLATE, "rb").read(), verts, tris, info, code)
    return widen_broadphase(out, verts), (verts, tris, info, code)


def from_triangles(tris_cm, verts_cm):
    import lp1_hkx
    verts = [tuple(c * 0.01 for c in v[:3]) for v in verts_cm]
    info, code = build(verts, tris_cm)
    out = hav_write(open(lp1_hkx.TEMPLATE, "rb").read(), verts, [tuple(t) for t in tris_cm], info, code)
    return widen_broadphase(out, verts), (verts, tris_cm, info, code)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    if cmd == "check":
        d = open(sys.argv[2], "rb").read()
        verts, tris, info, code = hav_read(d)
        f, n = check(verts, tris, info, code)
        V = np.asarray(verts)
        print(f"{len(verts)} vertices, {len(tris)} triangles, bounds {V.min(0).round(1)} .. {V.max(0).round(1)} m, "
              f"MOPP {len(code)} bytes: {f} of {n} triangles found")
        raise SystemExit(0 if f == n else 1)
    if cmd == "hav":
        out, (verts, tris, info, code) = from_hav(lp1_hav(sys.argv[2]), "--rebuild" in sys.argv)
        dst = sys.argv[3]
    elif cmd == "sbc":
        import lp1_hkx
        dst = sys.argv[2]
        t, v = lp1_hkx.triangles_of([open(f, "rb").read() for f in sys.argv[3:]])
        out, (verts, tris, info, code) = from_triangles(t, v)
    else:
        raise SystemExit(__doc__)
    f, n = check(verts, tris, info, code)
    if f != n:
        raise SystemExit(f"MOPP check failed: {f} of {n} triangles found")
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    tmp = dst + ".tmp"
    open(tmp, "wb").write(out)
    os.replace(tmp, dst)   # never writes through a hard link into game\LP2
    print(f"{dst}: {len(verts)} vertices, {len(tris)} triangles, MOPP {len(code)} bytes ({f} of {n} found), {len(out)} bytes")


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
