"""Turbo3 2026-12-24: how busy the whole PC was and which programs used it, between two snapshots. For the watchdog of
scenarios\\run.py: on 2026-12-23 22:00:15 a copy was called hung while the PC sat at 100 % for 20 s, and nothing named who
used it. One snapshot is one system call (every process at once, no admin rights, ~2 ms).
    a = snap(); ...; b = snap(); busy(a, b) -> 0..1; top(a, b) -> "cl.exe x14 45 %, LP2DX11.exe x6 31 %"
    python pcload.py [seconds]      prints it for now"""
import argparse
import ctypes
import struct
import time


def times():
    """(idle, total) of the whole PC since boot, in 100 ns (GetSystemTimes: kernel time includes idle)"""
    a = [ctypes.c_uint64() for _ in range(3)]
    if not ctypes.windll.kernel32.GetSystemTimes(*[ctypes.byref(x) for x in a]):
        return 0, 0
    return a[0].value, a[1].value + a[2].value


def processes():
    """{(pid, start time): (name, cpu time in 100 ns)}; {} when Windows doesn't answer"""
    if ctypes.sizeof(ctypes.c_void_p) != 8:
        return {}
    size, need = 1 << 20, ctypes.c_ulong()
    for _ in range(6):
        buf = ctypes.create_string_buffer(size)
        st = ctypes.windll.ntdll.NtQuerySystemInformation(5, buf, size, ctypes.byref(need)) & 0xFFFFFFFF
        if st != 0xC0000004:      # buffer too small
            break
        size = max(size * 2, need.value + 65536)
    if st:
        return {}
    out, o, base = {}, 0, ctypes.addressof(buf)
    while True:
        nxt = struct.unpack_from("<I", buf, o)[0]
        start, user, kern, nlen = struct.unpack_from("<qqqH", buf, o + 32)
        ptr, pid = struct.unpack_from("<Q", buf, o + 64)[0], struct.unpack_from("<Q", buf, o + 80)[0]
        if pid:                   # 0 = idle
            name = ctypes.string_at(ptr, nlen).decode("utf-16-le", "replace") if base <= ptr < base + size else "pid %d" % pid
            out[pid, start] = (name, user + kern)
        if not nxt:
            return out
        o += nxt


def snap():
    return times(), processes()


def busy(a, b):
    total = b[0][1] - a[0][1]
    return 1.0 - (b[0][0] - a[0][0]) / float(total) if total > 0 else 0.0


def shares(a, b):
    """[(share of the whole PC, name, how many processes)], biggest first; a process that started in between counts whole"""
    total, by = b[0][1] - a[0][1], {}
    if total <= 0:
        return []
    for key, (name, t) in b[1].items():
        d = t - a[1].get(key, (name, 0))[1]
        if d > 0:
            x = by.setdefault(name, [0, 0])
            x[0] += d
            x[1] += 1
    return sorted(((d / float(total), n, c) for n, (d, c) in by.items()), reverse=True)


def top(a, b, n=5):
    return ", ".join("%s%s %.0f %%" % (name, " x%d" % c if c > 1 else "", 100 * s) for s, name, c in shares(a, b)[:n]
                     if s >= 0.005)


def text(a, b):
    return "PC CPU %.0f %% busy (%s)" % (100 * busy(a, b), top(a, b) or "no program over 0.5 %")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("seconds", type=float, nargs="?", default=2.0, help="how long to measure")
    wait = ap.parse_args().seconds
    s0 = snap()
    time.sleep(wait)
    print(text(s0, snap()))
