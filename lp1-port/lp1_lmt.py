"""LP1 motion lists (rMotionList, LMT v0x28 / 40) -> LP2 LMT v0x38 (Cine, 2026-11-03). Python 3 stdlib only.

  python lp1_lmt.py info <lp1.lmt|arc> [entry]     motions, tracks, compressions
  python lp1_lmt.py convert <lp1.lmt> <out.lmt>    convert one file (bone ids kept, IK goal tracks dropped)
  python lp1_lmt.py selftest                       decode every LP1 demo LMT of Mission 0 + d71003, convert, re-read

Used by lp1_demo.py (cut-scene actors) and free for anyone converting LP1 motions (Ak10: uAk10's own lists).

LMT v0x28 (LostPlanetDX10.exe loader 0x004A5FC0; checked on all Mission 0 demo lists + d71003):
  header   'LMT\\0', u16 0x28, u16 slot count n, u32 motion offset[n] (0 = empty)
  motion   0xC0 bytes: +0 u32 track offset, +4 u32 track count, +8 u32 frame count, +0C s32 loop frame,
           +10 vec4 end translation (WORLD position for cut-scene actors), +20 vec4 end rotation,
           2 event groups of 0x48 at +0x30 / +0x78 (0x40 raw, u32 run count, u32 run offset) - LP2 has 4 at 0x150
  track    0x20 bytes: u8 compression, u8 usage (0 rot, 1 pos, 3 root rot, 4 root pos), u8 joint type (0 / 2 FK;
           5..8, 11..14, 21, 22 = IK goals), u8 bone id (255 = root), f32 weight, u32 buffer size, u32 buffer offset,
           vec4 reference (= first key). No bounds (LP2 adds +0x20 bounds offset: 0x24 per track).
  compressions (numbering differs from LP2's):
    1  vec3 f32 per frame, no frame counts (12 B x frames)                     -> LP2 3 (f32 xyz + u32 frames)
    2  constant vec3 (12 B = reference)                                       -> LP2 1 (constant vec3)
    4  constant quaternion, x y z f32 (12 B; w >= 0 = reference)              -> LP2 2 (constant quat)
    5  Hermite vec3: keys of u8 size, u8 flags, u16 frames (length of the segment that starts at the key),
       f32 x y z, then one f32 per set flag bit: bits 0..2 = start tangent of the segment (x y z), bits 3..5 =
       end tangent of the segment; tangents are d value / d t with t = 0..1 over the segment (checked: median
       tangent / secant 0.96 and 0.92 over 1,388 segments; end tangent of segment k matches the start tangent of
       segment k+1 once both are divided by their lengths). Missing bit = tangent 0.   -> LP2 3, sampled per frame
    6  quaternion, 8 B: two 17-bit angles + a 19-bit length, sign bits, u8 frames (quat6(); LP1 0x004A3EF0)
       -> LP2 6 (re-encoded 4 x s14 / 4096)
"""
import math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
import lpcio
import lmt as lmt2          # work\motion\lmt.py (Kinesis): LP2 v0x38 reader / writer

HDR28, TRACK28 = 0xC0, 0x20
FK_JTYPES = (0, 2)


Q6_ANGLE = 1.1984317097812891e-05     # LP1 0x00C5CEC4 = (pi / 2) / 131071
Q6_C = 1.907352270791307e-06           # LP1 0x00C5CEB8 = 1 / 524287


def quat6(q):
    """LP1 rotation key (compression 6, LostPlanetDX10.exe 0x004A3EF0 case 6): u64 = lo | hi << 32;
    a = lo & 0x1FFFF, b = lo >> 17 | (hi & 3) << 15 (17-bit angles over 0..pi/2), c = (hi >> 2) & 0x7FFFF (19 bits,
    0..1); w = 1 - c^2, s = sqrt(1 - w^2), (x, y, z) = s * (sin a cos b, sin b, cos a cos b); hi bits 21 / 22 / 23
    negate x / y / z; hi >> 24 = frames. (Not LP2's 4 x s14: same number, different code.)"""
    lo, hi = q & 0xFFFFFFFF, q >> 32
    a = (lo & 0x1FFFF) * Q6_ANGLE
    b = ((lo >> 17) | ((hi & 3) << 15)) * Q6_ANGLE
    c = ((hi >> 2) & 0x7FFFF) * Q6_C
    w = 1.0 - c * c
    s = math.sqrt(max(0.0, 1.0 - w * w))
    x, y, z = math.sin(a) * math.cos(b) * s, math.sin(b) * s, math.cos(a) * math.cos(b) * s
    if hi & 0x200000:
        x = -x
    if hi & 0x400000:
        y = -y
    if hi & 0x800000:
        z = -z
    return (x, y, z, w)


def pack6_lp2(q, frames):
    """LP2 compression 6 key: 4 x s14 / 4096 (w in the low bits, then z, y, x) + u8 frames (work/motion/lmt.py)."""
    v = 0
    for k, comp in enumerate((q[3], q[2], q[1], q[0])):
        iv = max(-8192, min(8191, int(round(comp * 4096.0))))
        v |= (iv & 0x3FFF) << (14 * k)
    return struct.pack("<Q", v | (min(255, frames) << 56))


def _pack6_many(qs, ns):
    """pack6_lp2 for a whole track with numpy (FastConv 2026-12-04: same bytes: rint = round() half-even, clamp, the
    same bit layout); None = use pack6_lp2 (no numpy, LPC_PURE_PYTHON=1, or a non-finite value, where round() raises)"""
    if os.environ.get("LPC_PURE_PYTHON") == "1" or not qs:
        return None
    try:
        import numpy as np
    except ImportError:
        return None
    A = np.array(qs, dtype=np.float64).reshape(len(qs), -1)
    if A.shape[1] != 4 or not np.isfinite(A).all():
        return None
    iv = np.clip(np.rint(A[:, ::-1] * 4096.0), -8192, 8191).astype(np.int64)    # w, z, y, x
    v = ((iv & 0x3FFF).astype(np.uint64) << (np.uint64(14) * np.arange(4, dtype=np.uint64))).sum(axis=1, dtype=np.uint64)
    v |= np.minimum(255, np.array(ns, dtype=np.int64)).astype(np.uint64) << np.uint64(56)
    return v.astype("<u8").tobytes()


class Track28:
    __slots__ = ("comp", "usage", "jtype", "bone", "weight", "ref", "buf")

    def keys(self, frames):
        """[(frame, value)]: vec3 (x, y, z) or quat (x, y, z, w); Hermite keys as dicts with tangents."""
        b, c = self.buf, self.comp
        if c == 1:
            return [(i, struct.unpack_from("<3f", b, 12 * i)) for i in range(len(b) // 12)]
        if c == 2:
            return [(0, struct.unpack_from("<3f", b, 0) if len(b) >= 12 else tuple(self.ref[:3]))]
        if c == 4:
            x, y, z = struct.unpack_from("<3f", b, 0) if len(b) >= 12 else self.ref[:3]
            return [(0, (x, y, z, math.sqrt(max(0.0, 1.0 - x * x - y * y - z * z))))]
        if c == 5:
            out, i, f = [], 0, 0
            while i < len(b):
                sz, fl, n = b[i], b[i + 1], struct.unpack_from("<H", b, i + 2)[0]
                v = struct.unpack_from("<3f", b, i + 4)
                t = list(struct.unpack_from("<%df" % bin(fl & 0x3F).count("1"), b, i + 16))
                ts, te = [0.0] * 3, [0.0] * 3
                for a in range(3):
                    if fl & (1 << a):
                        ts[a] = t.pop(0)
                for a in range(3):
                    if fl & (8 << a):
                        te[a] = t.pop(0)
                if sz < 16:
                    raise ValueError("bad Hermite key size %d" % sz)
                out.append((f, dict(v=v, ts=ts, te=te, n=n)))
                f += n
                i += sz
            return out
        if c == 6:
            out, f = [], 0
            for i in range(0, len(b), 8):
                q = struct.unpack_from("<Q", b, i)[0]
                out.append((f, quat6(q)))
                f += q >> 56
            return out
        raise ValueError("LP1 compression %d not known" % c)

    def sample(self, frames):
        """Per-frame values 0 .. frames-1 (vec3 tracks)."""
        ks = self.keys(frames)
        if self.comp == 5:
            out = []
            for k in range(len(ks)):
                f0, a = ks[k]
                if k + 1 < len(ks):
                    b = ks[k + 1][1]
                    n = a["n"]
                    for j in range(n):
                        t = j / float(n)
                        h00, h10 = 2 * t ** 3 - 3 * t * t + 1, t ** 3 - 2 * t * t + t
                        h01, h11 = -2 * t ** 3 + 3 * t * t, t ** 3 - t * t
                        out.append(tuple(h00 * a["v"][c] + h10 * a["ts"][c] + h01 * b["v"][c] + h11 * a["te"][c]
                                         for c in range(3)))
                else:
                    out.append(tuple(a["v"]))
            while len(out) < frames:
                out.append(out[-1])
            return out[:frames]
        if self.comp == 1:
            vals = [v for _, v in ks]
            while len(vals) < frames:
                vals.append(vals[-1])
            return vals[:frames]
        return [ks[0][1]] * frames


class Motion28:
    __slots__ = ("frames", "loop", "end_trans", "end_rot", "events", "tracks")


def load(d):
    """LMT v0x28 bytes -> [Motion28 or None]."""
    if d[:4] != b"LMT\0" or struct.unpack_from("<H", d, 4)[0] != 0x28:
        raise ValueError("not an LP1 LMT v0x28")
    n = struct.unpack_from("<H", d, 6)[0]
    out = []
    for o in struct.unpack_from("<%dI" % n, d, 8):
        if not o:
            out.append(None)
            continue
        m = Motion28()
        to, tc, m.frames, m.loop = struct.unpack_from("<IIIi", d, o)
        m.end_trans = struct.unpack_from("<4f", d, o + 0x10)
        m.end_rot = struct.unpack_from("<4f", d, o + 0x20)
        m.events = []
        for g in (0x30, 0x78):
            ids = d[o + g:o + g + 0x40]
            cnt, eo = struct.unpack_from("<II", d, o + g + 0x40)
            m.events.append((ids, [struct.unpack_from("<II", d, eo + 8 * k) for k in range(cnt)] if eo else None))
        m.tracks = []
        for k in range(tc):
            t = Track28()
            p = to + TRACK28 * k
            t.comp, t.usage, t.jtype, t.bone, t.weight, bs, bo = struct.unpack_from("<BBBBfII", d, p)
            t.ref = struct.unpack_from("<4f", d, p + 0x10)
            t.buf = d[bo:bo + bs] if bs else b""
            m.tracks.append(t)
        out.append(m)
    return out


def _track2(comp, usage, jtype, bone, weight, ref, buf=b"", bounds=b""):
    t = lmt2.Track()
    t.comp, t.usage, t.jtype, t.bone, t.weight = comp, usage, jtype, bone, weight
    t.ref, t.buf, t.bounds, t.src_buf, t.src_bnd = tuple(ref), buf, bounds, None, None
    return t


def convert_track(t, frames, bone_map=None, keep_ik=False):
    """One LP1 track -> LP2 lmt.Track, or None (IK goals unless keep_ik, bones the model doesn't have).
    Cine2 2026-11-07: keep_ik keeps LP1's joint type byte too. LP2 binds the same types (uModel::bindMotionTracks
    0x004F1850: 3/4, 5..10, 0x0B..0x10, 0x1D..0x33 mark the goal's chain bones id+1..id+3 through the remap at
    uModel +0x258), so LP1's VS leg goals (vs04: type 11 on bone 2, 12 on bone 7) drive the legs again; with
    them dropped every VS slid along its root track with its legs still."""
    if t.jtype not in FK_JTYPES and not keep_ik:
        return None
    jt = t.jtype if keep_ik else 0
    bone = t.bone
    if bone_map is not None and bone != 255:
        bone = bone_map.get(bone)
        if bone is None:
            return None
    if t.comp == 6:
        ks = t.keys(frames)
        buf, prev = bytearray(), None
        qs, ns = [], []
        for i, (f, q) in enumerate(ks):
            if prev is not None and sum(a * b for a, b in zip(prev, q)) < 0:   # keep neighbours in one hemisphere
                q = tuple(-x for x in q)
            n = (ks[i + 1][0] - f) if i + 1 < len(ks) else 0
            qs.append(q)
            ns.append(n)
            prev = q
        fast = _pack6_many(qs, ns)
        if fast is not None:
            buf = fast
        else:
            for q, n in zip(qs, ns):
                buf += pack6_lp2(q, n)
        first = ks[0][1]
        return _track2(6, t.usage, jt, bone, t.weight, first, bytes(buf))
    if t.comp == 4:
        q = t.keys(frames)[0][1]
        return _track2(2, t.usage, jt, bone, t.weight, q)
    if t.comp == 2:
        v = t.keys(frames)[0][1]
        return _track2(1, t.usage, jt, bone, t.weight, tuple(v) + (1.0,))
    if t.comp in (1, 5):
        vals = t.sample(frames)
        # drop repeated samples: a key lasts n frames (LP2 interpolates linearly between keys)
        keys, i = [], 0
        while i < len(vals):
            j = i + 1
            while j < len(vals) and max(abs(vals[j][c] - vals[i][c]) for c in range(3)) < 1e-4:
                j += 1
            keys.append((vals[i], (j - i) if j < len(vals) else 0))
            if j < len(vals) and j - i > 1:     # hold, then step to the next value: keep the last held frame too
                keys[-1] = (vals[i], j - i - 1)
                keys.append((vals[j - 1], 1))
            i = j
        if len(keys) == 1:
            return _track2(1, t.usage, jt, bone, t.weight, tuple(keys[0][0]) + (1.0,))
        buf = b"".join(struct.pack("<3fI", *v, n) for v, n in keys)
        return _track2(3, t.usage, jt, bone, t.weight, tuple(keys[0][0]) + (1.0,), buf)
    raise ValueError("LP1 compression %d not known" % t.comp)


def to_lp2(d, bone_map=None, keep_root=True, keep_ik=False, hold_end=False):
    """LP1 LMT v0x28 bytes -> LP2 LMT v0x38 bytes. bone_map {LP1 bone id: LP2 bone id} (None = keep ids);
    keep_root=False drops usage 3/4 (root motion); keep_ik=True keeps IK goal tracks and joint types (Cine2);
    hold_end=True: loop frame -1, the motion stays on its last frame (Cine9 2026-12-22, cut-scenes)."""
    out = lmt2.LMT()
    for m in load(d):
        if m is None:
            out.motions.append(None)
            continue
        n = lmt2.Motion()
        n.frames, n.loop, n.end_trans, n.end_rot = m.frames, -1 if hold_end else m.loop, m.end_trans, m.end_rot
        n.events = [(ids, runs) for ids, runs in m.events] + [(b"\0" * 0x40, []), (b"\0" * 0x40, [])]
        n.src_events = [None] * 4
        n.src_tracks = None
        n.tracks = []
        for t in m.tracks:
            if not keep_root and t.usage in (3, 4):
                continue
            t2 = convert_track(t, m.frames, bone_map, keep_ik)
            if t2 is not None:
                n.tracks.append(t2)
        out.motions.append(n)
    return out.save()


def compare(d1, d2, step=7):
    """Max difference between the LP1 tracks and the converted LP2 tracks (sampled), for the self test."""
    worst = 0.0
    a, b = load(d1), lmt2.LMT(d2).motions
    for m1, m2 in zip(a, b):
        if m1 is None:
            continue
        conv = [t for t in m1.tracks if t.jtype in FK_JTYPES]
        for t1, t2 in zip(conv, m2.tracks):
            if t1.comp == 6:
                for (f1, q1), (f2, q2) in zip(t1.keys(m1.frames), t2.keys()):
                    dot = abs(sum(a * b for a, b in zip(q1, q2)))
                    worst = max(worst, (1.0 - min(1.0, dot)) * 100.0 if f1 == f2 else 99.0)
                continue
            if t1.comp not in (1, 5):
                continue
            s1 = t1.sample(m1.frames)
            k2 = t2.keys()
            vals = []
            for (f, v), nxt in zip(k2, k2[1:] + [None]):
                if nxt is None:
                    vals.append(v)
                else:
                    for j in range(nxt[0] - f):
                        x = j / float(nxt[0] - f)
                        vals.append(tuple(v[c] + (nxt[1][c] - v[c]) * x for c in range(3)))
            for fr in range(0, min(len(s1), len(vals)), step):
                if t1.comp == 6:
                    continue
                worst = max(worst, max(abs(s1[fr][c] - vals[fr][c]) for c in range(3)))
    return worst


def _demo_lmts():
    import mtlib
    out = []
    for nm in ("d22x06", "d22x00", "d22x01", "d22x02", "d70000"):
        p = os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2", nm + ".arc")
        if os.path.exists(p):
            for e in mtlib.Arc(p).entries:
                if e.data[:4] == b"LMT\0":
                    out.append((nm, e.name, e.data))
    return out


def main(argv):
    if not argv or argv[0] == "selftest":
        worst, n = 0.0, 0
        for arc, name, d in _demo_lmts():
            d2 = to_lp2(d)
            lmt2.LMT(d2)
            w = compare(d, d2)
            worst = max(worst, w)
            n += 1
            if w > 0.05:
                print("  %s %s: max diff %.4f" % (arc, name, w))
        print("selftest: %d LMTs converted and re-read; worst sampled difference %.5f" % (n, worst))
        return 0
    if argv[0] == "convert":
        d = open(argv[1], "rb").read()
        lpcio.write(argv[2], to_lp2(d))
        return 0
    if argv[0] == "info":
        d = open(argv[1], "rb").read()
        for i, m in enumerate(load(d)):
            if m:
                print(i, "frames", m.frames, "tracks", len(m.tracks), "end", ["%.1f" % x for x in m.end_trans[:3]])
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
