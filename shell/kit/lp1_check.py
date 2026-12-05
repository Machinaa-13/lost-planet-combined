"""Setup helper (Kit, 2026-12-04): is this folder a usable Lost Planet: Extreme Condition copy (Steam, DVD or retail)?

  python -I lp1_check.py <folder>      prints one JSON object, exit 0 (the verdict is in the JSON)

Uses the LP1 builder's own lists (lpc\\work\\lp1-port\\build_all.py: lp1_layout, LP1_NEED, LP1_OPTIONAL), so setup
asks for exactly what the build needs. Also identifies the version from the exe and two key archives (size + SHA-256);
only the Steam build is tested, other versions are logged and tried anyway.
"""
import hashlib, json, os, struct, sys, time

# the Steam build (app 6510) we built and tested against
KNOWN = {
    "steam": {
        "LostPlanetDX10.exe": (9568088, "9661b9b8248f8ed972608a407b4f9c57ed9ddb18d2023a7150fb3e1c59ec22e3"),
        "core.arc": (47187010, "a924bb06f59206595d8c26239f8390b57130c298815a6bf3789b3e25834c3cf3"),
        "s223.arc": (81962128, "2e97bea832ef9841b3163d586970eb28a202ab8cd82add484ba733e7aedd89e2"),
    },
}


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def pe_stamp(p):
    try:
        with open(p, "rb") as f:
            b = f.read(4096)
        pe = struct.unpack_from("<I", b, 0x3C)[0]
        t = struct.unpack_from("<I", b, pe + 8)[0]
        return "0x%08X (%s)" % (t, time.strftime("%Y-%m-%d", time.gmtime(t)))
    except Exception as e:
        return "unreadable (%s)" % e


def main():
    folder = os.path.abspath(sys.argv[1])
    # picked nativePC or one of its subfolders (ZZPack1, message...): use the install around it, not a flat folder
    up = folder
    for _ in range(3):
        if os.path.isdir(os.path.join(up, "nativePC", "ZZPack1")):
            folder = up
            break
        up = os.path.dirname(up)
    try:
        import build_all as B                                 # on sys.path through python312._pth
        lay = B.lp1_layout(folder)
        need, optional = list(B.LP1_NEED), list(B.LP1_OPTIONAL)
    except Exception as e:
        print(json.dumps({"ok": False, "error": "the kit's LP1 builder could not be loaded: %s" % e}))
        return 0
    r = {"folder": folder, "ok": False, "layout": lay[0] if lay else None, "root": lay[1] if lay else None,
         "missing": [], "optional_missing": [], "files": {}, "version": None, "exes": []}
    if lay is None:
        r["error"] = "no nativePC\\ZZPack1 folder here (the LP1 game data)"
        print(json.dumps(r))
        return 0
    if lay[0] == "flat":
        root = nat = lay[1]
        where = lambda n: os.path.join(root, n)
        mes = os.path.join(root, "message", "mes_usa")
    else:
        root, nat = lay[1], lay[2]
        where = lambda n: os.path.join(root, n) if n.endswith(".exe") else os.path.join(
            nat, "ZZPack2" if n.startswith("core") else "ZZPack1", n)
        mes = os.path.join(nat, "message", "mes_usa")
        r["optional_missing"] = [os.path.join(nat, "ZZPack2", n) for n in optional
                                 if not os.path.exists(os.path.join(nat, "ZZPack2", n))]
    r["root"] = root
    r["missing"] = [where(n) for n in need if not os.path.exists(where(n))]
    if not os.path.isdir(mes):
        r["missing"].append(mes)
    r["exes"] = sorted(n for n in os.listdir(root) if n.lower().endswith(".exe"))
    # version: exe + two key archives
    match = {}
    for n in ("LostPlanetDX10.exe", "core.arc", "s223.arc"):
        p = where(n)
        if not os.path.exists(p):
            continue
        info = {"path": p, "size": os.path.getsize(p), "sha256": sha256(p)}
        if n.endswith(".exe"):
            info["stamp"] = pe_stamp(p)
        r["files"][n] = info
        for ver, files in KNOWN.items():
            if n in files:
                match.setdefault(ver, []).append((info["size"], info["sha256"]) == files[n])
    vers = [v for v, m in match.items() if m and all(m) and len(m) == len(KNOWN[v])]
    if vers:
        r["version"] = vers[0]
    else:
        same = [n for n in r["files"] if (r["files"][n]["size"], r["files"][n]["sha256"]) == KNOWN["steam"].get(n)]
        r["version"] = "unknown (matches the Steam build in: %s)" % (", ".join(same) or "none of exe, core.arc, s223.arc")
    r["ok"] = not r["missing"]
    print(json.dumps(r))
    return 0


if __name__ == "__main__":
    sys.exit(main())
