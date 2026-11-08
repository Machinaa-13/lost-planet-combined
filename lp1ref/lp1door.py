#!/usr/bin/env python3
r"""LP1 door client (Mirror 2026-11-06): talk to real LP1 through \\.\pipe\lp1-door (lp1door.cpp in the lp1ref rig).

    python work\lp1ref\lp1door.py [-c] <command> [args...]       one command, prints the JSON answer
    python work\lp1ref\lp1door.py start [seconds]                 safe start (checks, save backup, lp1safe.exe)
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
RUN = os.path.join(ROOT, "game", "LP1run")
SAFE = os.path.join(HERE, "build", "lp1safe.exe")
PIPE = r"\\.\pipe\lp1-door"
SAVE_DIR = os.path.join(os.environ.get("LOCALAPPDATA", ""), "capcom", "lostplanet")
BACKUPS = os.path.join(ROOT, "work", "scratch", "mirror", "lp1save-backups")
LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")   # converted mission.json (start / continue points), read only


# ---------------------------------------------------------------- pipe
def call(cmd, *args, timeout=30.0):
    """One command -> answer dict. ConnectionError when LP1 (the door) isn't running."""
    line = (cmd + "".join(" " + (('"%s"' % a) if " " in str(a) else str(a)) for a in args)).strip()
    line += " --agent %s\n" % os.environ.get("LPC_AGENT", "anon")   # changes need the claim's agent (start() claims)
    deadline = time.time() + 5
    while True:
        try:
            f = open(PIPE, "r+b", buffering=0)
            break
        except FileNotFoundError:
            raise ConnectionError("no LP1 door (LP1 not running under lp1safe?)")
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


def _image_paths(name):
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command",
                              "Get-Process -Name %s -ErrorAction SilentlyContinue | ForEach-Object { $_.Path }" % name[:-4]],
                             capture_output=True, text=True, timeout=30).stdout
    except Exception:
        return []
    return [l.strip() for l in out.splitlines() if l.strip()]


def lp1_running():
    return bool(_image_paths("LostPlanetDX10.exe")) or door_open()


def backup_save(tag=None):
    tag = tag or time.strftime("%Y%m%d-%H%M%S")
    dst = os.path.join(BACKUPS, tag)
    if os.path.isdir(SAVE_DIR):
        shutil.copytree(SAVE_DIR, dst, dirs_exist_ok=True)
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
    for n in os.listdir(src):
        shutil.copy2(os.path.join(src, n), os.path.join(SAVE_DIR, n))
    return src


OWNER = os.path.join(RUN, "OWNER")


def owner():
    """who started the running LP1 (start() writes game/LP1run/OWNER: agent, pid, time); '' when unknown"""
    try:
        return open(OWNER).read().strip()
    except OSError:
        return ""


def mine(agent=None):
    agent = agent or os.environ.get("LPC_AGENT", "anon")
    return owner().split(" ")[0] == agent


def start(seconds=900, wait=60, agent=None):
    """Safe start: refuses while Chris's game or another LP1 runs; backs up the save; lp1safe.exe in the background."""
    if chris_running():
        raise RuntimeError("Chris's game (game\\LP2) is running: LP1 must not start")
    if lp1_running():
        raise RuntimeError("LP1 already running (one LP1 at a time; started by: %s)" % (owner() or "?"))
    if os.path.exists(os.path.join(ROOT, "work", "STOP")):
        raise RuntimeError("work\\STOP exists")
    os.makedirs(BACKUPS, exist_ok=True)
    print("save backup:", backup_save())
    stop_file = os.path.join(RUN, "STOP")
    if os.path.exists(stop_file):
        os.remove(stop_file)
    # dinput8.dll in game\LP1run must be the current rig build
    built = os.path.join(HERE, "build", "dinput8.dll")
    inst = os.path.join(RUN, "dinput8.dll")
    if os.path.exists(built) and (not os.path.exists(inst) or open(built, "rb").read() != open(inst, "rb").read()):
        shutil.copy2(built, inst)
        print("installed rig dinput8.dll into game\\LP1run")
    with open(OWNER, "w") as f:   # Mirror 2026-11-07: one LP1 at a time; others see whose it is (lp1door.owner())
        f.write("%s pid %d %s" % (agent or os.environ.get("LPC_AGENT", "anon"), os.getpid(), time.strftime("%H:%M:%S")))
    log0 = _log_len()
    subprocess.Popen([SAFE, str(int(seconds))], cwd=RUN, creationflags=0x00000008)  # DETACHED_PROCESS
    t0 = time.time()
    while time.time() - t0 < wait:
        if door_open():
            print("LP1 door open after %.1f s" % (time.time() - t0))
            os.environ["LPC_AGENT"] = agent or os.environ.get("LPC_AGENT", "anon")
            print("claim:", call("claim", os.environ["LPC_AGENT"]))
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


def stop(restore=True, timeout=20):
    open(os.path.join(RUN, "STOP"), "w").close()
    t0 = time.time()
    while time.time() - t0 < timeout and _image_paths("LostPlanetDX10.exe"):
        time.sleep(0.5)
    time.sleep(1)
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
    if st.get("t", 0) < 15:          # the title takes ~14 s after the start
        time.sleep(15 - st.get("t", 0))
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
        call("flag", 15, 31, 1)    # mission [7] bit 0x1 = mission clear -> the chapter advances the flow (our hook: to row)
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


# ---------------------------------------------------------------- CLI
def main(argv):
    compact = False
    if argv[:1] in (["-c"], ["--compact"]):
        compact, argv = True, argv[1:]
    if not argv:
        print(__doc__)
        return 0
    c = argv[0]
    if c == "start":
        start(int(argv[1]) if len(argv) > 1 else 900)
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
