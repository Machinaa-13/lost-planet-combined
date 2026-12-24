"""Shared by all bench steps: where things are, and one list of functions per game.

Reads the tables the team already keeps (function-map\\, ghidra-sync\\, rebuild\\); owns none of them.
  functions("LP2") -> {address: Func}      every game function: size, name, state, system, twin
States, in order: unknown < class < named < rebuilt < checked
  class    we know which class it belongs to (or it is routine code: getDTI, newInstance, destructors ...), not its job
  named    a real name for what it does (read from the code; not all of them seen running)
  rebuilt  our own C++ exists (rebuild\\tracker.csv)
  checked  rebuilt AND proven: 0 mismatches in shadow mode in the real game, or CHECK says PASS (results.csv)
"""
import csv, functools, os, re, struct, subprocess, sys
from collections import namedtuple

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)                       # this checkout
ROOT = os.path.dirname(WORK)                       # D:\Lost Planet Combined
SCRATCH = os.path.join(ROOT, "work", "scratch", "bench")   # always the main checkout's scratch (gitignored)
EXE = {"LP2": os.path.join(ROOT, "source-files", "LP2", "LP2DX11.exe.unpacked.exe"),
       "LP1": os.path.join(ROOT, "source-files", "LP1", "LostPlanetDX10.exe")}
RESULTS = os.path.join(HERE, "results.csv")
csv.field_size_limit(10**8)
sys.path.insert(0, os.path.join(WORK, "ghidra-sync"))
import names_merge as nm   # noqa: E402

STATES = ["unknown", "class", "named", "rebuilt", "checked"]
ROUTINE = re.compile(r"^(getDTI|newInstance|dtor|dtorBody|ctor|ctorInit|createProperty|loadResources|releaseResources)$")
LIB_LABEL = {"havok": "Havok (physics)", "scaleform": "Scaleform (Flash menus)", "msvc": "Microsoft runtime",
             "dx_other": "DirectX and others", "static_init": "Start-up initialisers", "library": "Libraries (not split up)"}

Func = namedtuple("Func", "address size name state system twin")


def rows(rel):
    p = rel if os.path.isabs(rel) else os.path.join(WORK, rel)
    if not os.path.exists(p):
        return []
    with open(p, encoding="utf-8", newline="") as f:      # read at once: never keep a shared table open
        return list(csv.DictReader(f.read().splitlines()))


def git_rows(ref, rel):
    t = subprocess.run(["git", "-C", WORK, "show", f"{ref}:{rel}"], capture_output=True)
    if t.returncode:
        raise SystemExit(f"{ref}:{rel}: {t.stderr.decode(errors='replace').strip()}")
    return list(csv.DictReader(t.stdout.decode("utf-8").splitlines()))


@functools.lru_cache(None)
def names(game, ref=None):
    """{address: (namespace, name)}: the merged names of this checkout, or of a git ref (a names branch not merged yet)"""
    if ref:
        return {int(r["address"], 16): (r["namespace"], r["name"])
                for r in git_rows(ref, f"ghidra-sync/merged_{game.lower()}.csv") if r["kind"] == "function"}
    return {a: (n.namespace, n.name) for a, n in nm.merge(game, use_harvest=False)[0].items()}


@functools.lru_cache(None)
def pairs():
    return rows("function-map/lp1_lp2_pairs.csv")


@functools.lru_cache(None)
def class_system():
    return {r["class"]: r["subsystem"] for r in rows("function-map/subsystem_classes.csv") if r["subsystem"]}


def check_results():
    """{address: row} of the last CHECK per function (names and numbers only)"""
    return {int(r["address"], 16): r for r in rows(RESULTS)}


def functions(game, ref=None):
    """-> ({address: Func} of game code, {library label: (count, bytes)})"""
    nms, out, lib = names(game, ref), {}, {}
    sysof = class_system()
    if game == "LP2":
        fmap = {int(r["address"], 16): r for r in rows("function-map/function_map.csv")}
        trk = {int(r["address"], 16): r for r in rows("rebuild/tracker.csv")}
        twin = {int(r["lp2_address"], 16): int(r["lp1_address"], 16) for r in pairs()}
        checked = check_results()
        for a, r in fmap.items():
            if a not in trk:
                k = LIB_LABEL.get(r["bucket"], r["bucket"]); c = lib.get(k, (0, 0)); lib[k] = (c[0] + 1, c[1] + int(r["size"]))
        base = [(a, int(r["size"]), r["subsystem"] if r["subsystem"] != "untagged" else "", r["status"]) for a, r in trk.items()]
    else:
        l2 = {int(r["address"], 16): r["subsystem"] for r in rows("rebuild/tracker.csv") if r["subsystem"] != "untagged"}
        twin = {int(r["lp1_address"], 16): int(r["lp2_address"], 16) for r in pairs()}
        checked, base = {}, []
        for r in rows(os.path.join(HERE, "data", "lp1_functions.csv")):
            a, s = int(r["address"], 16), int(r["size"])
            if r["bucket"] != "game":
                k = LIB_LABEL.get(r["bucket"], r["bucket"]); c = lib.get(k, (0, 0)); lib[k] = (c[0] + 1, c[1] + s)
                continue
            base.append((a, s, l2.get(twin.get(a), ""), ""))
    for a, size, system, status in base:
        ns, name = nms.get(a, ("", "FUN_%08x" % a))
        q = nm.quality(name)
        if q == 0 and not ns:
            state = "unknown"
        elif q == 2 and not ROUTINE.match(name):
            state = "named"
        else:
            state = "class"
        if status in ("rebuilt", "verified"):
            state = "rebuilt"
            if status == "verified" or checked.get(a, {}).get("verdict") == "PASS":
                state = "checked"
        if not system and ns:
            system = sysof.get(ns.split("::")[0], "")
        out[a] = Func(a, size, (ns + "::" if ns else "") + name, state, system or "Not sorted yet", twin.get(a))
    return out, lib


class Exe:
    """Read-only view of a 32-bit PE file by virtual address."""
    def __init__(self, game="LP2"):
        self.path = EXE[game]
        with open(self.path, "rb") as f:
            self.raw = f.read()
        pe = struct.unpack_from("<I", self.raw, 0x3C)[0]
        n, opt = struct.unpack_from("<H", self.raw, pe + 6)[0], struct.unpack_from("<H", self.raw, pe + 20)[0]
        self.base = struct.unpack_from("<I", self.raw, pe + 24 + 28)[0]
        self.sections = []
        for i in range(n):
            o = pe + 24 + opt + 40 * i
            vs, va, rs, ro = struct.unpack_from("<IIII", self.raw, o + 8)
            self.sections.append((self.raw[o:o + 8].rstrip(b"\0").decode("latin-1"), self.base + va, vs, ro, rs,
                                  struct.unpack_from("<I", self.raw, o + 36)[0]))

    def read(self, va, n):
        for _, a, vs, ro, rs, _ in self.sections:
            if a <= va < a + max(vs, rs):
                o = va - a
                d = self.raw[ro + o: ro + min(o + n, rs)] if o < rs else b""
                return d + b"\0" * (n - len(d))
        raise ValueError("0x%08x is not in the image" % va)
