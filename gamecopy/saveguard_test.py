"""Save guard test (XliveSetup, 2026-12-24): a test copy plays and saves, the player's own save and settings stay
exactly as they were.

    python work\\gamecopy\\saveguard_test.py <copy> --name <You>             the normal case (claimed copy, idle)
    python work\\gamecopy\\saveguard_test.py <copy> --name <You> --dll-guard  a copy never set up (no SaveRoot, any
                                                                          xlive.dll): our DLL gives it its own folder
Normal case: hashes of Documents\\CAPCOM\\LOST PLANET 2 (+ LP1's AppData save) before; start_copy.ps1 (saveguard
ensure); title -> profile loaded -> warp to LP2 1-02 (LP2 saves at a chapter start) -> stop; then the player's files
must be byte-identical, and the copy's own folder (lpc-docs) must hold the save + config.ini the game used.
--dll-guard: LPCNet.ini's SaveRoot / ProfileName taken out (file put back after), start_copy with
LPC_SAVEGUARD_SELFTEST=1 (saveguard.py then leaves the copy as it is); LPC.log must say "savebak: test copy: its own
save ..." and the profile must load, and the player's files must be unchanged. With [Dev] SaveGuardSelfTest=1 in
the copy's LPC.ini the DLL also logs its copy / player's-game decision for sample folders. Exit 0 PASS, 1 FAIL, 2 usage / not claimed.
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(WORK, "door"))
import saveguard  # noqa: E402
import pool  # noqa: E402
import door  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "saveguard")


def say(s):
    print("[%s] %s" % (time.strftime("%H:%M:%S"), s), flush=True)


def start(copy, env=None):
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        os.path.join(HERE, "start_copy.ps1"), "-Copy", copy, "-Guard"],
                       capture_output=True, text=True, env=env)
    for l in r.stdout.splitlines():
        if "saveguard" in l or "refused" in l or "slot" in l:
            say("start_copy: " + l.strip())
    say("start_copy exit %d" % r.returncode)
    return r.returncode


def stop(copy):
    subprocess.run([sys.executable, os.path.join(HERE, "warm.py"), "stop", copy], capture_output=True, text=True)


def log_text(copy):
    try:
        return open(os.path.join(saveguard.GAME, copy, "LPC.log"), encoding="utf-8", errors="replace").read()
    except OSError:
        return ""


def wait(pred, secs, step=2.0):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return None


def d(copy, *args, timeout=10):
    try:
        return door.call(*args, instance=copy, agent=AGENT, timeout=timeout)
    except ConnectionError as e:
        return {"ok": False, "error": str(e)}


def own_files(copy):
    _, _, saves = saveguard.copy_dirs(copy)
    out = {}
    for dp, _, fs in os.walk(saves):
        for f in fs:
            p = os.path.join(dp, f)
            out[os.path.relpath(p, saves)] = os.path.getmtime(p)
    return out


def normal(copy):
    before = saveguard.snapshot()
    say("the player's saves: %d file(s) hashed" % len(before))
    why = saveguard.ensure(copy, say=say)
    if why:
        say("FAIL: saveguard ensure: " + why)
        return 1
    own0 = own_files(copy)
    t_start = time.time()
    if start(copy) != 0:
        say("FAIL: the copy didn't start")
        return 1
    ok = True
    try:
        if not wait(lambda: d(copy, "status").get("ok"), 180):
            say("FAIL: no door")
            return 1
        if not wait(lambda: "warp: profile loaded" in log_text(copy), 180):
            say("note: no 'warp: profile loaded' line within 180 s")
        r = d(copy, "warp", "lp2", "1", "2")
        say("warp lp2 1 2: %s" % (r.get("ok") and "asked" or r.get("error")))
        done = wait(lambda: (lambda s: s if s.get("state") in ("done", "failed", "idle") and s.get("ok") else None)(
            d(copy, "warp", "status")), 240, 3)
        say("warp: %s" % ((done or {}).get("state") or "no answer in 240 s"))
        time.sleep(25)   # LP2 writes its save at the chapter start
    finally:
        stop(copy)
        time.sleep(3)
    after = saveguard.snapshot()
    diff = saveguard.diff(before, after)
    if diff:
        ok = False
        say("FAIL: the player's own files changed:")
        for k, b, n in diff:
            say("  %s: %s -> %s" % (k, (b or "absent")[:12], (n or "deleted")[:12]))
    else:
        say("PASS: the player's own save and settings are byte-identical (%d file(s))" % len(after))
    own1 = own_files(copy)
    wrote = sorted(k for k, m in own1.items() if own0.get(k) != m and m >= t_start - 1)
    say("the copy's own folder: %d file(s); written during the run: %s" % (len(own1), ", ".join(wrote) or "none"))
    xl = ""
    try:
        xl = open(os.path.join(saveguard.GAME, copy, "xlive.log"), encoding="utf-8", errors="replace").read()
    except OSError:
        pass
    redirected = "SaveRoot: the game's Documents folder is" in xl
    say("xlive.log: %s" % ("SHGetFolderPathA redirected to the copy's folder" if redirected else "NO redirect line"))
    if not redirected:
        ok = False
    return 0 if ok else 1


def dll_guard(copy):
    """A copy that was never set up (no SaveRoot / ProfileName, whatever xlive.dll it has: the train's first run after
    the merge): our DLL must give it its own save folder by itself, and say so in LPC.log."""
    before = saveguard.snapshot()
    g = os.path.join(saveguard.GAME, copy)
    net = os.path.join(g, "LPCNet.ini")
    raw = open(net, "rb").read()
    ok = True
    try:
        for k in ("SaveRoot", "ProfileName"):
            if saveguard.ini_get(net, "Net", k):
                saveguard.ini_set(net, "Net", k, "")
        say("LPCNet.ini SaveRoot / ProfileName taken out for this test; xlive.dll: %s" % (
            saveguard.xlive_features(os.path.join(g, "xlive.dll")) or "older, no feature tag"))
        old = log_text(copy)
        def new_text():   # LPC.log starts afresh with every game start: then all of it is new
            t = log_text(copy)
            return t[len(old):] if old and t.startswith(old[:200]) and len(t) >= len(old) else t
        env = dict(os.environ, LPC_SAVEGUARD_SELFTEST="1")
        if start(copy, env) != 0:
            say("FAIL: the copy didn't start")
            return 1
        line = wait(lambda: next((l for l in new_text().splitlines() if "savebak: test copy" in l
                                  or "refuses to start" in l), None), 120)
        prof = wait(lambda: next((l for l in new_text().splitlines() if "warp: profile loaded" in l), None), 180)
        for l in new_text().splitlines():
            if "savebak: selftest" in l:
                say("  " + l.split("] ", 1)[-1])
        say("LPC.log: %s" % (line.split("] ", 1)[-1] if line else "no savebak line"))
        say("profile: %s" % (prof.split("] ", 1)[-1] if prof else "not loaded in 180 s"))
        if not (line and "its own save" in line and prof):
            ok = False
    finally:
        stop(copy)
        time.sleep(3)
        tmp = net + ".saveguard-tmp"
        with open(tmp, "wb") as f:
            f.write(raw)
        os.replace(tmp, net)
        say("LPCNet.ini put back")
    diff = saveguard.diff(before, saveguard.snapshot())
    if diff:
        ok = False
        say("FAIL: the player's own files changed: %s" % ", ".join(k for k, _, _ in diff))
    else:
        say("the player's own save and settings are byte-identical")
    say("%s: a copy that was never set up %s" % ("PASS" if ok else "FAIL",
                                                 "still gets its own save folder (our DLL)" if ok else "was NOT isolated"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy")
    ap.add_argument("--name", required=True)
    ap.add_argument("--dll-guard", action="store_true")
    a = ap.parse_args()
    cl = pool.read_claim(a.copy) or ""
    if a.name.lower() not in cl.lower():
        say("refused: game\\%s is not claimed by %s" % (a.copy, a.name))
        return 2
    if pool.running().get(a.copy):
        say("refused: game\\%s is running" % a.copy)
        return 2
    return dll_guard(a.copy) if a.dll_guard else normal(a.copy)


if __name__ == "__main__":
    sys.exit(main())
