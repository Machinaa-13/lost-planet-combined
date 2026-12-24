"""PACK: everything one agent needs to rebuild one function, in one text: names, class, fields, calling convention,
decompiled code with today's names, disassembly, callers, callees, LP1 twin, what the notes say, and the lines to write.
It holds Capcom's code, so it is only ever written to work\\scratch\\bench\\pack\\."""
import collections, functools, json, os, re, struct, subprocess
import asm, check as C, tables as T

NOTES = os.path.join(T.ROOT, "notes")
ASK = os.path.join(T.ROOT, "work", "ghidra-sync", "ask.py")


@functools.lru_cache(None)
def refs():
    callers, callees = collections.defaultdict(list), collections.defaultdict(list)
    for r in T.rows("function-map/calls.csv"):
        try:
            a, b = int(r["caller"], 16), int(r["callee"], 16)
        except ValueError:
            continue                              # EXTERNAL:... = Windows
        callers[b].append(a); callees[a].append(b)
    return callers, callees


@functools.lru_cache(None)
def slots():
    out = collections.defaultdict(list)
    for r in T.rows("function-map/dti_vfuncs.csv"):
        out[int(r["target"], 16)].append((r["class"], int(r["slot"]), r["kind"]))
    return out


@functools.lru_cache(None)
def comments(game):
    return {int(r["address"], 16): r["text"] for r in T.rows(f"ghidra-sync/comments_{game.lower()}.csv") if r["type"] == "plate"}


@functools.lru_cache(None)
def labels():
    return {int(r["address"], 16): r["name"] for r in T.rows("ghidra-sync/merged_lp2.csv") if r["kind"] == "label"}


@functools.lru_cache(None)
def note_lines():
    out = []
    for d in ("engine", "."):
        p = os.path.join(NOTES, d)
        for fn in sorted(os.listdir(p)) if os.path.isdir(p) else []:
            if fn.endswith(".md"):
                with open(os.path.join(p, fn), encoding="utf-8", errors="replace") as f:
                    out += [(os.path.normpath(os.path.join(d, fn)), i, l.strip()) for i, l in enumerate(f, 1) if "0x00" in l.lower()]
    return out


def name(a, game="LP2"):
    ns, n = T.names(game).get(a, ("", "FUN_%08x" % a))
    return (ns + "::" if ns else "") + n


def today(text, game):
    """old default names in decompiled text -> the names of today"""
    return re.sub(r"\bFUN_([0-9a-f]{8})\b", lambda m: name(int(m.group(1), 16), game), text)


@functools.lru_cache(None)
def _saved(game):
    """fallback when the Ghidra server is down: the names swarm's export (address, name, text)"""
    p = os.path.join(T.ROOT, "work", "scratch", "names-swarm", f"code3_{game.lower()}.jsonl")
    out = {}
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            for l in f:
                out[int(l[2:12], 16)] = l
    return out


def decompiled(addresses, game="LP2"):
    out = {}
    try:
        r = subprocess.run(["python", ASK, game.lower(), "decompile", *["0x%08X" % a for a in addresses], "--json"], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
        if r.returncode == 0:
            js = json.loads(r.stdout)
            for x in js if isinstance(js, list) else js.get("functions") or js.get("results") or js.get("decompiled") or []:
                code = x.get("code") or x.get("decompiled") or x.get("decompiled_code") or ""
                m = re.search(r"([0-9a-fA-F]{8})", str(x.get("address") or x.get("entry") or x.get("entry_point") or ""))
                if code and m:
                    out[int(m.group(1), 16)] = code
    except (subprocess.TimeoutExpired, ValueError, OSError):
        pass
    src = "Ghidra server"
    for a in addresses:
        if a not in out and a in _saved(game):
            out[a] = json.loads(_saved(game)[a])[2]; src = "saved export of the names swarm (Ghidra server not reachable)"
    return {a: re.sub(r"\n\s*\n+", "\n", c.replace("\r", "")).strip() for a, c in out.items()}, src


def convention(rows, address):
    """what the machine code says about how it is called"""
    out, ret, first = [], None, {}
    written = set()
    for _, b, t in rows:
        op, _, rest = t.partition(" ")
        if op == "ret":
            ret = int(rest.rstrip("h") or "0", 16) if rest else 0
        regs = re.findall(r"\b(e[abcd]x|esi|edi)\b", rest)
        dest = rest.split(",")[0].strip()
        for r in regs:
            only_dest = dest == r and op in ("mov", "lea", "movzx", "movsx", "pop") and r not in rest.split(",", 1)[-1]
            zero = op in ("xor", "sub") and rest.replace(" ", "") == f"{r},{r}"
            if r not in written and r not in first and not only_dest and not zero and op != "push":
                first[r] = True
        if op not in ("cmp", "test", "push") and dest in ("eax", "ecx", "edx", "ebx", "esi", "edi"):
            written.add(dest)
        if op == "call":
            written |= {"eax", "ecx", "edx"}
    used = [r for r in ("ecx", "eax", "edx", "ebx", "esi", "edi") if r in first]
    out.append(f"removes {ret if ret is not None else '?'} bytes of arguments (ret n) = {ret // 4 if ret else 0} stack arguments" + ("" if ret else "; 0 also fits a cdecl function whose caller cleans up"))
    out.append("registers read before they are written: " + (", ".join(used) or "none") + ("  -> __thiscall (ecx = this)" if used == ["ecx"] else "  -> `this` unused or not a member" if not used else "  -> CHECK can't call ours if an argument comes in a register other than ecx" if set(used) - {"ecx"} else ""))
    n, use = C.return_use(address)
    out.append(f"what its {n} direct callers do with the result: " + (", ".join(f"{v} use {k}" for k, v in use.items() if v) or "nothing visible"))
    fl = sum(1 for _, _, t in rows if re.match(r"(add|sub|mul|div|sqrt|max|min)(ss|ps)\b", t)); db = sum(1 for _, _, t in rows if re.match(r"(add|sub|mul|div|sqrt|cvtss2)(sd|pd)?\b.*xmm", t) and "sd" in t.split(" ")[0]); fp = sum(1 for _, _, t in rows if re.match(r"f(add|sub|mul|div|sqrt|sin|cos|pat|chs|abs)", t))
    if fl or db or fp:
        out.append(f"float arithmetic: {fl} in float (SSE), {db} in double (SSE), {fp} on the old float unit (x87: keeps more digits)")
    return out


def pack(address, with_asm=None):
    fm = {int(r["address"], 16): r for r in T.rows("function-map/function_map.csv")}
    if address not in fm:
        raise SystemExit("0x%08x is not the start of a known LP2 function" % address)
    size, full = int(fm[address]["size"]), name(address)
    cls = full.split("::")[0] if "::" in full else ""
    callers, callees = refs()
    f = T.functions("LP2")[0].get(address)
    rows = asm.original(address, size)
    outl = [f"# 0x{address:08x} {full}   ({size} bytes, {len(rows)} instructions)", "Capcom's code: keep this file in work\\scratch\\, never in git, notes or messages.", ""]
    chain, c = [], cls
    while c and len(chain) < 12:
        chain.append(c); c = C._parents().get(c)
    outl += ["## What is known", f"system: {f.system if f else 'library code (' + fm[address]['bucket'] + ')'}; state: {f.state if f else 'library'}"]
    if len(chain) > 1:
        outl.append("class: " + " < ".join(chain))
    s = slots().get(address)
    if s:
        outl.append("virtual function: slot " + ", ".join(sorted({str(x[1]) for x in s})) + f" of {len(s)} classes: " + ", ".join(x[0] for x in s[:8]) + (" ..." if len(s) > 8 else ""))
    if address in comments("LP2"):
        outl.append("note: " + comments("LP2")[address])
    outl += ["", "## How it is called (from the machine code: trust this over the decompiler)"] + ["- " + x for x in convention(rows, address)]
    # fields and globals: only the offsets this function touches
    offs, globs = set(), set()
    for _, _, t in rows:
        for m in re.finditer(r"\[(e[abcdsi][xpi]|edi)[^\]]*?\+([0-9A-F]+)h?\]", t):
            if m.group(1) not in ("esp", "ebp"):
                offs.add(int(m.group(2), 16))
        for m in re.finditer(r"\b(0[0-9A-F]{7})h", t):
            globs.add(int(m.group(1), 16))
    fl = [(o, C.field(cls, o)) for o in sorted(offs)]
    outl += ["", f"## Fields at the offsets it touches (names as in {cls or 'its class'}; an offset may belong to another object)"]
    outl += ["  " + ", ".join(f"+0x{o:x} {n}" for o, n in fl if n) or "  none known", "  no name: " + (", ".join(f"+0x{o:x}" for o, n in fl if not n) or "-")]
    e = T.Exe()
    gl = []
    for g in sorted(globs):
        t = C._globals().get(g)
        if t:
            gl.append(f"  0x{g:08x} {t[0]} ({t[1]} *)")
        elif g in labels():
            gl.append(f"  0x{g:08x} {labels()[g]}")
        elif e.sections[1][1] <= g < e.sections[1][1] + e.sections[1][2]:
            raw = e.read(g, 8)
            gl.append(f"  0x{g:08x} constant: float {struct.unpack('<f', raw[:4])[0]:.9g}, double {struct.unpack('<d', raw)[0]:.12g}, int 0x{struct.unpack('<I', raw[:4])[0]:x}")
        elif g >= e.sections[2][1]:
            gl.append(f"  0x{g:08x} global without a name")
    if gl:
        outl += ["", "## Globals and constants"] + gl
    twin = f.twin if f else None
    code, src = decompiled([address] + [x for x in dict.fromkeys(callees.get(address, [])) if fm.get(x, {}).get("bucket") == "game" and int(fm[x]["size"]) <= 160][:6])
    outl += ["", f"## Decompiled ({src})", today(code.get(address, "not available"), "LP2")]
    if with_asm or (with_asm is None and size <= 2500):
        outl += ["", "## Disassembly"] + [f"{a:08x}  {today_asm(t)}" for a, _, t in rows]
    else:
        outl += ["", f"## Disassembly left out ({len(rows)} instructions): bench.py pack 0x{address:08x} --asm"]
    reg = C.registered()
    outl += ["", "## It calls"]
    for x, n in collections.Counter(callees.get(address, [])).most_common(60):
        r = fm.get(x)
        outl.append(f"  0x{x:08x} {name(x)}" + (f" x{n}" if n > 1 else "") + (f", {r['size']} bytes" if r else "") + (f", library ({r['bucket']})" if r and r["bucket"] != "game" else "") + (f", OURS: {reg[x][0]} in {os.path.basename(reg[x][1])}" if x in reg else "") + (f": {comments('LP2')[x][:220]}" if x in comments("LP2") else ""))
    if not callees.get(address):
        outl.append("  nothing directly")
    small = [x for x in code if x != address]
    if small:
        outl += ["", "## Its small helpers"]
        for x in small:
            outl += [f"// 0x{x:08x} {name(x)}", today(code[x], "LP2"), ""]
    cs = list(dict.fromkeys(callers.get(address, [])))
    outl += ["", f"## Called by ({len(cs)} functions, indirect calls not included)"] + [f"  0x{x:08x} {name(x)}" + (f": {comments('LP2')[x][:160]}" if x in comments("LP2") else "") for x in cs[:25]]
    if twin:
        c1, s1 = decompiled([twin], "LP1")
        outl += ["", f"## The same function in LP1: 0x{twin:08x} {name(twin, 'LP1')} ({s1})", today(c1.get(twin, "not available"), "LP1")]
    hits = [f"  {fn}:{i}: {l[:400]}" for fn, i, l in note_lines() if "%08x" % address in l.lower()]
    if hits:
        outl += ["", "## In our notes"] + hits[:20]
    n = next((int(t.split()[1].rstrip("h"), 16) for _, _, t in reversed(rows) if t.startswith("ret ") and len(t.split()) > 1), 0)
    this = "ecx" in " ".join(convention(rows, address)[1:2]).split("->")[0]
    outl += ["", "## What to write", "Structs: dll\\src\\game\\types.h (add fields only when offset and type are certain). Code: dll\\src\\game\\<system>.cpp. Register it:",
             f"  REBUILD_{'THISCALL' if this or n else 'CDECL'}(0x{address:08X}, \"{full}\", \"{cls or 'group'}\", YourFunction, " + ("<bytes of *this it touches>, {}, {}, " if this or n else "{}, ") + "<return type>" + ", <type>" * (n // 4) + ");",
             f"Then: python bench\\bench.py loop 0x{address:08x}"]
    text = "\n".join(outl) + "\n"
    d = os.path.join(T.SCRATCH, "pack"); os.makedirs(d, exist_ok=True)
    p = os.path.join(d, "%08x.txt" % address)
    with open(p, "w", encoding="utf-8", newline="\n") as g:
        g.write(text)
    return p, text


def today_asm(t):
    def sub(m):
        a = int(m.group(1), 16)
        g = C._globals().get(a)
        if g:
            return m.group(0) + "{" + g[0] + "}"
        n = T.names("LP2").get(a)
        return m.group(0) + ("{" + name(a) + "}" if n else "")
    return re.sub(r"\b(0[0-9A-F]{7})h?", sub, t)
