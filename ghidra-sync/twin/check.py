"""Twin: automatic consistency checks of the LP1 <-> LP2 matches (run after match.py).

1. known names: LP1 functions that already had a name (lp1_names.csv / Ghidra Function ID) vs. the LP2 name of
   their match (exact name, or same class namespace)
2. class consistency: LP1's own structural class (from LP1's DTI vtables) vs. the LP2 name's class; consistent
   when equal, renamed (work/function-map/lp1_lp2_classes.csv) or one is an ancestor of the other in either game's hierarchy
   (match.py enforces this on LP2's structural classes, so disagreements here come from LP2 names given by hand)
Prints agreement per method and band; writes scratch\\twin\\check_disagree.csv for review.
Usage: python check.py
"""
import collections, csv, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import match as M  # noqa: E402


def anc(parent, c):
    out = set()
    while c and c not in out and len(out) < 64:
        out.add(c)
        c = parent.get(c)
    return out


def main():
    F1 = M.load_funcs(os.path.join(M.SCR, "export", "lp1_funcs.tsv"))
    dti1 = M.rd(os.path.join(M.WORK, "structure", "lp1", "dti.csv"))
    dti2 = M.rd(os.path.join(M.FM, "dti.csv"))
    s1, p1 = M.tightened_slots(dti1, M.rd(os.path.join(M.WORK, "structure", "lp1", "dti_vtables.csv")), F1)
    p2 = {}
    n2 = {d["dti"]: d["name"] for d in dti2}
    for d in dti2:
        p2[d["name"]] = n2.get(d["parent_dti"])
    struct1 = M.lp1_struct_names(dti1, s1, p1, F1)
    names1 = M.load_names_lp1(F1)
    rows = M.rd(os.path.join(M.FM, "lp1_lp2_pairs.csv"))
    cmap = {r["lp1_class"]: r["lp2_class"] for r in M.rd(os.path.join(M.FM, "lp1_lp2_classes.csv"))}
    agg = collections.defaultdict(lambda: [0, 0])
    aggk = collections.defaultdict(lambda: [0, 0])
    bad = []
    for r in rows:
        a = M.H(r["lp1_address"])
        key = (r["method"], r["band"])
        ln = r["lp2_name"]
        ns2 = ln.rsplit("::", 1)[0] if "::" in ln else ""
        ns2 = ns2.split("::MyDTI")[0]
        st = struct1.get(a)
        if st and ns2 and st[0] not in ("", "MtObject"):
            c1 = st[0].split("::MyDTI")[0]
            ok = (c1 == ns2 or cmap.get(c1) == ns2 or c1 in anc(p2, ns2) or ns2 in anc(p2, c1) or c1 in anc(p1, ns2) or ns2 in anc(p1, c1))
            agg[key][0 if ok else 1] += 1
            if not ok:
                bad.append({"check": "class", **r, "lp1_struct": "%s::%s" % (st[0], st[1])})
        kn = names1.get(a)
        if kn and ln and not M.DEFAULT_RE.match(kn[1]):
            n_lp2 = ln.rsplit("::", 1)[-1]
            same = (kn[1] == n_lp2 or kn[1].lstrip("_") == n_lp2.lstrip("_") or (kn[0] and kn[0] == ns2))
            aggk[key][0 if same else 1] += 1
            if not same:
                bad.append({"check": "known", **r, "lp1_struct": "%s::%s" % kn[:2]})
    print("class consistency (ok / inconsistent) per method, band:")
    for k in sorted(agg):
        ok, no = agg[k]
        print("  %-22s %-6s %6d %5d  %.1f%%" % (k[0], k[1], ok, no, 100.0 * no / max(1, ok + no)))
    print("known-name agreement (same / different):")
    for k in sorted(aggk):
        ok, no = aggk[k]
        print("  %-22s %-6s %6d %5d" % (k[0], k[1], ok, no))
    cols = ["check"] + list(rows[0].keys()) + ["lp1_struct"]
    with open(os.path.join(M.SCR, "check_disagree.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols)
        w.writeheader()
        w.writerows(bad)
    print("disagreements:", len(bad))


if __name__ == "__main__":
    main()
