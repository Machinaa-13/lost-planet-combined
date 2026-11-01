"""rSoundStreamRequest ('STRQ') reader/writer, LP2 v22 and LP1 v16 (Echo, LP1 sound in LP2).

Layout (from the LP2 loader rSoundStreamRequest::vfunc_09 0x00581550, checked on all 151 LP2 files):
  header 0x3C: 'STRQ', u32 version (22 LP2 / 16 LP1), nStream, nSection, nA, nB, nC, u32 h7,
               off streams (0x3C), off sections, off random-table path (-1 = none), off A, off B, off C, off D
  streams  0x18 each: name offset, file size, total samples, channels, loop start, loop end (-1/-1 = no loop)
  sections LP2 0xA8 / LP1 0xA0 each ("requests"), then align 16
  A 12 bytes, B 0x1C, C 0x10 each; D (= this+0xA0) has no count (empty in every file); then the string table
  (stream names, NUL-terminated, in stream order).
LP2 section fields used by the play code (FUN_00579ff0 / FUN_00579e30):
  +0x00 u16 request number      +0x04 category (1 BGM, 2 ambience BGN, 5 event)   +0x08 command
  (1 play, 5 play with fade-in of +0x68 ms, 10 play paused/prepared, 11 resume?, 2/3 stop/fade?, 6..9 parameter
  changes, 0 nothing), +0x24 s16 next request to chain (-1 end), +0x28 f32 volume dB, +0x98 stream index (-1 none),
  +0xA0/+0xA4 runtime pointers (garbage in files).
Python 3 stdlib only.
"""
import struct

HDR = struct.Struct("<4s14i")


class Strq:
    def __init__(self, data=None):
        self.version, self.h7 = 22, 0
        self.streams = []    # [name, size, samples, channels, loop_start, loop_end]
        self.sections = []   # raw bytes
        self.A, self.B, self.C = [], [], []
        self.random = None
        if data is not None:
            self.load(data)

    @property
    def secsize(self):
        return 0xA8 if self.version >= 22 else 0xA0

    def load(self, d):
        h = HDR.unpack_from(d, 0)
        if h[0] != b"STRQ":
            raise ValueError("not STRQ")
        self.version = h[1]
        ns, nsec, na, nb, nc, self.h7 = h[2], h[3], h[4], h[5], h[6], h[7]
        ost, osec, orand, oa, ob, oc, od = h[8:15]
        self.streams = []
        for i in range(ns):
            e = list(struct.unpack_from("<6i", d, ost + 0x18 * i))
            name = d[e[0]:d.index(b"\0", e[0])].decode("latin1")
            self.streams.append([name] + e[1:])
        ss = self.secsize
        self.sections = [d[osec + ss * j:osec + ss * (j + 1)] for j in range(nsec)]
        self.A = [d[oa + 12 * i:oa + 12 * i + 12] for i in range(na)]
        self.B = [d[ob + 0x1C * i:ob + 0x1C * i + 0x1C] for i in range(nb)]
        self.C = [d[oc + 0x10 * i:oc + 0x10 * i + 0x10] for i in range(nc)]
        self.random = None if orand < 0 else d[orand:d.index(b"\0", orand)].decode("latin1")
        return self

    def save(self):
        ns = len(self.streams)
        ost = HDR.size
        osec = ost + 0x18 * ns
        p = osec + self.secsize * len(self.sections)
        p = (p + 15) & ~15
        oa = p
        ob = oa + 12 * len(self.A)
        oc = ob + 0x1C * len(self.B)
        od = oc + 0x10 * len(self.C)
        strs = bytearray()
        names = []
        for s in self.streams:
            names.append(od + len(strs))
            strs += s[0].encode("latin1") + b"\0"
        orand = -1
        if self.random is not None:
            orand = od + len(strs)
            strs += self.random.encode("latin1") + b"\0"
        out = bytearray(HDR.pack(b"STRQ", self.version, ns, len(self.sections), len(self.A), len(self.B), len(self.C),
                                 self.h7, ost, osec, orand, oa, ob, oc, od))
        for s, no in zip(self.streams, names):
            out += struct.pack("<6i", no, *s[1:])
        for sec in self.sections:
            assert len(sec) == self.secsize
            out += sec
        out = out.ljust(oa, b"\0")
        for t in self.A + self.B + self.C:
            out += t
        out += strs
        return bytes(out)

    # --- section helpers (LP2 v22)
    @staticmethod
    def sec_get(sec):
        return list(struct.unpack("<42I", sec))

    @staticmethod
    def sec_put(w):
        return struct.pack("<42I", *[x & 0xFFFFFFFF for x in w])

    def requests(self):
        return {struct.unpack_from("<H", s, 0)[0]: i for i, s in enumerate(self.sections)}


def selftest(files):
    """files: {name: bytes}. Every LP2 file must rebuild byte for byte."""
    bad = [k for k, d in files.items() if Strq(d).save() != d]
    return len(files), bad
