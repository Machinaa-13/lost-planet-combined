"""Scenario runner (Probe, 2026-11-06).

    python work\\scenarios\\run.py <scenario.py | folder> --copy LP2y [--only name,...] [--tags t] [--keep] [--json out]

- The copy: if its door is open, the runner uses the running game (and leaves it running). Otherwise it starts it the
  safe way, work\\gamecopy\\start_copy.ps1 -Copy <copy> -Warp "direct 1 8" -Guard (never Chris's game\\LP2, never a copy
  that already runs, no focus), waits for gameplay, and quits it at the end unless --keep (pid checked first).
- Each scenario: NAME, optional NEEDS ("dev", "lp1 104", ...; the runner warps there first), XFAIL (known failure),
  TAGS, and run(s) (work\\scenarios\\lib.py). Results: PASS / FAIL / XFAIL / XPASS / ERROR per scenario, with its
  checks and numbers; one JSON file (default work\\scratch\\scenarios\\run-<copy>-<time>.json).
- Exit code: 0 when nothing FAILed or ERRORed (XFAIL / XPASS are fine), 1 otherwise, 2 when the copy couldn't start.
- Stops cleanly between scenarios when work\\STOP exists: verdict STOPPED (FAIL if one had failed), exit code 3, and what
  didn't run is in "not_run". Never a pass, also when nothing ran at all (Turbo3 2026-12-25).
- A scenario that fails is written at once, one file each: <json without .json>-failed\\ (or env LPC_FAILED_DIR), its whole
  result (.json) and what the copy's LPC.log said meanwhile (.log; the next start of the copy empties LPC.log).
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
import pcload  # noqa: E402
import rulesback  # noqa: E402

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
    rulesback.in_file(copy, say)   # Guns 2026-12-24: [Rules] a cut-off scenario left changed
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
    t = time.time()   # Turbo3 2026-12-24: until it is out of the process list too, or the next start here is refused
    while alive(pid) or pid in copy_pids(copy):
        if time.time() - t >= 20:
            return "taskkill /F (no clean quit from outside); STILL THERE after 20 s"
        time.sleep(0.5)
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


def settle_first(copy, agent):
    """WarpSafe 2026-11-30: a scenario starts only once LP2 has finished changing area. report_lp2_next ended with
    1-07 still loading, and the next scenario's `warp lp1 111` 1.4 s later died on LP2's fatal (rader_map_6_01). The
    DLL holds such warps itself now; this also covers reads / teleports the next scenario makes before its warp.
    One line only when it had to wait; never fails the run."""
    try:
        w = lib.door.wait_settled(timeout=90.0, instance=copy, agent=agent)
    except ConnectionError as e:
        say("    settle: door: %s" % e)
        return {"error": str(e)}
    if not w.get("ok"):
        say("    settle: %s (%s, scene %s)" % (w.get("error"), w.get("lp2") or w.get("text"), w.get("scene")))
    elif w.get("elapsed_s", 0) > 0.2:
        say("    settle: LP2 was still changing area: waited %.1f s (scene %s)" % (w["elapsed_s"], w.get("scene")))
    return {"ok": w.get("ok"), "waited_s": w.get("elapsed_s")}


def reset_state(copy, agent):
    """Safety 2026-11-26: every scenario starts with god off, notarget off, party on. Scenarios that turn these on
    without a cleanup (s223_doors, s223_ending, nest_counts...) used to leak them into the next one (god on made
    lp1_partners_rule.py's `mission die` read life > 0 in a train). Only what differs is written; one line per scenario.
    Never fails the run: a door that can't answer (no player yet) is logged and the scenario goes on."""
    done, notes = [], []

    def call(*a):
        return door.call(*a, instance=copy, agent=agent)
    try:
        # Turbo3 2026-12-23: the clock and infinite T-ENG too (construct_thermal once measured a full gauge that never drained)
        r = call("read", "time")
        v = r.get("value") if isinstance(r.get("value"), dict) else r
        for k, off, cmd in (("paused", False, ("resume",)), ("speed", 0, ("speed", "off")), ("scale", 1, ("scale", "1"))):
            if k in v and v[k] != off:
                w = call("time", *cmd)
                done.append("time %s (was %s %s)%s" % (" ".join(cmd), k, v[k], "" if w.get("ok") else " FAILED (%s)" % w.get("error")))
        for cheat in ("god", "notarget", "energy"):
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
    say("    reset: %s%s" % ("set " + ", ".join(done) if done else "clean (god / notarget / infinite T-ENG off, party on, normal time)",
                             "; " + "; ".join(notes) if notes else ""))
    return {"changed": done, "notes": notes}


def set_aside_construct(copy, tags):
    """Turbo3 2026-12-22: a construct scenario starts without a layout someone left on this copy: entering edit offers
    lpc\\construct\\<map>.autosave.json / <map>.json ("Load the auto-save?"), and that question eats the scenario's keys
    (train 20261222-161257: construct_pad's A loaded an old floor + platform; the file is used up by that, so the next
    run passed and the wrong branch was dropped). Moved, not deleted: construct\\set-aside\\ (the newest 20 stay)."""
    if "construct" not in (tags or ()):
        return []
    d = os.path.join(lib.ROOT, "game", copy, "nativePC", "lpc", "construct")
    keep = os.path.join(d, "set-aside")
    moved = []
    try:
        for f in sorted(os.listdir(d)):
            if f.lower().endswith(".json") and os.path.isfile(os.path.join(d, f)):
                os.makedirs(keep, exist_ok=True)
                os.replace(os.path.join(d, f), os.path.join(keep, "%s-%s" % (time.strftime("%Y%m%d-%H%M%S"), f)))
                moved.append(f)
        if moved:
            for f in sorted(os.listdir(keep))[:-20]:
                os.remove(os.path.join(keep, f))
            say("    construct: %s left on this copy: moved to construct\\set-aside" % ", ".join(moved))
    except FileNotFoundError:
        pass
    except OSError as e:
        say("    construct: couldn't set %s aside: %s" % (d, e))
    return moved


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


# ---------------------------------------------------------------- Turbo3 2026-12-24: a copy stuck in LP2's menus
# Train 37, LP2p: mods1_respawn emptied the battle gauge, "mission failed" ended in the campaign lobby (scene aCampaign),
# and the next 19 scenarios failed at once with "only from gameplay ... or the title screen". The runner takes the copy
# back into the game itself, notes it on the scenario that left it there, and runs a refused scenario once more.
REFUSED = "only from gameplay (a campaign area) or the title screen"


def off_the_game(scene):
    """a scene warps are refused in (warp.cpp WarpCanStart): LP2's menus, not the title, an area or its end screens"""
    return bool(scene) and scene.startswith("a") and not scene.startswith("aArea_") and \
        scene not in ("aTitle", "aEvent", "aCampaignResult", "aGameOver")


def refused(r):
    """this scenario never got to run: its first warp was refused, before any check or load"""
    return REFUSED in str(r.get("error")) and not r.get("checks") and len(r.get("warp_times") or []) <= 1


def scene_of(copy, agent):
    try:
        return door.call("warp", "status", instance=copy, agent=agent).get("scene") or ""
    except ConnectionError:
        return ""


SCREENS = {"the Action Report": ("write", "ui.reportaction", "2"),      # its QUIT TO MAIN MENU
           "the InterMission screen": ("write", "ui.intermission", "0"), "the pause menu": ("write", "ui.pause", "0")}


def screen_left(copy, agent, cleared=False):
    """The full-screen screen of ours the scenario before left up, in words, or "". It stays up over every later warp: in
    train 20261224-192312 s111_chain left the Action Report, and s132_plasma_gun (HUD), roar4_s111_hull (no MISSION FAILED)
    and roar7_menu_over_subtitles (no subtitle) failed under it (Turbo3 2026-12-25). cleared: that scenario cleared an LP1
    mission; the report opens 0.2 s after the clear ([UI] Lp1ResultDelay), maybe only now."""
    try:
        t0 = time.time()
        while cleared and time.time() - t0 < 1.5 and not door.call("read", "ui.report", instance=copy, agent=agent).get("value"):
            time.sleep(0.2)
        for field, name in (("ui.report", "the Action Report"), ("ui.intermission", "the InterMission screen"),
                            ("ui.pause", "the pause menu")):
            if door.call("read", field, instance=copy, agent=agent).get("value"):
                return name
    except Exception:  # noqa: BLE001  (no door: the scenario itself says it)
        pass
    return ""


def back_to_game(copy, agent, over=""):
    """From the menus to the title (door "warp title") and into the dev room (2 s; LP2 1-08 plays an 80 s film first).
    over: a screen of ours that is up (SCREENS): closed its own way; only the report goes through the title.
    None when the copy is there, else why not."""
    try:
        w = door.call(*(SCREENS[over] if over else ("warp", "title")), instance=copy, agent=agent)
        if not w.get("ok"):
            return "%s: %s" % ("closing " + over if over else "warp title", w.get("error"))
        if over and over != "the Action Report":
            time.sleep(1.0)
            return "%s is still up" % over if screen_left(copy, agent) else None
        t0 = time.time()
        while scene_of(copy, agent) != "aTitle":
            if time.time() - t0 > 40:
                return "no title 40 s after warp title (scene %s)" % scene_of(copy, agent)
            time.sleep(0.5)
        lib.door.wait_settled(timeout=30.0, instance=copy, agent=agent)
        if over:     # the cleared mission's flags and checkpoint outlive the title: the next warp to its stage would go on in it
            w = door.call("mission", "fresh", instance=copy, agent=agent)
            if not w.get("ok"):
                return "mission fresh: %s" % w.get("error")
        w = door.call("warp", "dev", instance=copy, agent=agent)
        if not w.get("ok"):
            return "warp dev: %s" % w.get("error")
        w = lib.door.wait_load(timeout=90.0, instance=copy, agent=agent)
        return None if w.get("ok") else "warp dev: %s" % w.get("error")
    except ConnectionError as e:
        return "door: %s" % e


LOG_TAG = re.compile(r"^\[[\d:.]+\]\s+([A-Za-z][A-Za-z0-9 _/.-]{1,30}?):\s")


def log_size(copy):
    try:
        return os.path.getsize(os.path.join(lib.ROOT, "game", copy, "LPC.log"))
    except OSError:
        return 0


def coverage(copy, agent, log0, seq0):
    """Turbo 2026-11-29: what a scenario touched, for scenarios/depmap.py (gate --scenarios auto): the LPC.log line
    tags written while it ran ("lp1 squad", "lp1 mission/doors", ...) and the door event kinds it caused."""
    tags, kinds = {}, {}
    try:
        with open(os.path.join(lib.ROOT, "game", copy, "LPC.log"), "rb") as f:
            f.seek(log0)
            for l in f.read(16 << 20).decode("utf-8", "replace").splitlines():
                m = LOG_TAG.match(l)
                if not m:
                    continue
                t = m.group(1).strip().lower()
                tags[t] = tags.get(t, 0) + 1
                rest = l[m.end():]
                m2 = re.match(r"([a-z][a-z0-9 _-]{1,24}):\s", rest)
                if m2 and t in ("lp1 mission", "lp1"):
                    t2 = t + "/" + m2.group(1).strip().lower()
                    tags[t2] = tags.get(t2, 0) + 1
    except OSError:
        pass
    try:
        seq = seq0
        for _ in range(50):
            r = lib.door.call("events", "since", str(seq), "--limit", "2000", instance=copy, agent=agent)
            ev = r.get("events") or []
            for e in ev:
                kinds[e.get("kind", "?")] = kinds.get(e.get("kind", "?"), 0) + 1
            if not ev or not r.get("more"):
                break
            seq = ev[-1]["seq"] + 1
    except Exception:  # noqa: BLE001
        pass
    # Turbo3 2026-12-23: all of them (the 80 most frequent hid every tag with one line: 'no hints line at all' was wrong)
    return dict(sorted(tags.items(), key=lambda kv: -kv[1])), kinds


def run_one(path, copy, agent, speed=1.0):
    m = load(path)
    name = getattr(m, "NAME", os.path.basename(path))
    xfail = getattr(m, "XFAIL", None)
    say("- %s (%s)%s" % (name, os.path.basename(path), " [known: %s]" % xfail if xfail else ""))
    t_pre = time.time()
    settled = settle_first(copy, agent)
    reset = reset_state(copy, agent)
    rules = rulesback.before(copy, os.path.basename(path), lambda *a: door.call(*a, instance=copy, agent=agent), say)
    reset["construct_set_aside"] = set_aside_construct(copy, getattr(m, "TAGS", ()))
    start = start_state(copy, agent)
    s = lib.S(copy, agent=agent, log=say)
    # Turbo2 2026-12-02: START_STATE = True: the NEEDS warp is a save-state start (lib.S.start, notes\tools\
    # save-state-starts.md): the first scenario with this NEEDS on this game process saves, later ones load
    s.needs_state = getattr(m, "NEEDS", None) if getattr(m, "START_STATE", False) else None
    log0 = log_size(copy)
    try:
        seq0 = s.event_seq()
    except Exception:  # noqa: BLE001
        seq0 = 0
    # Turbo 2026-11-29: --speed x only for scenarios that say they keep their meaning in game time (SPEED_OK = True:
    # they time things with events / s.sleep / s.sample / s.gnow, never time.time()); everything else at 1x
    sp = speed if speed != 1.0 and getattr(m, "SPEED_OK", False) else 1.0
    t0 = time.time()
    err = None
    try:
        s.phase0 = {"settle_s": settled.get("waited_s") or 0.0, "pre_s": round(time.time() - t_pre, 2)}
        if sp != 1.0:
            r = s.call("time", "speed", "%g" % sp)
            if r.get("ok"):
                s.speed, s.fixed = sp, True
                s.cleanups.insert(0, lambda: s.call("time", "speed", "off"))
                say("    time speed %g (fixed step; SPEED_OK)" % sp)
            else:
                say("    time speed %g refused (%s): at 1x" % (sp, r.get("error")))
        # Turbo3 2026-12-23: GAME_CLOCK = True: normal speed, but every update is exactly one 60 fps step and the LP1
        # mission clock, s.sleep, s.sample and the events' t follow it. For scenarios that measure times, speeds or
        # distances: with 9 other copies running, frames of 0.1..0.3 s made them measure the PC instead of the game
        if not s.fixed and getattr(m, "GAME_CLOCK", False):
            r = s.call("time", "speed", "1", "step", "0.5")
            if not r.get("ok"):
                raise lib.ScenarioError("GAME_CLOCK: time speed 1 step 0.5: %s" % r.get("error"))
            s.fixed = True
            s.cleanups.insert(0, lambda: s.call("time", "speed", "off"))
        # MissionDiff 2026-12-02: the solo enemy-life factor unless the scenario says PARTNERS = True (lib.solo_factor)
        if not getattr(m, "PARTNERS", False):
            s.solo_factor()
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
        # MissionDiff 2026-12-02 (Foes): a scenario that parked the partners (`party off`) and didn't put them back left
        # the copy so for the next tool (compare / missiondiff tours stalled on s223: no tutorial kill, group 30 never).
        # reset_state made them "on" before the scenario: back to on after it, also when it failed.
        try:
            if s.call("party", "status").get("off"):
                w = s.call("party", "on")
                say("    restore: party on%s (the scenario left the partners parked)" % ("" if w.get("ok") else " FAILED"))
        except Exception as e:  # noqa: BLE001
            say("    restore: party status unreadable (%s)" % e)
        # Guns 2026-12-24: [Rules] as it was before (rulesback.py: the door forgets old changes, a long scenario's undo)
        left_rules = []
        try:
            left_rules = rulesback.after(copy, os.path.basename(path), rules,
                                         lambda *a: door.call(*a, instance=copy, agent=agent), say)
        except Exception as e:  # noqa: BLE001
            say("    [Rules] check failed: %s" % e)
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
    secs = time.time() - t0
    say("  %s %s (%.1f s%s) %s" % (verdict, name, secs, ", speed %g" % s.speed if s.speed != 1.0 else "", nums))
    t_cov = time.time()
    tags, kinds = coverage(copy, agent, log0, seq0)
    # Turbo2 2026-12-02: where the time went (work\merge\trainstats.py, notes\tools\turbo2.md): the runner's own
    # settle / reset / start reads before the scenario, its warps (stage loads + LP1 checkpoint settle), its own start
    # state (s.start: cold setup or a save-state load), the rest of the scenario, the coverage read after it
    st_info = getattr(s, "start_info", None)
    phases = {"pre_s": getattr(s, "phase0", {}).get("pre_s"), "settle_s": settled.get("waited_s"),
              "warp_s": round(s.warp_s, 2), "start_s": (st_info or {}).get("s"),
              "body_s": round(max(0.0, secs - s.warp_s), 2), "coverage_s": round(time.time() - t_cov, 2)}
    return {"scenario": os.path.basename(path), "name": name, "verdict": verdict, "error": err, "xfail": xfail,
            "seconds": round(secs, 1), "speed": s.speed, "log_tags": tags, "event_kinds": kinds,
            "phases": phases, "warp_times": s.warp_times, "start_state": st_info,
            "left_rules": left_rules,
            "settle": settled, "reset": reset, "start": start, "warps": list(getattr(s, "warps", [])),
            "checks": [{"name": c[0], "ok": c[1], **{k: v for k, v in c[2].items()}} for c in s.checks],
            "numbers": {k: v[0] for k, v in s.numbers.items()}}


# ---------------------------------------------------------------- Turbo2 2026-12-02
HISTORY = os.path.join(ROOT, "work", "scratch", "flaketrack", "history.jsonl")   # every result of every run (flaketrack.py)
VISUAL_RX = re.compile(r"""s\.shot\(|"shot"|\.png|imgdiff|compare\.py|look_|_look|exposure|grade|colou?r|bright|"""
                       r"""luma|pixel|haze|fog|glow|lamp|light|halo|sky|bloom|filter|render|tour""", re.I)


def is_visual(path, m=None):
    """Turbo2: may this scenario run on a light copy (640x360, LightFps)? Tag `novisual` = yes, tag `visual` = no;
    otherwise no when its source mentions shots / images / looks / lights (VISUAL_RX), else yes."""
    m = m or load(path)
    tags = set(getattr(m, "TAGS", ()) or ())
    if "novisual" in tags:
        return False
    if "visual" in tags:
        return True
    try:
        src = open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return True
    return bool(VISUAL_RX.search(src))


def build_stamp(copy):
    """dinput8.dll + lpc_game.dll size/mtime of the copy: which build a result belongs to (flaketrack.py groups by it)"""
    parts = []
    for f in ("dinput8.dll", "lpc_game.dll"):
        try:
            st = os.stat(os.path.join(ROOT, "game", copy, f))
            parts.append("%x-%x" % (int(st.st_mtime), st.st_size))
        except OSError:
            pass
    return "/".join(parts) or "?"


def history_add(copy, agent, r):
    """one line per result into work\\scratch\\flaketrack\\history.jsonl (append; never fails the run). Context from
    env LPC_RUN_CONTEXT (the train sets 'train <id> <tree> first|retry'), else 'agent <name>'."""
    try:
        os.makedirs(os.path.dirname(HISTORY), exist_ok=True)
        line = json.dumps({"at": datetime.datetime.now().isoformat(timespec="seconds"), "scenario": r.get("scenario"),
                           "verdict": r.get("verdict"), "seconds": r.get("seconds"), "copy": copy, "agent": agent,
                           "ctx": os.environ.get("LPC_RUN_CONTEXT") or "agent %s" % agent, "build": build_stamp(copy),
                           "error": (r.get("error") or "")[:160], "settle_ok": (r.get("settle") or {}).get("ok"),
                           "failed_checks": [c.get("name") for c in r.get("checks", []) if not c.get("ok")][:5]})
        with open(HISTORY, "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except Exception:  # noqa: BLE001
        pass


def hang_files(copy):
    try:
        return {f for f in os.listdir(os.path.join(ROOT, "game", copy, "crash")) if "hang" in f or "exception" in f}
    except OSError:
        return set()


def copy_health(copy, agent, hangs0):
    """None when the copy plays, else why it doesn't (wedged / gone): door down, no game updates for 3 s, or a new
    hang / exception report since the run started with no updates now."""
    # game_updates_per_s is the rate the GAME thread last computed: it stays at ~120 when that thread stops. The age
    # of the last safe point (door status last_safe_point_s, read on the door's own thread) is what shows a hang.
    ages, ups = [], []
    for i in range(2):
        st, why = Watchdog(copy, agent, None, start=False).ask(None, pcload.snap())   # Turbo3: asks a silent door again
        if not st:
            return why
        age = st.get("last_safe_point_s")
        ages.append(age)
        ups.append(st.get("game_updates_per_s") or 0)
        known = isinstance(age, (int, float)) and age >= 0
        if (known and age < 15) or (not known and ups[-1] >= 1):
            return None
        if i == 0:
            time.sleep(3.0)
    new = sorted(hang_files(copy) - hangs0)
    return "no game update for %s s (door status, twice 3 s apart)%s" % (
        ", ".join("%.0f" % a if isinstance(a, (int, float)) else "?" for a in ages),
        "; new report(s): " + ", ".join(new[-3:]) if new else "")


def suspicious(r):
    """a result that looks like the copy, not the scenario, broke: a failed settle, or a door / warp / load timeout"""
    err = (r.get("error") or "").lower()
    st = r.get("settle") or {}
    return st.get("ok") is False or ("timeout" in err) or err.startswith("scenarioerror: door:") or \
        "door doesn't answer" in err or "safe point" in err or "still changing area" in err


def warp_stuck(copy, agent):
    """Turbo2 2026-12-03: a warp that can't run because LP2 never finishes a scene switch (bench LP2l 16:35: 'warp:
    loading s223' with the game at 119 fps, then every warp 'held: a scene switch is pending' and dropped after
    120 s). Returns the door's text when the warp state is held / loading with LP2 busy, else None."""
    try:
        w = door.call("warp", "status", instance=copy, agent=agent, timeout=10)
    except Exception:  # noqa: BLE001
        return None
    if w.get("state") == "loading" and (w.get("held") or w.get("lp2busy")):
        return str(w.get("text") or w.get("lp2") or "held")[:160]
    if w.get("state") == "failed" and "still changing area" in str(w.get("text")):   # dropped after 120 s held
        return str(w.get("text"))[:160]
    return None


class Watchdog:
    """Turbo2 2026-12-03 (--bail): checks the copy every 15 s WHILE a scenario runs. No game update for 60 s, or a
    warp held by an LP2 scene switch that doesn't move for 180 s = the copy is stuck: the scenario's result is written
    as ERROR ('copy hung during it'), the queue item marked, the JSON written, and the runner exits 4 at once (the
    scenario itself could wait out its own timeouts for many minutes: audio_cues_s104 took 1,019 s on a hung copy).
    Turbo3 2026-12-24: one door call without an answer isn't a hang (12-23 22:00:15: the PC was at 100 % for 20 s, and one
    try called LP2p hung). It is asked again: a second time after RETRY_S, and while the whole PC is BUSY every RETRY_S
    for at most RETRY_BUSY_S. The log says how busy the PC was and which programs used it, for a hang too."""
    RETRY_S = 5.0
    RETRY_BUSY_S = 60.0
    BUSY = 0.95

    def __init__(self, copy, agent, finish, start=True):
        import threading
        self.notes = []          # what the log said about late answers (into the JSON)
        self.copy, self.agent, self.finish = copy, agent, finish
        self.cur = None          # (scenario file, queue item, t0)
        self.stop = False
        self.held_since, self.held_text = None, None
        if start:
            threading.Thread(target=self.run, daemon=True).start()

    def ask(self, cur, last):
        """the door's status -> (answer, None), or (None, why) when it stays silent. last = the snapshot before it"""
        t0, tries = time.time(), 0
        while True:
            try:
                tries += 1
                st = door.call("status", instance=self.copy, agent=self.agent, timeout=10)
                if tries > 1:
                    self.note("game\\%s answered at try %d, after %.0f s: not hung" % (self.copy, tries, time.time() - t0))
                return st, None
            except Exception as e:  # noqa: BLE001
                err = str(e)[:60]
            now = pcload.snap()
            load = pcload.busy(last, now)
            self.note("game\\%s: no answer from the door (%s), try %d; %s" % (self.copy, err, tries, pcload.text(last, now)))
            if tries >= 2 and (load < self.BUSY or time.time() - t0 >= self.RETRY_BUSY_S):
                return None, "door doesn't answer (%s), %d tries in %.0f s; %s" % (err, tries, time.time() - t0,
                                                                                   pcload.text(last, now))
            last = now
            time.sleep(self.RETRY_S)
            if self.cur is not cur or self.stop:
                return None, None      # the scenario ended meanwhile: nothing to judge

    def note(self, text):
        say("  watchdog: " + text)
        self.notes.append(datetime.datetime.now().strftime("%H:%M:%S ") + text)

    def run(self):
        last = pcload.snap()
        while not self.stop:
            time.sleep(15)
            before, last = last, pcload.snap()
            cur = self.cur
            if not cur:
                self.held_since = None
                continue
            st, why = self.ask(cur, last)
            if st:
                age = st.get("last_safe_point_s")
                if isinstance(age, (int, float)) and age > 60:
                    why = "no game update for %.0f s; %s" % (age, pcload.text(before, last))
            if st and not why:
                ws = warp_stuck(self.copy, self.agent)
                if ws:
                    if self.held_since is None:
                        self.held_since = time.time()
                    elif time.time() - self.held_since > 180:
                        why = "warps held for %.0f s: %s" % (time.time() - self.held_since, ws)
                else:
                    self.held_since = None
            if why and self.cur is cur:
                self.finish(cur, why)


FAILED_LOG_MAX = 8 << 20


def write_failed(folder, copy, n, r, log0):
    """A failed scenario's whole result and the copy's LPC.log since it began, at once (a train copy's own JSON comes only
    when its whole run ends, up to 40 min later). Returns the .json path; None when it can't be written (never fails a run)."""
    try:
        os.makedirs(folder, exist_ok=True)
        base = os.path.join(folder, "%s-%s-%03d-%s-%s" % (copy, datetime.datetime.now().strftime("%H%M%S"), n,
                                                          os.path.splitext(r["scenario"])[0], r["verdict"]))
        size = log_size(copy)
        start = log0 if size >= log0 else 0        # smaller = the copy started again meanwhile: a new LPC.log
        with open(os.path.join(ROOT, "game", copy, "LPC.log"), "rb") as f:
            f.seek(max(start, size - FAILED_LOG_MAX))
            text = f.read(FAILED_LOG_MAX)
        with open(base + ".log", "wb") as f:
            f.write(text)
    except OSError as e:
        say("    failed-scenario log not written: %s" % e)
    try:
        with open(base + ".json.tmp", "w", encoding="utf-8") as f:
            json.dump(dict(r, copy=copy, at=datetime.datetime.now().isoformat(timespec="seconds"),
                           ctx=os.environ.get("LPC_RUN_CONTEXT") or ""), f, indent=1, default=str)
        os.replace(base + ".json.tmp", base + ".json")
        say("  DETAILS %s %s: %s" % (r["verdict"], r["scenario"], base + ".json"))   # merge\\smoke.py passes this line on
        return base + ".json"
    except Exception as e:  # noqa: BLE001
        say("    failed-scenario details not written: %s" % e)
        return None


def stop_asked():
    """work\\STOP, also for a runner of another tree (a team worktree, the train's stage work-gatescen, which is wiped with
    any STOP put into it), and that tree's own STOP"""
    return any(os.path.exists(os.path.join(d, "STOP")) for d in (WORK, os.path.join(ROOT, "work")))


class PullQueue:
    """Turbo2: a folder of scenario items every copy of a train round pulls from (one shared queue instead of fixed
    shards: the copy that finishes first takes the next one, longest first). Item files: <prio>_<v|n>_<scenario>.todo;
    taking one = an atomic rename to .<copy>.run (two copies can't both get it); then .done. 'n' items (novisual) may
    run on a light copy; a light copy takes only those, a full copy takes 'v' first, then 'n'."""

    def __init__(self, d, copy, light=False):
        self.d, self.copy, self.light = d, copy, light

    def take(self):
        try:
            todo = sorted(f for f in os.listdir(self.d) if f.endswith(".todo"))
        except OSError:
            return None
        if self.light:
            todo = [f for f in todo if f.split("_", 2)[1] == "n"]
        else:
            todo = sorted(todo, key=lambda f: (f.split("_", 2)[1] != "v", f))
        for f in todo:
            src = os.path.join(self.d, f)
            dst = src[:-5] + "." + self.copy + ".run"
            try:
                os.rename(src, dst)
            except OSError:
                continue   # another copy took it
            return dst, f.split("_", 2)[2][:-5]
        return None

    def left(self):
        """the scenarios nobody took yet (that this copy could take)"""
        try:
            return sorted(f.split("_", 2)[2][:-5] for f in os.listdir(self.d) if f.endswith(".todo") and (
                not self.light or f.split("_", 2)[1] == "n"))
        except OSError:
            return []

    def done(self, item, verdict):
        try:
            os.rename(item, item[:-4] + ".%s.done" % verdict)
        except OSError:
            pass

    def give_back(self, item):
        """a scenario this copy took but couldn't run (it wedged first): back into the queue for another copy"""
        try:
            base = os.path.basename(item).split(".")[0]
            os.rename(item, os.path.join(self.d, base + ".todo"))
        except OSError:
            pass


def finish(res, out, wd, not_run, alarm=None):
    """Counts, verdict, the JSON, the last line; returns the exit code: 0 all passed, 1 a failure, 3 stopped by work\\STOP
    with scenarios left (not_run), 4 the copy wedged, 9
    alarm() (lpc_guard's, asked once the scenarios are over) said yes."""
    counts = {}
    for r in res["results"]:
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    res["counts"] = counts
    bad = counts.get("FAIL", 0) + counts.get("ERROR", 0) + counts.get("NOTRUN", 0)
    if not_run:
        res["stopped"], res["not_run"] = True, not_run
    res["verdict"] = "FAIL" if bad else "STOPPED" if not_run else "PASS" if res["results"] else "NOTHING RUN"
    if wd:
        wd.stop = True
        if wd.notes:
            res["watchdog"] = wd.notes
    if alarm:
        res["lpc_alarm"] = alarm()
        if res["lpc_alarm"]:
            res["verdict"] = "FAIL"
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        json.dump(res, f, indent=1)
    if not_run:
        say("work\\STOP exists: stopped between scenarios; not run: %s%s" % (", ".join(not_run[:12]),
                                                                             " ..." if len(not_run) > 12 else ""))
    elif not res["results"]:
        say("no scenarios (the queue was empty)")
    say("\n%s: %s  (%s)" % (res["verdict"], " ".join(["%s %d" % kv for kv in sorted(counts.items())] + (
        ["not run %d" % len(not_run)] if not_run else [])), out))
    if res.get("lpc_alarm"):
        return 9
    if res.get("wedged"):
        return 4
    return 3 if not_run else 1 if bad else 0


def lpc_guard():
    """gamecopy\\saveguard.py's lpc_guard(where, say) -> True on an alarm; None in a tree without it."""
    try:
        if os.path.join(WORK, "gamecopy") not in sys.path:
            sys.path.append(os.path.join(WORK, "gamecopy"))
        import saveguard
        return saveguard.lpc_guard
    except (ImportError, AttributeError):
        return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", help="a scenario .py or a folder of them (e.g. work\\scenarios\\suite)")
    ap.add_argument("--copy", required=False)
    ap.add_argument("--list", action="store_true", help="print the selected scenario files (JSON) and exit: no copy "
                    "is started, nothing runs (the merge train shards this list)")
    ap.add_argument("--classify", action="store_true", help="Turbo2: with --list, [{file, visual}] (visual = needs a "
                    "full-size copy; tag novisual / visual overrides the guess)")
    ap.add_argument("--agent", default="scenario")
    ap.add_argument("--only", help="comma list of file names (without .py) to run")
    ap.add_argument("--tags", help="comma list: run scenarios with one of these TAGS")
    ap.add_argument("--keep", action="store_true", help="leave a copy the runner started running")
    ap.add_argument("--json")
    ap.add_argument("--speed", type=float, default=1.0, help="Turbo: run SPEED_OK scenarios under the door's `time "
                    "speed x` (fixed game step; 2-4x where the PC keeps up); others at 1x")
    ap.add_argument("--pull", metavar="DIR", help="Turbo2: take scenarios from a shared queue folder (the train's "
                    "rounds: every copy pulls the next one when it is free) instead of a fixed list")
    ap.add_argument("--light-copy", action="store_true", help="Turbo2: --pull on a light copy: only novisual items")
    ap.add_argument("--light", action="store_true", help="Turbo2: when the runner starts the copy itself: light mode "
                    "(640x360, [Dev] LightFps=60; gamecopy\\light.py), put back at the end")
    ap.add_argument("--bail", action="store_true", help="Turbo2: stop on a hung copy (the train's --pull-queue passes "
                    "it; default: go on, as before)")
    ap.add_argument("--no-bail", action="store_true", help="Turbo2 (with --bail off this is the default): keep going on "
                    "a hung copy. With --bail: when a "
                    "scenario fails with a settle / warp / door timeout and the copy has no game updates, stop: the "
                    "rest are NOTRUN, exit code 4)")
    ap.add_argument("--start-mode", choices=("cache", "cold", "check"), help="Turbo2: save-state starts (s.start): "
                    "cache (default) / cold (always the slow setup) / check")
    a = ap.parse_args()
    if not a.copy and not a.list:
        ap.error("--copy is required (except with --list)")
    if a.start_mode:
        os.environ["LPC_START_MODE"] = a.start_mode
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
        # Turbo2 2026-12-03: NIGHTLY_ONLY = True (lp1_look_match, 32 min) never comes in through a tag (smokes, gates,
        # trains); --only names it, and the nightly runs it by name
        paths = [p for p in paths if not getattr(load(p), "NIGHTLY_ONLY", False)]
    elif not a.only and not a.pull and os.path.isdir(a.target):
        # Walker 2026-11-08: OPT_IN = True scenarios (long ones, e.g. the walking tests) run only when picked by
        # --tags or --only (the gate: --scenarios walk), never in a plain whole-suite run
        paths = [p for p in paths if not getattr(load(p), "OPT_IN", False)]
    if a.list:   # Pipeline 2026-11-29: the train shards the selection itself (no copy started, nothing run)
        if a.classify:
            out = []
            for p in paths:
                try:
                    out.append({"file": os.path.basename(p), "visual": is_visual(p), "tagged": "novisual" in set(getattr(load(p), "TAGS", ()) or ())})
                except Exception:  # noqa: BLE001
                    out.append({"file": os.path.basename(p), "visual": True})
            print(json.dumps(out))
        else:
            print(json.dumps([os.path.basename(p) for p in paths]))
        return 0
    q = PullQueue(a.pull, a.copy, a.light_copy) if a.pull else None
    if not paths and not q:
        say("no scenarios")
        return 1
    res = {"copy": a.copy, "started": datetime.datetime.now().isoformat(timespec="seconds"), "results": []}
    # Turbo3 2026-12-24: did something else than install.py write into Chris's game\\LP2 lpc data (through a copy's hard
    # link)? Compared before and after the run, 0.4 s. In a train (LPC_RUN_CONTEXT) the train itself does it once.
    guard = None if os.environ.get("LPC_RUN_CONTEXT") else lpc_guard()
    if guard and guard("before the run on game\\%s, %s" % (a.copy, a.agent), say):
        say("REFUSED: nothing was run (LPC ALARM above)")
        return 9
    if q:
        res["pull"] = a.pull
    pid = None
    out = a.json or os.path.join(WORK, "scratch", "scenarios", "run-%s-%s.json" % (
        a.copy, datetime.datetime.now().strftime("%Y%m%d-%H%M%S")))
    failed_dir = os.environ.get("LPC_FAILED_DIR") or os.path.splitext(out)[0] + "-failed"
    if stop_asked():     # no start of a game for nothing
        return finish(res, out, None, q.left() if q else [os.path.basename(p) for p in paths])
    if not door_up(a.copy):
        try:
            say("starting game\\%s%s" % (a.copy, " (light mode)" if a.light else ""))
            try:
                sys.path.insert(0, os.path.join(WORK, "gamecopy"))
                import light as L
                L.ensure(a.copy, a.light, log=lambda x: say("  " + x))
            except ImportError:
                pass
            pid = start_copy(a.copy)
        except Exception as e:  # noqa: BLE001
            say("could not start: %s" % e)
            return 2
    else:
        say("using the running game\\%s (left running)" % a.copy)
    hangs0 = hang_files(a.copy)
    wd = None
    if a.bail and not a.no_bail:
        def hung(cur, why):   # the watchdog: write what we have and leave now (the train restarts the copy)
            f, item, t0 = cur
            say("  COPY HUNG during %s: %s -> stopping this copy" % (f, why))
            r = {"scenario": f, "name": f, "verdict": "ERROR", "error": "copy hung during it: " + why,
                 "seconds": round(time.time() - t0, 1), "checks": [], "numbers": {}, "settle": {"ok": True}}
            res["results"].append(r)
            history_add(a.copy, a.agent, r)
            write_failed(failed_dir, a.copy, len(res["results"]), r, log0)
            if item:
                q.done(item, "ERROR")
            res["wedged"] = {"after": f, "why": why, "during": True}
            res["watchdog"] = wd.notes
            res["counts"] = {}
            for x in res["results"]:
                res["counts"][x["verdict"]] = res["counts"].get(x["verdict"], 0) + 1
            res["verdict"] = "FAIL"
            try:
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with open(out, "w", encoding="utf-8") as fh:
                    json.dump(res, fh, indent=1)
            finally:
                os._exit(4)
        wd = Watchdog(a.copy, a.agent, hung)
    bad_run = 0   # suspicious failures in a row

    def recover(scene, over=""):
        """out of the menus (or from under a screen of ours): through the title, else a fresh start of a copy this run
        started. "" = back in the game, else why not. The scenario before it gets the note."""
        nonlocal pid
        before = res["results"][-1] if res["results"] else None
        name = before["scenario"] if before else "a run before this one"
        t0, how = time.time(), "closed" if over and over != "the Action Report" else "through the title"
        why = back_to_game(a.copy, a.agent, over)
        if why and pid:
            say("    recover: %s: a fresh start" % why)
            how = "fresh start (%s)" % why
            quit_copy(a.copy, pid)
            pid = None
            time.sleep(6)
            try:
                pid, why = start_copy(a.copy), None
            except Exception as e:  # noqa: BLE001
                why = "%s; fresh start: %s" % (why, e)
        note = "%s from %s after %s: scene %s, %s, %.0f s" % (
            "NOT recovered" if why else "recovered", over or "the lobby", name, scene, why or how, time.time() - t0)
        say("  " + note)
        res.setdefault("recovered", []).append(note)
        if before:
            before["left_in_menus"] = note
        return why or ""
    bypath = {os.path.basename(p): p for p in (paths if q else [])}
    if q and not bypath:
        bypath = {os.path.basename(p): p for p in find(a.target)}
    not_run = []
    log0 = 0       # LPC.log's size when the running scenario began
    try:
        todo = list(paths) if not q else None
        while True:
            not_run = q.left() if q else [os.path.basename(p) for p in todo]
            if not_run and stop_asked():
                break
            not_run = []
            item = None
            if q:
                t = q.take()
                if not t:
                    break
                item, f = t
                p = bypath.get(f)
                if not p:
                    q.done(item, "MISSING")
                    say("- %s: not in this suite (skipped)" % f)
                    continue
            else:
                if not todo:
                    break
                p = todo.pop(0)
            log0 = log_size(a.copy)
            if a.start_mode == "check":   # Turbo2: once cold (saves the state), once from the state: same verdict?
                os.environ["LPC_START_MODE"] = "cold"
                rc_ = run_one(p, a.copy, a.agent, a.speed)
                os.environ["LPC_START_MODE"] = "cache"
                r = run_one(p, a.copy, a.agent, a.speed)
                diff = {k: (rc_["numbers"].get(k), r["numbers"].get(k)) for k in set(rc_["numbers"]) | set(r["numbers"])
                        if rc_["numbers"].get(k) != r["numbers"].get(k)}
                same = rc_["verdict"] == r["verdict"] and [c["ok"] for c in rc_["checks"]] == [c["ok"] for c in r["checks"]]
                r["startcheck"] = {"cold": rc_["verdict"], "cold_s": rc_["seconds"], "cached_s": r["seconds"],
                                   "how": (r.get("start_state") or {}).get("how"), "same_checks": same,
                                   "numbers_differ": diff}
                say("  STARTCHECK %s: cold %s %.1f s / from state (%s) %s %.1f s: %s%s" % (
                    r["scenario"], rc_["verdict"], rc_["seconds"], r["startcheck"]["how"], r["verdict"], r["seconds"],
                    "same checks" if same else "CHECKS DIFFER", "; numbers differ: %s" % diff if diff else ""))
            else:
                r = None
                for again in (False, True):
                    scene = scene_of(a.copy, a.agent)
                    over = "" if off_the_game(scene) else screen_left(a.copy, a.agent, bool(
                        res["results"] and "lp1_clear" in (res["results"][-1].get("event_kinds") or {})))
                    stuck = recover(scene) if off_the_game(scene) else recover(scene, over) if over else ""
                    if stuck and a.bail and not a.no_bail:   # the train starts this copy again; the item goes back
                        break
                    first = r
                    if wd:
                        wd.cur = (os.path.basename(p), item, time.time())
                    r = run_one(p, a.copy, a.agent, a.speed)
                    if wd:
                        wd.cur = None
                    if first:
                        r["refused_first"] = first["error"]
                    if again or not refused(r):
                        break
                    say("    refused in the menus, not the scenario's fault: once more")
                if stuck and a.bail and not a.no_bail:
                    why = "in LP2's menus (scene %s): %s" % (scene, stuck)
                    res["wedged"] = {"after": res["results"][-1]["scenario"] if res["results"] else None, "why": why}
                    say("  COPY WEDGED: %s -> stopping this copy" % why)
                    if item:
                        q.give_back(item)
                    for p2 in ([p] + todo if not q else []):
                        res["results"].append({"scenario": os.path.basename(p2), "name": os.path.basename(p2),
                                               "verdict": "NOTRUN", "error": "copy wedged before it: " + why,
                                               "seconds": 0, "checks": [], "numbers": {}})
                    break
            res["results"].append(r)
            history_add(a.copy, a.agent, r)
            if r["verdict"] in ("FAIL", "ERROR"):
                write_failed(failed_dir, a.copy, len(res["results"]), r, log0)
            if item:
                q.done(item, r["verdict"])
            sus = r["verdict"] in ("ERROR", "FAIL") and suspicious(r)
            bad_run = bad_run + 1 if sus else 0
            if a.bail and not a.no_bail and sus:
                why = copy_health(a.copy, a.agent, hangs0)
                if not why:
                    ws = warp_stuck(a.copy, a.agent)
                    if ws:
                        why = "warps held by LP2 (%s)" % ws
                    elif bad_run >= 2:
                        why = "%d scenarios in a row failed on settle / warp / door timeouts" % bad_run
                if why:
                    res["wedged"] = {"after": r["scenario"], "why": why}
                    say("  COPY WEDGED after %s: %s -> stopping this copy%s" % (
                        r["scenario"], why, "" if q else "; the rest are NOTRUN"))
                    for p2 in (todo or []):
                        res["results"].append({"scenario": os.path.basename(p2), "name": os.path.basename(p2),
                                               "verdict": "NOTRUN", "error": "copy wedged before it: " + why,
                                               "seconds": 0, "checks": [], "numbers": {}})
                    break
    finally:
        if pid and not a.keep:
            res["quit"] = quit_copy(a.copy, pid)
            say("quit game\\%s: %s" % (a.copy, res["quit"]))
        if pid and a.light:
            try:
                import light as L
                L.ensure(a.copy, False, log=lambda x: say("  " + x))
            except ImportError:
                pass
    return finish(res, out, wd, not_run, guard and (lambda: guard("after the run on game\\%s, %s: %s" % (
        a.copy, a.agent, ", ".join(r["scenario"] for r in res["results"])[:300]), say)))


if __name__ == "__main__":
    sys.exit(main())
