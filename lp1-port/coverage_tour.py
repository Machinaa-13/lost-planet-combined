"""Coverage tour of all 37 LP1 stages in a game copy, through the dev door only (Sweep, 2026-11-03). Python 3 stdlib.

  python coverage_tour.py [--copy LP2k] [--stages s104,s111] [--redo] [--no-shots] [--settle 6]

Per stage, in LP1 campaign order (s223 last): `warp lp1 <stage>` and wait for the load; then
  * crash / error check (process alive, door answers, new crash\\*.txt, `status` errors_last_60s);
  * LPC.log since the warp: "file not found" paths (missing-file logging), lp1 redirect FAILED lines, mission
    "not done here" / stub lines, unsupported event ops, ERROR lines, the warp's own load time ("after N s");
  * `mission status` (zones, bosses, messages, groups woken, todo) and `units` (classes awake per move line);
  * screenshots (`shot`, HUD hidden): the stage start, a free-camera overview, and 2-3 zone points (the player is
    teleported to the zone's stand point with `mission off`, so nothing fires; back to the start and `mission on`
    afterwards); copied to work\\scratch\\sweep\\tour\\<stage>\\.
Never sends keystrokes, never brings a window to the front. If the copy crashes, the crash report is recorded, the
copy is started again (`direct 1 8` through LPC.warp, as the team brief says) and the tour goes on with the next stage.
Resumable: work\\scratch\\sweep\\tour\\progress.json (a finished stage is skipped unless --redo); stops cleanly between
stages when work\\STOP exists. Results: work\\scratch\\sweep\\tour\\<stage>\\tour.json (+ tour_all.json).
"""
import argparse, glob, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "door"))
import door  # noqa: E402

TOUR = os.path.join(WORK, "scratch", "sweep", "tour")
STOP = os.path.join(WORK, "STOP")
ORDER = ("104 111 102 105 106 121 124 123 131 201 202 204 205 211 112 113 221 222 224 132 151 141 "
         "401 402 501 502 413 411 412 601 602 603 611 612 621 622 223").split()
AGENT = "sweep"


class Copy:
    def __init__(self, name):
        self.name = name
        self.dir = os.path.join(ROOT, "game", name)
        self.log = os.path.join(self.dir, "LPC.log")

    def call(self, *a, timeout=60):
        try:
            return door.call(*a, instance=self.name, agent=AGENT, timeout=timeout)
        except Exception as e:  # noqa
            return {"ok": False, "error": "door: %s" % e}

    def alive(self):
        return self.name in door.doors()

    def crashes(self):
        return set(glob.glob(os.path.join(self.dir, "crash", "*.txt")))

    def log_size(self):
        try:
            return os.path.getsize(self.log)
        except OSError:
            return 0

    def log_since(self, off):
        try:
            with open(self.log, "rb") as f:
                f.seek(off)
                return f.read().decode("utf-8", "replace").splitlines()
        except OSError:
            return []

    def boot(self):
        """Start the copy minimised, wait for the title, then `direct 1 8` (team brief)."""
        w = os.path.join(self.dir, "LPC.warp")
        if os.path.exists(w):
            os.remove(w)                      # a stale request at boot runs before init and crashes (seen 19:12)
        subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Start-Process -FilePath '%s' -WorkingDirectory '%s' -WindowStyle Minimized" % (
                            os.path.join(self.dir, "LP2DX11.exe"), self.dir)], check=False)
        t = time.time()
        while time.time() - t < 90 and not self.alive():
            time.sleep(1)
        if not self.alive():
            return False
        while time.time() - t < 90:
            s = self.call("status")
            if s.get("scene") in ("aTitle", "aGuide", "aMainMenu"):
                break
            time.sleep(1)
        time.sleep(3)
        with open(w, "w") as f:
            f.write("direct 1 8\n")
        while time.time() - t < 150:
            s = self.call("status")
            if s.get("scene") == "aArea_1_08" and "loading" not in str(s.get("warp", "")):
                time.sleep(3)
                return True
            time.sleep(1)
        return False

    def kill(self):
        s = self.call("status")
        pid = s.get("pid")
        if pid:
            subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
            time.sleep(3)


def mission_points(lpc, stage):
    """Start point, zone centres (continue points / jumps first, spread out) from lpc\\<stage>\\mission.json."""
    p = os.path.join(lpc, stage, "mission.json")
    if not os.path.exists(p):
        return None, []
    m = json.load(open(p, encoding="utf-8"))
    start = m.get("start")
    if isinstance(start, dict):
        start = start.get("pos")
    zs = []
    for z in m.get("hit", []) + m.get("set", []):
        c = z.get("stand") or z.get("centre")
        if not c:
            continue
        score = (2 if z.get("continue") else 0) + (1 if z.get("jump") else 0) + (1 if z.get("objset") or z.get("groups") else 0)
        zs.append((score, "%s%d" % (z["src"][0], z["index"]), c))
    zs.sort(key=lambda t: -t[0])
    pick = []
    for sc, name, c in zs:
        if all(abs(c[0] - q[2][0]) + abs(c[2] - q[2][2]) > 2500 for q in pick):
            pick.append((sc, name, c))
        if len(pick) == 3:
            break
    return start, [(n, c) for _, n, c in pick]


LOG_KINDS = [
    ("not_found", re.compile(r"file not found \(error \d+\): (.*)")),
    ("redirect_failed", re.compile(r"lp1: (\S+ \S+ -> \S+) FAILED")),
    ("table_missing", re.compile(r"(?:redirect|extra|always) table not found: (.*)|table (\S+) not found")),
    ("not_done", re.compile(r"not done here: (.*)")),
    ("stub", re.compile(r"(.*\bstub\b.*)", re.I)),
    ("unsupported", re.compile(r"(.*(?:unsupported|unknown op|not supported|not handled).*)", re.I)),
    ("missing", re.compile(r"(lp1[^:]*: .*missing.*)")),
    ("error", re.compile(r"(.*\b(?:ERROR|MISMATCH|crash report)\b.*)")),
]


def parse_log(lines):
    out = {k: [] for k, _ in LOG_KINDS}
    load = None
    for l in lines:
        body = re.sub(r"^\[[0-9:.]+\] ", "", l)
        m = re.search(r"warp: in .* after ([0-9.]+) s", body)
        if m:
            load = float(m.group(1))
        for k, rx in LOG_KINDS:
            mm = rx.search(body)
            if mm:
                v = next((g for g in mm.groups() if g), body)[:220]
                if v not in out[k]:
                    out[k].append(v)
    return out, load


def tour_stage(cp, stage, a, lpc):
    res = dict(stage=stage, started=time.strftime("%H:%M:%S"))
    crashes0 = cp.crashes()
    off = cp.log_size()
    t0 = time.time()
    r = cp.call("warp", "lp1", stage[1:])
    res["warp_request"] = r.get("status") or r.get("error")
    state = ""
    while time.time() - t0 < 90:
        time.sleep(1)
        if not cp.alive():
            break
        w = cp.call("warp", "status")
        state = json.dumps(w)
        if w.get("ok") and not re.search(r"loading|requested|set-?up|queued|pending", state, re.I) and time.time() - t0 > 2:
            break
    res["warp_status"] = state[:400]
    res["wall_load_s"] = round(time.time() - t0, 1)
    time.sleep(a.settle)
    new_crash = sorted(cp.crashes() - crashes0)
    res["alive"] = cp.alive()
    if new_crash or not res["alive"]:
        res["crash"] = [os.path.basename(c) for c in new_crash]
        if new_crash:
            txt = open(new_crash[-1], encoding="utf-8", errors="replace").read()
            res["crash_head"] = txt[:1200]
        lines = cp.log_since(off)
        res["log"], res["load_s"] = parse_log(lines)
        return res
    st = cp.call("status")
    res["scene"], res["errors_last_60s"] = st.get("scene"), st.get("errors_last_60s")
    res["player"] = cp.call("read", "player")
    start_pt, _ = mission_points(lpc, stage)
    pp = res["player"].get("pos") if isinstance(res["player"], dict) else None
    if pp and start_pt:
        res["start_offset"] = [round(pp[i] - start_pt[i]) for i in range(3)]
        res["fell"] = pp[1] < start_pt[1] - 2500           # below the start after the settle: no floor under you
    ms = cp.call("mission", "status")
    res["mission"] = ms
    res["units"] = cp.call("units")
    shots = []
    if not a.no_shots:
        d = os.path.join(TOUR, stage)
        os.makedirs(d, exist_ok=True)
        cp.call("write", "shot.hideHud", "1")

        def shot(tag):
            time.sleep(1.2)
            s = cp.call("shot")
            p = s.get("file") or s.get("path") or ""
            src = (p if os.path.isabs(p) else os.path.join(cp.dir, p)) if p else ""
            for _ in range(20):
                if src and os.path.exists(src):
                    break
                time.sleep(0.25)
            if src and os.path.exists(src):
                time.sleep(0.8)
                dst = os.path.join(d, "%s.png" % tag)
                shutil.copyfile(src, dst)
                shots.append(dict(tag=tag, file=os.path.relpath(dst, TOUR)))
            else:
                shots.append(dict(tag=tag, error=s.get("error") or "no file %s" % p))

        shot("start")
        pos = (res["player"].get("pos") if isinstance(res["player"], dict) else None) or None
        start, zones = mission_points(lpc, stage)
        base = pos or start
        if base:
            cp.call("freecam", "on")
            x, y, z = base
            cp.call("freecam", "pose", x + 2500, y + 3500, z + 2500, x, y, z, 60)
            shot("overview")
            cp.call("freecam", "off")
            if zones:
                # zone points through the player's own camera: runtime off first, so standing in a zone fires nothing
                cp.call("mission", "off")
                for name, c in zones:
                    cp.call("teleport", c[0], c[1] + 40, c[2])
                    time.sleep(1.5)
                    shot("zone_" + name)
                cp.call("teleport", *base)
                cp.call("mission", "on")
                # `mission on` re-reads the stage as a same-stage reload and queues a teleport to the checkpoint
                # 0.5 s later (+ 1.5 s settle check). mission.cpp keeps that queued teleport across a stage load, so a
                # warp inside that window lands you at THIS stage's checkpoint in the next stage (found 19:3x,
                # reported to the lead). Let it finish before the next warp.
                time.sleep(9)        # teleport +0.5 s, settle +1.5 s, up to 2 retries
        cp.call("write", "shot.hideHud", "0")
    res["shots"] = shots
    lines = cp.log_since(off)
    res["log"], res["load_s"] = parse_log(lines)
    res["log_lines"] = len(lines)
    tps = [tuple(float(v) for v in m.groups()) for m in
           (re.search(r"lp1 mission: teleported to (-?\d+) (-?\d+) (-?\d+)", l) for l in lines[:400]) if m]
    if tps and start_pt and not res.get("jump"):
        res["stale_teleport"] = [list(t) for t in tps if abs(t[0] - start_pt[0]) + abs(t[2] - start_pt[2]) > 1000][:3]
    res["alive_after"] = cp.alive()
    res["crash"] = [os.path.basename(c) for c in sorted(cp.crashes() - crashes0)]
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--copy", default="LP2k")
    ap.add_argument("--stages", default="")
    ap.add_argument("--redo", action="store_true")
    ap.add_argument("--no-shots", action="store_true")
    ap.add_argument("--settle", type=float, default=6.0)
    a = ap.parse_args()
    cp = Copy(a.copy)
    lpc = os.path.join(cp.dir, "nativePC", "lpc")
    stages = ["s" + s.strip().lstrip("sS") for s in a.stages.split(",") if s.strip()] or ["s" + s for s in ORDER]
    os.makedirs(TOUR, exist_ok=True)
    pp = os.path.join(TOUR, "progress.json")
    prog = json.load(open(pp, encoding="utf-8")) if os.path.exists(pp) else {}
    for st in stages:
        if prog.get(st, {}).get("done") and not a.redo:
            continue
        if os.path.exists(STOP):
            print("work\\STOP present: stopping before", st)
            return 3
        if not cp.alive():
            print("booting", cp.name, flush=True)
            if not cp.boot():
                print("boot failed; stopping")
                return 1
        t = time.time()
        res = tour_stage(cp, st, a, lpc)
        res["tour_s"] = round(time.time() - t, 1)
        os.makedirs(os.path.join(TOUR, st), exist_ok=True)
        with open(os.path.join(TOUR, st, "tour.json"), "w", encoding="utf-8") as f:
            json.dump(res, f, indent=1)
        prog[st] = dict(done=True, crash=bool(res.get("crash")) or not res.get("alive", True),
                        load_s=res.get("load_s"), finished=time.strftime("%H:%M:%S"))
        with open(pp + ".tmp", "w", encoding="utf-8") as f:
            json.dump(prog, f, indent=1)
        os.replace(pp + ".tmp", pp)
        lg = res.get("log", {})
        print("%s load %s s, crash %s, not found %d, failed %d, todo %s, shots %d" % (
            st, res.get("load_s"), res.get("crash") or (not res.get("alive", True)), len(lg.get("not_found", [])),
            len(lg.get("redirect_failed", [])), len((res.get("mission") or {}).get("todo", []) or []),
            len(res.get("shots", []))), flush=True)
        if res.get("crash") or not res.get("alive", True):
            cp.kill()
    allr = {}
    for st in ["s" + s for s in ORDER]:
        p = os.path.join(TOUR, st, "tour.json")
        if os.path.exists(p):
            allr[st] = json.load(open(p, encoding="utf-8"))
    with open(os.path.join(TOUR, "tour_all.json"), "w", encoding="utf-8") as f:
        json.dump(allr, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
