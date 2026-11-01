"""Build work/rebuild/tracker.csv: one row per game function (the "% owned" base), with rebuild scopes on top.

Rows
  * Rebuild scopes (SCOPES): every function reachable (call graph) from the scope's class methods, kept inside the
    scope's code range. Status todo / rebuilt / verified / failed / skip as before (rebuild_merge.py updates them).
  * Every other game function: scope "" and status "capcom" (Capcom's code runs; no rebuild planned yet).
Re-running keeps existing status / source / notes of every row.

Columns added for the rewrite track (job 06, Track E)
  subsystem  from function_map.csv; untagged functions get a fallback rule below (Vital Suits, characters, map
             objects, Havok glue, MT core), else "untagged"
  hook       effect of a work/dll hook on this function, from work/rebuild/hooks.csv: replace / patch / observe

What counts as a game function (game_function below)
  function_map.csv bucket "game", plus functions below 0x01000000 that classify.py put in a library bucket only by
  weak evidence (a "Havok"/"GFx" string such as "tool\\Havok\\Constraint\\vs00", region fill, "all callers are X").
  Those are Capcom code: the sHavok wrappers (0x00808180-0x0080A230) and body/shape factory (to 0x0080E470), the area Havok loader 0x00809E00, every VS
  setup function naming its Havok constraint file, sGameManager / sPlanetMain property lists. A function below
  0x01000000 stays library only with direct evidence: RTTI vtable (Havok/Scaleform/std classes), Function ID,
  demangled symbol, zlib/CRI/JPEG/Vorbis telltale strings. Above 0x01000000 the function_map bucket is kept.
  Library code (Havok, Scaleform, MSVC runtime, DirectX/other middleware) and static_init stubs are not game
  functions and are not in the tracker.

Scope 'uCtrlCamera': roots = all functions in namespace uCtrlCamera and uCtrlCamera::*,
range 0x008DC000-0x008F9000 (the camera translation unit).

  python py/rebuild_scope.py
"""
import collections, csv, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
FM = os.path.join(WORK, "function-map")
RB = os.path.join(WORK, "rebuild")
csv.field_size_limit(10**8)

SCOPES = {
    "uCtrlCamera": {"ns": "uCtrlCamera", "lo": 0x008DC000, "hi": 0x008F9000, "subsystem": "Camera"},
}
TRIVIAL = ("getDTI", "newInstance", "dtor", "createProperty")  # registration / RTTI-ish, not behaviour
FIELDS = ["scope", "address", "name", "size", "callers", "callees", "kind", "status", "source", "notes",
          "subsystem", "hook"]

GAME_CODE_END = 0x01000000  # Capcom/MT code lives below this; the libraries are linked above it
LIB_DIRECT = re.compile(r"^(RTTI vtable|Function ID|demangled|zlib string|cri string|libjpeg|jpeg|vorbis|import|thunk)", re.I)
# sHavok translation unit (wrappers, world loader) and the body/shape factory after it; 0x0080A240-0x0080A560 are
# model joint-matrix getters that happen to sit in between (not Havok)
HAVOK_GLUE = ((0x00805E00, 0x0080A240), (0x0080A560, 0x0080E470))


def in_havok_glue(a):
    return any(lo <= a < hi for lo, hi in HAVOK_GLUE)

# Fallback subsystems for functions function_map left untagged (first match wins; class-name regex)
FALLBACK = [
    ("Vital Suits", r"^uVitalSuit|^uVs[0-9A-Fa-f]{2}|^cThink\w*Vs|^cNetActVs|^rVs"),
    ("Physics (Havok glue)", r"Havok|^rHk|^cHk"),
    ("Map objects", r"^uOm|^cThinkOm|^rOm"),
    ("Characters (shared)", r"^u(Character|CharacterBase|Fighter|PlanetModel|Model|BaseModel|Coord|Human|Akrid)($|::)|^cScrAdj|^cFSMCharacter|^cThink($|::)|^uWeapon"),
    ("MT core", r"^Mt|^s(Main|Unit|App|Resource|Memory|Thread|Job|Timer|Archive)|^c(Unit|System|Resource|Allocator)|^MtObject"),
]


def library_bucket(f):
    """None for a game function, else the library bucket name (havok, scaleform, msvc, dx_other, static_init)."""
    if f["bucket"] == "game":
        return None
    if int(f["address"], 16) < GAME_CODE_END and f["bucket"] != "static_init" and not LIB_DIRECT.match(f["evidence"]):
        return None
    return f["bucket"]


def game_function(f):
    return library_bucket(f) is None


def subsystem(f):
    if f["subsystem"]:
        return f["subsystem"]
    a = int(f["address"], 16)
    if in_havok_glue(a):
        return "Physics (Havok glue)"
    ns = f["namespace"]
    if ns:
        for tag, rx in FALLBACK:
            if re.search(rx, ns):
                return tag
    return "untagged"


def load_funcs():
    return {r["address"].lower(): r for r in csv.DictReader(open(os.path.join(FM, "function_map.csv"), encoding="utf-8"))}


def load_hooks():
    path = os.path.join(RB, "hooks.csv")
    hooks = {}
    if os.path.exists(path):
        for r in csv.DictReader(open(path, encoding="utf-8")):
            if r["address"]:
                hooks[r["address"].lower()] = r
    return hooks


def main():
    funcs = load_funcs()
    hooks = load_hooks()
    callees = collections.defaultdict(set)
    for r in csv.DictReader(open(os.path.join(FM, "calls.csv"), encoding="utf-8")):
        callees[r["caller"].lower()].add(r["callee"].lower())
    os.makedirs(RB, exist_ok=True)
    path = os.path.join(RB, "tracker.csv")
    old = {r["address"]: r for r in csv.DictReader(open(path, encoding="utf-8"))} if os.path.exists(path) else {}

    def row(scope, a, default_status):
        f = funcs[a]
        name = (f["namespace"] + "::" if f["namespace"] else "") + f["name"]
        trivial = f["name"] in TRIVIAL or "MyDTI" in f["namespace"]
        prev = old.get(a, {})
        status = prev.get("status") or ""
        if not scope and status in ("", "todo", "skip"):  # out of every scope: plain Capcom code
            status = "capcom"
        if scope and status in ("", "capcom"):
            status = "skip" if trivial else "todo"
        h = hooks.get(a)
        return {
            "scope": scope, "address": a, "name": name, "size": f["size"],
            "callers": f["callers"], "callees": f["callees"],
            "kind": "trivial" if trivial else "logic",
            "status": status or default_status,
            "source": prev.get("source", ""), "notes": prev.get("notes", ""),
            "subsystem": SCOPES[scope]["subsystem"] if scope else subsystem(f),
            "hook": h["effect"] if h else "",
        }

    rows, in_scope = [], set()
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
            rows.append(row(scope, a, "todo"))
            in_scope.add(a)
    for a in sorted(funcs, key=lambda x: int(x, 16)):
        if a not in in_scope and game_function(funcs[a]):
            rows.append(row("", a, "capcom"))
    for a in hooks:
        if a not in funcs or not game_function(funcs[a]):
            print("WARNING: hook target", a, "is not a game function in function_map.csv")

    tmp = path + ".tmp"
    with open(tmp, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(rows)
    os.replace(tmp, path)
    sc = [r for r in rows if r["scope"]]
    c = collections.Counter((r["kind"], r["status"]) for r in sc)
    print("tracker:", len(rows), "game functions;", len(sc), "in rebuild scopes", dict(c),
          "scope logic bytes", sum(int(r["size"]) for r in sc if r["kind"] == "logic"))


if __name__ == "__main__":
    main()
