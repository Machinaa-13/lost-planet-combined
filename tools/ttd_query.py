#!/usr/bin/env python3
"""Query a Time Travel Debugging trace headless (Rig, 2026-11-24). No admin needed (only recording needs it).

    python work\\tools\\ttd_query.py <trace.run> info
    python work\\tools\\ttd_query.py <trace.run> calls <0xADDR|module!name> [--max N]
        every call of a function: time position, thread, return value, first 4 stack arguments (x86 cdecl/stdcall/
        thiscall: ECX is in "this"). LP1 has no symbols, so give the address (LostPlanetDX10 has no ASLR: 0x00400000).
    python work\\tools\\ttd_query.py <trace.run> writes <0xADDR> [bytes] [--max N]
        every write to [ADDR, ADDR+bytes) (default 4): position, thread, the writing instruction's address, value
    python work\\tools\\ttd_query.py <trace.run> raw "<debugger commands>; ..."

Runs Microsoft's cdb.exe (tools\\windbg\\WinDbg\\amd64, from the signed WinDbg package, unpacked; it replays x86 traces
too) with -z <trace>, CREATE_NO_WINDOW, output captured; prints the commands' output. The first open of a trace
builds an index next to it (.idx, can take minutes and GBs for long traces).
Record with work\\tools\\ttd_record.ps1 (Chris approves each recording: admin).
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
CDB = os.path.join(ROOT, "tools", "windbg", "WinDbg", "amd64", "cdb.exe")


def run(trace, cmds, timeout=3600):
    script = "; ".join(cmds + ["q"])
    r = subprocess.run([CDB, "-z", trace, "-c", script], capture_output=True, text=True, errors="replace",
                       timeout=timeout, creationflags=0x08000000)
    out = r.stdout
    i = out.find("cdb: Reading initial command")   # drop the banner
    return out[i:] if i >= 0 else out


def main(argv):
    if len(argv) < 2 or argv[0] in ("-h", "--help"):
        print(__doc__); return 2
    trace, what = argv[0], argv[1]
    mx = 50
    if "--max" in argv:
        mx = int(argv[argv.index("--max") + 1])
    if what == "info":
        print(run(trace, ["dx -r1 @$curprocess.TTD.Lifetime", "dx -r1 @$curprocess.TTD.Threads.Count()",
                          "dx -r1 @$curprocess.Modules.Select(m => m.Name)", "!tt 0"]))
    elif what == "calls":
        f = argv[2]
        if re.fullmatch(r"0x[0-9a-fA-F]+", f):
            f = "0x%x" % int(f, 16)
        q = ('@$cursession.TTD.Calls("%s").Take(%d).Select(c => new { pos = c.TimeStart, tid = c.ThreadId, '
             'ret = c.ReturnValue, args = c.Parameters.Take(4) })' % (f, mx))
        print(run(trace, ["dx -g " + q]))
    elif what == "writes":
        a = int(argv[2], 16)
        n = int(argv[3]) if len(argv) > 3 and argv[3].isdigit() else 4
        q = ('@$cursession.TTD.Memory(0x%x, 0x%x, "w").Take(%d).Select(m => new { pos = m.TimeStart, tid = m.ThreadId, '
             'ip = m.IP, value = m.Value, size = m.Size })' % (a, a + n, mx))
        print(run(trace, ["dx -g " + q]))
    elif what == "raw":
        print(run(trace, [c.strip() for c in " ".join(argv[2:]).split(";") if c.strip()]))
    else:
        print(__doc__); return 2
    return 0


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    # raw: the words after it are the debugger's (dx -r1 ...)
    safeargs.check(__doc__, argv=sys.argv[1:3] if sys.argv[2:3] == ["raw"] else sys.argv[1:])
    sys.exit(main(sys.argv[1:]))
