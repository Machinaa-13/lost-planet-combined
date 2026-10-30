"""Step 1b: turn emulated createProperty runs into per-class field lists and layout coverage.

Inputs : structure/props_raw.csv, props_funcs.csv (EmuProps.java); function-map/dti.csv, dti_classes.csv, dti_vtables.csv
Outputs: structure/class_fields.csv   one row per property a class introduces (inherited ones omitted)
         structure/class_layouts.csv  per class: size, parent size, own bytes, bytes covered by fields, unknown bytes

A class's createProperty usually calls its parent's first, so each run lists inherited fields too.
Own fields = this class's run minus its parent's run (multiset on name, type, offset, attr).
"""
import collections, csv, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ST, FM = os.path.join(WORK, "structure"), os.path.join(WORK, "function-map")
csv.field_size_limit(10**8)

# MT property type enum (MT1/MT2 era). Sizes are storage sizes for a direct field; None = no storage
# (groups, events) or unknown (embedded class). Checked against field-name prefixes (mIs* bool, mp* ptr, ...).
TYPES = {
    0: ("undefined", None), 1: ("class", "embedded"), 2: ("classref", 4), 3: ("bool", 1), 4: ("u8", 1), 5: ("u16", 2),
    6: ("u32", 4), 7: ("u64", 8), 8: ("s8", 1), 9: ("s16", 2), 10: ("s32", 4), 11: ("s64", 8), 12: ("f32", 4),
    13: ("f64", 8), 14: ("string", 4), 15: ("color", 4), 16: ("point", 8), 17: ("size", 8), 18: ("rect", 16),
    19: ("matrix", 64), 20: ("vector3", 16), 21: ("vector4", 16), 22: ("quaternion", 16), 23: ("property", None),
    24: ("event", None), 25: ("group", None), 26: ("page_begin", None), 27: ("page_end", None), 28: ("event32", None),
    29: ("array", None), 30: ("properties", None), 31: ("group_end", None), 32: ("cstring", 4), 33: ("time", 8),
    34: ("float2", 8), 35: ("float3", 12), 36: ("float4", 16), 37: ("float3x3", 36), 38: ("float4x3", 48),
    39: ("float4x4", 64), 40: ("easecurve", 8), 41: ("line", 32), 42: ("linesegment", 32), 43: ("ray", 32),
    44: ("plane", 16), 45: ("sphere", 16), 46: ("capsule", 48), 47: ("aabb", 32), 48: ("obb", 80), 49: ("cylinder", 48),
    50: ("triangle", 48), 51: ("cone", 48), 52: ("torus", 48), 53: ("ellipsoid", 32), 54: ("range", 8), 55: ("rangef", 8),
    56: ("rangeu16", 4), 57: ("hermitecurve", 64), 58: ("enumlist", 4), 59: ("float3x4", 48), 60: ("linesegment4", 32),
    61: ("aabb4", 128), 62: ("oscillator", 16), 63: ("variable", 16), 64: ("vector2", 8),
}
NO_STORAGE = {"group", "group_end", "page_begin", "page_end", "event", "event32", "property", "properties", "array", "undefined"}
ACCESSOR = 0x80  # attr bit: value goes through getter (+0C) / setter (+14), no direct offset


def tname(code):
    if code >= 0x80:
        return ("custom_%02x" % code if code != 0x80 else "resource"), 4
    return TYPES.get(code, ("type_%d" % code, None))


def cname(s):
    s = re.sub(r"[^A-Za-z0-9_]", "_", s).strip("_")
    return ("f_" + s) if not s or s[0].isdigit() else s


def rd(p):
    return list(csv.DictReader(open(p, encoding="utf-8")))


def main():
    dti = {d["name"]: d for d in rd(os.path.join(FM, "dti.csv"))}
    cls = {c["class"]: c for c in rd(os.path.join(FM, "dti_classes.csv"))}
    slot3 = {}
    for r in csv.DictReader(open(os.path.join(FM, "dti_vtables.csv"), encoding="utf-8")):
        if r["slot"] == "3":
            slot3[r["class"]] = r["target"].lower()
    status = {r["target"].lower(): r["status"] for r in rd(os.path.join(ST, "props_funcs.csv"))}
    runs = collections.defaultdict(list)
    for r in rd(os.path.join(ST, "props_raw.csv")):
        runs[r["target"].lower()].append(r)

    def key(r):
        return (r["name"], r["type"], r["addr_off"], r["attr"])

    def eff(c):
        # createProperty of c, or of its nearest ancestor that has a vtable (18 classes have none)
        while c:
            if c in slot3:
                return slot3[c]
            c = cls[c]["parent"] if c in cls else ""
        return ""

    fields_out, layouts = [], []
    for c, info in cls.items():
        t = slot3.get(c, "")
        p = info["parent"]
        pt = eff(p)
        mine = runs.get(t, []) if t != "0x0053acd0" else []
        theirs = collections.Counter(key(r) for r in (runs.get(pt, []) if p else []))
        own = []
        for r in mine:
            k = key(r)
            if theirs[k] > 0:
                theirs[k] -= 1
            else:
                own.append(r)
        size = int(dti[c]["size"] or "0", 16) if c in dti else 0
        psize = int(dti[p]["size"] or "0", 16) if p in dti else 0
        own_lo, own_hi = (psize if 0 < psize <= size else 0), size
        covered = set()
        nfield = 0
        rows = []
        for r in own:
            code, attr = int(r["type"]), int(r["attr"], 16)
            tn, tsz = tname(code)
            kind = ("meta" if tn in NO_STORAGE else "accessor" if attr & ACCESSOR or not r["addr_off"] else "field")
            off = int(r["addr_off"]) if kind == "field" else None
            cnt = int(r["count"] or 0) if kind == "field" else 0
            n = max(cnt, 1)
            esz = tsz if isinstance(tsz, int) else None
            region = ""
            if off is not None:
                nfield += 1
                if off >= size and size:
                    region = "beyond_object"
                elif off < own_lo:
                    region = "in_parent_part"
                else:
                    region = "own"
                if esz and region == "own":
                    covered.update(range(off, min(off + esz * n, own_hi)))
            rows.append({
                "class": c, "seq": r["seq"], "name": r["name"], "c_name": cname(r["name"]), "kind": kind,
                "type_code": code, "type": tn, "attr": r["attr"],
                "offset": "" if off is None else "0x%x" % off, "elem_size": esz if esz else ("?" if tsz == "embedded" else ""),
                "count": cnt if cnt else "", "region": region,
                "getter": r["p0c"] if kind == "accessor" else "", "setter": r["p14"] if kind == "accessor" else "",
                "custom_type": r["custom_type"] if code >= 0x80 else "",
            })
        # embedded classes: element size from the gap to the next field (marked inferred)
        offs = sorted({int(x["offset"], 16) for x in rows if x["offset"]})
        for x in rows:
            if x["elem_size"] == "?" and x["offset"]:
                o = int(x["offset"], 16)
                nxt = next((v for v in offs if v > o), own_hi)
                n = int(x["count"] or 1)
                x["elem_size"] = "~%d" % ((nxt - o) // n) if nxt > o else "?"
                if x["region"] == "own" and nxt > o:
                    covered.update(range(o, min(nxt, own_hi)))
        fields_out.extend(rows)
        own_bytes = max(own_hi - own_lo, 0)
        layouts.append({
            "class": c, "parent": p, "size": size, "parent_size": psize, "own_bytes": own_bytes,
            "props_own": len(own), "fields_own": nfield, "covered_bytes": len(covered),
            "unknown_bytes": own_bytes - len(covered), "createProperty": t,
            "cp_status": status.get(t, "inherited" if t and t == pt else ("stub" if t == "0x0053acd0" else "none")),
        })

    os.makedirs(ST, exist_ok=True)
    with open(os.path.join(ST, "class_fields.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(fields_out[0].keys()))
        w.writeheader()
        w.writerows(fields_out)
    with open(os.path.join(ST, "class_layouts.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(layouts[0].keys()))
        w.writeheader()
        w.writerows(layouts)

    with_fields = [l for l in layouts if l["fields_own"] > 0]
    tot_own = sum(l["own_bytes"] for l in layouts)
    tot_cov = sum(l["covered_bytes"] for l in layouts)
    print("classes", len(layouts), "with own fields", len(with_fields))
    print("properties (own)", len(fields_out), "direct fields", sum(1 for x in fields_out if x["kind"] == "field"),
          "accessors", sum(1 for x in fields_out if x["kind"] == "accessor"), "meta", sum(1 for x in fields_out if x["kind"] == "meta"))
    print("regions", collections.Counter(x["region"] for x in fields_out if x["kind"] == "field"))
    print("own bytes %d, covered %d (%.1f%%), unknown %d" % (tot_own, tot_cov, 100.0 * tot_cov / max(tot_own, 1), tot_own - tot_cov))
    print("cp_status", collections.Counter(l["cp_status"] for l in layouts))


if __name__ == "__main__":
    main()
