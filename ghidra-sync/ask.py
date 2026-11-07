#!/usr/bin/env python3
"""ask.py - ask the shared Ghidra server (pyghidra-mcp) a question from Bash (Oracle, 2026-11-06).

Stdlib only: runs with any Python 3.10+ (no venv needed).

  ask.py lp2 decompile 0x0083B7A0                    # function containing the address
  ask.py lp2 decompile sPlanetArea::vfunc_08 0x0049FE10 --callees --strings
  ask.py lp2 decompile @list.txt --out work\\scratch\\me\\batch.c   # one target per line
  ask.py lp2 where 0x0083B7C0 0x017465F8            # containing function, signature, counts (no decompile)
  ask.py lp2 probe "decomp 0x00C63850" "refs 0x0049FE10"   # Probe.java commands, no analyzeHeadless
  ask.py lp2 script DecompilePack.java <list> <outdir>     # our scripts, run inside the server
  ask.py lp2 xrefs 0x0049FE10 [--limit 40]          # references to it
  ask.py lp2 callers sResource::getResource         # unique calling functions
  ask.py lp2 callees 0x0083B7A0
  ask.py lp2 callgraph 0x0083B7A0 --depth 2 [--called]
  ask.py lp2 search "data post hit count" [--limit 8] [--literal] [--preview 200]
  ask.py lp2 strings "aArea_" [--limit 50]
  ask.py lp2 syms "^sPlanetArea::" [--funcs] [--limit 50]
  ask.py lp2 dis 0x0083B7A0 [30]       ask.py lp2 bytes 0x017465F8 [64]
  ask.py lp2 status                    ask.py lp2 tools
  ask.py lp2 raw <tool> '{"arg": 1}'   # any MCP tool, JSON args (binary_name added if needed)
Write (server started with -Write only; one writer per project, see notes\\ghidra-server.md):
  ask.py lp2 rename <addr|name> <new_name>      ask.py lp2 comment <addr> "text" [--type plate]
  ask.py lp2 proto <addr|name> "int __thiscall f(void *this, int a)"     ask.py lp2 save
Options: --json (raw result), --url http://127.0.0.1:8001/mcp, --timeout 60 (per decompile target).
Decompiled code is Capcom-derived: print it or write it under work\\scratch\\<you>\\ only, never into git.
"""
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request

PORTS = {"lp2": 8001, "lp1": 8002}
BINARIES = {"lp2": "LP2DX11.exe.unpacked.exe", "lp1": "LostPlanetDX10.exe"}


class McpError(Exception):
    pass


class Client:
    def __init__(self, url: str, timeout: float = 600):
        self.url = url
        self.timeout = timeout
        self.session = None
        self.next_id = 1

    def _post(self, payload: dict, want_reply: bool = True):
        data = json.dumps(payload).encode()
        hdr = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream",
               "MCP-Protocol-Version": "2025-06-18"}
        if self.session:
            hdr["Mcp-Session-Id"] = self.session
        req = urllib.request.Request(self.url, data=data, headers=hdr, method="POST")
        try:
            resp = urllib.request.urlopen(req, timeout=self.timeout)
        except urllib.error.HTTPError as e:
            raise McpError(f"HTTP {e.code}: {e.read()[:500].decode(errors='replace')}")
        except urllib.error.URLError as e:
            raise McpError(f"no server at {self.url} ({e.reason}). Start it: "
                           f"powershell -File work\\ghidra-sync\\server.ps1 start lp2|lp1")
        sid = resp.headers.get("Mcp-Session-Id")
        if sid:
            self.session = sid
        if not want_reply:
            resp.read()
            return None
        ctype = resp.headers.get("Content-Type", "")
        body = resp.read().decode("utf-8", errors="replace")
        if "text/event-stream" in ctype:
            msg = None
            for line in body.splitlines():
                if line.startswith("data:"):
                    try:
                        m = json.loads(line[5:].strip())
                    except ValueError:
                        continue
                    if m.get("id") == payload.get("id"):
                        msg = m
            if msg is None:
                raise McpError("no reply in event stream")
            return msg
        return json.loads(body) if body.strip() else None

    def rpc(self, method: str, params: dict | None = None):
        rid = self.next_id
        self.next_id += 1
        msg = self._post({"jsonrpc": "2.0", "id": rid, "method": method, "params": params or {}})
        if msg is None:
            raise McpError("empty reply")
        if "error" in msg:
            raise McpError(msg["error"].get("message", str(msg["error"])))
        return msg.get("result")

    def close(self):
        if not self.session:
            return
        req = urllib.request.Request(self.url, method="DELETE", headers={"Mcp-Session-Id": self.session})
        try:
            urllib.request.urlopen(req, timeout=5).read()
        except Exception:
            pass
        self.session = None

    def connect(self):
        self.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                "clientInfo": {"name": "lpc-ask", "version": "1"}})
        self._post({"jsonrpc": "2.0", "method": "notifications/initialized"}, want_reply=False)

    def call(self, tool: str, args: dict):
        res = self.rpc("tools/call", {"name": tool, "arguments": args})
        if res.get("isError"):
            text = " ".join(c.get("text", "") for c in res.get("content", []))
            raise McpError(text or "tool error")
        if res.get("structuredContent") is not None:
            sc = res["structuredContent"]
            # list/str results are wrapped as {"result": ...}
            if isinstance(sc, dict) and set(sc.keys()) == {"result"}:
                return sc["result"]
            return sc
        texts = [c.get("text", "") for c in res.get("content", []) if c.get("type") == "text"]
        out = []
        for t in texts:
            try:
                out.append(json.loads(t))
            except ValueError:
                out.append(t)
        return out[0] if len(out) == 1 else out


# ------------------------------------------------------------------ argument helpers
def take_flag(args, name):
    if name in args:
        args.remove(name)
        return True
    return False


def take_opt(args, name, default=None, conv=str):
    if name in args:
        i = args.index(name)
        if i + 1 >= len(args):
            sys.exit(f"{name} needs a value")
        v = args[i + 1]
        del args[i:i + 2]
        return conv(v)
    return default


def norm_target(t: str) -> str:
    """0x0083B7A0 / 0083b7a0 / 83B7A0h -> 0083b7a0 (Ghidra address); names unchanged."""
    s = t.strip()
    m = re.fullmatch(r"(?:0x)?([0-9a-fA-F]{5,8})h?", s)
    if m and (s.lower().startswith("0x") or re.fullmatch(r"[0-9a-fA-F]{8}", s) or s.endswith("h")):
        return m.group(1).lower().rjust(8, "0")
    return s


def expand_targets(items):
    out = []
    for it in items:
        if it.startswith("@"):
            with open(it[1:], encoding="utf-8") as f:
                for line in f:
                    line = line.split("#", 1)[0].strip()
                    if line:
                        out.append(norm_target(line.split()[0]))
        else:
            out.append(norm_target(it))
    return out


def short_name(n: str) -> str:
    # pyghidra-mcp names results "<name[:50]>-<entry>"
    return n


# ------------------------------------------------------------------ formatting
def fmt_decompile(results, compact=True):
    lines = []
    for r in results:
        head = f"// ==== {r.get('name')}"
        if r.get("signature"):
            head += f"   [{r['signature']}]"
        lines.append(head)
        if r.get("error"):
            lines.append(f"// ERROR: {r['error']}")
        code = r.get("code") or ""
        if compact:
            code = "\n".join(l.rstrip() for l in code.splitlines() if l.strip())
        lines.append(code)
        if r.get("callees") is not None:
            lines.append("// callees: " + ", ".join(sorted(set(r["callees"]))))
        if r.get("referenced_strings") is not None:
            lines.append("// strings: " + " | ".join(repr(s) for s in r["referenced_strings"]))
        if r.get("xrefs") is not None:
            fr = sorted({(x.get("function_name") or "?") for x in r["xrefs"]})
            lines.append(f"// xrefs: {len(r['xrefs'])} from {len(fr)} functions: " + ", ".join(fr[:40]))
    return "\n".join(lines)


def main(argv):
    args = list(argv)
    as_json = take_flag(args, "--json")
    url = take_opt(args, "--url")
    timeout = take_opt(args, "--timeout", 60, int)
    out_path = take_opt(args, "--out")
    t_flag = take_flag(args, "--time")
    if len(args) < 2 or args[0] not in PORTS:
        print(__doc__)
        return 2
    proj, cmd, rest = args[0], args[1], args[2:]
    url = url or os.environ.get(f"LPC_GHIDRA_{proj.upper()}_URL") or f"http://127.0.0.1:{PORTS[proj]}/mcp"
    binary = BINARIES[proj]
    c = Client(url)
    t0 = time.perf_counter()
    c.connect()

    def call(tool, **kw):
        return c.call(tool, kw)

    result = None
    text = None
    if cmd in ("decompile", "dec", "d"):
        callees = take_flag(rest, "--callees")
        strings = take_flag(rest, "--strings")
        xrefs = take_flag(rest, "--xrefs")
        raw = take_flag(rest, "--raw")
        targets = expand_targets(rest)
        if not targets:
            sys.exit("decompile: need address(es) or name(s)")
        result = call("decompile_function", binary_name=binary,
                      name_or_address=targets if len(targets) > 1 else targets[0],
                      include_callees=callees, include_strings=strings, include_xrefs=xrefs,
                      timeout_sec=timeout)
        text = fmt_decompile(result, compact=not raw)
    elif cmd in ("xrefs", "x", "callers"):
        limit = take_opt(rest, "--limit", 60, int)
        result = []
        lines = []
        for tgt in expand_targets(rest):
            try:
                r = call("lpc_xrefs", binary_name=binary, name_or_address=tgt)
            except McpError as e:
                lines.append(f"# {tgt}: ERROR {e}")
                continue
            result.append(r)
            refs = r.get("refs", [])
            funcs = {}
            for x in refs:
                key = f"{x['entry']}  {x['function']}" if x.get("function") else "(no function: data/vtable)"
                funcs.setdefault(key, []).append(x["from"])
            where = f" = {r['target_function']}" if r.get("target_function") else ""
            lines.append(f"# {r['target']}{where}: {len(refs)} refs from {len(funcs)} functions")
            if cmd == "callers":
                items = sorted(funcs.items())
                for fn, addrs in items[:limit]:
                    lines.append(f"{fn}  ({len(addrs)}: {', '.join(addrs[:4])}{' ...' if len(addrs) > 4 else ''})")
                if len(items) > limit:
                    lines.append(f"... {len(items) - limit} more functions (--limit N)")
            else:
                for x in refs[:limit]:
                    lines.append(f"{x['from']}  {x.get('function') or '-'}  {x['type']}")
                if len(refs) > limit:
                    lines.append(f"... {len(refs) - limit} more (--limit N)")
        text = "\n".join(lines)
    elif cmd in ("where", "w", "info"):
        result = call("lpc_where", binary_name=binary, names_or_addresses=expand_targets(rest))
        lines = []
        for r in result:
            if r.get("error"):
                lines.append(f"{r['query']}: ERROR {r['error']}")
            elif not r.get("function"):
                lines.append(f"{r['query']}: {r['address']} not in a function (symbol {r.get('symbol')})")
            else:
                lines.append(f"{r['address']}  in {r['function']} @ {r['entry']} size {r['size']}  "
                             f"callers {r['callers']} callees {r['callees']}\n    {r['signature']}"
                             + (f"\n    // {r['comment']}" if r.get("comment") else ""))
        text = "\n".join(lines)
    elif cmd == "callees":
        targets = expand_targets(rest)
        result = call("decompile_function", binary_name=binary, name_or_address=targets[0],
                      include_callees=True, timeout_sec=timeout)
        r = result[0]
        text = f"# {r.get('name')}\n" + "\n".join(sorted(set(r.get("callees") or [])))
    elif cmd in ("callgraph", "cg"):
        depth = take_opt(rest, "--depth", 2, int)
        called = take_flag(rest, "--called")
        mermaid = take_flag(rest, "--mermaid")
        target = expand_targets(rest)[0]
        result = call("gen_callgraph", binary_name=binary, function_name=target,
                      direction="called" if called else "calling", display_type="flow",
                      top_layers=depth, bottom_layers=depth, condense_threshold=50)
        g = result.get("graph", "")
        if mermaid:
            text = g
        else:
            # mermaid flowchart -> indented tree "caller -> callee" with labels resolved
            node = r'(\w+)(?:\["([^"]*)"\])?(?::::\w+)?'
            labels, edges = {}, []
            for line in g.splitlines():
                if "-->" not in line:
                    continue
                m = re.match(r'\s*' + node + r'\s*-->\s*' + node + r'\s*$', line)
                if not m:
                    continue
                a_, la, b_, lb = m.groups()
                if la:
                    labels[a_] = la
                if lb:
                    labels[b_] = lb
                edges.append((a_, b_))
            kids = {}
            for a_, b_ in edges:          # mermaid edges are always caller --> callee
                p_, c_ = (a_, b_) if called else (b_, a_)
                kids.setdefault(p_, [])
                if c_ not in kids[p_]:
                    kids[p_].append(c_)
            root = next((n for n, l in labels.items() if l == result.get("function_name")), None)
            if root is None:
                root = edges[0][0] if called else edges[0][1] if edges else None
            arrow = "<-" if not called else "->"
            lines = [f"# {result.get('function_name')} ({'callees' if called else 'callers'}, depth {depth}; "
                     f"'{arrow}' = {'calls' if called else 'is called by'})"]
            seen = set()

            def walk(n, lvl):
                lab = labels.get(n, n)
                if n in seen:
                    lines.append("  " * lvl + f"{arrow} {lab} (see above)")
                    return
                seen.add(n)
                lines.append(("  " * lvl + f"{arrow} " if lvl else "") + lab)
                for k in kids.get(n, []):
                    walk(k, lvl + 1)
            if edges:
                walk(root, 0)
            text = "\n".join(lines) if edges else g
    elif cmd in ("search", "s"):
        limit = take_opt(rest, "--limit", 8, int)
        preview = take_opt(rest, "--preview", 0, int)
        literal = take_flag(rest, "--literal")
        q = " ".join(rest)
        result = call("search_code", binary_name=binary, query=q, limit=limit,
                      search_mode="literal" if literal else "semantic",
                      include_full_code=False, preview_length=max(preview, 1))
        lines = [f"# {result.get('returned_count')} results ({result.get('search_mode')}); "
                 f"literal matches: {result.get('literal_total')} of {result.get('total_functions')} functions"]
        # index names are from index time ("<name[:50]>-<entry>"); show the current name instead
        res_list = result.get("results", [])
        entries = [m.group(1) if (m := re.search(r"-([0-9a-f]{8})$", r["function_name"])) else None for r in res_list]
        cur = {}
        try:
            for w in call("lpc_where", binary_name=binary, names_or_addresses=[e for e in entries if e]):
                if w.get("function"):
                    cur[w["query"]] = w["function"]
        except McpError:
            pass
        for r, e in zip(res_list, entries):
            r["current_name"] = cur.get(e)
        for r, e in zip(res_list, entries):
            nm = f"{e}  {cur[e]}" if e in cur else r["function_name"]
            lines.append(f"{r['similarity']:.3f}  {nm}")
            if preview:
                body = " ".join((r.get("preview") or r.get("code") or "").split())
                lines.append("      " + body[:preview])
        text = "\n".join(lines)
    elif cmd in ("strings", "str"):
        limit = take_opt(rest, "--limit", 50, int)
        result = call("search_strings", binary_name=binary, query=" ".join(rest), limit=limit)
        text = "\n".join(f"{s['address']}  {s['value']!r}" for s in result.get("strings", []))
    elif cmd in ("syms", "sym"):
        limit = take_opt(rest, "--limit", 50, int)
        funcs = take_flag(rest, "--funcs")
        result = call("search_symbols_by_name", binary_name=binary, query=" ".join(rest),
                      functions_only=funcs, limit=limit)
        def full(s):
            ns = s.get("namespace") or ""
            return s["name"] if ns in ("", "Global") or s["name"].startswith(ns + "::") else f"{ns}::{s['name']}"
        text = "\n".join(f"{s['address']}  {full(s)}  [{s['type']}] refs={s['refcount']}"
                         for s in result.get("symbols", []))
    elif cmd in ("dis", "disassemble"):
        n = int(rest[1]) if len(rest) > 1 else 30
        result = call("disassemble", binary_name=binary, address=norm_target(rest[0]), count=n)
        text = result.get("listing", "")
    elif cmd == "bytes":
        n = int(rest[1], 0) if len(rest) > 1 else 32
        result = call("read_bytes", binary_name=binary, address=norm_target(rest[0]), size=n)
        h = result.get("data", "")
        base = int(result.get("address", "0"), 16) if result.get("address") else 0
        text = "\n".join(f"{base + i // 2:08x}  " + " ".join(h[j:j + 2] for j in range(i, min(i + 32, len(h)), 2))
                         for i in range(0, len(h), 32))
    elif cmd == "script":
        no_save = take_flag(rest, "--no-save")
        result = call("lpc_run_script", binary_name=binary, script=rest[0], args=rest[1:], save=not no_save)
        text = (result.get("stdout") or "").rstrip() + \
               (("\n# stderr:\n" + result["stderr"].rstrip()) if result.get("stderr", "").strip() else "") + \
               f"\n# {result['script']} {result['seconds']} s, kept_changes={result['kept_changes']} saved={result['saved']}"
    elif cmd == "probe":
        # Probe.java commands (syms/findstr/refs/dis/decomp/dword/func/disp) without analyzeHeadless
        import tempfile
        tmpd = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scratch", "ghidra-server", "tmp")
        os.makedirs(tmpd, exist_ok=True)
        lines_in = []
        for r_ in rest:
            if r_.startswith("@"):
                with open(r_[1:], encoding="utf-8") as f:
                    lines_in += [l.rstrip("\n") for l in f]
            else:
                lines_in.append(r_)
        fd, cmdf = tempfile.mkstemp(suffix=".txt", dir=tmpd)
        os.close(fd)
        outf = cmdf[:-4] + ".out"
        with open(cmdf, "w", encoding="utf-8") as f:
            f.write("\n".join(lines_in) + "\n")
        try:
            result = call("lpc_run_script", binary_name=binary, script="Probe.java",
                          args=[os.path.abspath(cmdf), os.path.abspath(outf)], save=False)
            with open(outf, encoding="utf-8", errors="replace") as f:
                text = f.read().rstrip()
        finally:
            for p_ in (cmdf, outf):
                try:
                    os.remove(p_)
                except OSError:
                    pass
    elif cmd == "status":
        result = call("lpc_status")
        text = json.dumps(result, indent=1)
    elif cmd == "tools":
        result = c.rpc("tools/list")
        text = "\n".join(f"{t['name']}: {(t.get('description') or '').splitlines()[0]}" for t in result["tools"])
    elif cmd == "rename":
        # pyghidra-mcp renames the function CONTAINING an address; insist on an entry point
        containing = take_flag(rest, "--containing")
        w = call("lpc_where", binary_name=binary, names_or_addresses=[norm_target(rest[0])])[0]
        if not w.get("function"):
            sys.exit(f"rename: no function at {rest[0]}")
        if w["entry"] != w["address"] and not containing:
            sys.exit(f"rename: {w['address']} is inside {w['function']} @ {w['entry']}, not its entry "
                     f"(use the entry, or --containing)")
        result = call("rename_function", binary_name=binary, name_or_address=norm_target(rest[0]), new_name=rest[1])
        text = f"{result['address']}  {result['old_name']} -> {result['new_name']}  (not saved yet: ask.py {proj} save)"
    elif cmd == "comment":
        ctype = take_opt(rest, "--type", "plate")
        result = call("set_comment", binary_name=binary, target=norm_target(rest[0]), comment=rest[1], comment_type=ctype)
        text = f"{result['address']} {ctype} comment set (not saved yet: ask.py {proj} save)"
    elif cmd == "proto":
        result = call("set_function_prototype", binary_name=binary,
                      function_name_or_address=norm_target(rest[0]), prototype=rest[1])
        text = f"{result['function_address']}  {result['old_prototype']}  ->  {result['new_prototype']}"
    elif cmd == "save":
        result = call("save")
        text = "saved"
    elif cmd == "raw":
        targs = json.loads(rest[1]) if len(rest) > 1 else {}
        tool_list = {t["name"]: t for t in c.rpc("tools/list")["tools"]}
        if rest[0] in tool_list and "binary_name" in tool_list[rest[0]].get("inputSchema", {}).get("properties", {}):
            targs.setdefault("binary_name", binary)
        result = c.call(rest[0], targs)
        as_json = True
    else:
        print(__doc__)
        return 2

    c.close()
    dt = time.perf_counter() - t0
    out = json.dumps(result, indent=1) if as_json else (text or "")
    if out_path:
        with open(out_path, "w", encoding="utf-8") as f:
            f.write(out + "\n")
        print(f"wrote {out_path} ({len(out)} chars)")
    else:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        print(out)
    if t_flag:
        print(f"# {dt:.2f} s", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except McpError as e:
        print(f"ask.py: {e}", file=sys.stderr)
        sys.exit(1)
