"""Build work/rebuild/tracker.csv for a rebuild scope: every function reachable (call graph) from the scope's
class methods, kept inside the scope's code range. Re-running keeps existing status / source / notes.

Scope 'uCtrlCamera': roots = all functions in namespace uCtrlCamera and uCtrlCamera::*,
range 0x008DC000-0x008F9000 (the camera translation unit).
"""
import collections, csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
FM = os.path.join(WORK, "function-map")
RB = os.path.join(WORK, "rebuild")
csv.field_size_limit(10**8)

SCOPES = {
    "uCtrlCamera": {"ns": "uCtrlCamera", "lo": 0x008DC000, "hi": 0x008F9000},
}
TRIVIAL = ("getDTI", "newInstance", "dtor", "createProperty")  # registration / RTTI-ish, not behaviour


def main():
    funcs = {r["address"].lower(): r for r in csv.DictReader(open(os.path.join(FM, "function_map.csv"), encoding="utf-8"))}
    callees = collections.defaultdict(set)
    for r in csv.DictReader(open(os.path.join(FM, "calls.csv"), encoding="utf-8")):
        callees[r["caller"].lower()].add(r["callee"].lower())
    os.makedirs(RB, exist_ok=True)
    path = os.path.join(RB, "tracker.csv")
    old = {r["address"]: r for r in csv.DictReader(open(path, encoding="utf-8"))} if os.path.exists(path) else {}
    rows = []
    for scope, s in SCOPES.items():
        roots = [a for a, r in funcs.items() if r["namespace"] == s["ns"] or r["namespace"].startswith(s["ns"] + "::")]
        seen, todo = set(), list(roots)
        while todo:
            a = todo.pop()
            if a in seen:
                continue
            seen.add(a)
            for c in callees.get(a, ()):
                if "external" in c:
                    continue
                if s["lo"] <= int(c, 16) < s["hi"] and c in funcs and funcs[c]["bucket"] == "game":
                    todo.append(c)
        for a in sorted(seen, key=lambda x: int(x, 16)):
            f = funcs[a]
            name = (f["namespace"] + "::" if f["namespace"] else "") + f["name"]
            trivial = f["name"] in TRIVIAL or "MyDTI" in f["namespace"]
            prev = old.get(a, {})
            rows.append({
                "scope": scope, "address": a, "name": name, "size": f["size"],
                "callers": f["callers"], "callees": f["callees"],
                "kind": "trivial" if trivial else "logic",
                "status": prev.get("status") or ("skip" if trivial else "todo"),
                "source": prev.get("source", ""), "notes": prev.get("notes", ""),
            })
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    c = collections.Counter((r["kind"], r["status"]) for r in rows)
    print("tracker:", len(rows), "functions", dict(c), "logic bytes", sum(int(r["size"]) for r in rows if r["kind"] == "logic"))


if __name__ == "__main__":
    main()
