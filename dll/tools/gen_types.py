"""Generate LPC.types for the dev door's struct-field reads (Probe 2026-11-06; notes\\door.md "Reads by field name").

    python work\\dll\\tools\\gen_types.py [out_folder]      (default work\\dll\\build; build.bat / install.bat run it)

Sources (names, offsets, types only; no game code):
  work\\structure\\struct_plan.tsv     class layouts (createProperty emulation, job 02): C class size parent / F class off name type count
  work\\structure\\class_fields.csv    MT type codes (classref / resource / string pointers) for the same fields
  work\\function-map\\dti_classes.csv  class -> vtable (the door finds an object's class from its vtable)
  work\\structure\\singletons.csv      the 55 singleton globals (g_sCamera ...)
  work\\dll\\tools\\types_extra.tsv     hand-added fields from notes\\engine (cUnit flags, uCharacterBase mLife ...)

Output: one text file, tab separated, read by src\\door\\probe.cpp:
  LPCTYPES 1 <classes> <fields>
  C <name> <parent|-> <size hex> <vtable hex|-> <explicit type id hex|->
  F <offset hex> <name> <type> <count>          (belongs to the C line above)
  G <address hex> <name> <class>
Types: bool u8 s8 u16 s16 u32 s32 u64 s64 f32 ptr cstr vec2 vec3 vec4 quat color matrix aabb size point bytes:<n>
xorlife (uCharacterBase mLife: stored XORed) and S:<class> (an embedded class). A pointer field may carry its target:
P:<class> (only from types_extra; the reflection doesn't say what a classref points at: the door looks at the vtable).
"""
import csv
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DLL = os.path.dirname(HERE)
WORK = os.path.dirname(DLL)

CTYPE = {
    "float": "f32", "uint": "u32", "uchar": "u8", "bool": "bool", "longlong": "s64", "ulonglong": "u64",
    "ushort": "u16", "short": "s16", "int": "s32", "char": "s8", "void *": "ptr", "cResource *": "ptr",
    "MtString *": "ptr", "char *": "cstr", "MtVector3": "vec3", "MtVector4": "vec4", "MtQuaternion": "quat",
    "MtColor": "color", "MtFloat2": "vec2", "MtFloat3": "f3", "MtFloat4": "vec4", "MtMatrix": "matrix",
    "MtAABB": "aabb", "MtSize": "size", "MtPoint": "point", "MtVector2": "vec2",
}
# sizes of the MT value types we don't spell out (so S: never points at them)
MT_BYTES = {"MtHermiteCurve": None, "MtEaseCurve": None, "MtRect": 16, "MtSphere": 16, "MtOBB": 80, "MtCapsule": 32,
            "MtCylinder": 32, "MtTriangle": 48, "MtLineSegment": 32, "MtTime": 8, "MtRangeF": 8}


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(DLL, "build")
    if not os.path.isabs(out_dir):
        out_dir = os.path.join(DLL, out_dir)
    os.makedirs(out_dir, exist_ok=True)
    plan = os.path.join(WORK, "structure", "struct_plan.tsv")
    classes, order, fields = {}, [], {}
    for line in open(plan, encoding="utf-8", errors="replace"):
        r = line.rstrip("\r\n").split("\t")
        if r[0] == "C" and len(r) >= 4:
            classes[r[1]] = {"parent": r[3] if r[3] != "-" else "", "size": int(r[2]), "vt": ""}
            order.append(r[1])
            fields.setdefault(r[1], [])
        elif r[0] == "F" and len(r) >= 7:
            fields.setdefault(r[1], []).append((int(r[2]), r[3], r[4], int(r[5] or 1)))
    # MT type codes: which pointers are classrefs / resources (for the listing only)
    kinds = {}
    for r in csv.DictReader(open(os.path.join(WORK, "structure", "class_fields.csv"), encoding="utf-8", errors="replace")):
        if r["kind"] == "field" and r["offset"]:
            kinds[(r["class"], int(r["offset"], 16))] = r["type"]
    for r in csv.DictReader(open(os.path.join(WORK, "function-map", "dti_classes.csv"), encoding="utf-8", errors="replace")):
        if r["class"] in classes and r["vtable"]:
            classes[r["class"]]["vt"] = r["vtable"]
    # explicit MT type ids (unit / think / net classes): top byte = unit category (01 Hm, 02 Vs, 03 Ak, 04 Wp, 06 Om ...)
    for r in csv.DictReader(open(os.path.join(WORK, "structure", "type_ids.csv"), encoding="utf-8", errors="replace")):
        if r["class"] in classes and r["id_source"] and not r["id_source"].startswith("crc32"):
            classes[r["class"]]["id"] = r["dti_id"]
    extra = os.path.join(HERE, "types_extra.tsv")
    n_extra = 0
    if os.path.exists(extra):
        for line in open(extra, encoding="utf-8"):
            if not line.strip() or line.startswith("#"):
                continue
            c, off, name, typ, cnt = (line.rstrip("\r\n").split("\t") + ["1"])[:5]
            if c not in classes:
                print("types_extra: no class", c)
                continue
            o = int(off, 0)
            fl = fields[c]
            fl[:] = [f for f in fl if f[1] != name]
            fl.append((o, name, "=" + typ, int(cnt or 1)))
            n_extra += 1
    lines, nf, skipped = [], 0, 0
    for c in order:
        k = classes[c]
        lines.append("C\t%s\t%s\t%x\t%s\t%s" % (c, k["parent"] or "-", k["size"], k["vt"][2:] if k["vt"] else "-",
                                               k["id"][2:] if k.get("id") else "-"))
        for off, name, ctype, cnt in sorted(fields.get(c, []), key=lambda f: f[0]):
            if ctype.startswith("="):
                t = ctype[1:]
            elif ctype in CTYPE:
                t = CTYPE[ctype]
                if t == "ptr":
                    mt = kinds.get((c, off), "")
                    if mt == "resource" or ctype == "cResource *":
                        t = "ptr"  # resource pointer (rTexture, rModel ...): vtable tells the class
            elif ctype.startswith("undefined1["):
                t = "bytes:%d" % int(ctype[len("undefined1["):-1])
            elif ctype in classes:
                t = "S:" + ctype
            elif ctype in MT_BYTES:
                skipped += 1
                continue
            else:
                skipped += 1
                continue
            lines.append("F\t%x\t%s\t%s\t%d" % (off, name, t, cnt))
            nf += 1
    ng = 0
    for r in csv.DictReader(open(os.path.join(WORK, "structure", "singletons.csv"), encoding="utf-8", errors="replace")):
        cls = r["type"].replace("*", "").strip()
        lines.append("G\t%x\t%s\t%s" % (int(r["global"], 16), r["name"], cls if cls in classes else "-"))
        ng += 1
    path = os.path.join(out_dir, "LPC.types")
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write("LPCTYPES\t1\t%d\t%d\n" % (len(order), nf))
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, path)
    print("wrote %s: %d classes, %d fields (%d hand-added, %d skipped), %d globals"
          % (path, len(order), nf, n_extra, skipped, ng))


if __name__ == "__main__":
    main()
