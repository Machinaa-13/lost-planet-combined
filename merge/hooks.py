"""Every hook and patch target in work\\dll\\src, and the conflicts between them (Merge, 2026-11-06).

  python work\\merge\\hooks.py                  whole tree (working copy, incl. untracked files)
  python work\\merge\\hooks.py --diff           only what the uncommitted changes add, against HEAD
  python work\\merge\\hooks.py --repo <wt>      another checkout (a merge worktree); --diff works there too
  options: --json out.json  --csv out.csv  --all (print every site, not only the flagged ones)  --head (scan HEAD)

What it finds (notes\\merge.md has the details):
  hook     HookCode(target, ...)            MinHook inline hook (host, or module slot in the split build)
  rebuild  REBUILD_THISCALL/CDECL(addr...)  a swap-in function; hooked when [Rebuild] switches it on or Verify=1
  iat      HookIat(exe, dll, func, ...)     import-table patch (chains, not a conflict by itself)
  patch    VirtualProtect + write           byte patch (PatchImm-style helpers, site tables, data constants)
  vtable   vt[slot] = ...                   vtable slot replacement
  watch    MH_CreateHook in door\\watch.cpp  runtime (door watch); not checked

Flags:
  CONFLICT dup-hook          same address hooked at two sites (MinHook: one hook per function; the second fails,
                             or in the split build's module the later one silently replaces the first)
  CONFLICT hook-vs-rebuild   a hook on a function that has a REBUILD_* swap-in, or tracker.csv status rebuilt/verified
  CONFLICT patch-in-prologue a byte patch inside the first 5 bytes of a hooked function (MinHook's jump)
  CONFLICT patch-overlap     two byte patches from different places on the same bytes
  CONFLICT vtable-dup        the same vtable slot replaced in two places
  WARN     not-func-start    hook target isn't a function start in the function map
  WARN     planned-rebuild   hook on a function tracker.csv lists as todo for a rebuild
  WARN     label-mismatch    the hook's description names a different address than its target
  WARN     hooks-csv-file    rebuild\\hooks.csv says another file owns this hook
  WARN     undocumented      (--diff only) a new game hook that isn't in rebuild\\hooks.csv / tracker.csv's hook column
Exit code: 0 no CONFLICT, 1 at least one CONFLICT (in --diff: one that the uncommitted changes add).
"""
import argparse
import json
import os
import re
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

SRC = "dll/src"
CODE_LO, CODE_HI = 0x00401000, 0x01800000      # LP2DX11.exe code + rdata range (wide)


# ---------------------------------------------------------------- tiny C++ helpers
def strip_comments_keep_layout(t):
    """Comments and string contents blanked (same length, newlines kept) so offsets stay valid."""
    out = []
    i, n = 0, len(t)
    while i < n:
        c = t[i]
        if c == "/" and i + 1 < n and t[i + 1] == "/":
            j = t.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and i + 1 < n and t[i + 1] == "*":
            j = t.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", t[i:j]))
            i = j
        elif c == '"' and i > 0 and t[i - 1] == "R" and "(" in t[i + 1:i + 18]:
            # lead 2026-12-02: raw string R"delim( ... )delim" (Cine9's HLSL in lp1_demopost.cpp): blank it, keep its
            # newlines (before, it was read as ordinary strings and the line count drifted -> IndexError in cond_of)
            k = t.index("(", i + 1)
            end = t.find(")" + t[i + 1:k] + '"', k)
            j = n if end < 0 else end + (k - i) + 1
            out.append('"' + re.sub(r"[^\n]", " ", t[i + 1:j - 1]) + ('"' if j - i >= 2 else ""))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and t[j] != c:
                j += 2 if t[j] == "\\" else 1
            j = min(j + 1, n)
            # newlines kept (an unterminated literal must not eat the line structure)
            out.append(c + re.sub(r"[^\n]", " ", t[i + 1:j - 1]) + (c if j - i >= 2 else ""))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def split_args(code, raw, open_pos):
    """Arguments of the call whose '(' is at open_pos: [(start, end)] in code (comment/string-blanked) coords."""
    depth, i, start, args = 0, open_pos, open_pos + 1, []
    while i < len(code):
        c = code[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth == 0:
                args.append((start, i))
                return args, i
        elif c == "," and depth == 1:
            args.append((start, i))
            start = i + 1
        i += 1
    return args, len(code) - 1


def strings_of(raw_piece):
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', raw_piece))


def line_of(t, pos):
    return t.count("\n", 0, pos) + 1


def strip_casts(e):
    e = e.strip()
    while True:
        m = re.match(r"^\(\s*(?:const\s+)?[A-Za-z_][\w:]*\s*\**\s*\)\s*(.*)$", e, re.S)
        if m:
            e = m.group(1).strip()
            continue
        m = re.match(r"^reinterpret_cast<[^>]*>\((.*)\)$", e, re.S)
        if m:
            e = m.group(1).strip()
            continue
        if e.startswith("(") and e.endswith(")"):
            depth = 0
            ok = True
            for k, c in enumerate(e):
                depth += c == "("
                depth -= c == ")"
                if depth == 0 and k < len(e) - 1:
                    ok = False
                    break
            if ok:
                e = e[1:-1].strip()
                continue
        return e


# ---------------------------------------------------------------- scanning
class Site(dict):
    pass


def build_module_set(files):
    """Which sources go into lpc_game.dll in the split build (from build.bat's MODSRC line)."""
    bat = files.get("dll/build.bat", b"").decode("utf-8", "replace")
    m = re.search(r"^set MODSRC=(.*)$", bat, re.M)
    globs = (m.group(1).split() if m else ["src\\rebuild\\*.cpp", "src\\game\\*.cpp", "src\\feel\\*.cpp", "src\\dev.cpp",
                                          "src\\party.cpp"])
    rx = []
    for g in globs:
        g = "dll/" + g.replace("\\", "/")
        rx.append(re.compile("^" + re.escape(g).replace(r"\*", "[^/]*") + "$", re.I))
    return lambda p: any(r.match(p) for r in rx)


def collect_constants(files):
    glob_c, per_file = {}, defaultdict(dict)
    rx = re.compile(r"\b(k[A-Z]\w*|g_k\w*)\s*=\s*(0x[0-9A-Fa-f]+)")
    rxd = re.compile(r"#define\s+(k[A-Z]\w*)\s+\(?(0x[0-9A-Fa-f]+)")
    for p, b in files.items():
        if not p.endswith((".cpp", ".h")):
            continue
        t = b.decode("utf-8", "replace")
        for line in t.splitlines():
            if not re.search(r"\b(constexpr|const|static|#define|enum)\b", line):
                continue
            for m in list(rx.finditer(line)) + list(rxd.finditer(line)):
                v = int(m.group(2), 16)
                per_file[p][m.group(1)] = v
                glob_c.setdefault(m.group(1), v)
    return glob_c, per_file


def pp_conditions(lines):
    """The #if / #ifdef condition stack in force at each line ('' outside any)."""
    stack, out = [], []
    for l in lines:
        m = re.match(r"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b\s*(.*)", l)
        if m:
            d, c = m.group(1), re.sub(r"//.*$", "", m.group(2)).strip()
            if d == "ifdef":
                stack.append(c)
            elif d == "ifndef":
                stack.append("!" + c)
            elif d == "if":
                stack.append(c)
            elif d in ("elif", "else") and stack:
                stack[-1] = "not(%s)%s" % (stack[-1], (" && " + c) if c else "")
            elif d == "endif" and stack:
                stack.pop()
        out.append(" && ".join(stack))
    return out


TEST_ONLY_PP = re.compile(r"LPC_BAD_MODULE")   # the deliberately faulting module (rollback test): never shipped


def owner_for(lines, lineno, path, names, call_text=""):
    """(owner, how): the mark on the call itself, else a marked comment / block opener just above it in the same
    block, else the file's header mark, else the brief's file owner."""
    m = ml.marks_in(call_text, names) or ml.marks_in(lines[lineno - 1], names)
    if m:
        return m[-1], "line"
    k = lineno - 2
    steps = 0
    while k >= 0 and steps < 40:
        s = lines[k].strip()
        if s.startswith("//"):
            m = ml.marks_in(s, names)
            if m:
                return m[-1], "comment above"
        elif s.endswith("{") or re.search(r"\{\s*//", s):
            m = ml.marks_in(s, names)
            if m:
                return m[-1], "block"
            if re.match(r"^[A-Za-z_].*\)\s*(const\s*)?\{", lines[k]):  # function header at column 0: stop
                break
        elif lines[k].startswith("}"):
            break
        k -= 1
        steps += 1
    head = []
    for l in lines[:60]:  # the file's leading comment block only
        if l.strip().startswith(("//", "/*", "*", "#!", '"""')) or not l.strip():
            head.append(l)
        else:
            break
    m = ml.marks_in("\n".join(head), names, short=False)
    if m:
        return m[0], "file header"
    o = ml.file_owner_from_brief(path)
    if o:
        return o, "brief table"
    return "?", ""


def cond_of(lines, lineno, clines, depth_start):
    """The install condition of a hook call: 'if (...)' on its line, a braceless 'if (...)' just above, and every
    enclosing if / else block up to the function. '' = always installed (when the function runs)."""
    conds = []

    def raw_code(k):  # the line's code with its strings, without the comment
        return lines[k][:len(clines[k].rstrip())].strip()

    s = raw_code(lineno - 1)
    m = re.match(r"^(?:\}\s*)?(?:else\s+)?if\s*\(", s)
    if m and "HookCode" in s:
        depth, i = 0, m.end() - 1
        while i < len(s):
            depth += s[i] == "("
            depth -= s[i] == ")"
            if depth == 0:
                break
            i += 1
        if s.find("HookCode") > i:  # HookCode after the condition: a conditional install
            conds.append(s[:i + 1])
        # else: if (!HookCode(...)) tests the result; the hook itself is always installed
    else:
        k = lineno - 2
        while k >= 0 and not clines[k].strip():
            k -= 1
        if k >= 0 and re.match(r"^(?:\}\s*)?(?:else\s+)?if\s*\(.*\)$", clines[k].strip()):
            conds.append(raw_code(k))
    level = depth_start[lineno - 1]
    for k in range(lineno - 2, -1, -1):
        if level <= 0:
            break
        if depth_start[k] < level and depth_start[k + 1] >= level:  # line k opened the block we're in
            t = raw_code(k)
            if re.match(r"^[A-Za-z_][^;]*\)\s*(const\s*)?\{\s*$", clines[k]) and not re.match(r"^\s", clines[k]):
                break  # the function itself
            if re.match(r"^(?:\}\s*)?(?:else\s+)?if\s*\(", t):
                conds.append(t.rstrip("{ ").strip())
            elif re.match(r"^(?:\}\s*)?else\b", t):
                conds.append("else (of the if above)")
            level = depth_start[k]
    return " && ".join(c[:100] for c in conds)


def brace_depths(clines):
    out, d = [], 0
    for l in clines:
        out.append(d)
        d += l.count("{") - l.count("}")
    out.append(d)
    return out


def scan(files, fmap=None):
    names = ml.mark_names()  # display only (Branch 2026-11-08)
    in_module = build_module_set(files)
    glob_c, per_file = collect_constants(files)
    sites = []
    for p in sorted(files):
        if not p.startswith(SRC + "/") or not p.endswith((".cpp", ".h")):
            continue
        raw = files[p].decode("utf-8", "replace").replace("\r\n", "\n")
        code = strip_comments_keep_layout(raw)
        lines = raw.split("\n")
        clines = code.split("\n")
        depths = brace_depths(clines)
        consts = dict(glob_c)
        consts.update(per_file.get(p, {}))
        side = "module" if in_module(p) else "host"
        if p.endswith("feel/feel.cpp"):
            side = "both"

        def resolve(expr):
            e = strip_casts(expr)
            if re.fullmatch(r"0x[0-9A-Fa-f]+", e):
                return int(e, 16), None
            if re.fullmatch(r"[A-Za-z_]\w*", e) and e in consts:
                return consts[e], None
            m = re.fullmatch(r"\(?\s*(0x[0-9A-Fa-f]+|k\w+)\s*\+\s*(0x[0-9A-Fa-f]+|\d+)\s*\)?", e)
            if m:
                b = int(m.group(1), 16) if m.group(1).startswith("0x") else consts.get(m.group(1))
                if b is not None:
                    return b + int(m.group(2), 0), None
            m = re.search(r'GetProcAddress\s*\([^,]+,\s*"(\w+)"', e)
            if m:
                return None, "api:" + m.group(1)
            return None, "dyn:" + re.sub(r"\s+", " ", e)

        pp_at = pp_conditions(lines)

        def add(kind, addr, key, lineno, detour="", what="", call="", extra=None):
            o, how = owner_for(lines, lineno, p, names, call)
            extra = dict(extra or {})
            extra["pp"] = pp_at[lineno - 1] if lineno - 1 < len(pp_at) else ""
            s = Site(kind=kind, address=addr, key=key or ("0x%08X" % addr if addr is not None else "?"), file=p,
                     line=lineno, detour=detour, what=what, owner=o, owner_how=how, side=side,
                     cond=cond_of(lines, lineno, clines, depths) if kind == "hook" else "")
            if extra:
                s.update(extra)
            sites.append(s)

        # HookCode / HostHookSlot calls
        for m in re.finditer(r"\b(HookCode|HostHookSlot|MH_CreateHook)\s*\(", code):
            fn = m.group(1)
            pre = code[max(0, m.start() - 40):m.start()]
            if re.search(r"(bool|MH_STATUS|void|static)\s*$", pre) or re.search(r"\bbool\s+\w*\s*$", pre):
                continue  # a declaration / definition
            args, end = split_args(code, raw, m.end() - 1)
            if len(args) < 2:
                continue
            a0 = raw[args[0][0]:args[0][1]]
            if re.match(r"\s*(void\s*\*|LPVOID)\s+\w+\s*$", a0):
                continue  # definition parameter list
            ln = line_of(raw, m.start())
            call = raw[m.start():end + 1]
            what = strings_of(raw[args[3][0]:args[3][1]]) if len(args) >= 4 else ""
            detour = strip_casts(raw[args[1][0]:args[1][1]])
            if p.endswith("door/watch.cpp") and fn == "MH_CreateHook":
                add("watch", None, "runtime:door watch", ln, detour, "door watch (runtime, any address)", call)
                continue
            if p.endswith(("module/modhost.cpp", "hooks.cpp")) and fn == "MH_CreateHook":
                continue  # the helpers themselves
            addr, key = resolve(a0)
            if key and key.startswith("dyn:") and ("i->address" in key or p.endswith("module/modhost.cpp")):
                continue  # rebuild registry loop / helper forwarding: covered by the REBUILD_* entries
            if key and key.startswith("dyn:") and what:
                key = "dyn:" + re.split(r"\s+\(|\s+0x", what)[0].strip()
            add("hook", addr, key, ln, detour, what, call)
        # REBUILD_* registrations
        for m in re.finditer(r"\bREBUILD_(THISCALL|CDECL|FASTCALL|STDCALL)\s*\(", code):
            pre = code[max(0, m.start() - 10):m.start()]
            if "define" in code[max(0, m.start() - 12):m.start()]:
                continue
            args, end = split_args(code, raw, m.end() - 1)
            if len(args) < 2:
                continue
            addr, key = resolve(raw[args[0][0]:args[0][1]])
            if addr is None:
                continue
            nm = strings_of(raw[args[1][0]:args[1][1]])
            add("rebuild", addr, None, line_of(raw, m.start()), nm, "rebuild " + nm, raw[m.start():end + 1])
        # IAT
        for m in re.finditer(r"\bHookIat\s*\(", code):
            args, end = split_args(code, raw, m.end() - 1)
            if len(args) < 4:
                continue
            dll = strings_of(raw[args[1][0]:args[1][1]])
            func = strings_of(raw[args[2][0]:args[2][1]])
            if not dll:
                continue
            add("iat", None, "iat:%s!%s" % (dll.lower(), func), line_of(raw, m.start()),
                strip_casts(raw[args[3][0]:args[3][1]]), "%s!%s" % (dll, func), raw[m.start():end + 1])
        # byte patches and vtable writes: functions that call VirtualProtect
        scan_patches(p, raw, code, lines, consts, add)
    return sites


def func_bodies(code):
    """[(name, start, end)] of top-level function bodies (brace matching on comment-blanked code)."""
    out = []
    for m in re.finditer(r"(?m)^[A-Za-z_][^;{}\n]*?\b(\w+)\s*\([^;{}]*\)\s*(?:const\s*)?\{", code):
        depth, i = 0, m.end() - 1
        while i < len(code):
            if code[i] == "{":
                depth += 1
            elif code[i] == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        out.append((m.group(1), m.start(), i))
    return out


def scan_patches(p, raw, code, lines, consts, add):
    if "VirtualProtect" not in code:
        return
    bodies = func_bodies(code)
    for name, s, e in bodies:
        body = code[s:e]
        if "VirtualProtect" not in body:
            continue
        if p.endswith("hooks.cpp"):
            continue  # HookIat itself
        ln = line_of(raw, s)
        found = False
        # (a) a helper whose first parameter is the address: every call with a literal / constant first argument
        hdr = re.match(r"[^(]*\(\s*([^,)]*)", code[s:e])
        first_param = hdr.group(1) if hdr else ""
        if re.search(r"\b(uintptr_t|DWORD|void\s*\*|BYTE\s*\*|uint8_t\s*\*)\s*\w+$", first_param.strip()):
            for m in re.finditer(r"\b%s\s*\(" % re.escape(name), code):
                if s <= m.start() < s + len(name) + 200:
                    continue
                args, end = split_args(code, raw, m.end() - 1)
                if not args:
                    continue
                e0 = strip_casts(raw[args[0][0]:args[0][1]])
                v = int(e0, 16) if re.fullmatch(r"0x[0-9A-Fa-f]+", e0) else consts.get(e0)
                if v is None:
                    continue
                what = strings_of(raw[args[-1][0]:args[-1][1]])
                add("patch", v, None, line_of(raw, m.start()), name, "%s: %s" % (name, what), raw[m.start():end + 1],
                    {"size": 4})
                found = True
        # (b) a site table used in the function: static const X kSites[] = {{0x..., "..."}, ...}
        for tm in re.finditer(r"\b(k\w*Sites?|k\w*Patch\w*)\b", body):
            tname = tm.group(1)
            dm = re.search(r"\b%s\s*\[\s*\]\s*=\s*\{" % re.escape(tname), code)
            if not dm:
                continue
            args, end = split_args(code, raw, dm.end() - 1)
            for a in args:
                piece = raw[a[0]:a[1]]
                hm = re.search(r"0x[0-9A-Fa-f]{6,8}", piece)
                if hm:
                    add("patch", int(hm.group(0), 16), None, line_of(raw, a[0] + piece.find(hm.group(0))), name,
                        "%s site: %s" % (tname, strings_of(piece)), piece, {"size": 6})
                    found = True
            break
        # (c) vtable slot writes: vt[...] = ...
        vt_writes = list(re.finditer(r"\b(vt|vtable|vtbl)\s*\[\s*([^\]]+)\]\s*=(?!=)", body))
        if vt_writes:
            bm = re.search(r"\b(vt|vtable|vtbl)\s*=\s*\(?[^;]*?\b(0x[0-9A-Fa-f]+|k\w+)\b", body)
            base = None
            if bm:
                tok = bm.group(2)
                base = int(tok, 16) if tok.startswith("0x") else consts.get(tok)
            slots = set()
            for w in vt_writes:
                ix = w.group(2).strip()
                if re.fullmatch(r"\d+", ix):
                    slots.add(int(ix))
                else:  # a slot table in the same function: {178, (void*)hk178}, ...
                    for sm in re.finditer(r"\{\s*(\d+)\s*,\s*\(void\s*\*\)\s*\w+\s*\}", raw[s:e]):
                        slots.add(int(sm.group(1)))
            for sl in sorted(slots):
                key = ("vt:0x%08X[%d]" % (base, sl)) if base is not None else ("vt:%s:%s[%d]" % (p, name, sl))
                add("vtable", (base + 4 * sl) if base is not None else None, key,
                    line_of(raw, s + vt_writes[0].start()), name,
                    "vtable slot %d%s" % (sl, (" of 0x%08X" % base) if base is not None else " (vtable found at run time)"),
                    "")
            found = True
        # (d) a data constant written in place: (float*)0x01380328 etc.
        for m in re.finditer(r"\(\s*(?:float|DWORD|uint32_t|BYTE|uint8_t|int|uint16_t|double)\s*\*\s*\)\s*(0x[0-9A-Fa-f]{6,8})",
                             body):
            v = int(m.group(1), 16)
            if CODE_LO <= v < 0x02000000:
                add("patch", v, None, line_of(raw, s + m.start()), name, "%s: in-place write" % name, "", {"size": 4})
                found = True
        if not found:
            add("patch", None, "dyn:%s:%s" % (p, name), ln, name, "%s: VirtualProtect, target found at run time" % name, "")


# ---------------------------------------------------------------- checks
def check(sites, fmap, hooks_csv):
    flags = []

    def flag(level, kind, msg, involved):
        flags.append({"level": level, "check": kind, "message": msg, "sites": [site_ref(x) for x in involved],
                      "_ids": [id(x) for x in involved]})

    sites = [s for s in sites if not TEST_ONLY_PP.search(s.get("pp", ""))]  # LPC_BAD_MODULE test code
    by_key = defaultdict(list)
    for s in sites:
        if s["kind"] in ("hook", "rebuild"):
            by_key[s["key"]].append(s)
    rebuild_addrs = {s["address"] for s in sites if s["kind"] == "rebuild"}
    for key, ss in by_key.items():
        hooks = [s for s in ss if s["kind"] == "hook"]
        rbs = [s for s in ss if s["kind"] == "rebuild"]
        if len(hooks) >= 2:
            files = {s["file"] for s in hooks}
            dets = {s["detour"] for s in hooks}
            if len(files) == 1 and len(dets) == 1:
                flag("WARN", "dup-hook-same-file",
                     "%s hooked %d times in %s with the same detour %s: fine only if the conditions exclude each other (%s)"
                     % (key, len(hooks), next(iter(files)), next(iter(dets)), " | ".join(s["cond"] or "always" for s in hooks)),
                     hooks)
            else:
                sides = {s["side"] for s in hooks}
                if sides == {"module"}:
                    how = ("single build: the second MH_CreateHook fails (LPC.log 'ERROR: hook ... failed', that detour "
                           "never runs); split build: both land in the module's one HostHookSlot per address and the later "
                           "install silently replaces the earlier detour (no log line)")
                else:
                    how = ("the second MH_CreateHook fails with MH_ERROR_ALREADY_CREATED (LPC.log 'ERROR: hook ... failed'); "
                           "whichever installs second never runs")
                flag("CONFLICT", "dup-hook", "%s %s hooked in %d places (%s): %s" % (
                    key, fmap.name(hooks[0]["address"]) if hooks[0]["address"] else "", len(hooks),
                    ", ".join("%s:%d %s" % (s["file"].replace("dll/src/", ""), s["line"], s["owner"]) for s in hooks), how),
                    hooks)
        if hooks and rbs:
            flag("CONFLICT", "hook-vs-rebuild",
                 "%s has a rebuilt swap-in (%s) and a hook (%s): when [Rebuild] switches it on (or Verify=1) one of the two "
                 "MinHook hooks fails" % (key, rbs[0]["detour"], ", ".join("%s:%d" % (s["file"], s["line"]) for s in hooks)),
                 hooks + rbs)
        if len(rbs) >= 2:
            flag("CONFLICT", "dup-rebuild", "%s registered twice as a rebuild" % key, rbs)
    for s in sites:
        a = s["address"]
        if s["kind"] != "hook" or a is None:
            continue
        if not (CODE_LO <= a < CODE_HI):
            continue
        if not fmap.is_start(a):
            c = fmap.containing(a)
            flag("WARN", "not-func-start", "%s:%d hooks 0x%08X, which is %s, not a function start in the map" % (
                s["file"], s["line"], a, ("inside " + fmap.name(a)) if c is not None else "outside every known function"),
                [s])
        t = fmap.tracker.get(a)
        if t and a not in rebuild_addrs:
            st = (t.get("status") or "").lower()
            if st in ("rebuilt", "verified"):
                flag("CONFLICT", "hook-vs-rebuild", "%s:%d hooks %s (0x%08X), which tracker.csv lists as %s (a swap-in "
                     "exists): the two hooks collide when it is switched on" % (s["file"], s["line"], t.get("name"), a, st), [s])
            elif st == "todo":
                flag("WARN", "planned-rebuild", "%s:%d hooks %s (0x%08X), a tracker.csv todo rebuild: the rebuild must keep "
                     "this hook's behaviour" % (s["file"], s["line"], t.get("name"), a), [s])
        for x in re.findall(r"0x([0-9A-Fa-f]{8})", s["what"]):
            v = int(x, 16)
            if CODE_LO <= v < CODE_HI and v != a:
                flag("WARN", "label-mismatch", "%s:%d hooks 0x%08X but its description says 0x%08X" % (
                    s["file"], s["line"], a, v), [s])
        rows = hooks_csv.get(a)
        if rows:
            files = [f for r in rows for f in r[0]]
            mine = s["file"].split("dll/src/")[-1]
            if files and not any(f.split("dll/src/")[-1] == mine for f in files):
                flag("WARN", "hooks-csv-file", "%s:%d hooks 0x%08X; rebuild\\hooks.csv gives it to %s" % (
                    s["file"], s["line"], a, ", ".join(files)), [s])
    # patches against hook prologues and each other
    hooked = [(s["address"], s) for s in sites if s["kind"] in ("hook", "rebuild") and s["address"] is not None]
    patches = [s for s in sites if s["kind"] == "patch" and s["address"] is not None]
    for pch in patches:
        lo, hi = pch["address"], pch["address"] + pch.get("size", 4)
        for a, h in hooked:
            if lo < a + 5 and a < hi:
                flag("CONFLICT", "patch-in-prologue", "patch %s:%d at 0x%08X overlaps the 5-byte MinHook jump of %s:%d "
                     "(0x%08X)" % (pch["file"], pch["line"], lo, h["file"], h["line"], a), [pch, h])
    for i, x in enumerate(patches):
        for y in patches[i + 1:]:
            if x["file"] == y["file"] and x["detour"] == y["detour"]:
                continue
            if x["address"] < y["address"] + y.get("size", 4) and y["address"] < x["address"] + x.get("size", 4):
                flag("CONFLICT", "patch-overlap", "patches %s:%d and %s:%d write the same bytes (0x%08X / 0x%08X)" % (
                    x["file"], x["line"], y["file"], y["line"], x["address"], y["address"]), [x, y])
    iats = defaultdict(list)
    for s in sites:
        if s["kind"] == "iat":
            iats[s["key"]].append(s)
    for k, ss in iats.items():
        if len({(s["file"], s["detour"]) for s in ss}) > 1:
            flag("WARN", "iat-chain", "%s patched in %d places (%s): HookIat chains (each saves the slot it found), so "
                 "both run only if every detour calls its saved original; the later install runs first" % (
                     k[4:], len(ss), ", ".join("%s:%d %s" % (s["file"].replace("dll/src/", ""), s["line"], s["owner"])
                                               for s in ss)), ss)
    vts = defaultdict(list)
    for s in sites:
        if s["kind"] == "vtable":
            vts[s["key"]].append(s)
    for k, ss in vts.items():
        if len({(s["file"], s["detour"]) for s in ss}) > 1:
            flag("CONFLICT", "vtable-dup", "%s replaced in %d places: %s" % (
                k, len(ss), ", ".join("%s:%d" % (s["file"], s["line"]) for s in ss)), ss)
    return flags


def site_ref(s):
    return {"kind": s["kind"], "key": s["key"], "file": s["file"], "line": s["line"], "owner": s["owner"]}


def flag_sig(f):
    """A flag's identity without line numbers (so a moved line isn't 'new')."""
    return (f["check"], tuple(sorted((r["kind"], r["key"], r["file"]) for r in f["sites"])))


def site_sig(s):
    return (s["kind"], s["key"], s["file"], s["detour"])


def documented(s, hooks_csv, fmap):
    a = s["address"]
    if a is None:
        return True
    if a in hooks_csv:
        return True
    t = fmap.tracker.get(a)
    return bool(t and (t.get("hook") or "").strip())


def blame_owners(repo, sites):
    """Sites without a mark: the teammate named in the subject of the commit that last touched the line
    ('... (Flake, Chris: ...)'); 'lead' for '(lead)'."""
    names = ml.mark_names()  # display only (Branch 2026-11-08)
    lower = {n.lower(): n for n in names}
    todo = defaultdict(list)
    for s in sites:
        if s["owner"] == "?":
            todo[s["file"]].append(s)
    for f, ss in todo.items():
        rc, out, _ = ml.git_rc(repo, "blame", "--line-porcelain", "--", f)
        if rc:
            continue
        subj, cur, per_line = {}, None, []
        for l in out.split("\n"):
            m = re.match(r"^([0-9a-f]{40}) \d+ (\d+)", l)
            if m:
                cur = m.group(1)
                per_line.append(cur)
            elif l.startswith("summary ") and cur:
                subj[cur] = l[8:]
        for s in ss:
            if s["line"] - 1 >= len(per_line):
                continue
            c = per_line[s["line"] - 1]
            t = subj.get(c, "")
            if c.startswith("0000000"):
                continue
            who = None
            for m in re.finditer(r"\(([A-Za-z][A-Za-z0-9]+)[,):;]", t):
                if m.group(1).lower() in lower:
                    who = lower[m.group(1).lower()]
                    break
                if m.group(1).lower() == "lead":
                    who = "lead"
                    break
            if not who:
                for m in re.finditer(r"\b([A-Z][A-Za-z]+[0-9]?)\b", t):
                    if m.group(1) in names:
                        who = m.group(1)
                        break
            if who:
                s["owner"], s["owner_how"] = who, "commit %s" % c[:7]


# ---------------------------------------------------------------- main
def run(repo, diff=False, head=False, show_all=False, base="HEAD", rev="HEAD", owner=None):
    """diff: the working tree against base (default HEAD; the branch gate passes main's commit, its worktree holds
    the merge commit). head: scan the commit rev instead of the working tree. owner: the owner of every new /
    changed site (the branch gate: the teammate whose branch it is)."""
    fmap = ml.FunctionMap(repo)
    hooks_csv = ml.read_hooks_csv(repo)
    paths = [SRC, "dll/build.bat"]
    if head:
        files = ml.head_files(repo, paths, rev)
    else:
        files = ml.work_files(repo, paths)
    sites = scan(files, fmap)
    if not head:
        blame_owners(repo, sites)
    flags = check(sites, fmap, hooks_csv)
    res = {"repo": repo, "mode": "head" if head else ("diff" if diff else "tree"), "sites": sites, "flags": flags,
           "base": base}
    if diff:
        base_files = ml.head_files(repo, paths, base)
        base_sites = scan(base_files, fmap)
        base_flags = check(base_sites, fmap, ml.read_hooks_csv(repo))
        base_by = defaultdict(list)
        for b in base_sites:
            base_by[site_sig(b)].append(b)
        new_sites, changed = [], []
        for x in sites:
            lst = base_by.get(site_sig(x))
            if lst:
                b = min(lst, key=lambda b: (b["cond"] != x["cond"], abs(b["line"] - x["line"])))
                lst.remove(b)
                if b["cond"] != x["cond"]:
                    x["was_cond"] = b["cond"] or "always"
                    changed.append(x)
            else:
                new_sites.append(x)
        removed = [b for lst in base_by.values() for b in lst]
        new_ids = {id(x) for x in new_sites + changed}
        base_sigs = {flag_sig(f) for f in base_flags}
        nf = [f for f in flags if any(i in new_ids for i in f["_ids"]) or flag_sig(f) not in base_sigs]
        for x in new_sites:
            if x["kind"] == "hook" and x["address"] is not None and CODE_LO <= x["address"] < CODE_HI \
                    and not documented(x, hooks_csv, fmap):
                nf.append({"level": "WARN", "check": "undocumented", "message": "%s:%d new hook on 0x%08X %s is not in "
                           "rebuild\\hooks.csv" % (x["file"], x["line"], x["address"], fmap.name(x["address"])),
                           "sites": [site_ref(x)], "_ids": [id(x)]})
        res["changed_sites"] = changed
        try:  # owner of a new / changed site = the owner of the uncommitted hunk it sits in (owners.py)
            import owners
            fl = owners.attribute(repo, owners.collect(repo, [SRC]))
            for x in new_sites + changed:
                for f in fl:
                    if f.path != x["file"]:
                        continue
                    best = None
                    for h in f.hunks:
                        if not h.owner:
                            continue
                        if h.c <= x["line"] < h.c + max(h.d, 1):
                            best = (0, h)
                            break
                        # a changed condition: the hunk that rewrote the if / block above the call
                        gap = x["line"] - (h.c + max(h.d, 1) - 1)
                        if x in changed and 0 < gap <= 25 and (best is None or gap < best[0]):
                            best = (gap, h)
                    if best:
                        x["owner"], x["owner_how"] = best[1].owner, "hunk (%s)" % best[1].how
        except Exception as e:  # owners.py missing or failing: keep the marks
            res["owner_note"] = "owners.py: %s" % e
        if owner:  # branch gate (Branch 2026-11-08): everything new on the branch is that teammate's
            for x in new_sites + changed:
                x["owner"], x["owner_how"] = owner, "branch"
        res.update(new_sites=new_sites, removed_sites=[site_ref(s) for s in removed], flags=nf, all_flags=flags)
    for f in res["flags"] + res.get("all_flags", []):
        f.pop("_ids", None)
    for s in sites:
        s["name"] = fmap.name(s["address"]) if s["address"] is not None else ""
        if s["name"] == "?":
            s["name"] = ""
        s["address_hex"] = "0x%08X" % s["address"] if s["address"] is not None else ""
    return res


def print_report(res, show_all=False, out=sys.stdout):
    sites = res["sites"]
    kinds = defaultdict(int)
    for s in sites:
        kinds[s["kind"]] += 1
    w = out.write
    w("hooks.py: %s, %s mode: %d sites (%s)\n" % (res["repo"], res["mode"], len(sites),
                                                  ", ".join("%s %d" % kv for kv in sorted(kinds.items()))))
    listing = res.get("new_sites") if res["mode"] == "diff" else (sites if show_all else None)
    if res["mode"] == "diff":
        w("%s: %d new sites, %d with a changed install condition, %d removed\n" % (
            "uncommitted changes" if res.get("base", "HEAD") == "HEAD" else "changes against %s" % res["base"][:10],
            len(res["new_sites"]), len(res["changed_sites"]), len(res["removed_sites"])))
        for r in res["removed_sites"]:
            w("  removed  %-8s %-12s %s:%d (%s)\n" % (r["kind"], r["key"], r["file"].replace("dll/src/", ""), r["line"],
                                                      r["owner"]))
        for s in res["changed_sites"]:
            w("  changed  %-8s %-12s %s:%d (%s): installed %s, was %s\n" % (
                s["kind"], s["key"], s["file"].replace("dll/src/", ""), s["line"], s["owner"],
                ("if " + s["cond"]) if s["cond"] else "always", s["was_cond"]))
        if listing:
            w("new:\n")
    if listing:
        w("  %-8s %-12s %-44s %-34s %-10s %s\n" % ("kind", "address", "symbol", "file:line", "owner", "side / condition"))
        for s in sorted(listing, key=lambda s: (s["address"] or 0, s["file"])):
            w("  %-8s %-12s %-44s %-34s %-10s %s%s\n" % (
                s["kind"], s["address_hex"] or s["key"][:12], (s["name"] or s["what"])[:44],
                ("%s:%d" % (s["file"].replace("dll/src/", ""), s["line"]))[:34], s["owner"][:10], s["side"],
                (" if " + s["cond"]) if s["cond"] else ""))
    fl = res["flags"]
    nconf = sum(1 for f in fl if f["level"] == "CONFLICT")
    w("flags: %d CONFLICT, %d WARN\n" % (nconf, len(fl) - nconf))
    order = {"CONFLICT": 0, "WARN": 1}
    for f in sorted(fl, key=lambda f: (order.get(f["level"], 2), f["check"])):
        w("  %-8s %-18s %s\n" % (f["level"], f["check"], f["message"]))
    return nconf


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=ml.WORK, help="checkout to scan (default: the main work tree)")
    ap.add_argument("--diff", action="store_true", help="only what the uncommitted changes add, against HEAD")
    ap.add_argument("--head", action="store_true", help="scan HEAD instead of the working tree")
    ap.add_argument("--all", action="store_true", help="print every site")
    ap.add_argument("--json", help="write the full result as JSON")
    ap.add_argument("--csv", help="write the site table as CSV")
    ap.add_argument("--base", default="HEAD", help="with --diff: compare against this commit (e.g. main from a "
                                                    "teammate's worktree: what the branch + uncommitted edits add)")
    a = ap.parse_args()
    res = run(os.path.abspath(a.repo), diff=a.diff, head=a.head, base=a.base)
    n = print_report(res, a.all)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(res, f, indent=1, default=str)
    if a.csv:
        import csv
        with open(a.csv, "w", newline="", encoding="utf-8") as f:
            cw = csv.writer(f)
            cw.writerow(["kind", "address", "symbol", "file", "line", "owner", "owner_how", "side", "condition", "detour",
                         "what"])
            for s in sorted(res["sites"], key=lambda s: (s["address"] or 0, s["file"], s["line"])):
                cw.writerow([s["kind"], s["address_hex"] or s["key"], s["name"], s["file"], s["line"], s["owner"],
                             s["owner_how"], s["side"], s["cond"], s["detour"], s["what"]])
    sys.exit(1 if n else 0)


if __name__ == "__main__":
    main()
