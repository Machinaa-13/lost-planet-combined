r"""Read a hang / crash minidump without a debugger (Hang, 2026-11-25). Notes: notes\door.md "LP2 lock read-outs and
hang reports", notes\engine\sound.md "Leaked sound locks".

  python work\tools\hangdump.py locks <dmp>                       owners of LP2's sound / resource locks
  python work\tools\hangdump.py scan <dmp> <tid> [--dll <our dinput8.dll>]
                                                                  real return addresses on a thread's stack (a call
                                                                  right before each), LP2 + our DLL, deepest first
  python work\tools\hangdump.py sym <dinput8.dll> <rva> [...]     our DLL's function + line for RVAs (needs the .pdb
                                                                  next to the dll: the build folder that made it)

The hang report's frames come from a stack scan and include stale return addresses: check with `scan` (and `sym`)
before trusting a frame. The exe is read from the copy's LP2DX11.exe (--exe), never from the Steam folder.
"""
import argparse
import ctypes
import os
import struct
import sys

LOCKS = [("sSound queue +0x3CEF0", 0x018DE7F8, 0x3CEF0), ("sSound system +0x4", 0x018DE7F8, 0x4),
         ("sResource +0x4", 0x018D0CCC, 0x4)]


class Dump:
    def __init__(self, path):
        self.b = open(path, "rb").read()
        sig, _, n, rva = struct.unpack_from("<4sIII", self.b, 0)
        if sig != b"MDMP":
            raise SystemExit("not a minidump: %s" % path)
        self.streams = {}
        for i in range(n):
            t, size, r = struct.unpack_from("<III", self.b, rva + 12 * i)
            self.streams.setdefault(t, (size, r))
        self.ranges = []
        if 5 in self.streams:
            r = self.streams[5][1]
            for i in range(struct.unpack_from("<I", self.b, r)[0]):
                start, size, loc = struct.unpack_from("<QII", self.b, r + 4 + 16 * i)
                self.ranges.append((start, size, loc))
        if 9 in self.streams:
            r = self.streams[9][1]
            cnt, off = struct.unpack_from("<QQ", self.b, r)
            for i in range(cnt):
                start, size = struct.unpack_from("<QQ", self.b, r + 16 + 16 * i)
                self.ranges.append((start, size, off))
                off += size
        self.threads = []
        if 3 in self.streams:
            r = self.streams[3][1]
            for i in range(struct.unpack_from("<I", self.b, r)[0]):
                tid, _, _, _, teb, sstart, ssize, srva, csize, crva = struct.unpack_from("<IIIIQQIIII", self.b, r + 4 + 48 * i)
                self.threads.append(dict(tid=tid, sstart=sstart, ssize=ssize, ctx=crva))
        self.modules = []
        if 4 in self.streams:
            r = self.streams[4][1]
            for i in range(struct.unpack_from("<I", self.b, r)[0]):
                base, size, _, _, namerva = struct.unpack_from("<QIIII", self.b, r + 4 + 108 * i)
                ln = struct.unpack_from("<I", self.b, namerva)[0]
                name = self.b[namerva + 4:namerva + 4 + ln].decode("utf-16le")
                self.modules.append((base, size, os.path.basename(name.replace("\\", "/"))))

    def read(self, addr, n):
        for start, size, loc in self.ranges:
            if start <= addr and addr + n <= start + size:
                return self.b[loc + addr - start:loc + addr - start + n]
        return None

    def u32(self, a):
        d = self.read(a, 4)
        return None if d is None else struct.unpack("<I", d)[0]

    def esp(self, t):   # x86 CONTEXT: Esp at +196
        return struct.unpack_from("<I", self.b, t["ctx"] + 196)[0]


class PE:
    def __init__(self, path, base):
        self.b, self.base = open(path, "rb").read(), base
        pe = struct.unpack_from("<I", self.b, 0x3C)[0]
        nsec, = struct.unpack_from("<H", self.b, pe + 6)
        opt, = struct.unpack_from("<H", self.b, pe + 20)
        self.secs = [struct.unpack_from("<IIII", self.b, pe + 24 + opt + 40 * i + 8) for i in range(nsec)]
        self.size = struct.unpack_from("<I", self.b, pe + 24 + 56)[0]

    def read(self, va, n):
        rva = va - self.base
        for vs, va0, rs, ro in self.secs:
            if va0 <= rva < va0 + max(vs, rs) and rva - va0 + n <= rs:
                return self.b[ro + rva - va0:ro + rva - va0 + n]
        return None

    def after_call(self, a):
        b = self.read(a - 7, 7)
        if not b:
            return False
        return (b[2] == 0xE8 or (b[5] == 0xFF and (b[6] >> 3) & 7 == 2) or (b[4] == 0xFF and (b[5] >> 3) & 7 == 2)
                or (b[1] == 0xFF and (b[2] >> 3) & 7 == 2) or (b[0] == 0xFF and (b[1] >> 3) & 7 == 2))


def cmd_locks(a):
    d = Dump(a.dmp)
    main = d.threads[0]["tid"] if d.threads else 0
    print("first thread (the game thread):", main)
    for name, glob, off in LOCKS:
        base = d.u32(glob)
        raw = d.read(base + off, 24) if base else None
        if not raw:
            print("%-24s not in the dump" % name)
            continue
        _, lock, rec, owner, _, _ = struct.unpack("<IiiIII", raw)
        print("%-24s owner %-6d recursion %d lock count %d%s" % (name, owner, rec, lock,
              "   <- held by the game thread" if owner and owner == main else ""))


def cmd_scan(a):
    d = Dump(a.dmp)
    t = next((t for t in d.threads if t["tid"] == a.tid), None)
    if not t:
        raise SystemExit("no thread %d" % a.tid)
    pes = []
    for base, size, name in d.modules:
        if name.lower() == "lp2dx11.exe":
            pes.append(("exe", PE(a.exe or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(a.dmp))), "LP2DX11.exe"), base)))
        elif name.lower() == "dinput8.dll" and a.dll and base < 0x60000000 and size > 0x100000:
            pes.append(("dll", PE(a.dll, base)))
    addr, end = d.esp(t), t["sstart"] + t["ssize"]
    while addr < end:
        v = d.u32(addr)
        for tag, pe in pes:
            if v and pe.base <= v < pe.base + pe.size and pe.after_call(v):
                print("%08X  %s %08X  +0x%X" % (addr, tag, v, v - pe.base))
        addr += 4


def cmd_sym(a):
    dbg = ctypes.WinDLL("dbghelp.dll")
    W = ctypes.wintypes if hasattr(ctypes, "wintypes") else __import__("ctypes.wintypes").wintypes

    class SYM(ctypes.Structure):
        _fields_ = [("SizeOfStruct", ctypes.c_ulong), ("TypeIndex", ctypes.c_ulong), ("Reserved", ctypes.c_uint64 * 2),
                    ("Index", ctypes.c_ulong), ("Size", ctypes.c_ulong), ("ModBase", ctypes.c_uint64), ("Flags", ctypes.c_ulong),
                    ("Value", ctypes.c_uint64), ("Address", ctypes.c_uint64), ("Register", ctypes.c_ulong),
                    ("Scope", ctypes.c_ulong), ("Tag", ctypes.c_ulong), ("NameLen", ctypes.c_ulong),
                    ("MaxNameLen", ctypes.c_ulong), ("Name", ctypes.c_char * 512)]

    class LINE(ctypes.Structure):
        _fields_ = [("SizeOfStruct", ctypes.c_ulong), ("Key", ctypes.c_void_p), ("LineNumber", ctypes.c_ulong),
                    ("FileName", ctypes.c_char_p), ("Address", ctypes.c_uint64)]
    h = ctypes.c_void_p(0x4C5048)
    dbg.SymSetOptions(0x2 | 0x10)
    dbg.SymInitialize.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    dbg.SymInitialize(h, os.path.dirname(os.path.abspath(a.dll)).encode(), False)
    dbg.SymLoadModuleEx.restype = ctypes.c_uint64
    dbg.SymLoadModuleEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint64,
                                    ctypes.c_ulong, ctypes.c_void_p, ctypes.c_ulong]
    base = 0x10000000
    dbg.SymLoadModuleEx(h, None, os.path.abspath(a.dll).encode(), None, base, 0x1000000, None, 0)
    dbg.SymFromAddr.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.POINTER(ctypes.c_uint64), ctypes.POINTER(SYM)]
    dbg.SymGetLineFromAddr64.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(LINE)]
    for r in a.rva:
        rva = int(r, 16)
        s = SYM(SizeOfStruct=88, MaxNameLen=500)
        disp = ctypes.c_uint64(0)
        ok = dbg.SymFromAddr(h, base + rva, ctypes.byref(disp), ctypes.byref(s))
        ln = LINE(SizeOfStruct=ctypes.sizeof(LINE))
        d2 = ctypes.c_ulong(0)
        lok = dbg.SymGetLineFromAddr64(h, base + rva, ctypes.byref(d2), ctypes.byref(ln))
        print("%s  %s  %s" % (r, (s.Name.decode() + "+0x%X" % disp.value) if ok else "?",
                              (ln.FileName.decode() + ":%d" % ln.LineNumber) if lok else ""))


def main(argv):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("locks"); s.add_argument("dmp")
    s = sub.add_parser("scan"); s.add_argument("dmp"); s.add_argument("tid", type=int)
    s.add_argument("--dll"); s.add_argument("--exe")
    s = sub.add_parser("sym"); s.add_argument("dll"); s.add_argument("rva", nargs="+")
    a = p.parse_args(argv)
    {"locks": cmd_locks, "scan": cmd_scan, "sym": cmd_sym}[a.cmd](a)


if __name__ == "__main__":
    main(sys.argv[1:])
