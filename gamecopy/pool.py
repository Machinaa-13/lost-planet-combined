"""Game copy pool (Pipeline, 2026-11-29): pick a free test copy, claim it, give it back.

    python work\\gamecopy\\pool.py claim <YourName> [--why "what for"] [--prefer LP2k] [--json]
        -> prints the copy's name (e.g. LP2k) as the LAST line of stdout; CLAIM.txt written in it
    python work\\gamecopy\\pool.py release <copy> [--name <YourName>] [--force]
    python work\\gamecopy\\pool.py list [--json]

A copy is free when: game\\<copy>\\LP2DX11.exe exists, no LP2DX11.exe runs from it, it has no CLAIM.txt, and it is not
reserved. Reserved (never handed out): LP2 (Chris's game), LP2p (merge train smoke copy), LP2q (the lead's install
smoke + second train shard), LP2z (the lead's: Flawed Oberron's xlive test). The least recently used free copy is taken
(oldest LPC.log), so a copy someone just closed without claiming is picked last.

The claim is made with an exclusive create (two teammates claiming at the same moment can't get the same copy), then
the process list is checked once more (someone who started it without a claim: the claim is taken back, next copy).
CLAIM.txt format (as the brief asks): "<Name> <yyyy-mm-dd HH:MM> (<why>) [pool.py]". install_build.ps1 then wants
-Claimant <Name>. release refuses a copy that is still running (close your game first) or a claim with another
name (unless --force). Exit codes: 0 ok, 1 nothing free / refused, 2 usage.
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
TAG = "[pool.py]"


def running():
    """{copy name: [pids]} of every LP2DX11.exe running from game\\<copy> (one process listing)."""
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
        return c
    return None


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


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    c = sub.add_parser("claim")
    c.add_argument("name")
    c.add_argument("--why", default="")
    c.add_argument("--prefer")
    c.add_argument("--json", action="store_true")
    r = sub.add_parser("release")
    r.add_argument("copy")
    r.add_argument("--name")
    r.add_argument("--force", action="store_true")
    l = sub.add_parser("list")
    l.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "claim":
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
        print(json.dumps({"copy": got}) if a.json else got)
        return 0
    if a.cmd == "release":
        ok, msg = release(a.copy, a.name, a.force)
        print(msg)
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
        return 0
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
