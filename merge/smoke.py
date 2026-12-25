"""After-merge smoke test in one game copy (Merge, 2026-11-06).

  python work\\merge\\smoke.py LP2p --build work\\scratch\\merge\\build [--json out.json] [--keep]
  python work\\merge\\smoke.py LP2p --no-install            (whatever is installed in the copy)
  --stops "lp1 223,lp1 104,lp1 111,dev,lp2 1 1"            (default; 'dev' = the dev room)

1. refuses game\\LP2 (Chris's copy) and a copy whose LP2DX11.exe already runs
2. installs the build (gamecopy\\install_build.ps1) unless --no-install
3. starts the copy without focus: work\\gamecopy\\start_copy.ps1 -Guard when it exists (Gate), else
   CreateProcess(SW_SHOWNOACTIVATE) + our own foreground watch; 'direct 1 8' into LPC.warp after 10 s
4. per stop: door warp, wait for the load (warp status done + player readable + game updates running), settle,
   then check: door status (errors in the last 60 s, game updates/s, render fps), no new file in crash\\, no new
   ERROR / MISMATCH / crash report line in LPC.log since the stop began, one `shot`
5. quits the copy (WM_CLOSE, then taskkill if it hangs) and checks crash\\ once more
Before 2 (Pipeline 2026-11-29): the copy's LPC.ini takes Chris's gameplay keys (gamecopy\\ini_sync.py; --no-sync-ini).
Output: JSON (default work\\scratch\\merge\\smoke-<copy>-<time>.json) + a one-screen PASS/FAIL summary.
Exit code: 0 all PASS, 1 a FAIL, 2 refused / couldn't start.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import datetime
import json
import os
import re
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

sys.path.insert(0, os.path.join(ml.WORK, "door"))
import door  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(ml.HERE), "gamecopy"))   # Turbo 2026-11-29: warm.py (this tree's)

AGENT = "merge"
DEFAULT_STOPS = "lp1 223,lp1 104,lp1 111,dev,lp2 1 1"
ERR_RX = re.compile(r"\b(ERROR|MISMATCH|crash report)\b")
u32 = ctypes.windll.user32
k32 = ctypes.windll.kernel32
try:
    u32.SetProcessDPIAware()  # real pixels for window rects / screen sizes
except Exception:
    pass
GOLDEN = os.path.join(ml.HERE, "golden")
HUD_RES = "5120x1440,1920x1080"
# HUD / menu stops: (name, how): 'menu' = the title / main menu (before gameplay), 'pause' = our pause menu
# (ui.pause), else a level to warp to, compared on the HUD layer only (shot.hideHud difference)
# (the pause menu is opened in the dev room: an LP1 stage start can run an opening cut-scene)
HUD_STOPS = [("menu", None), ("lp1_104", "lp1 104"), ("dev", "dev"), ("pause", "pause")]
HUD_WAIT = 10.0  # s after a load: the spawn-in plays first, LP2's HUD comes up after it


# ---------------------------------------------------------------- windows / processes
def copy_pids(copy):
    exe = os.path.join(ml.GAME, copy, "LP2DX11.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    pids = []
    for l in out.splitlines():
        if "|" in l:
            p, path = l.split("|", 1)
            if path.strip().lower() == exe:
                pids.append(int(p))
    return pids


KILLED = {}         # copy -> pid of our own game we ended there last (Turbo3 2026-12-24)
GONE_WAIT_S = 20.0


def wait_gone(copy, pid, limit=None):
    """Until our own ended game is really gone: the process has exited AND is out of the process list, which the next start's
    "already runs" check reads. On a full PC that took more than 3 s after taskkill (train 20261224-145113: LP2q's retry was
    refused because of its own game). Seconds waited, or None when it is still there after limit."""
    limit = GONE_WAIT_S if limit is None else limit
    t = time.time()
    while alive(pid) or pid in copy_pids(copy):
        if time.time() - t >= limit:
            return None
        time.sleep(0.5)
    return time.time() - t


def alive(pid):
    h = k32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return False
    code = wt.DWORD()
    k32.GetExitCodeProcess(h, ctypes.byref(code))
    k32.CloseHandle(h)
    return code.value == 259  # STILL_ACTIVE


def win_pid(h):
    p = wt.DWORD()
    u32.GetWindowThreadProcessId(h, ctypes.byref(p))
    return p.value


def title(h):
    b = ctypes.create_unicode_buffer(256)
    u32.GetWindowTextW(h, b, 256)
    return b.value


def windows_of(pid):
    res = []
    CB = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    def cb(h, _):
        if win_pid(h) == pid and u32.IsWindowVisible(h):
            res.append(h)
        return True
    u32.EnumWindows(CB(cb), 0)
    return res


def foreground():
    h = u32.GetForegroundWindow()
    return h, win_pid(h) if h else 0


def push_back(h, prev):
    """The copy's window to the bottom without activating it, foreground back to prev (as start_copy.ps1)."""
    u32.SetWindowPos(h, 1, 0, 0, 0, 0, 0x1 | 0x2 | 0x10)
    if prev and u32.IsWindow(prev):
        if u32.SetForegroundWindow(prev) and u32.GetForegroundWindow() == prev:
            return True
        me = k32.GetCurrentThreadId()
        t = u32.GetWindowThreadProcessId(h, None)
        att = u32.AttachThreadInput(me, t, True)
        u32.SetForegroundWindow(prev)
        if att:
            u32.AttachThreadInput(me, t, False)
        return u32.GetForegroundWindow() == prev
    return False


class FocusWatch(threading.Thread):
    """Our own watch when start_copy.ps1's guard isn't there: pushes the copy back whenever it takes the front."""

    def __init__(self, pid, log):
        super().__init__(daemon=True)
        self.pid, self.log, self.stop, self.pushes = pid, log, False, 0

    def run(self):
        prev = None
        while not self.stop and alive(self.pid):
            h, p = foreground()
            if p == self.pid:
                ok = push_back(h, prev)
                self.pushes += 1
                self.log("focus: the copy came to the front: pushed back (%s)" % ("ok" if ok else "NOT restored"))
            elif h:
                prev = h
            time.sleep(0.1)


def set_ini(path, items):
    """Set [Section] Key=Value lines in an LPC.ini, keeping everything else (CRLF, latin-1 bytes)."""
    lines = open(path, "rb").read().decode("latin-1").splitlines()
    for sect, key, val in items:
        cur, start, end, done = None, None, None, False
        for i, l in enumerate(lines):
            m = re.match(r"^\s*\[(.+)\]\s*$", l)
            if m:
                if cur and cur.lower() == sect.lower() and end is None:
                    end = i
                cur = m.group(1)
                if cur.lower() == sect.lower() and start is None:
                    start = i
                continue
            if cur and cur.lower() == sect.lower() and re.match(r"^\s*%s\s*=" % re.escape(key), l, re.I):
                lines[i] = "%s=%s" % (key, val)
                done = True
                break
        if done:
            continue
        if start is None:
            lines += ["[%s]" % sect, "%s=%s" % (key, val)]
        else:
            lines.insert(end if end is not None else len(lines), "%s=%s" % (key, val))
    open(path, "wb").write(("\r\n".join(lines) + "\r\n").encode("latin-1"))


class OffScreen(threading.Thread):
    """Keeps the copy's window off every monitor (left of the virtual screen), at the bottom of the z-order and never
    activated: a 5120x1440 test window would otherwise cover Chris's whole 32:9 screen whenever it shows up."""

    def __init__(self, pid, log):
        super().__init__(daemon=True)
        self.pid, self.log, self.stop, self.moves = pid, log, False, 0

    def run(self):
        vx, vy = u32.GetSystemMetrics(76), u32.GetSystemMetrics(77)
        vw, vh = u32.GetSystemMetrics(78), u32.GetSystemMetrics(79)
        while not self.stop and alive(self.pid):
            for h in windows_of(self.pid):
                r = wt.RECT()
                u32.GetWindowRect(h, ctypes.byref(r))
                w = r.right - r.left
                if r.right > vx and r.left < vx + vw and r.bottom > vy and r.top < vy + vh:  # on some monitor
                    u32.SetWindowPos(h, 1, vx - w - 200, vy, 0, 0, 0x1 | 0x10)  # HWND_BOTTOM, NOSIZE | NOACTIVATE
                    self.moves += 1
                    if self.moves <= 3:
                        self.log("window %dx%d moved off-screen to x=%d" % (w, r.bottom - r.top, vx - w - 200))
            time.sleep(0.1)


def start_plain(gdir):
    class SI(ctypes.Structure):
        _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
                    ("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD),
                    ("dwXCountChars", wt.DWORD), ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                    ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                    ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
                    ("hStdError", wt.HANDLE)]

    class PI(ctypes.Structure):
        _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]
    si = SI()
    si.cb = ctypes.sizeof(SI)
    si.dwFlags = 1
    si.wShowWindow = 4  # SW_SHOWNOACTIVATE
    pi = PI()
    exe = os.path.join(gdir, "LP2DX11.exe")
    cmd = ctypes.create_unicode_buffer('"%s"' % exe)
    if not k32.CreateProcessW(exe, cmd, None, None, False, 0, None, gdir, ctypes.byref(si), ctypes.byref(pi)):
        raise OSError("CreateProcess failed: %d" % k32.GetLastError())
    k32.CloseHandle(pi.hThread)
    k32.CloseHandle(pi.hProcess)
    return pi.dwProcessId


# ---------------------------------------------------------------- the test
# ---------------------------------------------------------------- scenarios of the tree under test (Train 2026-11-24)
# The scenario files find game\ / door\ / lp1-port\ by their own depth (<project>\<work folder>\scenarios\suite\x.py:
# lib.ROOT, objective.py, hint_coop.py ...), so they can't run where the gate worktree is (work\scratch\merge\wt is
# three levels deeper). The folders they use are copied from the checkout under test into a folder next to the
# teammates' worktrees: <project>\work-gatescen (lab clones: <project>\<clone>-gatescen). Only the gate writes it,
# under the gate lock; it's wiped and refilled on every scenario run.
SCEN_DIRS = ("scenarios", "door", "lp1ref", "gamecopy", "lp1-port", "structure", "motion")   # --data converters read these (lp1_doors.py: structure\lp1\mission_tables.csv, motion\lmt.py; Mend)
SCEN_STAGE = os.path.join(ml.ROOT, os.path.basename(ml.WORK) + "-gatescen")
_STAGE_MARK = ".gate-scenario-stage"


def stage_scenarios(checkout):
    """Copies the tracked + untracked (not ignored) files of SCEN_DIRS from checkout (the gate worktree) into
    SCEN_STAGE; returns SCEN_STAGE. Refuses to wipe a folder that isn't its own stage."""
    import shutil
    if os.path.isdir(SCEN_STAGE):
        if not os.path.exists(os.path.join(SCEN_STAGE, _STAGE_MARK)):
            raise RuntimeError("%s exists and isn't the gate's scenario stage (no %s): not touching it" % (
                SCEN_STAGE, _STAGE_MARK))
        for e in os.listdir(SCEN_STAGE):
            p = os.path.join(SCEN_STAGE, e)
            if os.path.islink(p) or (os.name == "nt" and os.path.isdir(p) and
                                     ctypes.windll.kernel32.GetFileAttributesW(p) & 0x400):
                raise RuntimeError("%s is a link / junction: not wiping the stage" % p)
            if os.path.isdir(p):
                shutil.rmtree(p)
            elif e != _STAGE_MARK:
                os.remove(p)
    os.makedirs(SCEN_STAGE, exist_ok=True)
    open(os.path.join(SCEN_STAGE, _STAGE_MARK), "w").write("the merge gate's copy of the scenario tree under test\n")
    n = 0
    for rel in ml.git(checkout, "ls-files", "--cached", "--others", "--exclude-standard", "--", *SCEN_DIRS).splitlines():
        src = os.path.join(checkout, rel)
        if not rel or not os.path.isfile(src):
            continue
        dst = os.path.join(SCEN_STAGE, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
        n += 1
    # gitignored files the tree under test doesn't have (converter data, e.g. lp1-port\crumble_data): the main
    # checkout's (Train 2026-11-24: --data converters run from here too)
    for rel in ml.git(ml.WORK, "ls-files", "--others", "--ignored", "--exclude-standard", "--", *SCEN_DIRS).splitlines():
        if not rel or "__pycache__" in rel:
            continue
        src, dst = os.path.join(ml.WORK, rel), os.path.join(SCEN_STAGE, rel)
        if os.path.isfile(src) and not os.path.exists(dst):
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
    if not os.path.exists(os.path.join(SCEN_STAGE, "scenarios", "run.py")):
        raise RuntimeError("no scenarios\\run.py in %s" % checkout)
    return SCEN_STAGE


CORE_RX = re.compile(r"^dll/(?!src/(lp1|ui|door)/)", re.I)   # DLL code outside the LP1 runtime / our UI = core: every stop
LP1_STOPS = {"223": "lp1 223", "104": "lp1 104", "111": "lp1 111"}


def pick_stops(files, default=DEFAULT_STOPS):
    """Turbo2 2026-12-02: the level stops a change needs (train smokes; nightly and --full-stops keep all 5):
      - any DLL file outside dll\\src\\lp1, ui and door (warp, hooks, crash, feel, cheats, headers, build.bat ...):
        all stops
      - dll\\src\\lp1\\ or lp1-port\\ files: the LP1 stops of the stages their names carry (stage_s111.cpp,
        lp1_s223_extra.cpp; s223 / s104 / s111), every LP1 stop when a name carries none or another stage
      - dll\\src\\ui\\: dev + lp2 1 1 (+ lp1 223); dll\\src\\door\\ (the dev door): dev (+ lp1 223)
      - anything else (scenarios, notes, tools, merge): lp1 223 only (one load as a sanity check)
    Returns (stops string, why)."""
    allst = [s.strip() for s in default.split(",") if s.strip()]
    files = [f.replace("\\", "/") for f in files if f]
    core = [f for f in files if CORE_RX.match(f)]
    if core:
        return ",".join(allst), "DLL core changed (%s): all stops" % ", ".join(core[:3])
    want, why = ["lp1 223"], []
    for f in files:
        low = f.lower()
        if low.startswith("dll/src/lp1/") or low.startswith("lp1-port/"):
            st = set(re.findall(r"s(\d{3})", os.path.basename(low)))
            hit = [LP1_STOPS[s] for s in st if s in LP1_STOPS]
            if not hit or len(hit) < len(st):
                hit = list(LP1_STOPS.values())
            for h in hit:
                if h not in want:
                    want.append(h)
            why.append(os.path.basename(f))
        elif low.startswith("dll/src/door/"):   # the dev door: the same on every stage: one LP1 stop + the dev room
            if "dev" not in want:
                want.append("dev")
            why.append(os.path.basename(f))
        elif low.startswith("dll/src/ui/"):
            for h in ("dev", "lp2 1 1"):
                if h not in want:
                    want.append(h)
            why.append(os.path.basename(f))
    out = [s for s in allst if s in want] + [s for s in want if s not in allst]
    return ",".join(out), ("from %s" % ", ".join(sorted(set(why))[:6]) if why else "no game code changed: lp1 223 only")


MIN_RATE = 10.0       # a level stop's bar: game updates/s and render fps
RATE_STEADY = 3       # after a reading below it: this many fresh door windows in a row at or above the bar ...
RATE_WAIT = 15.0      # ... within this many seconds
RATE_STEP = 1.1       # the door closes a window every second
RATE_WAIT_BUSY = 60.0  # ... longer while the whole PC's CPU is this busy (another program's load, not the level) ...
CPU_BUSY = 0.95        # ... (one game can't fill 32 threads)


def cpu_times():
    """(idle, total) of the whole PC since boot (GetSystemTimes; kernel includes idle)"""
    import ctypes
    from ctypes import wintypes as wt
    a = [wt.FILETIME() for _ in range(3)]
    if not ctypes.windll.kernel32.GetSystemTimes(*[ctypes.byref(x) for x in a]):
        return 0, 0
    idle, kern, user = [(x.dwHighDateTime << 32) | x.dwLowDateTime for x in a]
    return idle, kern + user


def warp_over(w):
    """Turbo3 2026-12-22: is the warp just sent over (done / failed)? The door answers `warp` before the game thread
    takes it, and until then `warp status` still has the PREVIOUS warp's state with the text "queued: <level>": 113 of
    1,124 recorded stops took that old "done" as theirs (load 0.0 s), so a warp that then failed would have passed
    unseen. A queued / held request is never over."""
    return w.get("state") in ("done", "failed") and not w.get("queued") and not w.get("held") and \
        not str(w.get("text", "")).startswith("queued:")


class Smoke:
    def __init__(self, copy, build=None, install=True, stops=DEFAULT_STOPS, keep=False, settle=4.0):
        self.copy, self.build, self.install, self.keep, self.settle = copy, build, install, keep, settle
        self.scenarios = None  # tags for Probe's scenario runner (work\scenarios), run after the stops
        self.scenario_tree = None  # checkout whose scenarios\ to run (the gate: its worktree = the merge result)
        # Pipeline 2026-11-29: a train shard runs a given list of scenario files (run.py --only, in that order) from a
        # suite staged once for all shards (stage_scenarios wipes the stage: parallel shards must not each stage it)
        self.scenario_files = None
        self.scenario_stage = None
        self.sync_ini = True       # Pipeline 2026-11-29: Chris's gameplay keys into the copy first (gamecopy\ini_sync.py)
        self.claimant = None       # install_build.ps1 -Claimant (a copy the train claimed with CLAIM.txt)
        self.tag = ""              # line prefix when several smokes print at once (train shards)
        # Turbo 2026-11-29: warm copies (gamecopy\warm.py). warm = reuse the copy when it already runs this build
        # (same host + module fingerprints, warm_fp), swap only lpc_game.dll when just the module differs, restart
        # otherwise; and leave it running at the end (warm.py reap closes idle ones). data_changed: restart anyway.
        self.warm = False
        self.warm_fp = None
        self.data_changed = False
        # Turbo2 2026-12-02: pull = a shared queue folder (run.py --pull) instead of scenario_files; light = start the
        # copy in light mode (gamecopy\light.py: 640x360, [Dev] LightFps) and take only novisual items; run_context =
        # env LPC_RUN_CONTEXT for run.py's history lines (merge\flaketrack.py)
        self.pull = None
        self.light = False
        self.failed_dir = None     # Turbo3 2026-12-25: where run.py writes a failed scenario's details at once (LPC_FAILED_DIR)
        self.run_context = None
        self.run_args = []         # Turbo2: more run.py arguments (trainbench: --no-bail for the old behaviour)
        self.gdir = os.path.join(ml.GAME, copy)
        self.stops = [s.strip() for s in stops.split(",") if s.strip()]
        self.events = []
        self.res = {"copy": copy, "build": build, "started": datetime.datetime.now().isoformat(timespec="seconds"),
                    "stops": [], "verdict": "FAIL"}
        self.pid = None
        self.watch = None
        self.log_pos = 0

    def say(self, s):
        line = "[%s] %s%s" % (datetime.datetime.now().strftime("%H:%M:%S"), self.tag, s)
        print(line, flush=True)
        self.events.append(line)

    def call(self, *a, timeout=30):
        try:
            return door.call(*a, instance=self.copy, agent=AGENT, timeout=timeout)
        except Exception as e:  # door not open (yet / any more)
            return {"ok": False, "error": str(e)}

    def crash_files(self):
        d = os.path.join(self.gdir, "crash")
        try:
            return set(os.listdir(d))
        except OSError:
            return set()

    def new_log_lines(self):
        p = os.path.join(self.gdir, "LPC.log")
        try:
            with open(p, "rb") as f:
                f.seek(0, 2)
                end = f.tell()
                if end < self.log_pos:
                    self.log_pos = 0
                f.seek(self.log_pos)
                data = f.read()
                self.log_pos = end
            return data.decode("utf-8", "replace").splitlines()
        except OSError:
            return []

    def guard_lines(self):
        """New lines of start_copy.ps1's focus-guard.log since the start."""
        p = os.path.join(self.gdir, "focus-guard.log")
        try:
            with open(p, "rb") as f:
                f.seek(getattr(self, "guard_pos", 0))
                data = f.read()
                self.guard_pos = f.tell()
            return data.decode("utf-8", "replace").splitlines()
        except OSError:
            return []

    def fg_check(self, where):
        """True unless the copy holds the foreground unexplained. With start_copy.ps1's guard running, we never push
        the window back ourselves: the guard does that, and it lets Chris bring the copy to the front on purpose
        (click / alt-tab) - that's a look, not a failure."""
        for l in self.guard_lines():
            if "by the user" in l or "after a click" in l:
                self.user_looked = True
                self.res.setdefault("focus_events", []).append("%s: %s" % (where, l.split(": ", 2)[-1][:120]))
            elif "came to the front" in l:
                self.res.setdefault("focus_events", []).append("%s: %s" % (where, l.split(": ", 2)[-1][:120]))
        h, p = foreground()
        if not (self.pid and p == self.pid):
            return True
        if self.res.get("launcher", "").startswith("start_copy"):
            if getattr(self, "user_looked", False):
                self.say("focus: the copy is in front at %s because the user brought it there (guard: allowed)" % where)
                return True
            self.say("FOCUS: the copy holds the foreground at %s and the guard log has no user action" % where)
            self.res.setdefault("focus_events", []).append(where + ": in front, unexplained")
            return False
        ok = push_back(h, None)
        self.say("FOCUS: the copy held the foreground at %s: pushed back (%s)" % (where, ok))
        self.res.setdefault("focus_events", []).append(where)
        return False

    # -- phases
    def preflight(self):
        if self.copy.upper() == "LP2" or not re.match(r"^LP2[a-z]$", self.copy):
            return "refused: %s is not a test copy (never Chris's game\\LP2)" % self.copy
        if not os.path.exists(os.path.join(self.gdir, "LP2DX11.exe")):
            return "refused: game\\%s not found" % self.copy
        pids = copy_pids(self.copy)
        if pids and not self.warm and pids == [KILLED.get(self.copy)]:   # our own last game, not gone yet: wait for it
            left = wait_gone(self.copy, pids[0])
            self.say("our own last game (pid %d) was still there: %s" % (pids[0], "still not gone after %.0f s" % GONE_WAIT_S
                                                                         if left is None else "gone %.1f s later" % left))
            pids = copy_pids(self.copy)
        if pids and not self.warm:
            return "refused: game\\%s\\LP2DX11.exe already runs (pid %s)" % (self.copy, pids)
        if pids and self.warm:   # Turbo 2026-11-29: only a game warm.py started (its recorded pid) is reused
            import warm as W
            st = W.read_state(self.copy)
            if pids != [st.get("pid")]:
                return "refused: game\\%s\\LP2DX11.exe runs (pid %s) but warm.py didn't start it (recorded %s)" % (
                    self.copy, pids, st.get("pid"))
        ini = os.path.join(self.gdir, "LPC.ini")
        txt = open(ini, encoding="utf-8", errors="replace").read() if os.path.exists(ini) else ""
        sect = None
        vals = {}
        for l in txt.splitlines():
            m = re.match(r"^\s*\[(.+)\]\s*$", l)
            if m:
                sect = m.group(1)
                continue
            m = re.match(r"^\s*([^;=]+?)\s*=\s*(.*?)\s*$", l)
            if m and sect:
                vals["%s.%s" % (sect, m.group(1))] = m.group(2)
        if vals.get("Dev.Door") != "1" or vals.get("Dev.Enabled") != "1":
            return "refused: game\\%s\\LPC.ini needs [Dev] Enabled=1 and Door=1" % self.copy
        self.res["ini"] = {k: vals.get(k) for k in ("LP1Test.Mission", "LP1Test.Redirect", "LP1Test.Effects",
                                                     "Dev.BackgroundInput", "Dev.NoActivate")}
        for f in ("door-log.csv", "LPC.warp", "LPC.ini", "stats.json"):
            p = os.path.join(self.gdir, f)
            if os.path.exists(p):
                n = os.stat(p).st_nlink
                if n > 1:
                    return "refused: game\\%s\\%s has %d hard links (shared with another copy: tell the lead)" % (
                        self.copy, f, n)
        return None

    def do_install(self):
        if not self.install or not self.build:
            return True
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                            os.path.join(ml.WORK, "gamecopy", "install_build.ps1"), "-Build", self.build, "-Copy",
                            self.copy] + (["-Claimant", self.claimant] if self.claimant else []),
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        self.say("install: %s" % (r.stdout.strip() or r.stderr.strip()))
        return r.returncode == 0

    def start(self, warp=True, offscreen=False, before_gameplay=None):
        """Start the copy without focus. warp: 'direct 1 8' 10 s after the start; before_gameplay(self) runs once the
        door is up at the title (then we write the warp ourselves); offscreen: keep the window off every monitor."""
        w = os.path.join(self.gdir, "LPC.warp")
        if os.path.exists(w):
            os.remove(w)  # a stale request at boot runs before init (coverage_tour: crashed)
        self.crash0 = self.crash_files()
        try:
            self.guard_pos = os.path.getsize(os.path.join(self.gdir, "focus-guard.log"))
        except OSError:
            self.guard_pos = 0
        self.user_looked = False
        script = os.path.join(ml.WORK, "gamecopy", "start_copy.ps1")
        t0 = time.time()
        own_warp = not warp or before_gameplay is not None or not os.path.exists(script)
        self.res["launcher"] = "start_copy.ps1" if os.path.exists(script) else "smoke.py (CreateProcess, no activate)"
        if os.path.exists(script):
            self.launched = True   # from here on quit() closes the copy even if this method dies before the pid
            args = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Copy", self.copy,
                    "-GuardSeconds", "15", "-Guard"]
            if not own_warp:
                args += ["-Warp", "direct 1 8", "-WarpDelay", "10"]
            pr = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
            for l in pr.stdout:
                if l.strip():
                    self.say("start_copy: " + l.strip())
                m = re.search(r"started pid (\d+)", l)
                if m:
                    self.pid = int(m.group(1))
                    t0 = time.time()   # Pipeline2: a wait for a copy slot (pool.py slot) doesn't eat the start-up timeouts
                    break
            if not self.pid:
                pr.wait()
                self.say("start_copy.ps1 didn't start the copy (exit %d)" % pr.returncode)
                return False

            def drain():
                for l in pr.stdout:
                    if l.strip():
                        self.say("start_copy: " + l.strip())
                pr.wait()
                self.res["start_copy_exit"] = pr.returncode
            self.drainer = threading.Thread(target=drain, daemon=True)
            self.drainer.start()
        else:  # lead 2026-11-06: copies start ONLY through start_copy.ps1 (start_plain / FocusWatch kept, unused)
            self.say("refused: %s is missing (game copies start only through it)" % script)
            return False
        if offscreen:
            self.mover = OffScreen(self.pid, self.say)
            self.mover.start()
        self.res["pid"] = self.pid
        # door up
        while time.time() - t0 < 120:
            if not alive(self.pid):
                self.say("the copy exited during start-up")
                return False
            if self.call("ping").get("ok"):
                break
            time.sleep(1)
        else:
            self.say("no door after 120 s")
            return False
        if before_gameplay:
            while time.time() - t0 < 60 and self.call("status").get("scene") not in ("aTitle", "aGuide", "aMainMenu"):
                time.sleep(0.5)
            before_gameplay(self)
        if own_warp:
            while time.time() - t0 < 10:
                time.sleep(0.5)
            with open(w, "w") as f:
                f.write("direct 1 8")
            self.say("LPC.warp <- direct 1 8")
            t0 = time.time()
        while time.time() - t0 < 150:
            s = self.call("status")
            # the area is up and the character readable (the scene on top may be an opening aEvent: fine, a warp
            # from a campaign area's cut-scene is a direct load too)
            if (s.get("scene") == "aArea_1_08" or s.get("area") == "aArea_1_08") and self.call("read", "player").get("ok"):
                break
            if not alive(self.pid):
                self.say("the copy exited before gameplay")
                return False
            time.sleep(1)
        else:
            self.say("not in gameplay 150 s after start (scene %s)" % self.call("status").get("scene"))
            return False
        self.res["boot_s"] = round(time.time() - t0, 1)
        self.say("in gameplay (aArea_1_08) %.1f s after %s" % (self.res["boot_s"], "the warp" if own_warp else "start"))
        self.fg_check("boot")
        return True

    def warp_args(self, stop):
        p = stop.split()
        if p[0] == "dev":
            return ["warp", "dev"] + p[1:]
        return ["warp"] + p

    def run_stop(self, stop):
        r = {"stop": stop, "verdict": "FAIL", "reasons": []}
        ml.check_stop("stop " + stop)
        self.new_log_lines()  # baseline: only lines from now on count
        crash_before = self.crash_files()
        t0 = time.time()
        a = self.call(*self.warp_args(stop))
        if not a.get("ok"):
            r["reasons"].append("warp refused: %s" % a.get("error"))
            return r
        state, text = "", ""
        while time.time() - t0 < 90:
            w = self.call("warp", "status")
            state, text = w.get("state", ""), w.get("text", "")
            if warp_over(w):
                break
            if not alive(self.pid):
                break
            time.sleep(0.25)
        r["warp"] = {"state": state, "text": text}
        if state != "done":
            r["reasons"].append("warp %s after %.0f s: %s" % (state or "no answer", time.time() - t0, text))
        # character live and updates running
        while time.time() - t0 < 100 and alive(self.pid):
            if self.call("read", "player").get("ok") and (self.call("status").get("game_updates_per_s") or 0) > 0:
                break
            time.sleep(0.5)
        r["load_s"] = round(time.time() - t0, 2)
        time.sleep(self.settle)
        if not alive(self.pid):
            r["reasons"].append("the game process ended")
            r["crash_files"] = sorted(self.crash_files() - crash_before)
            return r
        s = self.call("status")
        r["status"] = {k: s.get(k) for k in ("scene", "area", "render_fps", "game_updates_per_s", "errors_last_60s",
                                             "player_pos", "module")}
        errs = s.get("errors_last_60s")
        nerr = errs if isinstance(errs, int) else (len(errs) if isinstance(errs, list) else 0)
        if nerr:
            r["reasons"].append("door: %d error(s) in the last 60 s" % nerr)
        ups = s.get("game_updates_per_s") or 0
        fps = s.get("render_fps") or 0
        if ups < MIN_RATE or fps < MIN_RATE:
            ups, fps = self.steady_rate(r, ups, fps)
        starved = " with the whole PC's CPU %.0f %% busy" % (100 * r["cpu_busy"]) if r.get("cpu_busy", 0) >= CPU_BUSY else ""
        if ups < MIN_RATE:
            r["reasons"].append("game updates/s %.1f (< 10)%s" % (ups, starved))
        if fps < MIN_RATE:
            r["reasons"].append("render fps %.1f (< 10)%s" % (fps, starved))
        sh = self.call("shot")
        path = sh.get("path") or sh.get("file") or sh.get("png") or ""
        if sh.get("ok") and path:
            for _ in range(40):
                if os.path.exists(path if os.path.isabs(path) else os.path.join(self.gdir, path)):
                    break
                time.sleep(0.25)
        r["shot"] = path if sh.get("ok") else ("FAILED: %s" % sh.get("error"))
        if not sh.get("ok"):
            r["reasons"].append("shot failed: %s" % sh.get("error"))
        bad = [l for l in self.new_log_lines() if ERR_RX.search(l)]
        r["log_errors"] = bad[:20]
        if bad:
            r["reasons"].append("LPC.log: %d new ERROR/MISMATCH line(s), first: %s" % (len(bad), bad[0][:160]))
        nc = sorted(self.crash_files() - crash_before)
        r["crash_files"] = nc
        if nc:
            r["reasons"].append("new crash report(s): %s" % ", ".join(nc))
        if not self.fg_check(stop):
            r["reasons"].append("the copy had the foreground (pushed back)")
        r["verdict"] = "PASS" if not r["reasons"] else "FAIL"
        self.say("%s: %s, load %.1f s, %s fps, %s updates/s%s%s" % (
            stop, r["verdict"], r["load_s"], _f(fps), _f(ups), ("; " + "; ".join(r["reasons"])) if r["reasons"] else "",
            ("; NOTE " + r["hitch"]["note"]) if r.get("hitch") else ""))
        return r

    def steady_rate(self, r, ups, fps):
        """Turbo3 2026-12-22: the door's rates are ONE window (>= 1 s between two game updates; a hitch stretches it), so
        a reading below MIN_RATE can be a hitch or a starved PC and not the level: train 20261222-135010 read 2.9 fps on
        lp1 223 once, 117 in its next smoke. Seen again 15:02 the same day on main's code: 0.9-9.4 fps for 15 s, LPC.log
        "PC CPU 100% busy [STARVED ... the PC was busy, not LP2]", median frame 9.9 ms.
        Same bar, more windows: the stop passes only when RATE_STEADY fresh windows in a row are all >= MIN_RATE, within
        RATE_WAIT s (while the whole PC is CPU_BUSY: until RATE_WAIT s after that, RATE_WAIT_BUSY at most); else the last
        low reading counts. The low reading stays in the result (r["hitch"] / r["low_rates"], r["cpu_busy"])."""
        low = [round(min(ups, fps), 1)]
        t0, good, last = time.time(), 0, (ups, fps)
        end, cpu, r["cpu_busy"] = t0 + RATE_WAIT, cpu_times(), 0.0
        while time.time() < end and alive(self.pid):
            time.sleep(RATE_STEP)
            c = cpu_times()
            busy = 1.0 - (c[0] - cpu[0]) / float(c[1] - cpu[1]) if c[1] > cpu[1] else 0.0
            cpu = c
            r["cpu_busy"] = max(r["cpu_busy"], round(busy, 2))
            if busy >= CPU_BUSY:
                end = min(t0 + RATE_WAIT_BUSY, time.time() + RATE_WAIT)
            s = self.call("status")
            u, f = s.get("game_updates_per_s") or 0, s.get("render_fps") or 0
            if (u, f) == (ups, fps):
                continue        # the same window as before: the game thread hasn't finished a new one
            ups, fps = u, f
            if min(u, f) < MIN_RATE:
                good = 0
                low.append(round(min(u, f), 1))
                last = (u, f)
            else:
                good += 1
                if good >= RATE_STEADY:
                    r["hitch"] = {"low": low, "after_s": round(time.time() - t0, 1),
                                  "note": "%s fps / updates/s at first, steady %.1f after %.0f s more (%s, not the level)" % (
                                      " / ".join(str(x) for x in low[:4]), min(u, f), time.time() - t0,
                                      "the PC's CPU was %.0f %% busy" % (100 * r["cpu_busy"]) if r["cpu_busy"] >= CPU_BUSY
                                      else "a hitch")}
                    r["status"].update(render_fps=f, game_updates_per_s=u)
                    return u, f
        r["low_rates"] = low
        return last

    def do_sync_ini(self):
        """Pipeline 2026-11-29: the copy takes Chris's gameplay keys (gamecopy\\ini_sync.py; train 20261128-125115 lost
        5 members to a smoke copy with [LP1Test] Effects=0). Never fails the smoke: a problem is logged."""
        if not self.sync_ini:
            return
        try:
            sys.path.insert(0, os.path.join(ml.WORK, "gamecopy"))
            import ini_sync
            ch = ini_sync.sync(self.copy, log=lambda s: None)
            self.res["ini_sync"] = ["[%s] %s: %s -> %s" % c for c in ch]
            if ch:
                self.say("ini sync: %d key(s) set to Chris's (%s)" % (len(ch), ", ".join(
                    "%s.%s=%s" % (s, k, "(removed)" if n is None else n) for s, k, _, n in ch)[:300]))
        except Exception as e:  # noqa: BLE001
            self.say("ini sync FAILED (smoke goes on with the copy's own ini): %s" % e)
            self.res["ini_sync"] = "failed: %s" % e

    def run_scenarios(self, tags):
        """Probe's proposal (Probe.md, 2026-11-06): its runner attaches to the running copy (doesn't start / quit it).
        A smoke stop 'scenarios': FAIL when the runner exits != 0; its JSON path in the result."""
        r = {"stop": "scenarios", "verdict": "FAIL", "reasons": []}
        base = ml.WORK
        if self.scenario_stage:   # Pipeline 2026-11-29: staged once by the train for all its shards
            base = self.scenario_stage
            r["suite_from"] = self.scenario_tree
        elif self.scenario_tree:
            # Train 2026-11-24 (lead: Cine2's gate21 ran main's suite, so its new demo_skip_warp.py "had no
            # scenarios"): the suite of the tree under test, staged next to the worktrees (see stage_scenarios)
            try:
                base = stage_scenarios(self.scenario_tree)
            except Exception as e:
                r["reasons"].append("couldn't stage the scenarios of %s: %s" % (self.scenario_tree, e))
                return r
            r["suite_from"] = self.scenario_tree
            self.say("scenarios: suite of %s (staged in %s)" % (self.scenario_tree, base))
        run = os.path.join(base, "scenarios", "run.py")
        if not os.path.exists(run):
            r["reasons"].append(r"%s not found" % run)
            return r
        out = os.path.join(ml.SCRATCH, "scenarios-%s-%s.json" % (self.copy, datetime.datetime.now().strftime("%H%M%S")))
        t0 = time.time()
        pick = ["--only", ",".join(os.path.splitext(f)[0] for f in self.scenario_files)] if self.scenario_files \
            else ["--tags", tags]
        if self.pull:   # Turbo2: the round's shared queue (and a hung copy stops its runner: the train restarts it)
            pick = ["--pull", self.pull, "--bail"] + (["--light-copy"] if self.light else [])
        env = dict(os.environ)
        if self.run_context:
            env["LPC_RUN_CONTEXT"] = self.run_context
        if self.failed_dir:
            env["LPC_FAILED_DIR"] = self.failed_dir
        p = subprocess.Popen([sys.executable, run, os.path.join(base, "scenarios", "suite"), "--copy", self.copy]
                             + pick + list(self.run_args) + ["--json", out, "--agent", AGENT], stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, text=True, encoding="utf-8", errors="replace", cwd=base, env=env)
        last = []
        for l in p.stdout:         # Turbo3 2026-12-25: a failure is said the moment run.py has written its details
            if l.strip():
                last.append(l.rstrip("\n"))
            if l.startswith("  DETAILS "):
                self.say("failed already (the run goes on): " + l.strip()[8:])
        p.stdout.close()
        p.wait()
        r.update(json=out, load_s=round(time.time() - t0, 1), summary=last[-1] if last else "", exit=p.returncode)
        # per scenario (Train 2026-11-24: a train's bisect judges each failed scenario on its own)
        try:
            with open(out, encoding="utf-8") as f:
                rj = json.load(f)
            r["ran"] = [x.get("scenario") for x in rj.get("results", [])]
            r["results"] = [{"scenario": x.get("scenario"), "verdict": x.get("verdict"), "seconds": x.get("seconds"),
                             "name": x.get("name")} for x in rj.get("results", [])]
            r["failed"] = [{"scenario": x.get("scenario"), "verdict": x.get("verdict"), "name": x.get("name")}
                           for x in rj.get("results", []) if x.get("verdict") in ("FAIL", "ERROR")]
            if rj.get("wedged"):   # Turbo2: run.py stopped on a hung copy (exit 4)
                r["wedged"] = rj["wedged"]
            if rj.get("stopped"):  # Turbo3 2026-12-25: work\\STOP with scenarios left: never a pass, never a branch's fault
                r["stopped"] = rj.get("not_run") or True
        except (OSError, ValueError):
            if any(l.strip() == "no scenarios" for l in last):
                r["no_scenarios"] = True
        if p.returncode == 3 or r.get("stopped"):
            r.setdefault("stopped", True)
            r["reasons"].append("stopped by work\\STOP%s" % (": %d not run" % len(r["stopped"]) if isinstance(
                r["stopped"], list) else ""))
        elif p.returncode != 0:
            r["reasons"].append("scenarios exit %d: %s" % (p.returncode, r["summary"][:200]))
        if self.pull and r.get("ran") == [] and not r.get("stopped"):   # Turbo2: the queue was empty by the time this copy got there
            r["no_scenarios"] = True
        r["verdict"] = "PASS" if not r["reasons"] else "STOPPED" if r.get("stopped") and not r.get("failed") else "FAIL"
        self.say("scenarios (%s): %s, %s" % (tags, r["verdict"], r["summary"][:160]))
        return r

    # ---------------------------------------------------------------- HUD / menu screenshot check
    def shot_ui(self, dst):
        """A screenshot WITH our UI (menus, pause menu, our HUD parts): LPC.shotui (Vista), saved after the overlay /
        UI drew; the door's `shot` is taken before our UI draws."""
        import shutil
        req = os.path.join(self.gdir, "LPC.shotui")
        done = req + ".done"
        if os.path.exists(done):
            os.remove(done)
        open(req, "w").close()
        t = time.time()
        while time.time() - t < 15 and not os.path.exists(done):
            time.sleep(0.1)
        if not os.path.exists(done):
            raise RuntimeError("LPC.shotui not answered in 15 s")
        time.sleep(0.1)
        name = open(done, encoding="utf-8", errors="replace").read().strip()
        os.remove(done)
        p = os.path.join(self.gdir, "shots", name) if not os.path.isabs(name) else name
        last = -1
        for _ in range(80):
            if os.path.exists(p):
                sz = os.path.getsize(p)
                if sz == last and sz > 0:
                    break
                last = sz
            time.sleep(0.25)
        shutil.copyfile(p, dst)
        return dst

    def shot_file(self, dst):
        """One door shot, waited for (the PNG is written by a worker thread), copied to dst."""
        import shutil
        a = self.call("shot")
        p = a.get("file") or a.get("path") or ""
        if not a.get("ok") or not p:
            raise RuntimeError("shot failed: %s" % a.get("error"))
        last = -1
        for _ in range(80):
            if os.path.exists(p):
                sz = os.path.getsize(p)
                if sz == last and sz > 0:
                    break
                last = sz
            time.sleep(0.25)
        shutil.copyfile(p, dst)
        return dst

    def capture(self, res, stop, hud, outdir, accept, tol, hud_max, exclude):
        r = {"res": res, "stop": stop, "verdict": "FAIL", "reasons": []}
        base = os.path.join(outdir, "%s_%s" % (res, stop))
        paused = self.call("time", "pause")
        r["time_pause"] = bool(paused.get("ok"))
        if not paused.get("ok"):
            r["note"] = "time pause refused (%s): live mask only" % paused.get("error")
        time.sleep(1.0)
        try:
            a = self.shot_ui(base + "_a.png")
            if not hud and r["time_pause"]:
                # menus: the live shot with time running (the title video / blurred backdrop move between runs
                # even if they're frozen now; this marks them live)
                self.call("time", "resume")
                r["time_pause"] = False
                bs = []
                for k in range(3):  # 3 live shots 1.5 s apart: the video changes a different part each time
                    time.sleep(1.5)
                    bs.append(self.shot_ui(base + "_b%d.png" % k))
                b = ";".join(bs)
            else:
                time.sleep(1.0)
                b = self.shot_ui(base + "_b.png")
            c = None
            if hud:
                self.call("write", "shot.hideHud", "1")
                time.sleep(0.6)
                c = self.shot_file(base + "_nohud.png")  # door shot: before our UI draws, Flash hidden
                self.call("write", "shot.hideHud", "0")
        except RuntimeError as e:
            r["reasons"].append(str(e))
            self.call("write", "shot.hideHud", "0")
            self.call("time", "resume")
            return r
        if r["time_pause"]:
            self.call("time", "resume")
        gdir = os.path.join(GOLDEN, res)
        os.makedirs(gdir, exist_ok=True)
        gold, gmask = os.path.join(gdir, stop + ".png"), os.path.join(gdir, stop + ".hudmask.png")
        args = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", os.path.join(ml.HERE, "imgdiff.ps1"),
                "-Cur", a, "-Live", b, "-Tol", str(tol), "-OutDiff", base + "_diff.png"]
        glive = os.path.join(gdir, stop + ".livemask.png")
        args += ["-OutLive", base + "_livemask.png"]
        if not accept:
            args += ["-GoldenLive", glive]  # what moved while the known-good image was taken stays out too
        if c:
            args += ["-NoHud", c, "-OutMask", base + "_hudmask.png", "-GoldenMask", gmask]
        if not accept and os.path.exists(gold):
            args += ["-Golden", gold]
        ex = exclude.get(stop) or exclude.get("*")
        if ex:
            args += ["-Exclude", ";".join(",".join(str(v) for v in q) for q in ex)]
        p = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
        try:
            d = json.loads(p.stdout.strip().splitlines()[-1])
        except Exception:
            r["reasons"].append("imgdiff failed: %s" % (p.stdout + p.stderr)[-300:])
            return r
        r.update({k: d.get(k) for k in ("width", "height", "changed_pct", "region_px", "changed_px", "live_px",
                                        "hud_px", "region_pct_of_frame", "golden")})
        r["shot"], r["diff"] = a, base + "_diff.png"
        want = tuple(int(x) for x in res.split("x"))
        if (d.get("width"), d.get("height")) != want and d.get("width"):
            r["reasons"].append("shot is %sx%s, not %s" % (d.get("width"), d.get("height"), res))
        no_hud = hud and (d.get("hud_px") or 0) < 0.0002 * (d.get("width") or 1) * (d.get("height") or 1)
        if not d.get("ok"):
            r["reasons"].append(d.get("error", "imgdiff error"))
        elif no_hud:  # never a known-good image without its HUD
            r["reasons"].append("no HUD drawn (shot with and without shot.hideHud are the same)")
        elif d.get("golden") == "missing" or accept:
            import shutil
            shutil.copyfile(a, gold)
            if c and os.path.exists(base + "_hudmask.png"):
                shutil.copyfile(base + "_hudmask.png", gmask)
            if os.path.exists(base + "_livemask.png"):
                shutil.copyfile(base + "_livemask.png", glive)
            r["golden"] = "written" if not accept else "accepted"
        elif (d.get("changed_pct") or 0) > hud_max:
            r["reasons"].append("%.2f%% of the %s pixels changed (> %.2f%%)" % (
                d["changed_pct"], "HUD" if hud else "menu", hud_max))
        r["verdict"] = "PASS" if not r["reasons"] else "FAIL"
        self.say("hud %s %s: %s, %s%% changed of %s px compared (%s%% of the frame), live %s px, golden %s" % (
            res, stop, r["verdict"], r.get("changed_pct"), r.get("region_px"), r.get("region_pct_of_frame"),
            r.get("live_px"), r.get("golden")))
        return r

    def hud_run(self, resolutions=HUD_RES, accept=False, tol=24, hud_max=1.0):
        """Per resolution: restart the copy windowed at that size (off-screen), shoot the HUD / menu stops."""
        import shutil
        t0 = time.time()
        why = self.preflight()
        if why:
            self.say(why)
            self.res.update(verdict="REFUSED", reason=why)
            return 2
        self.do_sync_ini()
        if not self.do_install():
            self.res.update(verdict="FAIL", reason="install failed")
            return 2
        ini = os.path.join(self.gdir, "LPC.ini")
        bak = ini + ".merge-bak"
        shutil.copyfile(ini, bak)
        exclude = {}
        mp = os.path.join(GOLDEN, "masks.json")
        if os.path.exists(mp):
            exclude = json.load(open(mp, encoding="utf-8"))
        outdir = os.path.join(ml.SCRATCH, "hud", datetime.datetime.now().strftime("%Y%m%d-%H%M%S"))
        os.makedirs(outdir, exist_ok=True)
        self.res.update(mode="hud", hud=[], outdir=outdir, resolutions=resolutions)
        try:
            for res in [x.strip() for x in resolutions.split(",") if x.strip()]:
                ml.check_stop("hud " + res)
                set_ini(ini, [("Display", "Mode", "Windowed"), ("Display", "Resolution", res), ("UI", "NewPause", "1")])
                self.pid = None
                got = []

                def at_title(sm):
                    time.sleep(8)  # title video and menu fade-in
                    got.append(sm.capture(res, "menu", False, outdir, accept, tol, hud_max, exclude))
                ok = self.start(warp=False, offscreen=True, before_gameplay=at_title)
                self.res["hud"] += got
                if not ok:
                    self.res["hud"].append({"res": res, "stop": "start", "verdict": "FAIL", "reasons": ["start-up failed"]})
                    self.quit()
                    continue
                self.call("party", "off")
                for name, how in HUD_STOPS:
                    if how is None or not alive(self.pid):
                        continue
                    if how == "pause":
                        a = self.call("write", "ui.pause", "1")
                        if not a.get("ok"):
                            self.res["hud"].append({"res": res, "stop": name, "verdict": "SKIP",
                                                    "reasons": ["ui.pause: %s" % a.get("error")]})
                            continue
                        time.sleep(2.0)
                        self.res["hud"].append(self.capture(res, name, False, outdir, accept, tol, hud_max, exclude))
                        self.call("write", "ui.pause", "0")
                        continue
                    st = self.run_stop(how)  # the load + the usual checks
                    if st["verdict"] != "PASS":
                        self.res["hud"].append({"res": res, "stop": name, "verdict": "FAIL",
                                                "reasons": ["level: " + "; ".join(st["reasons"])]})
                        continue
                    time.sleep(HUD_WAIT)
                    r = self.capture(res, name, True, outdir, accept, tol, hud_max, exclude)
                    if any(x.startswith("no HUD") for x in r["reasons"]):
                        self.say("hud %s %s: no HUD in the frame yet, again in 8 s" % (res, name))
                        time.sleep(8.0)
                        r = self.capture(res, name, True, outdir, accept, tol, hud_max, exclude)
                    self.res["hud"].append(r)
                self.res.setdefault("quits", []).append(self.quit())
                if getattr(self, "mover", None):
                    self.mover.stop = True
                time.sleep(2)
        finally:
            self.quit()   # also when start-up died before the pid was known (quit finds it)
            shutil.copyfile(bak, ini)
            os.remove(bak)
            self.res["crash_files_at_end"] = sorted(self.crash_files() - getattr(self, "crash0", set()))
            self.res["seconds"] = round(time.time() - t0, 1)
        ok = self.res["hud"] and all(h["verdict"] in ("PASS", "SKIP") for h in self.res["hud"]) \
            and not self.res["crash_files_at_end"]
        self.res["verdict"] = "PASS" if ok else "FAIL"
        return 0 if ok else 1

    def hud_summary(self):
        r = self.res
        lines = ["hud check %s: %s  (build %s, %s s, out %s)" % (r["copy"], r["verdict"], r.get("build") or "as installed",
                                                               r.get("seconds"), r.get("outdir"))]
        for h in r.get("hud", []):
            lines.append("  %-4s %-10s %-8s changed %6s%% of %9s px (%s%% of frame)  golden %-8s %s" % (
                h["verdict"], h["res"], h["stop"], h.get("changed_pct", "-"), h.get("region_px", "-"),
                h.get("region_pct_of_frame", "-"), h.get("golden", "-"), "; ".join(h.get("reasons", []))))
        lines.append("  quits: %s; focus events: %s" % ("; ".join(r.get("quits", [])),
                                                       ", ".join(r.get("focus_events") or []) or "none"))
        return "\n".join(lines)

    def quit(self):
        if not self.pid and getattr(self, "launched", False):
            # lead 2026-11-24: a crash inside start() (decoding start_copy's output with Chris's Discord title in it)
            # left the copy running: no pid yet. preflight made sure no LP2DX11.exe of this copy ran before, so
            # the one running now is the one this smoke started.
            pids = copy_pids(self.copy)
            if len(pids) == 1:
                self.pid = pids[0]
                self.say("quit: the copy's pid wasn't known yet (start-up interrupted): pid %d from the process list"
                         % self.pid)
        if not self.pid or not alive(self.pid):
            return "not running"
        if self.keep:
            return "left running (--keep)"
        if copy_pids(self.copy) != [self.pid]:
            return "pid check failed: not closing (copy pids %s, ours %s)" % (copy_pids(self.copy), self.pid)
        how = None
        t = time.time()
        for what, msg, wp in (("WM_CLOSE", 0x0010, 0), ("WM_SYSCOMMAND SC_CLOSE", 0x0112, 0xF060)):
            for h in windows_of(self.pid):
                u32.PostMessageW(h, msg, wp, 0)
            t1 = time.time()
            # Turbo 2026-11-29: was 10 s each; LP2 has never quit from WM_CLOSE / SC_CLOSE (every smoke 11-24..11-29
            # waited the full 20 s, then taskkill). 1 s each keeps the try and saves ~18 s per smoke / shard / retry.
            while time.time() - t1 < 1.0 and alive(self.pid):
                time.sleep(0.25)
            if not alive(self.pid):
                how = "%s: exited in %.1f s" % (what, time.time() - t)
                break
        if how is None:
            subprocess.run(["taskkill", "/PID", str(self.pid), "/F"], capture_output=True)
            KILLED[self.copy] = self.pid
            gone = wait_gone(self.copy, self.pid)
            how = "WM_CLOSE / SC_CLOSE ignored for 2 s (LP2 has no clean quit from outside at HEAD): taskkill /F, %s" % (
                "STILL THERE after %.0f s" % GONE_WAIT_S if gone is None else "gone after %.1f s" % gone)
            time.sleep(1)
        if self.watch:
            self.watch.stop = True
        return how

    def run(self):
        t0 = time.time()
        why = self.preflight()
        if why:
            self.say(why)
            self.res["verdict"] = "REFUSED"
            self.res["reason"] = why
            return 2
        self.do_sync_ini()
        try:   # Turbo2 2026-12-02: light mode on for a light shard, off (the copy's own values back) for any other start
            sys.path.insert(0, os.path.join(os.path.dirname(ml.HERE), "gamecopy"))
            import light as _light
            if self.light or _light.is_light(self.copy):
                _light.ensure(self.copy, self.light, log=self.say)
        except ImportError:
            pass
        if self.warm and self.build and self.warm_fp:
            return self.run_warm(t0)
        if not self.do_install():
            self.res["verdict"] = "FAIL"
            self.res["reason"] = "install failed"
            return 2
        try:
            if not self.start():
                self.res["reason"] = "start-up failed"
                self.res["log_errors"] = [l for l in self.new_log_lines() if ERR_RX.search(l)][:20]
                self.res["crash_files"] = sorted(self.crash_files() - self.crash0)
                return 2
            for st in self.stops:
                if not alive(self.pid):
                    self.res["stops"].append({"stop": st, "verdict": "FAIL", "reasons": ["not run: the game had ended"]})
                    continue
                self.res["stops"].append(self.run_stop(st))
            if self.scenarios and alive(self.pid):
                self.res["stops"].append(self.run_scenarios(self.scenarios))
            self.not_started()
        finally:
            self.res["quit"] = self.quit()
            self.say("quit: %s" % self.res["quit"])
            time.sleep(1)
            self.res["crash_files_at_end"] = sorted(self.crash_files() - getattr(self, "crash0", set()))
            self.res["seconds"] = round(time.time() - t0, 1)
        ok = self.res["stops"] and all(s["verdict"] == "PASS" for s in self.res["stops"])
        if self.res["crash_files_at_end"] and ok:
            self.res["exit_crash"] = True
            ok = False
        return self.judge(ok)

    def not_started(self):
        """The game ended after the last stop, before its scenarios: that isn't a pass (Turbo3 2026-12-25). (A train's queue
        keeps what nobody took: another start gets it.)"""
        if self.scenarios and not self.pull and not alive(self.pid) and not any(
                s["stop"] == "scenarios" for s in self.res["stops"]):
            self.res["stops"].append({"stop": "scenarios", "verdict": "FAIL", "reasons": ["not run: the game had ended"]})

    def judge(self, ok):
        """The verdict and exit code: 0 pass, 1 fail, 3 stopped by work\\STOP before everything had run (never a pass)"""
        if any(s.get("stopped") for s in self.res["stops"]):
            self.res["verdict"] = "STOPPED"
            self.res["reason"] = "stopped by work\\STOP, not everything ran"
            return 3
        self.res["verdict"] = "PASS" if ok else "FAIL"
        return 0 if ok else 1

    def run_warm(self, t0):
        """Turbo 2026-11-29: the warm path of run(): warm.ensure (reuse / module swap / restart), the stops and
        scenarios, then the copy stays running (no quit: its next smoke can reuse it)."""
        import warm as W
        self.crash0 = self.crash_files()
        try:
            self.guard_pos = os.path.getsize(os.path.join(self.gdir, "focus-guard.log"))
        except OSError:
            self.guard_pos = 0
        self.res["launcher"] = "start_copy.ps1 (warm.py)"
        how, dt, pid = W.ensure(self.copy, self.build, self.warm_fp, self.claimant, log=self.say,
                                data_changed=self.data_changed)
        self.res["warm"] = {"how": how, "s": round(dt, 1)}
        if how.startswith("failed") or not pid:
            self.res["reason"] = "warm start: %s" % how
            self.res["crash_files"] = sorted(self.crash_files() - self.crash0)
            self.res["seconds"] = round(time.time() - t0, 1)
            return 2
        self.pid = pid
        self.launched = True
        self.res["pid"] = pid
        self.res["boot_s"] = round(dt, 1)
        self.new_log_lines()
        try:
            for st in self.stops:
                if not alive(self.pid):
                    self.res["stops"].append({"stop": st, "verdict": "FAIL", "reasons": ["not run: the game had ended"]})
                    continue
                self.res["stops"].append(self.run_stop(st))
            if self.scenarios and alive(self.pid):
                self.res["stops"].append(self.run_scenarios(self.scenarios))
            self.not_started()
        finally:
            if alive(self.pid):
                self.call("release", "all")   # nothing of ours left claimed / paused / fast for the next user
                W.after_use(self.copy, self.pid)
                self.res["quit"] = "left running (warm: the next smoke of this build reuses it; warm.py reap closes it)"
            else:
                self.res["quit"] = "the game had ended"
            self.say("quit: %s" % self.res["quit"])
            self.res["crash_files_at_end"] = sorted(self.crash_files() - self.crash0)
            self.res["seconds"] = round(time.time() - t0, 1)
        ok = bool(self.res["stops"]) and all(s["verdict"] == "PASS" for s in self.res["stops"])
        if self.res["crash_files_at_end"] and ok:
            self.res["exit_crash"] = True
            ok = False
        if not ok and alive(self.pid):   # a failed smoke leaves no warm copy behind: the next one starts clean
            self.say("warm: failed smoke: closing the copy (%s)" % W.stop(self.copy, log=self.say, pid=self.pid))
        return self.judge(ok)

    def summary(self):
        r = self.res
        lines = ["smoke %s: %s  (build %s, %s s total, boot %s s, launcher %s)" % (
            r["copy"], r["verdict"], r.get("build") or "as installed", r.get("seconds"), r.get("boot_s"),
            r.get("launcher"))]
        if r.get("reason"):
            lines.append("  " + r["reason"])
        for s in r["stops"]:
            st = s.get("status") or {}
            lines.append("  %-4s %-10s load %5s s  fps %6s  upd/s %5s  %s" % (
                s["verdict"], s["stop"], s.get("load_s", "-"), _f(st.get("render_fps")), _f(st.get("game_updates_per_s")),
                "; ".join(s["reasons"]) if s["reasons"] else (s.get("shot") or "")))
        lines.append("  quit: %s; new crash files: %s; focus events: %s" % (
            r.get("quit"), ", ".join(r.get("crash_files_at_end") or []) or "none",
            ", ".join(r.get("focus_events") or []) or "none"))
        return "\n".join(lines)


def _f(v):
    return "%.1f" % v if isinstance(v, (int, float)) else "-"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy")
    ap.add_argument("--build", help="build folder to install first (dinput8.dll [+ lpc_game.dll] + LPC.sym)")
    ap.add_argument("--no-install", action="store_true")
    ap.add_argument("--stops", default=DEFAULT_STOPS)
    ap.add_argument("--settle", type=float, default=4.0, help="seconds after a load before the checks")
    ap.add_argument("--keep", action="store_true", help="leave the copy running at the end")
    ap.add_argument("--claimant", help="install_build.ps1 -Claimant <Name> (a copy you claimed with CLAIM.txt)")
    ap.add_argument("--warm", action="store_true", help="Turbo: reuse the copy if it already runs this build (warm.py; "
                    "--build needed), swap lpc_game.dll if only the module differs, leave it running at the end")
    ap.add_argument("--warm-src", metavar="CHECKOUT", help="--warm: checkout whose dll\\ the build came from (default: "
                    "the build folder's own checkout)")
    ap.add_argument("--scenarios", metavar="TAGS", help="after the stops: Probe's scenario suite with these tags "
                    "(e.g. quick), as one more stop")
    ap.add_argument("--scenario-tree", metavar="CHECKOUT", help="--scenarios: run that checkout's suite (staged "
                    "next to the worktrees) instead of the main checkout's")
    ap.add_argument("--json")
    ap.add_argument("--no-sync-ini", action="store_true", help="keep the copy's LPC.ini as it is (default: Chris's "
                    "gameplay keys first, gamecopy\\ini_sync.py)")
    ap.add_argument("--hud", action="store_true", help="the HUD / menu screenshot check instead of the level stops")
    ap.add_argument("--res", default=HUD_RES, help="--hud resolutions, windowed (default %s)" % HUD_RES)
    ap.add_argument("--accept", action="store_true", help="--hud: these shots become the known-good images")
    ap.add_argument("--tol", type=int, default=24, help="--hud: per-channel difference that counts (0-255)")
    ap.add_argument("--hud-max", type=float, default=1.0, help="--hud: max %% of changed HUD / menu pixels")
    a = ap.parse_args()
    build = os.path.abspath(a.build) if a.build else None
    sm = Smoke(a.copy, build, not a.no_install, a.stops, a.keep and not a.hud, a.settle)
    sm.scenarios = a.scenarios
    sm.scenario_tree = os.path.abspath(a.scenario_tree) if a.scenario_tree else None
    sm.sync_ini = not a.no_sync_ini
    sm.claimant = a.claimant   # Turbo 2026-11-29: install_build.ps1 -Claimant (a copy you claimed)
    if a.warm and build:   # Turbo 2026-11-29
        import warm as W
        sm.warm = True
        sm.warm_fp = W.fp_tree(a.warm_src or build)
    rc = sm.hud_run(a.res, a.accept, a.tol, a.hud_max) if a.hud else sm.run()
    sm.res["events"] = sm.events
    out = a.json or os.path.join(ml.SCRATCH, "%s-%s-%s.json" % ("hud" if a.hud else "smoke", a.copy,
                                                               datetime.datetime.now().strftime("%H%M%S")))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(sm.res, f, indent=1)
    print()
    print(sm.hud_summary() if a.hud else sm.summary())
    print("json:", out)
    sys.exit(rc)


if __name__ == "__main__":
    main()
