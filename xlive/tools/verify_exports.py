"""Checks build/xlive.dll against the dummy: same ordinals; forwarders point at xlive_dummy.#<same ordinal>;
each wrapper's stdcall stack size (from build/xlive.map's decorated names) equals the XDK size in gen_def.TABLE."""
import os, re, struct, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); PROJ = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import gen_def
def exports(path):
    d = open(path, "rb").read()
    e = struct.unpack_from("<I", d, 0x3C)[0]; n = struct.unpack_from("<H", d, e + 6)[0]
    osz = struct.unpack_from("<H", d, e + 20)[0]; opt = e + 24
    secs = [struct.unpack_from("<IIII", d, opt + osz + 40 * i + 8) for i in range(n)]
    def off(r):
        for vs, va, rs, ro in secs:
            if va <= r < va + max(vs, rs): return ro + r - va
    er, esz = struct.unpack_from("<II", d, opt + 96)
    o = off(er); base, nfun, nnames, afun, anames, aords = struct.unpack_from("<IIIIII", d, o + 16)
    out = {}
    for i in range(nfun):
        r = struct.unpack_from("<I", d, off(afun) + 4 * i)[0]
        if r:
            fwd = d[off(r):d.index(b"\0", off(r))].decode() if er <= r < er + esz else None
            out[base + i] = (r, fwd)
    return out
ours = exports(os.path.join(PROJ, "build", "xlive.dll"))
game = os.path.join(gen_def.GAME, "xlive_dummy.dll")
dummy = exports(game if os.path.exists(game) else os.path.join(gen_def.GAME, "xlive.dll"))
bad = 0
if set(ours) != set(dummy):
    print("ordinal sets differ: only ours %s, only dummy %s" % (sorted(set(ours) - set(dummy)), sorted(set(dummy) - set(ours)))); bad += 1
for o, (r, fwd) in sorted(ours.items()):
    if o in gen_def.WRAP:
        if fwd: print("%d should be ours but forwards to %s" % (o, fwd)); bad += 1
    elif fwd:   # Kit 2026-12-04: forwarded ordinals are thunks inside our DLL now (it loads without the dummy)
        print("%d is a loader forwarder to %s (expected a thunk)" % (o, fwd)); bad += 1
mp = open(os.path.join(PROJ, "build", "xlive.map")).read() if os.path.exists(os.path.join(PROJ, "build", "xlive.map")) else ""
sizes = {m.group(1): int(m.group(2)) for m in re.finditer(r"_lpc_(\w+)@(\d+)", mp)}
for o in sorted(gen_def.WRAP):
    name, nb = gen_def.TABLE[o]
    if name not in sizes: print("%d %s: no decorated symbol in map" % (o, name)); bad += 1
    elif sizes[name] != nb: print("%d %s: wrapper pops %d, XDK %d" % (o, name, sizes[name], nb)); bad += 1
print("OK: %d ordinals, %d ours with matching stack sizes, %d forwarded" % (len(ours), len(gen_def.WRAP), len(ours) - len(gen_def.WRAP)) if not bad else "%d problems" % bad)
sys.exit(1 if bad else 0)
