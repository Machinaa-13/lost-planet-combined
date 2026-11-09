"""copy_fatal_silent (Hush, 2026-11-08): test copies never show a dialog, and a copy's "direct 1 8" start is safe.

    python work\\scenarios\\copy_fatal_silent.py --copy LP2g [--only fatal,held,cleared,exception] [--json out.json]

Not a suite scenario: it starts and ends the copy itself (several times), so it lives next to run.py, not in suite\\.
Refuses game\\LP2 (Chris's copy), a copy that already runs, and runs nothing while game\\LP2\\LP2DX11.exe runs.
Every start goes through work\\gamecopy\\start_copy.ps1 (no focus). LPC.ini is restored byte for byte at the end.

Cases (each one start of the copy):
  fatal     the old bug on purpose: a stale LP1 [LP1Test] Redirect, LPC.warp "direct 1 8" already there at boot and
            [Debug] DirectAnyScene=1 (the pre-fix behaviour: requestArea before the title). LP2 raises its fatal
            "Failed open file" box. Checks: no window of the copy's process is ever a dialog (#32770) or in front, no
            WerFault.exe for it, the process ends with 0x4C504601, crash\\last-fatal.txt names this pid, and a new
            crash\\*-messagebox.txt + .dmp exist.
  held      same stale Redirect and the same early LPC.warp, without DirectAnyScene (the fix): the direct waits for
            the title, the copy reaches gameplay in aArea_1_08 (with the stale LP1 tables: -KeepRedirect), no fatal.
  cleared   start_copy.ps1 -Warp "direct 1 8" (the teammates' start) with the stale Redirect in the ini: start_copy
            clears it (backup line in LPC.redirect.bak), the copy reaches plain aArea_1_08 gameplay.
  exception [Debug] TestCrash=12: an access violation in a copy: report written, exit 0x4C504602, no dialog / WER.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import glob
import json
import os
import re
import subprocess
import sys
import time

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "door"))
import door  # noqa: E402

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
u32 = ctypes.WinDLL("user32", use_last_error=True)
STALE = "lpc\\redirect_env_full_s104.txt;lpc\\redirect_sound_s104.txt"
FATAL_BOX, FATAL_EXC = 0x4C504601, 0x4C504602


def say(s):
    print(time.strftime("[%H:%M:%S] ") + s, flush=True)


def pids_of(exe):
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True).stdout
    return [int(l.split("|", 1)[0]) for l in out.splitlines() if "|" in l and l.split("|", 1)[1].strip().lower() == exe.lower()]


def werfault_for(pid):
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='WerFault.exe'\" | ForEach-Object { $_.CommandLine }"],
                         capture_output=True, text=True).stdout
    return [l for l in out.splitlines() if re.search(r"-p\s+%d\b" % pid, l)]


class Proc:
    """a handle held from the start, so the exit code is readable after the end"""
    def __init__(self, pid):
        self.pid = pid
        self.h = k32.OpenProcess(0x1000 | 0x00100000, False, pid)  # QUERY_LIMITED_INFORMATION | SYNCHRONIZE

    def code(self):
        c = wt.DWORD()
        k32.GetExitCodeProcess(self.h, ctypes.byref(c))
        return c.value

    def alive(self):
        return self.code() == 259


ENUM = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)


def windows_of(pid):
    out = []

    def f(h, _):
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid:
            cls = ctypes.create_unicode_buffer(128)
            u32.GetClassNameW(h, cls, 128)
            title = ctypes.create_unicode_buffer(256)
            u32.GetWindowTextW(h, title, 256)
            out.append((h, cls.value, title.value, bool(u32.IsWindowVisible(h))))
        return True
    u32.EnumWindows(ENUM(f), 0)
    return out


class Watch:
    """samples the copy's top-level windows and the foreground every 50 ms while waiting"""
    def __init__(self, pid):
        self.pid, self.dialogs, self.front, self.samples, self.wer = pid, set(), 0, 0, []

    def tick(self):
        self.samples += 1
        for h, cls, title, vis in windows_of(self.pid):
            if cls == "#32770" and vis:
                self.dialogs.add("%s '%s'" % (cls, title))
        fg = u32.GetForegroundWindow()
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(fg, ctypes.byref(p))
        if p.value == self.pid:
            self.front += 1


class Run:
    def __init__(self, copy):
        self.copy = copy
        self.g = os.path.join(ROOT, "game", copy)
        self.exe = os.path.join(self.g, "LP2DX11.exe")
        self.ini = os.path.join(self.g, "LPC.ini")
        self.results = []

    # ---------------------------------------------------------------- ini (bytes, CRLF kept)
    def ini_set(self, sec, key, value):
        """value None = remove the key"""
        b = open(self.ini, "rb").read().decode("ascii", "replace")
        lines = b.split("\r\n")
        cur, at, sec_at = None, None, None
        for i, l in enumerate(lines):
            t = l.strip()
            m = re.match(r"^\[(.+)\]$", t)
            if m:
                cur = m.group(1)
                if cur.lower() == sec.lower():
                    sec_at = i
                continue
            if cur and cur.lower() == sec.lower() and re.match(r"^%s\s*=" % re.escape(key), t, re.I):
                at = i
        if at is not None:
            if value is None:
                del lines[at]
            else:
                lines[at] = "%s=%s" % (key, value)
        elif value is not None:
            if sec_at is None:
                if lines and lines[-1] == "":
                    lines.insert(len(lines) - 1, "[%s]" % sec)
                    lines.insert(len(lines) - 1, "%s=%s" % (key, value))
                else:
                    lines += ["[%s]" % sec, "%s=%s" % (key, value)]
            else:
                lines.insert(sec_at + 1, "%s=%s" % (key, value))
        open(self.ini, "wb").write("\r\n".join(lines).encode("ascii"))

    def ini_get(self, sec, key):
        cur = None
        for l in open(self.ini, "rb").read().decode("ascii", "replace").split("\r\n"):
            t = l.strip()
            m = re.match(r"^\[(.+)\]$", t)
            if m:
                cur = m.group(1)
                continue
            m = re.match(r"^%s\s*=\s*(.*)$" % re.escape(key), t, re.I)
            if cur and cur.lower() == sec.lower() and m:
                return m.group(1).strip()
        return None

    # ---------------------------------------------------------------- copy
    def start(self, args, early_warp=None, guard_s=12):
        """start_copy.ps1; early_warp = LPC.warp text written BEFORE the start (picked up at the DLL's first poll)"""
        if pids_of(self.exe):
            raise RuntimeError("game\\%s already runs" % self.copy)
        w = os.path.join(self.g, "LPC.warp")
        if os.path.exists(w):
            os.remove(w)
        if early_warp:
            open(w, "w").write(early_warp)
        script = os.path.join(WORK, "gamecopy", "start_copy.ps1")
        # the start returns after -GuardSeconds; Popen so the watch runs during the start too
        p = subprocess.Popen(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Copy", self.copy,
                              "-GuardSeconds", str(guard_s)] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        pid, lines = None, []
        t0 = time.time()
        while pid is None and time.time() - t0 < 30:
            l = p.stdout.readline()
            if not l:
                break
            lines.append(l.rstrip())
            say("  start_copy: " + l.rstrip())
            m = re.search(r"started pid (\d+)", l)
            if m:
                pid = int(m.group(1))
        if pid is None:
            raise RuntimeError("start_copy.ps1 didn't start the copy")
        return p, Proc(pid), lines

    def finish_start(self, p, lines):
        for l in p.stdout:
            lines.append(l.rstrip())
            say("  start_copy: " + l.rstrip())
        p.wait()
        return p.returncode

    def kill(self, proc):
        if proc.alive() and pids_of(self.exe) == [proc.pid]:
            subprocess.run(["taskkill", "/PID", str(proc.pid), "/F"], capture_output=True)
            t = time.time()
            while proc.alive() and time.time() - t < 15:
                time.sleep(0.3)

    def wait_until(self, proc, watch, cond, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            watch.tick()
            r = cond()
            if r:
                return r
            if not proc.alive():
                return None
            time.sleep(0.05)
        return None

    def in_gameplay(self):
        try:
            s = door.call("status", instance=self.copy, agent="hush")
            if (s.get("area") == "aArea_1_08" or s.get("scene") == "aArea_1_08") and \
                    door.call("read", "player", instance=self.copy, agent="hush").get("available"):
                return s
        except (ConnectionError, OSError):
            pass
        return None

    def log_lines(self, pat):
        try:
            return [l.rstrip() for l in open(os.path.join(self.g, "LPC.log"), encoding="utf-8", errors="replace")
                    if re.search(pat, l)]
        except OSError:
            return []

    def check(self, case, name, ok, **d):
        self.results.append({"case": case, "check": name, "ok": bool(ok), **{k: str(v) for k, v in d.items()}})
        say("    %s %s %s" % ("ok  " if ok else "FAIL", name, " ".join("%s=%s" % kv for kv in d.items())))
        return ok

    # ---------------------------------------------------------------- cases
    def case_dies(self, case, set_up, want_code, want_kind, want_text, early_warp=None, timeout=120):
        set_up()
        crash_dir = os.path.join(self.g, "crash")
        before = set(glob.glob(os.path.join(crash_dir, "*")))
        p, proc, lines = self.start(["-KeepRedirect"], early_warp=early_warp, guard_s=timeout)
        watch = Watch(proc.pid)
        self.wait_until(proc, watch, lambda: None, timeout)
        died = not proc.alive()
        if not died:
            self.kill(proc)
        rc = self.finish_start(p, lines)
        code = proc.code()
        self.check(case, "process ended by itself", died, timeout_s=timeout)
        self.check(case, "exit code", code == want_code, code="0x%08X" % code, want="0x%08X" % want_code)
        self.check(case, "no dialog window ever", not watch.dialogs, dialogs=sorted(watch.dialogs) or "none",
                   samples=watch.samples)
        self.check(case, "never in front", watch.front == 0, front_samples=watch.front)
        self.check(case, "no WerFault for it", not werfault_for(proc.pid))
        lf = os.path.join(crash_dir, "last-fatal.txt")
        line = open(lf, encoding="utf-8", errors="replace").readline().strip() if os.path.exists(lf) else ""
        self.check(case, "crash\\last-fatal.txt names this pid", ("pid %d " % proc.pid) in line and
                   (" %s: " % want_kind) in line and want_text in line, line=line)
        new = sorted(set(glob.glob(os.path.join(crash_dir, "*"))) - before)
        names = [os.path.basename(x) for x in new]
        rep = [x for x in new if x.endswith("-%s.txt" % ("messagebox" if want_kind == "fatal" else "exception"))]
        self.check(case, "crash report + minidump written", rep and any(x.endswith(".dmp") for x in new), new=names)
        guard = [l for l in lines if "exited:" in l]
        self.check(case, "start_copy reports how it ended", guard and want_text.split()[0] in guard[-1],
                   start_copy_exit=rc, line=guard[-1] if guard else "none")
        for l in self.log_lines(r"silent copy:"):
            say("    LPC.log: " + l[:220])

    def case_plays(self, case, set_up, args, early_warp, want_redirect, timeout=150):
        set_up()
        p, proc, lines = self.start(args, early_warp=early_warp)
        watch = Watch(proc.pid)
        t0 = time.time()
        s = self.wait_until(proc, watch, self.in_gameplay, timeout)
        took = time.time() - t0
        rc = self.finish_start(p, lines)
        self.check(case, "reached gameplay in aArea_1_08", s is not None, took_s="%.0f" % took,
                   alive=proc.alive(), code="0x%08X" % proc.code())
        self.check(case, "no dialog window ever", not watch.dialogs, dialogs=sorted(watch.dialogs) or "none")
        self.check(case, "never in front", watch.front == 0, front_samples=watch.front)
        self.check(case, "start_copy exit 0", rc == 0, rc=rc)
        red = self.ini_get("LP1Test", "Redirect")
        self.check(case, "[LP1Test] Redirect as expected", (red or "") == want_redirect, redirect=red, want=want_redirect)
        held = self.log_lines(r"warp: direct .* held|warp: boot done|warp: loading direct|scene: aTitle")
        for l in held[:6]:
            say("    LPC.log: " + l[:200])
        if case == "held":
            self.check(case, "the direct was held until the title",
                       any("held" in l for l in held) and any("boot done" in l for l in held))
        if case == "cleared":
            bak = os.path.join(self.g, "LPC.redirect.bak")
            last = open(bak).read().strip().splitlines()[-1] if os.path.exists(bak) else ""
            self.check(case, "old Redirect line backed up", STALE in last, line=last)
        lp1 = self.log_lines(r"lp1: \d+ resource redirects from lpc\\redirect_env_full")
        self.check(case, "LP1 tables at boot as expected", bool(lp1) == bool(want_redirect), lines=len(lp1))
        self.kill(proc)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--copy", required=True)
    ap.add_argument("--only", default="fatal,held,cleared,exception")
    ap.add_argument("--json", default=None)
    a = ap.parse_args()
    if not re.match(r"^LP2[b-z]$", a.copy):
        sys.exit("refused: %s is not a test copy" % a.copy)
    chris = os.path.join(ROOT, "game", "LP2", "LP2DX11.exe")
    r = Run(a.copy)
    if pids_of(chris):
        sys.exit("refused: Chris's game\\LP2 runs")
    if pids_of(r.exe):
        sys.exit("refused: game\\%s already runs" % a.copy)
    orig = open(r.ini, "rb").read()
    only = a.only.split(",")
    t0 = time.time()
    try:
        def base(extra=None):
            def f():
                open(r.ini, "wb").write(orig)
                r.ini_set("LP1Test", "Redirect", STALE)
                for (sec, key), v in (extra or {}).items():
                    r.ini_set(sec, key, v)
            return f
        if "fatal" in only:
            say("case fatal: stale Redirect + LPC.warp 'direct 1 8' at boot + [Debug] DirectAnyScene=1 (the old bug)")
            r.case_dies("fatal", base({("Debug", "DirectAnyScene"): "1"}), FATAL_BOX, "fatal", "Failed open file",
                        early_warp="direct 1 8")
        if "held" in only and not pids_of(chris):
            say("case held: same start without DirectAnyScene (the fix: the direct waits for the title)")
            r.case_plays("held", base(), ["-KeepRedirect"], "direct 1 8", STALE)
        if "cleared" in only and not pids_of(chris):
            say("case cleared: start_copy.ps1 -Warp 'direct 1 8' with a stale Redirect in the ini")
            r.case_plays("cleared", base(), ["-Warp", "direct 1 8"], None, "")
        if "exception" in only and not pids_of(chris):
            say("case exception: [Debug] TestCrash=12 in a copy")
            r.case_dies("exception", base({("Debug", "TestCrash"): "12"}), FATAL_EXC, "exception", "0xC0000005")
    finally:
        open(r.ini, "wb").write(orig)
        w = os.path.join(r.g, "LPC.warp")
        if os.path.exists(w):
            os.remove(w)
        say("LPC.ini restored")
    bad = [x for x in r.results if not x["ok"]]
    say("%s: %d checks, %d failed, %.0f s" % ("PASS" if not bad else "FAIL", len(r.results), len(bad), time.time() - t0))
    out = a.json or os.path.join(ROOT, "work", "scratch", "hush", "copy_fatal_silent-%s.json" % time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    json.dump({"copy": a.copy, "results": r.results}, open(out, "w"), indent=1)
    say("results: " + out)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
