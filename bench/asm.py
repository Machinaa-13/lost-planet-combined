"""Disassembly through Microsoft's dumpbin (comes with the Build Tools we already use). 0.1 s per function, no Ghidra."""
import functools, glob, os, re, subprocess
import tables as T

LINE = re.compile(r"^  ([0-9A-F]{8}): ((?:[0-9A-F]{2} ?)+)\s*(.*)$")


@functools.lru_cache(None)
def dumpbin():
    pf = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    hits = sorted(glob.glob(os.path.join(pf, r"Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\*\bin\Hostx64\x86\dumpbin.exe")))
    if not hits:
        raise SystemExit("dumpbin.exe not found (VS 2022 Build Tools)")
    return hits[-1]


def listing(path, start, end):
    """[(address, bytes, text)] of one address range"""
    out = subprocess.run([dumpbin(), "/nologo", "/disasm", "/range:0x%x,0x%x" % (start, end), path], capture_output=True, text=True, errors="replace").stdout
    rows = []
    for l in out.splitlines():
        m = LINE.match(l)
        if m:
            rows.append((int(m.group(1), 16), bytes.fromhex(m.group(2).replace(" ", "")), re.sub(r"\s+", " ", m.group(3)).strip()))
    return rows


def original(address, size, game="LP2"):
    return listing(T.EXE[game], address, address + max(size - 1, 1))
