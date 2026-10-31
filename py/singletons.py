"""Step 2b: merge singleton evidence into structure/singletons.csv.

Sources: emulated newInstance (singletons_raw.csv: which .data dwords end up holding `this`),
static ctor stores and dtor clears (singletons_static.csv).
Per global: owner = most-base class whose own ctor/dtor touches it; instance = most-derived concrete
system class seen storing into it (e.g. g_sPlanetArea for sArea's slot). Name g_<instance> if that name
is free, else g_<owner>. Type = <instance> *.
"""
import collections, csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ST, FM = os.path.join(WORK, "structure"), os.path.join(WORK, "function-map")


def rd(p):
    return list(csv.DictReader(open(p, encoding="utf-8")))


def main():
    cls = {c["class"]: c for c in rd(os.path.join(FM, "dti_classes.csv"))}
    parent = {c: cls[c]["parent"] for c in cls}
    dti = {d["name"]: d for d in rd(os.path.join(FM, "dti.csv"))}
    # concrete (has a real newInstance) top-level classes
    concrete = [c for c, d in dti.items() if "::" not in c and d["dti_vtable"] and d["dti_vtable"] != "0x016df930"]

    def chain(c):
        out = []
        while c:
            out.append(c)
            c = parent.get(c)
        return out

    ev = collections.defaultdict(lambda: collections.defaultdict(set))  # global -> class -> {E,S,D}
    sites = collections.defaultdict(set)
    for r in rd(os.path.join(ST, "singletons_raw.csv")):
        for g in r["globals"].split():
            ev[g.lower()][r["class"]].add("E")
    for r in rd(os.path.join(ST, "singletons_static.csv")):
        g = r["global"].lower()
        kind = "D" if r["function"].startswith("dtor-clear") else "S"
        fn = r["function"].split(":")[-1]
        # a static store found in a parent's ctor (e.g. sTool via sToolBase::sToolBase) is the parent's
        owner_of_fn = fn.rsplit("::", 1)[0]
        ev[g][owner_of_fn if owner_of_fn in cls else r["class"]].add(kind)
        sites[g].add("0x" + r["store_at"].lstrip("0x").rjust(8, "0") if not r["store_at"].startswith("0x") else r["store_at"])

    rows, used = [], set()
    # classes that own a global of their own get first claim on g_<class>
    own_claim = set()
    for g, by in ev.items():
        storers = list(by)
        o = next((c for c in storers if all(c in chain(x) for x in storers)), None)
        if o:
            own_claim.add(o)
    for g in sorted(ev, key=lambda x: int(x, 16)):
        by = ev[g]
        storers = list(by)
        # owner: a storer that is an ancestor of (or equal to) all others
        owner = next((c for c in storers if all(c in chain(o) for o in storers)), None)
        if owner is None:
            owner = min(storers, key=lambda c: len(chain(c)))
        deriv = [c for c in storers if owner in chain(c)]
        deepest = max(deriv, key=lambda c: len(chain(c)))
        # instance must be unambiguous: every storer on one chain
        instance = deepest if all(c in chain(deepest) for c in deriv) else owner
        kinds = set().union(*by.values())
        # hierarchy: exactly one concrete top-level class derives from the instance -> that is what runs
        subs = [c for c in concrete if c != instance and instance in chain(c)]
        if len(subs) == 1 and all(s in chain(subs[0]) for s in [instance]):
            instance = subs[0]
            kinds = kinds | {"H"}
        conf = "high" if ("S" in kinds and ("E" in kinds or "D" in kinds)) or kinds >= {"E", "D"} else \
               "medium" if kinds & {"S", "E"} else "low"
        name = "g_" + instance.replace("::", "_")
        if name in used or (instance != owner and instance in own_claim):
            name = "g_" + owner.replace("::", "_")
        if name in used:
            name += "_%s" % g[-4:]
        used.add(name)
        rows.append({"global": g, "name": name, "type": instance + " *", "owner": owner, "instance": instance,
                     "storers": " ".join(sorted(storers)), "evidence": "".join(sorted(kinds)), "confidence": conf,
                     "store_sites": " ".join(sorted(sites[g]))})
    with open(os.path.join(ST, "singletons.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print("globals", len(rows), collections.Counter(r["confidence"] for r in rows))
    for r in rows:
        print(" ", r["global"], r["name"], r["type"], r["evidence"], r["confidence"])


if __name__ == "__main__":
    main()
