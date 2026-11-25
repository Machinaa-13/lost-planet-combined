#!/usr/bin/env python3
r"""LP1 door client (Mirror 2026-11-06): talk to real LP1 through \\.\pipe\lp1-door (lp1door.cpp in the lp1ref rig).

    python work\lp1ref\lp1door.py [-c] <command> [args...]       one command, prints the JSON answer
    python work\lp1ref\lp1door.py start [seconds]                 safe start (checks, save backup, lp1safe.exe)
        ... start [seconds] [audio[=0.0001]] [ttd] [apitrace=<file.trace>]   outside tools (Rig 2026-11-24, start())
    python work\lp1ref\lp1door.py stop                            STOP file -> watchdog kills LP1 -> save restored
    python work\lp1ref\lp1door.py newgame [row|stage]             title -> New Game -> (row / stage's mission)
    python work\lp1ref\lp1door.py warp <stage> [checkpoint]       s104 / 104 / 0x104; checkpoint 0 = stage start, 1.. = continue points
    python work\lp1ref\lp1door.py shot [name]                     back-buffer shot -> PNG next to it
    python work\lp1ref\lp1door.py stages                          stage -> mission row / start / continue points

Commands in the DLL (`help`): status, units, unit, events, lines, flags, read, teleport, fly, freecam, shot, time,
god, notarget, energy, kill, flag, nav, mission result, jump, key, hold, ref, poke. Notes: notes\lp1-reference.md
"LP1 door". THE rules (LP1safe.md): LP1 runs only from game\LP1run through lp1safe.exe, one at a time, never while
Chris's game\LP2 runs, never real input. start() enforces all of that and backs up LP1's save; stop() restores it.

From Python: import lp1door as L; L.start(); L.newgame(stage="s104"); L.call("units", "--near", 30); L.stop()

LP1 copies (Mirror 2026-11-07): every teammate gets its own LP1 copy (game\LP1b, LP1c, ...: make_lp1_copy.ps1).
    python work\lp1ref\lp1door.py --instance LP1b start         (or env LP1_INSTANCE=LP1b; L.set_instance("LP1b"))
    python work\lp1ref\lp1door.py instances                     which copies exist / run / whose
Each copy: pipe \\.\pipe\lp1-door-<name> (LP1run keeps \\.\pipe\lp1-door), its own lp1safe watchdog, log, OWNER and
save folder (<copy>\appdata\capcom\lostplanet: the guard DLL redirects LP1's save there).
"""
import csv
import ctypes
import json
import os
import shutil
import struct
import subprocess
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")   # converted mission.json (start / continue points), read only
CHRIS_LP1_SAVE = os.path.join(os.environ.get("LOCALAPPDATA", ""), "capcom", "lostplanet")   # never written (seed only)

# Mirror 2026-11-07: LP1 copies. Each copy (game\LP1run, game\LP1b .. LP1z from make_lp1_copy.ps1) is an instance with its
# own pipe, watchdog, log, OWNER and save folder (<copy>\appdata\capcom\lostplanet: the guard DLL redirects LP1's save
# path there). Pick one with set_instance("LP1b"), env LP1_INSTANCE, or `lp1door.py --instance LP1b ...`.
INSTANCE = RUN = PIPE = SAVE_DIR = OWNER = BACKUPS = None


def set_instance(name):
    global INSTANCE, RUN, PIPE, SAVE_DIR, OWNER, BACKUPS
    name = name or "LP1run"
    if name.lower() == "lp1ref" or not (name == "LP1run" or (len(name) == 4 and name[:3] == "LP1" and "b" <= name[3] <= "z")):
        raise ValueError("LP1 instance must be LP1run or LP1b..LP1z (never LP1ref)")
    INSTANCE = name
    RUN = os.path.join(ROOT, "game", name)
    PIPE = r"\\.\pipe\lp1-door" if name == "LP1run" else r"\\.\pipe\lp1-door-" + name
    SAVE_DIR = os.path.join(RUN, "appdata", "capcom", "lostplanet")
    OWNER = os.path.join(RUN, "OWNER")
    BACKUPS = os.path.join(ROOT, "work", "scratch", "mirror", "lp1save-backups", name)


def build_dir():
    """the rig build in use: env LP1REF_BUILD (a folder under work\\lp1ref) or work\\lp1ref\\build"""
    return os.path.join(HERE, os.environ.get("LP1REF_BUILD", "build"))


set_instance(os.environ.get("LP1_INSTANCE", "LP1run"))


# ---------------------------------------------------------------- pipe
def call(cmd, *args, timeout=30.0):
    """One command -> answer dict. ConnectionError when LP1 (the door) isn't running."""
    line = (cmd + "".join(" " + (('"%s"' % a) if " " in str(a) else str(a)) for a in args)).strip()
    line += " --agent %s" % os.environ.get("LPC_AGENT", "anon") + chr(10)   # changes need the claim's agent
    deadline = time.time() + 5
    while True:
        try:
            f = open(PIPE, "r+b", buffering=0)
            break
        except FileNotFoundError:
            raise ConnectionError("no LP1 door %s (LP1 %s not running under lp1safe?)" % (PIPE, INSTANCE))
        except OSError:
            if time.time() > deadline:
                raise ConnectionError("LP1 door busy")
            time.sleep(0.05)
    with f:
        f.write(line.encode("utf-8"))
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = f.read(1 << 20)
            if not chunk:
                break
            buf += chunk
    return json.loads(buf.decode("utf-8", "replace")) if buf else {"ok": False, "error": "no answer"}


def door_open():
    try:
        return call("ping").get("ok", False)
    except (ConnectionError, OSError, ValueError):
        return False


# ---------------------------------------------------------------- safety
def chris_running():
    """Chris's game\\LP2\\LP2DX11.exe running (by process path; LP2's "sPlanetMain" mutex can't be used: LP1 makes one too)"""
    want = os.path.join(ROOT, "game", "LP2", "LP2DX11.exe").lower()
    return want in [p.lower() for p in _image_paths("LP2DX11.exe")]


def _procs(name):
    """[(pid, path)] of running processes with that image name"""
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command",
                              "Get-Process -Name %s -ErrorAction SilentlyContinue | ForEach-Object { '{0}|{1}' -f $_.Id, $_.Path }" % name[:-4]],
                             capture_output=True, text=True, timeout=30).stdout
    except Exception:
        return []
    r = []
    for l in out.splitlines():
        if "|" in l:
            pid, path = l.strip().split("|", 1)
            r.append((int(pid), path))
    return r


def _image_paths(name):
    return [p for _, p in _procs(name) if p]


def lp1_pids(instance=None):
    """LostPlanetDX10.exe processes of this instance (by path)"""
    run = os.path.join(ROOT, "game", instance) if instance else RUN
    want = os.path.join(run, "LostPlanetDX10.exe").lower()
    return [pid for pid, p in _procs("LostPlanetDX10.exe") if p and os.path.normpath(p).lower() == os.path.normpath(want)]


def lp1_running():
    """this instance's LP1 is up (its process, or its door answering)"""
    return bool(lp1_pids()) or door_open()


def instances():
    """every LP1 copy folder and whether it runs: [(name, running, owner)]"""
    out = []
    for n in sorted(os.listdir(os.path.join(ROOT, "game"))):
        if n == "LP1run" or (len(n) == 4 and n.startswith("LP1") and "b" <= n[3] <= "z"):
            if os.path.exists(os.path.join(ROOT, "game", n, "LostPlanetDX10.exe")):
                running = bool(lp1_pids(n))
                o = ""
                try:
                    o = open(os.path.join(ROOT, "game", n, "OWNER")).read().strip() if running else ""
                except OSError:
                    pass
                out.append((n, running, o))
    return out


def free_instance():
    """the first LP1 copy that isn't running (None when all are busy)"""
    for n, running, _ in instances():
        if not running:
            return n
    return None


def backup_save(tag=None):
    """a copy of this instance's own save folder (no other save is ever touched)"""
    tag = tag or time.strftime("%Y%m%d-%H%M%S")
    dst = os.path.join(BACKUPS, tag)
    if os.path.isdir(SAVE_DIR):
        shutil.copytree(SAVE_DIR, dst, dirs_exist_ok=True)
    os.makedirs(BACKUPS, exist_ok=True)
    with open(os.path.join(BACKUPS, "LAST"), "w") as f:
        f.write(tag)
    return dst


def restore_save(tag=None):
    if tag is None:
        try:
            tag = open(os.path.join(BACKUPS, "LAST")).read().strip()
        except OSError:
            return None
    src = os.path.join(BACKUPS, tag)
    if not os.path.isdir(src):
        return None
    os.makedirs(SAVE_DIR, exist_ok=True)
    for n in os.listdir(src):
        shutil.copy2(os.path.join(src, n), os.path.join(SAVE_DIR, n))
    return src


def seed_save():
    """first start of an instance: its save folder gets config.ini (windowed 1280x720) + the save from LP1run's
    instance folder, else (once) a read-only copy of %LOCALAPPDATA%\\capcom\\lostplanet"""
    os.makedirs(SAVE_DIR, exist_ok=True)
    if os.path.exists(os.path.join(SAVE_DIR, "config.ini")):
        return None
    for src in (os.path.join(ROOT, "game", "LP1run", "appdata", "capcom", "lostplanet"), CHRIS_LP1_SAVE):
        if src != SAVE_DIR and os.path.exists(os.path.join(src, "config.ini")):
            for n in os.listdir(src):
                shutil.copy2(os.path.join(src, n), os.path.join(SAVE_DIR, n))
            return src
    return None


def owner():
    """who started this instance's running LP1 (OWNER: agent, pid, time); '' when unknown. An OWNER whose LP1 isn't
    running any more is stale: it is removed."""
    try:
        o = open(OWNER).read().strip()
    except OSError:
        return ""
    if o and not lp1_pids():
        try:
            os.remove(OWNER)
        except OSError:
            pass
        return ""
    return o


def mine(agent=None):
    agent = agent or os.environ.get("LPC_AGENT", "anon")
    return owner().split(" ")[0] == agent


def _install_rig():
    """the current rig build (guard DLL + Steam stand-ins) into this instance"""
    b = build_dir()
    for n in ("dinput8.dll", "Steam.dll", "steam_api.dll"):
        src, dst = os.path.join(b, n), os.path.join(RUN, n)
        if os.path.exists(src) and (not os.path.exists(dst) or open(src, "rb").read() != open(dst, "rb").read()):
            shutil.copy2(src, dst)
            print("installed rig %s into game\\%s" % (n, INSTANCE))


# Rig 2026-11-24: apitrace's D3D10 wrapper DLLs (tools\apitrace, MIT) in a copy, so lp1safe still starts LP1 the usual
# way and every D3D10 / DXGI call goes into a .trace (notes\tool-scout.md "Installed tools"). Only while asked for:
# start() takes them out again on every start without apitrace. Never in game\LP1ref (set_instance refuses it).
APITRACE_DIR = os.path.join(ROOT, "tools", "apitrace", "apitrace-14.0-win32")
APITRACE_FILES = ("dxgitrace.dll", "dxgi.dll", "d3d10.dll", "d3d10_1.dll")


def apitrace_files(on):
    """put apitrace's wrappers into this copy (on=True) or take them out; returns the ones there now"""
    for n in APITRACE_FILES:
        dst = os.path.join(RUN, n)
        if on:
            src = os.path.join(APITRACE_DIR, "lib", "wrappers", n)
            if os.path.exists(src) and (not os.path.exists(dst) or os.path.getsize(dst) != os.path.getsize(src)):
                shutil.copy2(src, dst)
        elif os.path.exists(dst):
            os.remove(dst)
    return [n for n in APITRACE_FILES if os.path.exists(os.path.join(RUN, n))]


def start(seconds=900, wait=60, agent=None, audio=None, ttd=False, apitrace=None):
    """Safe start of this instance: refuses while Chris's game runs, while this instance runs, or with work\\STOP;
    its own save folder (seeded once); lp1safe.exe <seconds> <instance> in the background; claims the door.
    Rig 2026-11-24, outside tools (all off by default):
      audio=0.0001   LP1's own audio session at that level from its first sound + DirectSound global focus, for
                     work\\tools\\audio_compare.py (Chris hears nothing; the recording is scaled back up);
      ttd=True       lp1safe "ttd": time limit up to 7200 s, no ghost window (work\\tools\\ttd_record.ps1 attaches);
      apitrace=path  apitrace's D3D10 wrappers in this copy, trace written to path (.trace); without it they're removed."""
    if chris_running():
        raise RuntimeError("Chris's game (game\\LP2) is running: LP1 must not start")
    if not os.path.exists(os.path.join(RUN, "LostPlanetDX10.exe")):
        raise RuntimeError("no LP1 copy game\\%s (make it: work\\lp1ref\\make_lp1_copy.ps1 -Name %s)" % (INSTANCE, INSTANCE))
    if lp1_running():
        raise RuntimeError("LP1 %s already running (started by: %s); free copy: %s" % (INSTANCE, owner() or "?", free_instance()))
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        raise RuntimeError("work\\STOP exists")
    seeded = seed_save()
    if seeded:
        print("save folder of %s seeded from %s" % (INSTANCE, seeded))
    print("save backup:", backup_save())
    stop_file = os.path.join(RUN, "STOP")
    if os.path.exists(stop_file):
        os.remove(stop_file)
    _install_rig()
    tracing = apitrace_files(bool(apitrace))   # Rig 2026-11-24: wrappers only when asked for
    env = dict(os.environ)
    for k in ("LP1RIG_AUDIO", "LP1RIG_TTD", "TRACE_FILE"):
        env.pop(k, None)
    if audio:
        env["LP1RIG_AUDIO"] = str(float(audio))
    if apitrace:
        env["TRACE_FILE"] = os.path.abspath(apitrace)
        print("apitrace: %s in game\\%s, trace -> %s" % (", ".join(tracing), INSTANCE, env["TRACE_FILE"]))
    agent = agent or os.environ.get("LPC_AGENT", "anon")
    with open(OWNER, "w") as f:   # Mirror 2026-11-07: whose this instance is (lp1door.owner(); stale when LP1 is gone)
        f.write("%s pid %d %s" % (agent, os.getpid(), time.strftime("%H:%M:%S")))
    log0 = _log_len()
    safe = os.path.join(build_dir(), "lp1safe.exe")
    subprocess.Popen([safe, str(int(seconds)), INSTANCE] + (["ttd"] if ttd else []), cwd=RUN, env=env,
                     creationflags=0x00000008)  # DETACHED_PROCESS
    t0 = time.time()
    while time.time() - t0 < wait:
        if door_open():
            print("LP1 %s door open after %.1f s (%s)" % (INSTANCE, time.time() - t0, PIPE))
            os.environ["LPC_AGENT"] = agent
            print("claim:", call("claim", agent))
            try:
                log = open(os.path.join(RUN, "lp1ref.log"), errors="replace").read()
            except OSError:
                log = ""
            if "save folder redirected" not in log:
                stop(restore=False)
                raise RuntimeError("guard DLL did not redirect LP1's save folder: stopped (old rig build?)")
            return True
        if _killed_since(log0):
            raise RuntimeError("lp1safe stopped LP1: " + _killed_since(log0))
        time.sleep(0.5)
    raise RuntimeError("LP1 door did not open in %d s" % wait)


def _log_len():
    try:
        return len(open(os.path.join(RUN, "lp1safe.log"), errors="replace").read().splitlines())
    except OSError:
        return 0


def _killed_since(n0):
    try:
        lines = open(os.path.join(RUN, "lp1safe.log"), errors="replace").read().splitlines()[n0:]
    except OSError:
        return ""
    for l in lines:
        if "KILLED" in l or "refused" in l:
            return l
    return ""


def stop(restore=False, timeout=20):
    """STOP file -> this instance's watchdog ends its LP1. The save lives in the instance's own folder, so there is
    nothing to restore (restore=True puts back the backup start() made)."""
    open(os.path.join(RUN, "STOP"), "w").close()
    t0 = time.time()
    while time.time() - t0 < timeout and lp1_pids():
        time.sleep(0.5)
    time.sleep(1)
    try:
        os.remove(OWNER)
    except OSError:
        pass
    if restore:
        print("save restored from:", restore_save())


def guard():
    """Call between steps of long runs: stops LP1 at once when Chris starts his game or work\\STOP appears."""
    if chris_running():
        stop()
        raise RuntimeError("Chris's game started: LP1 stopped")
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        stop()
        raise RuntimeError("work\\STOP: LP1 stopped")


# ---------------------------------------------------------------- shots
def bmp_to_png(bmp, png=None, scale=1):
    data = open(bmp, "rb").read()
    off, = struct.unpack_from("<I", data, 10)
    w, h = struct.unpack_from("<ii", data, 18)
    bpp, = struct.unpack_from("<H", data, 28)
    top_down = h < 0
    h = abs(h)
    row = (w * (bpp // 8) + 3) & ~3
    rows = []
    for y in range(0, h, scale):
        yy = y if top_down else h - 1 - y
        r = data[off + yy * row: off + yy * row + w * 3]
        rgb = bytearray(len(r))
        rgb[0::3], rgb[1::3], rgb[2::3] = r[2::3], r[1::3], r[0::3]
        if scale > 1:
            px = [rgb[i:i + 3] for i in range(0, len(rgb), 3)][::scale]
            rgb = b"".join(px)
        rows.append(b"\x00" + bytes(rgb))
    w2 = (w + scale - 1) // scale
    png = png or bmp[:-4] + ".png"

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(png, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w2, len(rows), 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + chunk(b"IEND", b""))
    return png


def shot(name=None):
    a = call("shot", name) if name else call("shot")
    if a.get("ok"):
        a["png"] = bmp_to_png(a["path"])
    return a


# ---------------------------------------------------------------- stages, rows, checkpoints
def _tables():
    rows, lists = {}, {}
    with open(os.path.join(ROOT, "work", "structure", "lp1", "mission_tables.csv")) as f:
        for r in csv.DictReader(f):
            if r["table"] == "campaign":
                rows[r["name"]] = int(r["index"])
            elif r["table"].startswith("stages:"):
                lists.setdefault(r["table"][7:], []).append(r["name"].replace("Stage", "s").lower())
    return rows, lists


def stage_info(stage):
    """s104 -> {stage, row, mission_row_name, first, start, continues}"""
    st = norm_stage(stage)
    rows, lists = _tables()
    out = {"stage": st}
    for m, sts in lists.items():
        if st in sts:
            # entry row = the row before the mission's (its intermission / demo): entering a mission row directly
            # starts the mission without loading its stage (player at 0,0,0, nothing drawn; tested 2026-11-06)
            out.update(row=rows.get(m), entry_row=rows.get(m) - 1, row_name=m, first=sts[0], index=sts.index(st))
            break
    try:
        mj = json.load(open(os.path.join(LPC, st, "mission.json")))
        out["start"] = mj.get("start")
        out["continues"] = [(c["pos"], c.get("angle", 0)) for c in mj.get("continues", []) if isinstance(c, dict)]
        out["mission"] = mj.get("mission")
    except OSError:
        out["continues"] = []
    return out


def norm_stage(s):
    s = str(s).lower().strip()
    if s.startswith("0x"):
        s = s[2:]
    if s.startswith("s"):
        s = s[1:]
    return "s" + s.zfill(3)


def checkpoint(info, cp):
    """0 = stage start (angle of the nearest continue point), 1.. = continue points"""
    conts = [c for c in info.get("continues", []) if any(c[0])]
    if cp == 0 and info.get("start"):
        p = info["start"]
        ang = 0.0
        if conts:
            ang = min(conts, key=lambda c: sum((a - b) ** 2 for a, b in zip(c[0], p)))[1]
        return p, ang
    if 1 <= cp <= len(conts):
        return conts[cp - 1]
    raise ValueError("%s has checkpoints 0..%d" % (info["stage"], len(conts)))


# ---------------------------------------------------------------- navigation
def status():
    return call("status")


def in_gameplay(st=None):
    st = st or status()
    p = st.get("player")
    ms = st.get("mission_state") or {}
    return bool(p) and any(abs(v) > 1 for v in p.get("pos", [0])) and ms.get("phase") == 1 and ms.get("result") == 0


def wait_gameplay(stage=None, timeout=120, settle=2.0, keys=False):
    """until the player unit stands in <stage> with the mission playing; keys=True presses Esc / Enter in between
    (skips demos, result and intermission screens), never while in gameplay."""
    t0 = time.time()
    last_key = 0
    ok_since = None
    while time.time() - t0 < timeout:
        guard()
        st = status()
        good = in_gameplay(st) and (stage is None or st.get("stage") == norm_stage(stage))
        if good:
            ok_since = ok_since or time.time()
            if time.time() - ok_since >= settle:
                return st
        else:
            ok_since = None
            k = _skip_key(st) if keys and time.time() - last_key > 2.5 else None
            if k:
                call("key", k)
                last_key = time.time()
        time.sleep(0.4)
    raise TimeoutError("not in gameplay of %s after %d s (last: %s %s)" % (stage, timeout, st.get("stage"), st.get("row_name")))


def _skip_key(st):
    """the key that moves a flow row on, or None: only while the campaign chapter runs (never at the title, where
    Esc opens the quit box) and never in gameplay. Demo rows: Esc; intermission rows: Enter; a mission row whose
    mission has a result (clear / result screens): Enter."""
    ch = st.get("chapter") or {}
    if not ch.get("active") or in_gameplay(st):
        return None
    name = st.get("row_name", "")
    if name.startswith("d"):
        return "0x01"
    if name.startswith("InterMission"):
        return "0x1C"
    ms = st.get("mission_state") or {}
    if name.startswith("Mission") and ms.get("result"):
        return "0x1C"
    return None


TITLE_TO_YES = ["key 0x1C", "wait 240", "key 0x1C", "wait 240", "key 0x1C", "wait 200", "key 0x1C", "wait 200",
                "key 0x1C", "wait 300", "key 0x1C", "wait 300", "key 0xCB", "wait 30", "key 0x1C", "wait 700"]


def _queue(lines, frames_timeout=60):
    """send lp1ref.cmd lines through the door and wait until the queue drained (their waits ran)"""
    for l in lines:
        call("ref", *l.split())
    # the ref engine runs one line per frame after waits; poll the frame counter until the total waits passed
    total = sum(int(l.split()[1]) for l in lines if l.startswith("wait ")) + len(lines) * 2
    f0 = status()["frame"]
    t0 = time.time()
    while status()["frame"] - f0 < total and time.time() - t0 < frames_timeout:
        time.sleep(0.3)


def newgame(row=None, stage=None, timeout=150):
    """From the title: New Game -> Normal -> Yes; with row / stage the opening demo's end jumps straight to that flow
    row (nav row hook on the row advance 0x0069DAD0), else plays on to s223. Returns the gameplay status."""
    if stage is not None:
        info = stage_info(stage)
        row = info["entry_row"]
    st = status()
    if st.get("t", 0) < 20:          # the title takes ~14 s after the start (more when two LP1 copies load at once)
        time.sleep(20 - st.get("t", 0))
    _queue(TITLE_TO_YES)
    if row is not None:
        call("nav", "row", row)
    t0 = time.time()
    last = time.time()
    while not (status().get("chapter") or {}).get("active"):
        if time.time() - t0 > 25:
            raise RuntimeError("New Game did not start a campaign chapter (menu sequence off?)")
        if time.time() - last > 4:     # the Yes / No box came up late: Left (Yes) + Enter again
            _queue(["key 0xCB", "wait 30", "key 0x1C", "wait 60"])
            last = time.time()
        time.sleep(0.3)
    time.sleep(1.0)
    call("key", "0x01")             # skip d22x06 (row 0): its end advances the flow
    target = info["first"] if stage is not None else (None if row is not None else "s223")
    st = wait_gameplay(target, timeout=timeout, keys=True)
    if stage is not None and norm_stage(stage) != info["first"]:
        return warp(stage)
    return st


def warp(stage, cp=0, timeout=150):
    """Go to <stage> (checkpoint cp) from LP1 gameplay: same stage = teleport; same mission = LP1's own area jump
    (0x00654CE0, as an AreaHit jump zone does); another mission = arm the flow row, set the mission-clear bit, skip
    the result / demo screens, then area-jump inside the new mission if the stage isn't its first."""
    info = stage_info(stage)
    st = status()
    pos, ang = checkpoint(info, cp)
    cur = st.get("stage")
    if info.get("row") is None:
        raise ValueError("%s is in no mission stage list" % info["stage"])
    if st.get("row") != info["row"]:
        if not in_gameplay(st):
            raise RuntimeError("warp to another mission needs LP1 gameplay first (newgame)")
        call("nav", "row", info["entry_row"])
        call("mission", "clear")   # LP1's own clear (requestMissionClear) -> result screen -> the flow (our hook: to row)
        st = wait_gameplay(info["first"], timeout=timeout, keys=True)
        cur = st.get("stage")
    if cur == info["stage"]:
        a = call("teleport", pos[0], pos[1], pos[2], ang)
        time.sleep(0.5)
        return status()
    code = info["stage"][1:]
    # LP1's area jump only starts the target's preload when that stage isn't loaded yet (an AreaHit jump zone runs
    # every frame while you stand in it): ask again every 2 s until the stage word shows the target
    t0 = time.time()
    while status().get("stage") != info["stage"]:
        if time.time() - t0 > timeout:
            raise TimeoutError("area jump to %s did not happen" % info["stage"])
        guard()
        call("jump", code, pos[0], pos[1], pos[2], ang)
        time.sleep(2.0)
    return wait_gameplay(info["stage"], timeout=timeout)


def clear(timeout=60):
    """clear the current mission the way LP1 does (door `mission clear` = sPlanetMain::requestMissionClear); returns
    once LP1 has set mission [7] 0x1 itself"""
    seq = call("events", "seq")["seq"]
    a = call("mission", "clear")
    if not a.get("ok"):
        raise RuntimeError("mission clear: %s" % a)
    t0 = time.time()
    while time.time() - t0 < timeout:
        if call("events", "since", seq, "--kind", "lp1_clear").get("events"):
            return True
        time.sleep(0.3)
    raise TimeoutError("LP1 did not set the mission clear")


def flow_rows():
    """campaign flow: {row: name}"""
    rows, _ = _tables()
    return {v: k for k, v in rows.items()}


def demo(name, timeout=300, settle=3.0):
    """Reach a flow demo (d22x02, d70000, d11x00, ...) the way a player does: play into the mission before it, at its
    last stage (the demo plays in that mission's world), clear the mission LP1's way, confirm the result screen /
    skip the demos and intermissions in between, and stop pressing anything once the demo's own row plays.
    Returns the status with the demo running (its scheduler units are checked)."""
    rows, lists = _tables()
    if name not in rows or not name.startswith("d"):
        raise ValueError("%s is not a flow demo (flow demos: %s)" % (name, ", ".join(n for n in rows if n.startswith("d"))))
    R = rows[name]
    by_row = flow_rows()
    M = max(r for n, r in rows.items() if n.startswith("Mission") and r < R) if R > 2 else None
    if M is None:   # d22x06 (0) / d22x00 (1): the opening, straight from New Game
        if not door_open():
            start(1500)
        _queue(TITLE_TO_YES)
        if R:
            call("nav", "row", R)
        call("key", "0x01")
    else:
        last = lists[by_row[M]][-1]
        st = status() if door_open() else None
        if st is not None and st.get("row") is not None and M < st["row"] <= R:
            pass   # already past that mission's clear, on the way (e.g. d70000 right after d22x02)
        else:
            if st is not None and st.get("row") is not None and st["row"] < M and not in_gameplay(st):
                st = wait_gameplay(None, timeout=240, keys=True)   # in demos / intermissions before it: play on
            if st is None:
                start(1500)
                newgame(stage=last)
            elif st.get("row") != M or st.get("stage") != last or not in_gameplay(st):
                warp(last)
            call("god", "on")
            clear()
    t0 = time.time()
    last_key = 0
    ok_since = None
    while time.time() - t0 < timeout:
        guard()
        st = status()
        row = st.get("row")
        if row == R:
            sch = call("units", "--kind", "all", "--class", "*Scheduler*", "--limit", "5").get("count", 0)
            if st.get("stage") is not None and sch:
                ok_since = ok_since or time.time()
                if time.time() - ok_since >= settle:
                    st["schedulers"] = sch
                    return st
        elif row is not None and row > R:
            raise RuntimeError("flow went past %s (now row %d %s)" % (name, row, st.get("row_name")))
        else:
            ok_since = None
            k = _skip_key(st) if time.time() - last_key > 2.5 else None
            if k:
                call("key", k)
                last_key = time.time()
        time.sleep(0.4)
    raise TimeoutError("did not reach demo %s (last: row %s %s)" % (name, st.get("row"), st.get("row_name")))


# ---------------------------------------------------------------- CLI
def main(argv):
    compact = False
    while argv[:1] in (["-c"], ["--compact"], ["--instance"], ["-i"]):
        if argv[0] in ("--instance", "-i"):
            set_instance(argv[1])
            argv = argv[2:]
        else:
            compact, argv = True, argv[1:]
    if not argv:
        print(__doc__)
        return 0
    c = argv[0]
    if c == "instances":
        for n, running, o in instances():
            print("%-7s %s %s" % (n, "running" if running else "free", o))
        return 0
    if c == "start":   # Rig 2026-11-24: start [seconds] [audio[=level]] [ttd] [apitrace=<file.trace>]
        secs = int(argv[1]) if len(argv) > 1 and argv[1].isdigit() else 900
        opt = {a.split("=")[0]: (a.split("=", 1)[1] if "=" in a else True) for a in argv[1:] if not a.isdigit()}
        start(secs, audio=(0.0001 if opt.get("audio") is True else opt.get("audio")), ttd=bool(opt.get("ttd")),
              apitrace=opt.get("apitrace"))
        return 0
    if c == "stop":
        stop()
        return 0
    if c == "stages":
        rows, lists = _tables()
        for m, sts in lists.items():
            for s in sts:
                i = stage_info(s)
                print(s, m, "row", i.get("row"), "checkpoints", 1 + len([x for x in i.get("continues", []) if any(x[0])]))
        return 0
    if c == "newgame":
        a = argv[1] if len(argv) > 1 else None
        r = newgame(stage=a) if a and not a.isdigit() else newgame(row=int(a) if a else None)
    elif c == "demo":
        r = demo(argv[1])
    elif c == "clear":
        r = {"ok": clear()}
    elif c == "warp":
        r = warp(argv[1], int(argv[2]) if len(argv) > 2 else 0)
    elif c == "shot":
        r = shot(argv[1] if len(argv) > 1 else None)
    elif c == "bmp2png":
        print(bmp_to_png(argv[1]))
        return 0
    else:
        try:
            r = call(c, *argv[1:])
        except ConnectionError as e:
            print(json.dumps({"ok": False, "error": str(e)}))
            return 2
    print(json.dumps(r, separators=(",", ":")) if compact else json.dumps(r, indent=1))
    return 0 if r.get("ok", True) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
