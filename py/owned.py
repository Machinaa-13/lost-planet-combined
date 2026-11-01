"""The rewrite track's "% owned" number, from work/rebuild/tracker.csv (built by rebuild_scope.py).

  python py/owned.py            one line: owned / verified / total game functions (and bytes)
  python py/owned.py --by-sub   the same line, then one line per subsystem
  python py/owned.py --list     also list every owned function

Rule (notes/rewrite-track.md):
  owned    = our code decides what the function does every time it runs:
             tracker status "rebuilt" or "verified" (our C++ swaps in for it), or a hook with effect "replace"
             (work/rebuild/hooks.csv, e.g. the language decision).
             Hooks that only patch inputs/outputs ("patch"), log ("observe"), or sit on OS / DirectX / DirectInput
             interfaces ("api") don't count: Capcom's function still does the work.
  verified = status "verified" (0 mismatches in shadow mode, >= 2 real situations; rebuild_merge.py).
  total    = every game function in the tracker (library code excluded; see rebuild_scope.py).
"""
import collections, csv, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TRACKER = os.path.join(os.path.dirname(HERE), "rebuild", "tracker.csv")
OWN_STATUS = ("rebuilt", "verified")


def is_owned(r):
    return r["status"] in OWN_STATUS or r.get("hook") == "replace"


def line(label, rows):
    n = len(rows)
    o = [r for r in rows if is_owned(r)]
    v = [r for r in rows if r["status"] == "verified"]
    b = sum(int(r["size"]) for r in rows)
    ob = sum(int(r["size"]) for r in o)
    vb = sum(int(r["size"]) for r in v)
    pct = 100.0 * len(o) / n if n else 0.0
    bpct = 100.0 * ob / b if b else 0.0
    return (f"{label}: owned {len(o)} / verified {len(v)} / total {n} functions = {pct:.3f}% "
            f"(bytes {ob:,} / {vb:,} / {b:,} = {bpct:.3f}%)")


def main():
    rows = list(csv.DictReader(open(TRACKER, encoding="utf-8")))
    print(line("all game code", rows))
    if "--by-sub" in sys.argv or "--list" in sys.argv:
        by = collections.defaultdict(list)
        for r in rows:
            by[r.get("subsystem") or "untagged"].append(r)
        for sub in sorted(by, key=lambda s: (-sum(is_owned(r) for r in by[s]), -len(by[s]))):
            print("  " + line(sub, by[sub]))
    if "--list" in sys.argv:
        for r in rows:
            if is_owned(r):
                why = r["status"] if r["status"] in OWN_STATUS else "hook " + r["hook"]
                print(f"    {r['address']} {r['size']:>5} {why:9} {r['name']}")


if __name__ == "__main__":
    main()
