"""MT Framework .arc (LP2 v8 / LP1 v7): read entries lazily, write. Pure Python (zlib).

  'ARC\\0', u16 version, u16 count, count x 0x50: char name[64], u32 type, u32 compressed size,
  u32 size | flags << 29, u32 offset; data zlib-compressed (stored raw when sizes match and it isn't zlib).
Type = the resource class's type ID: LP2 mt_crc(class name) & 0x7FFFFFFF (rModel 0x58A15856, rTexture 0x241F5DEB);
LP1 uses other IDs (see TYPES_LP1). Entry names have no extension; the type gives it.
"""
import os, struct, zlib

T_MODEL2, T_TEX2 = 0x58A15856, 0x241F5DEB
T_LMT2 = 0x76820D81         # rMotionList (lmt) in LP2
EXT2 = {T_MODEL2: "mod", T_TEX2: "tex", T_LMT2: "lmt"}
# LP1 (MT19937-based IDs, work\lp1-port\lp1_type_ids.csv)
T_MODEL1, T_TEX1, T_LMT1 = 0x1041BD9E, 0x3CAD8076, 0x139EE51D
EXT1 = {T_MODEL1: "mod", T_TEX1: "tex", T_LMT1: "lmt"}


class Entry:
    __slots__ = ("name", "type", "csize", "dsize", "flags", "offset", "_arc", "_data")

    def __init__(self):
        self._data = None

    @property
    def data(self):
        if self._data is None:
            raw = self._arc._read(self.offset, self.csize)
            if self.csize != self.dsize or raw[:1] == b"\x78":
                try:
                    raw = zlib.decompress(raw)
                except zlib.error:
                    pass
            self._data = raw
        return self._data

    @data.setter
    def data(self, v):
        self._data = v
        self.dsize = len(v)

    @property
    def ext(self):
        return EXT2.get(self.type) or EXT1.get(self.type) or "%08X" % self.type

    def __repr__(self):
        return "<%s.%s %d>" % (self.name, self.ext, self.dsize)


class Arc:
    def __init__(self, path=None, data=None):
        self.version = 8
        self.entries = []
        self.path = path
        self._buf = data
        if path or data is not None:
            self._load()

    def _read(self, off, n):
        if self._buf is not None:
            return self._buf[off:off + n]
        with open(self.path, "rb") as f:
            f.seek(off)
            return f.read(n)

    def _load(self):
        if self._buf is not None:
            head = self._buf[:8]
        else:
            with open(self.path, "rb") as f:
                head = f.read(8)
        magic, self.version, n = struct.unpack_from("<4sHH", head, 0)
        if magic != b"ARC\0":
            raise ValueError("not an MT .arc file")
        tab = self._read(8, 0x50 * n)
        for i in range(n):
            o = 0x50 * i
            e = Entry()
            e._arc = self
            e.name = tab[o:o + 64].split(b"\0")[0].decode("latin1")
            e.type, e.csize, sz, e.offset = struct.unpack_from("<IIII", tab, o + 64)
            e.dsize, e.flags = sz & 0x1FFFFFFF, sz >> 29
            self.entries.append(e)

    def find(self, name, typ=None):
        n = name.replace("/", "\\").lower()
        for e in self.entries:
            if e.name.lower() == n and (typ is None or e.type == typ):
                return e
        return None

    def of_type(self, typ):
        return [e for e in self.entries if e.type == typ]

    def add(self, name, typ, data, flags=2):
        e = Entry()
        e._arc = self
        e.name, e.type, e.flags, e.offset, e.csize = name, typ, flags, 0, 0
        e.data = data
        self.entries.append(e)
        return e

    def save(self, path, level=6):
        n = len(self.entries)
        hdr = bytearray(struct.pack("<4sHH", b"ARC\0", self.version, n))
        body = bytearray()
        start = max(0x8000, (8 + 0x50 * n + 0x7FFF) & ~0x7FFF)
        for e in self.entries:
            d = e.data
            comp = zlib.compress(d, level)
            off = start + len(body)
            body += comp
            nm = e.name.encode("latin1")
            if len(nm) >= 64:
                raise ValueError("entry name too long: %s" % e.name)
            hdr += nm.ljust(64, b"\0")
            hdr += struct.pack("<IIII", e.type, len(comp), len(d) | (e.flags << 29), off)
        hdr = hdr.ljust(start, b"\0")
        tmp = path + ".tmp"
        with open(tmp, "wb") as f:
            f.write(hdr)
            f.write(body)
        if os.path.exists(path):
            os.remove(path)     # never write through a hard link (test copies share files)
        os.replace(tmp, path)


def find_resource(start_path, res_path, typ, roots=()):
    """Locate a resource (e.g. a texture path from a model) next to a model file: in the same .arc, an unpacked
    folder (ARCtool layout: <folder>\\<res path>.<ext>), or the extra roots (folders or .arc files).
    Returns bytes or None."""
    ext = EXT2.get(typ) or EXT1.get(typ) or "bin"
    rel = res_path.replace("/", "\\")
    cands = []
    for r in roots:
        if r.lower().endswith(".arc") and os.path.isfile(r):
            try:
                e = Arc(r).find(rel, typ)
            except (OSError, ValueError):
                e = None
            if e:
                return e.data
        elif os.path.isdir(r):
            cands.append(os.path.join(r, rel + "." + ext))
    for c in cands:
        if os.path.isfile(c):
            return open(c, "rb").read()
    return None
