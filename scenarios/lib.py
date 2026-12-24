"""Scenario helpers (Probe, 2026-11-06). A scenario is a .py file with NAME, optional NEEDS / XFAIL / TAGS, and
run(s): it drives one game copy through the dev door with the helpers on `s` and records checks.

    NAME = "post tap capture"
    NEEDS = "dev"                    # where it plays: "dev" (the dev room), "lp1 104", "lp2 1 1", or None (anywhere)
    XFAIL = "DataPostHold not built" # optional: a known failure; FAIL counts as XFAIL, PASS as XPASS (both exit 0)
    def run(s):
        s.warp("dev"); s.party(False)
        t = s.measure(...)
        s.check("captured in time", t < 9.5, t=t, want="< 9.5 s")

Everything goes through work\\door\\door.py (door.call / wait_for / wait_load / wait_event / snap / diff): no keys, no
focus, never Chris's game\\LP2. Details: work\\scenarios\\README.md.
"""
import math
import os
import sys
import time

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "door"))
import door  # noqa: E402


class ScenarioError(Exception):
    pass


class S:
    """What a scenario's run(s) gets: door helpers bound to one copy and agent, plus checks and numbers."""

    def __init__(self, copy, agent="scenario", log=print):
        self.copy, self.agent, self.log = copy, agent, log
        self.checks = []      # (name, ok, details)
        self.numbers = {}
        self.undo_ids = []    # door change ids to undo at the end (s.write(..., keep=False))
        self.cleanups = []    # callables run at the end
        self.warps = []       # Runner 2026-11-28: what each LP1 warp was ("lp1 223: on s223 at checkpoint h31 -> mission start")
        # Turbo 2026-11-29: run.py --speed x runs a SPEED_OK scenario under the door's `time speed x` (fixed game step,
        # x times as fast where the PC keeps up). Then s.sleep / s.sample count GAME seconds, and every event's "t"
        # is its game time ("gt"; the wall time stays in "wt"), so the scenario's numbers mean the same at 1x and 3x.
        self.speed = 1.0
        # Turbo3 2026-12-23: a GAME_CLOCK = True scenario runs under `time speed 1` (fixed step at normal speed): the
        # same game time everywhere as under --speed, so a busy PC only makes it take longer, never measure differently
        self.fixed = False
        # Turbo2 2026-12-02: wall seconds spent in warps (stage loads + the LP1 checkpoint settle), for run.py's
        # per-scenario phases (where scenario time goes: loading vs the test itself)
        self.warp_s = 0.0
        self.warp_times = []  # [(where, seconds)]
        self.start_info = None  # Turbo2: what s.start() did (cold / loaded from a save-state)

    # ---------------------------------------------------------------- door
    def call(self, cmd, *args, **opts):
        try:
            r = door.call(cmd, *[str(a) for a in args], instance=self.copy, agent=self.agent, **opts)
        except ConnectionError as e:
            raise ScenarioError("door: %s" % e)
        if cmd == "events" and self.fixed and isinstance(r, dict):   # Turbo: game time
            self._gt(r.get("events"))
        return r

    def _gt(self, evs):
        """Turbo 2026-11-29: under --speed, an event's t = its game time gt (wall time kept as wt)."""
        for e in evs or []:
            if isinstance(e, dict) and "gt" in e and "wt" not in e:
                e["wt"] = e.get("t")
                e["t"] = e["gt"]
        return evs

    def gnow(self):
        """game seconds since the door opened (time.gameSeconds; Turbo 2026-11-29) - the clock to time things with
        when the scenario may run under --speed"""
        return float(self.read("time.gameSeconds"))

    def ok(self, cmd, *args, **opts):
        """call, and raise if the answer isn't ok"""
        r = self.call(cmd, *args, **opts)
        if not r.get("ok"):
            raise ScenarioError("%s %s: %s" % (cmd, " ".join(str(a) for a in args), r.get("error", r)))
        return r

    def read(self, target, default=None):
        """a field, struct path (player.mLife, unit:u17.mPos, @g_sCamera.mPause) or raw @addr:type -> value"""
        r = self.call("read", target)
        if not r.get("ok"):
            if default is not None:
                return default
            raise ScenarioError("read %s: %s" % (target, r.get("error")))
        return r.get("value", r)

    def write(self, target, value, unsafe=False, undo=True):
        """write a field / path (paths and raw addresses need unsafe=True); undone at the end unless undo=False"""
        r = self.ok("write", target, value, **({"unsafe": True} if unsafe else {}))
        if undo and r.get("undoable"):
            self.undo_ids.append(r.get("id"))
        return r

    def ini(self, key, value):
        """write ini:Section.Key for this run (undone at the end)"""
        return self.write("ini:" + key, value)

    def player(self):
        # Fix2 2026-11-30: the door's player comes from the gameplay camera, which is missing for single frames now and
        # then (Rewind: 120-fps copies, event cameras; roll_feel_lp1 died on one right after a teleport). Retry up to
        # 3 s before calling it gone, as teleport() does.
        t0 = time.time()
        while True:
            r = self.call("read", "player")
            if r.get("available") or time.time() - t0 > 3.0:
                break
            time.sleep(0.1)
        if not r.get("available"):
            raise ScenarioError("no player: %s" % r.get("why"))
        return r

    def pos(self):
        return self.player()["pos"]

    def teleport(self, x, y, z, settle=0.0):
        # Squad10 2026-11-30: the door finds "player" through the control camera only while it updated in the last
        # 0.5 s (rb::CameraIfFresh); a frame stall on a busy PC (trains: several copies, CPU 100 %, 0.5-3 s spikes in
        # LPC.log) refused teleports ("not available now (player)"). Retry for up to 5 s.
        for i in range(21):
            r = self.call("teleport", "%.1f" % x, "%.1f" % y, "%.1f" % z)
            if r.get("ok") or "not available now" not in str(r.get("error", "")) or i == 20:
                break
            self.sleep(0.25)
        if not r.get("ok"):
            raise ScenarioError("teleport %.1f %.1f %.1f: %s" % (x, y, z, r.get("error", r)))
        if settle:
            self.sleep(settle)

    def units(self, *args):
        return self.ok("units", *(args or ("list",)))["units"]

    def lp1_where(self):
        """(stage, checkpoint 'from', mission) of the LP1 mission runtime now, ("", "", None) when none is loaded"""
        st = self.call("mission", "status")
        if not st.get("ok", True) or st.get("error"):
            return "", "", None
        stage = st.get("stage") or ""
        cp = st.get("checkpoint") or {}
        frm = (cp.get("from") or "") if cp.get("valid") and cp.get("stage") == stage else ""
        return ("" if stage == "(none)" else stage), frm, st.get("mission")

    def warp(self, where, timeout=60.0, fresh=None, demos=False):
        """'dev' / 'dev 104' / 'lp1 104' / 'lp2 1 1'; waits for the load (warp done + your character readable).

        LP1 stages (Runner 2026-11-28, after Flow4's fresh=True 2026-11-26). A plain warp to the LP1 stage you are on is
        LP1's checkpoint Retry (flags restored from the checkpoint, groups awake at it stay spent), not a mission start:
        a scenario after one that left s223 at h31 got 13/23 carried, the doors shut, the squad asleep.
          fresh=None (default): a mission start whenever the warp would otherwise reload a checkpoint (you are on that
                 stage and its checkpoint is there; or the load turns out a reload anyway, checkpoint "arrival from
                 reload of <stage> (retry)": then it is sent again fresh). Any other warp is left as it is (another mission = a start; a stage of the mission
                 you are in = its flags carried, as LP1's stage jumps).
          fresh=True: always a mission start (door 'mission fresh' first).
          fresh=False: never: the warp is LP1's checkpoint Retry when you are on that stage (continue / retry tests).
          demos=False (default): an LP1 mission start from this warp plays no opening cut-scenes (s223's d22x06 /
                 d22x00; door 'mission demo nointro', one shot for this load), so a scenario starts in the same state
                 first after a copy start or after another s223 scenario. demos=True: they play as for a player.
        Each LP1 warp is logged ("warp lp1 223: on s223 at checkpoint h31 -> mission start") and kept in self.warps."""
        if getattr(self, "needs_state", None) and self.needs_state == where:   # Turbo2: run.py START_STATE
            self.needs_state = None
            return self.start("needs " + where, lambda s_: s_.warp(where, timeout, fresh, demos))
        t_w0 = time.time()
        try:
            return self._warp(where, timeout, fresh, demos)
        finally:
            dt = time.time() - t_w0
            self.warp_s += dt
            self.warp_times.append((where, round(dt, 2)))

    def _warp(self, where, timeout, fresh, demos):
        p = where.split()
        a = ["dev"] + p[1:] if p[0] == "dev" else p
        lp1 = p[0] == "lp1" and len(p) >= 2
        want = ("s%d" % int(p[1])) if lp1 and p[1].isdigit() else ""
        note = None
        if lp1:
            stage, frm, _ = self.lp1_where()
            retry = bool(want) and stage == want and bool(frm)
            if fresh or (fresh is None and retry):
                self.ok("mission", "fresh")
                note = ("on %s at checkpoint %s -> mission start" % (stage, frm)) if retry else "mission start (fresh=True)"
            elif retry:
                note = "on %s at checkpoint %s -> LP1 Retry (fresh=False)" % (stage, frm)
            else:
                note = "from %s" % (stage or "no LP1 stage")
            if not demos:
                self.call("mission", "demo", "nointro")   # an older build answers an error: harmless
        seq = self.event_seq()
        self.ok("warp", *a)
        w = door.wait_load(timeout=timeout, instance=self.copy, agent=self.agent)
        if not w.get("ok"):
            raise ScenarioError("warp %s: %s" % (where, w.get("error")))
        if lp1 and fresh is None and "mission start" not in note and "(retry)" in self.lp1_where()[1]:
            # the runtime took it as a checkpoint reload after all (its checkpoint now reads "arrival from reload of
            # <stage> (retry): ..."; mission.cpp OnStageLoaded): once more, fresh
            note += "; the load was a checkpoint reload: again fresh"
            self.ok("mission", "fresh")
            if not demos:
                self.call("mission", "demo", "nointro")
            seq = self.event_seq()
            self.ok("warp", *a)
            w = door.wait_load(timeout=timeout, instance=self.copy, agent=self.agent)
            if not w.get("ok"):
                raise ScenarioError("warp %s: %s" % (where, w.get("error")))
        if lp1:
            self.log("    warp %s: %s" % (where, note))
            self.warps.append("%s: %s" % (where, note))
        if p[0] == "lp1":
            # the LP1 mission runtime puts you on the checkpoint ~0.2 s after the load and checks again 1.5 s later
            # ("you moved N cm from the checkpoint after the teleport: again"): a teleport before that is undone
            t = self.wait_event("lp1_log", since=seq, timeout=4, text="teleported to*")
            if t.get("ok"):
                self.sleep(2.0)
        return w

    def start(self, key, setup, settle=1.0):
        """Turbo2 2026-12-02: a declared start state (save-state start). setup(s) brings the game there the slow way
        (warp, mission fresh, walk to the spot ...). The first scenario that starts here on this copy's game saves it
        (door `state save start_<key>`, Rewind); a later scenario with the same key loads it (`state load`) instead
        of running setup again - while the copy still runs the same game process, the same lpc_game.dll and the same
        area instance (Rewind's states never survive a stage change: a load after one is refused -> setup runs cold).
        Index: game\\<copy>\\LPC.startstates.json (pid + module stamp per key). run.py --start-mode cold (env
        LPC_START_MODE=cold) always runs setup; `check` runs the scenario cold, then again from the state, and
        compares (scenarios\\startcheck.py). Use it only where the scenario's checks don't depend on what a state load
        leaves out (notes\\door.md "Rewind": AI brains, mission.cpp's woken-group set / radio timers, break states)."""
        mode = os.environ.get("LPC_START_MODE", "cache")
        name = "start_" + "".join(c if c.isalnum() else "_" for c in key)[:40]
        idx_p = os.path.join(ROOT, "game", self.copy, "LPC.startstates.json")
        stamp = _game_stamp(self.copy)
        t0 = time.time()
        info = {"key": key, "how": "cold", "stamp": stamp}
        if mode == "cache" and stamp:
            ent = _read_json(idx_p).get(key)
            if ent and ent.get("stamp") == stamp:
                r = self.call("state", "load", name)
                if r.get("ok"):
                    self.sleep(settle)
                    info.update(how="loaded", s=round(time.time() - t0, 2), saved_s=ent.get("setup_s"),
                                answer={k: r.get(k) for k in ("units", "killed", "recreated", "hash") if k in r})
                    self.start_info = info
                    self.log("    start %s: loaded save-state %s (%.1f s; cold setup took %.1f s)" % (
                        key, name, info["s"], ent.get("setup_s") or 0))
                    return info
                info["load_refused"] = str(r.get("error"))[:160]
        setup(self)
        info["s"] = round(time.time() - t0, 2)
        if stamp:   # saved in every mode (cold too: run.py --start-mode check runs cold first, then from the save)
            r = self.call("state", "save", name)
            if r.get("ok"):
                idx = _read_json(idx_p)
                idx[key] = {"stamp": stamp, "name": name, "setup_s": info["s"], "at": time.strftime("%H:%M:%S"),
                            "units": r.get("units")}
                _write_json(idx_p, idx)
                info["saved"] = name
        self.start_info = info
        self.log("    start %s: cold setup %.1f s%s%s" % (key, info["s"], ", saved as %s" % name if info.get("saved")
                                                       else "", " (load refused: %s)" % info["load_refused"]
                                                       if info.get("load_refused") else ""))
        return info

    def settle(self, timeout=90.0):
        """WarpSafe 2026-11-30: wait until LP2 has finished changing area (door.wait_settled: no switch pending, nothing
        still loading, no warp queued / held / loading, for 0.5 s). Use it after anything that starts an area change
        without a warp of ours (a chapter end's NEXT LEVEL, LP2's restart): the scene name moves to the new area at once,
        the load goes on for 1-2 s. run.py calls it before every scenario."""
        return door.wait_settled(timeout=timeout, instance=self.copy, agent=self.agent)

    def party(self, on):
        return self.call("party", "on" if on else "off")

    def time(self, *args):
        return self.ok("time", *args)

    def pause(self):
        return self.time("pause")

    def resume(self):
        return self.time("resume")

    def step(self, n=1, dt=None):
        return self.time("step", n, *([dt] if dt is not None else []))

    def shot(self):
        return self.ok("shot").get("file")

    def wait(self, target, op, value, timeout=30.0, every=0.1):
        r = door.wait_for(target, op, value, timeout=timeout, every=every, instance=self.copy, agent=self.agent)
        return r

    def wait_frames(self, n, timeout=30.0):
        v = self.read("time.frames")
        return self.wait("time.frames", ">=", v + n, timeout=timeout)

    def event_seq(self):
        return door.event_seq(self.copy, self.agent)

    def wait_event(self, kind, since=None, timeout=30.0, **match):
        r = door.wait_event(kind, match or None, since=since, timeout=timeout, instance=self.copy, agent=self.agent)
        if self.fixed and isinstance(r, dict) and isinstance(r.get("event"), dict):
            self._gt([r["event"]])
        return r

    def events(self, since, kind=None):
        # Squad13 2026-12-03: with `since` the door returns at most 200 events per call (oldest first, "more" / "next");
        # read every page. Only the first 200 came back before: s223_ge_moves lost its turn lines (logged after 200
        # earlier lp1_log lines once the squad patrols / braces logged more) and failed the train.
        r = door.events(since, kind, instance=self.copy, agent=self.agent)
        ev = list(r.get("events", []))
        pages = 0
        while since is not None and r.get("more") and r.get("next") is not None and pages < 200:
            pages += 1
            r = door.events(r["next"], kind, instance=self.copy, agent=self.agent)
            ev += r.get("events", [])
        return self._gt(ev) if self.fixed else ev

    def snap(self, name, *targets):
        return door.snap(name, list(targets), instance=self.copy, agent=self.agent)

    def diff(self, name, tol=0.05):
        return door.diff(name, tol, instance=self.copy, agent=self.agent)

    # ---------------------------------------------------------------- time and sampling
    def sleep(self, s):
        """s seconds of game time: wall time at 1x; under run.py --speed or with GAME_CLOCK it waits on the game clock (time.gameSeconds),
        so it is exact whatever speed the copy really reaches (Turbo 2026-11-29/30: s223 makes ~2x of a 3x ask)"""
        if not self.fixed:
            time.sleep(s)
            return
        g0, w0 = self.gnow(), time.time()
        while time.time() - w0 < 5.0 * s + 10.0:   # (a busy PC under GAME_CLOCK: 0.2x still gets there)
            left = s - (self.gnow() - g0)
            if left <= 0:
                return
            time.sleep(min(0.05, max(0.005, left / (2.0 * self.speed))))

    def sample(self, fn, seconds, every=0.05):
        """[(t, fn())] for `seconds` of game time (wall time at 1x; t = game seconds on the game clock under --speed)"""
        out, t0 = [], time.time()
        if not self.fixed:
            while time.time() - t0 < seconds:
                out.append((time.time() - t0, fn()))
                time.sleep(every)
            return out
        g0 = self.gnow()
        while time.time() - t0 < 5.0 * seconds + 10.0:
            g = self.gnow() - g0
            if g >= seconds:
                break
            out.append((g, fn()))
            time.sleep(every / self.speed)
        return out

    # ---------------------------------------------------------------- results
    def number(self, name, value, unit=""):
        self.numbers[name] = (round(value, 3) if isinstance(value, float) else value, unit)
        return value

    def check(self, name, cond, **details):
        self.checks.append((name, bool(cond), details))
        self.log("    %s %s %s" % ("ok  " if cond else "FAIL", name,
                                    " ".join("%s=%s" % (k, _fmt(v)) for k, v in details.items())))
        return bool(cond)

    def solo_factor(self):
        """MissionDiff 2026-12-02 (lead): test copies take Chris's [Rules] Lp1Partners=On (ini_sync), so Akfix's co-op
        factor gives LP1-stage enemies x1.75 life (3 bots) even with the partners parked: s223_akrid_entrance and
        m01_hits_to_kill failed, squad timings drifted. run.py forces the solo factor (`mission tough humans 1 bots 0`)
        before every scenario that doesn't say PARTNERS = True, and `auto` again at its end (last cleanup)."""
        r = self.call("mission", "tough", "humans", 1, "bots", 0)
        if r.get("ok"):
            self.cleanups.insert(0, lambda: self.call("mission", "tough", "auto"))
        return bool(r.get("ok"))

    def finish(self):
        for f in reversed(self.cleanups):
            try:
                f()
            except Exception as e:  # noqa: BLE001
                self.log("    cleanup: %s" % e)
        for cid in reversed(self.undo_ids):
            r = self.call("undo", cid)
            if not r.get("ok"):
                self.log("    undo #%s: %s" % (cid, r.get("error")))
        self.undo_ids = []


def _read_json(p):
    import json
    try:
        with open(p, encoding="utf-8") as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except (OSError, ValueError):
        return {}


def _write_json(p, d):
    import json
    tmp = p + ".tmp"
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(d, f, indent=1)
        os.replace(tmp, p)
    except OSError:
        pass


def _game_stamp(copy):
    """Turbo2: which game process + code a copy runs now: 'pid:<n> mod:<lpc_game.dll mtime> dll:<dinput8 mtime>'
    (a save-state lives in that process only; a module swap or restart makes it a new stamp). None if unknown."""
    try:
        st = door.call("status", instance=copy, agent="scenario")
    except ConnectionError:
        return None
    pid = st.get("pid")
    g = os.path.join(ROOT, "game", copy)
    parts = ["pid:%s" % pid if pid else "pid:?"]
    for f in ("lpc_game.dll", "dinput8.dll"):
        try:
            parts.append("%s:%d" % (f, int(os.path.getmtime(os.path.join(g, f)))))
        except OSError:
            pass
    if not pid:   # door status without a pid (older build): the process list
        try:
            import subprocess
            out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq LP2DX11.exe", "/FO", "CSV", "/NH"],
                                 capture_output=True, text=True).stdout
            parts[0] = "procs:%d" % len(out.splitlines())
        except OSError:
            return None
    return " ".join(parts)


def _fmt(v):
    if isinstance(v, float):
        return "%.3g" % v if abs(v) < 1000 else "%.0f" % v
    if isinstance(v, (list, tuple)) and v and all(isinstance(x, float) for x in v):
        return "[" + ",".join("%.1f" % x for x in v) + "]"
    return str(v)


def dist(a, b):
    return math.dist(a[:3], b[:3])


def horiz(a, b):
    return math.hypot(a[0] - b[0], a[2] - b[2])


def yaw_deg(dx, dz):
    return math.degrees(math.atan2(dx, dz))


def wrap(a):
    while a > 180:
        a -= 360
    while a < -180:
        a += 360
    return a
