"""Step 1c: plan Ghidra structs from class_fields.csv.

Every MT class becomes a struct of its DTI size. Offset 0 holds the parent struct (or, for MtObject,
the vtable pointer). A field goes into the class whose *own* byte range [parent size, size) contains it,
which is often an ancestor: children register members their parents never did. First registration
wins; overlapping fields are dropped (counted).

Output: structure/struct_plan.tsv, read by ghidra-scripts/ApplyStructs.java
  C <class> <size> <parent or ->
  F <class> <offset> <field c_name> <ghidra type> <count> <comment>
"""
import collections, csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ST, FM = os.path.join(WORK, "structure"), os.path.join(WORK, "function-map")

# property type -> (ghidra type name, size). Mt* helper structs are created by ApplyStructs.java.
GT = {
    "classref": ("void *", 4), "bool": ("bool", 1), "u8": ("uchar", 1), "u16": ("ushort", 2), "u32": ("uint", 4),
    "u64": ("ulonglong", 8), "s8": ("char", 1), "s16": ("short", 2), "s32": ("int", 4), "s64": ("longlong", 8),
    "f32": ("float", 4), "f64": ("double", 8), "string": ("MtString *", 4), "cstring": ("char *", 4),
    "color": ("MtColor", 4), "point": ("MtPoint", 8), "size": ("MtSize", 8), "rect": ("MtRect", 16),
    "matrix": ("MtMatrix", 64), "vector3": ("MtVector3", 16), "vector4": ("MtVector4", 16),
    "quaternion": ("MtQuaternion", 16), "time": ("MtTime", 8), "float2": ("MtFloat2", 8), "float3": ("MtFloat3", 12),
    "float4": ("MtFloat4", 16), "easecurve": ("MtEaseCurve", 8), "linesegment": ("MtLineSegment", 32),
    "sphere": ("MtSphere", 16), "capsule": ("MtCapsule", 48), "aabb": ("MtAABB", 32), "obb": ("MtOBB", 80),
    "cylinder": ("MtCylinder", 48), "triangle": ("MtTriangle", 48), "rangef": ("MtRangeF", 8),
    "hermitecurve": ("MtHermiteCurve", 64), "linesegment4": ("MtLineSegment4", 32), "vector2": ("MtVector2", 8),
    "resource": ("cResource *", 4),
}


def rd(p):
    return list(csv.DictReader(open(p, encoding="utf-8")))


def embedded_class(owner, field, gap, size):
    """Class of an embedded (type 1) field: the element gap to the next field is the class size plus up
    to 15 bytes of alignment padding. Prefer nested classes of the owner chain (sCamera::Viewport for
    sCamera.mViewport), then a class whose name ends with the field name minus its 'm' prefix; only a
    unique fit counts."""
    fits = [c for c, s in size.items() if gap - 16 < s <= gap]
    base = field.split("[")[0].split(".")[-1]
    stem = base[1:] if base.startswith("m") and len(base) > 1 and base[1].isupper() else base
    nested = [c for c in fits if c.startswith(owner + "::")]
    if len(nested) == 1:
        return nested[0]
    named = [c for c in (nested or fits) if c.split("::")[-1].lstrip("cusr").lower().endswith(stem.lower()) and stem]
    return named[0] if len(named) == 1 else None


def main():
    dti = {d["name"]: d for d in rd(os.path.join(FM, "dti.csv"))}
    cls = {c["class"]: c for c in rd(os.path.join(FM, "dti_classes.csv"))}
    size = {c: int(dti[c]["size"] or "0", 16) for c in cls if c in dti}
    parent = {c: cls[c]["parent"] for c in cls}

    def own_lo(c):
        p = parent.get(c)
        ps = size.get(p, 0) if p else 0
        return ps if 0 < ps <= size.get(c, 0) else (4 if c == "MtObject" or not p else 0)

    def chain(c):
        out = []
        while c:
            out.append(c)
            c = parent.get(c)
        return out

    placed = collections.defaultdict(list)  # class -> [(off, end, name, gtype, count, comment)]
    used = collections.defaultdict(set)
    stats = collections.Counter()
    for f in rd(os.path.join(ST, "class_fields.csv")):
        if f["kind"] != "field" or not f["offset"]:
            continue
        off = int(f["offset"], 16)
        t = f["type"]
        cnt = int(f["count"] or 1)
        if t == "class":
            es = f["elem_size"].lstrip("~")
            if not es.isdigit() or int(es) <= 0:
                stats["embedded_unknown_size"] += 1
                continue
            gap = int(es)
            gt, esz = "undefined1[%s]" % es, gap
            k = embedded_class(f["class"], f["name"], gap, size)
            if k:
                gt, esz = k, size[k]
                stats["embedded_typed"] += 1
        elif t in GT:
            gt, esz = GT[t]
        else:
            stats["type_not_mapped"] += 1
            continue
        # owner: the class in the chain whose own range holds the field
        owner = None
        for c in chain(f["class"]):
            if own_lo(c) <= off < size.get(c, 0):
                owner = c
                break
        if owner is None:
            stats["outside_object"] += 1
            continue
        end = off + esz * cnt
        if end > size[owner]:
            stats["runs_past_end"] += 1
            continue
        if any(b in used[owner] for b in range(off, end)):
            stats["overlap_dropped"] += 1
            continue
        used[owner].update(range(off, end))
        comment = f["name"] + ("" if owner == f["class"] else " (registered by %s)" % f["class"])
        placed[owner].append((off, end, f["c_name"], gt, cnt, comment))
        stats["placed_own" if owner == f["class"] else "placed_in_ancestor"] += 1

    # topological order: parents first
    def depth(c):
        return len(chain(c))

    with open(os.path.join(ST, "struct_plan.tsv"), "w", encoding="utf-8", newline="\n") as fh:
        for c in sorted(cls, key=lambda c: (depth(c), c)):
            if c not in size:
                continue
            p = parent.get(c) or "-"
            fh.write("C\t%s\t%d\t%s\n" % (c, size[c], p))
            names = collections.Counter()
            for off, end, nm, gt, cnt, com in sorted(placed[c]):
                names[nm] += 1
                if names[nm] > 1:
                    nm = "%s_%x" % (nm, off)
                fh.write("F\t%s\t%d\t%s\t%s\t%d\t%s\n" % (c, off, nm, gt, cnt, com.replace("\t", " ")))
    tot_own = sum(max(size[c] - own_lo(c), 0) for c in size)
    cov = sum(len(used[c]) for c in used)
    per = sorted(len(used[c]) / max(size[c] - own_lo(c), 1) for c in size if size[c] - own_lo(c) > 0)
    print(dict(stats))
    print("structs %d, with fields %d; own bytes %d covered %d (%.1f%%); median per-class coverage %.0f%%" % (
        len(size), sum(1 for c in placed if placed[c]), tot_own, cov, 100.0 * cov / tot_own, 100 * per[len(per) // 2]))


if __name__ == "__main__":
    main()
