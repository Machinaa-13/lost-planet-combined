"""Step 2: put every function in a bucket (msvc / havok / scaleform / dx_other / game) with evidence.

Evidence, strongest first:
  1. direct: Function ID match, RTTI class of a vtable the function sits in, telltale strings,
     Ghidra namespace from demangled symbols, import thunks
  2. callers: every caller is in the same library bucket (libraries rarely call back into game code
     except through vtables)
  3. region: the function sits between two functions of the same library bucket in address order
     (the linker places each .lib contiguously)
Anything left is 'game' (Capcom code incl. MT Framework), with MT DTI membership as positive evidence.

Writes function-map/functions_classified.csv (functions.csv + bucket, evidence).
"""
import csv, collections, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
FM = os.path.join(os.path.dirname(HERE), "function-map")

csv.field_size_limit(10**8)

HAVOK_STR = re.compile(r"\bhk[a-zA-Z]|Havok|havok|\bhk_|HK_")
GFX_STR = re.compile(r"GFx|Scaleform|scaleform|GRenderer|GFX_|\bGASR?\b|ActionScript|_global\.|\.swf\b|\.gfx\b")
# statically linked third-party libraries we can recognise by their message strings
OTHER_STR = {
    "zlib": re.compile(r"incorrect header check|invalid distance|deflate |inflate |zlib"),
    "libjpeg": re.compile(r"JPEG|jpeg|Huffman table"),
    "vorbis": re.compile(r"vorbis|Xiph|ogg"),
    "cri": re.compile(r"\bCRI\b|\bcri[A-Z_]|ADX|criware", re.I),
    "d3dx": re.compile(r"D3DX|d3dx|D3DCompile|DXGI_|D3D11_|D3D_"),
    "xlive": re.compile(r"XLive|xlive|XUser|XOnline|XSession"),
}
GFX_NS = re.compile(r"^(GFx|G[A-Z][A-Za-z0-9]+$|GAS|GRenderer|GImage|GMatrix|GThread|GMutex|GSemaphore|GEvent|GWait|GColor|GBufferedFile|GSysFile|GAcquireInterface|GRefCount|GMemory|GString|GFile)")
CRT_NAME = re.compile(r"^(_|`|\?\?|operator|type_info|std::|_com_error|`vector|Unwind@|catch@|__)")
DLL_MW = {"D3D11.DLL", "DXGI.DLL", "D3DCOMPILER_42.DLL", "D3DX11_42.DLL", "D3DX9_42.DLL", "XINPUT1_3.DLL",
          "XLIVE.DLL", "WS2_32.DLL", "AVIFIL32.DLL", "MSVFW32.DLL", "DSOUND.DLL", "XAUDIO2_7.DLL", "X3DAUDIO1_7.DLL",
          "DINPUT8.DLL", "WTSAPI32.DLL"}
LIBS = ("msvc", "havok", "scaleform", "dx_other")


def load(name):
    p = os.path.join(FM, name)
    return list(csv.DictReader(open(p, encoding="utf-8"))) if os.path.exists(p) else []


def main():
    funcs = load("functions.csv")
    calls = load("calls.csv")
    vtabs = load("vtables_raw.csv")
    dti = load("dti.csv")
    dtiv = load("dti_vtables.csv")
    by = {r["address"].lower(): r for r in funcs}
    bucket, evidence = {}, {}

    def put(a, b, ev):
        if a in by and a not in bucket:
            bucket[a] = b
            evidence[a] = ev

    # --- 1. direct evidence --------------------------------------------------------------
    # RTTI vtables (only Havok and Scaleform have RTTI here; plus a few CRT classes)
    rtti_of = collections.defaultdict(set)
    for v in vtabs:
        if v["col"]:
            for e in v["entries"].split():
                rtti_of[e.lower()].add(v["col"])
    for a, r in by.items():
        nm, ns, src, bm, s = r["name"], r["namespace"], r["source"], r["bookmarks"], r["strings"]
        if "Function ID Analyzer" in bm:
            put(a, "msvc", "Function ID: " + nm)
            continue
        cls = rtti_of.get(a)
        if cls:
            hk = [c for c in cls if c.startswith("hk")]
            gx = [c for c in cls if c.startswith("G")]
            std = [c for c in cls if c.startswith(("type_info", "exception", "bad_", "std", "_com"))]
            if hk and not gx:
                put(a, "havok", "RTTI vtable " + sorted(hk)[0]); continue
            if gx and not hk:
                put(a, "scaleform", "RTTI vtable " + sorted(gx)[0]); continue
            if std:
                put(a, "msvc", "RTTI vtable " + sorted(std)[0]); continue
        if src == "IMPORTED" or "!" in nm:
            put(a, "dx_other", "import " + nm); continue
        top = ns.split("::")[0]
        if top.upper() in DLL_MW or top.upper().endswith(".DLL"):
            put(a, "dx_other" if top.upper() in DLL_MW else "msvc", "import thunk " + top + "!" + nm); continue
        if ns and GFX_NS.match(top):
            put(a, "scaleform", "demangled namespace " + top); continue
        if src == "ANALYSIS" and CRT_NAME.match(nm) and not nm.startswith("switchD"):
            put(a, "msvc", "demangled CRT symbol " + nm); continue
        if s:
            if HAVOK_STR.search(s):
                put(a, "havok", "string: " + HAVOK_STR.search(s).group(0)); continue
            if GFX_STR.search(s):
                put(a, "scaleform", "string: " + GFX_STR.search(s).group(0)); continue
            for lib, rx in OTHER_STR.items():
                m = rx.search(s)
                if m and lib != "xlive" and lib != "d3dx":
                    put(a, "dx_other", f"{lib} string: {m.group(0)}"); break

    # game positive evidence: MT DTI machinery (vtable slots, newInstance, ctor, getDTI)
    game_ev = {}
    for d in dti:
        for k in ("new_instance", "ctor", "getdti"):
            if d[k]:
                game_ev.setdefault(d[k].lower(), f"MT DTI {d['name']} {k}")
    for v in dtiv:
        game_ev.setdefault(v["target"].lower(), f"MT vtable {v['class']} slot {v['slot']}")
    for a, ev in game_ev.items():
        if a in by and a not in bucket:
            bucket[a] = "game"
            evidence[a] = ev

    direct = dict(bucket)

    # --- 2. callers ----------------------------------------------------------------------
    callers = collections.defaultdict(set)
    for c in calls:
        callers[c["callee"].lower()].add(c["caller"].lower())
    changed = True
    rounds = 0
    while changed and rounds < 20:
        changed, rounds = False, rounds + 1
        for a in by:
            if a in bucket:
                continue
            cs = callers.get(a)
            if not cs:
                continue
            bs = {bucket.get(c) for c in cs}
            if len(bs) == 1:
                b = bs.pop()
                if b in LIBS:
                    bucket[a] = b
                    evidence[a] = f"all {len(cs)} callers are {b}"
                    changed = True

    # --- 3. address region ---------------------------------------------------------------
    order = sorted(by, key=lambda x: int(x, 16))
    labelled = [i for i, a in enumerate(order) if bucket.get(a) in LIBS]
    for i0, i1 in zip(labelled, labelled[1:]):
        b0, b1 = bucket[order[i0]], bucket[order[i1]]
        if b0 != b1 or i1 - i0 < 2:
            continue
        gap = order[i0 + 1:i1]
        # do not swallow game evidence
        if any(bucket.get(a) == "game" for a in gap):
            continue
        for a in gap:
            if a not in bucket:
                bucket[a] = b0
                evidence[a] = f"address region between {b0} functions {order[i0]} and {order[i1]}"

    # --- 4. neighbourhood majority ---------------------------------------------------------
    # an unlabelled function whose 30 neighbours each side with direct evidence are >= 85% one
    # library (and no direct game evidence within 4 functions) joins that library
    R, NEAR = 30, 4
    for i, a in enumerate(order):
        if a in bucket:
            continue
        votes = collections.Counter(direct[x] for x in order[max(0, i - R):i + R + 1] if x in direct)
        near_game = any(direct.get(x) == "game" for x in order[max(0, i - NEAR):i + NEAR + 1])
        if not votes or near_game:
            continue
        b, n = votes.most_common(1)[0]
        if b in LIBS and n >= 5 and n >= 0.85 * sum(votes.values()):
            bucket[a] = b
            evidence[a] = f"neighbourhood: {n}/{sum(votes.values())} nearby direct-evidence functions are {b}"

    INIT_START = 0x012FC000  # compiler-generated static initializers (all libraries) start about here
    for a in by:
        if a not in bucket:
            if int(a, 16) >= INIT_START:
                bucket[a], evidence[a] = "static_init", "static initializer region (compiler-generated, all libraries)"
            else:
                bucket[a], evidence[a] = "game", "default (no library evidence)"

    out = os.path.join(FM, "functions_classified.csv")
    cols = list(funcs[0].keys()) + ["bucket", "evidence"]
    with open(out, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols)
        w.writeheader()
        for a in order:
            r = dict(by[a])
            r["bucket"], r["evidence"] = bucket[a], evidence[a]
            w.writerow(r)

    cnt = collections.Counter(bucket.values())
    how = collections.Counter()
    for a, b in bucket.items():
        e = evidence[a]
        kind = ("direct" if a in direct else "callers" if e.startswith("all ") else
                "region" if e.startswith(("address region", "neighbourhood")) else "default")
        how[(b, kind)] += 1
    size = collections.Counter()
    for a, b in bucket.items():
        size[b] += int(by[a]["size"] or 0)
    print("buckets:", dict(cnt))
    print("bytes:", dict(size))
    for k in sorted(how):
        print(" ", k, how[k])
    # library address extents (for the report)
    for b in LIBS:
        xs = sorted(int(a, 16) for a in bucket if bucket[a] == b and a in direct)
        if xs:
            print(f"  {b}: direct-evidence range {xs[0]:#x}-{xs[-1]:#x}")


if __name__ == "__main__":
    main()
