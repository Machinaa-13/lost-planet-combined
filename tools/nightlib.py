"""Shared pieces of the overnight run (nightly.py) and the post-merge check (regress.py) (Nightly, 2026-11-29).

Nothing here runs on its own. What it gives:
  - paths (the main checkout's scratch, the project's game\\), low CPU priority for us and every child / game we start
  - chris_running() and a 30 s watcher thread that, the moment Chris's game\\LP2 starts, kills our child processes and
    closes our game copies (LP2 by pid after a path check, LP1 through its own STOP file -> lp1safe)
  - one start at a time across processes (scratch\\nightly\\start.lock): never an LP2 and an LP1 copy starting together
  - test copies: claimed through Pipeline's work\\gamecopy\\pool.py when it exists (same rules built in otherwise),
    LPC.ini backed up at claim and put back at release, builds installed with -Claimant Nightly, started through
    smoke.Smoke -> start_copy.ps1 -Guard, focus / Alt+Tab checks after every start, closed by pid
  - LP1 copies: a free one claimed with CLAIM.txt (only ever started by compare.py / lp1door through lp1safe)
  - a clean tree of a commit (git worktree, a direct child of the project folder so every tool finds game\\) + its
    default build (the merge train's cached build of the same tree when there is one)
"""
import contextlib
import ctypes
import datetime
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.dirname(HERE)                       # the work folder these tools run from (work\ or work-<Name>\)
sys.path.insert(0, os.path.join(TREE, "merge"))
import mergelib as ml  # noqa: E402  (WORK = the main checkout, also from a worktree)
for _d in ("door", "lp1ref"):   # door.py (LP2 door client), lp1door.py (LP1 door client)
    if os.path.join(TREE, _d) not in sys.path:
        sys.path.insert(0, os.path.join(TREE, _d))

WORK, ROOT, GAME = ml.WORK, ml.ROOT, ml.GAME
SCRATCH = os.path.join(WORK, "scratch")
NIGHT_ROOT = os.path.join(SCRATCH, "nightly")
STOP_FILE = os.path.join(WORK, "STOP")
START_LOCK = os.path.join(NIGHT_ROOT, "start.lock")
AGENT = "nightly"            # door agent name
CLAIMANT = "Nightly"         # CLAIM.txt / install_build.ps1 -Claimant
RESERVED = ("LP2", "LP2p", "LP2q", "LP2z")   # pool.py's list (Chris's, train smoke, lead's install smoke, lead's)
CREATE_NO_WINDOW = 0x08000000
BELOW_NORMAL = 0x00004000
FLAGS = CREATE_NO_WINDOW | BELOW_NORMAL
k32 = ctypes.windll.kernel32


def now():
    return datetime.datetime.now().isoformat(timespec="seconds")


def hm():
    return datetime.datetime.now().strftime("%H:%M:%S")


def read_json(p, default=None):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def write_json(p, obj):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = "%s.tmp%d.%d" % (p, os.getpid(), threading.get_ident())
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1, default=str)
    os.replace(tmp, p)


class Log:
    """Timestamped lines to stdout and a log file (thread-safe)."""

    def __init__(self, path=None):
        self.path, self.lock = path, threading.Lock()

    def __call__(self, s):
        line = "[%s] %s" % (hm(), s)
        with self.lock:
            try:
                print(line, flush=True)
            except Exception:
                pass
            if self.path:
                os.makedirs(os.path.dirname(self.path), exist_ok=True)
                with open(self.path, "a", encoding="utf-8") as f:
                    f.write(line + "\n")


# ---------------------------------------------------------------- priority, processes
def low_priority(pid=None):
    """BELOW_NORMAL for us (pid None) or another process. Children inherit it when they don't ask otherwise."""
    try:
        if pid is None:
            return bool(k32.SetPriorityClass(k32.GetCurrentProcess(), BELOW_NORMAL))
        h = k32.OpenProcess(0x0200 | 0x1000, False, int(pid))   # SET_INFORMATION | QUERY_LIMITED_INFORMATION
        if not h:
            return False
        ok = bool(k32.SetPriorityClass(h, BELOW_NORMAL))
        k32.CloseHandle(h)
        return ok
    except Exception:
        return False


def alive(pid):
    h = k32.OpenProcess(0x1000, False, int(pid))
    if not h:
        return False
    code = ctypes.c_ulong()
    k32.GetExitCodeProcess(h, ctypes.byref(code))
    k32.CloseHandle(h)
    return code.value == 259


def procs(names=("LP2DX11.exe", "LostPlanetDX10.exe")):
    """[(pid, image path)] of running processes with these image names (one listing)."""
    flt = " or ".join("Name='%s'" % n for n in names)
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command",
                              "Get-CimInstance Win32_Process -Filter \"%s\" | ForEach-Object { "
                              "\"$($_.ProcessId)|$($_.ExecutablePath)\" }" % flt],
                             capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60,
                             creationflags=CREATE_NO_WINDOW).stdout
    except Exception:
        return []
    r = []
    for l in out.splitlines():
        if "|" in l:
            p, path = l.split("|", 1)
            try:
                r.append((int(p), path.strip()))
            except ValueError:
                pass
    return r


def copy_pids(copy, listing=None):
    exe = "LostPlanetDX10.exe" if copy.startswith("LP1") else "LP2DX11.exe"
    want = os.path.normcase(os.path.join(GAME, copy, exe))
    return [p for p, path in (procs() if listing is None else listing) if path and os.path.normcase(path) == want]


def chris_running(listing=None):
    """Chris's own game\\LP2\\LP2DX11.exe (by path). Test hook: env LPC_FAKE_CHRIS=<file>: while that file exists it
    counts as his game running (pid -1), to try the stop / wait / resume path without his game."""
    fake = os.environ.get("LPC_FAKE_CHRIS")
    if fake and os.path.exists(fake):
        return [-1]
    return copy_pids("LP2", listing)


def stop_requested():
    return os.path.exists(STOP_FILE)


def kill_tree(pid):
    subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, creationflags=CREATE_NO_WINDOW)


class Children:
    """Child processes we started (python tools): killed as a tree when Chris's game starts."""

    def __init__(self):
        self.lock, self.procs = threading.Lock(), set()

    def run(self, cmd, log_path=None, timeout=None, env=None, cwd=None):
        """Runs cmd (low priority, no window) with stdout+stderr into log_path. Returns (rc, seconds); rc None =
        timed out (killed) or killed by the watcher."""
        t0 = time.time()
        os.makedirs(os.path.dirname(log_path), exist_ok=True) if log_path else None
        out = open(log_path, "a", encoding="utf-8", errors="replace") if log_path else subprocess.DEVNULL
        try:
            if log_path:
                out.write("\n# %s %s\n" % (now(), " ".join('"%s"' % c if " " in c else c for c in cmd)))
                out.flush()
            p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=env, cwd=cwd, creationflags=FLAGS)
            with self.lock:
                self.procs.add(p)
            try:
                rc = p.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                kill_tree(p.pid)
                p.wait(30)
                rc = None
            finally:
                with self.lock:
                    self.procs.discard(p)
            if getattr(p, "killed_by_watch", False):
                rc = None
            return rc, time.time() - t0
        finally:
            if log_path:
                out.close()

    def kill_all(self):
        with self.lock:
            ps = list(self.procs)
        for p in ps:
            p.killed_by_watch = True
            kill_tree(p.pid)
        return len(ps)


CHILDREN = Children()


# ---------------------------------------------------------------- Chris's game watch
class ChrisWatch(threading.Thread):
    """Polls every `every` s. The moment game\\LP2 runs: hit is set, our children are killed, on_hit callbacks run
    (close our copies). Never touches Chris's process."""

    def __init__(self, log, every=30.0):
        super().__init__(daemon=True)
        self.log, self.every = log, every
        self.hit = threading.Event()
        self.quit = threading.Event()
        self.on_hit = []
        self.seen_at = None

    def check_now(self):
        pids = chris_running()
        if pids and not self.hit.is_set():
            self.seen_at = now()
            self.hit.set()
            self.log("Chris's game\\LP2 is running (pid %s): stopping now (children killed: %d), closing our copies" % (
                pids, CHILDREN.kill_all()))
            for f in list(self.on_hit):
                try:
                    f()
                except Exception as e:  # noqa: BLE001
                    self.log("  close on Chris's start: %s" % e)
        return bool(pids)

    def run(self):
        while not self.quit.wait(self.every):
            try:
                self.check_now()
            except Exception as e:  # noqa: BLE001
                self.log("watch: %s" % e)


class Interrupted(Exception):
    """Chris started his game, work\\STOP, a focus problem or the deadline: stop cleanly (resumable)."""


# ---------------------------------------------------------------- one start at a time (also across processes)
_start_tlock = threading.Lock()


@contextlib.contextmanager
def start_lock(what, log=None, stale=240):
    """Held while a game copy (LP2 or LP1) starts. Waits for other holders (our threads / subprocesses)."""
    with _start_tlock:
        os.makedirs(NIGHT_ROOT, exist_ok=True)
        t0 = time.time()
        while True:
            try:
                fd = os.open(START_LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                os.write(fd, ("%d %s %s" % (os.getpid(), what, now())).encode())
                os.close(fd)
                break
            except FileExistsError:
                try:
                    held = open(START_LOCK, encoding="utf-8").read().split()
                    age = time.time() - os.path.getmtime(START_LOCK)
                    if age > stale or (held and not alive(int(held[0]))):
                        os.remove(START_LOCK)
                        continue
                except (OSError, ValueError, IndexError):
                    pass
                if log and int(time.time() - t0) % 60 == 0:
                    log("waiting for another copy start to finish (%s)" % START_LOCK)
                time.sleep(1)
        try:
            yield
        finally:
            try:
                os.remove(START_LOCK)
            except OSError:
                pass


# ---------------------------------------------------------------- LP2 test copies
def _pool():
    """Pipeline's pool.py (work\\gamecopy\\pool.py of this tree, else the main checkout's), or None."""
    for d in (os.path.join(TREE, "gamecopy"), os.path.join(WORK, "gamecopy")):
        p = os.path.join(d, "pool.py")
        if os.path.exists(p):
            try:
                spec = importlib.util.spec_from_file_location("lpc_pool", p)
                m = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(m)
                if hasattr(m, "claim") and hasattr(m, "release"):
                    return m
            except Exception:  # noqa: BLE001
                pass
    return None


def read_claim(copy):
    try:
        with open(os.path.join(GAME, copy, "CLAIM.txt"), encoding="utf-8-sig", errors="replace") as f:
            return f.read().strip() or "(empty CLAIM.txt)"
    except OSError:
        return None


def _last_used(copy):
    t = 0.0
    for f in ("LPC.log", "door-log.csv", "LPC.ini"):
        try:
            t = max(t, os.path.getmtime(os.path.join(GAME, copy, f)))
        except OSError:
            pass
    return t


def _claim_builtin(why, prefer=None, exclude=()):
    """pool.py's rules without pool.py: LP2b..LP2z, not reserved, not running, no CLAIM.txt, least recently used."""
    listing = procs()
    cands = []
    for c in sorted(os.listdir(GAME)):
        if not re.match(r"^LP2[b-z]$", c) or c in RESERVED or c in exclude:
            continue
        if not os.path.exists(os.path.join(GAME, c, "LP2DX11.exe")) or copy_pids(c, listing) or read_claim(c) is not None:
            continue
        cands.append(c)
    cands.sort(key=lambda c: (c != prefer, _last_used(c)))
    for c in cands:
        try:
            fd = os.open(os.path.join(GAME, c, "CLAIM.txt"), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        except FileExistsError:
            continue
        with os.fdopen(fd, "w", encoding="utf-8", newline="") as f:
            f.write("%s %s (%s) [nightlib]\r\n" % (CLAIMANT, datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), why))
        if copy_pids(c):
            os.remove(os.path.join(GAME, c, "CLAIM.txt"))
            continue
        return c
    return None


def ini_ok(copy):
    """smoke.py's preflight conditions on the ini: [Dev] Enabled=1, Door=1; no shared hard links."""
    p = os.path.join(GAME, copy, "LPC.ini")
    try:
        txt = open(p, encoding="utf-8", errors="replace").read()
    except OSError:
        return "no LPC.ini"
    sect, vals = None, {}
    for l in txt.splitlines():
        m = re.match(r"^\s*\[(.+)\]\s*$", l)
        if m:
            sect = m.group(1)
            continue
        m = re.match(r"^\s*([^;=]+?)\s*=\s*(.*?)\s*$", l)
        if m and sect:
            vals["%s.%s" % (sect, m.group(1))] = m.group(2)
    if vals.get("Dev.Door") != "1" or vals.get("Dev.Enabled") != "1":
        return "LPC.ini needs [Dev] Enabled=1 and Door=1"
    for f in ("door-log.csv", "LPC.warp", "LPC.ini", "stats.json"):
        q = os.path.join(GAME, copy, f)
        if os.path.exists(q) and os.stat(q).st_nlink > 1:
            return "%s has %d hard links" % (f, os.stat(q).st_nlink)
    return None


class Copy:
    """One claimed LP2 test copy. ini backed up at claim, put back at release."""

    def __init__(self, name, log, why):
        self.name, self.log, self.why = name, log, why
        self.gdir = os.path.join(GAME, name)
        self.ini = os.path.join(self.gdir, "LPC.ini")
        self.bak = self.ini + ".nightly-bak"
        self.pid = None
        self.sm = None
        self.crash0 = self.crash_files()
        self.focus = []      # focus / Alt+Tab problems seen after starts
        self.starts = 0
        self.looks = False   # nightly.py: the running game was started at the full look (tours / views)
        if os.path.exists(self.bak):          # a run that died before putting the ini back
            shutil.copyfile(self.bak, self.ini)
        shutil.copyfile(self.ini, self.bak)
        self.synced = sync_ini(name, log)     # Chris's gameplay keys (Pipeline's ini_sync.py, when it exists)

    def restore_ini(self):
        """Back to the claimed state + Chris's gameplay keys (what every start of the night runs with)."""
        if os.path.exists(self.bak):
            shutil.copyfile(self.bak, self.ini)
            sync_ini(self.name, None)

    def crash_files(self):
        try:
            return set(os.listdir(os.path.join(self.gdir, "crash")))
        except OSError:
            return set()

    def new_crashes(self):
        """[(file, first lines)] of crash \\ hang reports written since the claim."""
        out = []
        for f in sorted(self.crash_files() - self.crash0):
            if f.endswith(".txt") and f != "last-fatal.txt":
                try:
                    lines = open(os.path.join(self.gdir, "crash", f), errors="replace").read().splitlines()
                except OSError:
                    lines = []
                out.append((f, " | ".join(l.strip() for l in lines[:4] if l.strip())[:400]))
        return out

    def set_ini(self, items):
        import smoke
        smoke.set_ini(self.ini, items)

    def give_back_ini(self):
        """The ini exactly as it was at the claim (release)."""
        if os.path.exists(self.bak):
            shutil.copyfile(self.bak, self.ini)

    def install(self, build):
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                            os.path.join(TREE, "gamecopy", "install_build.ps1"), "-Build", build, "-Copy", self.name,
                            "-Claimant", CLAIMANT], capture_output=True, text=True, encoding="utf-8", errors="replace",
                           creationflags=CREATE_NO_WINDOW)
        msg = (r.stdout.strip() or r.stderr.strip()).splitlines()
        self.log("%s: install: %s" % (self.name, msg[-1] if msg else r.returncode))
        return r.returncode == 0

    def door(self, *a, timeout=30):
        import door
        try:
            return door.call(*[str(x) for x in a], instance=self.name, agent=AGENT, timeout=timeout)
        except Exception as e:  # noqa: BLE001
            return {"ok": False, "error": str(e)}

    def up(self):
        return bool(self.door("ping", timeout=10).get("ok"))

    def start(self, offscreen=False, watch=None):
        """start_copy.ps1 -Guard through smoke.Smoke (one start at a time), into gameplay (aArea_1_08). Checks the
        focus rules after it. Raises on failure."""
        import smoke
        if watch is not None and (watch.hit.is_set() or watch.check_now()):
            raise Interrupted("Chris's game runs")
        if stop_requested():
            raise Interrupted("work\\STOP")
        self.stop()
        why = ini_ok(self.name)
        if why:
            raise RuntimeError("game\\%s: %s" % (self.name, why))
        try:
            log0 = os.path.getsize(os.path.join(self.gdir, "LPC.log"))
        except OSError:
            log0 = 0
        with start_lock("LP2 " + self.name, self.log):
            sm = smoke.Smoke(self.name, install=False)
            sm.say = lambda s: self.log("%s: %s" % (self.name, s))
            pre = sm.preflight()
            if pre:
                raise RuntimeError(pre)
            ok = sm.start(warp=True, offscreen=offscreen)
            self.sm, self.pid = sm, sm.pid
            self.starts += 1
        if self.pid:
            low_priority(self.pid)
        if not ok:
            raise RuntimeError("game\\%s did not reach gameplay" % self.name)
        self.focus_check(log0, sm)
        return self.pid

    def focus_check(self, log0, sm=None):
        """Team brief: after every start, no 'window activated' / 'handing back', input.gated 1, activations 0,
        hidden 1. A problem is recorded (nightly.py stops starting copies then)."""
        bad = []
        try:
            with open(os.path.join(self.gdir, "LPC.log"), "rb") as f:
                f.seek(log0)
                txt = f.read().decode("utf-8", "replace")
            for k in ("window activated", "handing back"):
                if k in txt:
                    bad.append("LPC.log: %d x '%s'" % (txt.count(k), k))
        except OSError:
            pass
        vals = {}
        for k, want in (("input.gated", 1), ("input.activations", 0), ("input.hidden", 1)):
            v = self.door("read", k).get("value")
            vals[k] = v
            try:
                if v is not None and int(float(v)) != want:
                    bad.append("%s = %s (want %s)" % (k, v, want))
            except (TypeError, ValueError):
                pass
        if sm is not None:
            for e in sm.res.get("focus_events", []) or []:
                if "user" not in e:
                    bad.append("focus guard: " + e)
        if bad:
            self.focus += bad
            self.log("%s: FOCUS PROBLEM after start: %s" % (self.name, "; ".join(bad)))
        else:
            self.log("%s: focus ok (%s)" % (self.name, ", ".join("%s %s" % kv for kv in vals.items())))
        return not bad

    def stop(self):
        """Close our game (pid checked against the copy's exe). LP2 ignores WM_CLOSE from outside: taskkill."""
        # the copy is claimed by us (pool.py only hands out copies nobody runs): whatever runs from it is ours (a
        # start by our own tools: smoke, run.py, review.py)
        mine = copy_pids(self.name)
        for p in mine:
            subprocess.run(["taskkill", "/PID", str(p), "/F"], capture_output=True, creationflags=CREATE_NO_WINDOW)
        t = time.time()
        while time.time() - t < 15 and any(alive(p) for p in mine):
            time.sleep(0.5)
        if getattr(self.sm, "mover", None):
            self.sm.mover.stop = True
        self.pid = None
        return "closed pid %s" % mine if mine else "not running"


def claim_copies(n, log, why, prefer=(), exclude=()):
    """Up to n LP2 copies (Pipeline's pool.py when it exists). Returns [Copy]."""
    pool = _pool()
    got = []
    tried = set(exclude)
    while len(got) < n:
        pick = None
        pref = next((p for p in prefer if p not in tried), None)
        if pool is not None:
            try:
                pick = pool.claim(CLAIMANT, why, prefer=pref, exclude=tuple(tried))
            except Exception as e:  # noqa: BLE001 (pool.PoolBusy: Chris plays and 2 test copies run)
                log("pool.py: no copy now: %s" % e)
                break
        else:
            pick = _claim_builtin(why, pref, tuple(tried))
        if not pick:
            break
        tried.add(pick)
        bad = ini_ok(pick)
        if bad:
            log("game\\%s claimed but unusable (%s): released" % (pick, bad))
            _release(pick, pool)
            continue
        got.append(Copy(pick, log, why))
        log("claimed game\\%s (%s)" % (pick, "pool.py" if pool else "built-in pool rules"))
    return got


def _release(name, pool=None):
    pool = pool if pool is not None else _pool()
    if pool is not None:
        try:
            return pool.release(name, CLAIMANT)
        except Exception as e:  # noqa: BLE001
            return False, str(e)
    claim = read_claim(name)
    if claim and CLAIMANT.lower() in claim.lower():
        os.remove(os.path.join(GAME, name, "CLAIM.txt"))
        return True, "released"
    return False, "claim isn't ours: %s" % claim


def sync_ini(copy, log):
    """Pipeline's gamecopy\\ini_sync.py (test copies take Chris's gameplay keys; train 20261128-125115) when this tree
    or the main checkout has it. Returns the changes, or None without the tool."""
    for d in (os.path.join(TREE, "gamecopy"), os.path.join(WORK, "gamecopy")):
        p = os.path.join(d, "ini_sync.py")
        if not os.path.exists(p):
            continue
        try:
            spec = importlib.util.spec_from_file_location("lpc_ini_sync", p)
            m = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(m)
            ch = m.sync(copy, log=lambda s: None)
            if log and ch:
                log("%s: ini sync: %d key(s) set to Chris's gameplay keys" % (copy, len(ch)))
            return ch
        except Exception as e:  # noqa: BLE001
            if log:
                log("%s: ini sync failed (the copy's own ini is used): %s" % (copy, e))
            return None
    return None


def release_copy(c, log):
    c.stop()
    c.give_back_ini()
    try:
        os.remove(c.bak)
    except OSError:
        pass
    log("released game\\%s: %s" % (c.name, _release(c.name)))


# ---------------------------------------------------------------- LP1 copies
def claim_lp1(log, why, prefer=("LP1k",)):
    """A free LP1 copy (not running, no CLAIM.txt, no live OWNER): CLAIM.txt written (exclusive create)."""
    listing = procs()
    names = [n for n in sorted(os.listdir(GAME)) if re.match(r"^LP1[b-z]$", n) and
             os.path.exists(os.path.join(GAME, n, "LostPlanetDX10.exe"))]
    names.sort(key=lambda n: (n not in prefer, n))
    for n in names:
        if copy_pids(n, listing) or read_claim(n) is not None:
            continue
        try:
            fd = os.open(os.path.join(GAME, n, "CLAIM.txt"), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        except FileExistsError:
            continue
        with os.fdopen(fd, "w", encoding="utf-8", newline="") as f:
            f.write("%s %s (%s) [nightlib]\r\n" % (CLAIMANT, datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), why))
        log("claimed LP1 copy game\\%s" % n)
        return n
    return None


def lp1_stop(name):
    """Ask that copy's lp1safe to end its LP1 (STOP file in the copy), wait for it."""
    if not name:
        return
    try:
        open(os.path.join(GAME, name, "STOP"), "w").close()
    except OSError:
        pass
    t = time.time()
    while time.time() - t < 25 and copy_pids(name):
        time.sleep(0.5)


def release_lp1(name, log):
    if not name:
        return
    lp1_stop(name)
    claim = read_claim(name)
    if claim and CLAIMANT.lower() in claim.lower():
        os.remove(os.path.join(GAME, name, "CLAIM.txt"))
    log("released LP1 copy game\\%s" % name)


def lp1safe_kills(name, since_lines=0):
    """lp1safe.log lines (KILLED / refused / focus) after line since_lines."""
    try:
        lines = open(os.path.join(GAME, name, "lp1safe.log"), errors="replace").read().splitlines()
    except OSError:
        return [], 0
    return [l for l in lines[since_lines:] if "KILLED" in l or "refused" in l], len(lines)


# ---------------------------------------------------------------- a clean tree of a commit + its build
def main_tip():
    return ml.rev(WORK, "refs/heads/" + ml.MAIN_BRANCH)


def tree_of(c):
    return ml.git(WORK, "rev-parse", c + "^{tree}").strip()


SCEN_DIRS = ("scenarios", "door", "lp1ref", "gamecopy", "lp1-port", "structure", "motion", "tools", "merge")


def prepare_tree(path, sha, log):
    """A detached worktree of sha at path (a direct child of the project folder: tools find game\\ as ROOT\\game).
    MinHook sources and the main checkout's gitignored files of the tool folders (converter data such as
    lp1-port\\crumble_data) are copied in. Never the main checkout itself."""
    path = os.path.normpath(path)
    if os.path.normcase(path) == os.path.normcase(WORK) or os.path.dirname(path) != ROOT:
        raise SystemExit("refusing tree path %s" % path)
    if not os.path.exists(os.path.join(path, ".git")):
        ml.git(WORK, "worktree", "add", "--detach", path, sha)
        log("worktree %s at %s" % (path, sha[:7]))
    else:
        ml.reset_worktree(path, sha)
        log("worktree %s reset to %s" % (path, sha[:7]))
    ml.prepare_worktree(path)
    n = 0
    for rel in ml.git(WORK, "ls-files", "--others", "--ignored", "--exclude-standard", "--", *SCEN_DIRS).splitlines():
        if not rel or "__pycache__" in rel or rel.startswith("lp1ref/build") or rel.endswith((".log", ".pyc")):
            continue
        src, dst = os.path.join(WORK, rel), os.path.join(path, rel)
        if os.path.isfile(src) and not os.path.exists(dst) and os.path.getsize(src) < 200 * 1024 * 1024:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            n += 1
    if n:
        log("  %d gitignored tool / data files copied from the main checkout" % n)
    return path


def build_for(tree_path, sha, log, out_root=None):
    """The default build of sha: the merge train's cached build of the same tree when it exists, else our own
    (cl /MP). Returns the build folder (dinput8.dll + LPC.sym + LPC.types)."""
    tree = tree_of(sha)
    train = os.path.join(ml.SCRATCH, "train", "builds", tree[:12], "default")
    if os.path.exists(os.path.join(train, "dinput8.dll")):
        log("build: the merge train's build of tree %s (%s)" % (tree[:12], train))
        return train
    out = os.path.join(out_root or os.path.join(NIGHT_ROOT, "builds"), tree[:12], "default")
    if os.path.exists(os.path.join(out, "dinput8.dll")):
        log("build: already built (%s)" % out)
        return out
    log("build: %s (default, cl /MP) ..." % sha[:7])
    ok, dt, tail = ml.build(tree_path, out, split=False, log=out + ".log", mp=True)
    log("build: %s in %.0f s%s" % ("ok" if ok else "FAILED", dt, "" if ok else "\n" + tail))
    if not ok:
        raise RuntimeError("build of %s failed: %s" % (sha[:7], tail[-300:]))
    return out


# ---------------------------------------------------------------- scenarios
def scenario_files(tree_path):
    """{name: {"opt_in": bool, "tags": [...]}} of the tree's suite (files starting with _ are helpers)."""
    d = os.path.join(tree_path, "scenarios", "suite")
    out = {}
    for f in sorted(os.listdir(d)):
        if not f.endswith(".py") or f.startswith("_"):
            continue
        try:
            txt = open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        m = re.search(r"^TAGS\s*=\s*\(([^)]*)\)", txt, re.M)
        tags = re.findall(r"[\"']([^\"']+)[\"']", m.group(1)) if m else []
        out[f[:-3]] = {"opt_in": bool(re.search(r"^OPT_IN\s*=\s*True", txt, re.M)), "tags": tags}
    return out


def known_durations():
    """{scenario: seconds} for the shard estimates: Pipeline's train.scenario_durations() (median of the last 10
    smoke / train results) first, then the idle runner's own newest results for scenarios the trains never ran."""
    import glob
    best = {}
    files = glob.glob(os.path.join(NIGHT_ROOT, "*", "suite", "*.json"))
    files.sort(key=lambda p: os.path.getmtime(p))
    for p in files:
        j = read_json(p)
        res = j.get("results") if isinstance(j, dict) else None
        if not isinstance(res, list):
            continue
        for r in res:
            if isinstance(r, dict) and r.get("scenario") and r.get("seconds") and r.get("verdict") in ("PASS", "FAIL", "XFAIL", "XPASS"):
                best[r["scenario"].replace(".py", "")] = float(r["seconds"])
    try:
        import train
        for k, v in train.scenario_durations().items():
            best[k.replace(".py", "")] = float(v)
    except Exception:  # noqa: BLE001 (an older train.py)
        pass
    return best


def record_flake(cycle, tree, scen, first, retry):
    """Pipeline's scratch\\merge\\flakes.json (gate.py --flakes): the idle runner's retries count there too."""
    try:
        import train
        train.record_flake("idle-" + cycle, tree, scen if scen.endswith(".py") else scen + ".py", first, retry)
    except Exception:  # noqa: BLE001
        pass
