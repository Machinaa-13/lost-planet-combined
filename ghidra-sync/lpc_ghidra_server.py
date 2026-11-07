"""LPC wrapper around pyghidra-mcp 0.3.0: one shared Ghidra per project (Oracle, 2026-11-06).

Run with the pyghidra-mcp venv python (server.ps1 does this):
  venv\\Scripts\\python.exe lpc_ghidra_server.py --gpr <...\\LP2.gpr> --port 8001 [--write] [--no-code-index]

What it changes compared to plain `pyghidra-mcp`:
- Never imports or analyses: no input binaries are accepted; force/wait analysis are off. The program
  is opened as it is on disk (60,846-function LP2 discovery pass stays as is).
- Read-only by default: the program is opened read-only, write tools are not registered, and the
  project is closed WITHOUT saving. --write registers rename/comment/type/prototype tools + save.
- delete_project_binary and import_binary are never registered.
- Strings are indexed before the (slow) code index, so search_strings works within seconds.
- Extra tools: lpc_status (index state, heap, mode) and lpc_shutdown (save if --write, then exit).
- Bound to 127.0.0.1 only.
"""
import argparse
import json
import logging
import os
import sys
import threading
import time
from pathlib import Path

log = logging.getLogger("lpc_ghidra_server")

WRITE_TOOLS = [
    "rename_function", "rename_variable", "set_variable_type",
    "set_function_prototype", "set_comment", "save",
]
NEVER_TOOLS = ["delete_project_binary", "import_binary"]


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--gpr", required=True)
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--write", action="store_true", help="allow write tools (single writer!)")
    ap.add_argument("--no-code-index", action="store_true",
                    help="skip the semantic code index (search_code unavailable)")
    ap.add_argument("--state-file", default=None, help="json written once the server is up")
    a = ap.parse_args()

    gpr = Path(a.gpr).resolve()
    if gpr.suffix.lower() != ".gpr" or not gpr.exists():
        sys.exit(f"not a .gpr: {gpr}")

    import importlib
    # (package __getattr__ recurses on "from pyghidra_mcp import server"; import by full name)
    srv = importlib.import_module("pyghidra_mcp.server")
    ctxmod = importlib.import_module("pyghidra_mcp.context")
    im = importlib.import_module("pyghidra_mcp.indexing_mixin")

    mcp = srv.mcp
    for name in NEVER_TOOLS + ([] if a.write else WRITE_TOOLS):
        try:
            mcp.remove_tool(name)
        except Exception:
            pass

    started = time.time()
    write_mode = a.write

    # Open programs read-only unless --write.
    def _init_project_programs(self):
        for domain_file in self.list_binary_domain_files():
            parent = domain_file.getParent()
            parent_path = parent.pathname if parent else "/"
            program = self.project.openProgram(parent_path, domain_file.getName(), not write_mode)
            self.programs[domain_file.pathname] = self._init_program_info(program)
    ctxmod.PyGhidraContext._init_project_programs = _init_project_programs

    # Never save on close in read-only mode.
    orig_close = ctxmod.PyGhidraContext.close
    def close(self, save: bool = True):
        return orig_close(self, save=save and write_mode)
    ctxmod.PyGhidraContext.close = close

    # Strings first (seconds), code index second (long); optionally no code index at all.
    def _index_program(self, program_info, *, code=True, strings=True):
        if strings and program_info.strings is None:
            self._init_strings_for_program(program_info)
        if code and not a.no_code_index and program_info.code_collection is None:
            t0 = time.time()
            self._init_chroma_code_collection_for_program(program_info)
            log.info("LPC: code index for %s ready in %.0f s", program_info.name, time.time() - t0)
    im.IndexingMixin._index_program = _index_program
    if a.no_code_index:
        orig_sched = im.IndexingMixin.schedule_indexing
        def schedule_indexing(self, binary_name, *, code=True, strings=True):
            return orig_sched(self, binary_name, code=False, strings=strings)
        im.IndexingMixin.schedule_indexing = schedule_indexing

    def lpc_status() -> dict:
        """LPC: server mode, uptime, Java heap, and per-program index state."""
        ctx = mcp._pyghidra_context  # type: ignore[attr-defined]
        from java.lang import Runtime  # type: ignore
        rt = Runtime.getRuntime()
        progs = []
        for name, pi in ctx.programs.items():
            progs.append({
                "name": name,
                "functions": int(pi.program.getFunctionManager().getFunctionCount()),
                "analysis_complete": bool(pi.analysis_complete),
                "code_indexed": pi.code_collection is not None,
                "strings_indexed": pi.strings is not None,
                "read_only": not write_mode,
                "changed": bool(pi.program.isChanged()),
            })
        return {
            "pid": os.getpid(), "gpr": str(gpr), "port": a.port, "write": write_mode,
            "code_index": not a.no_code_index, "uptime_s": int(time.time() - started),
            "heap_used_mb": int((rt.totalMemory() - rt.freeMemory()) / 2**20),
            "heap_max_mb": int(rt.maxMemory() / 2**20), "programs": progs,
        }

    def lpc_shutdown() -> str:
        """LPC: save (only with --write) and stop the server process."""
        ctx = mcp._pyghidra_context  # type: ignore[attr-defined]

        def later():
            time.sleep(0.5)
            try:
                for pi in ctx.programs.values():
                    try:
                        if write_mode and pi.program.isChanged():
                            ctx.project.save(pi.program)
                        ctx._dispose_decompiler(pi)
                        ctx.project.close(pi.program)
                    except Exception:
                        log.exception("LPC: close failed")
                ctx.project.close()
            finally:
                os._exit(0)
        threading.Thread(target=later, daemon=True).start()
        return "shutting down" + (" (saving)" if write_mode else " (read-only, nothing saved)")

    def _resolve(pi, target: str):
        prog = pi.program
        t = target.strip()
        try:
            addr = prog.getAddressFactory().getAddress(t)
        except Exception:
            addr = None
        if addr is not None:
            return addr
        tools = GhidraTools(pi)
        try:
            return tools.find_function(t).getEntryPoint()
        except Exception:
            return tools.find_symbol(t).getAddress()

    def _fn_desc(fm, a):
        f = fm.getFunctionContaining(a)
        if f is None:
            return None, None
        return str(f.getName(True)), str(f.getEntryPoint())

    def lpc_xrefs(binary_name: str, name_or_address: str, limit: int = 2000) -> dict:
        """LPC: references TO an address/function/symbol, with full caller names and entry points.
        Works for any address (data, mid-function), not only symbols."""
        ctx = mcp._pyghidra_context  # type: ignore[attr-defined]
        pi = ctx.get_program_info(binary_name)
        addr = _resolve(pi, name_or_address)
        prog = pi.program
        fm = prog.getFunctionManager()
        out = []
        for ref in prog.getReferenceManager().getReferencesTo(addr):
            fn, entry = _fn_desc(fm, ref.getFromAddress())
            out.append({"from": str(ref.getFromAddress()), "function": fn, "entry": entry,
                        "type": str(ref.getReferenceType())})
            if len(out) >= limit:
                break
        tf, te = _fn_desc(fm, addr)
        return {"target": str(addr), "target_function": tf, "target_entry": te, "refs": out}

    def lpc_where(binary_name: str, names_or_addresses: list[str]) -> list[dict]:
        """LPC: cheap lookup, no decompile: function containing each address (or named function):
        full name, entry, size, signature, caller/callee counts, plate comment first line."""
        ctx = mcp._pyghidra_context  # type: ignore[attr-defined]
        pi = ctx.get_program_info(binary_name)
        prog = pi.program
        fm = prog.getFunctionManager()
        from ghidra.util.task import TaskMonitor  # type: ignore
        res = []
        for t in names_or_addresses:
            try:
                addr = _resolve(pi, t)
                f = fm.getFunctionContaining(addr)
                if f is None:
                    sym = prog.getSymbolTable().getPrimarySymbol(addr)
                    res.append({"query": t, "address": str(addr), "function": None,
                                "symbol": str(sym.getName(True)) if sym else None})
                    continue
                plate = f.getComment() or ""
                res.append({
                    "query": t, "address": str(addr), "function": str(f.getName(True)),
                    "entry": str(f.getEntryPoint()), "size": int(f.getBody().getNumAddresses()),
                    "signature": str(f.getSignature().getPrototypeString()),
                    "callers": int(f.getCallingFunctions(TaskMonitor.DUMMY).size()),
                    "callees": int(f.getCalledFunctions(TaskMonitor.DUMMY).size()),
                    "comment": plate.splitlines()[0][:200] if plate else "",
                })
            except Exception as e:
                res.append({"query": t, "error": str(e)})
        return res

    script_dirs = [Path(p).resolve() for p in (
        r"D:\Lost Planet Combined\work\ghidra-scripts", r"D:\Lost Planet Combined\work\ghidra-sync",
        r"D:\Lost Planet Combined\work\packs",
        r"D:\Lost Planet Combined\work\scratch\ghidra-server\scripts")]  # last one: one-off scripts
    script_lock = threading.Lock()
    bundle_ref: list = []

    def lpc_run_script(binary_name: str, script: str, args: list[str] | None = None,
                       save: bool = True) -> dict:
        """LPC: run a Ghidra script (Java or Python) from work\\ghidra-scripts or work\\ghidra-sync inside
        the server, with currentProgram = the open program (no analyzeHeadless start-up, no project copy).
        Read-only server: the script runs inside an outer transaction that is ROLLED BACK, so nothing it
        changes survives. --write server: changes are kept and saved (save=True)."""
        ctx = mcp._pyghidra_context  # type: ignore[attr-defined]
        pi = ctx.get_program_info(binary_name)
        p = Path(script)
        cands = [p] if p.is_absolute() else [d / p for d in script_dirs]
        path = next((c.resolve() for c in cands if c.exists()), None)
        if path is None or not any(str(path).lower().startswith(str(d).lower()) for d in script_dirs):
            raise ValueError(f"script {script} not found in {', '.join(map(str, script_dirs))}")
        import pyghidra  # type: ignore
        from ghidra.app.script import GhidraScriptUtil  # type: ignore
        from generic.jar import ResourceFile  # type: ignore
        from java.io import File  # type: ignore
        prog = pi.program
        t0 = time.time()
        with script_lock:
            # Hold one bundle-host reference for the server's lifetime (ghidra_script's own
            # acquire/release would otherwise dispose the host, and our script dirs with it).
            if not bundle_ref:
                bh = GhidraScriptUtil.acquireBundleHostReference()
                for d in script_dirs:
                    bh.add(ResourceFile(File(str(d))), True, False)
                bundle_ref.append(bh)
            outer = prog.startTransaction("lpc_run_script " + path.name)
            ok = False
            try:
                out, err = pyghidra.ghidra_script(str(path), ctx.project.getProject(), prog,
                                                  script_args=list(args or []),
                                                  echo_stdout=False, echo_stderr=False)
                ok = True
            finally:
                prog.endTransaction(outer, ok and write_mode)
            saved = False
            if write_mode and save and prog.isChanged():
                ctx.project.save(prog)
                saved = True
        if write_mode:
            pi.decompiler_pool.invalidate_all()
        _journal("run_script", {"script": path.name, "args": args or []}, {"saved": saved})
        return {"script": str(path), "seconds": round(time.time() - t0, 2), "kept_changes": write_mode,
                "saved": saved, "stdout": out[-20000:], "stderr": err[-5000:]}

    journal_path = (Path(r"D:\Lost Planet Combined\work\scratch\ghidra-server")
                    / f"{gpr.parent.name}-{gpr.stem}-writes.csv".lower())  # e.g. ghirdra-projects-lp2-writes.csv

    def _journal(tool, args, result):
        if not write_mode:
            return
        try:
            new = not journal_path.exists()
            with open(journal_path, "a", encoding="utf-8") as f:
                if new:
                    f.write("time,gpr,tool,args,result\n")
                f.write("%s,%s,%s,%s,%s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), json.dumps(str(gpr)), tool,
                                              json.dumps(json.dumps(args)), json.dumps(json.dumps(result))))
        except Exception:
            log.exception("LPC: journal write failed")

    # Journal every write made through the package's write tools (server side, so raw MCP clients count too).
    if write_mode:
        tmod =importlib.import_module("pyghidra_mcp.tools")
        for meth in ("rename_function", "rename_variable", "set_variable_type", "set_function_prototype", "set_comment"):
            orig = getattr(tmod.GhidraTools, meth)

            def wrapped(self, *aa, __orig=orig, __name=meth, **kw):
                r = __orig(self, *aa, **kw)
                _journal(__name, {"args": [str(x) for x in aa], **{k: str(v) for k, v in kw.items()}}, r)
                return r
            setattr(tmod.GhidraTools, meth, wrapped)

    from pyghidra_mcp.tools import GhidraTools  # noqa: E402
    eh = importlib.import_module("pyghidra_mcp.mcp_tools").mcp_error_handler  # real error text to clients
    for fn in (lpc_run_script, lpc_status, lpc_shutdown, lpc_xrefs, lpc_where):
        mcp.tool()(eh(fn))

    # Index progress in the log every 2000 functions (the package logs every 10 at DEBUG).
    class _Every(logging.Filter):
        def filter(self, r):
            if r.levelno >= logging.INFO:
                return True
            return r.getMessage().startswith("Decompiling") and r.args and r.args[0] % 2000 == 0
    il = logging.getLogger("pyghidra_mcp.indexing_mixin")
    il.setLevel(logging.DEBUG)
    il.addFilter(_Every())

    spec = srv.ProjectSpec.from_cli(gpr, srv.DEFAULT_PROJECT_NAME,
                                    default_project_name=srv.DEFAULT_PROJECT_NAME)
    srv.init_pyghidra_context(
        mcp=mcp, transport="streamable-http", input_paths=[],
        project_name=spec.project_name, project_directory=str(spec.project_directory),
        pyghidra_mcp_dir=spec.pyghidra_mcp_dir, force_analysis=False, verbose_analysis=False,
        no_symbols=True, gdts=[], program_options_path=None, gzfs_path=None, threaded=True,
        max_workers=1, wait_for_analysis=False, list_project_binaries=False,
        delete_project_binary=None, symbols_path=None, sym_file_path=None,
    )
    log.info("LPC: project open after %.1f s (write=%s)", time.time() - started, write_mode)
    if a.state_file:
        Path(a.state_file).write_text(json.dumps({
            "pid": os.getpid(), "port": a.port, "gpr": str(gpr), "write": write_mode,
            "started": time.strftime("%Y-%m-%d %H:%M:%S"),
        }), encoding="utf-8")
    srv.run_headless_server(mcp, "streamable-http", host="127.0.0.1", port=a.port)


if __name__ == "__main__":
    main()
