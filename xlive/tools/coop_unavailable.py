"""Solo play never depends on Steam; co-op says in one sentence why it can't work (XliveSetup, 2026-12-24).

    python work\\xlive\\tools\\coop_unavailable.py <copy> --name <You> [--cases dummy,nosteam,noapi] [--json out.json]

One start of a claimed copy per case (start_copy.ps1), never touching Steam itself:
    dummy    LPCNet.ini Backend=Dummy (Chris's setting today)                -> "Co-op is switched off on this PC ..."
    nosteam  Backend=Steam + SteamSimulate=nosteam (as with Steam closed / signed out; steam_api.dll is never
             loaded, Steam never contacted)                                 -> "... Steam isn't running ..."
    noapi    Backend=Steam with the copy's steam_api.dll link taken away (put back after; game\\LP2's untouched)
                                                                            -> "... steam_api.dll is missing ..."
Measured per case: seconds from the first LPC.log line to "warp: profile loaded" (title, save read), xlive's status
line, a solo warp to LP2 1-02 (must arrive), quit back to the title (our Start menu, ui.action 4), then door "coop host"
(Campaign -> System Link -> Create Game) and the one-sentence notice in LPC.log ("net: aCampaignList/Lobby: ..." or,
when LP2 answers Create Game with its own alert box, "net: aCampaign (LP2 alert 0x28): ..."). LPCNet.ini is put back after every case.
Exit 0 when every case passes.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(WORK, "gamecopy"))
sys.path.insert(0, os.path.join(WORK, "door"))
import saveguard  # noqa: E402
import pool  # noqa: E402
import door  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "coopunavail")
CASES = {
    "dummy": ({"Backend": "Dummy", "SteamSimulate": ""}, False, "switched off"),
    "nosteam": ({"Backend": "Steam", "SteamSimulate": "nosteam"}, False, "Steam isn't running"),
    "noapi": ({"Backend": "Steam", "SteamSimulate": ""}, True, "steam_api.dll is missing"),
}


def say(s):
    print("[%s] %s" % (time.strftime("%H:%M:%S"), s), flush=True)


def d(copy, *args, timeout=10):
    try:
        return door.call(*args, instance=copy, agent=AGENT, timeout=timeout)
    except ConnectionError as e:
        return {"ok": False, "error": str(e)}


def wait(pred, secs, step=2.0):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return None


def mark(path):
    """Where a log stands now: (size, its first bytes)."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return (0, b"")
    return (len(data), data[:256])


def tail(path, m):
    """What the log got since mark m. LPC.log starts afresh with every game start: then all of it is new."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return ""
    off, head = m
    same = off and len(data) >= off and data[:len(head)] == head
    return (data[off:] if same else data).decode("utf-8", "replace")


def size(path):
    try:
        return os.path.getsize(path)
    except OSError:
        return 0


def ts(line):
    m = re.match(r"^\[(\d\d):(\d\d):(\d\d)\.(\d+)\]", line or "")
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3)) + float("0." + m.group(4)) if m else None


def run_case(copy, name):
    keys, drop_api, want = CASES[name]
    g = os.path.join(saveguard.GAME, copy)
    net, api = os.path.join(g, "LPCNet.ini"), os.path.join(g, "steam_api.dll")
    api_src = os.path.join(saveguard.GAME, "LP2", "steam_api.dll")
    raw = open(net, "rb").read()
    res = {"case": name, "pass": False}
    lpc_log, xl_log = os.path.join(g, "LPC.log"), os.path.join(g, "xlive.log")
    try:
        for k, v in keys.items():
            saveguard.ini_set(net, "Net", k, v)
        if drop_api and os.path.exists(api):
            os.remove(api)      # only the copy's own name for the file; game\LP2's stays
            say("%s: the copy's steam_api.dll link removed for this case" % name)
        o1, o2 = mark(lpc_log), mark(xl_log)
        t0 = time.time()
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                            os.path.join(WORK, "gamecopy", "start_copy.ps1"), "-Copy", copy, "-Guard"],
                           capture_output=True, text=True)
        if r.returncode != 0:
            res["error"] = "start_copy exit %d: %s" % (r.returncode, (r.stdout.strip().splitlines() or ["?"])[-1])
            say("%s: %s" % (name, res["error"]))
            return res
        if not wait(lambda: d(copy, "status").get("ok"), 180):
            res["error"] = "no door"
            return res
        prof = wait(lambda: next((l for l in tail(lpc_log, o1).splitlines() if "warp: profile loaded" in l), None), 180)
        first = next((l for l in tail(lpc_log, o1).splitlines() if ts(l) is not None), "")
        res["boot_s"] = round(ts(prof) - ts(first), 1) if prof and first else None
        res["profile"] = prof.split("] ", 1)[-1] if prof else None
        res["xlive"] = [l.split("] ", 1)[-1] for l in tail(xl_log, o2).splitlines() if "net status:" in l or "steam:" in l][-3:]
        # solo first: a chapter start from the title
        w = d(copy, "warp", "lp2", "1", "2")
        arrived = wait(lambda: (lambda s: s if s.get("state") in ("done", "failed") else None)(d(copy, "warp", "status")), 180, 3)
        res["solo_warp"] = (arrived or {}).get("text") or (arrived or {}).get("state") or w.get("error")
        # back to the title through our pause menu (QUIT, then LP2's own yes), as a player would
        time.sleep(3)
        d(copy, "write", "ui.pause", "1")
        time.sleep(1)
        d(copy, "write", "ui.action", "4")    # our Start menu: quit to the main menu (no confirm)
        for _ in range(20):
            time.sleep(2)
            if d(copy, "read", "ui.alert").get("value"):
                d(copy, "write", "ui.alert", "1")
            if d(copy, "read", "scene").get("scene") in ("aTitle", "aMainMenu"):
                break
        res["back_to_title"] = d(copy, "read", "scene").get("scene")
        time.sleep(3)
        # then co-op, from the title: the door presses Campaign -> System Link -> Create Game like a player
        h = d(copy, "coop", "host", timeout=20)
        res["coop_host"] = h.get("ok") and "asked" or h.get("error")
        note = wait(lambda: next((l.split("] ", 1)[-1] for l in tail(lpc_log, o1).splitlines()
                                  if re.search(r"net: aCampaign(Lobby|List)?( \(LP2 alert 0x[0-9A-F]+\))?: ", l)), None), 150, 3)
        res["notice"] = note
        d(copy, "coop", "cancel")
        res["pass"] = bool(prof) and bool(arrived and arrived.get("state") == "done") and bool(note and want in note)
        res["seconds"] = round(time.time() - t0)
        say("%s: boot %s s, solo warp: %s, notice: %s -> %s" % (name, res["boot_s"], res["solo_warp"], note,
                                                               "PASS" if res["pass"] else "FAIL"))
    finally:
        subprocess.run([sys.executable, os.path.join(WORK, "gamecopy", "warm.py"), "stop", copy],
                       capture_output=True, text=True)
        time.sleep(3)
        with open(net + ".cu-tmp", "wb") as f:
            f.write(raw)
        os.replace(net + ".cu-tmp", net)
        if drop_api and not os.path.exists(api) and os.path.exists(api_src):
            os.link(api_src, api)   # back as the hard link it was
            say("%s: steam_api.dll link put back" % name)
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy")
    ap.add_argument("--name", required=True)
    ap.add_argument("--cases", default="dummy,nosteam,noapi")
    ap.add_argument("--json")
    a = ap.parse_args()
    if a.name.lower() not in (pool.read_claim(a.copy) or "").lower():
        say("refused: game\\%s is not claimed by %s" % (a.copy, a.name))
        return 2
    out = []
    for c in a.cases.split(","):
        if pool.running().get(a.copy):
            say("refused: game\\%s is running" % a.copy)
            return 2
        out.append(run_case(a.copy, c.strip()))
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    ok = all(r.get("pass") for r in out)
    say("%s: %s" % ("PASS" if ok else "FAIL", ", ".join("%s %s" % (r["case"], "ok" if r.get("pass") else "FAIL") for r in out)))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
