"""Shared helpers for the LP1 -> LP2 port tools (Python 3 stdlib only).

- PE: minimal reader for the two game programs (read-only).
- mt_crc / type_id: MT Framework type IDs (CRC32 table, init 0xFFFFFFFF, no final XOR, & 0x7FFFFFFF).
- Arc: read / write MT .arc (LP1 = v7, LP2 = v8; same 0x50-byte entry layout).
- dti tables for both games, with resource extensions (class vtable slot 6 = mov eax, "ext"; ret).
"""
import csv, functools, os, struct, zlib
import lpcio

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
# Pipeline2 2026-12-02: inputs a converter needs that aren't in git (captures, hand-made files): the merge train and the
# lead's install run converters from CLEAN checkouts (empty scratch\), so they go here, one folder for every checkout
SHARED_INPUTS = os.path.join(ROOT, "shared-inputs")
LP1_EXE = os.path.join(ROOT, "source-files", "LP1", "LostPlanetDX10.exe")
LP2_EXE = os.path.join(ROOT, "source-files", "LP2", "LP2DX11.exe.unpacked.exe")


class PE:
    def __init__(self, path):
        self.d = open(path, "rb").read()
        e = struct.unpack_from("<I", self.d, 0x3C)[0]
        nsec = struct.unpack_from("<H", self.d, e + 6)[0]
        opt = struct.unpack_from("<H", self.d, e + 20)[0]
        self.base = struct.unpack_from("<I", self.d, e + 24 + 28)[0]
        self.secs = []
        for i in range(nsec):
            o = e + 24 + opt + 40 * i
            name = self.d[o:o + 8].rstrip(b"\0").decode()
            vsz, va, rsz, ro = struct.unpack_from("<IIII", self.d, o + 8)
            self.secs.append((name, self.base + va, vsz, ro, rsz))

    def off(self, va):
        for _, s, vsz, ro, rsz in self.secs:
            if s <= va < s + max(vsz, rsz):
                return ro + (va - s) if va - s < rsz else None
        return None

    def u32(self, va):
        o = self.off(va)
        return None if o is None else struct.unpack_from("<I", self.d, o)[0]

    def raw(self, va, n):
        o = self.off(va)
        return None if o is None else self.d[o:o + n]

    def cstr(self, va, maxlen=128):
        o = self.off(va)
        if o is None:
            return None
        e = self.d.find(b"\0", o, o + maxlen)
        s = self.d[o:e]
        return s.decode("latin1") if s and all(32 <= c < 127 for c in s) else None

    def find_all(self, pat):
        i = self.d.find(pat)
        while i >= 0:
            yield i
            i = self.d.find(pat, i + 1)

    def va(self, off):
        for _, s, vsz, ro, rsz in self.secs:
            if ro <= off < ro + rsz:
                return s + (off - ro)
        return None


_T = []
for _n in range(256):
    _c = _n
    for _ in range(8):
        _c = (_c >> 1) ^ 0xEDB88320 if _c & 1 else _c >> 1
    _T.append(_c)


def mt_crc(s, init=0xFFFFFFFF):
    c = init
    for b in s.encode("latin1") if isinstance(s, str) else s:
        c = _T[(c ^ b) & 0xFF] ^ (c >> 8)
    return c


def type_id(name):
    """LP2 (MT Framework 1.x late) type ID."""
    return mt_crc(name) & 0x7FFFFFFF


def _mt19937_first(seed):
    """First tempered output of the old MT19937 (sgenrand with the 69069 LCG), as LP1's 0x00418780/0x00418890."""
    m = [0] * 624
    s = seed & 0xFFFFFFFF
    for i in range(624):
        hi = s & 0xFFFF0000
        s = (s * 69069 + 1) & 0xFFFFFFFF
        m[i] = hi | (s >> 16)
        s = (s * 69069 + 1) & 0xFFFFFFFF
    # only element 0 of the twisted state is needed for the first output
    y = (m[0] & 0x80000000) | (m[1] & 0x7FFFFFFF)
    y = m[397] ^ (y >> 1) ^ (0x9908B0DF if y & 1 else 0)
    y ^= y >> 11
    y ^= (y << 7) & 0x9D2C5680
    y ^= (y << 15) & 0xEFC60000
    y ^= y >> 18
    return y & 0xFFFFFFFF


@functools.lru_cache(maxsize=None)   # FastConv 2026-12-04: pure, and 4.6 s of 37 x 4356 calls per stage_mod run
def lp1_type_id(name):
    """LP1 (MT Framework 2006/07) type ID, LostPlanetDX10.exe 0x0063F5F0: for each character pair
    (c[i], c[i+1]) (the last pair uses the terminating 0), seed MT19937 with ((c[i]-0x20)<<6 | (c[i+1]-0x20))
    and XOR the first output into the hash; result & 0x7FFFFFFF. NOT the CRC32 that LP2 uses."""
    b = name.encode("latin1") + b"\0"
    h = 0
    for i in range(len(b) - 1):
        c0 = b[i] - 256 if b[i] > 127 else b[i]
        c1 = b[i + 1] - 256 if b[i + 1] > 127 else b[i + 1]
        h ^= _mt19937_first((((c0 - 0x20) << 6) | (c1 - 0x20)) & 0xFFFFFFFF)
    return h & 0x7FFFFFFF


# ---------------------------------------------------------------- ARC
class ArcEntry:
    """FastConv 2026-12-04: an entry read from a file decompresses on its first .data access (most converters open
    whole archives for a few entries: zlib was most of osf / sound / env / mission's time). Same bytes."""
    __slots__ = ("name", "type", "csize", "dsize", "flags", "offset", "_data", "_raw")

    def __init__(self):
        self._data = None
        self._raw = None

    @property
    def data(self):
        if self._raw is not None:
            raw, self._raw = self._raw, None
            self._data = zlib.decompress(raw) if self.csize != self.dsize or raw[:1] == b"\x78" else raw
        return self._data

    @data.setter
    def data(self, v):
        self._raw = None
        self._data = v

    def __repr__(self):
        return "<%s.%08X %d>" % (self.name, self.type, self.dsize)


class Arc:
    """MT .arc: 'ARC\\0', u16 version, u16 count, count x 0x50 entries, data.
    Entry: char name[64]; u32 type; u32 csize; u32 dsize | flags<<29 (0x40000000 seen); u32 offset."""

    def __init__(self, path=None):
        self.version = 8
        self.entries = []
        if path:
            self.load(open(path, "rb").read())

    def load(self, d):
        magic, self.version, n = struct.unpack_from("<4sHH", d, 0)
        if magic != b"ARC\0":
            raise ValueError("not an ARC")
        for i in range(n):
            o = 8 + 0x50 * i
            e = ArcEntry()
            e.name = d[o:o + 64].split(b"\0")[0].decode("latin1")
            e.type, e.csize, sz, e.offset = struct.unpack_from("<IIII", d, o + 64)
            e.dsize, e.flags = sz & 0x1FFFFFFF, sz >> 29
            e._raw = d[e.offset:e.offset + e.csize]
            self.entries.append(e)
        return self

    def add(self, name, typ, data, flags=2):
        e = ArcEntry()
        e.name, e.type, e.data, e.flags = name, typ, data, flags
        e.dsize = len(data)
        self.entries.append(e)
        return e

    def save(self, path, version=None, level=6):
        v = self.version if version is None else version
        n = len(self.entries)
        hdr = bytearray(struct.pack("<4sHH", b"ARC\0", v, n))
        body = bytearray()
        # MT aligns the data start; LP2 archives start data at 0x8000 (ARCtool does the same)
        start = max(0x8000, (8 + 0x50 * n + 0x7FFF) & ~0x7FFF)
        for e in self.entries:
            comp = zlib.compress(e.data, level)
            off = start + len(body)
            body += comp
            nm = e.name.encode("latin1")
            assert len(nm) < 64, e.name
            hdr += nm.ljust(64, b"\0")
            hdr += struct.pack("<IIII", e.type, len(comp), len(e.data) | (e.flags << 29), off)
        hdr = hdr.ljust(start, b"\0")
        with lpcio.open(path, "wb") as f:   # a new file: never through a game copy's hard link
            f.write(hdr)
            f.write(body)


# ---------------------------------------------------------------- DTI tables
def _ext_from_vtable(pe, vt, slot=6):
    if not vt:
        return None
    fn = pe.u32(vt + 4 * slot)
    b = pe.raw(fn, 6) if fn else None
    if b and b[0] == 0xB8 and b[5] == 0xC3:
        s = b[1:5].split(b"\0")[0]
        if s and all(0x20 < c < 0x7F for c in s):
            return s.decode()
    return None


def lp1_classes():
    """{type_id: dict(name, parent, size, ext, vtable)} from work/structure/lp1/dti.csv + LP1 exe."""
    pe = PE(LP1_EXE)
    rows = list(csv.DictReader(open(os.path.join(WORK, "structure", "lp1", "dti.csv"), encoding="utf-8")))
    byname = {r["name"]: r for r in rows}

    def is_res(r):
        seen = 0
        while r and seen < 40:
            if r["name"] == "cResource":
                return True
            r = byname.get(r["parent"])
            seen += 1
        return False

    out = {}
    for r in rows:
        vt = int(r["class_vtable"], 16) if r["class_vtable"] else 0
        res = is_res(r)
        # dti.csv's type_id column assumed LP2's CRC32; LP1 hashes names with MT19937 (see lp1_type_id)
        tid = lp1_type_id(r["name"]) if r["id_source"].startswith("crc") else int(r["type_id"], 16)
        out[tid] = dict(name=r["name"], parent=r["parent"], size=int(r["size"], 16), dti=int(r["dti"], 16),
                        vtable=vt, resource=res, ext=_ext_lp1(pe, vt) if res else None)
    return out


def _ext_lp1(pe, vt, slot=6):
    """LP1's slot 6 is `mov eax, <pointer to "ext">; ret` (LP2 puts the characters in the immediate)."""
    if not vt:
        return None
    fn = pe.u32(vt + 4 * slot)
    b = pe.raw(fn, 6) if fn else None
    if b and b[0] == 0xB8 and b[5] == 0xC3:
        return pe.cstr(struct.unpack_from("<I", b, 1)[0], 16)
    return None


def lp2_classes():
    rows = csv.DictReader(open(os.path.join(WORK, "structure", "type_ids.csv"), encoding="utf-8"))
    out = {}
    for r in rows:
        out[int(r["dti_id"], 16)] = dict(name=r["class"], parent=r["parent"], resource=r["is_resource"] == "1",
                                         ext=r["extension"] or None)
    return out
