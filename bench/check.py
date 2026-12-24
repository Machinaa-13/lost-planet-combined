"""CHECK: does our C++ function do what the game's function does? Both run natively in a 32-bit process of our own
(host\\, bench_host.exe) on the same inputs; result, every changed byte of memory and every call through a pointer are
compared. No game is started and nobody plays.

Verdicts
  PASS     no difference, and every branch of the game's function ran at least once in a compared case
  PARTIAL  no difference so far, but some branches never ran (they are listed): NOT a pass
  NEAR     only float digits differ (a few units in the last place): decide yourself, then --ulp N
  FAIL     behaves differently: the smallest failing case is shown
  CANNOT   could not be tested at all, with the reason: NOT a pass
"""
import csv, datetime, functools, glob, hashlib, json, os, re, subprocess, time
import tables as T

HOST_SRC = os.path.join(T.HERE, "host")
GAME_SRC = os.path.join(T.WORK, "dll", "src", "game")
REG = re.compile(r"REBUILD_(THISCALL|CDECL)\(\s*(0x[0-9A-Fa-f]+)\s*,\s*\"([^\"]+)\"")
LIMIT_MS = 180000         # per function; the number of cases decides, not the clock, so a busy PC gives the same verdict
FIELDS = ["address", "name", "verdict", "why", "cases", "branches", "branches_seen", "nan_differences", "ulp",
          "recorded_cases", "ms", "source", "source_hash", "date"]


class BuildError(Exception):
    pass


def _build(what, out, files=()):
    os.makedirs(out, exist_ok=True)
    cmd = 'cmd /d /c ""%s" %s"' % (os.path.join(HOST_SRC, "build.bat"),
                                   " ".join('"%s"' % (os.path.normpath(a) if i else a) for i, a in enumerate([what, out, *files])))
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if r.returncode:
        text = "\n".join(l for l in (r.stdout + r.stderr).splitlines() if "error" in l.lower())
        raise BuildError(text or (r.stdout + r.stderr)[-3000:])


def stamp(files):
    h = hashlib.sha1()
    for f in sorted(files):
        with open(f, "rb") as g:
            h.update(os.path.basename(f).encode() + g.read().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:12]


def _cached(what, out, product, deps, files=()):
    st, mark = stamp(deps), os.path.join(out, what + ".stamp")
    if os.path.exists(product) and os.path.exists(mark):
        with open(mark) as f:
            if f.read() == st:
                return product
        os.remove(mark)
    _build(what, out, files)
    with open(mark, "w") as f:
        f.write(st)
    return product


def out_dir(*parts):
    return os.path.join(T.SCRATCH, os.path.basename(T.WORK), *parts)     # every checkout has its own build folder


def host():
    deps = [os.path.join(HOST_SRC, f) for f in ("main.cpp", "machine.cpp", "machine.h", "build.bat")]
    return _cached("host", out_dir("host"), out_dir("host", "bench_host.exe"), deps)


def sources():
    return sorted(glob.glob(os.path.join(GAME_SRC, "*.cpp")))


def ours(files=None, out=None):
    """DLL with the registered functions of the given sources (default: dll\\src\\game\\*.cpp)"""
    files, out = files or sources(), out or out_dir("ours")
    deps = list(files) + glob.glob(os.path.join(GAME_SRC, "*.h")) + [os.path.join(T.WORK, "dll", "src", "rebuild", "rebuild.h")] + \
        [os.path.join(HOST_SRC, f) for f in ("bench_reg.h", "bench_reg.cpp", "bench_end.cpp", "build.bat")]
    return _cached("ours", out, os.path.join(out, "ours.dll"), deps, files)


def registered(files=None):
    """{address: (name, source file)} of the REBUILD_ lines"""
    out = {}
    for f in files or sources():
        with open(f, encoding="utf-8") as g:
            for m in REG.finditer(g.read()):
                out[int(m.group(2), 16)] = (m.group(3), f)
    return out


@functools.lru_cache(None)
def sizes():
    return {int(r["address"], 16): int(r["size"]) for r in T.rows("function-map/function_map.csv")}


def _dead(address, mode, why):
    return dict(address="0x%08x" % address, mode=mode, verdict="CANNOT", why=why, cases=0, invalid=0, unstable=0, mismatches=0, near=0, ulp=0,
                exotic_cases=0, exotic_diffs=0, outcomes=0, outcomes_seen=0, ours_outcomes=0, ours_seen=0, results=0, ms=0, instructions=0, x87=0,
                hidden="", answered_calls=0, recorded=0, borders=0, planned=0, tried=0, missing=[], ours_missing=[], diff=[], inputs=[], exotic_diff=[], exotic_inputs=[], reasons={})


def run(jobs, dll=None, state=None):
    """jobs: [(address, mode, cases, seed, ulp, [recorded (ecx, args)])] -> {address: result}; a crash of the host costs one function"""
    exe, res, left = host(), {}, list(jobs)
    os.makedirs(out_dir("jobs"), exist_ok=True)
    while left:
        path = out_dir("jobs", "job_%d_%d.txt" % (os.getpid(), time.time_ns()))
        with open(path, "w") as f:
            if dll:
                f.write("ours %s\n" % dll)
            for a, mode, cases, seed, ulp, recs in left:
                for ecx, args in recs or ():
                    f.write("rec %x %s\n" % (ecx, " ".join("%x" % x for x in (list(args) + [0] * 8)[:8])))
                f.write("fn 0x%08x %d %s %d %d %d %d\n" % (a, sizes()[a], mode, cases, LIMIT_MS, seed, ulp))
        try:
            r = subprocess.run([exe, "--launch", T.EXE["LP2"], state or "-", path], capture_output=True, text=True, errors="replace",
                               timeout=len(left) * LIMIT_MS / 1000 + 60)
            text, err = r.stdout, r.stderr
        except subprocess.TimeoutExpired as e:
            text, err = (e.stdout or b"").decode(errors="replace"), "it took too long"
        os.remove(path)
        n, fatal = 0, ""
        for line in text.splitlines():
            try:
                j = json.loads(line)
            except ValueError:
                continue
            if "fatal" in j:
                fatal = j["fatal"]
            else:
                res[int(j["address"], 16)] = j; n += 1
        if n < len(left) and "itself crashed" not in fatal and "took too long" not in err:
            raise SystemExit("bench_host stopped: " + (fatal or err[-500:] or "no answer, exit code 0x%x" % (r.returncode & 0xFFFFFFFF)))
        left = left[n:]
        if left:                                 # it stopped at this one: say so and go on with the next
            res[left[0][0]] = _dead(left[0][0], left[0][1], "the test process stopped: " + (fatal or err))
            left = left[1:]
    return res


# ---------------------------------------------------------------- what callers do with the result (the declared type is only a claim)
@functools.lru_cache(None)
def calls():
    """every E8 call in .text: (exe, .text address, offsets, targets)"""
    import numpy as np
    e = T.Exe()
    _, va, _, ro, rs, _ = e.sections[0]
    raw = np.frombuffer(e.raw, dtype=np.uint8, count=rs, offset=ro)
    at = np.nonzero(raw[:-8] == 0xE8)[0]
    rel = sum(raw[at + 1 + k].astype(np.int64) << (8 * k) for k in range(4))
    rel = np.where(rel >= 1 << 31, rel - (1 << 32), rel)
    return e, va, at, at + va + 5 + rel


def return_use(address):
    """-> (direct call sites, {'eax': n, 'al': n, 'float': n}) from the instruction right after each call"""
    e, va, at, target = calls()
    use = {"eax": 0, "al": 0, "float": 0}
    sites = at[target == address]
    for s in sites:
        b = e.read(int(s) + va + 5, 12)
        if b[:2] == b"\x83\xc4":
            b = b[3:]
        op, m = b[0], b[1]
        if b[:2] == b"\x85\xc0" or (op == 0x83 and m == 0xF8) or (op == 0x8B and m >= 0xC0 and m & 7 == 0) or (op == 0x89 and m < 0xC0 and m >> 3 & 7 == 0) or op == 0xA3:
            use["eax"] += 1
        elif b[:2] == b"\x84\xc0" or op == 0x3C or (op == 0x88 and m >> 3 & 7 == 0) or b[:3] in (b"\x0f\xb6\xc0", b"\x0f\xbe\xc0") or (op == 0x8A and m >= 0xC0 and m & 7 == 0):
            use["al"] += 1
        elif (op == 0xD9 and m >> 3 & 7 in (2, 3) and m < 0xC0) or op in (0xD8, 0xDE) or (op == 0xDD and m >> 3 & 7 == 3 and m < 0xC0):
            use["float"] += 1
    return len(sites), use


def signature_doubt(address, ret):
    n, use = return_use(address)
    if ret == "v" and sum(use.values()):
        k = max(use, key=use.get)
        return f"signature: declared void, but {use[k]} of {n} callers use a result ({k})"
    if ret == "b" and use["eax"] > use["al"] and use["eax"] > 1:
        return f"signature: declared 1 byte, but {use['eax']} of {n} callers use all of eax"
    if ret in "bd" and use["float"] and not use["eax"] and not use["al"]:
        return f"signature: declared an integer, but {use['float']} of {n} callers take a float"
    return ""


_RET = {"void": "v", "bool": "b", "uint8_t": "b", "int8_t": "b", "char": "b", "uint16_t": "w", "int16_t": "w", "float": "f", "double": "f"}


def declared_ret(files=None):
    out = {}
    for f in files or sources():
        with open(f, encoding="utf-8") as g:
            text = g.read()
        for m in re.finditer(r"REBUILD_(THISCALL|CDECL)\((.*?)\);", text, re.S):
            depth, parts, cur = 0, [], ""
            for ch in m.group(2):
                depth += (ch in "({<") - (ch in ")}>")
                if ch == "," and not depth:
                    parts.append(cur.strip()); cur = ""
                else:
                    cur += ch
            parts.append(cur.strip())
            i = 7 if m.group(1) == "THISCALL" else 5
            if len(parts) > i:
                out[int(parts[0], 16)] = _RET.get(parts[i], "d")
    return out


# ---------------------------------------------------------------- field names instead of offsets
@functools.lru_cache(None)
def _fields():
    out = {}
    for r in T.rows("structure/class_fields.csv"):
        if r["offset"] and r["kind"] != "meta":
            try:
                out.setdefault(r["class"], {}).setdefault(int(r["offset"], 0), r["c_name"] or r["name"])
            except ValueError:
                pass
    return out


@functools.lru_cache(None)
def _parents():
    return {r["class"]: r["parent"] for r in T.rows("structure/class_layouts.csv")}


def field(cls, off):
    for _ in range(20):
        if not cls:
            break
        if off in _fields().get(cls, {}):
            return _fields()[cls][off]
        cls = _parents().get(cls)
    return ""


@functools.lru_cache(None)
def _globals():
    return {int(r["global"], 16): (r["name"], r["type"].replace("*", "").strip()) for r in T.rows("structure/singletons.csv")}


def pretty(text, cls):
    def this(m):
        n = field(cls, int(m.group(1), 16))
        return m.group(0) + (f" {n}" if n else "")

    def glob_(m):
        g = _globals().get(int(m.group(1), 16))
        if not g:
            return m.group(0)
        n = field(g[1], int(m.group(2), 16))
        return f"{g[0]}+0x{m.group(2)}" + (f" {n}" if n else "")
    text = re.sub(r"(0x0[0-9a-f]{7})\+0x([0-9a-f]+)", glob_, text)
    text = re.sub(r"^(0x0[0-9a-f]{7})\b", lambda m: _globals().get(int(m.group(1), 16), (m.group(1),))[0], text)
    return re.sub(r"\bthis\+0x([0-9a-f]+)", this, text)


def report(j, name, verbose=True):
    cls = name.split("::")[0]
    L = [f"{j['verdict']:8} {j['address']} {name}" + (f": {j['why']}" if j["why"] else "")]
    L.append(f"         {j['cases']} cases compared ({j['recorded']} recorded calls to start from), {j['outcomes_seen']} of {j['outcomes']} branch outcomes ran, "
             f"{j['invalid']} inputs dropped because the game's own function can't take them, {j['ms'] / 1000:.1f} s")
    if j["verdict"] in ("FAIL", "NEAR") and j["diff"]:
        L.append(f"  Differs in {j['mismatches']} cases. The simplest one:")
        L += ["    " + pretty(d, cls) for d in j["diff"][:12]]
        L.append("  Its inputs (what was read, in order):")
        L += ["    " + pretty(d, cls) for d in j["inputs"][:40]]
    if verbose and j["exotic_diffs"]:
        L.append(f"  Note: {j['exotic_diffs']} of {j['exotic_cases']} cases with a NaN or infinite input differ (not counted). First: " + "; ".join(pretty(d, cls) for d in j["exotic_diff"][:2]))
    if j["missing"] and j["verdict"] != "FAIL":
        L.append("  Branches that never ran (address -> where to), with the reason if one is known:")
        L += [f"    {a} -> {'taken' if b == '0x00000001' else 'not taken' if b == '0x00000000' else b}  {w}" for a, b, w in j["missing"][:12]]
    if verbose and j["ours_missing"] and j["verdict"] == "PASS":
        L.append(f"  Note: {len(j['ours_missing'])} of {j['ours_outcomes']} branch outcomes in OUR code never ran. Look whether ours does something extra.")
    if verbose and j["verdict"] in ("CANNOT", "PARTIAL") and j["reasons"]:
        L.append("  Why inputs were dropped: " + "; ".join(f"{k} ({v}x)" for k, v in sorted(j["reasons"].items(), key=lambda x: -x[1])[:5]))
    return "\n".join(L)


def check(addresses, cases=60000, seed=1, ulp=0, dll=None, files=None, state=None, recs=None):
    """-> {address: result}, with the signature test on top"""
    res = run([(a, "check", cases, seed, ulp, (recs or {}).get(a)) for a in addresses], dll or ours(files), state)
    rets = declared_ret(files)
    for a in addresses:
        doubt = signature_doubt(a, rets.get(a, "d"))
        if doubt and res[a]["verdict"] in ("PASS", "PARTIAL", "NEAR"):
            res[a]["verdict"], res[a]["why"] = "FAIL", doubt
    return res


def save(res, reg):
    keep = {r["address"]: r for r in T.rows(T.RESULTS)}
    for a, j in res.items():
        name, src = reg[a]
        keep["0x%08x" % a] = dict(address="0x%08x" % a, name=name, verdict=j["verdict"], why=j["why"][:160], cases=j["cases"], branches=j["outcomes"],
                                  branches_seen=j["outcomes_seen"], nan_differences=j["exotic_diffs"], ulp=j["ulp"] if j["near"] else 0, recorded_cases=j["recorded"],
                                  ms=j["ms"], source=os.path.relpath(src, T.WORK).replace("\\", "/"), source_hash=stamp([src]), date=datetime.date.today().isoformat())
    with open(T.RESULTS + ".tmp", "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, FIELDS, lineterminator="\n"); w.writeheader()
        w.writerows(keep[k] for k in sorted(keep))
    os.replace(T.RESULTS + ".tmp", T.RESULTS)
