"""MT type IDs, resource file extensions, and the aArea_1_01_v archive type map.

Inputs : function-map/dti.csv, dti_vtables.csv, dti_classes.csv
         source-files/LP2/LP2DX11.exe.unpacked.exe   (read only; vtable slot code)
         source-files/LP2/aArea_1_01_v/ + aArea_1_01_v.arc.txt (read only)
         tools/xfs/xfs8.py (XFS v8 reader)
Outputs: structure/type_ids.csv             one row per MT class (3,545)
         structure/aArea_1_01_v-types.md    archive file -> class map, XFS/OSF class IDs, explicit-ID decoding

Facts used
- crc_id = CRC32(name) & 0x7FFFFFFF, CRC32 = standard table, init 0xFFFFFFFF, no final xor.
- dti_id = the ID the class's MtDTI registers (crc_id, or an explicit constant for 1,851 classes).
- Resource classes (cResource descendants) return their file extension from vtable slot 6
  (vtable +0x18): `mov eax, offset "ext"; ret` (B8 imm32 C3). cResource's own slot 6 returns "".
"""
import collections, csv, os, re, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
FM = os.path.join(WORK, "function-map")
OUT = os.path.join(WORK, "structure")
EXE = os.path.join(ROOT, "source-files", "LP2", "LP2DX11.exe.unpacked.exe")
ARC_DIR = os.path.join(ROOT, "source-files", "LP2", "aArea_1_01_v")
ARC_TXT = os.path.join(ROOT, "source-files", "LP2", "aArea_1_01_v.arc.txt")
sys.path.insert(0, os.path.join(ROOT, "tools", "xfs"))
import xfs8  # noqa: E402

EXT_SLOT = 6
GETDTI_SLOT = 4


def crc_id(name):
    return (zlib.crc32(name.encode("latin1")) ^ 0xFFFFFFFF) & 0x7FFFFFFF


# ---------------------------------------------------------------- PE
class PE:
    def __init__(self, path):
        d = self.d = open(path, "rb").read()
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        nsec = struct.unpack_from("<H", d, pe + 6)[0]
        optsz = struct.unpack_from("<H", d, pe + 20)[0]
        self.base = struct.unpack_from("<I", d, pe + 24 + 28)[0]
        self.secs = []
        for i in range(nsec):
            o = pe + 24 + optsz + 40 * i
            name = d[o:o + 8].rstrip(b"\0").decode("latin1")
            vsz, va, rsz, raw = struct.unpack_from("<IIII", d, o + 8)
            self.secs.append((name, self.base + va, vsz, raw, rsz))

    def off(self, va):
        for _, sva, vsz, raw, rsz in self.secs:
            if sva <= va < sva + rsz:
                return raw + va - sva
        return None

    def section(self, va):
        for name, sva, vsz, raw, rsz in self.secs:
            if sva <= va < sva + max(vsz, rsz):
                return name
        return None

    def imm_getter(self, fva):
        """`mov eax, imm32; ret` -> imm32, else None."""
        o = self.off(fva)
        if o is None or o + 6 > len(self.d):
            return None
        if self.d[o] == 0xB8 and self.d[o + 5] == 0xC3:
            return struct.unpack_from("<I", self.d, o + 1)[0]
        return None

    def cstr(self, va, maxlen=96):
        """Printable ASCII C string at va (may be empty), else None."""
        if self.section(va) != ".rdata":
            return None
        o = self.off(va)
        e = self.d.find(b"\0", o, o + maxlen)
        if e < 0:
            return None
        s = self.d[o:e]
        if all(32 <= c < 127 for c in s):
            return s.decode("ascii")
        return None


def fourcc(v):
    b = struct.pack("<I", v)
    return b.decode("ascii") if all(32 <= c < 127 for c in b) else None


# ---------------------------------------------------------------- explicit-ID decoding
UNIT_CAT = {0x01: "Hm", 0x02: "Vs", 0x03: "Ak", 0x04: "Wp", 0x05: "Shell", 0x06: "Om",
            0x07: "EventModel", 0x08: "HmCustom", 0x10: "Ctrl"}
THINK_CAT = {0x18: "ThinkPl", 0x1A: "ThinkEm", 0x1B: "ThinkOm", 0x1D: "ThinkNetPuppet"}
NET_CAT = {0x40: "NetAct/NetWep", 0x41: "NetItem", 0x42: "NetRule", 0x43: "NetStorage"}


def decode_explicit(i):
    b0, b1, b2, b3 = (i >> 24) & 0xFF, (i >> 16) & 0xFF, (i >> 8) & 0xFF, i & 0xFF
    if b0 in (0x01, 0x02, 0x03, 0x04, 0x05, 0x08):
        return f"unit {UNIT_CAT[b0]} model 0x{b1:02x}" + (f" (+{b2:02x}{b3:02x})" if b2 | b3 else "")
    if b0 == 0x06:
        return f"unit Om model 0x{b1:02x}{b2:02x}" + (f" (+{b3:02x})" if b3 else "")
    if b0 == 0x07:
        return f"event model of {UNIT_CAT.get(b1, hex(b1))} model 0x{b2:02x}"
    if b0 == 0x10:
        return f"controller flag 0x{b1:02x}"
    if b0 in (0x18, 0x1A, 0x1D):
        return f"{THINK_CAT[b0]} for {UNIT_CAT.get(b1, hex(b1))} model 0x{b2:02x}" + (f" variant {b3}" if b3 else "")
    if b0 == 0x1B:
        return f"ThinkOm for {UNIT_CAT.get(b1, hex(b1))} model 0x{b2:02x}{b3:02x}"
    if b0 in NET_CAT:
        return f"{NET_CAT[b0]} 0x{b1:02x}{b2:02x}{b3:02x}"
    return "?"


def think_to_unit(i):
    b0 = i >> 24
    if b0 in (0x18, 0x1A, 0x1D):
        return (((i >> 16) & 0xFF) << 24) | (((i >> 8) & 0xFF) << 16)
    if b0 == 0x1B:
        return (((i >> 16) & 0xFF) << 24) | ((i & 0xFFFF) << 8)
    return None


# ---------------------------------------------------------------- load
def rd(n):
    return list(csv.DictReader(open(os.path.join(FM, n), encoding="utf-8")))


def load():
    dti = rd("dti.csv")
    name_of = {r["dti"]: r["name"] for r in dti}
    parent = {}
    for r in dti:
        p = name_of.get(r["parent_dti"])
        parent[r["name"]] = p if p != r["name"] else None
    tight = {r["class"]: int(r["vt_slots_tight"]) for r in rd("dti_classes.csv") if r["vt_slots_tight"]}
    slots = collections.defaultdict(dict)
    for r in rd("dti_vtables.csv"):
        slots[r["class"]][int(r["slot"])] = int(r["target"], 16)
    return dti, parent, tight, slots


def ancestors(c, parent):
    out, seen = [], set()
    while c and c not in seen:
        seen.add(c)
        out.append(c)
        c = parent.get(c)
    return out


# ---------------------------------------------------------------- task 1
def build_rows(pe, dti, parent, tight, slots):
    rows = []
    for r in dti:
        c = r["name"]
        anc = ancestors(c, parent)
        is_res = "cResource" in anc
        cid = crc_id(c)
        did = int(r["type_id"], 16)
        notes = []
        if r["id_source"] == "crc32(name)" and cid != did:
            notes.append("CRC MISMATCH")
        if r["id_source"] == "explicit":
            notes.append("explicit: " + decode_explicit(did))
        ext, ext_slot = "", ""
        vs = slots.get(c, {})
        n = tight.get(c, len(vs))
        if not vs:
            notes.append("no class vtable")
        if is_res and vs:
            ext_slot = str(EXT_SLOT)
            f = vs.get(EXT_SLOT)
            imm = pe.imm_getter(f) if f else None
            s = pe.cstr(imm) if imm is not None else None
            if s is None:
                notes.append(f"slot {EXT_SLOT} not a string getter")
            else:
                ext = s
                if s == "":
                    notes.append("ext getter is cResource default (returns empty string)")
                else:
                    p = parent.get(c)
                    if p and slots.get(p, {}).get(EXT_SLOT) == f:
                        notes.append(f"ext getter inherited from {p}")
        # other constant getters (strings anywhere; FourCC / numbers on resource classes)
        for s_i in sorted(vs):
            if s_i >= n or s_i == GETDTI_SLOT or (is_res and s_i == EXT_SLOT):
                continue
            imm = pe.imm_getter(vs[s_i])
            if imm is None:
                continue
            sv = pe.cstr(imm)
            if sv:
                notes.append(f"slot {s_i} returns '{sv}'")
            elif is_res and pe.section(imm) is None:
                fc = fourcc(imm)
                notes.append(f"slot {s_i} returns 0x{imm:08x}" + (f" ('{fc}')" if fc else ""))
        rows.append({
            "class": c, "parent": parent.get(c) or "",
            "crc_id": f"0x{cid:08x}", "dti_id": f"0x{did:08x}", "id_source": r["id_source"],
            "is_resource": "1" if is_res else "0", "extension": ext, "extension_slot": ext_slot,
            "notes": "; ".join(notes),
        })
    return rows


# ---------------------------------------------------------------- task 2
def scan_archive(rows):
    by_crc = {int(r["crc_id"], 16): r for r in rows}
    by_dti = {int(r["dti_id"], 16): r for r in rows}
    order = [l.strip() for l in open(ARC_TXT, encoding="latin1") if l.strip()]
    on_disk = []
    for root, _, fs in os.walk(ARC_DIR):
        for f in fs:
            on_disk.append(os.path.relpath(os.path.join(root, f), ARC_DIR))
    low = {p.lower(): p for p in on_disk}
    files = [low.get(p.lower(), p) for p in order] + sorted(p for p in on_disk if p.lower() not in {o.lower() for o in order})

    def match(h):
        a, b = by_crc.get(h), by_dti.get(h)
        if a and b and a is b:
            how = "CRC32(name) (= DTI id)" if a["id_source"] != "explicit" else "explicit = CRC?!"
            return a, how
        if a and b:
            return a, f"CRC32 -> {a['class']}, DTI id -> {b['class']} (conflict)"
        if a:
            return a, "CRC32(name) only (class registers explicit " + a["dti_id"] + ")"
        if b:
            return b, "explicit DTI id"
        return None, "no match"

    arc, xfs_rows, osf_rows, problems = [], [], [], []
    seen_dup = collections.Counter(p.lower() for p in order)
    for p, n in seen_dup.items():
        if n > 1:
            problems.append(f"`{p}` is listed {n} times in aArea_1_01_v.arc.txt")
    done = set()
    for rel in files:
        if rel.lower() in done:
            continue
        done.add(rel.lower())
        full = os.path.join(ARC_DIR, rel)
        exists = os.path.exists(full)
        ext = rel.rsplit(".", 1)[-1]
        try:
            t = int(ext, 16)
        except ValueError:
            t = None
        cls, how = match(t) if t is not None else (None, "extension is not a type number")
        data = open(full, "rb").read() if exists else b""
        arc.append({"path": rel, "type": ext, "class": cls["class"] if cls else "",
                    "ext": cls["extension"] if cls else "", "how": how, "magic": data[:4],
                    "size": len(data), "exists": exists})
        if not exists:
            problems.append(f"`{rel}` is in the .arc.txt list but not on disk")
        if data[:4] == b"XFS\0":
            x = xfs8.XFS(data)
            for ci, c in enumerate(x.classes):
                cl, h = match(c["hash"])
                xfs_rows.append({"path": rel, "idx": ci, "hash": f"{c['hash']:08x}",
                                 "class": cl["class"] if cl else "", "how": h,
                                 "src": cl["id_source"] if cl else ""})
        if data[:4] == b"OSF\0":
            osf_rows.append((rel, osf_ids(data, by_dti)))
    return arc, xfs_rows, osf_rows, problems


def osf_ids(b, by_dti):
    """Explicit class IDs at the places an OSF (rObjSet) file is seen to hold them:
    first entry's think-class u32 at 0x40, and a trailing list of unit-class u32s."""
    out = []
    if len(b) >= 0x44:
        v = struct.unpack_from("<I", b, 0x40)[0]
        r = by_dti.get(v)
        if r and r["id_source"] == "explicit":
            out.append(("+0x40 (first entry)", v, r["class"]))
    tail = []
    o = len(b) - 4
    while o >= 0x40:
        v = struct.unpack_from("<I", b, o)[0]
        r = by_dti.get(v)
        if not (r and r["id_source"] == "explicit" and v & 0xFFFF0000):
            break
        tail.append((f"+0x{o:x} (trailing list)", v, r["class"]))
        o -= 4
    return out + tail[::-1]


# ---------------------------------------------------------------- task 3
def explicit_stats(rows, parent):
    ex = [r for r in rows if r["id_source"] == "explicit"]
    by_id = {int(r["dti_id"], 16): r for r in rows}
    by_name = {r["class"].lower(): r for r in rows}
    st = {"n": len(ex), "top": collections.Counter(), "top_ex": {}, "top_parents": {}}
    for r in ex:
        i = int(r["dti_id"], 16)
        st["top"][i >> 24] += 1
    for b in st["top"]:
        rs = sorted((r for r in ex if int(r["dti_id"], 16) >> 24 == b), key=lambda r: r["dti_id"])
        st["top_ex"][b] = rs
        st["top_parents"][b] = collections.Counter(r["parent"] for r in rs).most_common(3)

    def tail(n, k):
        m = re.search(r"([0-9A-Fa-f]{%d})$" % k, n)
        return int(m.group(1), 16) if m else None

    checks = []
    # units: byte1 = model number from name, bytes 2-3 = 0
    pref = {0x01: "uHm", 0x02: "uVs", 0x03: "uAk", 0x04: "uWp", 0x05: "uShell"}
    for b0, p in pref.items():
        rs = st["top_ex"].get(b0, [])
        named = [r for r in rs if re.fullmatch(p + r"[0-9A-Fa-f]{2}", r["class"], re.I)]
        ok = [r for r in named if tail(r["class"], 2) == (int(r["dti_id"], 16) >> 16) & 0xFF
              and int(r["dti_id"], 16) & 0xFFFF == 0]
        bad = [f"{r['class']}={r['dti_id']}" for r in named if r not in ok]
        other = [f"{r['class']}={r['dti_id']}" for r in rs if r not in named]
        checks.append((f"0x{b0:02x} `{p}NN`", f"byte1 = NN, bytes 2-3 = 0", len(ok), len(named), bad, other))
    rs = st["top_ex"].get(0x06, [])
    named = [r for r in rs if re.fullmatch(r"uOm[0-9A-Fa-f]{4}", r["class"], re.I)]
    ok = [r for r in named if tail(r["class"], 4) == (int(r["dti_id"], 16) >> 8) & 0xFFFF and int(r["dti_id"], 16) & 0xFF == 0]
    checks.append(("0x06 `uOmNNNN`", "bytes 1-2 = NNNN, byte 3 = 0", len(ok), len(named),
                   [f"{r['class']}={r['dti_id']}" for r in named if r not in ok],
                   [f"{r['class']}={r['dti_id']}" for r in rs if r not in named]))
    cat_of = {"hm": 0x01, "vs": 0x02, "ak": 0x03}
    for b0, p in ((0x18, "cThinkPl"), (0x1A, "cThinkEm"), (0x1D, "cThinkNetPuppet")):
        rs = st["top_ex"].get(b0, [])
        named = [r for r in rs if re.fullmatch(p + r"(Hm|Vs|Ak)[0-9A-Fa-f]{2}", r["class"], re.I)]
        ok = []
        for r in named:
            i = int(r["dti_id"], 16)
            fam = r["class"][len(p):len(p) + 2].lower()
            if (i >> 16) & 0xFF == cat_of[fam] and (i >> 8) & 0xFF == tail(r["class"], 2) and i & 0xFF == 0:
                ok.append(r)
        checks.append((f"0x{b0:02x} `{p}<Hm|Vs|Ak>NN`", "byte1 = unit category (01 Hm, 02 Vs, 03 Ak), byte2 = NN, byte3 = 0",
                       len(ok), len(named), [f"{r['class']}={r['dti_id']}" for r in named if r not in ok],
                       [f"{r['class']}={r['dti_id']}" for r in rs if r not in named]))
    rs = st["top_ex"].get(0x1B, [])
    named = [r for r in rs if re.fullmatch(r"cThinkOm[0-9A-Fa-f]{4}", r["class"], re.I)]
    ok = [r for r in named if (int(r["dti_id"], 16) >> 16) & 0xFF == 0x06 and int(r["dti_id"], 16) & 0xFFFF == tail(r["class"], 4)]
    checks.append(("0x1b `cThinkOmNNNN`", "byte1 = 06 (Om), bytes 2-3 = NNNN", len(ok), len(named),
                   [f"{r['class']}={r['dti_id']}" for r in named if r not in ok],
                   [f"{r['class']}={r['dti_id']}" for r in rs if r not in named]))
    st["checks"] = checks

    # think class -> unit class with the same category/model
    pair = collections.Counter()
    pair_ex, pair_miss = [], []
    for r in ex:
        i = int(r["dti_id"], 16)
        u = think_to_unit(i)
        if u is None:
            continue
        ur = by_id.get(u)
        if ur:
            pair["unit exists"] += 1
            if len(pair_ex) < 8:
                pair_ex.append(f"{r['class']} {r['dti_id']} -> {ur['class']} 0x{u:08x}")
        else:
            pair["no unit"] += 1
            if len(pair_miss) < 12:
                pair_miss.append(f"{r['class']} {r['dti_id']} -> 0x{u:08x}")
    st["pair"], st["pair_ex"], st["pair_miss"] = pair, pair_ex, pair_miss
    # hash bucket (id & 0xFF) load
    st["low0_explicit"] = sum(1 for r in ex if int(r["dti_id"], 16) & 0xFF == 0)
    # same-name collisions resolved by bumping (case-insensitive names)
    ci = collections.defaultdict(list)
    for r in ex:
        ci[r["class"].lower()].append(r)
    st["case_dups"] = [v for v in ci.values() if len(v) > 1]
    # top ancestor
    top = collections.Counter()
    for r in ex:
        a = ancestors(r["class"], parent)
        top[a[-2] if len(a) > 1 else a[-1]] += 1
    st["roots"] = top
    st["crc_under_unit"] = sum(1 for r in rows if r["id_source"] != "explicit" and "cUnit" in ancestors(r["class"], parent))
    st["crc_under_think"] = sum(1 for r in rows if r["id_source"] != "explicit" and "cThink" in ancestors(r["class"], parent))
    st["explicit_resources"] = [r["class"] for r in ex if r["is_resource"] == "1"]
    return st


# ---------------------------------------------------------------- report
def md_table(head, rows):
    out = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    for r in rows:
        out.append("| " + " | ".join(str(x).replace("|", "\\|") for x in r) + " |")
    return "\n".join(out)


def write_report(rows, arc, xfs_rows, osf_rows, problems, st, parent):
    res = [r for r in rows if r["is_resource"] == "1"]
    exts = [r for r in res if r["extension"]]
    L = []
    L.append("# aArea_1_01_v: type numbers, class IDs, explicit-ID layout\n")
    L.append("Generated by `work\\py\\type_ids.py` (also writes `work\\structure\\type_ids.csv`). "
             "Archive: `source-files\\LP2\\aArea_1_01_v\\` (ARCtool output, file order from `aArea_1_01_v.arc.txt`). "
             "Files were not renamed.\n")
    L.append("## Summary\n")
    mapped = sum(1 for a in arc if a["class"])
    L.append(f"- Classes: {len(rows)}; resource classes (cResource and descendants): {len(res)}; "
             f"resource classes with a non-empty extension: {len(exts)} ({len(set(r['extension'] for r in exts))} distinct strings).")
    L.append(f"- Extension getter: **vtable slot {EXT_SLOT}** (offset +0x{EXT_SLOT * 4:02X}), `mov eax, offset str; ret`. "
             "cResource's own slot 6 (`0x0049CE60`) returns `\"\"`; abstract/unfinished resources keep it "
             f"({', '.join(r['class'] for r in res if r['extension'] == '')}).")
    L.append(f"- Archive files: {len(arc)}, mapped to a class: {mapped}, unmapped: {len(arc) - mapped}. "
             f"XFS class hashes: {len(xfs_rows)} entries, {len(set(x['hash'] for x in xfs_rows))} distinct, "
             f"matched: {sum(1 for x in xfs_rows if x['class'])}.")
    L.append(f"- No resource class has an explicit ID ({len(st['explicit_resources'])} found), so archive type numbers are always CRC32(name), "
             "which is also what the DTI registers. All XFS class hashes are CRC32(name) of classes that register by CRC. "
             "Explicit IDs do show up in game data: OSF (rObjSet) files store unit and think classes by their explicit IDs (below).")
    if problems:
        L.append("- Problems: " + "; ".join(problems))
    L.append("")

    L.append("## Archive files\n")
    L.append(md_table(["#", "relative path", "type number", "class", "extension", "file magic", "how matched"],
                      [(i + 1, f"`{a['path']}`", a["type"], a["class"], a["ext"],
                        "`" + "".join(chr(c) if 32 <= c < 127 else f"\\x{c:02x}" for c in a["magic"]) + "`",
                        a["how"]) for i, a in enumerate(arc)]))
    L.append("")

    L.append("## Class hashes inside the XFS files\n")
    L.append("XFS v8 header lists one `u32 typeHash` per class definition (see `tools\\xfs\\xfs8.py`). "
             "Matched against both CRC32(name) and the DTI-registered ID of every class.\n")
    agg = collections.OrderedDict()
    for x in xfs_rows:
        k = x["hash"]
        if k not in agg:
            agg[k] = {"class": x["class"], "how": x["how"], "src": x["src"], "files": []}
        agg[k]["files"].append(x["path"].rsplit("\\", 1)[-1])
    L.append(md_table(["hash", "class", "class id_source", "how matched", "files"],
                      [(h, v["class"], v["src"], v["how"],
                        ", ".join(sorted(set(v["files"]))) if len(set(v["files"])) <= 4 else f"{len(set(v['files']))} files")
                       for h, v in agg.items()]))
    L.append("")
    L.append("Per file:\n")
    per = collections.OrderedDict()
    for x in xfs_rows:
        per.setdefault(x["path"], []).append(x["class"] or x["hash"])
    for p, cl in per.items():
        L.append(f"- `{p}`: {', '.join(cl)}")
    L.append("")

    L.append("## Explicit class IDs inside OSF (rObjSet) files\n")
    L.append("The 6 rObjSet files are not XFS (magic `OSF\\0`). Scanning them for 4-byte-aligned u32 values equal to an explicit ID gives "
             "two clean places: the first object entry holds a think-class ID at +0x40, and the file ends with a list of unit-class IDs "
             "(looks like a preload list of the unit classes the set spawns). Location meanings are **guessed**; the values themselves are exact explicit IDs.\n")
    for p, ids in osf_rows:
        L.append(f"- `{p}`: " + (", ".join(f"{c} (0x{v:08x}, {w})" for w, v, c in ids) if ids else "none"))
    L.append("")
    L.append("Also seen (guess): first entry bytes +0x49..+0x4B hold the unit ID's top three bytes in order "
             "(`06 71 03` for uOm7103 0x06710300, `01 DA 00` for uHmDa 0x01DA0000, `03 32 00` for uHmGenerator 0x03320000), and +0x3D holds "
             "`20` for Om sets / `08` for enemy sets, which equals byte 1 of uCtrlOm 0x10200000 / uCtrlEnemy 0x10080000.\n")

    # ---- explicit ids
    L.append("## Decoding the explicit IDs (`0xCCSS....`)\n")
    L.append(f"{st['n']} classes register an explicit ID. They all sit under three roots: "
             + ", ".join(f"{k} {v}" for k, v in st["roots"].most_common()) + ". "
             f"Base classes in the same trees use CRC IDs ({st['crc_under_unit']} CRC classes under cUnit, {st['crc_under_think']} under cThink, "
             "e.g. uHuman, uVitalSuit, uAkrid, uWeapon, cThinkEnemy): only concrete model classes get explicit IDs. "
             "No two classes share an ID and no explicit ID equals the class's own CRC.\n")
    L.append("### Byte 0 = category (confirmed by the class families)\n")
    names = {0x01: "uHm (human models)", 0x02: "uVs (vital suits)", 0x03: "uAk (akrid), plus uHmGenerator/uHmGeneratorControl and uAk*_dmc",
             0x04: "uWp (weapons)", 0x05: "uShell", 0x06: "uOm (objects)", 0x07: "event models", 0x08: "uHmCustom",
             0x10: "uCtrl* controllers", 0x18: "cThinkPl* (player AI/think)", 0x1A: "cThinkEm* (enemy think)",
             0x1B: "cThinkOm* (object think)", 0x1D: "cThinkNetPuppet* (network puppets)", 0x40: "cNetAct*/cNetWep",
             0x41: "cNetItem", 0x42: "cNetRule", 0x43: "cNetStorage"}
    L.append(md_table(["byte 0", "count", "family", "top parents", "first IDs"],
                      [(f"0x{b:02x}", st["top"][b], names.get(b, "?"),
                        ", ".join(f"{p} {n}" for p, n in st["top_parents"][b]),
                        ", ".join(f"{r['class']}={r['dti_id']}" for r in st["top_ex"][b][:3]))
                       for b in sorted(st["top"])]))
    L.append("")
    L.append("Unit categories 0x01-0x06 are reused as byte 1 of the think IDs (0x01 Hm, 0x02 Vs, 0x03 Ak, 0x06 Om), "
             "so `0x18/0x1A/0x1B/0x1D` = \"think class for unit category byte1\". Gaps 0x09-0x0F, 0x11-0x17, 0x19, 0x1C are unused in LP2 "
             "(0x19 / 0x1C may be NPC / other think kinds in other MT games; **guess**).\n")
    L.append("### Remaining bytes = model number from the class name (confirmed)\n")
    L.append(md_table(["family", "rule", "matches", "exceptions", "same byte 0, other names"],
                      [(f, rule, f"{ok}/{n}", ", ".join(bad[:6]) or "-", ", ".join(oth[:8]) + (" ..." if len(oth) > 8 else "") or "-")
                       for f, rule, ok, n, bad, oth in st["checks"]]))
    L.append("")
    L.append(f"- Think -> unit pairing: taking a think ID's category + model bytes and building the unit ID "
             f"(`0x1A030D00 -> 0x030D0000`; for 0x1B `0x1B06xxxx -> 0x06xxxx00`) finds an existing unit class for "
             f"{st['pair']['unit exists']} of {st['pair']['unit exists'] + st['pair']['no unit']} think classes. Examples: "
             + "; ".join(st["pair_ex"][:5]) + ". Without a unit: " + "; ".join(st["pair_miss"][:8]) + ".")
    L.append("- `uAk01EventModel` 0x07030100 / `uAk77EventModel` 0x07037700: byte 0 = 07 (event model), byte 1 = 03 (Ak), byte 2 = model (0x01, 0x77). "
             "`uEventModel` 0x07010000 = byte 1 01 (Hm), model 00. Confirmed for the three that exist; that byte 1 = 01 means \"Hm\" for uEventModel is a **guess**.")
    L.append("- `uCtrl*` (0x10): byte 1 is a one-hot kind: Player 00, Npc 04, Enemy 08, Camera 10, Om 20 (**confirmed** values; meaning as flags is a guess).")
    L.append("- `cThinkNetPuppetVSC3L/R` = 0x1D02C301 / 0x1D02C302: byte 3 = left/right variant of Vs C3. "
             "`cThinkPlVsfx` 0x1802F800 vs `uVsfx` 0x02FE0000: special/test models use free numbers (also uVsf0 0x02F10000 next to uVsF0 0x02F00000, "
             "uAk09_dmc 0x034A0000, uAk89_dmc 0x034B0000, uHmGenerator 0x03320000 in the Ak range, so cThinkHmGenerator = 0x1A033200).")
    L.append("- uOm number space: `uOmNNNN` uses the 4 hex digits of the name; named object classes get a number in the same space "
             "(uOmCater 0x0014, uOmEvWall 0x830F, uOmMovementFloor 0x8321 with cThinkOmMovementFloor 0x1B068321, uOmTrainBase children uOmB0.. = 0x86B0..). "
             "So the Om number's top byte is a series (0x00 generic, 0x40, 0x70/0x71, 0x82/0x83/0x86 ... matching the uOm82XX/uOm83XX/uOm86XX bases).")
    L.append(f"- Side effect: the DTI hash table is indexed by `id & 0xFF`; {st['low0_explicit']} of {st['n']} explicit IDs have low byte 0, so they all land in bucket 0.")
    L.append("")
    L.append("Confirmed = checked over every class of that family (counts above). Guessed = stated as such.\n")
    L.append("## Resource extensions and other constant getters\n")
    L.append(f"- Slot {EXT_SLOT} is a `mov eax, offset str; ret` in all {len(res)} resource vtables: {len(exts)} return their own extension, "
             f"{len(res) - len(exts)} keep cResource's empty string. Extensions are reused by Xml variants with `.xml` appended "
             "(`osf` / `osf.xml`, `ahl` / `ahl.xml`) and a few names are not 3-letter (`rCharaParam`, `linkdata`, `rev_win`).")
    L.append("- Shared extensions: " + "; ".join(f"`{e}` = {', '.join(cs)}" for e, cs in dup_exts(res)))
    other = [(r["class"], n) for r in rows for n in r["notes"].split("; ") if n.startswith("slot ") and "returns" in n]
    L.append("- No other string getter is common to resource classes. Other constant getters found (any class, slots within the tight vtable length, slot 4 getDTI and slot 6 excluded):")
    grp = collections.defaultdict(list)
    for c, n in other:
        grp[n].append(c)
    for n, cs in sorted(grp.items()):
        L.append(f"  - {n}: {', '.join(cs)}")
    L.append("  - Slots 18/19 on rBtnAct, rHit, rObjAdj, rPlanetTree (+Xml) are a FourCC file magic and a date-style version `0x20080625` (2008-06-25).")
    L.append("")
    open(os.path.join(OUT, "aArea_1_01_v-types.md"), "w", encoding="utf-8").write("\n".join(L) + "\n")


def dup_exts(res):
    d = collections.defaultdict(list)
    for r in res:
        if r["extension"]:
            d[r["extension"]].append(r["class"])
    return sorted((e, cs) for e, cs in d.items() if len(cs) > 1)


def main():
    os.makedirs(OUT, exist_ok=True)
    pe = PE(EXE)
    dti, parent, tight, slots = load()
    rows = build_rows(pe, dti, parent, tight, slots)
    with open(os.path.join(OUT, "type_ids.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["class", "parent", "crc_id", "dti_id", "id_source", "is_resource",
                                          "extension", "extension_slot", "notes"])
        w.writeheader()
        w.writerows(rows)
    arc, xfs_rows, osf_rows, problems = scan_archive(rows)
    st = explicit_stats(rows, parent)
    write_report(rows, arc, xfs_rows, osf_rows, problems, st, parent)
    res = [r for r in rows if r["is_resource"] == "1"]
    print(f"classes {len(rows)}, resource {len(res)}, with extension {sum(1 for r in res if r['extension'])}, "
          f"archive files {len(arc)} mapped {sum(1 for a in arc if a['class'])}, xfs hashes {len(xfs_rows)} "
          f"matched {sum(1 for x in xfs_rows if x['class'])}, problems {problems}")
    for c in st["checks"]:
        print("check", c[0], f"{c[2]}/{c[3]}", c[4][:5])
    print("pair", dict(st["pair"]), st["pair_miss"][:12])


if __name__ == "__main__":
    main()
