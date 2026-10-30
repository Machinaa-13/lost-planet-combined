"""Step 3b: turn the MtDTI scan into names.

Inputs : function-map/dti.csv, dti_vtables.csv, functions_classified.csv
Outputs: function-map/names_to_apply.csv  (address, kind, namespace, name, confidence, evidence)
         function-map/dti_vfuncs.csv      (per class: slots it introduces or overrides; inherited slots omitted)
         function-map/dti_classes.csv     (per class: hierarchy, sizes, vtable length after tightening)

Rules
- A vtable slot's function is named after the class that introduces it: walking up the hierarchy,
  the highest ancestor whose vtable holds the same function at the same slot.
- A function reached from several unrelated introducers is named after their lowest common
  ancestor (`<LCA>::shared_<addr>`), or left alone if that is the root and the function is a tiny stub.
- Slot 0 is the scalar deleting destructor (`dtor`), slot 4 is `getDTI` (verified for 3,526 classes).
- Observed vtable runs can overrun into neighbouring vtables that nothing references. A parent's
  real length is at most its shortest child's, so lengths are tightened bottom-up.
- Only functions still carrying Ghidra default names are renamed.
"""
import collections, csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
FM = os.path.join(os.path.dirname(HERE), "function-map")
csv.field_size_limit(10**8)
ROOT_DTI = "0x018503b4"
BASE_DTI_VT = "0x016df930"  # shared MtDTI vtable used by abstract classes (newInstance returns null)
STUB_MAX = 8
# MtObject slots: 0 scalar deleting dtor, 3 createProperty(MtPropertyList*) (job 02), 4 getDTI
SLOT_NAMES = {0: "dtor", 3: "createProperty", 4: "getDTI"}


def rd(n):
    return list(csv.DictReader(open(os.path.join(FM, n), encoding="utf-8")))


def main():
    dti = rd("dti.csv")
    funcs = {r["address"].lower(): r for r in rd("functions_classified.csv")}
    by_addr = {d["dti"]: d for d in dti}
    name_of = {d["dti"]: d["name"] for d in dti}
    parent = {d["name"]: name_of.get(d["parent_dti"]) for d in dti}
    for d in dti:
        if parent[d["name"]] == d["name"]:
            parent[d["name"]] = None
    children = collections.defaultdict(list)
    for c, p in parent.items():
        if p:
            children[p].append(c)

    slots = collections.defaultdict(dict)
    vt_of = {}
    for r in rd("dti_vtables.csv"):
        slots[r["class"]][int(r["slot"])] = r["target"].lower()
        vt_of[r["class"]] = r["vtable"]

    # tighten lengths bottom-up
    length = {c: len(s) for c, s in slots.items()}

    def depth(c):
        n = 0
        while parent.get(c):
            c, n = parent[c], n + 1
        return n

    # upper bound: shortest child; lower bound: last slot any child inherits unchanged (a noisy,
    # too-short child must not cut the parent below what its other children demonstrably inherit)
    for c in sorted(length, key=depth, reverse=True):
        ks = [k for k in children.get(c, []) if k in length]
        if not ks:
            continue
        upper = min(length[k] for k in ks)
        last_match = 0
        for k in ks:
            for i, t in slots[k].items():
                if i < length[k] and slots[c].get(i) == t and int(funcs.get(t, {}).get("size") or 0) > STUB_MAX:
                    last_match = max(last_match, i + 1)
        length[c] = min(length[c], max(upper, last_match))
    for c in length:
        for k in [k for k in slots[c] if k >= length[c]]:
            del slots[c][k]

    def chain(c):
        out = []
        while c:
            out.append(c)
            c = parent.get(c)
        return out

    def introducer(c, i):
        t = slots[c][i]
        owner = c
        p = parent.get(c)
        while p and slots.get(p, {}).get(i) == t:
            owner, p = p, parent.get(p)
        return owner

    def lca(cs):
        cs = list(cs)
        common = chain(cs[0])
        for c in cs[1:]:
            s = set(chain(c))
            common = [x for x in common if x in s]
        return common[0] if common else None

    uses = collections.defaultdict(set)  # target -> {(introducer, slot)}
    vf_rows = []
    for c in slots:
        for i, t in sorted(slots[c].items()):
            own = introducer(c, i)
            uses[t].add((own, i))
            if own == c:
                inherited = parent.get(c) and i < length.get(parent.get(c), 0)
                vf_rows.append({"class": c, "vtable": vt_of[c], "slot": i, "target": t,
                                "kind": "override" if inherited else "new"})

    conf_of = {}
    for d in dti:
        n = d["note"]
        conf_of[d["name"]] = "high" if n.startswith(("ctor-confirmed", "unique")) else "medium"
        if d["note"].startswith("no ") or not d["class_vtable"]:
            conf_of[d["name"]] = "low"

    names = {}  # address -> row

    def add(addr, kind, ns, nm, conf, ev, prio):
        addr = addr.lower()
        if not addr:
            return
        old = names.get(addr)
        if old and old["_prio"] >= prio:
            return
        names[addr] = {"address": addr, "kind": kind, "namespace": ns, "name": nm, "confidence": conf,
                       "evidence": ev, "_prio": prio}

    for d in dti:
        c = d["name"]
        add(d["dti"], "label", c, "DTI", "high", "MtDTI static object (ctor call at %s)" % d["init_site"], 9)
        if d["class_vtable"]:
            add(d["class_vtable"], "label", c, "vftable", conf_of[c], "class vtable, getDTI at slot %s (%s)" % (d["getdti_slot"], d["note"].split(";")[0]), 9)
        if d["dti_vtable"] and d["dti_vtable"] != BASE_DTI_VT:
            add(d["dti_vtable"], "label", c + "::MyDTI", "vftable", "high", "per-class MtDTI vtable", 9)
            add(d["new_instance"], "function", c + "::MyDTI", "newInstance", "high", "MyDTI vtable slot 1", 8)
        if d["ctor"]:
            add(d["ctor"], "function", c, c.split("::")[-1], "high" if "ctor-confirmed" in d["note"] else "medium",
                "called by newInstance with this=new block", 8)
        if d["getdti"]:
            add(d["getdti"], "function", c, "getDTI", "high", "mov eax, &%s::DTI; ret" % c, 8)

    shared = 0
    for t, owners in uses.items():
        cls = {o for o, _ in owners}
        idx = {i for _, i in owners}
        if len(cls) == 1:
            c = next(iter(cls)); i = next(iter(idx))
            nm = SLOT_NAMES.get(i, "vfunc_%02d" % i)
            add(t, "function", c, nm, conf_of.get(c, "medium"), "vtable slot %d of %s" % (i, c), 5)
        else:
            a = lca(cls)
            size = int(funcs.get(t, {}).get("size") or 0)
            if (a is None or a == "MtObject") and size <= STUB_MAX:
                continue  # generic stub (return 0/1, empty) shared across the hierarchy
            shared += 1
            ii = sorted(idx)
            ev = "shared by %d classes (%s), slots %s" % (len(cls), ", ".join(sorted(cls)[:4]) + ("..." if len(cls) > 4 else ""), ",".join(map(str, ii[:6])))
            add(t, "function", a or "MtObject", SLOT_NAMES.get(ii[0], "vfunc_%02d" % ii[0]) if len(ii) == 1 else "shared_%s" % t[2:].lstrip("0"),
                "medium", ev, 4)

    # only rename functions that still have Ghidra default names
    out = []
    skipped_named = 0
    for a, r in names.items():
        if r["kind"] == "function":
            f = funcs.get(a)
            if f and f["source"] != "DEFAULT" and "LPC" not in f["bookmarks"]:
                skipped_named += 1
                continue
        out.append(r)
    out.sort(key=lambda r: int(r["address"], 16))
    with open(os.path.join(FM, "names_to_apply.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=["address", "kind", "namespace", "name", "confidence", "evidence"])
        w.writeheader()
        for r in out:
            w.writerow({k: v for k, v in r.items() if not k.startswith("_")})
    with open(os.path.join(FM, "dti_vfuncs.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=["class", "vtable", "slot", "target", "kind"])
        w.writeheader()
        w.writerows(vf_rows)
    with open(os.path.join(FM, "dti_classes.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["class", "parent", "depth", "object_size", "abstract", "vtable", "vt_slots_observed", "vt_slots_tight", "children", "confidence"])
        for d in dti:
            c = d["name"]
            w.writerow([c, parent.get(c) or "", depth(c), d["size"], 1 if d["dti_vtable"] == BASE_DTI_VT else 0,
                        d["class_vtable"], d["vt_slots"], length.get(c, 0), len(children.get(c, [])), conf_of[c]])

    kinds = collections.Counter((r["kind"], r["name"] if r["name"] in ("DTI", "vftable", "getDTI", "newInstance", "dtor") else "other") for r in out)
    print("names:", len(out), "skipped (already named):", skipped_named, "shared:", shared)
    for k, v in sorted(kinds.items()):
        print(" ", k, v)
    print("functions named:", sum(1 for r in out if r["kind"] == "function"))


if __name__ == "__main__":
    main()
