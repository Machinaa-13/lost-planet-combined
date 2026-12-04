r"""What one running game copy costs the PC (Turbo2, 2026-12-02).

    python work\gamecopy\copycost.py LP2x [--seconds 30] [--json out.json]

Samples the copy's LP2DX11.exe for N seconds: CPU (process times, % of ONE core and % of the whole PC), GPU (Windows
"GPU Engine" counters of that pid, 3D engines summed), working set, and the door's fps / game updates per second.
Read only: it never touches the game (door `status` reads only). Used to measure light mode (gamecopy\light.py) and
how many copies fit (notes\tools\turbo2.md).
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "door"))
import door  # noqa: E402

k32 = ctypes.windll.kernel32


def copy_pid(copy):
    exe = os.path.join(os.path.dirname(os.path.dirname(HERE)), "game", copy, "LP2DX11.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True).stdout
    p = [int(l.split("|", 1)[0]) for l in out.splitlines() if "|" in l and l.split("|", 1)[1].strip().lower() == exe]
    return p[0] if p else None


def cpu_times(pid):
    h = k32.OpenProcess(0x1000, False, pid)
    if not h:
        return None
    c, e, k, u = wt.FILETIME(), wt.FILETIME(), wt.FILETIME(), wt.FILETIME()
    ok = k32.GetProcessTimes(h, ctypes.byref(c), ctypes.byref(e), ctypes.byref(k), ctypes.byref(u))
    k32.CloseHandle(h)
    if not ok:
        return None
    f = lambda t: ((t.dwHighDateTime << 32) | t.dwLowDateTime) / 1e7  # noqa: E731
    return f(k) + f(u)


def gpu_sample(pid, seconds):
    """mean 3D-engine utilization % of pid over `seconds` (Get-Counter, 1 s samples)"""
    ps = ("$s = Get-Counter -Counter '\\GPU Engine(pid_%d_*engtype_3D)\\Utilization Percentage' -SampleInterval 1 "
          "-MaxSamples %d -ErrorAction SilentlyContinue; $s | ForEach-Object { ($_.CounterSamples | Measure-Object "
          "CookedValue -Sum).Sum }" % (pid, max(1, int(seconds))))
    out = subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True).stdout
    vals = []
    for l in out.split():
        try:
            vals.append(float(l.replace(",", ".")))
        except ValueError:
            pass
    return (sum(vals) / len(vals)) if vals else None


def measure(copy, seconds=30.0):
    pid = copy_pid(copy)
    if not pid:
        return {"copy": copy, "error": "not running"}
    st0 = door.call("status", instance=copy, agent="copycost")
    t0, c0 = time.time(), cpu_times(pid)
    gpu = gpu_sample(pid, seconds)   # blocks ~seconds
    t1, c1 = time.time(), cpu_times(pid)
    st1 = door.call("status", instance=copy, agent="copycost")
    ncpu = os.cpu_count() or 1
    core = 100.0 * (c1 - c0) / (t1 - t0) if c0 is not None and c1 is not None else None

    class PMC(ctypes.Structure):
        _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD)] + [(n, ctypes.c_size_t) for n in (
            "PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage", "QuotaPagedPoolUsage",
            "QuotaPeakNonPagedPoolUsage", "QuotaNonPagedPoolUsage", "PagefileUsage", "PeakPagefileUsage")]
    pmc = PMC()
    pmc.cb = ctypes.sizeof(PMC)
    h = k32.OpenProcess(0x1000 | 0x0010, False, pid)
    ws = None
    if h and ctypes.windll.psapi.GetProcessMemoryInfo(h, ctypes.byref(pmc), pmc.cb):
        ws = pmc.WorkingSetSize / 1048576.0
    if h:
        k32.CloseHandle(h)
    return {"copy": copy, "pid": pid, "seconds": round(t1 - t0, 1),
            "cpu_core_pct": round(core, 1) if core is not None else None,
            "cpu_pc_pct": round(core / ncpu, 2) if core is not None else None, "gpu3d_pct": round(gpu, 1) if gpu is not None else None,
            "working_set_mb": round(ws) if ws else None,
            "fps": [st0.get("render_fps"), st1.get("render_fps")],
            "updates_per_s": [st0.get("game_updates_per_s"), st1.get("game_updates_per_s")],
            "scene": st1.get("scene"), "area": st1.get("area")}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy")
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--json")
    a = ap.parse_args()
    r = measure(a.copy, a.seconds)
    print(json.dumps(r))
    if a.json:
        with open(a.json, "a", encoding="utf-8") as f:
            f.write(json.dumps(r) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
