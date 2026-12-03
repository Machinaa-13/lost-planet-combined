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

    # ---------------------------------------------------------------- door
    def call(self, cmd, *args, **opts):
        try:
            r = door.call(cmd, *[str(a) for a in args], instance=self.copy, agent=self.agent, **opts)
        except ConnectionError as e:
            raise ScenarioError("door: %s" % e)
        if cmd == "events" and self.speed != 1.0 and isinstance(r, dict):   # Turbo: game time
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
        if self.speed != 1.0 and isinstance(r, dict) and isinstance(r.get("event"), dict):
            self._gt([r["event"]])
        return r

    def events(self, since, kind=None):
        return self._gt(door.events(since, kind, instance=self.copy, agent=self.agent).get("events", [])) \
            if self.speed != 1.0 else door.events(since, kind, instance=self.copy, agent=self.agent).get("events", [])

    def snap(self, name, *targets):
        return door.snap(name, list(targets), instance=self.copy, agent=self.agent)

    def diff(self, name, tol=0.05):
        return door.diff(name, tol, instance=self.copy, agent=self.agent)

    # ---------------------------------------------------------------- time and sampling
    def sleep(self, s):
        """s seconds of game time: wall time at 1x; under run.py --speed it waits on the game clock (time.gameSeconds),
        so it is exact whatever speed the copy really reaches (Turbo 2026-11-29/30: s223 makes ~2x of a 3x ask)"""
        if self.speed == 1.0:
            time.sleep(s)
            return
        g0, w0 = self.gnow(), time.time()
        while time.time() - w0 < 2.0 * s + 10.0:
            left = s - (self.gnow() - g0)
            if left <= 0:
                return
            time.sleep(min(0.05, max(0.005, left / (2.0 * self.speed))))

    def sample(self, fn, seconds, every=0.05):
        """[(t, fn())] for `seconds` of game time (wall time at 1x; t = game seconds on the game clock under --speed)"""
        out, t0 = [], time.time()
        if self.speed == 1.0:
            while time.time() - t0 < seconds:
                out.append((time.time() - t0, fn()))
                time.sleep(every)
            return out
        g0 = self.gnow()
        while time.time() - t0 < 2.0 * seconds + 10.0:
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
