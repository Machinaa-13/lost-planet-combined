"""Two hidden game copies host and join each other over System Link, nobody pressing keys (coopdoor, 2026-12-23).

    python work\\xlive\\tools\\coop_pair.py up   --host LP2x --guest LP2y --name <Claimant> [--lp1 111] [--players 2]
    python work\\xlive\\tools\\coop_pair.py status --host LP2x --guest LP2y
    python work\\xlive\\tools\\coop_pair.py down --host LP2x --guest LP2y --name <Claimant>   (stop both, LPCNet.ini back)

up:
  1. both copies must be claimed by <Claimant> (pool.py claim) and not running
  2. each copy's LPCNet.ini gets Backend=Local (our xlive's one-PC network: shared memory + 127.0.0.1, nothing over
     Steam), MultiInstance=1, its own LocalSlot (kept; the player names are "<user> #<slot+1>"), and its own save:
     Dummy=0 + ProfileName=CoopHost / CoopGuest (our xlive's built-in profile layer; LP2 keeps the save in
     Documents\\CAPCOM\\LOST PLANET 2\\<ProfileName>\\, a new folder; Player1 is never touched). The old file is kept as
     LPCNet.ini.coop-bak; every write is a new file (temp + replace), never in place.
  3. starts both with start_copy.ps1 -Guard (no -Warp: the menus are the point), waits for each door, then
     door "coop host [lp1 <stage>]" / "coop join [lp1 <stage>]" (dll src\\dev\\coop.cpp)
  4. polls both "coop status" until both are in the mission, then checks the same area, the same LP1 stage and the
     member count on both, and prints "both in the same mission: ..." (exit 0) or what failed (exit 1)
  The copies keep running (tests use them through the door); "down" stops them and restores LPCNet.ini.
"""
import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
WORK = os.path.join(ROOT, "work")
GAME = os.path.join(ROOT, "game")
sys.path.insert(0, os.path.join(WORK, "door"))
import door  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "coop_pair")


def say(s):
    print(f"[{time.strftime('%H:%M:%S')}] {s}", flush=True)


def ini_read(path):
    with open(path, "r", encoding="utf-8-sig", errors="replace", newline="") as f:
        return f.read()


def ini_set(text, section, key, value):
    """Set [section] key=value in INI text (CRLF kept), adding the key / section when missing."""
    nl = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()
    out, in_sec, done, seen = [], False, False, False
    for ln in lines:
        s = ln.strip()
        if s.startswith("[") and s.endswith("]"):
            if in_sec and not done:
                out.append(f"{key}={value}")
                done = True
            in_sec = s[1:-1].strip().lower() == section.lower()
            seen = seen or in_sec
        elif in_sec and "=" in s and s.split("=", 1)[0].strip().lower() == key.lower():
            if not done:
                out.append(f"{key}={value}")
                done = True
            continue
        out.append(ln)
    if not done:
        if not seen:
            out.append(f"[{section}]")
        out.append(f"{key}={value}")
    return nl.join(out) + nl


def ini_get(text, section, key):
    in_sec = False
    for ln in text.splitlines():
        s = ln.strip()
        if s.startswith("[") and s.endswith("]"):
            in_sec = s[1:-1].strip().lower() == section.lower()
        elif in_sec and "=" in s and s.split("=", 1)[0].strip().lower() == key.lower():
            return s.split("=", 1)[1].strip()
    return None


def write_new(path, text):
    """A new file (temp + replace): never writes through a hard link."""
    tmp = path + ".coop-tmp"
    with open(tmp, "w", encoding="ascii", newline="") as f:
        f.write(text)
    os.replace(tmp, path)


def claimed_by(copy, name):
    p = os.path.join(GAME, copy, "CLAIM.txt")
    try:
        return open(p, encoding="utf-8", errors="replace").read().split()[0] == name
    except (OSError, IndexError):
        return False


def running(copy):
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          f"Get-Process LP2DX11 -EA 0 | ? {{ $_.Path -like '*\\game\\{copy}\\*' }} | % Id"],
                         capture_output=True, text=True).stdout.split()
    return [int(x) for x in out if x.isdigit()]


def other_local_copies(skip):
    """Running copies (not ours) whose LPCNet.ini says Backend=Local: they would hear our System Link broadcasts."""
    found = []
    for c in sorted(os.listdir(GAME)):
        if c in skip or not c.startswith("LP2"):
            continue
        p = os.path.join(GAME, c, "LPCNet.ini")
        if os.path.isfile(p) and (ini_get(ini_read(p), "Net", "Backend") or "").lower() == "local" and running(c):
            found.append(c)
    return found


def configure(copy, profile):
    p = os.path.join(GAME, copy, "LPCNet.ini")
    bak = p + ".coop-bak"
    text = ini_read(p)
    if not os.path.exists(bak):
        write_new(bak, text)
    for k, v in (("Backend", "Local"), ("MultiInstance", "1"), ("Dummy", "0"), ("ProfileName", profile)):
        text = ini_set(text, "Net", k, v)
    write_new(p, text)
    say(f"{copy}: LPCNet.ini Backend=Local, MultiInstance=1, LocalSlot={ini_get(text, 'Net', 'LocalSlot')}, "
        f"Dummy=0, ProfileName={profile} (old file: LPCNet.ini.coop-bak)")


def restore(copy):
    p = os.path.join(GAME, copy, "LPCNet.ini")
    bak = p + ".coop-bak"
    if os.path.exists(bak):
        write_new(p, ini_read(bak))
        os.remove(bak)
        say(f"{copy}: LPCNet.ini restored")


def start(copy):
    say(f"{copy}: start_copy.ps1 -Guard")
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        os.path.join(WORK, "gamecopy", "start_copy.ps1"), "-Copy", copy, "-Guard"],
                       capture_output=True, text=True)
    last = (r.stdout.strip().splitlines() or ["?"])[-1]
    say(f"{copy}: {last} (exit {r.returncode})")
    return r.returncode == 0


def wait_door(copy, timeout=90):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            a = door.call("coop", "status", instance=copy, agent=AGENT, timeout=5)
            if a.get("ok"):
                return a
            say(f"{copy}: {a.get('error')}")
            return None
        except ConnectionError:
            time.sleep(1)
    return None


def status(copy):
    try:
        return door.call("coop", "status", instance=copy, agent=AGENT, timeout=5)
    except ConnectionError as e:
        return {"ok": False, "error": str(e)}


def same_mission(h, g, players):
    """Both in a level, same area, same LP1 stage, the session's member count on both."""
    if not (h.get("in_mission") and g.get("in_mission")):
        return False, "not both in the mission yet"
    if h.get("area") != g.get("area"):
        return False, f"different areas: host {h.get('area')}, guest {g.get('area')}"
    if h.get("lp1") != g.get("lp1"):
        return False, f"different LP1 stages: host {h.get('lp1')}, guest {g.get('lp1')}"
    if h.get("members", 0) < players or g.get("members", 0) < players:
        return False, f"members host {h.get('members')}, guest {g.get('members')} (want {players})"
    return True, f"{h.get('area')}" + (f" (LP1 s{h.get('lp1')})" if h.get("lp1") else "") + f", {h.get('members')} players"


def up(a):
    for c in (a.host, a.guest):
        if not claimed_by(c, a.name):
            sys.exit(f"{c} is not claimed by {a.name} (pool.py claim {a.name})")
        if running(c):
            sys.exit(f"{c} is already running")
    others = other_local_copies({a.host, a.guest})
    if others:
        say(f"WARNING: running copies with Backend=Local (they hear our broadcasts): {', '.join(others)}")
    configure(a.host, "CoopHost")
    configure(a.guest, "CoopGuest")
    lp1 = ["lp1", str(a.lp1)] if a.lp1 else []
    if not start(a.host) or not wait_door(a.host):
        sys.exit(f"{a.host}: no door")
    ans = door.call("coop", "host", *lp1, "players", str(a.players), instance=a.host, agent=AGENT)
    say(f"{a.host}: coop host -> {ans.get('ok')} {ans.get('error', '')}")
    if not start(a.guest) or not wait_door(a.guest):
        sys.exit(f"{a.guest}: no door")
    ans = door.call("coop", "join", *lp1, instance=a.guest, agent=AGENT)
    say(f"{a.guest}: coop join -> {ans.get('ok')} {ans.get('error', '')}")
    t0, last = time.time(), None
    while time.time() - t0 < a.timeout:
        h, g = status(a.host), status(a.guest)
        line = (f"host {h.get('phase')}: {h.get('text')} [{h.get('scene')}, {h.get('members')}]  |  "
                f"guest {g.get('phase')}: {g.get('text')} [{g.get('scene')}, {g.get('members')}]")
        if line != last:
            say(line)
            last = line
        if h.get("phase") == "failed" or g.get("phase") == "failed" or not h.get("ok") or not g.get("ok"):
            say(f"FAILED: host {h.get('error')} | guest {g.get('error')}")
            return 1
        ok, why = same_mission(h, g, a.players)
        if ok:
            time.sleep(3)   # still together a moment later?
            h, g = status(a.host), status(a.guest)
            ok, why = same_mission(h, g, a.players)
            if ok:
                say(f"both in the same mission: {why} ({time.time() - t0:.0f} s)")
                print(json.dumps({"ok": True, "host": h, "guest": g}))
                return 0
        time.sleep(1)
    say(f"FAILED: timed out after {a.timeout} s")
    return 1


def down(a):
    for c in (a.host, a.guest):
        if running(c):
            subprocess.run([sys.executable, os.path.join(WORK, "gamecopy", "warm.py"), "stop", c])
        if not claimed_by(c, a.name):
            say(f"{c}: not claimed by {a.name}: LPCNet.ini left as it is")
            continue
        restore(c)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["up", "status", "down"])
    ap.add_argument("--host", required=True)
    ap.add_argument("--guest", required=True)
    ap.add_argument("--name", default="")
    ap.add_argument("--lp1", type=int, default=0, help="LP1 stage for both (e.g. 111); default: LP2's own first area")
    ap.add_argument("--players", type=int, default=2)
    ap.add_argument("--timeout", type=int, default=240)
    a = ap.parse_args()
    if a.what == "up":
        if not a.name:
            sys.exit("--name <Claimant> needed")
        sys.exit(up(a))
    if a.what == "down":
        if not a.name:
            sys.exit("--name <Claimant> needed")
        down(a)
        return
    for c in (a.host, a.guest):
        print(c, json.dumps(status(c)))


if __name__ == "__main__":
    main()
