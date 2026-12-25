"""Game copy pool (Pipeline, 2026-11-29): pick a free test copy, claim it, give it back.

    python work\\gamecopy\\pool.py claim <YourName> [--why "what for"] [--prefer LP2k] [--json]
        -> prints the copy's name (e.g. LP2k) as the LAST line of stdout; CLAIM.txt written in it
    python work\\gamecopy\\pool.py release <copy> [--name <YourName>] [--force]
    python work\\gamecopy\\pool.py list [--json]

claim and release also print every picture setting of the copy that isn't neutral (brightness, filter, FOV, size, theme,
[LP1Test] switches; the table is neutral.py's) as a warning on stderr. They don't refuse and don't change the LPC.ini.

A copy is free when: game\\<copy>\\LP2DX11.exe exists, no LP2DX11.exe runs from it, it has no CLAIM.txt, and it is not
reserved. Reserved (never handed out): LP2 (Chris's game), LP2p (merge train smoke copy), LP2q (the lead's install
smoke + second train shard), LP2z (the lead's: Flawed Oberron's xlive test). The least recently used free copy is taken
(oldest LPC.log), so a copy someone just closed without claiming is picked last.

The claim is made with an exclusive create (two teammates claiming at the same moment can't get the same copy), then
the process list is checked once more (someone who started it without a claim: the claim is taken back, next copy).
CLAIM.txt format (as the brief asks): "<Name> <yyyy-mm-dd HH:MM> (<why>) [pool.py]". install_build.ps1 then wants
-Claimant <Name>. release refuses a copy that is still running (close your game first) or a claim with another
name (unless --force). Exit codes: 0 ok, 1 nothing free / refused, 2 usage.

Copy slots (Pipeline2, 2026-12-02; notes\\tools\\copy-slots.md): a machine-wide budget of running game copies.
    python work\\gamecopy\\pool.py slot wait <copy> [--prio team|train] [--who <Name>] [--max-wait S] [--owner <pid>]
        -> blocks until <copy> may start (exit 0), or exit 5 after --max-wait s; start_copy.ps1 calls it before every
           start (and `slot done <copy>` right after the start)
    python work\\gamecopy\\pool.py slot status [--json]       the budget, who runs, who waits (also in `list`)
    python work\\gamecopy\\pool.py slot cap [N | --reset]     the lead: change the budget (scratch\\slots\\config.json)
At most SLOT_CAP (10, measured: notes\\tools\\copy-slots.md) test copies run at once (game\\LP2b..LP2z + game\\LP1*; Chris's
game\\LP2 not counted; while it runs the old cap of MAX_WHILE_CHRIS = 2 holds). Waiting starts go in order: merge-train
starts first (prio train: the copy's CLAIM.txt says merge-train, or LPC_SLOT_PRIO=train), then everyone else by request
time. A running train also holds slots for its shards (train.py writes scratch\\slots\\train.json): teammates' starts
wait while the train still needs them. Nothing is ever closed or killed: the budget only delays new starts.
One LP1 at a time (Turbo3, 2026-12-25): `slot wait` takes LP1 copies too (LP1run, LP1b..LP1z). An LP1 start waits while any
LP1 runs or has its slot and isn't up yet; LP2 starts don't wait behind it meanwhile. The start's place is free again when
its LP1 has ended, when its owner process is gone, after `slot done`, or 180 s after the slot when no LP1 came up. Each LP1
start needs its own `slot wait` (with --owner <pid of the script that starts it>, or from Python slot_wait(copy, owner=pid)).

First in the queue (Turbo3, 2026-12-24): a claimed copy can be marked "first", with a reason. Its starts then wait only
behind the merge train and older "first" ones, and every list shows it. It works on a start that already waits.
    python work\\gamecopy\\pool.py first <copy> --by <Name> --why "<reason>"    by the copy's user, or --by Lead
    python work\\gamecopy\\pool.py first <copy> --by <Name> --off               take it back when the urgent part is done
    python work\\gamecopy\\pool.py first                                      who is first, since when and why
    python work\\gamecopy\\pool.py claim <Name> --first "<reason>"             claim and mark in one go
The mark belongs to this claim: releasing the copy ends it.
"""
import argparse
import datetime
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _root():
    # <project>\<work folder>\gamecopy\pool.py -> <project>; the main checkout and every work-<Name> worktree agree
    return os.path.dirname(os.path.dirname(HERE))


ROOT = _root()
GAME = os.path.join(ROOT, "game")
RESERVED = ("LP2", "LP2p", "LP2q", "LP2z")
MAX_WHILE_CHRIS = 2      # test copies (LP2 + LP1) running at once while Chris's game\\LP2 runs (start_copy.ps1 waits too)
CHRIS = os.environ.get("LPC_YIELD_TEST_CHRIS") or "LP2"   # tests only: another copy plays "Chris"
COPY_RX = re.compile(r"^LP2[b-z]$")
LP1_RX = re.compile(r"^LP1(run|[b-z])$")   # the LP1 copies lp1safe starts (never LP1ref)
TAG = "[pool.py]"


def game_procs():
    """[(pid, exe path)] of every LP2DX11.exe / LostPlanetDX10.exe (Pipeline2: ctypes, ~5 ms instead of PowerShell's
    ~1 s, so the slot wait can poll). None when the Windows API isn't there (callers fall back to PowerShell)."""
    try:
        import ctypes
        from ctypes import wintypes
    except ImportError:
        return None
    if os.name != "nt":
        return None

    class PE32(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                    ("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wintypes.DWORD),
                    ("cntThreads", wintypes.DWORD), ("th32ParentProcessID", wintypes.DWORD),
                    ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD), ("szExeFile", ctypes.c_wchar * 260)]
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    k32.OpenProcess.restype = wintypes.HANDLE
    snap = k32.CreateToolhelp32Snapshot(2, 0)   # TH32CS_SNAPPROCESS
    if not snap or snap == wintypes.HANDLE(-1).value:
        return None
    out = []
    try:
        e = PE32()
        e.dwSize = ctypes.sizeof(PE32)
        ok = k32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            if e.szExeFile.lower() in ("lp2dx11.exe", "lostplanetdx10.exe"):
                h = k32.OpenProcess(0x1000, False, e.th32ProcessID)   # PROCESS_QUERY_LIMITED_INFORMATION
                if h:
                    buf = ctypes.create_unicode_buffer(1024)
                    n = wintypes.DWORD(1024)
                    if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n)):
                        out.append((int(e.th32ProcessID), buf.value))
                    k32.CloseHandle(h)
            ok = k32.Process32NextW(snap, ctypes.byref(e))
    finally:
        k32.CloseHandle(snap)
    return out


def pid_alive(pid):
    """True while process pid runs (access denied counts as running)."""
    try:
        pid = int(pid)
    except (TypeError, ValueError):
        return False
    if pid <= 0:
        return False
    try:
        import ctypes
        from ctypes import wintypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.OpenProcess.restype = wintypes.HANDLE
        h = k32.OpenProcess(0x1000, False, pid)
        if not h:
            return ctypes.get_last_error() == 5   # ERROR_ACCESS_DENIED: exists
        code = wintypes.DWORD()
        ok = k32.GetExitCodeProcess(h, ctypes.byref(code))
        k32.CloseHandle(h)
        return bool(ok) and code.value == 259      # STILL_ACTIVE
    except Exception:  # noqa: BLE001
        out = subprocess.run(["tasklist", "/FI", "PID eq %d" % pid, "/NH"], capture_output=True, text=True,
                             encoding="utf-8", errors="replace").stdout
        return str(pid) in out


def _copy_of(path):
    """game\\<name> of an exe path under game\\, else None."""
    d = os.path.dirname(path.strip())
    if os.path.normcase(os.path.dirname(d)) != os.path.normcase(os.path.abspath(GAME)):
        return None
    return os.path.basename(d)


def running():
    """{copy name: [pids]} of every LP2DX11.exe running from game\\<copy> (one process listing)."""
    procs = game_procs()
    if procs is not None:
        res = {}
        for pid, path in procs:
            n = _copy_of(path)
            if n and path.lower().endswith("lp2dx11.exe"):
                res.setdefault(n, []).append(pid)
        return res
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"],
                         capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    res = {}
    g = os.path.normcase(os.path.abspath(GAME))
    for l in out.splitlines():
        if "|" not in l:
            continue
        pid, path = l.split("|", 1)
        d = os.path.normcase(os.path.dirname(path.strip()))
        if os.path.dirname(d) == g:
            name = os.path.basename(os.path.dirname(path.strip()))
            res.setdefault(name, []).append(int(pid))
    return res


def busy():
    """(Chris's pids, [running test copies]): LP2DX11.exe of game\\LP2 (Chris), of game\\LP2b..LP2z, and
    LostPlanetDX10.exe of game\\LP1* (the LP1 copies)."""
    procs = game_procs()
    if procs is not None:
        chris, tests = [], []
        for pid, path in procs:
            n = _copy_of(path)
            if not n:
                continue
            if n.lower() == CHRIS.lower() and path.lower().endswith("lp2dx11.exe"):
                chris.append(pid)
            elif COPY_RX.match(n) or n.upper().startswith("LP1"):
                tests.append(n)
        return chris, tests
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe' OR Name='LostPlanetDX10.exe'\" | "
                          "ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }"],
                         capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    chris, tests = [], []
    g = os.path.normcase(os.path.abspath(GAME))
    for l in out.splitlines():
        if "|" not in l:
            continue
        pid, path = l.split("|", 1)
        d = os.path.dirname(path.strip())
        if os.path.normcase(os.path.dirname(d)) != g:
            continue
        n = os.path.basename(d)
        if n.lower() == CHRIS.lower() and path.strip().lower().endswith("lp2dx11.exe"):
            chris.append(int(pid))
        elif COPY_RX.match(n) or n.upper().startswith("LP1"):
            tests.append(n)
    return chris, tests


def read_claim(copy):
    p = os.path.join(GAME, copy, "CLAIM.txt")
    try:
        with open(p, encoding="utf-8-sig", errors="replace") as f:
            return f.read().strip() or "(empty CLAIM.txt)"
    except OSError:
        return None


def last_used(copy):
    """Newest of LPC.log / door-log.csv / LPC.ini mtime (when the copy last ran or was set up)."""
    t = 0.0
    for f in ("LPC.log", "door-log.csv", "LPC.ini"):
        try:
            t = max(t, os.path.getmtime(os.path.join(GAME, copy, f)))
        except OSError:
            pass
    return t


def copies():
    try:
        names = sorted(d for d in os.listdir(GAME) if COPY_RX.match(d) or d == "LP2")
    except OSError:
        return []
    return [d for d in names if os.path.exists(os.path.join(GAME, d, "LP2DX11.exe"))]


def status(run=None):
    run = running() if run is None else run
    out = []
    for c in copies():
        claim = read_claim(c)
        st = "reserved" if c in RESERVED else ("running" if run.get(c) else ("claimed" if claim else "free"))
        if c in RESERVED and run.get(c):
            st = "reserved, running"
        out.append({"copy": c, "state": st, "pids": run.get(c, []), "claim": claim, "last_used": last_used(c)})
    return out


def write_claim(copy, name, why):
    """Exclusive create of CLAIM.txt. True when it is ours now."""
    p = os.path.join(GAME, copy, "CLAIM.txt")
    line = "%s %s%s %s\r\n" % (name, datetime.datetime.now().strftime("%Y-%m-%d %H:%M"),
                               (" (%s)" % why) if why else "", TAG)
    try:
        fd = os.open(p, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
    except FileExistsError:
        return False
    with os.fdopen(fd, "w", encoding="utf-8", newline="") as f:
        f.write(line)
    return True


def claim(name, why="", prefer=None, exclude=(), allow=()):
    """Claims the least recently used free copy for name. Returns the copy or None. allow: reserved copies the caller
    may take as well (the merge train's own shards); exclude: never these."""
    if not re.match(r"^[A-Za-z][A-Za-z0-9 _.-]*$", name or ""):
        raise ValueError("bad claimant name %r" % name)
    chris, tests = busy()
    if chris and len(tests) >= MAX_WHILE_CHRIS:
        raise PoolBusy("Chris's game\\%s runs (pid %s) and %d test copies already run (%s): no more while he plays "
                       "(max %d; DebugKit: copies starve his CPU). Try again when one closes." % (
                           CHRIS, chris, len(tests), ", ".join(tests), MAX_WHILE_CHRIS))
    run = running()
    cands = []
    for c in copies():
        if c == "LP2" or c in exclude or (c in RESERVED and c not in allow):
            continue
        if run.get(c) or read_claim(c) is not None:
            continue
        cands.append(c)
    cands.sort(key=lambda c: (c != prefer, last_used(c)))
    for c in cands:
        if not write_claim(c, name, why):
            continue    # someone else was faster
        if running().get(c):   # started without a claim right now: not ours
            release(c, name, force=True)
            continue
        look_warning(c)         # here, so the train and the nightly runner say it too
        save_guard(c)
        shared_warning(c)
        return c
    return None


def save_guard(c):
    """XliveSetup 2026-12-24: the copy's own save and config.ini (saveguard.py ensure); start_copy.ps1 checks again
    and refuses to start a copy that isn't set up. Never fails the claim: the message goes to stderr."""
    try:
        sys.path.insert(0, HERE)
        import saveguard
        why = saveguard.ensure(c, say=lambda s: print(s, file=sys.stderr))
        if why:
            print("saveguard: game\\%s will not start: %s" % (c, why), file=sys.stderr)
    except Exception as e:   # noqa: BLE001
        print("saveguard: game\\%s not checked (%s); start_copy.ps1 checks it" % (c, e), file=sys.stderr)


def shared_warning(c):
    """Turbo3 2026-12-24: a DLL or ini of the copy that is a hard link to Chris's (LP2f\\dinput8.dll was). Never fails."""
    try:
        sys.path.insert(0, HERE)
        import saveguard
        saveguard.shared_warning(c, say=lambda s: print(s, file=sys.stderr))
    except Exception as e:   # noqa: BLE001
        print("shared files of game\\%s not checked (%s)" % (c, e), file=sys.stderr)


class PoolBusy(Exception):
    pass


def release(copy, name=None, force=False):
    """(ok, message). Removes CLAIM.txt when it names name (or force)."""
    if not COPY_RX.match(copy or ""):
        return False, "%s is not a test copy" % copy
    claim_text = read_claim(copy)
    if claim_text is None:
        return True, "game\\%s has no claim" % copy
    if not force and (not name or name.lower() not in claim_text.lower()):
        return False, "game\\%s is claimed by someone else: %s (--force if it is really yours)" % (copy, claim_text)
    run = running().get(copy)
    if run and not force:
        return False, "game\\%s still runs (pid %s): close your game first" % (copy, run)
    try:
        os.remove(os.path.join(GAME, copy, "CLAIM.txt"))
    except OSError as e:
        return False, "couldn't remove the claim: %s" % e
    return True, "released game\\%s (was: %s)" % (copy, claim_text)


# ---------------------------------------------------------------- copy slots (Pipeline2, 2026-12-02)
# Measured 2026-12-02 (notes\tools\copy-slots.md; passive: 1,398 gameplay frame-time windows of today's LP2 copies
# against the number of copies, LP2 + LP1, running at that moment): p99 frame time 9.5-10 ms up to 9 copies, 11.5-12.3
# at 10-11, 14.5-17.9 at 12-15; windows with p99 > 33 ms <= 6 % up to 11 copies, 11-21 % at 12+; >2x spikes
# 2-9 /1000 up to 11, 17-51 /1000 at 12+. The knee is 11 -> 12: the cap is 10 (one below, for builds' cl /MP bursts).
SLOT_CAP = 10
SLOTS = os.environ.get("LPC_SLOTS_DIR") or os.path.join(ROOT, "work", "scratch", "slots")   # env: tests only
GRANT_TTL = 180.0          # s a granted start may take until its game shows up in the process list
TRAIN_CLAIMANT = "merge-train"
PRIO_RANK = {"train": 0, "team": 1}
LOCK_STALE = 15.0


def _read_json(p, default=None):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def _write_json(p, obj):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = "%s.tmp%d" % (p, os.getpid())
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1)
    os.replace(tmp, p)


def slot_cap():
    """(cap, where it comes from). LPC_SLOT_CAP (tests) > scratch\\slots\\config.json {"cap": N} (the lead) > SLOT_CAP."""
    if os.environ.get("LPC_SLOT_CAP"):
        return int(os.environ["LPC_SLOT_CAP"]), "LPC_SLOT_CAP"
    c = _read_json(os.path.join(SLOTS, "config.json")) or {}
    if isinstance(c.get("cap"), int) and c["cap"] > 0:
        return c["cap"], os.path.join(SLOTS, "config.json")
    return SLOT_CAP, "pool.py SLOT_CAP"


class _Lock:
    """Short exclusive section around a decision + its ticket write (two starts can't both take the last slot)."""
    def __init__(self):
        self.p = os.path.join(SLOTS, "lock")

    def __enter__(self):
        import time
        os.makedirs(SLOTS, exist_ok=True)
        t0 = time.time()
        while True:
            try:
                fd = os.open(self.p, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                os.write(fd, str(os.getpid()).encode())
                os.close(fd)
                return self
            except FileExistsError:
                try:
                    if time.time() - os.path.getmtime(self.p) > LOCK_STALE:
                        os.remove(self.p)
                        continue
                except OSError:
                    continue
                if time.time() - t0 > 3 * LOCK_STALE:
                    raise RuntimeError("slot lock %s held for too long" % self.p)
                time.sleep(0.05)

    def __exit__(self, *a):
        try:
            os.remove(self.p)
        except OSError:
            pass


FIRST = os.path.join(SLOTS, "first.json")   # {copy: {"claim": its CLAIM.txt, "by", "why", "at"}}


def first_marks():
    """{copy: mark} of the copies marked first. A mark counts only for the claim it was given to."""
    return {c: m for c, m in (_read_json(FIRST) or {}).items() if m.get("claim") and m["claim"] == read_claim(c)}


def set_first(copy, by, why=None, off=False):
    """(ok, message). Marks a claimed copy first in the slot queue (or takes the mark back). by: the claim's own name,
    or Lead; a reason is needed, others see it in the queue."""
    if not COPY_RX.match(copy or ""):
        return False, "%s is not a test copy" % copy
    cl = read_claim(copy)
    if cl is None:
        return False, "game\\%s has no claim: claim it first" % copy
    if not by or (by.lower() != "lead" and not cl.lower().startswith(by.lower() + " ")):
        return False, "game\\%s is claimed by someone else: %s (only its user or the lead marks it)" % (copy, cl)
    if not off and not (why or "").strip():
        return False, "first needs a reason (--why): the others in the queue see it"
    with _Lock():
        marks = first_marks()   # drops the marks of ended claims as well
        had = marks.pop(copy, None)
        if not off:
            marks[copy] = {"claim": cl, "by": by, "why": why.strip(),
                           "at": datetime.datetime.now().isoformat(timespec="seconds")}
        _write_json(FIRST, marks)
    if off:
        return True, "game\\%s is %s first" % (copy, "no longer" if had else "not marked")
    return True, "game\\%s is first in the slot queue now (behind the merge train): %s" % (copy, why.strip())


def auto_prio(copy):
    """train when LPC_SLOT_PRIO=train or the copy's CLAIM.txt is the merge train's; else team."""
    p = (os.environ.get("LPC_SLOT_PRIO") or "").strip().lower()
    if p in PRIO_RANK:
        return p
    cl = read_claim(copy) or ""
    return "train" if cl.lower().startswith(TRAIN_CLAIMANT) else "team"


def auto_who(copy):
    cl = read_claim(copy)
    return (cl.split()[0] if cl else None) or os.environ.get("LPC_SLOT_WHO") or "?"


def slot_state(clean=True):
    """The budget now: {cap, cap_from, chris, running: {copy: pid}, tickets: [..], train: {..} | None}. clean: drops
    tickets of dead owners, granted ones whose game runs now (or that never started within GRANT_TTL) and a dead
    train's reservation."""
    import time
    now = time.time()
    # Turbo3 2026-12-25: the tickets before the processes. The other way round a start that came up in between, its ticket
    # already gone, was in neither, and a second LP1 got its slot
    td, found = os.path.join(SLOTS, "tickets"), []
    for f in (sorted(os.listdir(td)) if os.path.isdir(td) else []):
        if f.endswith(".json"):
            found.append((os.path.join(td, f), _read_json(os.path.join(td, f))))
    procs = game_procs()
    chris, run = [], {}
    if procs is None:
        chris, tests = busy()
        for n in tests:
            run[n] = None
    else:
        for pid, path in procs:
            n = _copy_of(path)
            if not n:
                continue
            if n.lower() == CHRIS.lower() and path.lower().endswith("lp2dx11.exe"):
                chris.append(pid)
            elif COPY_RX.match(n) or n.upper().startswith("LP1"):
                run[n] = pid
    tickets, first = [], first_marks()
    for p, t in found:
        if not t:
            continue
        t["_file"] = p
        dead = not pid_alive(t.get("owner"))
        if t.get("state") == "granted":
            if t.get("copy") in run or now - t.get("granted_at", now) > GRANT_TTL:
                dead = True
        if dead:
            if clean:
                try:
                    os.remove(p)
                except OSError:
                    pass
            continue
        t["first"] = first.get(t.get("copy"), {}).get("why")
        tickets.append(t)
    train = _read_json(os.path.join(SLOTS, "train.json"))
    if train and not pid_alive(train.get("pid")):
        if clean:
            try:
                os.remove(os.path.join(SLOTS, "train.json"))
            except OSError:
                pass
        train = None
    cap, src = slot_cap()
    if chris:
        cap, src = min(cap, MAX_WHILE_CHRIS), "Chris's game\\%s runs: at most %d" % (CHRIS, MAX_WHILE_CHRIS)
    return {"cap": cap, "cap_from": src, "chris": chris, "running": run, "tickets": tickets, "train": train, "at": now}


def _order(t):
    """train starts, then copies marked first, then the rest; each group by request time"""
    rank = PRIO_RANK.get(t.get("prio"), 1)
    return (0.5 if rank > 0.5 and t.get("first") else rank, t.get("t", 0.0))


LIGHT_WEIGHT = 0.6   # Turbo2 2026-12-02: a light copy (gamecopy\light.py, LightFps=60) costs ~0.5 (s223) - 0.9 (s104) of a
                     # normal copy's CPU (copycost.py: 78 vs 160 % of a core in s223, 135 vs 151 % in s104; GPU 3-8 %)


def slot_weight(copy):
    """Turbo2: what one running / starting copy counts against the cap: LIGHT_WEIGHT while it is in light mode with a
    frame cap (LPC.light.json present and [Dev] LightFps > 0 in its LPC.ini), else 1."""
    try:
        if not os.path.exists(os.path.join(GAME, copy, "LPC.light.json")):
            return 1.0
        with open(os.path.join(GAME, copy, "LPC.ini"), encoding="utf-8", errors="replace") as f:
            m = re.search(r"^\s*LightFps\s*=\s*(\d+)", f.read(), re.M | re.I)
        return LIGHT_WEIGHT if m and int(m.group(1)) > 0 else 1.0
    except (OSError, ValueError):
        return 1.0


def is_lp1(copy):
    return (copy or "").upper().startswith("LP1")


def lp1_busy(st):
    """The LP1 copies that run, or have their slot and aren't up yet: while there is one, no other LP1 may start."""
    return sorted({c for c in st["running"] if is_lp1(c)} |
                  {t["copy"] for t in st["tickets"] if t.get("state") == "granted" and is_lp1(t.get("copy"))})


def slot_decide(st, copy):
    """(may start now, why) for the waiting ticket of copy in state st."""
    me = next((t for t in st["tickets"] if t.get("copy") == copy), None)
    if me is None:
        return False, "no ticket"
    run = st["running"]
    waiting = sorted((t for t in st["tickets"] if t.get("state") == "waiting"), key=_order)
    pending = [t for t in st["tickets"] if t.get("state") == "granted" and t.get("copy") not in run]
    # Turbo2: light copies count LIGHT_WEIGHT (a whole slot before)
    used = round(sum(slot_weight(c) for c in run) + sum(slot_weight(t.get("copy")) for t in pending), 2)
    need = 0
    tr = st.get("train")
    if tr:
        mine = set(tr.get("copies") or [])
        have = sum(1 for c in run if c in mine) + sum(1 for t in pending + waiting if t.get("prio") == "train")
        need = max(0, int(tr.get("want") or 0) - have)
    ahead = [t for t in waiting if _order(t) < _order(me) and t.get("copy") != copy]
    # Turbo3 2026-12-25: one LP1 at a time. LP1 starts that can't go yet take no place from the LP2 ones behind them
    lp1, lp1_next = lp1_busy(st), next((t["copy"] for t in waiting if is_lp1(t.get("copy"))), None)
    if is_lp1(copy):
        if lp1 or lp1_next != copy:
            return False, "one LP1 at a time: %s" % (", ".join(lp1) + " runs or is starting" if lp1 else
                                                     "%s is before it" % lp1_next)
    else:
        ahead = [t for t in ahead if not is_lp1(t.get("copy")) or (not lp1 and t["copy"] == lp1_next)]
    held = need if me.get("prio") != "train" else 0
    free = st["cap"] - used - held - len(ahead)
    why = "%g/%d running or starting%s%s" % (used, st["cap"], (", %d held for train %s" % (held, tr.get("id")))
                                             if held else "", (", %d waiting ahead" % len(ahead)) if ahead else "")
    return free >= slot_weight(copy) - 1e-6, why


def slot_wait(copy, prio=None, who=None, max_wait=3600.0, owner=None, poll=2.0, say=print):
    """Blocks until copy may start. 0 = granted (start it now, then slot_done), 5 = still no slot after max_wait,
    1 = refused (another start of this copy waits)."""
    import time
    prio = prio if prio in PRIO_RANK else auto_prio(copy)
    who = who or auto_who(copy)
    owner = int(owner or os.getppid())
    p = os.path.join(SLOTS, "tickets", copy + ".json")
    t0 = time.time()
    with _Lock():
        old = _read_json(p)
        if old and pid_alive(old.get("owner")) and int(old.get("owner")) != owner:
            say("slot: refused: another start of game\\%s holds a ticket (%s, owner pid %s)" % (
                copy, old.get("who"), old.get("owner")))
            return 1
        _write_json(p, {"copy": copy, "who": who, "prio": prio, "owner": owner, "t": t0, "state": "waiting",
                        "requested": datetime.datetime.now().isoformat(timespec="seconds")})
    said, last = False, 0.0
    try:
        while True:
            with _Lock():
                st = slot_state()
                ok, why = slot_decide(st, copy)
                if ok:
                    t = _read_json(p) or {}
                    t.update(state="granted", granted_at=time.time(), waited=round(time.time() - t0, 1))
                    _write_json(p, t)
            waited = time.time() - t0
            if ok:
                if said:
                    say("slot: game\\%s may start after %.0f s (%s)" % (copy, waited, why))
                return 0
            if not said or waited - last >= 60:
                pos = 1 + sum(1 for t in st["tickets"] if t.get("state") == "waiting" and t.get("copy") != copy and
                              _order(t) < _order(next((x for x in st["tickets"] if x.get("copy") == copy), {})))
                say("slot: game\\%s (%s, %s) waits for a copy slot: %s; place %d in the queue%s" % (
                    copy, who, prio, why, pos, "" if said else " (at most %d s; pool.py list shows the queue)" % max_wait))
                said, last = True, waited
            if waited >= max_wait:
                say("slot: refused: no copy slot for game\\%s after %.0f s (%s)" % (copy, waited, why))
                try:
                    os.remove(p)
                except OSError:
                    pass
                return 5
            if not os.path.exists(p):   # the ticket was cleaned (its owner died?)
                say("slot: game\\%s's ticket is gone: not starting" % copy)
                return 1
            time.sleep(poll)
    except KeyboardInterrupt:
        try:
            os.remove(p)
        except OSError:
            pass
        raise


def slot_done(copy):
    """After the start (or a failed one): the ticket goes; a running game counts by itself."""
    try:
        os.remove(os.path.join(SLOTS, "tickets", copy + ".json"))
        return True
    except OSError:
        return False


def train_reserve(train_id, pid, copies, want):
    """train.py: this train needs `want` slots for its copies until train_release (or its process ends)."""
    with _Lock():
        _write_json(os.path.join(SLOTS, "train.json"), {"id": train_id, "pid": int(pid), "copies": list(copies),
                                                        "want": int(want),
                                                        "at": datetime.datetime.now().isoformat(timespec="seconds")})


def train_release(train_id=None):
    p = os.path.join(SLOTS, "train.json")
    t = _read_json(p)
    if t and (train_id is None or t.get("id") == train_id):
        try:
            os.remove(p)
        except OSError:
            pass


def train_budget(train_copies=()):
    """Slots a train starting now can count on: cap - running copies that aren't its own - teammates' granted starts
    (waiting teammates come after the train). At least 1 (the train never shrinks to 0; its first start waits)."""
    st = slot_state()
    mine = set(train_copies)
    others = sum(1 for c in st["running"] if c not in mine)
    others += sum(1 for t in st["tickets"] if t.get("state") == "granted" and t.get("copy") not in st["running"]
                  and t.get("copy") not in mine)
    return max(1, st["cap"] - others), st


def slot_lines(st=None):
    import time
    st = st or slot_state()
    run, now = st["running"], time.time()
    pending = [t for t in st["tickets"] if t.get("state") == "granted" and t.get("copy") not in run]
    waiting = sorted((t for t in st["tickets"] if t.get("state") == "waiting"), key=_order)
    used = len(run) + len(pending)
    out = ["copy slots: %d/%d running or starting (cap from %s)" % (used, st["cap"], st["cap_from"])]
    tr = st.get("train")
    if tr:
        mine = set(tr.get("copies") or [])
        out.append("  train %s (pid %s) holds %d slot(s) for %s; %d of them running" % (
            tr.get("id"), tr.get("pid"), tr.get("want", 0), ", ".join(tr.get("copies") or []) or "-",
            sum(1 for c in run if c in mine)))
    if run:
        out.append("  running: " + ", ".join("%s (%s)" % (c, (auto_who(c) if c.startswith("LP2") else "LP1 copy"))
                                             for c in sorted(run)))
    for t in pending:
        out.append("  starting: %s (%s, %s, granted %.0f s ago)" % (t["copy"], t.get("who"), t.get("prio"),
                                                                   now - t.get("granted_at", now)))
    for i, t in enumerate(waiting):
        ok, why = slot_decide(st, t["copy"])
        out.append("  waiting %d. %s (%s, %s) for %.0f s%s%s" % (
            i + 1, t["copy"], t.get("who"), t.get("prio"), now - t.get("t", now),
            "  FIRST: " + t["first"] if t.get("first") else "", "  (next: may start)" if ok else ""))
    if not waiting:
        out.append("  queue: empty")
    return out


def look_warning(copy, leaving=False):
    """neutral.py's warning to stderr (stdout's last line is the copy's name); a claim never fails because of it."""
    try:
        import neutral
        text = neutral.warning(copy, leaving, GAME)
    except Exception as e:  # noqa: BLE001
        text = "WARNING: couldn't check game\\%s's picture settings: %s" % (copy, e)
    if text:
        print(text, file=sys.stderr, flush=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    c = sub.add_parser("claim")
    c.add_argument("name")
    c.add_argument("--why", default="")
    c.add_argument("--prefer")
    c.add_argument("--json", action="store_true")
    c.add_argument("--first", metavar="WHY", help="mark the claim first in the slot queue, with the reason")
    f = sub.add_parser("first", help="mark a claimed copy first in the slot queue (behind the merge train)")
    f.add_argument("copy", nargs="?")
    f.add_argument("--by", help="the copy's user, or Lead")
    f.add_argument("--why")
    f.add_argument("--off", action="store_true")
    r = sub.add_parser("release")
    r.add_argument("copy")
    r.add_argument("--name")
    r.add_argument("--force", action="store_true")
    l = sub.add_parser("list")
    l.add_argument("--json", action="store_true")
    sl = sub.add_parser("slot", help="the machine-wide budget of running copies (Pipeline2)")
    sl.add_argument("action", choices=["wait", "done", "status", "cap"])
    sl.add_argument("arg", nargs="?", help="wait / done: the copy; cap: the new budget")
    sl.add_argument("--prio", choices=["auto", "team", "train"], default="auto")
    sl.add_argument("--who")
    sl.add_argument("--max-wait", type=float, default=3600.0)
    sl.add_argument("--owner", type=int, help="wait: the pid whose life keeps the ticket (default: the parent)")
    sl.add_argument("--reset", action="store_true", help="cap: back to pool.py's SLOT_CAP")
    sl.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "slot":
        if a.action in ("wait", "done") and not (COPY_RX.match(a.arg or "") or LP1_RX.match(a.arg or "")):
            print("pool.py slot %s: give a test copy (LP2b..LP2z, LP1run, LP1b..LP1z)" % a.action, file=sys.stderr)
            return 2
        if a.action == "wait":
            return slot_wait(a.arg, None if a.prio == "auto" else a.prio, a.who, a.max_wait, a.owner,
                             say=lambda s: print(s, flush=True))
        if a.action == "done":
            slot_done(a.arg)
            return 0
        if a.action == "cap":
            p = os.path.join(SLOTS, "config.json")
            if a.reset:
                try:
                    os.remove(p)
                except OSError:
                    pass
            elif a.arg:
                if not a.arg.isdigit() or int(a.arg) < 1:
                    print("pool.py slot cap: a number >= 1", file=sys.stderr)
                    return 2
                _write_json(p, {"cap": int(a.arg), "set": datetime.datetime.now().isoformat(timespec="seconds")})
            print("cap %d (from %s)" % slot_cap())
            return 0
        st = slot_state()
        if a.json:
            print(json.dumps(st, indent=1, default=str))
        else:
            print("\n".join(slot_lines(st)))
        return 0
    if a.cmd == "first":
        if a.copy:
            ok, msg = set_first(a.copy, a.by, a.why, a.off)
            print(msg, file=None if ok else sys.stderr)
            return 0 if ok else 1
        for c_, m in sorted(first_marks().items(), key=lambda x: x[1]["at"]):
            print("%s (%s) since %s, set by %s: %s" % (c_, auto_who(c_), m["at"].replace("T", " "), m["by"], m["why"]))
        return 0
    if a.cmd == "claim":
        if a.first is not None and not a.first.strip():
            print("pool.py: --first needs a reason", file=sys.stderr)
            return 2
        try:
            got = claim(a.name, a.why, a.prefer)
        except PoolBusy as e:
            print("pool.py: " + str(e), file=sys.stderr)
            return 1
        if not got:
            print("pool.py: no free copy (pool.py list shows who has which)", file=sys.stderr)
            return 1
        print("claimed game\\%s for %s: install with -Claimant %s, release with: python %s release %s --name %s" % (
            got, a.name, a.name, os.path.join(HERE, "pool.py"), got, a.name), file=sys.stderr)
        if a.first:
            print(set_first(got, a.name, a.first)[1], file=sys.stderr)
        print(json.dumps({"copy": got}) if a.json else got)
        return 0
    if a.cmd == "release":
        ok, msg = release(a.copy, a.name, a.force)
        print(msg)
        if ok:
            look_warning(a.copy, leaving=True)
        return 0 if ok else 1
    if a.cmd == "list":
        st = status()
        if a.json:
            print(json.dumps(st, indent=1))
            return 0
        for s in st:
            lu = datetime.datetime.fromtimestamp(s["last_used"]).strftime("%m-%d %H:%M") if s["last_used"] else "-"
            print("%-5s %-18s last used %s  %s%s" % (s["copy"], s["state"], lu,
                                                   ("pid %s  " % s["pids"]) if s["pids"] else "", s["claim"] or ""))
        print("free: %s" % (", ".join(s["copy"] for s in st if s["state"] == "free") or "none"))
        try:
            print("\n".join(slot_lines()))
        except Exception as e:  # noqa: BLE001  (the list itself must always work)
            print("copy slots: (couldn't read: %s)" % e)
        return 0
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
