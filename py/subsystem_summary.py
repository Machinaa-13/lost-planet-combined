"""Per-subsystem summary for the report: main classes (by function count) with DTI, vtable,
ctor, object size, plus the most-called and the most string-rich functions.
Usage: python py/subsystem_summary.py "Camera" "Input" ...  -> prints markdown to stdout"""
import collections, csv, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
FM = os.path.join(os.path.dirname(HERE), "function-map")
csv.field_size_limit(10**8)


def main(tags):
    fm = list(csv.DictReader(open(os.path.join(FM, "function_map.csv"), encoding="utf-8")))
    dti = {d["name"]: d for d in csv.DictReader(open(os.path.join(FM, "dti.csv"), encoding="utf-8"))}
    cls = {c["class"]: c for c in csv.DictReader(open(os.path.join(FM, "dti_classes.csv"), encoding="utf-8"))}
    sc = {c["class"]: c["subsystem"] for c in csv.DictReader(open(os.path.join(FM, "subsystem_classes.csv"), encoding="utf-8"))}
    for t in tags:
        rows = [r for r in fm if r["subsystem"] == t]
        nf = collections.Counter(r["namespace"] for r in rows if r["namespace"])
        members = [c for c, s in sc.items() if s == t]
        print(f"\n## {t}: {len(rows)} functions, {len(members)} classes\n")
        print("| class | parent | size | DTI | vtable | slots | ctor | named fns |")
        print("|---|---|---|---|---|---|---|---|")
        for c in sorted(members, key=lambda c: -nf[c])[:25]:
            d, k = dti.get(c, {}), cls.get(c, {})
            print(f"| {c} | {k.get('parent','')} | {d.get('size','')} | {d.get('dti','')} | {d.get('class_vtable','')} | {k.get('vt_slots_tight','')} | {d.get('ctor','')} | {nf[c]} |")
        print("\nmost called:")
        for r in sorted(rows, key=lambda r: -int(r["callers"]))[:12]:
            print(f"- {r['address']} {r['namespace']}::{r['name']} callers={r['callers']} size={r['size']} :: {r['strings'][:90]}")
        print("\nstring-rich:")
        for r in sorted(rows, key=lambda r: -len(r["strings"].split(' | ')) if r['strings'] else 0)[:12]:
            if r["strings"]:
                print(f"- {r['address']} {r['namespace']}::{r['name']} size={r['size']} :: {r['strings'][:160]}")


if __name__ == "__main__":
    main(sys.argv[1:])
