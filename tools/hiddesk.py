#!/usr/bin/env python3
"""Run a program where it can never reach Chris's screen (Rig, 2026-11-24).

    python work\\tools\\hiddesk.py [--timeout S] [--cwd DIR] -- program.exe args...

The program starts suspended on a private desktop (WinSta0\\lpc-hidden-<pid>, made with CreateDesktopW; never
switched to), inside a job object that allows ONE process (it can't start children: no console window, no crash
reporter, no installer) and kills it when we close the job. Whatever window or dialog it opens lands on the private
desktop, which nobody sees and which takes no focus. On timeout the job is killed. The desktop disappears with its last
handle. Exit code = the program's (or 124 on timeout).

Used by rdoc_export.py (qrenderdoc --python). Library use: hiddesk.run([exe, args...], timeout=600, cwd=None).
"""
import ctypes
import os
import subprocess
import sys
import time
from ctypes import wintypes as w

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
u32 = ctypes.WinDLL("user32", use_last_error=True)

GENERIC_ALL = 0x10000000
CREATE_SUSPENDED = 0x4
CREATE_NO_WINDOW = 0x08000000
CREATE_UNICODE_ENVIRONMENT = 0x400
CREATE_BREAKAWAY_FROM_JOB = 0x01000000
JobObjectExtendedLimitInformation = 9
JOB_OBJECT_LIMIT_ACTIVE_PROCESS = 0x8
JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x2000
JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION = 0x400
STARTF_USESHOWWINDOW = 0x1
SW_HIDE = 0


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [("cb", w.DWORD), ("lpReserved", w.LPWSTR), ("lpDesktop", w.LPWSTR), ("lpTitle", w.LPWSTR),
                ("dwX", w.DWORD), ("dwY", w.DWORD), ("dwXSize", w.DWORD), ("dwYSize", w.DWORD),
                ("dwXCountChars", w.DWORD), ("dwYCountChars", w.DWORD), ("dwFillAttribute", w.DWORD),
                ("dwFlags", w.DWORD), ("wShowWindow", w.WORD), ("cbReserved2", w.WORD),
                ("lpReserved2", ctypes.c_void_p), ("hStdInput", w.HANDLE), ("hStdOutput", w.HANDLE),
                ("hStdError", w.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [("hProcess", w.HANDLE), ("hThread", w.HANDLE), ("dwProcessId", w.DWORD), ("dwThreadId", w.DWORD)]


class IO_COUNTERS(ctypes.Structure):
    _fields_ = [(n, ctypes.c_ulonglong) for n in ("r", "w", "o", "rb", "wb", "ob")]


class JOBOBJECT_BASIC_LIMIT_INFORMATION(ctypes.Structure):
    _fields_ = [("PerProcessUserTimeLimit", ctypes.c_longlong), ("PerJobUserTimeLimit", ctypes.c_longlong),
                ("LimitFlags", w.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", w.DWORD),
                ("Affinity", ctypes.c_size_t), ("PriorityClass", w.DWORD), ("SchedulingClass", w.DWORD)]


class JOBOBJECT_EXTENDED_LIMIT_INFORMATION(ctypes.Structure):
    _fields_ = [("BasicLimitInformation", JOBOBJECT_BASIC_LIMIT_INFORMATION), ("IoInfo", IO_COUNTERS),
                ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]


k32.CreateJobObjectW.restype = w.HANDLE
u32.CreateDesktopW.restype = w.HANDLE
u32.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, ctypes.c_void_p, w.DWORD, w.DWORD, ctypes.c_void_p]


def run(cmd, timeout=600.0, cwd=None, env=None, stdout=None):
    """cmd: list of strings. stdout: an open file (handle inherited) or None. Returns (exit code, seconds)."""
    name = "lpc-hidden-%d" % os.getpid()
    desk = u32.CreateDesktopW(name, None, None, 0, GENERIC_ALL, None)
    if not desk:
        raise OSError("CreateDesktopW failed: %d" % ctypes.get_last_error())
    job = k32.CreateJobObjectW(None, None)
    info = JOBOBJECT_EXTENDED_LIMIT_INFORMATION()
    info.BasicLimitInformation.LimitFlags = (JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                             JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION)
    info.BasicLimitInformation.ActiveProcessLimit = 1
    if not k32.SetInformationJobObject(w.HANDLE(job), JobObjectExtendedLimitInformation, ctypes.byref(info),
                                       ctypes.sizeof(info)):
        raise OSError("SetInformationJobObject failed: %d" % ctypes.get_last_error())
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(si)
    si.lpDesktop = "WinSta0\\" + name
    si.dwFlags = STARTF_USESHOWWINDOW
    si.wShowWindow = SW_HIDE
    inherit = False
    if stdout is not None:
        import msvcrt
        h = msvcrt.get_osfhandle(stdout.fileno())
        k32.SetHandleInformation(w.HANDLE(h), 1, 1)  # HANDLE_FLAG_INHERIT
        si.dwFlags |= 0x100  # STARTF_USESTDHANDLES
        si.hStdOutput = si.hStdError = h
        inherit = True
    pi = PROCESS_INFORMATION()
    line = subprocess.list2cmdline(cmd)
    envblock = None
    flags = CREATE_SUSPENDED | CREATE_NO_WINDOW
    if env is not None:
        envblock = ctypes.create_unicode_buffer("".join("%s=%s\0" % kv for kv in env.items()) + "\0")
        flags |= CREATE_UNICODE_ENVIRONMENT
    if not k32.CreateProcessW(None, ctypes.create_unicode_buffer(line), None, None, inherit, flags,
                              envblock, cwd, ctypes.byref(si), ctypes.byref(pi)):
        err = ctypes.get_last_error()
        k32.CloseHandle(w.HANDLE(job)); u32.CloseDesktop(w.HANDLE(desk))
        raise OSError("CreateProcessW failed: %d (%s)" % (err, line))
    t0 = time.time()
    try:
        if not k32.AssignProcessToJobObject(w.HANDLE(job), w.HANDLE(pi.hProcess)):
            k32.TerminateProcess(w.HANDLE(pi.hProcess), 1)
            raise OSError("AssignProcessToJobObject failed: %d" % ctypes.get_last_error())
        k32.ResumeThread(w.HANDLE(pi.hThread))
        r = k32.WaitForSingleObject(w.HANDLE(pi.hProcess), int(timeout * 1000))
        if r != 0:
            k32.TerminateJobObject(w.HANDLE(job), 124)
            k32.WaitForSingleObject(w.HANDLE(pi.hProcess), 5000)
            return 124, time.time() - t0
        code = w.DWORD()
        k32.GetExitCodeProcess(w.HANDLE(pi.hProcess), ctypes.byref(code))
        return code.value, time.time() - t0
    finally:
        k32.CloseHandle(w.HANDLE(pi.hThread)); k32.CloseHandle(w.HANDLE(pi.hProcess))
        k32.CloseHandle(w.HANDLE(job))  # KILL_ON_JOB_CLOSE: nothing outlives us
        u32.CloseDesktop(w.HANDLE(desk))


def main(argv):
    timeout, cwd = 600.0, None
    i = 0
    while i < len(argv) and argv[i] != "--":
        if argv[i] == "--timeout": timeout = float(argv[i + 1]); i += 2; continue
        if argv[i] == "--cwd": cwd = argv[i + 1]; i += 2; continue
        break
    if i < len(argv) and argv[i] == "--":
        i += 1
    cmd = argv[i:]
    if not cmd:
        print(__doc__); return 2
    code, secs = run(cmd, timeout, cwd, stdout=sys.stdout if sys.stdout and hasattr(sys.stdout, "fileno") else None)
    print("hiddesk: exit %d after %.1f s" % (code, secs), file=sys.stderr)
    return code


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    k = 1          # our options end at the program's name; the rest is its own
    while sys.argv[k:k + 1] and sys.argv[k] in ("--timeout", "--cwd"):
        k += 2
    safeargs.check(__doc__, argv=sys.argv[1:k + 1])
    sys.exit(main(sys.argv[1:]))
