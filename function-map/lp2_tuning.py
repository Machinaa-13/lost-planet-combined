"""Look up LP2's tuning values (function-map/lp2_tuning_values.csv). Notes: notes/engine/tuning-values.md
  python lp2_tuning.py <text> [group]     rows whose name contains <text>, with the door command that reads them
  python lp2_tuning.py --addr 0x018518F0  the row an address belongs to
  python lp2_tuning.py --gpr <file.gpr>   list the names and sizes in one of the game's own files (read only)
Values are the ones after start-up (the game's code overwrites 293 of the files' values), not checked in the running game.
"""
import csv, os, struct, sys

CSV = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp2_tuning_values.csv")


def rows():
    with open(CSV, encoding="utf-8", newline="") as f:
        yield from csv.DictReader(f)


def show(r):
    print(f"{r['address']} {r['group']:6} {r['type']:8} {r['size']:>5} {r['name']} = {r['value']}")
    if r["changed_by"]:
        print(f"    file says {r['file_value_when_the_code_changes_it']} (changed at start-up by {r['changed_by']})")
    if r["used_by"]:
        print(f"    used by {r['used_by']}")
    if r["written_at_run_time_by"]:
        print(f"    also written while playing by {r['written_at_run_time_by']}")


def read_gpr(path):
    """'gpr\\0', version, group, CD CD, then {i32 name length, name, u32 size, data}; a negative length ends it."""
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"gpr\0":
        raise SystemExit("not a .gpr file")
    p, out = 8, []
    while True:
        n, = struct.unpack_from("<i", d, p); p += 4
        if n < 0:
            return d[4], d[5], out
        name = d[p:p + n].rstrip(b"\0").decode("latin1"); p += n
        size, = struct.unpack_from("<I", d, p); p += 4
        out.append((name, d[p:p + size])); p += size


def main(a):
    if not a or a[0] in ("-h", "--help"):
        print(__doc__); return
    if a[0] == "--gpr":
        ver, grp, e = read_gpr(a[1])
        print(f"version {ver}, group {grp}, {len(e)} entries")
        for n, b in e:
            print(len(b), n)
        return
    n = 0
    if a[0] == "--addr":
        want = int(a[1], 16)
        for r in rows():
            x = int(r["address"], 16)
            if x <= want < x + int(r["size"]):
                show(r); print(f"    offset +0x{want - x:X}"); n += 1
    else:
        for r in rows():
            if a[0].lower() in r["name"].lower() and (len(a) < 2 or r["group"] == a[1].upper()):
                show(r); n += 1
    print(n, "found")


if __name__ == "__main__":
    main(sys.argv[1:])
