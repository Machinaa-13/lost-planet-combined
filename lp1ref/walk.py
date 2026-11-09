#!/usr/bin/env python3
r"""Walking tests: walk a stage's route on foot in our build and in real LP1, same way, same pace (Walker 2026-11-08).

    python work\lp1ref\walk.py <stage> [<stage> ...] --side ours|lp1|both [--copy LP2n] [--lp1 LP1r]
                               [--legs all|route|spots|0,3,7-9] [--agent walker]
    python work\lp1ref\walk.py <stage> ... --side report        -> work\scratch\walk\<stage>\summary.md + trace PNGs
    python work\lp1ref\walk.py report <stage> ...               -> also notes\walk-report.md (all stages given)
    python work\lp1ref\walk.py baseline <stage> ...             -> routes\<stage>.lp1.json (LP1's times, for scenarios)

Why: most bugs Chris found (blocked passages, invisible walls, too-high snow, AI stuck) passed tests that teleport. Here
the player WALKS: W held, steered toward the route (pure pursuit, 2.5 m look-ahead), never teleported along a leg.
  - ours: door `dev.keys` 1 (W) + `dev.turn` (deg/s, camera yaw = atan2(dx, dz) goes down for +) and `dev.turnY` to
    aim; jump / roll / grapple = `rc.press` 5 / 4 / 6. God + notarget on, partners parked (`party off`).
  - LP1: lp1door `hold 0x11 1` (W) + `mouse dx dy` (injected mouse counts, calibrated at the start: deg/s per count)
    or, if LP1's camera doesn't move with the mouse, `face <yaw> reset` (facing + camera behind, position untouched);
    jump Space (0x39), roll L-Ctrl (0x1D), grapple C (0x2E) = LP1's default keys (sPlanetPad +0x998 table 0x00C6B7E8:
    HM_JUMP VK_SPACE, HM_ANCHOR 'C', HM_SQUAT VK_LCONTROL). God + notarget on.
Routes: work\lp1ref\routes\<stage>.json from walkroute.py (the mission's path on the nav mesh + known trouble spots).
Per leg it records every 0.1 s position / time / progress along the route, and:
  - stuck = less than 50 cm of progress in 3 s: one jump to get free, then 3 s more = stuck (leg ends there);
  - fell = more than 4 m below the route where no drop is planned; died = life 0 / player_died event;
  - off route = farthest distance from the route polyline.
A leg that doesn't reach its end is followed by a teleport to the next leg's start (recorded). Spot legs always start
with a teleport to their own start. Output: work\scratch\walk\<stage>\ours.json / lp1.json, summary.md, trace.png
(top-down: nav mesh grey, route blue, LP1 green, ours orange, stuck red, falls purple) and one crop per flagged leg.
Rules: one LP1 at a time per copy (lp1door claims it), never while Chris's game\LP2 runs, never real input (the
door's injected keys / mouse only), stop cleanly between legs when work\STOP exists.
"""
import argparse
import json
import math
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(WORK, "door"))
import lp1door as L  # noqa: E402
import door as D     # noqa: E402

OUTROOT = os.path.join(ROOT, "work", "scratch", "walk")
ROUTES = os.environ.get("WALK_ROUTES") or os.path.join(HERE, "routes")   # another routes folder: env WALK_ROUTES
STOPFILE = os.path.join(ROOT, "work", "STOP")
TICK = 0.1
LOOKAHEAD = 250.0
NEAR_END = 110.0
STUCK_S, STUCK_CM = 3.0, 50.0
FALL_CM = 400.0
LP1_KEYS = {"forward": "0x11", "jump": "0x39", "roll": "0x1D", "grapple": "0x2E"}
OURS_PRESS = {"roll": 4, "jump": 5, "grapple": 6}


def wrap(a):
    return (a + 180.0) % 360.0 - 180.0


def yaw_to(p, q):
    return math.degrees(math.atan2(q[0] - p[0], q[2] - p[2]))


def pitch_to(p, q):
    return math.degrees(math.atan2(q[1] - p[1], math.hypot(q[0] - p[0], q[2] - p[2])))


def hd(a, b):
    return math.hypot(a[0] - b[0], a[2] - b[2])


def cam_angles(cam):
    p, t = cam["pos"], cam["target"]
    return yaw_to(p, t), pitch_to(p, t)


class Stop(Exception):
    pass


def check_stop():
    if os.path.exists(STOPFILE):
        raise Stop("work\\STOP")


# ---------------------------------------------------------------- the two games
class Ours:
    name = "ours"

    def __init__(self, copy, agent):
        self.copy, self.agent = copy, agent
        self.turn = self.turnY = None
        self.keys = None

    def c(self, *a):
        for k in range(20):   # a busy copy's pipe can be missing for a moment between instances: retry for ~5 s
            try:
                return D.call(*[str(x) for x in a], instance=self.copy, agent=self.agent)
            except ConnectionError:
                if k == 19:
                    raise
                time.sleep(0.25)

    def w(self, field, v):
        return self.c("write", field, v)

    def load(self, stage):
        check_stop()
        if L.chris_running():
            pass   # ours may run while Chris plays (our own copy); only LP1 may not
        seq = self.c("events", "seq")["next"]
        a = self.c("warp", "lp1", stage[1:])
        if not a.get("ok"):
            raise RuntimeError("ours: warp: %s" % a)
        t0 = time.time()
        while time.time() - t0 < 90:
            ev = self.c("events", "since", seq, "--kind", "lp1_stage_loaded").get("events", [])
            if any(e.get("stage") == stage for e in ev):
                break
            time.sleep(0.5)
        else:
            raise RuntimeError("ours: %s did not load" % stage)
        time.sleep(4.0)   # the mission runtime puts you on the checkpoint and checks again ~1.5 s later
        self.skip_demos(20.0)   # s223's fresh start plays LP1's d22x06 + d22x00 (5 min): LP1 is Esc-skipped too
        self.c("cheat", "god", "on")
        self.c("cheat", "notarget", "on")
        self.c("party", "off")
        self.seq = self.c("events", "seq")["next"]
        self.stage = stage

    def demo_busy(self):
        """an LP1 cut-scene of ours is playing (or fading): skip it (door `mission demo skip`); True if one was"""
        r = self.c("mission", "demo")
        if r.get("ok") and r.get("state") not in (None, "idle"):
            if r.get("state") == "playing":
                self.c("mission", "demo", "skip")
            return True
        return False

    def skip_demos(self, quiet_s):
        """until no demo has run for quiet_s seconds (the flow queues the next one right after a skip)"""
        t0 = last = time.time()
        while time.time() - last < quiet_s and time.time() - t0 < 120:
            if self.demo_busy():
                last = time.time()
            time.sleep(0.5)
        time.sleep(1.0)

    def state(self):
        p = self.c("read", "player")
        if not p.get("available"):
            return None
        cam = self.c("read", "camera")
        life = self.c("read", "player.mLife").get("value")
        yaw, pitch = cam_angles(cam) if cam.get("pos") else (0.0, 0.0)
        return {"pos": p["pos"], "yaw": yaw, "pitch": pitch, "life": life}

    def events(self):
        r = self.c("events", "since", self.seq, "--kind", "player_died,lp1_stage_loaded,player_respawned")
        ev = r.get("events", [])
        if ev:
            self.seq = ev[-1]["seq"] + 1
        return ev

    def steer(self, err, pitch_err=None):
        v = max(-200.0, min(200.0, -err * 3.0))
        if self.turn is None or abs(v - self.turn) > 2.0 or (v == 0) != (self.turn == 0):
            self.w("dev.turn", round(v, 1))
            self.turn = v
        vy = 0.0 if pitch_err is None else max(-150.0, min(150.0, -pitch_err * 3.0))
        if self.turnY is None or abs(vy - self.turnY) > 2.0 or (vy == 0) != (self.turnY == 0):
            self.w("dev.turnY", round(vy, 1))
            self.turnY = vy

    def forward(self, on):
        if self.keys != on:
            self.w("dev.keys", 1 if on else 0)
            self.keys = on

    def press(self, what):
        return self.w("rc.press", OURS_PRESS[what])

    def hanging(self):
        """on the anchor wire (uCharacter mStatus 0x800000, LP2's hang): a teleport doesn't take you off it"""
        v = self.c("read", "player.mStatus").get("value")
        return bool(v) and bool(int(v) & 0x800000)

    def describe(self):
        v = self.c("read", "player.mStatus").get("value")
        return {"mStatus": "0x%X" % int(v) if v is not None else None, "on_wire": bool(v) and bool(int(v) & 0x800000)}

    def teleport(self, p):
        for _ in range(3):   # let go of the wire first (the grapple key again), else the wire pulls you back
            if not self.hanging():
                break
            self.press("grapple")
            time.sleep(1.0)
        self.c("teleport", "%.1f" % p[0], "%.1f" % (p[1] + 30), "%.1f" % p[2])
        time.sleep(1.0)

    def release(self):
        for f in ("dev.keys", "dev.turn", "dev.turnY"):
            try:
                self.w(f, 0)
            except Exception:  # noqa: BLE001
                pass
        self.turn = self.turnY = self.keys = None


class Lp1:
    name = "lp1"

    def __init__(self, instance, agent):
        L.set_instance(instance)
        self.agent = agent
        os.environ["LPC_AGENT"] = agent
        self.mode = None      # "mouse" (gain deg/s per count) or "face"
        self.gain = self.gainY = 0.0
        self.dx = self.dy = None
        self.keys = None
        self.last_face = 0.0

    def load(self, stage):
        check_stop()
        L.guard()
        if L.door_open() and not L.mine(self.agent):
            raise RuntimeError("LP1 %s runs for someone else (%s)" % (L.INSTANCE, L.owner()))
        # lp1safe allows at most 1800 s per LP1 start: a fresh LP1 for each stage once 20 min are used
        if L.door_open() and time.time() - getattr(self, "started", 0) > 1200:
            L.stop()
        if not L.door_open():
            L.start(1800, agent=self.agent)
            self.started = time.time()
            L.newgame(stage=stage)
        else:
            st = L.status()
            if not L.in_gameplay(st):
                st = L.wait_gameplay(None, timeout=90, keys=True)
            if st.get("stage") != stage:
                L.warp(stage)
        time.sleep(2.0)
        L.call("god", "on")
        L.call("notarget", "on")
        self.seq = L.call("events", "seq")["seq"]
        self.stage = stage
        if self.mode is None:
            self.calibrate()

    def calibrate(self):
        """how far LP1's camera turns per injected mouse count (deg/s per count read each frame)"""
        L.call("camreset")
        time.sleep(0.8)
        out = {}
        for axis in ("x", "y"):
            s0 = self.state()
            a = L.call("mouse", 8, 0) if axis == "x" else L.call("mouse", 0, 8)
            t0 = time.time()
            time.sleep(0.6)
            s1 = self.state()
            L.call("mouse", 0, 0)
            dt = time.time() - t0
            r = L.call("mouse")
            d = wrap(s1["yaw"] - s0["yaw"]) if axis == "x" else s1["pitch"] - s0["pitch"]
            out[axis] = d / (8 * dt)
            out["reads_" + axis] = r.get("reads")
            time.sleep(0.4)
            # back where it was
            L.call("mouse", -8, 0) if axis == "x" else L.call("mouse", 0, -8)
            time.sleep(0.6)
            L.call("mouse", 0, 0)
        self.gain, self.gainY = out["x"], out["y"]
        self.mode = "mouse" if abs(self.gain) > 0.05 else "face"
        self.calib = dict(out, mode=self.mode)
        print("lp1: mouse calibration %s" % self.calib, flush=True)

    def demo_busy(self):
        """LP1 left gameplay (a demo / result screen from a zone): back into gameplay the way a player does (Esc)"""
        st = L.status()
        if L.in_gameplay(st):
            # LP1's tutorial hint screens (uIdExposition00, line 26) pause the unit lines until A: Enter, as a player
            # (uIdExposition00 always exists; while it shows a page, the unit lines 0..24 are paused)
            lines = L.call("lines").get("lines", [])
            hint = any(x.get("paused") and x.get("line", 99) <= 24 and x.get("count") for x in lines)
            if hint and not L.call("time", "status").get("paused"):
                L.call("key", "0x1C", 6)
                time.sleep(1.0)
                return True
            return False
        try:
            L.wait_gameplay(None, timeout=60, settle=1.0, keys=True)
        except TimeoutError:
            pass
        return True

    def state(self):
        st = L.status()
        p = st.get("player")
        if not p:
            return None
        cam = st.get("camera") or {}
        yaw, pitch = cam_angles(cam) if cam.get("pos") else (p.get("yaw", 0.0), 0.0)
        return {"pos": p["pos"], "yaw": yaw, "pitch": pitch, "life": p.get("life"), "stage": st.get("stage"),
                "act": p.get("act")}

    def events(self):
        r = L.call("events", "since", self.seq, "--kind", "player_died,player_respawned,teleport")
        ev = r.get("events", [])
        if ev:
            self.seq = ev[-1]["seq"] + 1
        return [e for e in ev if e.get("kind") != "teleport"]

    def describe(self):
        p = (L.status().get("player") or {})
        return {"act": p.get("act")}

    def steer(self, err, pitch_err=None, want_yaw=None):
        if self.mode == "face":
            if want_yaw is not None and abs(err) > 4 and time.time() - self.last_face > 0.3:
                L.call("face", "%.1f" % want_yaw, "reset")
                self.last_face = time.time()
            return
        rate = max(-200.0, min(200.0, -err * 3.0))          # same controller as ours (deg/s)
        dx = int(round(-rate / self.gain)) if self.gain else 0   # gain: camera yaw change per count per second
        dx = max(-60, min(60, dx))
        dy = 0
        if pitch_err is not None and abs(self.gainY) > 0.05:
            ry = max(-150.0, min(150.0, pitch_err * 3.0))
            dy = max(-60, min(60, int(round(ry / self.gainY))))
        if (dx, dy) != (self.dx, self.dy):
            L.call("mouse", dx, dy)
            self.dx, self.dy = dx, dy

    def forward(self, on):
        if self.keys != on:
            L.call("hold", LP1_KEYS["forward"], 1 if on else 0)
            self.keys = on

    def press(self, what):
        return L.call("key", LP1_KEYS[what], 6)

    def teleport(self, p, yaw=None):
        L.call("teleport", "%.1f" % p[0], "%.1f" % (p[1] + 30), "%.1f" % p[2], *(["%.1f" % yaw] if yaw is not None else []))
        time.sleep(1.0)
        L.call("camreset")
        time.sleep(0.5)

    def release(self):
        for a in (("hold", LP1_KEYS["forward"], 0), ("mouse", 0, 0)):
            try:
                L.call(*a)
            except Exception:  # noqa: BLE001
                pass
        self.dx = self.dy = self.keys = None


# ---------------------------------------------------------------- the walk
class Path:
    def __init__(self, pts):
        self.p = [tuple(x) for x in pts]
        self.cum = [0.0]
        for a, b in zip(self.p, self.p[1:]):
            self.cum.append(self.cum[-1] + hd(a, b))
        self.L = self.cum[-1]

    def project(self, q, k0=0, span=4):
        """(segment, along-path cm, lateral cm) of the nearest point on segments k0 .. k0+span"""
        best = None
        for k in range(max(0, k0 - 1), min(len(self.p) - 1, k0 + span)):
            a, b = self.p[k], self.p[k + 1]
            dx, dz = b[0] - a[0], b[2] - a[2]
            l2 = dx * dx + dz * dz
            t = 0.0 if l2 < 1e-6 else max(0.0, min(1.0, ((q[0] - a[0]) * dx + (q[2] - a[2]) * dz) / l2))
            x, z = a[0] + dx * t, a[2] + dz * t
            d = math.hypot(q[0] - x, q[2] - z)
            if best is None or d < best[2]:
                best = (k, self.cum[k] + t * math.sqrt(l2), d, a[1] + (b[1] - a[1]) * t)
        if best is None:
            return 0, 0.0, hd(q, self.p[0]), self.p[0][1]
        return best

    def at(self, s):
        s = max(0.0, min(self.L, s))
        for k in range(len(self.p) - 1):
            if self.cum[k + 1] >= s:
                a, b = self.p[k], self.p[k + 1]
                L = self.cum[k + 1] - self.cum[k]
                t = 0.0 if L < 1e-6 else (s - self.cum[k]) / L
                return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))
        return self.p[-1]


def aim_and_grapple(side, aim, log):
    """stand, turn yaw + pitch onto the aim point, press grapple, wait for the rise; {ok, rose_cm, seconds}"""
    side.forward(False)
    t0 = time.time()
    st = side.state()
    while time.time() - t0 < 4.0:
        st = side.state()
        if not st:
            break
        eye = (st["pos"][0], st["pos"][1] + 150, st["pos"][2])
        ey, ep = wrap(yaw_to(eye, aim) - st["yaw"]), pitch_to(eye, aim) - st["pitch"]
        if abs(ey) < 3 and abs(ep) < 3:
            break
        side.steer(ey, ep, want_yaw=yaw_to(eye, aim)) if isinstance(side, Lp1) else side.steer(ey, ep)
        time.sleep(TICK)
    side.steer(0.0, 0.0)
    y0 = st["pos"][1] if st else 0
    side.press("grapple")
    top, t1 = y0, time.time()
    while time.time() - t1 < 4.0:
        time.sleep(TICK)
        s = side.state()
        if s:
            top = max(top, s["pos"][1])
    rose = top - y0
    ok = rose > max(150.0, (aim[1] - y0) * 0.5)
    log("    grapple at %s: rose %.0f cm (aim %.0f cm up) %s" % ([round(v) for v in st["pos"]] if st else "?", rose, aim[1] - y0, "ok" if ok else "FAILED"))
    return {"ok": ok, "rose_cm": round(rose), "aim": aim, "from": st["pos"] if st else None}


def walk_leg(side, leg, log, budget=None):
    path = Path(leg["points"])
    acts = {a["at"]: a for a in leg.get("actions", [])}
    done_acts = set()
    budget = budget or (path.L / 250.0 + 20.0)
    samples, stuck, falls, deaths, events, grapples = [], [], [], [], [], []
    k, s_best, s_mark, t_mark = 0, 0.0, 0.0, None
    jumped_at = None
    max_lat = 0.0
    reached = False
    why = ""
    t0 = t_wall = time.time()
    st = side.state()
    side.forward(True)
    try:
        while True:
            t = time.time() - t0
            if t > budget:
                why = "time budget %.0f s" % budget
                break
            st = side.state()
            if st is None:   # a zone's cut-scene (s223 h0 plays d22x01): skip it as a player would, then walk on
                t_gone = time.time()
                while st is None and time.time() - t_gone < 40:
                    if side.demo_busy():
                        events.append({"t": round(t, 1), "kind": "demo_skipped"})
                    time.sleep(0.5)
                    st = side.state()
                if st is None:
                    why = "no player (not in gameplay)"
                    break
                side.forward(False)
                side.forward(True)
                t0 += time.time() - t_gone   # cut-scene time isn't walking time
                t_mark = None
                continue
            p = st["pos"]
            k, s, lat, ry = path.project(p, k)
            s_best = max(s_best, s)
            max_lat = max(max_lat, lat)
            samples.append([round(t, 2), round(p[0]), round(p[1]), round(p[2]), round(s), round(lat)])
            if hd(p, path.p[-1]) < NEAR_END or (s >= path.L - 30 and lat < 200):
                reached = True
                break
            for ev in side.events():
                kind = ev.get("kind")
                if kind == "player_died":
                    deaths.append({"t": round(t, 1), "pos": [round(v) for v in p]})
                elif kind == "lp1_stage_loaded" and ev.get("stage") != side.stage:
                    events.append({"t": round(t, 1), "kind": "stage_change", "stage": ev.get("stage")})
            if getattr(side, "name", "") == "lp1" and st.get("stage") and st["stage"] != side.stage:
                events.append({"t": round(t, 1), "kind": "stage_change", "stage": st["stage"]})
            if any(e["kind"] == "stage_change" for e in events):
                reached = s_best > path.L * 0.8
                why = "stage changed to %s" % events[-1]["stage"]
                break
            if st.get("life") is not None and st["life"] <= 0 and not deaths:
                deaths.append({"t": round(t, 1), "pos": [round(v) for v in p], "how": "life 0"})
            # a planned drop or grapple changes height on purpose: no fall check within 8 m of one
            drop_near = any(a["do"] in ("drop", "grapple") and abs(path.cum[min(a["at"], len(path.cum) - 1)] - s) < 800 for a in acts.values())
            if p[1] < ry - FALL_CM and not drop_near and (not falls or t - falls[-1]["t"] > 5):
                falls.append({"t": round(t, 1), "pos": [round(v) for v in p], "below_cm": round(ry - p[1])})
            # actions at route points
            for j, a in acts.items():
                if j in done_acts or j >= len(path.p):
                    continue
                if hd(p, path.p[j]) < 160 or (j <= k and s > path.cum[j]):
                    done_acts.add(j)
                    aim_pt = a.get("aim") or path.p[min(j + 1, len(path.p) - 1)]
                    if a["do"] == "grapple" and aim_pt[1] - p[1] < 150:
                        continue   # already up there (an earlier grapple / the route's own link did it)
                    if a["do"] == "grapple":
                        g = aim_and_grapple(side, a.get("aim") or path.p[min(j + 1, len(path.p) - 1)], log)
                        g["t"] = round(t, 1)
                        grapples.append(g)
                        side.forward(True)
                        t_mark, s_mark = time.time(), s_best
                    elif a["do"] in ("jump", "roll"):
                        side.press(a["do"])
            # stuck: no progress
            if t_mark is None:
                t_mark, s_mark = time.time(), s_best
            if s_best - s_mark >= STUCK_CM:
                t_mark, s_mark = time.time(), s_best
                jumped_at = None
            elif time.time() - t_mark > STUCK_S:
                if side.demo_busy():   # a cut-scene from a zone, not a wall
                    events.append({"t": round(t, 1), "kind": "demo_skipped", "pos": [round(v) for v in p]})
                    side.forward(False)
                    side.forward(True)
                    t_mark = time.time()
                elif jumped_at is None:
                    side.press("jump")
                    jumped_at = time.time()
                    t_mark = time.time()
                    events.append({"t": round(t, 1), "kind": "unstick_jump", "pos": [round(v) for v in p]})
                else:
                    stuck.append({"t": round(t, 1), "pos": [round(v) for v in p], "along_cm": round(s_best),
                                  "lateral_cm": round(lat), "state": side.describe()})
                    why = "stuck"
                    break
            # steer: pure pursuit
            tgt = path.at(s + LOOKAHEAD) if lat < LOOKAHEAD else path.at(s)
            want = yaw_to(p, tgt)
            err = wrap(want - st["yaw"])
            if isinstance(side, Lp1):
                side.steer(err, None, want_yaw=want)
            else:
                side.steer(err)
            time.sleep(TICK)
    finally:
        side.forward(False)
        side.steer(0.0, None)
    t_end = time.time() - t0
    end = st["pos"] if st else None
    return {"name": leg["name"], "kind": leg["kind"], "wall": time.strftime("%H:%M:%S", time.localtime(t_wall)), "reached": reached, "why": "" if reached else why,
            "seconds": round(t_end, 1), "route_cm": round(path.L), "progress_cm": round(s_best),
            "speed_mps": round(s_best / 100.0 / t_end, 2) if t_end > 0 else 0, "max_lateral_cm": round(max_lat),
            "stuck": stuck, "falls": falls, "deaths": deaths, "events": events, "grapples": grapples,
            "end": end, "samples": samples}


def pick_legs(route, spec):
    legs = list(enumerate(route["legs"]))
    if spec in (None, "all"):
        return legs
    if spec == "route":
        return [x for x in legs if x[1]["kind"] == "route"]
    if spec == "spots":
        return [x for x in legs if x[1]["kind"] == "spot"]
    want = set()
    for part in spec.split(","):
        if "-" in part:
            a, b = part.split("-")
            want |= set(range(int(a), int(b) + 1))
        else:
            want.add(int(part))
    return [x for x in legs if x[0] in want]


def run_side(side, stage, legs_spec, log=print):
    route = json.load(open(os.path.join(ROUTES, stage + ".json")))
    outdir = os.path.join(OUTROOT, stage)
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, "route_used.json"), "w") as f:
        json.dump(route, f)
    res = {"side": side.name, "stage": stage, "started": time.strftime("%Y-%m-%d %H:%M:%S"), "legs": {}}
    old = os.path.join(outdir, side.name + ".json")
    if legs_spec not in (None, "all") and os.path.exists(old):   # a partial rerun updates those legs only
        prev = json.load(open(old))
        res["legs"] = prev.get("legs", {})
        res["earlier_run"] = prev.get("started")
    side.load(stage)
    if isinstance(side, Lp1):
        res["lp1_steering"] = side.calib
    st = side.state()
    res["start_pos"] = st["pos"] if st else None
    legs = pick_legs(route, legs_spec)
    prev_ok, prev_idx = True, None
    try:
        for i, leg in legs:
            check_stop()
            if isinstance(side, Lp1):
                L.guard()
            first = leg.get("start") or leg["points"][0]
            st = side.state()
            here = st["pos"] if st else None
            tp = None
            if leg["kind"] == "spot" or not prev_ok or prev_idx is None or prev_idx != i - 1 or here is None or hd(here, first) > 400:
                yaw = yaw_to(first, leg["points"][1] if len(leg["points"]) > 1 else first)
                side.teleport(first, yaw) if isinstance(side, Lp1) else side.teleport(first)
                tp = [round(v) for v in first]
                # face the route before walking (both games the same way: the camera turns, nothing is placed)
                t0 = time.time()
                while time.time() - t0 < 4:
                    s = side.state()
                    if not s:
                        break
                    e = wrap(yaw - s["yaw"])
                    if abs(e) < 6:
                        break
                    side.steer(e, None, want_yaw=yaw) if isinstance(side, Lp1) else side.steer(e)
                    time.sleep(TICK)
                side.steer(0.0, None)
            r = walk_leg(side, leg, log)
            r["teleported_to"] = tp
            res["legs"][str(i)] = r
            flag = "ok " if r["reached"] else "-- "
            log("  %s %s leg %d %s: %s %.1f s, %.0f/%.0f m, %.2f m/s, off %.1f m%s%s" % (
                side.name, flag, i, leg["name"][:60], "reached" if r["reached"] else r["why"], r["seconds"],
                r["progress_cm"] / 100, r["route_cm"] / 100, r["speed_mps"], r["max_lateral_cm"] / 100,
                (" STUCK at %s" % r["stuck"][-1]["pos"]) if r["stuck"] else "",
                (" FELL x%d" % len(r["falls"])) if r["falls"] else ""))
            prev_ok, prev_idx = r["reached"], i
            with open(os.path.join(outdir, side.name + ".json"), "w") as f:   # resumable / readable mid-run
                json.dump(res, f)
            if any(e["kind"] == "stage_change" for e in r["events"]):
                side.load(stage)   # an exit zone took us away: back for the rest
    finally:
        side.release()
    res["finished"] = time.strftime("%Y-%m-%d %H:%M:%S")
    with open(os.path.join(outdir, side.name + ".json"), "w") as f:
        json.dump(res, f)
    return res


# ---------------------------------------------------------------- comparison
def path_gap(a, b):
    """farthest distance (cm, top-down) from a sample of path a to the nearest sample of path b"""
    if not a or not b:
        return None
    bb = [(s[1], s[3]) for s in b[::2]]
    worst = 0.0
    for s in a[::3]:
        d = min(math.hypot(s[1] - x, s[3] - z) for x, z in bb)
        worst = max(worst, d)
    return worst


def classify(lg, l1, ou):
    """[(severity, text)] for one leg"""
    out = []
    if not ou or not l1:
        return [(1, "only %s ran" % ("LP1" if l1 else "ours"))]
    for r in (ou, l1):   # an exit jump zone loads the next stage: the player is gone because you got there
        if not r["reached"] and "jump zone" in lg["name"] and ("no player" in r["why"] or "stage changed" in r["why"]):
            r["reached"], r["why"] = True, "left through the exit"
    if ou["reached"] and l1["reached"]:
        if ou["seconds"] > l1["seconds"] * 1.25 + 2.0:
            out.append((2, "ours slower: %.1f s vs LP1 %.1f s" % (ou["seconds"], l1["seconds"])))
    elif not ou["reached"] and l1["reached"]:
        where = ou["stuck"][-1]["pos"] if ou["stuck"] else ou["end"]
        wire = " (on the anchor wire)" if ou["stuck"] and (ou["stuck"][-1].get("state") or {}).get("on_wire") else ""
        out.append((3, "ours %s at %s%s, LP1 got through (%.1f s)" % (ou["why"] or "did not arrive", [round(v) for v in where] if where else "?", wire, l1["seconds"])))
    elif ou["reached"] and not l1["reached"]:
        where = l1["stuck"][-1]["pos"] if l1["stuck"] else l1.get("end")
        out.append((2, "LP1 %s at %s, ours got through: something blocks LP1 there that ours lacks (or LP1's steering)" % (
            l1["why"] or "did not arrive", [round(v) for v in where] if where else "?")))
    else:
        out.append((1, "both stopped (ours: %s at %s; LP1: %s at %s): the route, not ours" % (
            ou["why"], [round(v) for v in ou["end"]] if ou.get("end") else "?", l1["why"], [round(v) for v in l1["end"]] if l1.get("end") else "?")))
    if ou["falls"] and not l1["falls"]:
        out.append((3, "ours fell %d x (first at %s, %d cm below the route), LP1 didn't" % (len(ou["falls"]), ou["falls"][0]["pos"], ou["falls"][0]["below_cm"])))
    if ou["deaths"] and not l1["deaths"]:
        out.append((3, "ours died at %s, LP1 didn't" % ou["deaths"][0]["pos"]))
    gap = path_gap(ou["samples"], l1["samples"])
    if gap is not None and gap > 500 and ou["reached"] and l1["reached"]:
        out.append((2, "different route: ours up to %.1f m from LP1's path" % (gap / 100)))
    ug = [g for g in ou.get("grapples", []) if not g["ok"]]
    lg_ = [g for g in l1.get("grapples", []) if not g["ok"]]
    if ug and not lg_:
        out.append((3, "ours' grapple failed (rose %d cm), LP1's worked" % ug[0]["rose_cm"]))
    return out


def load_side(stage, name):
    p = os.path.join(OUTROOT, stage, name + ".json")
    return json.load(open(p)) if os.path.exists(p) else None


def route_for(stage):
    """the route the runs used (copied next to the results), else the current one"""
    used = os.path.join(OUTROOT, stage, "route_used.json")
    return json.load(open(used if os.path.exists(used) else os.path.join(ROUTES, stage + ".json")))


def report_stage(stage):
    route = route_for(stage)
    l1, ou = load_side(stage, "lp1"), load_side(stage, "ours")
    outdir = os.path.join(OUTROOT, stage)
    os.makedirs(outdir, exist_ok=True)
    rows, flagged = [], []
    for i, lg in enumerate(route["legs"]):
        a = (l1 or {}).get("legs", {}).get(str(i))
        b = (ou or {}).get("legs", {}).get(str(i))
        if not a and not b:
            continue
        cls = classify(lg, a, b)
        if lg.get("nav") == "none":   # no walkable path on the nav mesh (air, unknown ground, or an LP1 object)
            if a and a.get("reached"):   # LP1 walked it: the leg is walkable (an object LP1 stands on), keep the finding
                cls = [(sev, t + " [nav mesh has no path: LP1 walks on something not in the static collision]") for sev, t in cls]
            else:
                cls = [(min(sev, 1), t + " [no walkable route here]") for sev, t in cls]
        rows.append((i, lg, a, b, cls))
        if any(sev >= 2 for sev, _ in cls):
            flagged.append((i, lg, a, b, cls))
    imgs = {}
    try:
        imgs = draw(stage, route, l1, ou, [f[0] for f in flagged], outdir)
    except Exception as e:  # noqa: BLE001
        print("trace image: %s" % e)
    md = ["# Walk %s: ours vs LP1 on foot" % stage, "",
          "Route `work\\lp1ref\\routes\\%s.json` (%d legs). LP1 %s, ours %s. Trace: `%s`." % (
              stage, len(route["legs"]), (l1 or {}).get("started", "not run"), (ou or {}).get("started", "not run"),
              imgs.get("all", "-")), ""]
    if l1 and l1.get("lp1_steering"):
        md.append("LP1 steering: %s" % l1["lp1_steering"])
        md.append("")
    md += ["| leg | what | route m | LP1 | ours | findings |", "|---|---|---|---|---|---|"]

    def cell(r):
        if not r:
            return "-"
        s = "%s %.1f s %.2f m/s" % ("ok" if r["reached"] else "**%s**" % (r["why"] or "no"), r["seconds"], r["speed_mps"])
        if r["stuck"]:
            s += " stuck %s" % r["stuck"][-1]["pos"]
        if r["falls"]:
            s += " fell %s" % r["falls"][0]["pos"]
        if r.get("teleported_to"):
            s += " (tp)"
        return s
    for i, lg, a, b, cls in rows:
        md.append("| %d | %s%s | %.0f | %s | %s | %s |" % (i, lg["name"].replace("|", "/"), " (nav: %s)" % lg["nav"] if lg["nav"] != "path" else "",
                                                       lg["len_cm"] / 100, cell(a), cell(b), "; ".join(t for _, t in cls) or "same"))
    md += ["", "## Flagged (ours stuck / slower / other route / fell, where LP1 wasn't)", ""]
    if not flagged:
        md.append("None.")
    for i, lg, a, b, cls in flagged:
        md.append("- leg %d %s: %s%s" % (i, lg["name"], "; ".join(t for sev, t in cls if sev >= 2),
                                         (" -> `%s`" % imgs[i]) if i in imgs else ""))
    open(os.path.join(outdir, "summary.md"), "w").write("\n".join(md) + "\n")
    return {"stage": stage, "rows": rows, "flagged": flagged, "imgs": imgs, "l1": l1, "ou": ou, "route": route}


def draw(stage, route, l1, ou, flag_legs, outdir):
    from PIL import Image, ImageDraw
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_lnv
    m = lp1_lnv.read(open(os.path.join(ROOT, "game", "LP2", "nativePC", "lpc", stage, "walk_aArea_1_08", "Navi.lnv"), "rb").read())[0]
    V = m["verts"]
    tris = [q["vi"] for q in m["polys"]]
    out = {}

    def render(box, name, legs_only=None, size=1400):
        x0, z0, x1, z1 = box
        sc = size / max(x1 - x0, z1 - z0, 1.0)
        W, H = int((x1 - x0) * sc) + 20, int((z1 - z0) * sc) + 20
        img = Image.new("RGB", (W, H), (250, 250, 250))
        dr = ImageDraw.Draw(img)

        def P(x, z):
            return (10 + (x - x0) * sc, 10 + (z1 - z) * sc)    # +z up, +x right
        for t in tris:
            pts = [P(V[k][0], V[k][2]) for k in t]
            if all(-50 < px < W + 50 and -50 < py < H + 50 for px, py in pts):
                dr.polygon(pts, fill=(222, 222, 222), outline=(205, 205, 205))
        for i, lg in enumerate(route["legs"]):
            if legs_only is not None and i not in legs_only:
                continue
            pts = [P(p[0], p[2]) for p in lg["points"]]
            if len(pts) > 1:
                dr.line(pts, fill=(60, 110, 220), width=2)
            for a in lg.get("actions", []):
                if a["at"] < len(lg["points"]):
                    q = P(lg["points"][a["at"]][0], lg["points"][a["at"]][2])
                    dr.rectangle([q[0] - 4, q[1] - 4, q[0] + 4, q[1] + 4], outline=(60, 110, 220), width=2)
        for res, col in ((l1, (30, 160, 60)), (ou, (240, 130, 20))):
            if not res:
                continue
            for i, r in res["legs"].items():
                if legs_only is not None and int(i) not in legs_only:
                    continue
                pts = [P(s[1], s[3]) for s in r["samples"]]
                if len(pts) > 1:
                    dr.line(pts, fill=col, width=2)
                for s in r["stuck"]:
                    q = P(s["pos"][0], s["pos"][2])
                    dr.ellipse([q[0] - 7, q[1] - 7, q[0] + 7, q[1] + 7], outline=(220, 30, 30), width=3)
                for s in r["falls"]:
                    q = P(s["pos"][0], s["pos"][2])
                    dr.ellipse([q[0] - 6, q[1] - 6, q[0] + 6, q[1] + 6], outline=(150, 40, 180), width=3)
        dr.text((12, 12), "%s %s  blue route, green LP1, orange ours, red stuck, purple fell; up = +z" % (stage, name), fill=(0, 0, 0))
        p = os.path.join(outdir, "trace_%s.png" % name if name != "all" else "trace.png")
        img.save(p)
        return os.path.relpath(p, ROOT)

    def bbox(points, pad):
        xs = [p[0] for p in points]
        zs = [p[2] for p in points]
        return (min(xs) - pad, min(zs) - pad, max(xs) + pad, max(zs) + pad)
    allp = [p for lg in route["legs"] for p in lg["points"]]
    for res in (l1, ou):
        for r in (res or {}).get("legs", {}).values():
            allp += [(s[1], s[2], s[3]) for s in r["samples"][::5]]
    out["all"] = render(bbox(allp, 1500), "all")
    for i in flag_legs:
        lg = route["legs"][i]
        pts = list(lg["points"])
        for res in (l1, ou):
            r = (res or {}).get("legs", {}).get(str(i))
            if r:
                pts += [(s[1], s[2], s[3]) for s in r["samples"]]
        out[i] = render(bbox(pts, 1000), "leg%d" % i, legs_only={i}, size=700)
    return out


def write_notes(reports):
    md = ["# Walk report: ours vs real LP1, on foot (Walker, %s)" % time.strftime("%Y-%m-%d"), "",
          "Tool: `work\\lp1ref\\walk.py` (both games walk the same route the same way: W held, steered toward the route,",
          "never teleported along a leg), routes from `work\\lp1ref\\walkroute.py` (`work\\lp1ref\\routes\\<stage>.json`:",
          "the mission's checkpoints / zones in walking order, shortest walkable path on the generated nav mesh, plus known",
          "trouble spots). Per stage: `work\\scratch\\walk\\<stage>\\summary.md`, `trace.png`, `trace_leg<N>.png`.", "",
          "Severity: **ours stuck where LP1 got through**, ours fell / died where LP1 didn't, ours' grapple failed = likely",
          "bugs; slower (> 1.25x + 2 s) / other route (> 5 m from LP1's path) = look; both stopped = the route (nav mesh",
          "gap, needs a jump / grapple the route doesn't know), not ours.", "",
          "| stage | legs walked (LP1 / ours) | reached LP1 / ours | likely bugs | look | both stopped |",
          "|---|---|---|---|---|---|"]
    for r in reports:
        l1n = len((r["l1"] or {}).get("legs", {}))
        oun = len((r["ou"] or {}).get("legs", {}))
        l1r = sum(1 for x in (r["l1"] or {}).get("legs", {}).values() if x["reached"])
        our = sum(1 for x in (r["ou"] or {}).get("legs", {}).values() if x["reached"])
        bugs = sum(1 for row in r["rows"] if any(sev >= 3 for sev, _ in row[4]))
        look = sum(1 for row in r["rows"] if any(sev == 2 for sev, _ in row[4]) and not any(sev >= 3 for sev, _ in row[4]))
        both = sum(1 for row in r["rows"] if any("both stopped" in t for _, t in row[4]))
        md.append("| %s | %d / %d | %d / %d | %d | %d | %d |" % (r["stage"], l1n, oun, l1r, our, bugs, look, both))
    for r in reports:
        md += ["", "## %s" % r["stage"], ""]
        if r["imgs"].get("all"):
            md.append("Trace: `%s`" % r["imgs"]["all"])
            md.append("")
        fl = r["flagged"]
        if not fl:
            md.append("Nothing flagged: ours got through everywhere LP1 did, at LP1's pace, on LP1's line.")
        for i, lg, a, b, cls in fl:
            md.append("- **leg %d, %s**: %s%s" % (i, lg["name"], "; ".join(t for sev, t in cls if sev >= 2),
                                                 (" (`%s`)" % r["imgs"][i]) if i in r["imgs"] else ""))
        both = [row for row in r["rows"] if any("both stopped" in t for _, t in row[4])]
        if both:
            md.append("- both stopped (route issues, not ours): " + ", ".join("leg %d" % row[0] for row in both))
    p = os.path.join(ROOT, "notes", "walk-report.md")
    mark = "## Per stage (generated by walk.py report)"
    try:   # a hand-written part above the mark is kept
        old = open(p, encoding="utf-8").read()
        if mark in old:
            md = [old[:old.index(mark)] + mark, ""] + md[2:]
    except OSError:
        pass
    open(p, "w", encoding="utf-8").write("\n".join(md) + "\n")
    return p


def baseline(stage):
    r"""routes\<stage>.lp1.json: real LP1's result per leg (reached, seconds, speed), for the walk_*.py scenarios"""
    l1 = load_side(stage, "lp1")
    if not l1:
        raise SystemExit("no LP1 run for %s (walk.py %s --side lp1)" % (stage, stage))
    legs = {i: {"name": r["name"], "reached": r["reached"], "seconds": r["seconds"], "speed_mps": r["speed_mps"],
                "progress_cm": r["progress_cm"]} for i, r in l1["legs"].items()}
    p = os.path.join(ROUTES, stage + ".lp1.json")
    json.dump({"stage": stage, "from": os.path.join("work", "scratch", "walk", stage, "lp1.json"), "lp1_run": l1.get("started"),
               "legs": legs}, open(p, "w"), indent=1)
    return p


def main(argv):
    if argv[:1] == ["baseline"]:
        for s in argv[1:]:
            print(baseline(s))
        return 0
    if argv[:1] == ["report"]:
        reps = [report_stage(s) for s in argv[1:]]
        print(write_notes(reps))
        return 0
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="+")
    ap.add_argument("--side", default="both", choices=["both", "ours", "lp1", "report"])
    ap.add_argument("--copy", default="LP2n")
    ap.add_argument("--lp1", default="LP1r")
    ap.add_argument("--legs", default="all")
    ap.add_argument("--agent", default="walker")
    ap.add_argument("--keep-lp1", action="store_true", help="leave LP1 running at the end")
    a = ap.parse_args(argv)
    os.makedirs(OUTROOT, exist_ok=True)
    if a.side == "report":
        for s in a.stages:
            r = report_stage(s)
            print("%s: %d flagged -> %s" % (s, len(r["flagged"]), os.path.join(OUTROOT, s, "summary.md")))
        return 0
    sides = []
    if a.side in ("both", "ours"):
        sides.append(Ours(a.copy, a.agent))
    if a.side in ("both", "lp1"):
        sides.append(Lp1(a.lp1, a.agent))
    rc = 0
    try:
        for s in a.stages:
            for side in sides:
                print("== %s %s" % (side.name, s), flush=True)
                try:
                    run_side(side, s, a.legs, log=lambda *x: print(*x, flush=True))
                except Stop:
                    raise
                except Exception as e:  # noqa: BLE001
                    print("%s %s: ERROR %s" % (side.name, s, e), flush=True)
                    rc = 1
            if a.side == "both":
                report_stage(s)
    except Stop as e:
        print("stopped: %s" % e)
    finally:
        if any(isinstance(x, Lp1) for x in sides) and not a.keep_lp1 and L.door_open() and L.mine(a.agent):
            L.stop()
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
