r"""relaunch_stage_tables (Hive7, 2026-12-22): quit in an LP1 stage, start the game again, continue: the same look.

    python work\scenarios\relaunch_stage_tables.py --copy LP2w [--stages s111,s104,s223] [--shots DIR] [--json out.json]

Not a suite scenario: it starts and ends the copy itself, so it lives next to run.py (as copy_fatal_silent.py).
For each stage, the player's path twice: start the copy with no LP1 tables saved, title, CAMPAIGN with that stage as the
last one, START, in the stage; end the game; start it again (LPC.ini now names the stage's tables), CAMPAIGN, START.
Checks: the redirect set of the relaunch has as many keys as the one the first session switched to (LPC.log), a stage
with its own lpc\boss\redirect_<stage>.txt gets it in both sessions, and s111's egg looks the same in both pictures
(mean RGB; before the fix 104 / 43 / 6 at first, 61 / 19 / 6 after the relaunch). The nests are in the pictures only:
their glow pulses.
The game is ended with taskkill (LP2 has no clean quit from outside); LPC.ini's line is written when the stage loads.
LPC.ini is put back at the end. Refuses game\LP2 and a copy that runs. Every start waits for a slot (start_copy.ps1)."""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import copy_fatal_silent as C   # noqa: E402  Run: start_copy.ps1, ini edits, log lines

door, say = C.door, C.say
AGENT = "relaunch"
EGG = (0.325, 0.56, 0.40, 0.70)   # the front egg in the "eggs" view, as parts of the picture
VIEWS = {"nests": (3000, 300, -19500, -1000, 0, -23000), "eggs": (1097, 1782, -32320, -364, 1652, -31556)}


def call(r, *a, **k):
    return door.call(*a, instance=r.copy, agent=AGENT, **k)


def rd(r, f):
    try:
        return call(r, "read", f).get("value")
    except (ConnectionError, OSError):
        return None


def session(r, stage, first):
    """start -> title -> CAMPAIGN -> START -> in the stage. Returns what LPC.log says about the tables."""
    proc = start(r)
    t0 = time.time()
    while rd(r, "menu.screen") is None or (call(r, "status").get("scene") != "aTitle"):
        if time.time() - t0 > 120 or not proc.alive():
            raise RuntimeError("no title")
        time.sleep(0.5)
    time.sleep(3.0)
    call(r, "write", "menu.screen", "1")
    time.sleep(1.5)
    for _ in range(8):      # down to START (row 5)
        if rd(r, "menu.sel") == 5:
            break
        call(r, "write", "menu.nav", "2")
        time.sleep(0.4)
    r.check(stage, "%s: START is picked" % first, rd(r, "menu.sel") == 5)
    call(r, "write", "menu.nav", "16")
    t0 = time.time()
    while not r.log_lines(r"stats: chapter lp1 %s \(entered\)" % stage):
        if time.time() - t0 > 120 or not proc.alive():
            raise RuntimeError("%s not entered" % stage)
        time.sleep(0.5)
    time.sleep(6.0)
    keys = r.log_lines(r"tables (switched at runtime to|at launch) '[^']*%s" % stage)
    m = re.search(r"\((\d+) keys\)", keys[-1]) if keys else None
    return proc, dict(keys=int(m.group(1)) if m else None, switched=bool(r.log_lines(r"switched at runtime to '[^']*" + stage)),
                      own=bool(r.log_lines(r"stage extra table lpc\\boss\\redirect_%s" % stage)),
                      started=r.log_lines(r"ui: start .*%s" % stage)[-1:])


def start(r):
    """start_copy.ps1 -Guard, waiting for a slot as long as it takes (at most 20 min); its game's pid"""
    if C.pids_of(r.exe):
        raise RuntimeError("game\\%s already runs" % r.copy)
    x = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        os.path.join(C.WORK, "gamecopy", "start_copy.ps1"), "-Copy", r.copy, "-GuardSeconds", "12", "-Guard"],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=1200)
    m = re.search(r"started pid (\d+)", x.stdout)
    if not m:
        raise RuntimeError("start_copy.ps1 didn't start the copy: " + x.stdout[-400:])
    return C.Proc(int(m.group(1)))


def egg(path):
    from PIL import Image, ImageStat
    im = Image.open(path).convert("RGB")
    w, h = im.size
    return [round(v, 1) for v in ImageStat.Stat(im.crop((int(EGG[0] * w), int(EGG[1] * h), int(EGG[2] * w), int(EGG[3] * h)))).mean]


def shots(r, out, name):
    os.makedirs(out, exist_ok=True)
    call(r, "cheat", "god", "on"); call(r, "cheat", "notarget", "on")
    call(r, "write", "shot.hideHud", "1"); call(r, "write", "shot.hideParty", "1")
    call(r, "freecam", "on")
    for v, pose in VIEWS.items():
        call(r, "freecam", "pose", *[str(x) for x in pose], "50")
        time.sleep(3.0)
        a = call(r, "shot")
        if not a.get("ok"):
            say("  shot %s failed: %s" % (v, a)); continue
        for _ in range(40):
            time.sleep(0.5)
            if os.path.exists(a["file"]) and os.path.getsize(a["file"]) > 0:
                break
        time.sleep(1.0)
        dst = os.path.join(out, "%s_%s%s" % (v, name, os.path.splitext(a["file"])[1]))
        shutil.move(a["file"], dst); say("  " + dst)
    call(r, "freecam", "off")
    return egg(os.path.join(out, "eggs_%s.png" % name))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--copy", required=True)
    ap.add_argument("--stages", default="s111,s104,s223")
    ap.add_argument("--shots", default=os.path.join(C.WORK, "scratch", "relaunch"), help="folder for the s111 pictures")
    ap.add_argument("--json")
    a = ap.parse_args()
    if not re.match(r"^LP2[b-z]$", a.copy):
        raise SystemExit("a pool copy, please (never game\\LP2)")
    r = C.Run(a.copy)
    r.results = getattr(r, "results", [])
    if C.pids_of(r.exe):
        raise SystemExit("game\\%s already runs" % a.copy)
    keep = open(r.ini, "rb").read()
    data = {}
    try:
        for st in a.stages.split(","):
            r.ini_set("LP1Test", "Redirect", "")
            r.ini_set("UI", "LastGame", "1")
            r.ini_set("UI", "LastStage", "x (%s)" % st)
            two = []
            for n in ("first", "relaunch"):
                proc = None
                try:
                    proc, d = session(r, st, n)
                    two.append(d); say("  %s %s: %s" % (st, n, d))
                    if st == "s111":
                        d["egg"] = shots(r, a.shots, n); say("  egg %s: %s" % (n, d["egg"]))
                finally:
                    for pid in C.pids_of(r.exe):   # only this copy's own game, started above
                        r.kill(proc or C.Proc(pid))
                    time.sleep(3.0)
                if n == "first":
                    r.check(st, "the stage's tables are saved for the next launch", st in (r.ini_get("LP1Test", "Redirect") or ""))
            f, g = two
            data[st] = two
            own = os.path.exists(os.path.join(r.g, "nativePC", "lpc", "boss", "redirect_%s.txt" % st))
            r.check(st, "the relaunch has the same redirects", f["keys"] is not None and f["keys"] == g["keys"],
                    first=f["keys"], relaunch=g["keys"])
            r.check(st, "the stage's own table is loaded in both sessions" if own else "no own table for this stage",
                    f["own"] == own and g["own"] == own, first=f["own"], relaunch=g["own"])
            if st == "s111":
                e1, e2 = f["egg"], g["egg"]
                r.check(st, "the egg looks the same after the relaunch (red within 15 %)",
                        abs(e2[0] - e1[0]) < 0.15 * e1[0], first=e1, relaunch=e2)
    finally:
        open(r.ini, "wb").write(keep)
    bad = [x for x in r.results if not x["ok"]]
    if a.json:
        json.dump(dict(copy=a.copy, data=data, checks=r.results), open(a.json, "w"), indent=1)
    say("%s: %d checks, %d failed" % ("PASS" if not bad else "FAIL", len(r.results), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
