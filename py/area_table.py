"""Step 5: decode the area table at 0x017465F8 straight from the exe (read-only).

16-byte entries. From FUN_0083b7a0 (go to area by episode/chapter): byte +1 = episode, byte +3 = chapter,
dword +0x0C = area class name (looked up with MtDTI::findByName). Other fields are inferred from their
value patterns and reported as such.

Writes work/structure/area_table.csv; prints a field summary. Usage: python py/area_table.py [--raw N]
"""
import csv, os, struct, sys, collections

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
EXE = os.path.join(ROOT, "source-files", "LP2", "LP2DX11.exe.unpacked.exe")
TABLE = 0x017465F8
COUNT = 0xC2  # sPlanetArea::sPlanetArea (0x0083d9a0) stores 0xC2 at +0x3864; every lookup loops to it
FM = os.path.join(WORK, "function-map")
EPISODES = {0: "tutorial", 1: "campaign 1", 2: "campaign 2", 3: "campaign 3", 4: "campaign 4", 5: "campaign 5",
            6: "campaign 6", 7: "online", 8: "bloody", 9: "OP", 10: "EN", 11: "ST", 14: "BE", 255: "default"}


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
        return self.d[o:o + n]

    def cstr(self, va):
        o = self.off(va)
        if o is None:
            return None
        e = self.d.find(b"\0", o, o + 128)
        s = self.d[o:e]
        return s.decode("latin1") if s and all(32 <= c < 127 for c in s) else None


def main():
    pe = PE(EXE)
    dti_names = {r["name"] for r in csv.DictReader(open(os.path.join(FM, "dti.csv"), encoding="utf-8"))}
    raw_n = int(sys.argv[sys.argv.index("--raw") + 1]) if "--raw" in sys.argv else 0
    rows = []
    i = 0
    while True:
        va = TABLE + 16 * i
        b = pe.raw(va, 16)
        name = pe.cstr(struct.unpack_from("<I", b, 12)[0])
        if raw_n and i < raw_n:
            print(i, hex(va), b[:12].hex(" "), name)
        if i >= COUNT:
            print("past the end:", i, name)
            break
        f = b[0]
        rows.append({"index": i, "address": "0x%08x" % va, "area": name, "episode": b[1],
                     "episode_kind": EPISODES.get(b[1], "?"), "part": b[2], "chapter": b[3],
                     "flags": "0x%02x" % f, "part_start": int(bool(f & 0x80)), "prologue": int(bool(f & 0x40)),
                     "epilogue": int(bool(f & 0x20)), "pos_in_part": f & 0x0F,
                     "link": b[4:8].hex(" "), "info": b[8:12].hex(" "), "cutscene_only": b[11],
                     "is_class": 1 if name in dti_names else 0})
        i += 1
    end = TABLE + 16 * len(rows)
    print("entries", len(rows), "end", hex(end), "next bytes", pe.raw(end, 16).hex(" "))
    for k in ("flags", "part", "link", "info"):
        c = collections.Counter(r[k] for r in rows)
        print(k, len(c), c.most_common(8))
    print("episodes", sorted(collections.Counter(r["episode"] for r in rows).items()))
    print("not a DTI class:", [r["area"] for r in rows if not r["is_class"]])
    os.makedirs(os.path.join(WORK, "structure"), exist_ok=True)
    with open(os.path.join(WORK, "structure", "area_table.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)


if __name__ == "__main__":
    main()
