"""RECORD: real calls and real memory from a running game copy, as inputs for CHECK.

    python bench\\bench.py record LP2k 0x008dea90 [0x...] [--seconds 6]
        -> work\\scratch\\bench\\state\\<copy>.lpb (memory) and <copy>.calls.json (who was called with what)
    python bench\\bench.py check 0x008dea90 --state <file.lpb>

The copy must be running, in gameplay and yours (gamecopy\\pool.py). It is only read: door `watch` records the calls, the
game is paused for the second or two the memory is read, then goes on. The file is large (up to 2 GB) and is the game's
memory: it stays in work\\scratch\\ and should be deleted when no longer needed."""
import ctypes, json, os, struct, subprocess, sys, time
from ctypes import wintypes as W
import tables as T

sys.path.insert(0, os.path.join(T.ROOT, "work", "door"))
MAGIC, PAGE = 0x4E424C50, 4096


class MBI(ctypes.Structure):
    _fields_ = [("base", ctypes.c_uint64), ("abase", ctypes.c_uint64), ("aprot", W.DWORD), ("part", W.WORD), ("size", ctypes.c_uint64), ("state", W.DWORD), ("prot", W.DWORD), ("type", W.DWORD)]


def pid_of(copy):
    exe = os.path.join(T.ROOT, "game", copy, "LP2DX11.exe")
    r = subprocess.run(["powershell", "-NoProfile", "-Command", "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True)
    for l in r.stdout.splitlines():
        p, _, e = l.partition("|")
        if e.strip().lower() == exe.lower():
            return int(p)
    raise SystemExit(copy + " is not running")


def snapshot(pid, out):
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.OpenProcess.restype = W.HANDLE
    k.VirtualQueryEx.argtypes = [W.HANDLE, ctypes.c_uint64, ctypes.POINTER(MBI), ctypes.c_size_t]; k.VirtualQueryEx.restype = ctypes.c_size_t
    k.ReadProcessMemory.argtypes = [W.HANDLE, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
    h = k.OpenProcess(0x0410, False, pid)                        # read memory, ask about it; nothing else
    if not h:
        raise SystemExit("cannot open the game: error %d" % ctypes.get_last_error())
    regs, a, m = [], 0x10000, MBI()
    while a < 0xFFFF0000 and k.VirtualQueryEx(h, a, ctypes.byref(m), ctypes.sizeof(m)):
        ours = 0x400000 <= m.base < 0x01A30000                   # of the exe itself; other programs' data (DLLs) stays out
        if m.state == 0x1000 and (m.prot & 0xFF) in (0x04, 0x08, 0x40, 0x80) and not m.prot & 0x100 and (m.type == 0x20000 or ours):
            regs.append((m.base, m.size))
        a = m.base + m.size
    off = (16 + 8 * len(regs) + PAGE - 1) & ~(PAGE - 1)
    buf, n, total = ctypes.create_string_buffer(1 << 22), ctypes.c_size_t(), 0
    with open(out, "wb") as f:
        f.write(struct.pack("<4I", MAGIC, len(regs), off, 0) + b"".join(struct.pack("<2I", b, s) for b, s in regs))
        f.seek(off)
        for b, s in regs:
            for p in range(0, s, len(buf)):
                want = min(len(buf), s - p)
                ok = k.ReadProcessMemory(h, b + p, buf, want, ctypes.byref(n))
                f.write(buf.raw[:want] if ok else bytes(want)); total += want
    k.CloseHandle(h)
    return len(regs), total


def main(args):
    import bench, door
    sec, copy = bench.opt(args, "--seconds", 6, int), args.pop(0)
    todo = bench.addresses(args)
    pid = pid_of(copy); d = os.path.join(T.SCRATCH, "state"); os.makedirs(d, exist_ok=True)
    call = lambda *a, **k: door.call(*a, instance=copy, agent="bench", timeout=90, **k)
    files = {}
    for a in todo:
        r = call("watch", "0x%08X" % a, str(sec), "--nargs=8", "--max=400", "--wait=0")
        print("0x%08x" % a, "watching" if r.get("ok") else "not recorded: " + str(r.get("error"))[:200])
        if r.get("ok"):
            files[a] = r.get("file") or (r.get("watch") or {}).get("file")
    time.sleep(sec + 1)
    r = call("time", "pause")
    if not r.get("ok"):
        raise SystemExit("could not pause: " + str(r)[:300])
    try:
        time.sleep(0.5); t = time.time()
        out = os.path.join(d, copy + ".lpb"); n, size = snapshot(pid, out)
        print(f"{n} memory blocks, {size / 1e6:.0f} MB in {time.time() - t:.1f} s -> {out}")
    finally:
        call("time", "resume")
    calls = {}
    for a, f in files.items():
        p = f if f and os.path.isabs(f) else os.path.join(T.ROOT, "game", copy, f or "")
        calls["0x%08x" % a] = recorded(p) if os.path.isfile(p) else []
        print("0x%08x" % a, len(calls["0x%08x" % a]), "different calls")
    with open(os.path.join(d, copy + ".calls.json"), "w") as f:
        json.dump(calls, f)
    return 0


def recorded(path, most=60):
    """the different (ecx, args) of a door `watch` file"""
    recs, seen = [], set()
    with open(path, encoding="utf-8") as f:
        for l in f:
            try:
                j = json.loads(l)
            except ValueError:
                continue                          # the last line of a recording that was cut off
            t = (int(j["ecx"], 16), tuple(int(x, 16) for x in j.get("args", [])))
            if t not in seen and len(recs) < most:
                seen.add(t); recs.append(t)
    return recs


def load(state):
    p = state[:-4] + ".calls.json"
    if not os.path.exists(p):
        return {}
    with open(p) as f:
        return {int(a, 16): [(e, tuple(x)) for e, x in v] for a, v in json.load(f).items()}
