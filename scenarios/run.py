"""Scenario runner (Probe, 2026-11-06).

    python work\\scenarios\\run.py <scenario.py | folder> --copy LP2y [--only name,...] [--tags t] [--keep] [--json out]

- The copy: if its door is open, the runner uses the running game (and leaves it running). Otherwise it starts it the
  safe way, work\\gamecopy\\start_copy.ps1 -Copy <copy> -Warp "direct 1 8" -Guard (never Chris's game\\LP2, never a copy
  that already runs, no focus), waits for gameplay, and quits it at the end unless --keep (pid checked first).
- Each scenario: NAME, optional NEEDS ("dev", "lp1 104", ...; the runner warps there first), XFAIL (known failure),
  TAGS, and run(s) (work\\scenarios\\lib.py). Results: PASS / FAIL / XFAIL / XPASS / ERROR per scenario, with its
  checks and numbers; one JSON file (default work\\scratch\\scenarios\\run-<copy>-<time>.json).
- Exit code: 0 when nothing FAILed or ERRORed (XFAIL / XPASS are fine), 1 otherwise, 2 when the copy couldn't start.
- Stops cleanly between scenarios when work\\STOP exists.
- Before each scenario the runner resets god off, notarget off, party on (only what differs; logged as "reset: ...",
  kept in the JSON as "reset"), so a scenario that leaves them on can't break the next one (Safety, 2026-11-26).
- It also logs where the scenario starts ("start: s223, mission 0, checkpoint h31, 13 = 0x...", from `mission status`;
  JSON "start") and what each LP1 warp of the scenario was (lib.py warp: "lp1 223: on s223 at checkpoint h31 -> mission
  start"; JSON "warps"). An LP1 warp to the stage you are on starts the mission fresh by default (lib.py, Runner
  2026-11-28): no scenario inherits the checkpoint an earlier one left; retry tests pass fresh=False.
- --only a,b,c runs them in that order (a name ending in "_" is a prefix: its files sorted, at its place).
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import datetime
import glob
import importlib.util
import json
import os
import re
import subprocess
import sys
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lib  # noqa: E402

door = lib.door
WORK, ROOT = lib.WORK, lib.ROOT
u32 = ctypes.windll.user32
k32 = ctypes.windll.kernel32


def say(s):
    print(s, flush=True)


# ---------------------------------------------------------------- the copy
def copy_pids(copy):
    exe = os.path.join(ROOT, "game", copy, "LP2DX11.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='LP2DX11.exe'\" | ForEach-Object { "
                          "\"$($_.ProcessId)|$($_.ExecutablePath)\" }"], capture_output=True, text=True).stdout
    return [int(l.split("|", 1)[0]) for l in out.splitlines() if "|" in l and l.split("|", 1)[1].strip().lower() == exe]


def alive(pid):
    h = k32.OpenProcess(0x1000, False, pid)
    if not h:
        return False
    code = wt.DWORD()
    k32.GetExitCodeProcess(h, ctypes.byref(code))
    k32.CloseHandle(h)
    return code.value == 259


def windows_of(pid):
    hs = []
    cb = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    def f(h, _):
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid:
            hs.append(h)
        return True
    u32.EnumWindows(cb(f), 0)
    return hs


def door_up(copy):
    try:
        return bool(door.call("ping", instance=copy, agent="scenario").get("ok"))
    except ConnectionError:
        return False


def exit_note(copy, pid):
    """': fatal <text>' when the copy's DLL ended it silently (crash.cpp writes crash\\last-fatal.txt in copies)"""
    try:
        with open(os.path.join(ROOT, "game", copy, "crash", "last-fatal.txt"), encoding="utf-8", errors="replace") as f:
            line = f.readline().strip()
    except OSError:
        return ""
    m = re.match(r"\S+ \S+ pid (\d+) code (\S+) (\w+): (.*)", line)
    return ": %s %s (exit code %s)" % (m.group(3), m.group(4), m.group(2)) if m and int(m.group(1)) == pid else ""


def start_copy(copy):
    """start_copy.ps1 (Gate): no focus, LPC.warp 'direct 1 8'. Returns pid or raises."""
    if copy.upper() == "LP2" or not re.match(r"^LP2[b-z]$", copy):
        raise RuntimeError("refused: %s is not a test copy (never Chris's game\\LP2)" % copy)
    if copy_pids(copy):
        raise RuntimeError("game\\%s already runs but its door is closed ([Dev] Door=1?)" % copy)
    w = os.path.join(ROOT, "game", copy, "LPC.warp")
    if os.path.exists(w):
        os.remove(w)  # a stale request at boot runs before init
    script = os.path.join(WORK, "gamecopy", "start_copy.ps1")
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Copy", copy,
                        "-Warp", "direct 1 8", "-WarpDelay", "10", "-GuardSeconds", "15", "-Guard"],
                       capture_output=True, text=True)
    out = r.stdout + r.stderr
    for l in out.splitlines():
        if l.strip():
            say("  start_copy: " + l.strip())
    m = re.search(r"started pid (\d+)", out)
    if not m:
        raise RuntimeError("start_copy.ps1 didn't start the copy (exit %d)" % r.returncode)
    pid = int(m.group(1))
    t0 = time.time()  # (start_copy.ps1 itself took ~15 s)
    while time.time() - t0 < 150:
        if not alive(pid):
            raise RuntimeError("the copy exited during start-up" + exit_note(copy, pid))
        try:
            s = door.call("status", instance=copy, agent="scenario")
            if (s.get("area") == "aArea_1_08" or s.get("scene") == "aArea_1_08") and \
                    door.call("read", "player", instance=copy, agent="scenario").get("available"):
                say("  in gameplay %.0f s after start_copy.ps1 returned (pid %d)" % (time.time() - t0, pid))
                return pid
        except ConnectionError:
            pass
        time.sleep(1)
    raise RuntimeError("not in gameplay 150 s after start")


def quit_copy(copy, pid):
    if not pid or not alive(pid):
        return "not running"
    if copy_pids(copy) != [pid]:
        return "pid check failed: not closing (copy pids %s, ours %s)" % (copy_pids(copy), pid)
    for msg, wp in ((0x0010, 0), (0x0112, 0xF060)):  # WM_CLOSE, SC_CLOSE
        for h in windows_of(pid):
            u32.PostMessageW(h, msg, wp, 0)
        t = time.time()
        while time.time() - t < 10 and alive(pid):
            time.sleep(0.5)
        if not alive(pid):
            return "closed"
    subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
    return "taskkill /F (no clean quit from outside)"


# ---------------------------------------------------------------- scenarios
def load(path):
    spec = importlib.util.spec_from_file_location("scenario_" + os.path.splitext(os.path.basename(path))[0], path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    if not hasattr(m, "run"):
        raise RuntimeError("%s has no run(s)" % path)
    return m


def find(target):
    if os.path.isdir(target):
        return sorted(p for p in glob.glob(os.path.join(target, "*.py")) if not os.path.basename(p).startswith("_"))
    return [target]


def reset_state(copy, agent):
    """Safety 2026-11-26: every scenario starts with god off, notarget off, party on. Scenarios that turn these on
    without a cleanup (s223_doors, s223_ending, nest_counts...) used to leak them into the next one (god on made
    lp1_partners_rule.py's `mission die` read life > 0 in a train). Only what differs is written; one line per scenario.
    Never fails the run: a door that can't answer (no player yet) is logged and the scenario goes on."""
    done, notes = [], []

    def call(*a):
        return door.call(*a, instance=copy, agent=agent)
    try:
        for cheat in ("god", "notarget"):
            r = call("read", "cheat." + cheat)
            if not r.get("ok"):
                notes.append("cheat.%s unreadable (%s)" % (cheat, r.get("error")))
                continue
            if r.get("value"):
                w = call("cheat", cheat, "off")
                done.append("%s off%s" % (cheat, "" if w.get("ok") else " FAILED (%s)" % w.get("error")))
        r = call("party", "status")
        if not r.get("ok"):
            notes.append("party status unreadable (%s)" % r.get("error"))
        elif r.get("off"):
            w = call("party", "on")
            done.append("party on%s" % ("" if w.get("ok") else " FAILED (%s)" % w.get("error")))
    except ConnectionError as e:
        notes.append("door: %s" % e)
    say("    reset: %s%s" % ("set " + ", ".join(done) if done else "clean (god off, notarget off, party on)",
                             "; " + "; ".join(notes) if notes else ""))
    return {"changed": done, "notes": notes}


def start_state(copy, agent):
    """Runner 2026-11-28: where the scenario starts: the LP1 stage, mission, checkpoint and its flag word 13 (s223's
    13/23 = 0x100 is the 'past h31' bit that broke s223 scenarios after a late one). One line; never fails the run."""
    def call(*a):
        return door.call(*a, instance=copy, agent=agent)
    out = {}
    try:
        st = call("mission", "status")
        if st.get("ok", True) and not st.get("error"):
            cp = st.get("checkpoint") or {}
            out = {"stage": st.get("stage"), "mission": st.get("mission"),
                   "checkpoint": cp.get("from") if cp.get("valid") else None,
                   "checkpoint_stage": cp.get("stage") if cp.get("valid") else None,
                   "groups_spent": st.get("groups_spent") or []}
            if st.get("stage") not in (None, "", "(none)"):
                fl = call("mission", "flags")
                m = fl.get("mission") if fl.get("ok", True) else None
                if m and len(m) > 5:
                    out["flags13"] = m[5]
        else:
            out = {"error": st.get("error")}
        a = call("status")
        out["area"] = a.get("area") or a.get("scene")
    except ConnectionError as e:
        out["error"] = "door: %s" % e
    if out.get("stage") in (None, "", "(none)"):
        line = "no LP1 stage (area %s)" % out.get("area")
    else:
        line = "%s, mission %s, checkpoint %s%s%s" % (
            out.get("stage"), out.get("mission"), out.get("checkpoint") or "none",
            ", 13 = %s" % out["flags13"] if "flags13" in out else "",
            ", groups spent %s" % out["groups_spent"] if out.get("groups_spent") else "")
    if out.get("error"):
        line += " (%s)" % out["error"]
    say("    start: " + line)
    return out


def run_one(path, copy, agent):
    m = load(path)
    name = getattr(m, "NAME", os.path.basename(path))
    xfail = getattr(m, "XFAIL", None)
    say("- %s (%s)%s" % (name, os.path.basename(path), " [known: %s]" % xfail if xfail else ""))
    reset = reset_state(copy, agent)
    start = start_state(copy, agent)
    s = lib.S(copy, agent=agent, log=say)
    t0 = time.time()
    err = None
    try:
        needs = getattr(m, "NEEDS", None)
        if needs:
            s.warp(needs)
        m.run(s)
    except Exception as e:  # noqa: BLE001
        err = "%s: %s" % (type(e).__name__, e)
        say("    ERROR %s" % err)
        if not isinstance(e, lib.ScenarioError):
            say("    " + traceback.format_exc().strip().replace("\n", "\n    "))
    finally:
        try:
            s.finish()
        except Exception as e:  # noqa: BLE001
            say("    cleanup failed: %s" % e)
    failed = [c for c in s.checks if not c[1]]
    if err:
        verdict = "ERROR"
    elif not s.checks:
        verdict = "ERROR"
        err = "no checks recorded"
    elif failed:
        verdict = "XFAIL" if xfail else "FAIL"
    else:
        verdict = "XPASS" if xfail else "PASS"
    nums = " ".join("%s=%s%s" % (k, v[0], v[1]) for k, v in s.numbers.items())
    say("  %s %s (%.1f s) %s" % (verdict, name, time.time() - t0, nums))
    return {"scenario": os.path.basename(path), "name": name, "verdict": verdict, "error": err, "xfail": xfail,
            "seconds": round(time.time() - t0, 1), "reset": reset, "start": start, "warps": list(getattr(s, "warps", [])),
            "checks": [{"name": c[0], "ok": c[1], **{k: v for k, v in c[2].items()}} for c in s.checks],
            "numbers": {k: v[0] for k, v in s.numbers.items()}}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", help="a scenario .py or a folder of them (e.g. work\\scenarios\\suite)")
    ap.add_argument("--copy", required=False)
    ap.add_argument("--list", action="store_true", help="print the selected scenario files (JSON) and exit: no copy "
                    "is started, nothing runs (the merge train shards this list)")
    ap.add_argument("--agent", default="scenario")
    ap.add_argument("--only", help="comma list of file names (without .py) to run")
    ap.add_argument("--tags", help="comma list: run scenarios with one of these TAGS")
    ap.add_argument("--keep", action="store_true", help="leave a copy the runner started running")
    ap.add_argument("--json")
    a = ap.parse_args()
    if not a.copy and not a.list:
        ap.error("--copy is required (except with --list)")
    paths = find(a.target)
    if a.only:
        want = [x.strip() for x in a.only.split(",") if x.strip()]
        # Post2 2026-11-06: a name ending in "_" is a prefix (--only post_ = every post_*.py)
        # Runner 2026-11-28: in the order given (scenario order matters: what one leaves is where the next starts)
        base = lambda p: os.path.splitext(os.path.basename(p))[0]
        picked = []
        for w in want:
            for p in paths:
                if (base(p) == w or (w.endswith("_") and base(p).startswith(w))) and p not in picked:
                    picked.append(p)
        paths = picked
    if a.tags:
        want = set(x.strip() for x in a.tags.split(","))
        paths = [p for p in paths if want & set(getattr(load(p), "TAGS", ()))]
    elif not a.only and os.path.isdir(a.target):
        # Walker 2026-11-08: OPT_IN = True scenarios (long ones, e.g. the walking tests) run only when picked by
        # --tags or --only (the gate: --scenarios walk), never in a plain whole-suite run
        paths = [p for p in paths if not getattr(load(p), "OPT_IN", False)]
    if a.list:   # Pipeline 2026-11-29: the train shards the selection itself (no copy started, nothing run)
        print(json.dumps([os.path.basename(p) for p in paths]))
        return 0
    if not paths:
        say("no scenarios")
        return 1
    res = {"copy": a.copy, "started": datetime.datetime.now().isoformat(timespec="seconds"), "results": []}
    pid = None
    if not door_up(a.copy):
        try:
            say("starting game\\%s" % a.copy)
            pid = start_copy(a.copy)
        except Exception as e:  # noqa: BLE001
            say("could not start: %s" % e)
            return 2
    else:
        say("using the running game\\%s (left running)" % a.copy)
    try:
        for p in paths:
            if os.path.exists(os.path.join(WORK, "STOP")):
                say("work\\STOP exists: stopping between scenarios")
                res["stopped"] = True
                break
            res["results"].append(run_one(p, a.copy, a.agent))
    finally:
        if pid and not a.keep:
            res["quit"] = quit_copy(a.copy, pid)
            say("quit game\\%s: %s" % (a.copy, res["quit"]))
    counts = {}
    for r in res["results"]:
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    res["counts"] = counts
    bad = counts.get("FAIL", 0) + counts.get("ERROR", 0)
    res["verdict"] = "FAIL" if bad else "PASS"
    out = a.json or os.path.join(WORK, "scratch", "scenarios", "run-%s-%s.json" % (
        a.copy, datetime.datetime.now().strftime("%Y%m%d-%H%M%S")))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1)
    say("\n%s: %s  (%s)" % (res["verdict"], " ".join("%s %d" % kv for kv in sorted(counts.items())), out))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
