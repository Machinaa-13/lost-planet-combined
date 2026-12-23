"""LP2 sound container formats (Echo): SPAC v10 (rSoundPackage), SREQ v18 (rSoundRequest), SEG v8
(rSoundSeGenerator), plus LP1's FWSE wave decoder and an MS-ADPCM encoder. Python 3 stdlib only.

Every writer rebuilds every LP2 file of its kind byte for byte (selftest() below; run `python lp1_sound_fmt.py`).

SPAC v10 (loader 0x006978A0 / 0x00697A20)
  0x00 'SPAC', 10, nWave, nProgram, nSplit, off programs, off splits, off sample pool
  0x20 per wave: a RIFF header without its samples ('fmt ' 50 bytes MS-ADPCM mono, 'data' header, 'smpl' 60 bytes:
       one loop, type 0, start/end in samples, end 0 = no loop), or -1 (4 bytes) for an empty slot
  programs 0x14: id, split count, volume (f32 dB), 0, runtime
  splits   0x2C: program id, split no, volume dB (f32), pitch?, ?, 0, 0, 0, ?, ?, wave index
  pool: the waves' sample data, in wave order.
  LP1's v3 has the same container with 0x400-byte 'FWSE' wave headers and integer 0..127 volumes.
SREQ v18 (loader 0x00582870 / 0x005829F0)
  0x00 'SREQ', 18, nRequest, nA, nB, nC, h6, off package-path table, off random-table path (-1), off A, B, C, D
  0x34 requests 0xA0: +0 u16 number, +0x24 u16 split, +0x28/+0x2C volume dB, +0x90 package index, +0x94 A index
  then the package-path table (u32 offsets), the strings (padded to 16), A/B/C.
SEG v8 (loader rSoundSeGenerator::vfunc_09 0x00FE9460; record copy 0x00FE7A00)
  0x00 'SEG\\0', u16 8, u16 nRecord, u16 nBox, u16 0x2C0 (record size), u32 0x30 (box size)
  records 0x2C0 (dwords): 0 SHAPE (1 = 4 corners at one height + Height0, 3 = 4 corners + 4 heights),
    1 SHUTOUT ID, 4-6/8-10/12-14/16-18 SetPos0..3, 0x14-0x17 Height0..3, 0x18 Radius, 0x19 CHECK,
    0x1A/0x1B angles, 0x1C CHECK CONDITIONAL NO, 0x1D SUCCESS (1 SE, 2 stream, 4 curve set, 0x20 sequence,
    0x80 sub mixer, 8 reverb), 0x1E SE request no, byte 0x7C SE path[64], 0x2F SE-out no, 0xC0 path,
    0x40 stream request no, 0x104 stream path, 0x51 stream-out no, 0x148 path, 0x188 curve path,
    0x1C8 sequence path, 0x82 sequence ids (4 bytes), 0x20C / 0x24C sub mixer paths, 0xA4 SET REVERB,
    0xA5 REVERBOUT, 0xA7 GENERATOR NO, 0xA8 SHUTOUT VOLUME, 0xAB UNIQUE ID, 0xAC-0xAF FreeWork. "NONE" = no path.
"""
import struct

# ------------------------------------------------------------------ SPAC v10


class Spac:
    def __init__(self, d=None):
        self.version = 10
        self.waves = []      # [header bytes or None, sample bytes]
        self.programs = []   # raw 0x14
        self.splits = []     # raw 0x2C
        if d is not None:
            self.load(d)

    def load(self, d):
        m, self.version, nw, npg, nsp, opg, osp, opool = struct.unpack_from("<4s7I", d)
        if m != b"SPAC":
            raise ValueError("not SPAC")
        o, pool = 0x20, opool
        for i in range(nw):
            if struct.unpack_from("<i", d, o)[0] == -1:
                self.waves.append([None, b""])
                o += 4
                continue
            rs = struct.unpack_from("<I", d, o + 4)[0]
            p, ds = o + 12, None
            while ds is None:
                cid, sz = struct.unpack_from("<4sI", d, p)
                if cid == b"data":
                    ds = sz
                p += 8 + (0 if cid == b"data" else sz + (sz & 1))
            hl = rs - ds + 8
            self.waves.append([d[o:o + hl], d[pool:pool + ds]])
            pool += ds
            o += hl
        self.programs = [d[opg + 0x14 * i:opg + 0x14 * (i + 1)] for i in range(npg)]
        self.splits = [d[osp + 0x2C * i:osp + 0x2C * (i + 1)] for i in range(nsp)]
        self.tail = d[pool:]
        return self

    def save(self):
        body = bytearray()
        for h, _ in self.waves:
            body += h if h is not None else struct.pack("<i", -1)
        opg = 0x20 + len(body)
        osp = opg + 0x14 * len(self.programs)
        opool = osp + 0x2C * len(self.splits)
        out = bytearray(struct.pack("<4s7I", b"SPAC", self.version, len(self.waves), len(self.programs),
                                    len(self.splits), opg, osp, opool))
        out += body
        for t in self.programs + self.splits:
            out += t
        for _, s in self.waves:
            out += s
        out += getattr(self, "tail", b"")
        return bytes(out)


def riff_header(fmt, nbytes, loop=None, smpl_tpl=None):
    """RIFF header without samples, as SPAC v10 stores it: 'fmt ', 'data' (size only), 'smpl' (one loop)."""
    sm = bytearray(smpl_tpl) if smpl_tpl else bytearray(struct.pack("<9I6I", 0, 0, 20833, 60, 0, 0, 0, 1, 0,
                                                                     0, 0, 0, 0, 0, 1))
    if loop:
        struct.pack_into("<II", sm, 44, loop[0], loop[1])
    else:
        struct.pack_into("<II", sm, 44, 0, 0)
    chunks = b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", nbytes) + \
             b"smpl" + struct.pack("<I", len(sm)) + bytes(sm)
    riff_size = 4 + len(chunks) + nbytes
    return b"RIFF" + struct.pack("<I", riff_size) + b"WAVE" + chunks


# ------------------------------------------------------------------ SREQ v18


class Sreq:
    def __init__(self, d=None):
        self.version, self.h6 = 18, 0
        self.requests, self.packages, self.A, self.B, self.C = [], [], [], [], []
        self.random = None
        if d is not None:
            self.load(d)

    def load(self, d):
        h = struct.unpack_from("<4s12i", d)
        if h[0] != b"SREQ":
            raise ValueError("not SREQ")
        self.version, n, na, nb, nc, self.h6, opath, orand, oa, ob, oc, od = h[1:13]
        rs = 0xA0 if self.version >= 18 else 0x98
        self.requests = [d[0x34 + rs * i:0x34 + rs * (i + 1)] for i in range(n)]
        npk = 1 + max([struct.unpack_from("<i", r, 0x90 if rs == 0xA0 else 0x88)[0] for r in self.requests] + [-1]) \
            if self.requests else 0
        # the path table runs up to the first string
        offs = []
        p = opath
        first = None
        while first is None or p < first:
            o = struct.unpack_from("<I", d, p)[0]
            offs.append(o)
            first = o if first is None else min(first, o)
            p += 4
        self.packages = [d[o:d.index(b"\0", o)].decode("latin1") for o in offs]
        self.random = None if orand < 0 else d[orand:d.index(b"\0", orand)].decode("latin1")
        self.A = [d[oa + 12 * i:oa + 12 * (i + 1)] for i in range(na)]
        self.B = [d[ob + 0x1C * i:ob + 0x1C * (i + 1)] for i in range(nb)]
        self.C = [d[oc + 0x10 * i:oc + 0x10 * (i + 1)] for i in range(nc)]
        return self

    def save(self):
        rs = 0xA0 if self.version >= 18 else 0x98
        opath = 0x34 + rs * len(self.requests)
        strs = bytearray()
        so = opath + 4 * len(self.packages)
        offs = []
        for s in self.packages:
            offs.append(so + len(strs))
            strs += s.encode("latin1") + b"\0"
        orand = -1
        if self.random is not None:
            orand = so + len(strs)
            strs += self.random.encode("latin1") + b"\0"
        while (so + len(strs)) % 16:
            strs += b"\0"
        oa = so + len(strs)
        ob = oa + 12 * len(self.A)
        oc = ob + 0x1C * len(self.B)
        od = oc + 0x10 * len(self.C)
        out = bytearray(struct.pack("<4s12i", b"SREQ", self.version, len(self.requests), len(self.A), len(self.B),
                                    len(self.C), self.h6, opath, orand, oa, ob, oc, od))
        for r in self.requests:
            out += r
        for o in offs:
            out += struct.pack("<I", o)
        out += strs
        for t in self.A + self.B + self.C:
            out += t
        return bytes(out)


# ------------------------------------------------------------------ SEG v8

SEG_REC = 0x2C0
SEG_BOX = 0x30


class Seg:
    def __init__(self, d=None):
        self.version, self.records, self.boxes = 8, [], []
        if d is not None:
            self.load(d)

    def load(self, d):
        m, self.version, n, nb, rsz, bsz = struct.unpack_from("<4sHHHHI", d)
        if m != b"SEG\0" or rsz != SEG_REC or bsz != SEG_BOX:
            raise ValueError("not SEG v8")
        self.records = [d[16 + SEG_REC * i:16 + SEG_REC * (i + 1)] for i in range(n)]
        b0 = 16 + SEG_REC * n
        self.boxes = [d[b0 + SEG_BOX * i:b0 + SEG_BOX * (i + 1)] for i in range(nb)]
        return self

    def save(self):
        out = bytearray(struct.pack("<4sHHHHI", b"SEG\0", self.version, len(self.records), len(self.boxes),
                                    SEG_REC, SEG_BOX))
        for r in self.records + self.boxes:
            out += r
        return bytes(out)


def seg_path(rec, off, path):
    """Set a 64-byte path field of a SEG record (bytearray). LP2 leaves memory garbage after the NUL; ours is zeroed."""
    b = (path or "NONE").encode("latin1")
    assert len(b) < 64, path
    rec[off:off + 64] = b + b"\0" * (64 - len(b))


# ------------------------------------------------------------------ LP1 FWSE (MT Framework IMA)

_STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
         107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
         876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
         5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
         24623, 27086, 29794, 32767]
_MTF_INDEX = [8, 6, 4, 2, -1, -1, -1, -1, -1, -1, -1, -1, 2, 4, 6, 8]


def fwse_info(h):
    """FWSE header: (version, data size, header size, channels, samples, rate, bits, loop start, loop end)."""
    m, ver, size, hsz, ch, ns, rate, bits, ls, le = struct.unpack_from("<4s9i", h)
    if m != b"FWSE":
        raise ValueError("not FWSE")
    return dict(version=ver, size=size, header=hsz, channels=ch, samples=ns, rate=rate, bits=bits, loop=(ls, le))


def fwse_decode(data, samples):
    """Mono MT Framework IMA ADPCM -> list of int16. High nibble first; delta = step * (2n - 15) on an 18-bit
    history, output >> 4; step index table symmetric around 7.5 (offset-coded nibbles). Checked on LP1 ambience:
    no DC drift, no clipping, smooth (second difference / RMS 0.08)."""
    h, si, out = 0, 0, []
    ap = out.append
    for b in data:
        for n in (b >> 4, b & 15):
            h += _STEP[si] * (2 * n - 15)
            if h > 0x7FFFF:
                h = 0x7FFFF
            elif h < -0x80000:
                h = -0x80000
            si += _MTF_INDEX[n]
            si = 0 if si < 0 else (88 if si > 88 else si)
            ap(h >> 4)
    return out[:samples]


# ------------------------------------------------------------------ MS-ADPCM (mono) encoder

_COEF = [(256, 0), (512, -256), (0, 0), (192, 64), (240, 0), (460, -208), (392, -232)]
_ADAPT = [230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230]


def msadpcm_fmt(rate=48000, spb=128):
    """WAVEFORMATEX + ADPCM extension, mono, the layout LP2's SPAC waves use (50 bytes, block align 70)."""
    ba = 7 + (spb - 2) // 2
    ext = struct.pack("<HH", spb, len(_COEF)) + b"".join(struct.pack("<hh", a, b) for a, b in _COEF)
    return struct.pack("<HHIIHHH", 2, 1, rate, rate * ba // spb, ba, 4, len(ext)) + ext


def _enc_block(x, ci):
    c1, c2 = _COEF[ci]
    s2, s1 = x[0], x[1]
    d0 = abs(x[2] - x[1]) if len(x) > 2 else 16
    delta = max(16, (d0 * 4) // 3 if d0 else 16)
    hdr = (ci, delta, s1, s2)
    nib, err = [], 0
    for v in x[2:]:
        pred = (s1 * c1 + s2 * c2) >> 8
        e = v - pred
        q = int(round(e / delta)) if delta else 0
        q = -8 if q < -8 else (7 if q > 7 else q)
        r = pred + q * delta
        r = -32768 if r < -32768 else (32767 if r > 32767 else r)
        err += (v - r) * (v - r)
        nib.append(q & 15)
        s2, s1 = s1, r
        delta = (_ADAPT[q & 15] * delta) >> 8
        if delta < 16:
            delta = 16
    return err, hdr, nib


def msadpcm_encode(pcm, spb=128):
    """int16 list (length a multiple of spb) -> MS-ADPCM mono bytes. FastConv 2026-12-04: numpy over all blocks and
    the 7 coefficient sets at once (_msadpcm_encode_np, the same bytes); LPC_PURE_PYTHON=1 or no numpy: the loop below."""
    import os
    if os.environ.get("LPC_PURE_PYTHON") != "1":
        try:
            import numpy  # noqa: F401
        except ImportError:
            pass
        else:
            return _msadpcm_encode_np(pcm, spb)
    return _py_msadpcm_encode(pcm, spb)


_ORDER = (0, 1, 4, 5, 6, 3, 2)   # msadpcm_encode's try order: the first one with the smallest error wins


def _msadpcm_encode_np(pcm, spb=128, chunk=32768):
    """= _py_msadpcm_encode: per block, _enc_block for every coefficient set in _ORDER, the first smallest error
    (the loop's strict < and its stop at error 0 pick the same one). Same integer steps: >> on int64 is the floor
    shift, e / delta is the same double and np.rint rounds half to even like round()."""
    import numpy as np
    x = np.asarray(pcm, dtype=np.int64)
    nb = (len(x) + spb - 1) // spb
    if nb == 0:
        return b""
    if len(x) < nb * spb:
        x = np.concatenate([x, np.zeros(nb * spb - len(x), np.int64)])
    X = x.reshape(nb, spb)
    C1 = np.array([_COEF[c][0] for c in _ORDER], np.int64)[None, :]
    C2 = np.array([_COEF[c][1] for c in _ORDER], np.int64)[None, :]
    ADAPT = np.array(_ADAPT, np.int64)
    ba = 7 + (spb - 2) // 2
    out = np.zeros((nb, ba), np.uint8)
    for b0 in range(0, nb, chunk):
        Xb = X[b0:b0 + chunk]
        n = len(Xb)
        s2 = np.repeat(Xb[:, 0:1], 7, axis=1)
        s1 = np.repeat(Xb[:, 1:2], 7, axis=1)
        d0 = np.abs(Xb[:, 2] - Xb[:, 1]) if spb > 2 else np.full(n, 16, np.int64)
        delta0 = np.maximum(16, np.where(d0 != 0, (d0 * 4) // 3, 16))
        delta = np.repeat(delta0[:, None], 7, axis=1)
        err = np.zeros((n, 7), np.int64)
        nib = np.zeros((spb - 2, n, 7), np.uint8)
        for t in range(2, spb):
            v = Xb[:, t:t + 1]
            pred = (s1 * C1 + s2 * C2) >> 8
            e = v - pred
            q = np.rint(e / delta).astype(np.int64)
            q = np.clip(q, -8, 7)
            r = np.clip(pred + q * delta, -32768, 32767)
            d = v - r
            err += d * d
            qn = q & 15
            nib[t - 2] = qn
            s2, s1 = s1, r
            delta = np.maximum(16, (ADAPT[qn] * delta) >> 8)
        best = np.argmin(err, axis=1)                       # first minimum = the loop's choice
        rows = np.arange(n)
        ci = np.array(_ORDER, np.int64)[best]
        dl = delta0
        if (dl > 0xFFFF).any() or (Xb[:, :2] < -32768).any() or (Xb[:, :2] > 32767).any():
            raise struct.error("block header out of range (the pure-Python encoder fails the same way)")
        o = out[b0:b0 + n]
        o[:, 0] = ci
        o[:, 1:3] = dl.astype("<u2").view(np.uint8).reshape(n, 2)
        o[:, 3:5] = Xb[:, 1].astype("<i2").view(np.uint8).reshape(n, 2)
        o[:, 5:7] = Xb[:, 0].astype("<i2").view(np.uint8).reshape(n, 2)
        nb_ = nib[:, rows, best].T                          # (n, spb - 2)
        o[:, 7:] = (nb_[:, 0::2] << 4) | nb_[:, 1::2]
    return out.tobytes()


def _py_msadpcm_encode(pcm, spb=128):
    """int16 list (length a multiple of spb) -> MS-ADPCM mono bytes (the pure-Python reference)."""
    out = bytearray()
    for b in range(0, len(pcm), spb):
        x = list(pcm[b:b + spb]) + [0] * max(0, spb - len(pcm[b:b + spb]))
        best = None
        for ci in (0, 1, 4, 5, 6, 3, 2):
            r = _enc_block(x, ci)
            if best is None or r[0] < best[0]:
                best = r
            if best[0] == 0:
                break
        _, (ci, delta, s1, s2), nib = best
        out += struct.pack("<BHhh", ci, delta, s1, s2)
        for i in range(0, len(nib), 2):
            out.append((nib[i] << 4) | nib[i + 1])
    return bytes(out)


def msadpcm_decode(data, spb=128):
    """For checking the encoder."""
    ba = 7 + (spb - 2) // 2
    out = []
    for b in range(0, len(data), ba):
        ci, delta, s1, s2 = struct.unpack_from("<BHhh", data, b)
        c1, c2 = _COEF[ci]
        out += [s2, s1]
        for byte in data[b + 7:b + ba]:
            for n in (byte >> 4, byte & 15):
                q = n - 16 if n & 8 else n
                pred = (s1 * c1 + s2 * c2) >> 8
                r = max(-32768, min(32767, pred + q * delta))
                out.append(r)
                s2, s1 = s1, r
                delta = max(16, (_ADAPT[n] * delta) >> 8)
    return out


# ------------------------------------------------------------------ self-test


def selftest():
    """Rebuild every LP2 SPAC / SREQ / SEG in the LP2 copies (arcXmlTmpPC) byte for byte."""
    import os, sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import mtlib
    root = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC")  # read only
    kinds = {mtlib.type_id("rSoundPackage"): ("SPAC", Spac), mtlib.type_id("rSoundRequest"): ("SREQ", Sreq),
             mtlib.type_id("rSoundSeGenerator"): ("SEG", Seg)}
    res = {k: [0, []] for k, _ in kinds.values()}
    seen = set()
    for f in sorted(os.listdir(root)):
        if not f.endswith(".arc"):
            continue
        for e in mtlib.Arc(os.path.join(root, f)).entries:
            if e.type in kinds and (e.type, e.name) not in seen:
                seen.add((e.type, e.name))
                name, cls = kinds[e.type]
                res[name][0] += 1
                try:
                    ok = cls(e.data).save() == e.data
                except Exception as ex:  # noqa
                    ok = False
                if not ok:
                    res[name][1].append(e.name)
    return res


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    for k, (n, bad) in selftest().items():
        print(k, "files", n, "not byte-identical", len(bad), bad[:5])
