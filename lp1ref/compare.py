#!/usr/bin/env python3
r"""LP1 vs our build, side by side (Mirror 2026-11-06).

    python work\lp1ref\compare.py <stage> [views file] [--side both|lp1|ours|report] [--copy LP2z] [--settle 4]
                                  [--tour zones|none] [--keep-lp1]

For one stage it drives real LP1 (lp1door: \\.\pipe\lp1-door, started safely through lp1safe.exe) and a game copy of
our build (its door) through the same plan, then writes work\scratch\compare\<stage>\:
  lp1.json / ours.json     every snapshot (units: class, kind, group, position, yaw, life, state), the views' PNGs,
                           the events ring since the start
  <view>_lp1.png / _ours.png
  index.html, summary.md   side-by-side views, units diff per group (count, classes, position deltas, life),
                           events diff (flags, groups woken, zones fired, units killed / spawned: LP1 vs ours)

Plan (same for both sides): load the stage (LP1: newgame/warp; ours: door warp lp1 <code>), god + notarget on, snap
"start", then the views file's steps, else a tour of the stage's AreaSet spawn zones (ctrl 0, in index order): teleport
to the zone's stand point, wait --settle s, snap "s<i>", shoot view "s<i>" (from 12 m out / 6 m up, looking at the
zone centre). Views file lines:
    goto x y z [yaw]                       teleport (both), then wait --settle
    wait <seconds>
    view <name> px py pz tx ty tz [fov]    free camera pose (FOV 50 = LP1's gameplay FOV) -> PNG pair
    snap <name> [near_m]                   units snapshot (all of the stage, or near_m around you)
    zones                                  the default zone tour at this point
    kill group <n> | kill <class pattern>  (both)
--side lp1 / ours runs one side only (LP1 can only run while Chris's game\LP2 is NOT running); --side report
rebuilds the report from the two JSONs.
"""
import argparse
import html
import json
import math
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "door"))   # this checkout's door.py (a worktree's, not main's)
import lp1door as L  # noqa: E402
import door as D     # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "mirror")
PARTNERS = False      # --partners: keep the co-op enemy-life factor of the copy's [Rules] Lp1Partners (MissionDiff)
NO_NOTARGET = False   # --no-notarget: god only, so enemies fight (Green Eye's attacks, the squad's targets) (Parity)
os.environ.setdefault("LPC_AGENT", AGENT)   # the LP1 door refuses changes from anyone but its claimer
KINDS = "HVAOW"
# classes our build draws / spawns under another name (lp1_osf.py: uWp05 -> uWp31)
# (lp1_osf.py REMAP / PICKUP_REMAP); a pair that still differs in class is reported as "class differs"
CLASS_MAP = {"uWp05": "uWp31", "uWp01": "uWp30", "uWp02": "uWp32", "uWp03": "uWp34", "uWp04": "uWp33", "uWp06": "uWp34"}


def mission_json(stage):
    return json.load(open(os.path.join(L.LPC, stage, "mission.json")))


def default_tour(stage):
    mj = mission_json(stage)
    steps = []
    for z in mj.get("set", []):
        os_ = z.get("objset") or {}
        if not os_ or os_.get("ctrl", 0) != 0:
            continue
        st, c = z.get("stand") or z["centre"], z["centre"]
        # camera 12 m out from the centre toward the stage start, 6 m up
        sx, sz = mj["start"][0], mj["start"][2]
        dx, dz = sx - c[0], sz - c[2]
        n = math.hypot(dx, dz) or 1.0
        eye = [c[0] + dx / n * 1200, c[1] + 600, c[2] + dz / n * 1200]
        steps.append(("goto", st))
        steps.append(("snap", "s%d" % z["index"], 0))
        steps.append(("view", "s%d" % z["index"], eye + list(c), 50))
    return steps


def parse_views(path, stage):
    steps = []
    for l in open(path):
        p = l.split("#")[0].split()
        if not p:
            continue
        c = p[0]
        if c == "goto":
            steps.append(("goto", [float(v) for v in p[1:4]] + ([float(p[4])] if len(p) > 4 else [])))
        elif c == "wait":
            steps.append(("wait", float(p[1])))
        elif c == "view":
            steps.append(("view", p[1], [float(v) for v in p[2:8]], float(p[8]) if len(p) > 8 else 50))
        elif c == "snap":
            steps.append(("snap", p[1], float(p[2]) if len(p) > 2 else 0))
        elif c == "zones":
            steps += default_tour(stage)
        elif c == "kill":
            steps.append(("kill", p[1:]))
        elif c == "board":   # board [x y z]: board the VS there (default s223's bay uVs00) as a player would (Squad12 2026-12-02)
            steps.append(("board", [float(v) for v in p[1:4]] if len(p) > 3 else None))
        elif c == "hint":    # hint: close an LP1 hint page if one is up (Squad12)
            steps.append(("hint", None))
        elif c == "waitflag":   # waitflag <kind> <no> [timeout s]: wait until that mission flag is set (Squad12)
            steps.append(("waitflag", [int(p[1], 0), int(p[2], 0), float(p[3]) if len(p) > 3 else 60.0]))
        elif c == "walk":   # walk <name> sx sy sz tx ty tz [seconds]: teleport to s, then run on foot to t (Mirror 2026-11-08)
            steps.append(("walk", p[1], [float(v) for v in p[2:8]], float(p[8]) if len(p) > 8 else 12.0))
        else:
            raise ValueError("views file: unknown step " + l)
    return steps


def drain_ring(call, side, buf):
    """Read a door's event ring from side.seq on into buf (Retour2 2026-11-29). side.seq moves past what was read.
    Returns (buf, lost): lost = the door's own 'lost' note when events fell out of the ring before we read them."""
    lost = getattr(side, "lost", None)
    seq = side.seq
    while True:
        r = call("events", "since", seq, "--limit", 2000)
        if r.get("lost") and not lost:
            lost = r["lost"]
        ev = r.get("events", [])
        buf += ev
        if ev:
            seq = ev[-1]["seq"] + 1
        if not ev or not r.get("more"):
            break
    side.seq = seq
    return buf, lost


# ---------------------------------------------------------------- the two sides
class Ours:
    name = "ours"

    def __init__(self, copy, speed=1.0, seed=0):
        self.copy = copy
        # Turbo 2026-11-29: --speed x: the tour runs under the door's test-only `time speed x` (fixed game step).
        # Every wait is then on the game clock (gsleep), every event's t is its game time gt (wall time in wt), so the
        # json reads like a 1x tour: timeline.py / cues.py / audit.py compare it with LP1 unchanged. A stage that
        # doesn't reach 1.2x (s104: ~0.7x even on an idle PC) falls back to normal speed (still on the game clock).
        self.speed, self.seed, self.achieved = speed, seed, None
        self.tour_notes = []   # MissionDiff 2026-12-02: refused / delayed teleports, mission fresh (run_side -> notes)

    def gnow(self):
        return float(self.c("time").get("game_seconds", 0.0))

    def gsleep(self, s):
        if self.speed == 1.0:
            time.sleep(s)
            return
        g0, w0 = self.gnow(), time.time()
        while time.time() - w0 < 2.0 * s + 10.0:
            left = s - (self.gnow() - g0)
            if left <= 0:
                break
            time.sleep(min(0.05, max(0.005, left / 4.0)))
        if self.achieved is None and s >= 2.0:   # the first real wait measures what this stage reaches (no extra time)
            self.achieved = (self.gnow() - g0) / max(0.001, time.time() - w0)
            if self.achieved < 1.2:
                self.c("time", "speed", "off")
                print("ours: time speed %s reaches only %.2fx here: normal speed from now on (waits stay on the "
                      "game clock)" % (self.speed, self.achieved))
            else:
                print("ours: time speed %s: %.2fx" % (self.speed, self.achieved))

    def fast(self):
        """time speed is on (asked, not fallen back)"""
        return self.speed != 1.0 and (self.achieved is None or self.achieved >= 1.2)

    def start_speed(self):
        """after the load: seed, then `time speed x` (the first wait of 2+ s measures what the stage reaches)"""
        if self.seed:
            self.c("time", "seed", self.seed)
        if self.speed == 1.0:
            return
        r = self.c("time", "speed", self.speed)
        if not r.get("ok"):
            print("ours: time speed %s refused (%s): normal speed" % (self.speed, r.get("error")))
            self.achieved = 1.0

    def stop_speed(self):
        if self.speed != 1.0:
            self.c("time", "speed", "off")

    def c(self, *a, **k):
        return D.call(*[str(x) for x in a], instance=self.copy, agent=AGENT, **k)

    def reads(self, paths):
        """many door reads over one pipe connection (the door answers one JSON line per request line)"""
        out = []
        with open(D.PIPE_DIR + "lpc-door-" + self.copy, "r+b", buffering=0) as f:
            for i in range(0, len(paths), 50):
                chunk = paths[i:i + 50]
                f.write("".join(json.dumps({"cmd": "read", "args": [p], "agent": AGENT}) + chr(10) for p in chunk).encode())
                buf = b""
                while buf.count(b"\n") < len(chunk):
                    buf += f.read(65536)
                out += [json.loads(l).get("value") for l in buf.decode("utf-8", "replace").splitlines() if l.strip()]
        return out

    def load(self, stage):
        # MissionDiff 2026-12-02: a second tour in one copy session. A plain warp to the LP1 stage you are on is LP1's
        # checkpoint Retry (Runner: flags from the checkpoint, groups spent; the 2nd s223 tour started at h29): mission
        # start instead. LP1's tutorial hint flags (global kinds 1 / 2) last the session (s223-FL14: no T-ENG page in a
        # 2nd tour): cleared as a fresh profile, 1/n before 2/n.
        try:
            st = self.c("mission", "status")
            if (st.get("stage") or "") == stage:
                self.c("mission", "fresh")
                self.tour_notes.append("copy was on %s already (checkpoint %s): mission fresh before the warp" % (
                    stage, (st.get("checkpoint") or {}).get("from") or "-"))
            for kind in (1, 2):
                for n in range(16):
                    self.c("mission", "flag", kind, n, 0)
        except Exception:   # noqa: BLE001  (an older DLL / no LP1 runtime)
            pass
        # MissionDiff 2026-12-02 (lead): test copies take Chris's [Rules] Lp1Partners=On (ini_sync), so Akfix's co-op
        # factor gave every enemy x1.75 life (1 + 0.5 x 0.5 x 3 bots) although the tour parks the partners: fights
        # lasted longer and the 14/x split-up flags read ~5 s late against LP1. Tours run the solo factor (LP1 has no
        # partners); `auto` again at the end (status). --partners keeps the copy's factor.
        # MissionDiff 2026-12-02 (Foes): copies left with the partners parked (`party off` from an earlier tool) loaded
        # s223 with the squad stalled (no tutorial kill, group 30 never, 12 Trilids instead of ~30). The stage loads with
        # the party as in play ("on"); the tour parks them after the load (below) and puts the copy back at the end.
        try:
            self.party0 = "off" if self.c("party", "status").get("off") else "on"
        except Exception:   # noqa: BLE001
            self.party0 = None
        if self.party0 == "off":
            self.c("party", "on")
            self.tour_notes.append("the copy had the partners parked (party off): party on for the load")
        if not PARTNERS:
            r = self.c("mission", "tough", "humans", 1, "bots", 0)
            self.solo = bool(r.get("ok"))
            if not self.solo:
                self.tour_notes.append("solo enemy-life factor not set (%s)" % r.get("error"))
        seq = self.seq = self.c("events", "seq")["next"]   # events from before the warp on: the stage's own start
        self.buf, self.lost = [], None
        self.log0 = os.path.getsize(self.logpath()) if os.path.exists(self.logpath()) else 0
        # Squad12 2026-12-02: a mission start, not LP1's checkpoint Retry. A plain warp to the LP1 stage the copy is already
        # on reloads its checkpoint, and groups awake at that checkpoint are not made again (Runner 2026-11-28): a second
        # s223 tour on the same copy had no group-100 squad at all.
        try:
            self.c("mission", "fresh")
        except Exception:  # noqa  (builds without it)
            pass
        a = self.c("warp", "lp1", stage[1:])
        if not a.get("ok"):
            raise RuntimeError("ours: warp: %s" % a)
        t0 = time.time()
        while time.time() - t0 < 60:
            ev = self.c("events", "since", seq, "--kind", "lp1_stage_loaded").get("events", [])
            if any(e.get("stage") == stage for e in ev):
                break
            time.sleep(0.5)
        # a fresh s223 plays the opening demos (d22x06 + d22x00, ~5 min, gameplay frozen): skip them as LP1's side
        # skips its flow rows (Parity 2026-11-24)
        t1 = time.time()
        while time.time() - t1 < 20:
            d = self.c("mission", "demo")
            if d.get("state") in ("playing", "fade out"):
                self.c("mission", "demo", "skip")
                time.sleep(2)
                continue
            if time.time() - t1 > 6:
                break
            time.sleep(0.5)
        time.sleep(4.0)   # the mission runtime moves you to the checkpoint and checks again ~1.5 s later
        self.start_speed()   # Turbo 2026-11-29 (no-op at 1x without --seed)
        # MissionDiff 2026-12-02: LP1's door god holds the invulnerability timer (hits don't land); ours' plain god only
        # keeps the life, so hit reactions / knock-down / hurt SEs happened only in ours. `god lp1` = the same as LP1's.
        if not self.c("cheat", "god", "lp1").get("ok"):
            self.c("cheat", "god", "on")
            self.tour_notes.append("this DLL has no `cheat god lp1`: plain god (your hits still land)")
        self.c("cheat", "notarget", "off" if NO_NOTARGET else "on")
        self.c("write", "shot.hideParty", "0")   # partners are parked below (party off): no ghost glow on you
        self.c("party", "off")   # LP1 has no partners: ours park them 200 m down, frozen (else they kill enemies)

    def logpath(self):
        return os.path.join(ROOT, "game", self.copy, "LPC.log")

    def log_events(self):
        """our music / voice / SE lines from LPC.log since the load (the door ring doesn't carry them)"""
        out = []
        try:
            with open(self.logpath(), "rb") as f:
                f.seek(self.log0)
                lines = f.read().decode("utf-8", "replace").splitlines()
        except OSError:
            return out
        for l in lines:
            low = l.lower()
            if ("bgm" in low or "music" in low or "speak " in low or " se " in low or "crash" in low or "exception" in low
                    or "cue " in low or "quake" in low or "exposition" in low or "effect" in low or "demo" in low):
                out.append({"kind": "ours_log", "text": l[:300]})
        return out

    def goto(self, p):
        # Sound 2026-11-24: an LP1 hint page (Hint's lp1_hints.cpp, as LP1's uIdExposition00) holds the game until A;
        # close it as the LP1 side does (Final 2026-11-08), else every later teleport fails ("not available now")
        try:
            if int(float(D.call("read", "lp1.hintState", instance=self.copy, agent=AGENT).get("value", 0))) == 2:
                # MissionDiff 2026-12-02: LP1's tour teleports with the page up and closes it only after the settle
                # (Lp1.recover); closing here at once ran ours' paused world ~4 s ahead (s223's group 30 / 14/x -5 s).
                # Hold it as long (wall time: the game is paused under the page)
                time.sleep(getattr(self, "settle", 4.0))
                D.call("write", "lp1.hintClose", "1", instance=self.copy, agent=AGENT)
                self.tour_notes.append("held our LP1 hint page %.0f s before goto %s (as LP1's tour)" % (
                    getattr(self, "settle", 4.0), [round(x) for x in p[:3]]))
                self.gsleep(0.5)
        except Exception:
            pass
        # MissionDiff 2026-12-02: a refused teleport ("not available now": on the anchor wire after s223 h22, a hint
        # page, a demo) was skipped silently: the s1 step went missing and every later wake moved. Retried for up to
        # 20 s game time; each wait / skip is noted (json "notes").
        # MissionDiff 2026-12-02: on the anchor wire (s223 h22's ledge rappel: uCharacter mStatus 0x800000) a teleport
        # is applied but the wire keeps you and pulls you back under the anchor within ~2 s, so the next zones (h7: 13/5
        # at the tutorial Akrid's death) were missed. Let go first, as a player does (the anchor key: rc.press 6).
        try:
            if int(float(self.c("read", "player.mStatus").get("value") or 0)) & 0x800000:
                self.c("write", "rc.press", 6)
                self.gsleep(1.0)
                self.tour_notes.append("let go of the anchor wire before goto %s" % [round(x) for x in p[:3]])
        except Exception:   # noqa: BLE001
            pass
        g0, w0, why = self.gnow(), time.time(), None
        while True:
            r = self.c("teleport", *p[:3])
            if r.get("ok", True) or "not available" not in str(r.get("error", "")):
                break
            why = r.get("error")
            if self.gnow() - g0 > 20.0 or time.time() - w0 > 60.0:   # game time; wall time if the game stopped
                self.tour_notes.append("goto %s refused for 20 s (%s): step skipped" % ([round(x) for x in p[:3]], why))
                return False
            self.gsleep(0.5)
            self.recover(None)
        if why:
            self.tour_notes.append("goto %s waited %.1f s game time (%s)" % ([round(x) for x in p[:3]], self.gnow() - g0, why))
        return True

    def recover(self, stage):
        """Doors 2026-11-25: our LP1 hint screen (lp1_hints.cpp, since Hint 2026-11-24) holds the scripting like LP1's
        exposition page until A: close it like a player (the LP1 side presses Enter), else the tour stalls at s223's
        T-ENG page (no 13/1, no group 10 for the rest of the run)."""
        try:
            if int(float(self.c("read", "lp1.hintState").get("value", 0))) == 2:
                self.c("write", "lp1.hintClose", 1)
                self.gsleep(1.0)
                return "closed our LP1 hint screen (lp1.hintClose)"
        except Exception:
            pass
        return None

    def units(self, near=0):
        a = ["units", "--kind", KINDS, "--limit", "0", "--raw"]
        if near:
            a += ["--near", near]
        r = self.c(*a)
        us = [u for u in r.get("units", []) if not u.get("you")]
        # ObjSet group = unit +0xCD1 (byte; createFromRecord, mission.cpp UnitGroup) for every kind; +0xD80 bit 21 =
        # dormant (spawned by our runtime ahead of its zone, asleep until woken)
        vals = self.reads(["@%s+0xCD1:u8" % u["addr"] for u in us] + ["@%s+0xD80:u32" % u["addr"] for u in us])
        out = []
        for u, g, d in zip(us, vals[:len(us)], vals[len(us):]):
            out.append({"ref": u["ref"], "class": u["class"], "k": u["k"], "pos": u.get("pos"), "life": u.get("life"),
                        "lifeMax": u.get("lifeMax"), "group": -1 if g in (None, 255) else g,
                        "dormant": bool(d is not None and (d >> 21) & 1) if u["k"] in "HVA" else False})
        # Props2 2026-11-08: LP1-only objects that our runtime draws as its own uScr (lp1_doors.cpp doors / props, the LP1
        # breakables of lp1_break.cpp) count as the LP1 class they stand in for while drawn (door 'mission break':
        # LP1 class, LP1 group, position; a broken one no longer counts, like LP1's removal; an opened door still does)
        try:
            for o in self.c("mission", "break").get("objects", []):
                if o.get("present", o.get("drawn")) and o.get("cls") and o.get("pos"):
                    out.append({"ref": "door%d" % o["n"], "class": o["cls"], "k": "O", "pos": o["pos"], "life": None,
                                "lifeMax": None, "group": o.get("group", 0), "dormant": False, "standin": True})
        except Exception:   # an older DLL without 'mission break'
            pass
        party = [p for p in self.c("read", "party").get("party", []) if not p.get("you")]
        # our AI partners (LP2 bots) are not in LP1: drop the units standing on them
        for p in party:
            best = min((u for u in out if u["class"] == p["class"]), default=None,
                       key=lambda u: sum((a - b) ** 2 for a, b in zip(u["pos"], p["pos"])))
            if best and sum((a - b) ** 2 for a, b in zip(best["pos"], p["pos"])) < 200 ** 2:
                out.remove(best)
        return out

    def view(self, name, pose, fov, outdir):
        self.c("freecam", "on")
        self.c("freecam", "pose", *pose, fov)
        self.gsleep(1.2)
        a = self.c("shot")
        self.gsleep(1.0)
        self.c("freecam", "off")
        dst = os.path.join(outdir, "%s_ours.png" % name)
        if a.get("ok"):
            shutil.copy2(a["file"], dst)
            return dst
        return None

    def walk(self, start, target, seconds):
        def pos():
            return self.c("read", "player").get("pos")

        def cam_yaw():
            c = self.c("read", "camera")
            p, t = c["pos"], c["target"]
            return math.degrees(math.atan2(t[0] - p[0], t[2] - p[2]))

        def err_to(p):
            e = math.degrees(math.atan2(target[0] - p[0], target[2] - p[2])) - cam_yaw()
            return (e + 180) % 360 - 180
        self.c("teleport", *start)
        self.gsleep(1.5)
        t0 = time.time()
        while time.time() - t0 < 6 and abs(err_to(pos())) > 6:
            self.c("write", "dev.turn", max(-240, min(240, -err_to(pos()) * 4.0)))
            time.sleep(0.1)
        self.c("write", "dev.turn", 0)
        best, p = 1e9, pos()
        self.c("write", "dev.keys", 1)
        try:
            t0, g0 = time.time(), (self.gnow() if self.speed != 1.0 else 0.0)
            el = lambda: (self.gnow() - g0) if self.speed != 1.0 else time.time() - t0  # noqa: E731 game s
            while el() < seconds:
                p = pos()
                d = math.hypot(target[0] - p[0], target[2] - p[2])
                best = min(best, d)
                if d < 110:
                    break
                self.c("write", "dev.turn", max(-180, min(180, -err_to(p) * 3.0)))
                time.sleep(0.1 / self.speed)
        finally:
            self.c("write", "dev.keys", 0)
            self.c("write", "dev.turn", 0)
        return {"reached": best < 110, "closest_cm": round(best), "end": p, "seconds": round(el(), 1)}

    # Squad12 2026-12-02: VS boarding and flag waits (s223's end: board -> gate 13/8 -> h23 13/19 -> 11/5 -> 13/26).
    # Boarding as a keyboard player (End0): stand behind the VS (its ride point) and hold LP2's action key Q (dev.keys
    # 128); the door's `mission board` alone can't (LP2's ride task waits for the controller's item post).
    def board(self, at=None):
        v = at or [715.0, 2198.0, -55034.0]
        self.hint()
        self.c("teleport", v[0], v[1] + 40, v[2] - 170)
        self.gsleep(1.5)
        got = False
        self.c("write", "dev.keys", "128")
        try:
            t0 = time.time()
            while time.time() - t0 < 6 and not got:
                time.sleep(0.3)
                try:
                    got = str(self.c("read", "player").get("class", "")).startswith("uVs")
                except Exception:  # noqa
                    pass
        finally:
            self.c("write", "dev.keys", "0")
        self.gsleep(1.0)
        self.hint()
        return {"ok": got}

    def hint(self):
        try:
            if int(D.call("read", "lp1.hintState", instance=self.copy, agent=AGENT).get("value", 0)) == 2:
                D.call("write", "lp1.hintClose", "1", instance=self.copy, agent=AGENT)
                self.gsleep(0.5)
        except Exception:  # noqa
            pass

    def waitflag(self, kind, no, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            self.hint()
            self.drain()
            if any(e.get("kind") == "lp1_flag" and e.get("fkind") == kind and e.get("no") == no and e.get("value") == 1
                   for e in self.buf):
                return True
            time.sleep(0.5)
        return False

    def kill(self, args):
        if args[0] == "group":
            return self.c("mission", "kill", args[1])
        return {"ok": False, "error": "ours: kill <class> not supported (mission kill <group|boss>)"}

    def drain(self):
        """Retour2 2026-11-29: read the ring as the tour goes (run_side calls this after every step). Since the LP1
        unit sound banks (Sound5..9) a s104 tour makes ~16,000 cue_sev events, more than the door's 16,384 ring: read
        only at the end, the stage's first ~80 s (zones, groups, flags, music) had fallen out."""
        self.buf, self.lost = drain_ring(self.c, self, getattr(self, "buf", []))

    def events(self):
        self.drain()
        ev = list(self.buf)
        if self.speed != 1.0:   # Turbo: t = game time (gt), the wall time kept in wt
            for e in ev:
                if "gt" in e and "wt" not in e:
                    e["wt"], e["t"] = e.get("t"), e["gt"]
        return ev + self.log_events()

    def status(self):
        self.stop_speed()
        st = self.c("status")
        if getattr(self, "solo", False):   # MissionDiff 2026-12-02: the copy's own co-op factor again
            self.c("mission", "tough", "auto")
        if getattr(self, "party0", None):   # MissionDiff 2026-12-02: the copy's party state as we found it
            self.c("party", self.party0)
        try:   # what this tour ran with: the report header shows it
            self.tour_notes.append("ran with: enemy life %s, partners parked after the load, god %s, party back to %s" % (
                "solo (humans 1 bots 0)" if getattr(self, "solo", False) else "the copy's co-op factor",
                "lp1" if self.c("read", "cheat.godlp1").get("value") else "plain", self.party0 or "?"))
        except Exception:   # noqa: BLE001
            pass
        return st


class Lp1:
    name = "lp1"

    def load(self, stage):
        L.guard()
        if L.door_open() and not L.mine(AGENT):
            raise RuntimeError("LP1 is running for someone else (%s): one LP1 at a time, try later" % (L.owner() or "unknown"))
        self.seq = L.call("events", "seq")["seq"] if L.door_open() else 0   # include the load's own events
        self.buf, self.lost = [], None
        if not L.door_open():
            L.start(1500, agent=AGENT)
            L.newgame(stage=stage)
        else:
            st = L.status()
            if not L.in_gameplay(st):
                raise RuntimeError("LP1 runs but is not in gameplay; stop it (lp1door.py stop) and rerun")
            L.warp(stage)
        time.sleep(2)
        L.call("god", "on")
        L.call("notarget", "off" if NO_NOTARGET else "on")

    def goto(self, p):
        L.guard()
        L.call("teleport", *p[:3], *(p[3:4]))

    def recover(self, stage):
        """a zone may start a puppet demo / jump: skip back to gameplay (Esc / Enter while nobody plays)"""
        st = L.status()
        if L.in_gameplay(st):
            # Final 2026-11-08: LP1's tutorial hint screen (uIdExposition00, cMissionBase::globalHints 0x009CDD80; s223's
            # "Thermal Energy (T-ENG)" page after the first Akrid) pauses sUnit lines 0..24 until A. Close it like a player
            # (Enter), else LP1 sits paused for the rest of the tour (the 2026-11-08 s223 run: no 13/1, no group 10).
            ln = [x for x in L.call("lines").get("lines", []) if x.get("line") == 3]
            if ln and ln[0].get("paused") and not (st.get("time") or {}).get("paused"):
                L.call("key", "0x1C")
                time.sleep(1.0)
                return "closed an LP1 hint screen (lines paused) with Enter"
            return None
        try:
            st = L.wait_gameplay(None, timeout=60, settle=1.0, keys=True)
            L.call("god", "on")
            L.call("notarget", "off" if NO_NOTARGET else "on")
            return "recovered in %s" % st.get("stage")
        except TimeoutError as e:
            return "not recovered: %s" % e

    def units(self, near=0):
        a = ["units", "--kind", KINDS, "--limit", "0"]
        if near:
            a += ["--near", near]
        r = L.call(*a)
        return [{"ref": u["ref"], "class": CLASS_MAP.get(u["class"], u["class"]), "lp1_class": u["class"], "k": u["k"],
                 "pos": u.get("pos"), "life": u.get("life"), "lifeMax": u.get("lifeMax"),
                 "group": -1 if u.get("group", -1) in (255, None) else u["group"],
                 "act": u.get("act"), "rno": u.get("rno")}
                for u in r.get("units", []) if not u.get("you")]

    def view(self, name, pose, fov, outdir):
        L.call("freecam", "pose", *pose, fov)
        time.sleep(1.2)
        a = L.shot("%s_lp1" % name)
        L.call("freecam", "off")
        dst = os.path.join(outdir, "%s_lp1.png" % name)
        if a.get("ok"):
            shutil.copy2(a["png"], dst)
            return dst
        return None

    def walk(self, start, target, seconds):
        yaw = math.degrees(math.atan2(target[0] - start[0], target[2] - start[2]))
        L.call("teleport", *start, yaw)
        time.sleep(1.0)
        L.call("camreset")
        time.sleep(0.8)
        best, p = 1e9, L.status()["player"]["pos"]
        L.call("hold", "0x11", 1)
        try:
            t0 = time.time()
            while time.time() - t0 < seconds:
                p = L.status()["player"]["pos"]
                d = math.hypot(target[0] - p[0], target[2] - p[2])
                best = min(best, d)
                if d < 110:
                    break
                time.sleep(0.1)
        finally:
            L.call("hold", "0x11", 0)
        return {"reached": best < 110, "closest_cm": round(best), "end": p, "seconds": round(time.time() - t0, 1)}

    # Squad12 2026-12-02: VS boarding as End0's lp1_board.py (stand 3 m beside the VS facing it, E), hint pages with Enter,
    # flag waits on the door's events
    def board(self, at=None):
        L.guard()
        L.call("energy", "on")   # End0: an empty T-ENG throws you out of the VS, and on foot after 13/8 you die at once
        vs = [u for u in L.call("units", "--kind", "V", "--limit", "10").get("units", []) if u["class"] == "uVs00"]
        p = list(at) if at else (vs[0]["pos"] if vs else [715.0, 2198.0, -55034.0])
        for off in ((0, 300), (300, 0), (-300, 0), (0, -300)):
            sx, sz = p[0] + off[0], p[2] + off[1]
            face = math.degrees(math.atan2(p[0] - sx, p[2] - sz))
            L.call("teleport", sx, p[1] + 20, sz, face)
            time.sleep(0.6)
            L.call("face", face, "reset")
            for _ in range(6):
                L.call("key", "0x12", 6)
                time.sleep(0.7)
                if str(L.status().get("player", {}).get("class", "")).startswith("uVs"):
                    time.sleep(1.0)
                    self.hint()
                    return {"ok": True}
        return {"ok": False}

    def hint(self):
        ln = [x for x in L.call("lines").get("lines", []) if x.get("line") == 3]
        if ln and ln[0].get("paused"):
            L.call("key", "0x1C", 6)
            time.sleep(1.0)

    def waitflag(self, kind, no, timeout):
        t0 = time.time()
        while time.time() - t0 < timeout:
            self.hint()
            ev = L.call("events", "since", self.seq, "--kind", "lp1_flag", "--limit", "5000").get("events", [])
            if any(e.get("fkind") == kind and e.get("no") == no and e.get("value") == 1 for e in ev):
                return True
            time.sleep(0.5)
        return False

    def kill(self, args):
        return L.call("kill", *args)

    def drain(self):
        """Retour2 2026-11-29: the LP1 door's ring read as the tour goes, as Ours.drain."""
        self.buf, self.lost = drain_ring(L.call, self, getattr(self, "buf", []))

    def events(self):
        self.drain()
        return list(self.buf)

    def status(self):
        return L.call("status")


def run_side(side, stage, steps, outdir, settle):
    t0 = time.time()
    gsleep = getattr(side, "gsleep", time.sleep)   # Turbo: ours under --speed waits on the game clock
    side.settle = settle   # MissionDiff 2026-12-02: ours holds an LP1 hint page as long as LP1's tour does
    side.load(stage)
    res = {"side": side.name, "stage": stage, "started": time.strftime("%Y-%m-%d %H:%M:%S"), "snaps": {}, "views": {},
           "steps": []}
    res["snaps"]["start"] = side.units()
    for st in steps:
        k = st[0]
        if os.path.exists(os.path.join(ROOT, "work", "STOP")):
            raise RuntimeError("work\\STOP")
        if k == "goto":
            side.goto(st[1])
            gsleep(settle)
            if hasattr(side, "recover"):
                r = side.recover(stage)
                if r:
                    res.setdefault("notes", []).append("after goto %s: %s" % (st[1], r))
        elif k == "wait":
            gsleep(st[1])
        elif k == "snap":
            if getattr(side, "fast", lambda: False)():
                # Turbo 2026-11-30: a snapshot is door reads only (wall time). At 1x the game runs on through it; at
                # speed it would run x times further: freeze it for the reads, then let exactly that much GAME time
                # pass, so every step gets the game time it gets at 1x (s111 3x drifted 5 s median before).
                side.c("time", "pause")
                t1 = time.time()
                try:
                    res["snaps"][st[1]] = side.units(st[2])
                finally:
                    side.c("time", "resume")
                gsleep(time.time() - t1)
            else:
                res["snaps"][st[1]] = side.units(st[2])
        elif k == "view":
            res["views"][st[1]] = {"pose": st[2], "fov": st[3], "png": side.view(st[1], st[2], st[3], outdir)}
        elif k == "kill":
            side.kill(st[1])
            gsleep(settle)
        elif k == "board":   # Squad12 2026-12-02
            res.setdefault("boards", []).append(side.board(st[1]))
            gsleep(settle)
        elif k == "hint":
            side.hint()
        elif k == "waitflag":
            t1 = time.time()
            ok = side.waitflag(*st[1])
            res.setdefault("waitflags", []).append({"flag": st[1][:2], "ok": ok, "waited": round(time.time() - t1, 1)})
        elif k == "walk":
            try:
                res.setdefault("walks", {})[st[1]] = dict(side.walk(st[2][:3], st[2][3:6], st[3]), start=st[2][:3], target=st[2][3:6])
            except Exception as e:  # noqa: BLE001
                res.setdefault("walks", {})[st[1]] = {"error": str(e)}
        res["steps"].append(list(st[:2]) if k != "goto" else ["goto", st[1]])
        if hasattr(side, "drain"):
            side.drain()
    res["status"] = side.status()
    res["events"] = side.events()
    for n in getattr(side, "tour_notes", []):   # MissionDiff 2026-12-02
        res.setdefault("notes", []).append("tour: " + n)
    if getattr(side, "lost", None):
        res.setdefault("notes", []).append("events lost: %s" % side.lost)
        print("%s: WARNING events lost: %s" % (side.name, side.lost))
    res["seconds"] = round(time.time() - t0, 1)
    if getattr(side, "speed", 1.0) != 1.0 or getattr(side, "seed", 0):   # Turbo 2026-11-29
        res["speed"], res["achieved_speed"], res["seed"] = side.speed, side.achieved, side.seed
    with open(os.path.join(outdir, "%s.json" % side.name), "w") as f:
        json.dump(res, f, indent=1)
    print("%s: %d snaps, %d views, %d events in %.0f s" % (side.name, len(res["snaps"]), len(res["views"]),
                                                           len(res["events"]), res["seconds"]))
    return res


# ---------------------------------------------------------------- diff
def dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b))) if a and b else float("inf")


def match_units(a, b, tol=300.0):
    """greedy nearest pairs of the same class; returns pairs, only_a, only_b"""
    pairs, ua, ub = [], list(a), list(b)
    cand = sorted(((dist(x["pos"], y["pos"]), i, j) for i, x in enumerate(ua) for j, y in enumerate(ub)
                   if x["class"] == y["class"]), key=lambda t: t[0])
    used_a, used_b = set(), set()
    for d, i, j in cand:
        if i in used_a or j in used_b:
            continue
        used_a.add(i)
        used_b.add(j)
        pairs.append((ua[i], ub[j], d))
    # second pass: same kind at the same place (< 1 m) but another class (a converter stand-in / remap)
    cand = sorted(((dist(x["pos"], y["pos"]), i, j) for i, x in enumerate(ua) for j, y in enumerate(ub)
                   if i not in used_a and j not in used_b and x["k"] == y["k"]), key=lambda t: t[0])
    for d, i, j in cand:
        if d > 100 or i in used_a or j in used_b:
            continue
        used_a.add(i)
        used_b.add(j)
        pairs.append((ua[i], ub[j], d))
    return pairs, [x for i, x in enumerate(ua) if i not in used_a], [y for j, y in enumerate(ub) if j not in used_b]


def by_group(units):
    g = {}
    for u in units:
        g.setdefault(u.get("group", -1), []).append(u)
    return g


def diff_snap(l1, ours, tol=300.0):
    out = []
    # group -1 (LP1 255) = units nobody placed: carried weapons / gear (at 0,0,0 or on a character): left out
    gl = {g: v for g, v in by_group(l1).items() if g != -1}
    go = {g: v for g, v in by_group(ours).items() if g != -1}
    for g in sorted(set(gl) | set(go), key=lambda x: (x is None, x)):
        a, b0 = gl.get(g, []), go.get(g, [])
        b = [u for u in b0 if not u.get("dormant")]     # ours: spawned ahead of the zone, asleep = not there yet in LP1
        dormant = len(b0) - len(b)
        pairs, oa, ob = match_units(a, b)
        # characters walk: 15 m for H / V / A (their AI moves them), 3 m for placed objects and pickups
        moved = [(x, y, d) for x, y, d in pairs if d > (1500.0 if x["k"] in "HVA" else tol)]
        swapped = [(x, y) for x, y, d in pairs if x["class"] != y["class"]]
        cls = lambda us: dict(sorted(((c, sum(1 for u in us if u["class"] == c)) for c in {u["class"] for u in us})))
        out.append({"group": g, "lp1": len(a), "ours": len(b), "lp1_classes": cls(a), "ours_classes": cls(b),
                    "matched": len(pairs), "max_delta_cm": round(max((d for _, _, d in pairs), default=0), 1),
                    "moved": [{"class": x["class"], "lp1": x["pos"], "ours": y["pos"], "delta_cm": round(d, 1)} for x, y, d in moved],
                    "only_lp1": [{"class": x["class"], "pos": x["pos"], "life": x.get("life")} for x in oa],
                    "only_ours": [{"class": y["class"], "pos": y["pos"], "life": y.get("life")} for y in ob],
                    "class_differs": [{"lp1": x.get("lp1_class", x["class"]), "ours": y["class"], "pos": y["pos"]} for x, y in swapped],
                    "ours_dormant": dormant, "ok": not oa and not ob and not moved and not swapped})
    return out


def event_sets(ev, side, stage=None):
    import re
    s = {"flags_set": set(), "groups_woken": set(), "zones_fired": set(), "killed": {}, "spawned": {}, "radio": set(),
         "messages": set(), "music": set(), "voices": set()}
    for e in ev:
        k = e.get("kind")
        if k == "lp1_flag" and e.get("value") == 1:
            s["flags_set"].add((e["fkind"], e["no"]))
        elif k == "lp1_group_woken":
            s["groups_woken"].add(e["group"])
        elif k == "lp1_zone_fired":
            s["zones_fired"].add("h%d" % e["zone"])
        elif k == "lp1_log":
            t = e.get("text", "")
            if " group " in t and "woken" in t:
                try:
                    s["groups_woken"].add(int(t.split(" group ")[1].split()[0]))
                except ValueError:
                    pass
            if t.startswith("zone h") and " fired" in t:
                s["zones_fired"].add(t.split()[1])
        elif k == "unit_killed":
            c = CLASS_MAP.get(e.get("class"), e.get("class"))
            s["killed"][c] = s["killed"].get(c, 0) + 1
        elif k == "unit_spawned":
            c = CLASS_MAP.get(e.get("class"), e.get("class"))
            s["spawned"][c] = s["spawned"].get(c, 0) + 1
        elif k == "lp1_radio":
            s["radio"].add(e.get("no", e.get("text")))
            if e.get("key"):
                s["messages"].add(e["key"])           # ours: the line shown, "kind:no"
        elif k == "lp1_msg" or (isinstance(k, int) and "key" in e):   # (2026-11-07 runs: field "kind" clobbered)
            if not stage or e.get("stage") in (None, stage):
                s["messages"].add(e["key"])           # LP1: AreaHit message (kind:no), this stage's only
        elif k == "lp1_music":
            s["music"].add(e["bgm"].upper())
        elif k == "lp1_radio_voice":
            s["voices"].add(e["msg"])
        elif k == "ours_log":
            t = e["text"]
            for m in re.findall(r"BGM[0-9a-fA-F]{5}", t):
                if "plays" in t or "starts" in t or "music" in t.lower():
                    s["music"].add(m.upper())
            m = re.search(r"speak \S+ message (\d+)", t)
            if m:
                s["voices"].add(int(m.group(1)))
    if side == "ours":   # our radio events carry text; the flag word [8] (kind 16) has the numbers
        s["radio"] = {no for (k, no) in s["flags_set"] if k == 16}
    return s


def report(stage, outdir):
    l1 = json.load(open(os.path.join(outdir, "lp1.json"))) if os.path.exists(os.path.join(outdir, "lp1.json")) else None
    ou = json.load(open(os.path.join(outdir, "ours.json"))) if os.path.exists(os.path.join(outdir, "ours.json")) else None
    md = ["# %s: LP1 vs our build (compare.py, %s)" % (stage, time.strftime("%Y-%m-%d %H:%M")), ""]
    md.append("LP1 run: %s; ours: %s (copy). Units: kinds %s, without you and our AI partners. Position tolerance 3 m (objects, pickups) / 15 m (characters: their AI moves them)."
              % (l1 and l1["started"] or "missing", ou and ou["started"] or "missing", KINDS))
    h = ["<!doctype html><meta charset=utf-8><title>%s LP1 vs ours</title><style>body{font:14px system-ui;background:#111;color:#ddd;margin:16px}"
         "img{width:49%%;margin:2px 0}table{border-collapse:collapse;margin:8px 0}td,th{border:1px solid #444;padding:3px 6px;font-size:12px;vertical-align:top}"
         ".bad{color:#f88}.ok{color:#8f8}h2{border-top:1px solid #444;padding-top:8px}</style><h1>%s: LP1 (left) vs ours (right)</h1>" % (stage, stage)]
    diffs = {}
    if l1:   # remap with the current table (older JSONs kept the LP1 class)
        for snap in l1["snaps"].values():
            for u in snap:
                u.setdefault("lp1_class", u["class"])
                u["class"] = CLASS_MAP.get(u["lp1_class"], u["lp1_class"])
    if l1 and ou:
        for name in [n for n in l1["snaps"] if n in ou["snaps"]]:
            diffs[name] = diff_snap(l1["snaps"][name], ou["snaps"][name])
    views = list((l1 or ou or {"views": {}})["views"].keys())
    for v in views:
        h.append("<h2>view %s</h2>" % html.escape(v))
        for side in (l1, ou):
            png = side and side["views"].get(v, {}).get("png")
            h.append('<img src="%s">' % (os.path.basename(png) if png else ""))
        if v in diffs:
            h.append(snap_html(diffs[v]))
    md += ["", "## Units per snapshot and group", ""]
    for name, d in diffs.items():
        bad = [g for g in d if not g["ok"]]
        md.append("### %s: %d groups, %d differ" % (name, len(d), len(bad)))
        for g in d:
            if g["ok"]:
                continue
            md.append("- group %s: LP1 %d %s / ours %d %s%s; matched %d (max delta %.0f cm)" % (
                g["group"], g["lp1"], g["lp1_classes"], g["ours"], g["ours_classes"],
                " (+%d dormant)" % g["ours_dormant"] if g["ours_dormant"] else "", g["matched"], g["max_delta_cm"]))
            for x in g["only_lp1"][:12]:
                md.append("  - only in LP1: %s at %s" % (x["class"], fmt(x["pos"])))
            for x in g["only_ours"][:12]:
                md.append("  - only in ours: %s at %s" % (x["class"], fmt(x["pos"])))
            for x in g["class_differs"][:12]:
                md.append("  - class differs at %s: LP1 %s, ours %s" % (fmt(x["pos"]), x["lp1"], x["ours"]))
            for x in g["moved"][:12]:
                md.append("  - moved %s: LP1 %s, ours %s (%.0f cm)" % (x["class"], fmt(x["lp1"]), fmt(x["ours"]), x["delta_cm"]))
        if name not in views:
            h.append("<h2>snapshot %s</h2>%s" % (html.escape(name), snap_html(d)))
    if l1 and ou and (l1.get("walks") or ou.get("walks")):
        md += ["", "## Walks (on foot from the start to the target; reached = within 1.1 m)", ""]
        for w in sorted(set(l1.get("walks", {})) | set(ou.get("walks", {}))):
            x, y = l1.get("walks", {}).get(w, {}), ou.get("walks", {}).get(w, {})
            md.append("- %s: LP1 %s (closest %s cm) / ours %s (closest %s cm)" % (
                w, "reached" if x.get("reached") else "NOT reached", x.get("closest_cm", "?"),
                "reached" if y.get("reached") else "NOT reached", y.get("closest_cm", "?")))
    if l1 and ou:
        a, b = event_sets(l1["events"], "lp1", stage), event_sets(ou["events"], "ours", stage)
        md += ["", "## Events (whole run)", ""]
        h.append("<h2>events</h2><table><tr><th>what</th><th>LP1 only</th><th>ours only</th><th>both</th></tr>")
        for key in ("flags_set", "groups_woken", "zones_fired", "radio", "messages", "music", "voices"):
            only_a, only_b, both = sorted(a[key] - b[key], key=str), sorted(b[key] - a[key], key=str), sorted(a[key] & b[key], key=str)
            md.append("- %s: LP1 only %s; ours only %s; both %d" % (key, only_a or "-", only_b or "-", len(both)))
            h.append("<tr><td>%s</td><td class=bad>%s</td><td class=bad>%s</td><td>%s</td></tr>" % (key, only_a or "", only_b or "", both))
        for key in ("killed", "spawned"):
            cls = sorted(set(a[key]) | set(b[key]))
            row = ", ".join("%s %d/%d" % (c, a[key].get(c, 0), b[key].get(c, 0)) for c in cls if a[key].get(c, 0) != b[key].get(c, 0))
            md.append("- units %s (LP1/ours, differing only): %s" % (key, row or "same"))
            h.append("<tr><td>units %s</td><td colspan=3>%s</td></tr>" % (key, html.escape(row or "same")))
        h.append("</table>")
    open(os.path.join(outdir, "summary.md"), "w").write("\n".join(md) + "\n")
    open(os.path.join(outdir, "index.html"), "w").write("\n".join(h))
    print("report:", os.path.join(outdir, "index.html"))
    return diffs


def fmt(p):
    return "(%s)" % ", ".join("%.0f" % v for v in p) if p else "?"


def snap_html(d):
    r = ["<table><tr><th>group</th><th>LP1</th><th>ours</th><th>max delta</th><th>only LP1</th><th>only ours</th><th>moved &gt; 3 m</th></tr>"]
    for g in d:
        r.append("<tr class=%s><td>%s</td><td>%d %s</td><td>%d %s</td><td>%.0f cm</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
            "ok" if g["ok"] else "bad", g["group"], g["lp1"], html.escape(str(g["lp1_classes"])), g["ours"],
            html.escape(str(g["ours_classes"])), g["max_delta_cm"],
            "<br>".join("%s %s" % (x["class"], fmt(x["pos"])) for x in g["only_lp1"][:10]),
            "<br>".join("%s %s" % (x["class"], fmt(x["pos"])) for x in g["only_ours"][:10]),
            "<br>".join("%s %.0f cm" % (x["class"], x["delta_cm"]) for x in g["moved"][:10])))
    return "\n".join(r) + "</table>"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("views", nargs="?")
    ap.add_argument("--side", default="both", choices=["both", "lp1", "ours", "report"])
    ap.add_argument("--copy", default="LP2z")
    ap.add_argument("--lp1", default=os.environ.get("LP1_INSTANCE", "LP1run"),
                    help="LP1 copy to drive (LP1run, LP1b..: make_lp1_copy.ps1; Mirror 2026-11-07)")
    ap.add_argument("--settle", type=float, default=4.0)
    ap.add_argument("--speed", type=float, default=1.0, help="ours side under the door's `time speed x` (test-only "
                    "fixed game step; waits on the game clock, event times in game seconds; falls back to 1x on a stage "
                    "that doesn't reach 1.2x). LP1's side always runs at 1x")
    ap.add_argument("--seed", type=int, default=0, help="ours side: `time seed n` after the load (LP2's random state)")
    ap.add_argument("--no-notarget", action="store_true", help="god only: enemies target you and fight as in play")
    ap.add_argument("--partners", action="store_true", help="ours: keep the co-op enemy-life factor of the copy's "
                    "[Rules] Lp1Partners (default: solo factor, `mission tough humans 1 bots 0`, as LP1 has no partners)")
    ap.add_argument("--keep-lp1", action="store_true", help="leave LP1 running afterwards (else stop + save restore)")
    ap.add_argument("--out", help="output folder (default work/scratch/compare/<stage>); for a fresh ours run next to an older LP1 run, copy its lp1.json in")
    a = ap.parse_args()
    global NO_NOTARGET, PARTNERS
    NO_NOTARGET = a.no_notarget
    PARTNERS = a.partners
    L.set_instance(a.lp1)
    stage = L.norm_stage(a.stage)
    outdir = a.out or os.path.join(ROOT, "work", "scratch", "compare", stage)
    os.makedirs(outdir, exist_ok=True)
    steps = parse_views(a.views, stage) if a.views else default_tour(stage)
    if a.side in ("both", "ours"):
        run_side(Ours(a.copy, a.speed, a.seed), stage, steps, outdir, a.settle)
    if a.side in ("both", "lp1"):
        try:
            run_side(Lp1(), stage, steps, outdir, a.settle)
        finally:
            if not a.keep_lp1:
                if L.door_open():
                    L.stop()
                else:
                    print("save restored from:", L.restore_save())
    report(stage, outdir)


if __name__ == "__main__":
    main()
