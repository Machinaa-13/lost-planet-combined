"""Step 6b: find LP1's mission / stage tables (read-only; reads source-files\\LP1\\LostPlanetDX10.exe).

Looks up the VAs of the Mission*/InterMission*/Stage* strings, then finds dword arrays in the exe that
point at them (the tables). Prints each table's location, stride and decoded rows; writes
work/structure/lp1/stage_tables.csv.
"""
import collections, csv, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from area_table import PE  # noqa: E402

WORK = os.path.dirname(HERE)
EXE = os.path.join(os.path.dirname(WORK), "source-files", "LP1", "LostPlanetDX10.exe")


def main():
    pe = PE(EXE)
    d = pe.d
    rx = re.compile(rb"\x00((?:Inter)?Mission\d\d(?:_\d)?|Stage\d{3}|s\d{3}:[ -~]{1,30}|Mission \d\d)\x00")
    va_of = {}
    for name, va0, vsz, ro, rsz in pe.secs:
        seg = d[ro:ro + rsz]
        for m in rx.finditer(seg):
            va_of[va0 + m.start(1)] = m.group(1).decode()
    print("strings", len(va_of))
    # dwords anywhere in the file that equal one of those VAs
    hits = collections.defaultdict(list)
    for name, va0, vsz, ro, rsz in pe.secs:
        for i in range(0, rsz - 3, 4):
            v = struct.unpack_from("<I", d, ro + i)[0]
            if v in va_of:
                hits[name].append((va0 + i, v))
    rows = []
    for sec, hs in hits.items():
        hs.sort()
        # group into tables: consecutive hits whose spacing repeats
        groups, cur = [], [hs[0]]
        for h in hs[1:]:
            if h[0] - cur[-1][0] <= 0x40:
                cur.append(h)
            else:
                groups.append(cur)
                cur = [h]
        groups.append(cur)
        for g in groups:
            if len(g) < 3:
                continue
            strides = collections.Counter(b[0] - a[0] for a, b in zip(g, g[1:]))
            stride = strides.most_common(1)[0][0]
            print(f"{sec} table @0x{g[0][0]:08x} n={len(g)} stride=0x{stride:x}: " + ", ".join(va_of[v] for _, v in g[:14]))
            for k, (a, v) in enumerate(g):
                raw = pe.raw(a, max(stride, 4))
                rows.append({"table": "0x%08x" % g[0][0], "stride": stride, "index": k, "address": "0x%08x" % a,
                             "name": va_of[v], "raw": raw.hex(" ")})
    os.makedirs(os.path.join(WORK, "structure", "lp1"), exist_ok=True)
    with open(os.path.join(WORK, "structure", "lp1", "stage_tables.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["table", "stride", "index", "address", "name", "raw"])
        w.writeheader()
        w.writerows(rows)


def decode(pe, start, label, out):
    """12-byte records: name*, stage-list* (or 0), 4 bytes. Walk back to the first record whose name is a
    string, then forward while the name pointer resolves to a string."""
    a = start
    while pe.cstr(pe.u32(a - 12) or 0):
        a -= 12
    rows = []
    while True:
        name = pe.cstr(pe.u32(a) or 0)
        if not name:
            break
        b = pe.raw(a + 8, 4)
        lst = pe.u32(a + 4)
        rows.append({"table": label, "index": len(rows), "address": "0x%08x" % a, "name": name,
                     "list_ptr": "0x%08x" % lst if lst else "", "b0": b[0], "b1": "0x%02x" % b[1],
                     "b2": "0x%02x" % b[2], "b3": b[3]})
        a += 12
    print(f"{label}: {len(rows)} records from 0x{int(rows[0]['address'], 16):08x} to 0x{a:08x}")
    out.extend(rows)
    return rows


def main2():
    pe = PE(EXE)
    out = []
    camp = decode(pe, 0x00B57D70, "campaign", out)
    # each mission's list_ptr -> its stage list: 12-byte records (name*, 0, 4 bytes) up to a null name
    for r in camp:
        if not r["list_ptr"]:
            continue
        a, names = int(r["list_ptr"], 16), []
        while True:
            nm = pe.cstr(pe.u32(a) or 0)
            if not nm:
                break
            b = pe.raw(a + 8, 4)
            out.append({"table": "stages:" + r["name"], "index": len(names), "address": "0x%08x" % a, "name": nm,
                        "list_ptr": "", "b0": b[0], "b1": "0x%02x" % b[1], "b2": "0x%02x" % b[2], "b3": b[3]})
            names.append(nm)
            a += 12
        r["stages"] = names
    for r in camp:
        print(" ", r["index"], r["name"], r["b0"], r["b1"], r["b2"], " ".join(r.get("stages", [])))
    with open(os.path.join(WORK, "structure", "lp1", "mission_tables.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(out[0].keys()), extrasaction="ignore")
        w.writeheader()
        w.writerows(out)


if __name__ == "__main__":
    main2() if "--decode" in sys.argv else main()
