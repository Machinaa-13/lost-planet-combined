"""uAk10 (LP1's Green Eye, s223 / s224) assets for LP2 + a generic LP1 LMT v0x28 -> LP2 LMT v0x38 converter
(Ak10, 2026-11-03). Python 3 stdlib only. Reads the player's own LP1 files (source-files\\LP1, read only), writes only
new files under game\\LP2\\nativePC\\lpc\\ak10\\ (never Capcom's files).

  python lp1_ak10_model.py build [--out DIR] [--dry]     ak10.mod, om4020.mod, ak10.lmt, textures, ak10_model.json
  python lp1_ak10_model.py lmt <lp1.lmt> <out.lmt>        any LP1 motion list (hm00, ak09, event\\dXXxXX_*.lmt ...)
  python lp1_ak10_model.py selftest [lp1.lmt ...]         decode every converted track back against LP1's evaluator
  python lp1_ak10_model.py render [--motion N --frame F --yaw Y] --out x.png   ak10.mod posed with ak10.lmt

LP1 LMT v0x28 (loader rMotionList slot 8 0x004A5FC0; key evaluators 0x004A3AC0 vec3 / 0x004A3EF0 quat, both called
from 0x005DB430 / 0x005DC560; read off LostPlanetDX10.exe):
  header   'LMT\\0', u16 0x28, u16 slot count, u32 motion offset[n] (0 = empty slot), padded to 16
  motion   0xC0 bytes: u32 track offset, u32 track count, u32 frame count, s32 loop frame, vec4 end translation,
           vec4 end rotation, 2 event groups at +0x30 / +0x78 (u16[32] ids, u32 run count, u32 run offset; the loader
           relocates +0x74 / +0xBC) -- LP2 has the same layout with 4 groups and a 0x150 header
  track    0x20 bytes: u8 comp, u8 usage, u8 joint type, u8 bone, f32 weight, u32 buffer size, u32 buffer offset,
           vec4 reference (= the first key; also the "next" key after the last one near the motion's end)
  vec3 comps (usage 1 / 2 / 4):
    1  f32[3] per frame (lerp)
    2  constant: f32[3] in the buffer
    5  cubic Hermite keys, variable size: u8 size, u8 mask, u16 frames (0 = the last key), f32 value[3], then one
       f32 per set mask bit: bits 0..2 = out-tangent x/y/z (m0), bits 3..5 = in-tangent x/y/z of the next key (m1).
       p(t) = (2t^3-3t^2+1) p0 + (t^3-2t^2+t) m0 + (3t^2-2t^3) p1 + (t^3-t^2) m1, t in [0, 1) over the key;
       p1 = the next key's value (the reference once frame+1 >= frame count). Tangents are per key interval.
  quat comps (usage 0 / 3), always normalised (nlerp between keys):
    3  f32[3] x y z per frame, w = sqrt(1 - x^2 - y^2 - z^2)
    4  constant: f32[3] x y z in the buffer, w derived
    6  8-byte keys: a = bits 0..16, b = bits 17..33, c = bits 34..52, signs x/y/z = bits 53/54/55, frames = byte 7.
       A = a * (pi/2)/131071, B = b * (pi/2)/131071, t = c / 524287, w = 1 - t^2, s = sqrt(1 - w^2),
       x = sin A cos B s, y = sin B s, z = cos A cos B s (each negated if its sign bit is set)
    7  u32 per frame: a = bits 0..8, b = 9..17 (* (pi/2)/511), c = bits 18..28 (/ 2047), signs 29/30/31, as 6
LP2 v0x38 targets (work\\motion\\lmt.py): vec3 1 -> comp 3 (one key per frame), 2 -> comp 1 (reference only),
5 -> comp 3 resampled per frame with LP1's own Hermite (exact at every integer frame; LP2 lerps between frames);
quat 3 / 7 -> comp 6 one key per frame, 4 -> comp 2 (reference only), 6 -> comp 6 with the same keys and frames
(LP2's 4 x s14 / 4096 packing). Event groups: LP1's two -> LP2 groups 0 / 1, groups 2 / 3 get LP2's empty form
(ids 0, one run (0, frames)). Usage, bone id (255 = root), weight, joint type unchanged, so root motion is kept.

uAk10's model (LP1 MOD v0x99, 85 bones, 3 palettes, 114 meshes, 18 materials) -> LP2 skinned MOD v0xC5 on ITS OWN
skeleton (ids, parents, local matrices, mirror partners from LP1; inverse binds rebuilt for LP2's quantisation), all
85 bones in LP1's order, mesh group ids 0..41 kept (uAk10 breaks parts by group). Writer = lp1_char.build_model
(Kin; copied as build_model_runs with 65,536-vertex runs), with an identity bone map; materials say 4 weights (0x83, the vertex format we write) instead of LP1's 1 / 2.
"""
import collections, json, math, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_char, lp1_tex, stage_mod, lp1_shade  # noqa: E402
sys.path.insert(0, os.path.join(mtlib.WORK, "motion"))
import lmt  # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
OUT_DEFAULT = os.path.join(GAME2, "lpc", "ak10")
SCRATCH = os.path.join(mtlib.WORK, "scratch", "ak10")
BACKUP = os.path.join(SCRATCH, "backup")
STOP = os.path.join(mtlib.WORK, "STOP")
B = chr(92)
ARC = "m00_s220"
MODEL = B.join(("model", "ak", "ak10", "ak10"))
MODEL2 = B.join(("model", "ak", "ak10", "om4020"))
MOTION = B.join(("motion", "ak", "ak10", "ak10"))
T_MOD1, T_TEX1, T_LMT1 = mtlib.lp1_type_id("rModel"), mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rMotionList")

HALF_PI = 1.5707963705062866
K17 = 1.1984317097812891e-05      # LP1 0x00C5CEC4 = (pi/2) / 131071
K19 = 1.907352270791307e-06       # 0x00C5CEB8 = 1 / 524287
K9 = 0.0030739654321223497        # 0x00C5CECC = (pi/2) / 511
K11 = 0.0004885197849944234       # 0x00C5CEC8 = 1 / 2047


# ------------------------------------------------------------------ LP1 LMT v0x28
class Lp1Track:
    __slots__ = ("comp", "usage", "jtype", "bone", "weight", "buf", "ref")


class Lp1Motion:
    __slots__ = ("frames", "loop", "end_trans", "end_rot", "events", "tracks")


def read_lmt28(d):
    if d[:4] != b"LMT\0" or struct.unpack_from("<H", d, 4)[0] != 0x28:
        raise ValueError("not an LP1 LMT v0x28")
    n = struct.unpack_from("<H", d, 6)[0]
    offs = struct.unpack_from("<%dI" % n, d, 8)
    out = []
    for o in offs:
        if not o:
            out.append(None)
            continue
        m = Lp1Motion()
        to, tc, m.frames, m.loop = struct.unpack_from("<IIIi", d, o)
        m.end_trans = struct.unpack_from("<4f", d, o + 0x10)
        m.end_rot = struct.unpack_from("<4f", d, o + 0x20)
        m.events = []
        for g in (0x30, 0x78):
            ids = d[o + g:o + g + 0x40]
            cnt, eo = struct.unpack_from("<II", d, o + g + 0x40)
            m.events.append((ids, [struct.unpack_from("<II", d, eo + 8 * i) for i in range(cnt)] if eo else None))
        m.tracks = []
        for k in range(tc):
            t = Lp1Track()
            p = to + 0x20 * k
            t.comp, t.usage, t.jtype, t.bone, t.weight, bs, bo = struct.unpack_from("<BBBBfII", d, p)
            t.ref = struct.unpack_from("<4f", d, p + 0x10)
            t.buf = d[bo:bo + bs] if bs else b""
            m.tracks.append(t)
        out.append(m)
    return out


def _sincos_quat(A, Bb, w, sx, sy, sz):
    s = math.sqrt(max(0.0, 1.0 - w * w))
    x, y, z = math.sin(A) * math.cos(Bb) * s, math.sin(Bb) * s, math.cos(A) * math.cos(Bb) * s
    return (-x if sx else x, -y if sy else y, -z if sz else z, w)


def q6_decode(lo, hi):
    a = lo & 0x1FFFF
    b = (lo >> 17) | ((hi & 3) << 15)
    t = ((hi >> 2) & 0x7FFFF) * K19
    return _sincos_quat(a * K17, b * K17, 1.0 - t * t, hi & 0x200000, hi & 0x400000, hi & 0x800000)


def q7_decode(v):
    t = ((v >> 18) & 0x7FF) * K11
    return _sincos_quat((v & 0x1FF) * K9, ((v >> 9) & 0x1FF) * K9, 1.0 - t * t, v & 0x20000000, v & 0x40000000,
                        v & 0x80000000)


def _wq(x, y, z):
    return (x, y, z, math.sqrt(max(0.0, 1.0 - (x * x + y * y + z * z))))


def _norm(q):
    n = math.sqrt(sum(c * c for c in q)) or 1.0
    return tuple(c / n for c in q)


def hermite_keys(buf):
    """[(frames, p, m0, m1)] of a comp 5 buffer (the last key has frames 0)."""
    keys, o = [], 0
    while o + 16 <= len(buf):
        size, mask, frames = struct.unpack_from("<BBH", buf, o)
        p = struct.unpack_from("<3f", buf, o + 4)
        extra = list(struct.unpack_from("<%df" % ((size - 16) // 4), buf, o + 16)) if size > 16 else []
        if bin(mask & 0x3F).count("1") != len(extra) or size < 16:
            raise ValueError("comp 5 key at %d: size %d mask %02x" % (o, size, mask))
        tan = []
        for bit in range(6):
            tan.append(extra.pop(0) if mask & (1 << bit) else 0.0)
        keys.append((frames, p, tan[:3], tan[3:]))
        o += size
        if frames == 0:
            break
    if o != len(buf):
        raise ValueError("comp 5 buffer: %d of %d bytes used" % (o, len(buf)))
    return keys


def eval_lp1(t, frame, nframes):
    """LP1's own value of a track at an integer frame (the evaluators above). vec3 or quat (x, y, z, w)."""
    b, c = t.buf, t.comp
    rot = t.usage in (0, 3)
    if not rot:
        if c == 1:
            return struct.unpack_from("<3f", b, 12 * frame)
        if c == 2:
            return struct.unpack_from("<3f", b, 0)
        if c == 5:
            keys, start = hermite_keys(b), 0
            for i, (fr, p0, m0, m1) in enumerate(keys):
                if fr == 0:
                    return p0
                if frame < start + fr:
                    u = (frame - start) / fr
                    if u == 0.0:
                        return p0
                    p1 = keys[i + 1][1] if frame + 1 < nframes and i + 1 < len(keys) else t.ref[:3]
                    u2, u3 = u * u, u * u * u
                    h00, h10, h01, h11 = 2 * u3 - 3 * u2 + 1, u3 - 2 * u2 + u, 3 * u2 - 2 * u3, u3 - u2
                    return tuple(h00 * p0[k] + h10 * m0[k] + h01 * p1[k] + h11 * m1[k] for k in range(3))
                start += fr
            return keys[-1][1]
        raise ValueError("vec3 comp %d" % c)
    if c == 3:
        return _wq(*struct.unpack_from("<3f", b, 12 * frame))
    if c == 4:
        return _wq(*struct.unpack_from("<3f", b, 0))
    if c == 7:
        return q7_decode(struct.unpack_from("<I", b, 4 * frame)[0])
    if c == 6:
        start, keys = 0, [struct.unpack_from("<II", b, i) for i in range(0, len(b), 8)]
        for i, (lo, hi) in enumerate(keys):
            fr = hi >> 24
            if frame < start + fr or fr == 0 or i == len(keys) - 1:
                q0 = q6_decode(lo, hi)
                if fr == 0 or frame == start:
                    return q0
                u = (frame - start) / fr
                q1 = q6_decode(*keys[i + 1]) if frame + 1 < nframes and i + 1 < len(keys) else tuple(t.ref)
                if sum(a * b2 for a, b2 in zip(q0, q1)) < 0:
                    q1 = tuple(-x for x in q1)
                return _norm(tuple(q0[k] + (q1[k] - q0[k]) * u for k in range(4)))
            start += fr
        return q6_decode(*keys[-1])
    raise ValueError("quat comp %d" % c)


def _s14(v):
    i = int(round(v * 4096.0))
    i = max(-8192, min(8191, i))
    return i & 0x3FFF


def q6_lp2(q, frames):
    x, y, z, w = q
    return struct.pack("<Q", _s14(w) | (_s14(z) << 14) | (_s14(y) << 28) | (_s14(x) << 42) | (min(255, frames) << 56))


def _track2(t, buf, comp, ref):
    n = lmt.Track()
    n.comp, n.usage, n.jtype, n.bone, n.weight = comp, t.usage, t.jtype, t.bone, t.weight
    n.ref, n.buf, n.bounds, n.src_buf, n.src_bnd = tuple(ref), buf, b"", None, None
    return n


def convert_track(t, nframes):
    rot = t.usage in (0, 3)
    if not rot:
        if t.comp == 2:
            v = struct.unpack_from("<3f", t.buf, 0) if len(t.buf) >= 12 else tuple(t.ref[:3])
            return _track2(t, b"", 1, tuple(v) + (1.0,))
        vals = [eval_lp1(t, f, nframes) for f in range(nframes)]
        buf = b"".join(struct.pack("<3fI", *v, 0 if f == nframes - 1 else 1) for f, v in enumerate(vals))
        return _track2(t, buf, 3, tuple(vals[0]) + (1.0,))
    if t.comp == 4:
        return _track2(t, b"", 2, _wq(*struct.unpack_from("<3f", t.buf, 0)))
    if t.comp == 6:
        keys = [struct.unpack_from("<II", t.buf, i) for i in range(0, len(t.buf), 8)]
        qs = [q6_decode(lo, hi) for lo, hi in keys]
        buf = b"".join(q6_lp2(q, hi >> 24) for q, (lo, hi) in zip(qs, keys))
        return _track2(t, buf, 6, qs[0])
    vals = [eval_lp1(t, f, nframes) for f in range(nframes)]
    buf = b"".join(q6_lp2(q, 0 if f == nframes - 1 else 1) for f, q in enumerate(vals))
    return _track2(t, buf, 6, vals[0])


def lmt28_to_38(data):
    """LP1 LMT v0x28 bytes -> LP2 LMT v0x38 bytes (same slots, same motion numbers)."""
    out = lmt.LMT()
    for m in read_lmt28(data):
        if m is None:
            out.motions.append(None)
            continue
        n = lmt.Motion()
        n.frames, n.loop, n.end_trans, n.end_rot = m.frames, m.loop, m.end_trans, m.end_rot
        empty = (bytes(64), [(0, m.frames)])
        n.events = [(ids, runs if runs is not None else [(0, m.frames)]) for ids, runs in m.events] + [empty, empty]
        n.src_events = [None] * 4
        n.src_tracks = None
        n.tracks = [convert_track(t, m.frames) for t in m.tracks]
        out.motions.append(n)
    return out.save()


def _q_err(a, b):
    d = abs(sum(x * y for x, y in zip(_norm(a), _norm(b))))
    return math.degrees(2 * math.acos(min(1.0, d)))


def lp2_value(t, frame, keys=None):
    """LP2 track value at an integer frame (keys from lmt.Track.keys, linear / nlerp). keys: t.keys() if the caller
    already has them (FastConv 2026-12-04: check_lmt decoded the whole track again for every frame)."""
    if keys is None:
        keys = t.keys()
    if t.comp in (1, 2):
        return keys[0][1]
    prev = keys[0]
    for i, (f, v) in enumerate(keys):
        if f == frame:
            return v
        if f > frame:
            f0, v0 = prev
            u = (frame - f0) / (f - f0)
            if len(v) == 4:
                if sum(a * b for a, b in zip(v0, v)) < 0:
                    v = tuple(-x for x in v)
                return _norm(tuple(v0[k] + (v[k] - v0[k]) * u for k in range(4)))
            return tuple(v0[k] + (v[k] - v0[k]) * u for k in range(len(v)))
        prev = (f, v)
    return keys[-1][1]


def check_lmt(lp1_data, lp2_data=None, every=1):
    """Every track of every motion: LP1's evaluator vs the converted LP2 track at integer frames. Returns stats."""
    lp2_data = lp2_data or lmt28_to_38(lp1_data)
    a, b = read_lmt28(lp1_data), lmt.LMT(lp2_data)
    st = dict(motions=0, tracks=0, rot_max_deg=0.0, pos_max=0.0, ref_rot_max_deg=0.0, comps=collections.Counter(),
              unit_bad=0)
    assert len(a) == len(b.motions)
    for i, (m1, m2) in enumerate(zip(a, b.motions)):
        if m1 is None:
            assert m2 is None
            continue
        st["motions"] += 1
        assert m2.frames == m1.frames and m2.loop == m1.loop and len(m2.tracks) == len(m1.tracks)
        for t1, t2 in zip(m1.tracks, m2.tracks):
            st["tracks"] += 1
            st["comps"]["%d/%d->%d" % (t1.comp, t1.usage, t2.comp)] += 1
            assert (t1.usage, t1.bone, t1.jtype) == (t2.usage, t2.bone, t2.jtype)
            rot = t1.usage in (0, 3)
            if rot:
                st["ref_rot_max_deg"] = max(st["ref_rot_max_deg"], _q_err(eval_lp1(t1, 0, m1.frames), t1.ref))
            k2 = t2.keys()
            for f in range(0, m1.frames, every):
                v1, v2 = eval_lp1(t1, f, m1.frames), lp2_value(t2, f, k2)
                if rot:
                    if abs(math.sqrt(sum(c * c for c in v1)) - 1) > 0.002:
                        st["unit_bad"] += 1
                    st["rot_max_deg"] = max(st["rot_max_deg"], _q_err(v1, v2))
                else:
                    st["pos_max"] = max(st["pos_max"], max(abs(x - y) for x, y in zip(v1, v2)))
    # lmt.py round trip
    assert lmt.LMT(lp2_data).save() == lp2_data
    st["comps"] = dict(st["comps"])
    return st


def motion_summary(lp1_data):
    out = []
    for i, m in enumerate(read_lmt28(lp1_data)):
        if m is None:
            continue
        roots = [t for t in m.tracks if t.bone == 255]
        travel = None
        for t in roots:
            if t.usage == 4:
                p0, p1 = eval_lp1(t, 0, m.frames), eval_lp1(t, m.frames - 1, m.frames)
                travel = [round(p1[k] - p0[k], 1) for k in range(3)]
        out.append(dict(index=i, hex="0x%02X" % i, frames=m.frames, loop=m.loop, tracks=len(m.tracks),
                        root_tracks=sorted({lmt.USAGE.get(t.usage, t.usage) for t in roots}),
                        root_travel_cm=travel, end_trans=[round(x, 1) for x in m.end_trans[:3]],
                        end_rot=[round(x, 4) for x in m.end_rot]))
    return out


# ------------------------------------------------------------------ uAk10 model on its own skeleton
def own_skeleton(skin):
    ref = collections.OrderedDict()
    for i, bid in enumerate(skin.ids):
        par, mir = skin.par[i], skin.binfo[i][2]
        ref[bid] = dict(parent=None if par == 255 else skin.ids[par], local=skin.loc[i],
                        mirror=None if mir == 255 else skin.ids[mir], world=skin.wmat[i])
    return ref


def _material_4w(w1, tex_map):
    w = _orig_material(w1, tex_map)
    if (w[1] & 0xFF) in (0x81, 0x82):        # LP1 1 / 2-weight skins; we write the 4-weight vertex (0x14D40019)
        w[1] = (w[1] & ~0xFF) | 0x83
    # Ak10 2026-11-03: the weak-point materials carry feature bit 0x40 (the _TM glow map in slot 5) in the same byte:
    # LP1 0xC1 / 0xC2 -> 0xC3, as LP2's own glowing Akrid (ak15 / ak65: 0x000044C3)
    elif (w[1] & 0xFF) in (0xC1, 0xC2):
        w[1] = (w[1] & ~0xFF) | 0xC3
    return w


_orig_material = lp1_char.lp2_material


from lp1_char import (VF_SKIN4, VF_SHADOW4, _MESH, MESH_FIELDS, bounds_box, mat_mul, mat_inv_affine,  # noqa: E402
                      f16)


# Kin's lp1_char.build_model (2026-11-02/03), copied with one change: vertices go into runs of at most 65,536 per
# format (each mesh's indices are u16 relative to its run's voff), as lp1_mod.py does for big scenery. uAk10 has
# 93,297 vertices; humans never reached the limit. Materials go through _material_4w.
def build_model_runs(skin, ref, tris, vert, tex_prefix, tangents=True, all_bones=False, extra=(), shade="akrid"):
    """One LP2 skinned MOD from a list of (LP1 mesh index, triangle). Parts carry the bones they use (+ ancestors),
    like LP2's own parts, plus `extra` (Grip 2026-11-02: the part's attach joints, see ATTACH); a whole model
    (all_bones) carries LP2's whole human skeleton (hmff's 40 + 101), so unit code that looks a joint up by ID
    (fingers, weapon points, twist bones) always finds it."""
    # bones: used IDs + ancestors (+ the root), in the reference order (parents first)
    used = set(ref) if all_bones else {0}
    used |= set(extra)
    for mi, t in tris:
        for k in t:
            used |= {bid for bid, _ in vert(mi, k)["w"]}
    for bid in list(used):
        b = bid
        while b is not None:
            used.add(b)
            b = ref[b]["parent"]
    blist = [bid for bid in ref if bid in used]
    bidx = {bid: i for i, bid in enumerate(blist)}
    # materials / textures actually used, in LP1 order
    mats_used = sorted({skin.meshes[mi]["material"] for mi, _ in tris})
    tex_used = sorted({t - 1 for m in mats_used for t in skin.mats[m][6:15] if t})
    tex_map = {t: i for i, t in enumerate(tex_used)}
    mat_map = {m: i for i, m in enumerate(mats_used)}
    textures = [tex_prefix + skin.m.textures[t].split(B)[-1] for t in tex_used]
    materials = [_material_4w(skin.mats[m], tex_map) for m in mats_used]
    # positions / bounds / quantisation
    allp = [vert(mi, k)["p"] for mi, t in tris for k in t]
    if not allp:         # empty part: one degenerate triangle at the hips, so the model is never empty
        allp = [(0.0, 0.0, 0.0)]
    mn = tuple(min(p[a] for p in allp) for a in range(3))
    mx = tuple(max(p[a] for p in allp) for a in range(3))
    S = max(max(b - a for a, b in zip(mn, mx)), 1.0)
    centre = tuple((a + b) / 2 for a, b in zip(mn, mx))
    radius = max(math.dist(p, centre) for p in allp)

    def q(p):
        return tuple(max(0, min(32767, int(round((p[a] - mn[a]) / S * 32767)))) for a in range(3))

    def qp(p):  # the position the game will see (after quantisation), for the boxes
        return tuple(mn[a] + c / 32767 * S for a, c in enumerate(q(p)))

    world = {bid: ref[bid]["world"] for bid in blist}
    # meshes, grouped: drawn meshes in run A (stride 28), shadow meshes in run B (stride 20)
    by_mesh = collections.OrderedDict()
    for mi, t in tris:
        by_mesh.setdefault(mi, []).append(t)
    runs, counts, cur = {}, {}, {VF_SKIN4: 0, VF_SHADOW4: 0}   # Ak10: (format, run no.) -> vertices; a run <= 65536
    meshes, boxes, indices = [], [], []
    furthest = collections.defaultdict(float)
    group_pts = collections.defaultdict(list)
    order = sorted(by_mesh, key=lambda mi: skin.is_shadow(skin.meshes[mi]["material"]))
    for mi in order:
        me = skin.meshes[mi]
        shadow = skin.is_shadow(me["material"])
        fmt = VF_SHADOW4 if shadow else VF_SKIN4
        local, verts = {}, []
        for t in by_mesh[mi]:
            for k in t:
                if k not in local:
                    local[k] = len(verts)
                    verts.append(vert(mi, k))
        key = (fmt, cur[fmt])
        if counts.get(key, 0) + len(verts) > 0x10000:
            cur[fmt] += 1
            key = (fmt, cur[fmt])
        runs.setdefault(key, bytearray())
        counts.setdefault(key, 0)
        first = counts[key]
        buf = runs[key]
        perj = collections.defaultdict(list)
        for v in verts:
            w = list(v["w"]) + [(0, 0.0)] * (4 - len(v["w"]))
            j = [bidx[bid] if wt > 0 else 0 for bid, wt in w]
            qq = q(v["p"])
            nrm = bytes(v["n"][:3])
            for bid, wt in v["w"]:
                if wt >= 0.5 / 255:
                    perj[bidx[bid]].append(qp(v["p"]))
                    furthest[bid] = max(furthest[bid], math.dist(v["p"], world[bid][12:15]))
            group_pts[me["group"]].append(v["p"])
            if shadow:
                ws = [int(round(wt * 255)) for _, wt in w]
                ws[0] += 255 - sum(ws)
                buf += struct.pack("<3hH", *qq, 0) + bytes(j) + bytes(ws) + nrm + b"\xff"
            else:
                tan = bytes(v["t"][:3]) + b"\xff" if tangents and v["t"][:3] != b"\xff\xff\xff" else b"\xc8\xc8\xc8\xff"
                tan = tan[:3] + bytes([lp1_shade.of(v, shade)])      # Paint2
                w0 = int(round(w[0][1] * 32767))
                buf += struct.pack("<3hh", *qq, w0) + nrm + b"\x7f" + tan + bytes(j)
                buf += struct.pack("<HHHH", f16(v["uv"][0]), f16(v["uv"][1]), f16(w[1][1]), f16(w[2][1]))
        counts[key] += len(verts)
        istart = len(indices)
        for t in by_mesh[mi]:
            indices += [first + local[k] for k in t]
        mesh_boxes = []
        for ji in sorted(perj):
            W = world[blist[ji]][12:15]
            mesh_boxes.append(bounds_box([tuple(p[a] - W[a] for a in range(3)) for p in perj[ji]], ji))
        boxes += mesh_boxes
        meshes.append(dict(mask=0xFFFF, vcount=len(verts),
                           packed=(me["group"] & 0xFFF) | (mat_map[me["material"]] << 12) | (0xFF << 24),
                           b8=0x21, order=me["order"], stride=20 if shadow else 28, prim=3, vstart=first, voff=key,
                           vfmt=fmt, istart=istart, icount=len(indices) - istart, ibase=0, nbox=len(mesh_boxes),
                           batch=len(meshes), imin=first, imax=first + len(verts) - 1, ptr=0))
    if not meshes:
        raise ValueError("model has no triangles")
    run_off, vb = {}, bytearray()
    for key in sorted(runs, key=lambda k: (k[0] != VF_SKIN4, k[1])):
        run_off[key] = len(vb)
        vb += runs[key]
    for m in meshes:
        m["voff"] = run_off[m["voff"]]
    vb = bytes(vb)
    rep_runs = {"%08X/%d" % k: counts[k] for k in runs}
    # groups
    groups = []
    for gid in sorted(group_pts):
        P = group_pts[gid]
        gmn = [min(p[a] for p in P) for a in range(3)]
        gmx = [max(p[a] for p in P) for a in range(3)]
        c = tuple((a + b) / 2 for a, b in zip(gmn, gmx))
        groups.append(struct.pack("<4I", gid, 0, 0, 0) + struct.pack("<4f", *(c + (max(math.dist(p, c) for p in P),))))
    # bone section
    nb = len(blist)
    deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, mn[0], mn[1], mn[2], 1]
    bone_info, bone_loc, bone_inv = bytearray(), bytearray(), bytearray()
    remap = bytearray(b"\xff" * 256)
    for i, bid in enumerate(blist):
        r = ref[bid]
        par = 255 if r["parent"] is None else bidx[r["parent"]]
        mir = r["mirror"]
        mi = bidx.get(mir, 255) if mir is not None else 255
        off = r["local"][12:15]
        bone_info += struct.pack("<BBBBff3f", bid, par, mi, 0, furthest.get(bid, 0.0), math.sqrt(sum(x * x for x in off)), *off)
        bone_loc += struct.pack("<16f", *r["local"])
        bone_inv += struct.pack("<16f", *mat_mul(deq, mat_inv_affine(r["world"])))
        remap[bid] = i
    bones = bytes(bone_info + bone_loc + bone_inv + remap)
    # layout
    o_bone = 0x80
    o_group = o_bone + len(bones)
    o_tex = o_group + 32 * len(groups)
    o_mesh = o_tex + 64 * len(textures) + 0xA0 * len(materials)
    o_vb = o_mesh + 0x30 * len(meshes) + 4 + 0x90 * len(boxes)
    o_ib = o_vb + len(vb)
    nvert = sum(m["vcount"] for m in meshes)
    out = bytearray(b"MOD\0")
    out += struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, nb, len(meshes), len(materials), nvert, len(indices),
                       len(indices) // 3, len(vb), len(textures), len(groups), o_bone, o_group, o_tex, o_mesh,
                       o_vb, o_ib, 0)
    out += struct.pack("<4f", *(centre + (radius,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,))) + struct.pack("<4I", 1000, 3000, 3, 0)
    assert len(out) == 0x80
    out += bones
    for g in groups:
        out += g
    for t in textures:
        b = t.encode("latin1")
        assert len(b) < 64, t
        out += b.ljust(64, b"\0")
    for m in materials:
        out += struct.pack("<40I", *m)
    for m in meshes:
        out += _MESH.pack(*[m[k] for k in MESH_FIELDS])
    out += struct.pack("<I", len(boxes))
    for b in boxes:
        out += b
    out += vb
    out += struct.pack("<%dH" % len(indices), *indices)
    rep = dict(runs=rep_runs, bones=blist, meshes=len(meshes), triangles=len(tris), vertices=nvert, textures=textures,
               materials=len(materials), size=len(out), bbox=[round(x, 1) for x in mn + mx])
    return bytes(out), rep


def convert_ak10_model(lp1_mod, tex_prefix):
    """LP1 skinned MOD v0x99 -> (LP2 MOD v0xC5 bytes, report). Own skeleton, all bones, every mesh."""
    skin = lp1_char.Lp1Skin(lp1_mod)
    ref = own_skeleton(skin)
    vcache = {}

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            acc = collections.defaultdict(float)
            for bi, w in v["bones"]:
                acc[skin.ids[bi]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            vcache[(mi, k)] = v
        return vcache[(mi, k)]

    # Models with more than 65,536 vertices (ak10: 93,297): the u16 indices are relative to a per-mesh vertex base
    # at mesh +0x24 (ak10: 0 for meshes 0..57, 65458 from mesh 58 on; lp1_geo / Kin's humans never needed it)
    # (+0x14 = the byte offset of the mesh's vertex block, as lp1_mod.py; 0 in ak10)
    vbase = [struct.unpack_from("<I", lp1_mod, skin.m.o_mesh + 0x34 * mi + 0x14)[0] // 32
             + struct.unpack_from("<I", lp1_mod, skin.m.o_mesh + 0x34 * mi + 0x24)[0] for mi in range(len(skin.meshes))]
    # LP1's two LOD sets (mesh +5: 0x01 near, 0xFE far): LP2 can't switch between them, so both were drawn (ak10: 114
    # meshes, 57+ the far set: shards / doubled skin). Akfix 2026-11-24: the far meshes of a mesh group that also has
    # near meshes are left out, the rule GreenEye gave lp1_demo.py (lp1_demo.far_lod_meshes, DROP_FAR_LOD).
    import lp1_demo
    drop = lp1_demo.far_lod_meshes(lp1_mod, skin)
    tris = [(mi, tuple(k + vbase[mi] for k in t)) for mi, me in enumerate(skin.meshes) if mi not in drop
            for t in skin.m.triangles(me)]
    data, rep = build_model_runs(skin, ref, tris, vert, tex_prefix, tangents=True, all_bones=True)
    rep["far_lod_dropped"] = len(drop)
    rep["bones_detail"] = [dict(index=i, id=bid, parent=None if skin.par[i] == 255 else skin.ids[skin.par[i]],
                                world=[round(x, 1) for x in skin.world[i]]) for i, bid in enumerate(skin.ids)]
    rep["mesh_groups"] = sorted({me["group"] for me in skin.meshes})
    return data, rep


def convert_texture(src, base):
    t2, info = lp1_tex.convert(src, base)
    note = []
    if "_NM" in base.upper() and (src[0x14:0x18] != b"DXT5" or (src[6] >> 4) != 3):
        return stage_mod.flat_normal_tex(), ["flat normal (LP1 NM not a DXT5 normal map)"]
    if "_BM" in base.upper() and info.get("lp2_format") == lp1_tex.FMT_DXT1_LINEAR:
        t2 = bytearray(t2)
        struct.pack_into("<I", t2, 0x10, lp1_tex.FMT_DXT1_COLOUR)
        t2 = bytes(t2)
        note.append("BM linear -> colour format")
    if info.get("scale_lost"):
        t2 = lp1_char.bake_colour_scale(t2, info["scale"][:3])
        note.append("colour scale %s baked" % (info["scale"][:3],))
    return t2, note


# ------------------------------------------------------------------ build
def write_new(path, data, stamp, out_root):
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return False
        dst = os.path.join(BACKUP, stamp, os.path.relpath(path, out_root))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(path, "rb") as f, open(dst, "wb") as g:
            g.write(f.read())
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    return True


def lp1_res(path, typ):
    for e in mtlib.Arc(os.path.join(SRC1, ARC + ".arc")).entries:
        if e.name.lower() == path.lower() and e.type == typ:
            return e.data
    raise KeyError(path)


def build(out_root, dry=False):
    stamp = time.strftime("%Y%m%d-%H%M%S")
    prefix = "lpc" + B + "ak10" + B
    files, rep = {}, dict(time=stamp, prefix=prefix)
    t0 = time.time()
    mod, mrep = convert_ak10_model(lp1_res(MODEL, T_MOD1), prefix)
    probs = lp1_char.check(mod)
    files["ak10.mod"] = mod
    rep["ak10"] = dict(check=probs or "ok", **{k: mrep[k] for k in ("meshes", "triangles", "vertices", "textures",
                                                                    "materials", "size", "bbox", "far_lod_dropped")})
    if os.path.exists(STOP):
        print("STOP file: stopping after ak10.mod")
    else:
        mod2, mrep2 = convert_ak10_model(lp1_res(MODEL2, T_MOD1), prefix)
        files["om4020.mod"] = mod2
        rep["om4020"] = dict(check=lp1_char.check(mod2) or "ok", bones=len(mrep2["bones"]),
                             **{k: mrep2[k] for k in ("meshes", "triangles", "vertices", "textures", "size", "bbox")})
    texs = set(mrep["textures"])
    rep["texture_notes"] = {}
    model_dir = MODEL.rsplit(B, 1)[0]
    for t in sorted(texs):
        base = t.split(B)[-1]
        files[base + ".tex"], rep["texture_notes"][base] = convert_texture(lp1_res(model_dir + B + base, T_TEX1), base)
    ld = lp1_res(MOTION, T_LMT1)
    lp1_tex.fix_clear_masks(files)       # Hair1 2026-12-22: LP2 draws no see-through material with a DXT5 mask
    files["ak10.lmt"] = lmt28_to_38(ld)
    rep["lmt_check"] = check_lmt(ld, files["ak10.lmt"], every=1)
    summary = dict(generated_by="work\\lp1-port\\lp1_ak10_model.py (Ak10, 2026-11-03)",
                   source=ARC + ".arc (LP1, read only)",
                   model=prefix + "ak10", motion_list=prefix + "ak10", textures=sorted(texs),
                   bones=mrep["bones_detail"], mesh_groups=mrep["mesh_groups"], motions=motion_summary(ld),
                   build=rep)
    files["ak10_model.json"] = json.dumps(summary, indent=1).encode("utf-8")
    written = []
    if not dry:
        for fn, d in files.items():
            if write_new(os.path.join(out_root, fn), d, stamp, out_root):
                written.append(fn)
    print("ak10 build: %s, %.1f s; written %s" % (json.dumps({k: v for k, v in rep.items() if k != "time"})[:900],
                                                   time.time() - t0, written or "nothing (unchanged)"))
    return rep


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return
    if a[0] == "build":
        out = a[a.index("--out") + 1] if "--out" in a else OUT_DEFAULT
        build(out, dry="--dry" in a)
    elif a[0] == "lmt":
        d = open(a[1], "rb").read()
        o = lmt28_to_38(d)
        open(a[2], "wb").write(o)
        print(a[2], len(o), "bytes", check_lmt(d, o, every=1))
    elif a[0] == "selftest":
        srcs = a[1:] or [os.path.join(SCRATCH, "x", "ak10.lmt")]
        for p in srcs:
            print(p, check_lmt(open(p, "rb").read()))
    elif a[0] == "render":
        out = a[a.index("--out") + 1]
        mp = os.path.join(OUT_DEFAULT, "ak10.mod")
        motion, frame, yaw = None, 0, 0.0
        if "--motion" in a:
            motion = lmt.LMT(open(os.path.join(OUT_DEFAULT, "ak10.lmt"), "rb").read()).motions[int(a[a.index("--motion") + 1], 0)]
        if "--frame" in a:
            frame = int(a[a.index("--frame") + 1])
        if "--yaw" in a:
            yaw = float(a[a.index("--yaw") + 1])
        lp1_char.render([open(mp, "rb").read()], out, motion, frame, yaw, size=(640, 360), texroots=[OUT_DEFAULT])
        print(out)
    else:
        print(__doc__)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
