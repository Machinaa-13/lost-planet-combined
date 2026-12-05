"""(Copy of the project's motion/lmt.py, kept here so the add-on stands alone.)
MT Framework LMT v0x38 (56) reader / writer, Lost Planet 2 (rMotionList, loader 0x007154E0).

Layout (checked on all 12 hmf8 banks: no gaps, no shared blocks, so save() rebuilds them byte for byte):
  header   'LMT\\0', u16 version 0x38, u16 slot count n, u32 motion offset[n] (0 = empty slot); padded to 16
  motions  0x150-byte headers, contiguous, in slot order
  data     per motion in slot order: track array (0x24 each), then per track its key buffer and its bounds
           (0x20), then the 4 event groups' run lists
Motion header (0x150):
  +0x00 u32 track offset, +0x04 u32 track count, +0x08 u32 frame count (last frame + 1),
  +0x0C s32 loop frame (<0 = no loop; uModel then sets layer attr 4), +0x10 vec4 end translation (root motion
  per cycle), +0x20 vec4 end rotation (quat), then 4 event groups of 0x48 at +0x30/+0x78/+0xC0/+0x108:
  0x40 bytes (u16[32], kept raw), u32 run count, u32 run offset; a run = (u32 bits, u32 frames).
Track (0x24):
  u8 compression, u8 usage, u8 joint type, u8 bone id (255 = the model root), f32 weight,
  u32 buffer size, u32 buffer offset, vec4 reference (= first key), u32 bounds offset (0 = none)
  usage: 0 local rotation, 1 local translation, 2 local scale, 3 root rotation, 4 root translation.
  FUN_004f1850 binds 0-2 to the joint the bone id maps to (model bone remap at uModel+0x258) with the track's
  weight, and 3/4 to the layer's root-motion slots (layer +0xB0 / +0xA0, weight at +0xBC / +0xAC).
  joint type (byte 2) != 0/2 switches the joint to an IK type (0x29 = leg IK goal: the binder also marks the
  next two joints of the chain).
Key encodings (frames field = how many frames this key lasts; they sum to frame count - 1):
  1 constant vec3 (reference only, no buffer)      2 constant quat (reference only, no buffer)
  3 vec3 float32 + u32 frames (16 B)               4 vec3 u16 + u16 frames (8 B): add + mult * v/65535
  5 vec3 u8 + u8 frames (4 B): add + mult * v/255  6 quat 4 x s14 (/4096) + u8 frames (8 B), w in the low bits
  7 quat 4 x u7 + u4 frames (4 B): add + mult * v/127, w in the low bits
  bounds (types 4, 5, 7): vec4 mult, vec4 add.
"""
import struct

MOTION_HDR = 0x150
TRACK = 0x24
EVENT_GROUPS = (0x30, 0x78, 0xC0, 0x108)
USAGE = {0: "rot", 1: "pos", 2: "scale", 3: "root_rot", 4: "root_pos"}


class Track:
    __slots__ = ("comp", "usage", "jtype", "bone", "weight", "ref", "buf", "bounds", "src_buf", "src_bnd")

    def pack(self, buf_off, bnd_off):
        return struct.pack("<BBBBfII4fI", self.comp, self.usage, self.jtype, self.bone, self.weight,
                           len(self.buf), buf_off, *self.ref, bnd_off)

    def keys(self):
        """Decoded keys: list of (start frame, value tuple); quaternions as (x, y, z, w)."""
        out, f, b = [], 0, self.buf
        if self.comp == 1:
            return [(0, tuple(self.ref[:3]))]
        if self.comp == 2:
            return [(0, tuple(self.ref))]
        mult = add = None
        if self.bounds:
            v = struct.unpack("<8f", self.bounds)
            mult, add = v[:4], v[4:]
        if self.comp == 3:
            for i in range(0, len(b), 16):
                x, y, z, n = struct.unpack_from("<3fI", b, i)
                out.append((f, (x, y, z))); f += n
        elif self.comp == 4:
            for i in range(0, len(b), 8):
                x, y, z, n = struct.unpack_from("<4H", b, i)
                out.append((f, tuple(add[k] + mult[k] * v / 65535.0 for k, v in enumerate((x, y, z))))); f += n
        elif self.comp == 5:
            for i in range(0, len(b), 4):
                x, y, z, n = struct.unpack_from("<4B", b, i)
                out.append((f, tuple(add[k] + mult[k] * v / 255.0 for k, v in enumerate((x, y, z))))); f += n
        elif self.comp == 6:
            for i in range(0, len(b), 8):
                q = struct.unpack_from("<Q", b, i)[0]
                c = [(q >> (14 * k)) & 0x3FFF for k in range(4)]  # w, z, y, x
                c = [(v - 0x4000 if v & 0x2000 else v) / 4096.0 for v in c]
                out.append((f, (c[3], c[2], c[1], c[0]))); f += q >> 56
        elif self.comp == 7:
            for i in range(0, len(b), 4):
                q = struct.unpack_from("<I", b, i)[0]
                c = [(q >> (7 * k)) & 0x7F for k in range(4)]  # w, z, y, x
                c = (c[3], c[2], c[1], c[0])
                out.append((f, tuple(add[k] + mult[k] * c[k] / 127.0 for k in range(4)))); f += q >> 28
        else:
            raise ValueError("unknown compression %d" % self.comp)
        return out

    def describe(self):
        k = self.keys()
        return "%-8s bone %3d comp %d jtype %2d w %.2f keys %3d first %s" % (
            USAGE.get(self.usage, self.usage), self.bone, self.comp, self.jtype, self.weight,
            len(k), "(" + ", ".join("%.3f" % x for x in k[0][1]) + ")")

    def copy(self):
        n = Track()
        for s in Track.__slots__:
            setattr(n, s, getattr(self, s))
        return n


class Motion:
    __slots__ = ("frames", "loop", "end_trans", "end_rot", "events", "tracks", "src_tracks", "src_events")

    def copy(self):
        m = Motion()
        m.frames, m.loop, m.end_trans, m.end_rot = self.frames, self.loop, self.end_trans, self.end_rot
        m.events = [(ids, None if runs is None else list(runs)) for ids, runs in self.events]
        m.tracks = [t.copy() for t in self.tracks]
        m.src_tracks = None  # a copy gets its own track array (its track list usually differs)
        m.src_events = list(self.src_events)
        return m


class LMT:
    def __init__(self, data=None):
        self.version = 0x38
        self.motions = []  # None = empty slot
        if data is not None:
            self.load(data)

    def load(self, d):
        magic, self.version, n = struct.unpack_from("<4sHH", d, 0)
        if magic != b"LMT\0" or self.version != 0x38:
            raise ValueError("not an LMT v0x38")
        offs = struct.unpack_from("<%dI" % n, d, 8)
        self.motions = []
        for o in offs:
            if not o:
                self.motions.append(None)
                continue
            m = Motion()
            to, nt, m.frames, m.loop = struct.unpack_from("<IIIi", d, o)
            m.end_trans = struct.unpack_from("<4f", d, o + 0x10)
            m.end_rot = struct.unpack_from("<4f", d, o + 0x20)
            m.events, m.src_events, m.src_tracks = [], [], to
            for g in EVENT_GROUPS:
                ids = d[o + g:o + g + 0x40]
                cnt, eo = struct.unpack_from("<II", d, o + g + 0x40)
                runs = [struct.unpack_from("<II", d, eo + 8 * i) for i in range(cnt)] if eo else None
                m.events.append((ids, runs))
                m.src_events.append(eo or None)
            m.tracks = []
            for i in range(nt):
                t = Track()
                p = to + TRACK * i
                t.comp, t.usage, t.jtype, t.bone, t.weight, bs, bo = struct.unpack_from("<BBBBfII", d, p)
                t.ref = struct.unpack_from("<4f", d, p + 0x10)
                bnd = struct.unpack_from("<I", d, p + 0x20)[0]
                t.buf = d[bo:bo + bs] if bs else b""
                t.bounds = d[bnd:bnd + 0x20] if bnd else b""
                t.src_buf, t.src_bnd = (bo if bs else None), (bnd or None)
                m.tracks.append(t)
            self.motions.append(m)
        return self

    def save(self):
        """Canonical layout (see the module doc). A block that came from the source file and lies inside a block
        already written (Capcom's tool shares identical key buffers / bounds / event lists between motions) is not
        written again but pointed into the earlier copy, as in the source."""
        n = len(self.motions)
        hdr_size = (8 + 4 * n + 15) & ~15
        mot_off, k = [], 0
        for m in self.motions:
            if m is None:
                mot_off.append(0)
            else:
                mot_off.append(hdr_size + MOTION_HDR * k)
                k += 1
        pos = [hdr_size + MOTION_HDR * k]
        body = []
        written = []  # (source start, source end, new start, bytes)

        def place(src, data):
            if not data:
                return 0
            if src is not None:
                for s, e, p, blk in written:
                    if s <= src and src + len(data) <= e and blk[src - s:src - s + len(data)] == data:
                        return p + (src - s)
            p = pos[0]
            body.append(data)
            pos[0] += len(data)
            if src is not None:
                written.append((src, src + len(data), p, data))
            return p

        hdrs = []
        for m in self.motions:
            if m is None:
                continue
            to = pos[0]
            slot = len(body)
            body.append(b"")  # track array, filled in below
            pos[0] += TRACK * len(m.tracks)
            tracks = []
            for t in m.tracks:
                bo = place(getattr(t, "src_buf", None), t.buf)
                bn = place(getattr(t, "src_bnd", None), t.bounds)
                tracks.append((t, bo, bn))
            body[slot] = b"".join(t.pack(bo, bn) for t, bo, bn in tracks)
            src_ev = getattr(m, "src_events", None) or [None] * len(m.events)
            h = struct.pack("<IIIi4f4f", to, len(m.tracks), m.frames, m.loop, *m.end_trans, *m.end_rot)
            for (ids, runs), se in zip(m.events, src_ev):
                if runs is None:
                    eo = 0
                elif not runs:
                    eo = pos[0]
                else:
                    eo = place(se, b"".join(struct.pack("<II", *r) for r in runs))
                h += ids + struct.pack("<II", len(runs or ()), eo)
            assert len(h) == MOTION_HDR
            hdrs.append(h)
        out = struct.pack("<4sHH", b"LMT\0", self.version, n) + struct.pack("<%dI" % n, *mot_off)
        out += b"\0" * (hdr_size - len(out))
        out += b"".join(hdrs) + b"".join(body)
        assert len(out) == pos[0]
        return out


def bank_index(motion_no):
    """uModel motion number -> (bank = LMT slot in uModel+0xAD4[16], index in that LMT)."""
    return (motion_no >> 8) & 0xF, motion_no & 0xFF
