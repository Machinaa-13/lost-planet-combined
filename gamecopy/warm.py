"""Warm test copies (Turbo, 2026-11-29): keep a game copy running between smokes, scenario runs and builds.

    python work\\gamecopy\\warm.py status <copy>                  what runs there (pid, build fingerprints, idle time)
    python work\\gamecopy\\warm.py ensure <copy> --build <dir> [--src <checkout> | --commit <sha> --repo <checkout>]
                                         [--claimant Name] [--agent a] [--cold] [--data-changed]
        -> leaves the copy running the build, in gameplay (aArea_1_08), with as little restarting as possible:
             same host + same module as the running game   -> reused as it is ("warm")
             same host, other lpc_game.dll (split build)   -> door reload-module ("module swap", ~0.1 s)
             anything else (host changed, single build, crashed, data / ini changed, --cold) -> restart
    python work\\gamecopy\\warm.py swap <copy> --build <dir>        module only (lpc_game.dll + reload-module)
    python work\\gamecopy\\warm.py stop <copy>                      pid-checked taskkill (LP2 ignores WM_CLOSE: no 20 s wait)
    python work\\gamecopy\\warm.py fp <checkout> [--commit sha]     host / module fingerprints of a dll\\ tree
    python work\\gamecopy\\warm.py reap [--idle-min 20]             close warm copies nobody used for N minutes

Fingerprints are git blob ids of everything under dll\\ (tracked + untracked-not-ignored files; the working tree's
content when --src, the commit's when --commit). The host fingerprint leaves out the .cpp files that only go into
lpc_game.dll (build.bat MODSRC: rebuild\\, game\\, feel\\ except feel.cpp, dev.cpp, party.cpp, module_main / _shim);
headers always count for both. They are written to game\\<copy>\\LPC.build.json at every install / swap / start.

Rules this keeps (team brief): copies start only through start_copy.ps1 -Guard; installs only with -Claimant into a
copy we claimed (or the train's reserved LP2p / LP2q); never game\\LP2; a pid is checked before it is closed.
Restart costs measured 2026-11-29 (LP2p smokes): start to gameplay 11.5-12.4 s + start_copy's 15 s guard window,
quit 22 s (WM_CLOSE / SC_CLOSE ignored, then taskkill). A warm reuse costs ~1 s, a module swap ~2 s (claim + swap +
10 s stability wait before the next one, which the door enforces).
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
GAME = os.path.join(ROOT, "game")
sys.path.insert(0, os.path.join(WORK, "door"))
import door  # noqa: E402

STATE = "LPC.build.json"
AGENT = "warm"
MODULE_ONLY = re.compile(r"^dll/src/(rebuild/[^/]+\.cpp|game/[^/]+\.cpp|feel/(?!feel\.cpp)[^/]+\.cpp|dev\.cpp|party\.cpp|"
                         r"module/module_(main|shim)\.cpp)$", re.I)


def log_default(s):
    print("[%s] %s" % (datetime.datetime.now().strftime("%H:%M:%S"), s), flush=True)


# ---------------------------------------------------------------- fingerprints
def _git(repo, *a, input=None):
    r = subprocess.run(["git", "-C", repo] + list(a), capture_output=True, text=True, encoding="utf-8",
                       errors="replace", input=input)
    if r.returncode:
        raise RuntimeError("git %s: %s" % (" ".join(a), (r.stderr or r.stdout).strip()[:300]))
    return r.stdout


def _combine(pairs):
    host, mod = hashlib.sha1(), hashlib.sha1()
    for path, blob in sorted(pairs):
        line = ("%s %s\n" % (path, blob)).encode()
        mod.update(line)
        if not MODULE_ONLY.match(path):
            host.update(line)
    return {"host": host.hexdigest()[:16], "module": mod.hexdigest()[:16], "files": len(pairs)}


def fp_tree(checkout):
    """Fingerprints of the working tree's dll\\ (uncommitted edits count)."""
    top = _git(checkout, "rev-parse", "--show-toplevel").strip()
    files = [l for l in _git(top, "ls-files", "--cached", "--others", "--exclude-standard", "--", "dll").splitlines()
             if l.strip() and not l.startswith("dll/build/")]
    files = [f for f in files if os.path.isfile(os.path.join(top, f))]
    blobs = _git(top, "hash-object", "--stdin-paths", input="\n".join(files) + "\n").split()
    return _combine(list(zip(files, blobs)))


def fp_commit(repo, commit):
    """Fingerprints of a commit's dll\\ (git ls-tree: no checkout needed)."""
    pairs = []
    for l in _git(repo, "ls-tree", "-r", commit, "--", "dll").splitlines():
        meta, path = l.split("\t", 1)
        pairs.append((path, meta.split()[2]))
    return _combine(pairs)


# ---------------------------------------------------------------- copy state
def gdir(copy):
    if copy.upper() == "LP2" or not re.match(r"^LP2[a-z]$", copy):
        raise SystemExit("warm.py: %s is not a test copy (never game\\LP2)" % copy)
    return os.path.join(GAME, copy)


def copy_pids(copy):
    exe = os.path.join(GAME, copy, "LP2DX11.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True,
                         encoding="utf-8", errors="replace").stdout
    return [int(p) for p, path in (l.split("|", 1) for l in out.splitlines() if "|" in l) if path.strip().lower() == exe]


def read_state(copy):
    try:
        with open(os.path.join(gdir(copy), STATE), encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def write_state(copy, st):
    p = os.path.join(gdir(copy), STATE)
    with open(p + ".tmp", "w", encoding="utf-8") as f:
        json.dump(st, f, indent=1)
    os.replace(p + ".tmp", p)


def ini_sig(copy):
    try:
        with open(os.path.join(gdir(copy), "LPC.ini"), "rb") as f:
            return hashlib.sha1(f.read()).hexdigest()[:16]
    except OSError:
        return ""


def dll_sig(path):
    try:
        st = os.stat(path)
        return "%d:%d" % (st.st_size, int(st.st_mtime))
    except OSError:
        return ""


def call(copy, *a, agent=AGENT, timeout=None):
    try:
        kw = {"timeout": timeout} if timeout else {}
        return door.call(*[str(x) for x in a], instance=copy, agent=agent, **kw)
    except Exception as e:  # noqa: BLE001
        return {"ok": False, "error": str(e)}


def status(copy):
    """{running, pid, recorded pid, door, scene, split, host, module, idle_s, ...}"""
    st = read_state(copy)
    pids = copy_pids(copy)
    r = dict(st)
    r["running_pids"] = pids
    r["same_process"] = bool(pids) and pids == [st.get("pid")]
    s = call(copy, "status") if pids else {}
    r["door"] = bool(s.get("ok"))
    r["scene"] = s.get("scene")
    if st.get("last_used"):
        try:
            r["idle_s"] = round(time.time() - datetime.datetime.fromisoformat(st["last_used"]).timestamp())
        except ValueError:
            pass
    return r


def touch(copy, **kv):
    st = read_state(copy)
    st.update(kv)
    st["last_used"] = datetime.datetime.now().isoformat(timespec="seconds")
    write_state(copy, st)


# ---------------------------------------------------------------- stop / install / start
def stop(copy, log=log_default, pid=None):
    """Close the copy's game: pid-checked taskkill (LP2 has no clean quit from outside: WM_CLOSE is ignored)."""
    pids = copy_pids(copy)
    if not pids:
        return "not running"
    if pid is not None and pids != [pid]:
        return "pid check failed: not closing (copy pids %s, expected %s)" % (pids, pid)
    if len(pids) != 1:
        return "pid check failed: %d processes run from game\\%s" % (len(pids), copy)
    subprocess.run(["taskkill", "/PID", str(pids[0]), "/F"], capture_output=True)
    t = time.time()
    while time.time() - t < 10 and copy_pids(copy):
        time.sleep(0.3)
    st = read_state(copy)
    st["pid"] = None
    st["stopped"] = datetime.datetime.now().isoformat(timespec="seconds")
    write_state(copy, st)
    return "taskkill /F pid %d (%.1f s)" % (pids[0], time.time() - t)


def install(copy, build, claimant=None, log=log_default):
    args = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            os.path.join(WORK, "gamecopy", "install_build.ps1"), "-Build", build, "-Copy", copy]
    if claimant:
        args += ["-Claimant", claimant]
    r = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
    log("install: %s" % (r.stdout.strip() or r.stderr.strip())[-300:])
    return r.returncode == 0


def start(copy, log=log_default, timeout=150):
    """start_copy.ps1 -Guard -Warp 'direct 1 8'; waits for the door and gameplay in aArea_1_08. Returns pid or None."""
    w = os.path.join(gdir(copy), "LPC.warp")
    if os.path.exists(w):
        os.remove(w)
    t0 = time.time()
    p = subprocess.Popen(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                          os.path.join(WORK, "gamecopy", "start_copy.ps1"), "-Copy", copy, "-Guard", "-GuardSeconds",
                          "15", "-Warp", "direct 1 8", "-WarpDelay", "10"], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
    pid = None
    for l in p.stdout:
        m = re.search(r"started pid (\d+)", l)
        if m:
            pid = int(m.group(1))
            t0 = time.time()   # Pipeline2: a wait for a copy slot (pool.py slot) doesn't count against the timeout
            break
    if not pid:
        p.wait()
        log("start_copy didn't start game\\%s" % copy)
        return None
    import threading
    threading.Thread(target=lambda: [None for _ in p.stdout], daemon=True).start()
    while time.time() - t0 < timeout:
        if pid not in copy_pids(copy):
            log("game\\%s exited during start-up" % copy)
            return None
        s = call(copy, "status")
        if (s.get("scene") == "aArea_1_08" or s.get("area") == "aArea_1_08") and call(copy, "read", "player").get("ok"):
            log("game\\%s in gameplay %.1f s after start (pid %d)" % (copy, time.time() - t0, pid))
            return pid
        time.sleep(1.0)
    log("game\\%s not in gameplay %d s after start" % (copy, timeout))
    return None


def swap(copy, build, agent=AGENT, log=log_default):
    """lpc_game.dll of build into the running copy through door reload-module. (ok, detail)"""
    dll = os.path.join(build, "lpc_game.dll")
    if not os.path.exists(dll):
        return False, "no lpc_game.dll in %s (a single build: restart instead)" % build
    m = call(copy, "module", agent=agent)
    if not m.get("ok") or m.get("split") is False:
        return False, "the running game has no module (single dinput8.dll build): %s" % (m.get("note") or m.get("error"))
    c = call(copy, "claim", "module", agent=agent)
    if not c.get("ok"):
        return False, "claim module: %s" % c.get("error")
    t0 = time.time()
    try:
        for _ in range(30):   # the door's stability wait after an earlier swap (10 s)
            r = call(copy, "reload-module", dll, agent=agent, timeout=60)
            if r.get("ok") or "stability" not in str(r.get("error", "")):
                break
            time.sleep(1.0)
        if not r.get("ok"):
            return False, "reload-module: %s" % r.get("error")
        time.sleep(1.5)
        m = call(copy, "module", agent=agent)
        bad = [e for e in (call(copy, "errors", agent=agent).get("errors") or [])
               if "module" in json.dumps(e).lower() and e.get("severe")]
        if bad:
            return False, "module errors after the swap: %s" % json.dumps(bad[-1])[:200]
        return True, "module swapped in %.1f s (%s, %s)" % (time.time() - t0, m.get("copy"), m.get("info"))
    finally:
        call(copy, "release", "module", agent=agent)


def ensure(copy, build, fp, claimant=None, log=log_default, cold=False, data_changed=False, agent=AGENT):
    """Leave game\\<copy> running `build` (fingerprints fp = {"host", "module"}) in gameplay.
    Returns (how, seconds, pid): how = 'warm' | 'module swap' | 'restart' | 'failed: ...'."""
    t0 = time.time()
    claim = os.path.join(gdir(copy), "CLAIM.txt")
    if os.path.exists(claim):
        with open(claim, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if not claimant or claimant not in text:
            return "failed: game\\%s is claimed (%s): pass the claimant named there" % (copy, text.strip()[:120]), 0.0, None
    st = status(copy)
    split = os.path.exists(os.path.join(build, "lpc_game.dll"))
    why = None
    if cold:
        why = "--cold"
    elif not st["running_pids"]:
        why = "not running"
    elif not st["same_process"]:
        why = "the running game (pid %s) isn't the one recorded (%s)" % (st["running_pids"], st.get("pid"))
    elif not st["door"]:
        why = "no door answer"
    elif st.get("host") != fp.get("host"):
        why = "host dinput8.dll changed (%s -> %s)" % (st.get("host"), fp.get("host"))
    elif data_changed:
        why = "data changed (--data)"
    elif st.get("ini") != ini_sig(copy):
        why = "LPC.ini changed since the start (start-up keys)"
    elif st.get("kind") != ("split" if split else "single"):
        why = "build kind %s -> %s" % (st.get("kind"), "split" if split else "single")
    elif call(copy, "read", "player").get("ok") is not True and st.get("scene") != "aArea_1_08":
        why = "not in gameplay (scene %s)" % st.get("scene")
    if why is None:
        crash = sorted(os.listdir(os.path.join(gdir(copy), "crash"))) if os.path.isdir(os.path.join(gdir(copy), "crash")) else []
        if st.get("crash_files") is not None and len(crash) > st.get("crash_files", 0):
            why = "a crash report appeared since the last use"
    if why is None and st.get("module") != fp.get("module"):
        unpark(copy)
        ok, detail = swap(copy, build, agent=agent, log=log)
        if ok:
            touch(copy, module=fp.get("module"), build=build, how="module swap")
            log("warm: game\\%s %s" % (copy, detail))
            return "module swap", time.time() - t0, st.get("pid")
        why = "module swap failed: %s" % detail
    if why is None:
        unpark(copy)
        touch(copy, how="warm")
        log("warm: game\\%s already runs this build (host %s, module %s): reused" % (copy, fp.get("host"), fp.get("module")))
        return "warm", time.time() - t0, st.get("pid")
    log("warm: game\\%s restart (%s)" % (copy, why))
    if st["running_pids"]:
        if not st["same_process"] and st.get("pid") is not None:
            return "failed: %s runs a game this tool didn't start (pids %s): not closing it" % (copy, st["running_pids"]), \
                time.time() - t0, None
        log("stop: %s" % stop(copy, log=log, pid=st["running_pids"][0] if len(st["running_pids"]) == 1 else -1))
    if not install(copy, build, claimant, log=log):
        return "failed: install", time.time() - t0, None
    pid = start(copy, log=log)
    if not pid:
        return "failed: start", time.time() - t0, None
    crash = os.path.join(gdir(copy), "crash")
    write_state(copy, {"pid": pid, "host": fp.get("host"), "module": fp.get("module"), "build": build,
                       "kind": "split" if split else "single", "ini": ini_sig(copy),
                       "crash_files": len(os.listdir(crash)) if os.path.isdir(crash) else 0,
                       "started": datetime.datetime.now().isoformat(timespec="seconds"),
                       "last_used": datetime.datetime.now().isoformat(timespec="seconds"), "how": "restart",
                       "why_restart": why})
    return "restart", time.time() - t0, pid


def park(copy):
    """An idle warm copy costs ~a quarter of its GPU time: frozen (door time pause) at `time speed 0.25` = the frame
    limiter at ~30 fps. Owned by agent 'warm', so the door's 10 min idle rule puts it back to normal by itself and
    ensure()'s `release all` undoes it at once."""
    a = call(copy, "time", "speed", "0.25")
    b = call(copy, "time", "pause")
    touch(copy, parked=datetime.datetime.now().isoformat(timespec="seconds"))
    return "parked: ~30 fps, paused" if a.get("ok") and b.get("ok") else "not parked (%s / %s)" % (
        a.get("error") or "ok", b.get("error") or "ok")


def unpark(copy):
    call(copy, "release", "all")   # agent warm's time changes go back to normal (ClockOnRelease)
    st = read_state(copy)
    if st.pop("parked", None):
        write_state(copy, st)


def after_use(copy, pid=None):
    """Record the end of a use (idle time starts; crash files counted so the next ensure sees new ones)."""
    crash = os.path.join(gdir(copy), "crash")
    st = read_state(copy)
    if pid is not None and st.get("pid") not in (None, pid):
        return
    touch(copy, crash_files=len(os.listdir(crash)) if os.path.isdir(crash) else 0)


def reap(idle_min=20.0, log=log_default, copies=None):
    """Close warm copies (LPC.build.json says we started them, same pid still running) idle for idle_min minutes."""
    closed = []
    for c in copies or sorted(d for d in os.listdir(GAME) if re.match(r"^LP2[a-z]$", d)):
        st = read_state(c)
        if not st.get("pid") or not st.get("last_used"):
            continue
        try:
            idle = time.time() - datetime.datetime.fromisoformat(st["last_used"]).timestamp()
        except ValueError:
            continue
        if idle < idle_min * 60:
            continue
        pids = copy_pids(c)
        if pids != [st["pid"]]:
            continue
        log("reap: game\\%s idle %.0f min: %s" % (c, idle / 60, stop(c, log=log, pid=st["pid"])))
        closed.append(c)
    return closed


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["status", "ensure", "swap", "stop", "fp", "reap"])
    ap.add_argument("target", nargs="?", help="copy (LP2x) or, for fp, a checkout")
    ap.add_argument("--build")
    ap.add_argument("--src", help="checkout whose working tree's dll\\ the build was made from")
    ap.add_argument("--commit", help="commit the build was made from (with --repo)")
    ap.add_argument("--repo", default=WORK)
    ap.add_argument("--claimant")
    ap.add_argument("--agent", default=AGENT)
    ap.add_argument("--cold", action="store_true")
    ap.add_argument("--data-changed", action="store_true")
    ap.add_argument("--idle-min", type=float, default=20.0)
    a = ap.parse_args()
    if a.cmd == "fp":
        print(json.dumps(fp_commit(a.target or a.repo, a.commit) if a.commit else fp_tree(a.target or a.repo)))
        return 0
    if a.cmd == "reap":
        print(reap(a.idle_min))
        return 0
    if not a.target:
        ap.error("copy?")
    if a.cmd == "status":
        print(json.dumps(status(a.target), indent=1))
        return 0
    if a.cmd == "stop":
        print(stop(a.target))
        return 0
    if not a.build:
        ap.error("--build")
    build = os.path.abspath(a.build)
    if a.cmd == "swap":
        ok, d = swap(a.target, build, agent=a.agent)
        if ok:
            touch(a.target, module=fp_tree(a.src)["module"] if a.src else "swapped", build=build, how="module swap")
        print(d)
        return 0 if ok else 1
    fp = fp_commit(a.repo, a.commit) if a.commit else fp_tree(a.src or os.path.dirname(os.path.dirname(build)))
    how, dt, pid = ensure(a.target, build, fp, a.claimant, cold=a.cold, data_changed=a.data_changed, agent=a.agent)
    print("%s in %.1f s (pid %s)" % (how, dt, pid))
    return 1 if how.startswith("failed") else 0


if __name__ == "__main__":
    sys.exit(main())
