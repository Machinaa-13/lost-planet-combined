#!/usr/bin/env python3
r"""Diff a whole mission, LP1 vs ours, in one command (MissionDiff, 2026-12-02).

    python work\tools\missiondiff.py s223|s104|s111|m0|m1 [--lp1-ref auto|DIR[,DIR...]] [--refs 4]
                                     [--ours LP2x | --ours-json DIR] [--quick | --speed 3] [--seed 7]
                                     [--lp1-live LP1x] [--no-views] [--tol 2.0] [--top 20] [--out DIR]

What it does for every stage of the target (m0 = s223, m1 = s104 + s111):
 1. The route. The LP1 side is a REFERENCE recording: compare.py's lp1.json (+ the views' PNGs) of the same tour,
    newest first (--lp1-ref auto: work\scratch\missiondiff\lp1ref\<stage>\* then work\scratch\parity\run*\<stage>\;
    up to --refs of them with the same step list, so LP1's own run-to-run spread is known). The ours side replays that
    reference's exact steps (gotos, waits, views, snaps, kills) with the same cheats (god; notarget as LP1 had it) in a
    game copy through the door (compare.Ours), or --ours-json reuses an ours.json already recorded.
    --lp1-live LP1x records a NEW reference first (LP1 test copy through lp1safe + lp1door, read-only Frida effect
    tracer tools\frida\lp1_fxtrace.py; only while Chris's game\LP2 is not running): the only way to get LP1's effects
    and act samples, which compare.py's older references don't carry.
 2. What is recorded, per unit class, with the time since stage start:
      flag (13/x, 14/x, 16/x radio bits ...), zone (fire-once AreaHit), group (AreaSet wakes), msg (radio / zone
      subtitles), voice / page (spoken lines), music / music_off / music_call, amb (ambience beds), click (radio
      clicks), menu (SYSTEM_00 hint / menu sounds), se BANK:req (+ positional or 2D), fx (effects by name: LP1 path
      last part, ours EFL with _g / _v / ev_ stripped), spawn / kill per class, obj (object state changes = doors,
      breakables; broken = an object killed), act (per class: entries into mode 3 = hit reaction, 4 = death, and every
      (mode, step) seen; sampled every 0.5 s on both sides through the doors), clear, plus a FLIP image score per
      tour view (tools\flipdiff.py).
 3. Alignment. Both sides are cut at their teleports (the tour's steps, paired by position as timeline.py does); the
    stage load and every paired step arrival are anchors of a piecewise-linear map ours time -> LP1 time. Scripted
    events (flag / zone / group / msg / voice / music / clear) are judged on that map; everything else (sounds,
    effects, spawns, kills, objects, acts) on a finer map that also goes through the scripted events both sides share
    (so a sound that follows a late flag is not counted late twice). Each key's occurrences are matched in order
    within a window; leftovers are missing / extra.
 4. Verdicts, ranked: MISSING (LP1 has it, ours never), EXTRA (ours only), COUNT (ours outside LP1's min..max over
    the references), TIMING (median offset beyond --tol in every reference, same sign), POSITIONAL (2D vs 3D), VIEW
    (FLIP mean per view). Score = category weight x size x agreement (share of LP1 references that agree), so LP1's
    own run-to-run noise ranks low.
Output (work\scratch\missiondiff\<target>\<time>\, or --out): report.md (summary, top 20, every item by category,
views, timings), report.json (items + per-stage data), top20.md; ours.json / PNGs per stage under <stage>\. A copy of
top20.md + report.md also goes to work\scratch\missiondiff\<target>\latest\.
Never commit the outputs (recordings from the games: team-brief HARD RULE); regenerate with the command above.

Speed: an ours tour is compare.py's (s223 ~4 min, s104 ~3.5 min, s111 ~1.5 min at 1x). --quick = door `time speed 3`
+ `time seed 7` (s223 / s111 ~2x faster; s104 falls back to 1x by itself); voice / page timings are not judged then
(voice streams run on wall time: Turbo.md). Diff + images take seconds. Keep a copy warm between runs
(gamecopy\warm.py ensure); --no-views skips the shots (~2.5 s each).
"""
import argparse
import glob
import json
import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
from collections import Counter, defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
MAIN_WORK = os.path.join(ROOT, "work")
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
sys.path.insert(0, os.path.join(WORK, "door"))
os.environ.setdefault("LPC_AGENT", "missiondiff")
if not os.path.exists(os.path.join(WORK, "lp1ref", "build", "lp1safe.exe")):   # a worktree: the rig isn't in git
    os.environ.setdefault("LP1REF_BUILD", os.path.join(MAIN_WORK, "lp1ref", "build"))
import compare as C   # noqa: E402  (compare.py: tour runner, Ours / Lp1 sides)
import cues as CU      # noqa: E402  (cues.py: audio normalisation)
import timeline as T   # noqa: E402  (timeline.py: steps, pairing)
import lp1door as L    # noqa: E402


SCRATCH = os.path.join(MAIN_WORK, "scratch")
OUTROOT = os.path.join(SCRATCH, "missiondiff")
TARGETS = {"m0": ["s223"], "m1": ["s104", "s111"]}
SCRIPTED = {"flag", "zone", "group", "msg", "voice", "page", "music", "music_off", "music_call", "clear"}
WEIGHT = {"clear": 12, "zone": 10, "msg": 10, "voice": 9, "group": 8, "music": 8, "flag": 7, "music_off": 5,
          "music_call": 2, "page": 4, "kill": 5, "obj": 5, "spawn": 2, "amb": 4, "click": 2, "menu": 3,
          "se_obj": 5, "se_unit": 2.5, "se": 3, "fx": 3, "act_mode": 2, "act": 0.6, "view": 6}
WINDOW = {"scripted": 20.0, "other": 4.0}
# LP1 class -> ours class where the converter deliberately uses another one (lp1_osf REMAP / PICKUP_REMAP, the
# Green Eye host, the squad VS model): applied only when ours never shows the LP1 class itself
CLASS_REMAP = dict(C.CLASS_MAP)
CLASS_REMAP.update({"uAk10": "uAk20", "uVs08": "uVs00"})
OBJ_SE = re.compile(r"^(OM_|EF_|SE_)", re.I)
# Known, decided differences (audit.py RULES / checklist rows): still listed, labelled, score x 0.2.
# (category regex, class regex, key regex, stage or None, label)
KNOWN = [
    (r"^obj$", r"^uOm8606$", r".", None, "REMAP: LP1's invisible collision partner of the NEVEC structures; ours has "
     "walk_props.sbc collision instead of a unit (audit RULES, s223-CO02 / OB03)"),
    (r"^se$", r"", r"^(HM_2600|EP1_PL_VO|HM_COMMON:)", None, "REMAP: you play Wayne on LP2's uHm22 rig: LP2's player "
     "banks (m01-PF06 / PF07 by design)"),
    (r"^flag$", r"", r"^(13/15|13/5|1/1|2/1)=1$", "s223", "NOISE when TIMING: set in the tutorial Akrid's death frame; "
     "when it dies follows the squad's fight (audit RULES, s223-FL06 / SQ04)"),
    (r"^se$", r"", r"^(HM_0000|HM_COMMON_00):(156|157|158|27|32|35|66|5|6|21|33|41|42|50|107|128|100)$", None,
     "NOISE when EXTRA: the tour's god differs: LP1's is the invincibility timer (hits don't land), ours keeps your "
     "life only (cheats.cpp), so your hurt / knock-down sounds play in ours (Sound11's table)"),
    (r"^msg$", r"", r".", None, "NOISE when TIMING: LP1's lp1_msg is the request, ours' lp1_radio the line shown "
     "(timeline.py): judge the voice line's timing instead"),
    (r"^voice$", r"", r"^9$", "s223", "NOISE: a tour artifact (LP1 drops message 9 when the tour teleports into h17; "
     "s223-AU09)"),
]


def known(it):
    for c, cl, k, st, label in KNOWN:
        if re.search(c, it["cat"]) and re.search(cl, it.get("cls") or "") and re.search(k, it["key"]) \
                and (st is None or st == it.get("stage")):
            if label.startswith("NOISE when TIMING") and it["kind"] != "TIMING":
                continue
            if label.startswith("NOISE when EXTRA") and it["kind"] != "EXTRA":
                continue
            return label
    return None


def log(s):
    print("[%s] %s" % (time.strftime("%H:%M:%S"), s), flush=True)


def stop_requested():
    return os.path.exists(os.path.join(MAIN_WORK, "STOP"))


# =============================================================== samplers (acts) and recorders
class Sampler(threading.Thread):
    """every `every` s (side clock): the side's characters (H V A) -> (mode, step) from the rno word, transitions
    only. Stamped with the side's clock; the tour's gotos are stamped with the same clock (marks), so the samples are
    put on the event ring's clock by the teleports later (ring_clock)."""

    def __init__(self, side, every=0.5):
        super().__init__(daemon=True)
        self.side, self.every, self.out, self.last, self.halt = side, every, [], {}, threading.Event()
        self.errors = 0

    def run(self):
        while not self.halt.is_set():
            t0 = time.time()
            try:
                now = self.side.clock()
                for ref, cls, rno, life in self.side.act_rows():
                    if rno is None:
                        continue
                    ms = ((rno >> 8) & 0xFF, (rno >> 16) & 0xFF)
                    if self.last.get(ref) != ms:
                        self.last[ref] = ms
                        self.out.append([round(now, 3), ref, cls, ms[0], ms[1], life])
            except Exception:   # noqa: BLE001  (a loading stage, a busy pipe: next tick)
                self.errors += 1
            self.halt.wait(max(0.05, self.every / getattr(self.side, "speed", 1.0) - (time.time() - t0)))

    def stop(self):
        self.halt.set()
        self.join(5)


class OursMD(C.Ours):
    """compare.Ours (which now does the second-tour mission fresh, hint flags, `cheat god lp1` and refused-teleport
    retries itself) + `who events on` (effect_spawned), the act sampler, goto marks on the game clock"""

    def __init__(self, copy, speed=1.0, seed=0, sample=0.5):
        super().__init__(copy, speed, seed)
        self.marks, self.sample = [], sample
        self.sampler = None

    def clock(self):
        return self.gnow()

    def raw_reads(self, paths):
        for attempt in range(20):
            try:
                return self.reads(paths)
            except OSError:
                time.sleep(0.05)
        return [None] * len(paths)

    def partner_units(self):
        """our AI partners (LP1 has none): the units `party status` names (parked or not), re-read every 5 s.
        Foes2 2026-12-03: the old rule "below y -9000 = parked" dropped every s104 / s111 unit (floors at -17000..-18000)"""
        now = time.time()
        if now - getattr(self, "_party_t", -1e9) > 5.0:
            self._party_t, units = now, set()
            try:
                r = self.c("party", "status")
                for key in ("parked", "party", "partners"):
                    for x in r.get(key) or []:
                        if isinstance(x, dict):
                            for f in ("unit", "addr"):
                                if x.get(f):
                                    try:
                                        units.add(int(str(x[f]), 16))
                                    except ValueError:
                                        pass
            except Exception:   # noqa: BLE001
                pass
            self._party = units
        return self._party

    def act_rows(self):
        r = self.c("units", "--kind", "HVA", "--limit", "0", "--raw")
        partners = self.partner_units()
        us = [u for u in r.get("units", []) if u.get("addr") and not u.get("you")
              and int(str(u["addr"]), 16) not in partners]
        vals = self.raw_reads(["@%s+0x18:u32" % u["addr"] for u in us])
        return [(u["ref"], u["class"], v, u.get("life")) for u, v in zip(us, vals)]

    def fxtwin(self, snow=True):
        """Fx3 / Fx4's `fxtwin status` counters (when the build has them): every LP1 set our twin rules made, not rate
        limited like the door's effect_spawned (one per name + starter per 0.25 s)"""
        try:
            r = self.c("fxtwin", "status")
            r = r if r.get("ok") and ("rules" in r or "feet" in r) else None
        except Exception:   # noqa: BLE001
            r = None
        try:   # (snow=False before the load: SnowFeel resets its counters at every stage load) Fx5 2026-12-08: SnowFeel's steps / jumps / prints per LP1 set (hm__00 / 50 / 01 / 02 / 05 / 03 / 10 / 51)
            sf = self.c("snowfeel", "status") if snow else {}
            sets = sf.get("sets") if sf.get("ok") else None
            if sets:
                r = r or {"ok": True, "rules": []}
                r["rules"] = list(r.get("rules", [])) + ["snowfeel -> %s (%d ok)" % (k, int(n)) for k, n in sets.items()]
        except Exception:   # noqa: BLE001
            pass
        return r

    def load(self, stage):
        self.c("who", "events", "on")
        self.fx_before = self.fxtwin(snow=False)
        super().load(stage)
        self.sampler = Sampler(self, self.sample)
        self.sampler.start()

    def goto(self, p):
        self.marks.append(self.clock())
        if super().goto(p) is False:   # refused for 20 s: no teleport in the ring for this mark
            self.marks.pop()
        else:
            self.marks[-1] = self.clock()

    def status(self):
        if self.sampler:
            self.sampler.stop()
        self.fx_after = self.fxtwin()
        try:
            self.c("who", "events", "off")
        except Exception:   # noqa: BLE001
            pass
        return super().status()


FXTWIN_RX = re.compile(r"->\s*(\S+)\s*\((\d+) ok|^breath\s+(\S+)\s.*?\((\d+) ok")


def fxtwin_counts(before, after):
    """per LP1 set name (fx_key): sets our fxtwin rules made during the tour (after - before)"""
    def tally(st):
        out = Counter()
        for line in (st or {}).get("rules", []) + (st or {}).get("feet", []):
            m = FXTWIN_RX.search(str(line))
            if m:
                name, n = (m.group(1), m.group(2)) if m.group(1) else (m.group(3), m.group(4))
                k = fx_key(name)
                if k:
                    out[k] += int(n)
        return out
    if not after:
        return {}
    a, b = tally(after), tally(before)
    return {k: v - b.get(k, 0) for k, v in a.items() if v - b.get(k, 0) > 0}


class Lp1MD(C.Lp1):
    """compare.Lp1 + the act sampler and the read-only Frida effect tracer (attached right after LP1 starts)"""

    def __init__(self, inst, fx_out, sample=0.5):
        self.inst, self.fx_out, self.marks, self.sample = inst, fx_out, [], sample
        self.sampler, self.tracer = None, None

    def clock(self):
        return time.time()

    def act_rows(self):
        r = L.call("units", "--kind", "HVA", "--limit", "0")
        rows = []
        for u in r.get("units", []):
            if u.get("you"):
                continue
            try:
                rno = int(str(u.get("rno")), 16)
            except (TypeError, ValueError):
                rno = None
            rows.append((u["ref"], u["class"], rno, u.get("life")))
        return rows

    def start_tracer(self):
        py = os.path.join(ROOT, "tools", "venv-frida", "Scripts", "python.exe")
        if os.path.exists(self.fx_out + ".stop"):
            os.remove(self.fx_out + ".stop")
        self.tracer = subprocess.Popen([py, os.path.join(HERE, "frida", "lp1_fxtrace.py"), self.inst, self.fx_out, "3000"],
                                       creationflags=0x08000000, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        t0 = time.time()
        while time.time() - t0 < 30:
            if os.path.exists(self.fx_out) and '"ready"' in open(self.fx_out).read(4096):
                log("lp1: effect tracer attached")
                return
            if self.tracer.poll() is not None:
                break
            time.sleep(0.5)
        log("lp1: WARNING effect tracer did not attach (no LP1 effects in this reference)")

    def stop_tracer(self):
        if self.tracer:
            open(self.fx_out + ".stop", "w").close()
            try:
                self.tracer.wait(15)
            except subprocess.TimeoutExpired:
                self.tracer.kill()

    def load(self, stage):
        L.guard()
        if L.door_open() and not L.mine(C.AGENT):
            raise RuntimeError("LP1 %s runs for someone else (%s)" % (self.inst, L.owner() or "unknown"))
        self.seq = L.call("events", "seq")["seq"] if L.door_open() else 0
        self.buf, self.lost = [], None
        if not L.door_open():
            L.start(1500, agent=C.AGENT)
            self.start_tracer()
            L.newgame(stage=stage)
        else:
            st = L.status()
            if not L.in_gameplay(st):
                raise RuntimeError("LP1 runs but is not in gameplay; stop it (lp1door.py stop) and rerun")
            if not self.tracer:
                self.start_tracer()
            L.warp(stage)
        time.sleep(2)
        L.call("god", "on")
        L.call("notarget", "off" if C.NO_NOTARGET else "on")
        self.sampler = Sampler(self, self.sample)
        self.sampler.start()

    def goto(self, p):
        self.marks.append(self.clock())
        super().goto(p)

    def status(self):
        if self.sampler:
            self.sampler.stop()
        return super().status()


def plan_from_ref(ref, stage=None):
    """the reference's exact steps: the stage's views file when its step list is the reference's (walk seconds, snap
    radii are only there), else rebuilt from compare.run_side's res['steps'] + views + walks"""
    vf = os.path.join(WORK, "lp1ref", "views", "%s.txt" % (stage or ref.get("stage", "")))
    if os.path.exists(vf):
        try:
            vs = C.parse_views(vf, stage or ref["stage"])
            if [(x[0], x[1] if x[0] != "goto" else [float(v) for v in x[1][:3]]) for x in vs] ==                     [(x[0], x[1] if x[0] != "goto" else [float(v) for v in x[1][:3]]) for x in ref["steps"]]:
                return vs
        except (ValueError, IndexError, KeyError):
            pass
    steps = []
    for s in ref["steps"]:
        k = s[0]
        if k == "goto":
            steps.append(("goto", list(s[1])))
        elif k == "wait":
            steps.append(("wait", float(s[1])))
        elif k == "view":
            v = ref["views"].get(s[1])
            if v:
                steps.append(("view", s[1], list(v["pose"]), v.get("fov", 50)))
        elif k == "snap":
            steps.append(("snap", s[1], 0))
        elif k == "kill":
            steps.append(("kill", s[1]))
        elif k == "walk" and s[1] in ref.get("walks", {}) and "start" in ref["walks"][s[1]]:
            w = ref["walks"][s[1]]
            steps.append(("walk", s[1], list(w["start"]) + list(w["target"]), max(12.0, float(w.get("seconds", 12)) + 2)))
        else:
            raise ValueError("reference step %s can't be replayed (use its views file)" % s)
    return steps


def notarget_of(ref):
    for e in ref.get("events", []):
        if e.get("kind") == "cheat" and e.get("cheat") == "notarget":
            return bool(e.get("on"))
    return True


def record_side(side, stage, steps, outdir, settle, extra_name):
    """compare.run_side + the side's act samples and goto marks in <side>.json"""
    try:
        res = C.run_side(side, stage, steps, outdir, settle)
    finally:   # Sound12 2026-12-02: never leave `who events` on in a copy (also when the tour fails)
        if getattr(side, "name", "") == "ours":
            if side.sampler:
                side.sampler.stop()
            try:
                side.c("who", "events", "off")
            except Exception:   # noqa: BLE001
                pass
    p = os.path.join(outdir, "%s.json" % side.name)
    res = json.load(open(p))
    res["acts"] = side.sampler.out if side.sampler else []
    res["act_errors"] = side.sampler.errors if side.sampler else 0
    res["marks"] = side.marks
    if getattr(side, "fx_after", None):   # Fx4 2026-12-03: unlimited per-set counts of ours' LP1 effects
        res["fxtwin_counts"] = fxtwin_counts(getattr(side, "fx_before", None), side.fx_after)
    res["missiondiff"] = extra_name
    with open(p, "w") as f:
        json.dump(res, f, indent=1)
    return res


# =============================================================== references
def ref_dirs(stage, spec, n):
    if spec and spec != "auto":
        ds = [d if os.path.isabs(d) else os.path.join(ROOT, d) for d in spec.split(",")]
        ds = [os.path.join(d, stage) if not os.path.exists(os.path.join(d, "lp1.json")) else d for d in ds]
        return [d for d in ds if os.path.exists(os.path.join(d, "lp1.json"))]
    cands = glob.glob(os.path.join(OUTROOT, "lp1ref", stage, "*", "lp1.json"))
    cands += glob.glob(os.path.join(SCRATCH, "parity", "run*", stage, "lp1.json"))
    seen, out = set(), []
    for p in sorted(cands, key=os.path.getmtime, reverse=True):
        try:
            started = json.load(open(p)).get("started")
        except (OSError, ValueError):
            continue
        if started in seen:      # parity runs copy the same LP1 side into several folders (run5 = run4's LP1)
            continue
        seen.add(started)
        out.append(os.path.dirname(p))
    # keep the references with the newest one's step list (the same tour)
    if not out:
        return []
    base = [s[0] for s in json.load(open(os.path.join(out[0], "lp1.json")))["steps"]]
    same = [d for d in out if [s[0] for s in json.load(open(os.path.join(d, "lp1.json")))["steps"]] == base]
    return same[:n]


# =============================================================== normalisation
def bank_key(path, req):
    b = (path or "?").replace("/", "\\").split("\\")[-1].upper()
    if (path or "").lower().startswith("lpc\\voice\\sound\\") and b.endswith("P"):
        b = b[:-1]   # lp1_se3d.py's positional copy of LP1 bank X is XP
    return b, "%s:%s" % (b, req if req is not None else "*")


# ours' LP1 conversions: lpc\fx\unit\ev_<esl>_v<n> (event hits), lamp_<esl>_g<n> (door lamps), <esl>_g<n> (groups)
FX_STRIP = [re.compile(r"\.efl$"), re.compile(r"^(ev|lamp)_"), re.compile(r"_[gv]\d+$")]


def fx_key(p):
    r"""LP1 'effect\sl_SH\sh0000' -> 'sh0000'; ours' LP1 conversions 'lpc\fx\unit\ev_sh0000_v3.efl' -> 'sh0000';
    LP2's own 'effect\efl_HM\act_hm___ikd_anchorShot' ->'lp2:efl_hm/act_hm___ikd_anchorshot' (LP2 effects on an LP1
    stage: grouped per folder in the ranking). None for an empty / unreadable name (the door's effect_spawned reads the
    EFL 0.1 s after the ctor: a pooled effect already gone gives garbage bytes)"""
    if not p or not re.match(r"^[ -~]+$", p):
        return None
    parts = p.replace("/", "\\").split("\\")
    if len(parts) >= 3 and parts[0].lower() == "effect" and parts[1].lower().startswith("efl_"):
        return "lp2:%s/%s" % (parts[1].lower(), parts[-1].lower())
    b = parts[-1].lower()
    for _ in range(2):
        for rx in FX_STRIP:
            b = rx.sub("", b)
    # Parity6 2026-12-06: ours' converted sets saved under our own names get LP1's set name back, so they are counted
    # against LP1's creates instead of showing as "LP1 never" + "ours never" (lp1_effects.py UNIT_KINDS / UNIT_SETS,
    # lp1_ak10_fx.py MOVES)
    folder = "\\".join(x.lower() for x in parts[:-1])
    if folder.endswith("fx\\unit"):
        m = re.match(r"(foot|squad|jump|land|roll|down|printsq|print)(_(l|r|snow|deepsnow))?$", b)
        if m:
            return FX_UNIT_ALIAS[m.group(1)]
    elif folder.endswith("fx\\ak10\\moves") and b in FX_AK10_ALIAS:
        return FX_AK10_ALIAS[b]
    return b


FX_UNIT_ALIAS = {"foot": "hm__00", "squad": "hm__50", "jump": "hm__01", "land": "hm__02", "roll": "hm__05",
                 "down": "hm__03", "print": "hm__10", "printsq": "hm__51"}
FX_AK10_ALIAS = {"stomp": "ak1022", "rear": "ak1024", "foot": "ak1001", "muzzle": "ak1009", "beam4": "ak1010",
                 "beam5": "ak1010", "beamhit": "ak1010"}


def fx_family(key):
    """LP2 effects by folder (lp2:efl_hm); LP1 effect sets by family: hm__50 / hm0000 -> hm, ak1001 -> ak10,
    om831700 -> om83, s22301 -> s22, d22x01_09_h -> d22"""
    if key.startswith("lp2:"):
        return key.split("/")[0]
    m = re.match(r"([a-z]+)(\d\d)?", key)
    return (m.group(1) + (m.group(2) or "")) if m else key


def ring_clock(marks, ring_tps):
    """sampler clock -> ring clock through the gotos (mark i = teleport i; the ring may hold more teleports before
    the tour's own, from the load: the tour's are the last len(marks))"""
    if len(ring_tps) > len(marks):
        ring_tps = ring_tps[len(ring_tps) - len(marks):]
    elif len(marks) > len(ring_tps):
        marks = marks[len(marks) - len(ring_tps):]
    pts = list(zip(marks, ring_tps))
    if not pts:
        return None
    if len(pts) == 1:
        off = pts[0][1] - pts[0][0]
        return lambda x: x + off

    def f(x):
        if x <= pts[0][0]:
            return pts[0][1] + (x - pts[0][0])
        for (a0, b0), (a1, b1) in zip(pts, pts[1:]):
            if x <= a1:
                return b0 + (x - a0) * ((b1 - b0) / (a1 - a0) if a1 > a0 else 1.0)
        return pts[-1][1] + (x - pts[-1][0])
    return f


def norm_side(js, side, stage, fx_lines=None):
    """one side's json -> (records [(t, cat, cls, key, attrs)], teleports [(t, pos)], t_load); t on the ring clock"""
    ev = js["events"]
    recs, tps, loads = [], [], []
    fz = T.fire_once_zones(stage)
    for e in ev:
        k, t = e.get("kind"), e.get("t")
        if t is None:
            continue
        if side == "lp1" and k == "teleport":
            tps.append((t, e["pos"]))
        elif side == "ours" and k == "change" and e.get("ckind") == "teleport":
            try:
                tps.append((t, [float(x) for x in str(e.get("new", "")).split(",")[:3]]))
            except ValueError:
                pass
        elif k == "lp1_stage_loaded":
            loads.append((t, e.get("stage")))
    t_load = None
    for t, st in loads:
        if st == stage:
            t_load = t
    if t_load is None:
        t_load = min((e["t"] for e in ev if "t" in e), default=0.0)
    # stage start = your character in the stage: LP1 posts the load 3.2 s (s223) / 9.2 s (s104) before its player
    # unit, ours at the same moment (s223's start zone h30 and groups 50 / 60 then read +3.1 s vs +0.4 s otherwise)
    t_start = next((e["t"] for e in ev if e.get("kind") == "player_unit" and t_load - 0.2 <= e.get("t", -1e9) < t_load + 30),
                   t_load)
    end = None   # left the stage (a jump to the next one)
    for t, st in loads:
        if st != stage and t > t_load:
            end = t if end is None else min(end, t)

    def add(t, cat, cls, key, **attrs):
        if t is None or t < t_load - 0.5 or (end is not None and t >= end):
            return
        recs.append((t, cat, cls, str(key), attrs))
    started, seen_amb = defaultdict(int), {}
    for t, c, key, e in (CU.norm_lp1(ev, stage) if side == "lp1" else CU.norm_ours(ev, stage)):
        if c == "music":
            started[str(key)] += 1
    # ---------------- audio: cues.py's rules (music / voice / page / click / amb / menu), SEs here with their request
    norm = CU.norm_lp1(ev, stage) if side == "lp1" else CU.norm_ours(ev, stage)
    own = set(T.stage_music(stage).values()) | {"BGM00036"}
    for t, c, key, e in norm:
        if c in ("music", "music_off", "music_call"):
            b = str(key).split(">")[0].upper()
            if b.startswith("BGM") and b not in own:
                continue
            if c == "music_off" and (str(key).startswith("demo:") or not started[str(key)]):
                continue   # a cut-scene track ends with its demo; a track this side never started here (the borrowed
                           # area's LP2 music stopped at the load) is not heard
            if str(key).startswith("demo:") and t < t_start + 20:
                continue   # the opening demos: both tours skip them, each its own way (LP1 flow rows, ours demo skip)
            add(t, c, "", key)
        elif c == "amb":
            if not seen_amb.get(key):   # LP1 re-requests a SEQ_BGS bed every period, ours loops one wave (cues.py)
                seen_amb[key] = 1
                add(t, c, "", key)
        elif c == "menu":
            if t >= t_start - 0.5:   # LP1's references come in through the InterMission screen: not the stage's
                add(t, c, "", key)
        elif c in ("voice", "page", "click"):
            add(t, c, "", key)
    # ---------------- everything else
    msg_last = {}
    for e in ev:
        k, t = e.get("kind"), e.get("t")
        if t is None:
            continue
        if k == "lp1_flag":
            if e["value"] == 0 and t < t_start + 1.0:
                continue   # ours clears the mission words at the load (mission fresh / warp); LP1 logs no clears there
            add(t, "flag", "", "%d/%d=%d" % (e["fkind"], e["no"], e["value"]))
        elif k == "lp1_zone_fired" and side == "lp1":
            add(t, "zone", "", "h%d" % e["zone"])
        elif k == "lp1_group_woken" and side == "lp1":
            if e["group"] != 0:   # group 0 = awake from the load (ours logs no wake for it)
                add(t, "group", "", e["group"])
        elif k == "lp1_msg" and side == "lp1":
            if e.get("stage") in (None, stage):
                add(t, "msg", "", e["key"])
        elif k == "lp1_radio" and side == "ours":
            kk = e.get("key", e.get("text", ""))
            if t - msg_last.get(kk, -1e9) > 30:   # 2nd.. subtitle page of the same message: "page" (cues.py)
                add(t, "msg", "", kk)
            msg_last[kk] = t
        elif k in ("lp1_clear", "lp1_clear_requested") and side == "lp1":
            add(t, "clear", "", "clear")
        elif k == "lp1_log" and side == "ours":
            txt = e.get("text", "")
            m = re.match(r"zone (h\d+) fired", txt)
            if m and (fz is None or m.group(1) in fz):
                add(t, "zone", "", m.group(1))
            m = re.match(r"s\d+: group (\d+) woken", txt)
            if m and m.group(1) != "0":
                add(t, "group", "", m.group(1))
            if re.search(r"MISSION \d+ COMPLETE|mission cleared|requestMissionClear|Lp1MissionRequestClear", txt):
                add(t, "clear", "", "clear")
        elif k == "lp1_se_req" and side == "lp1":
            b, key = bank_key(e.get("path"), e.get("request"))
            if b.startswith("RV_") or b.startswith("SEQ_BGS") or b == "SYSTEM_00":
                continue
            add(t, "se", "", key, pos=bool(e.get("sub")))
        elif k == "cue_se" and side == "ours":
            p = (e.get("path") or "").lower()
            b, key = bank_key(e.get("path"), e.get("request"))
            if b.startswith("RV_") or b.startswith("SEQ_BGS") or b == "SYSTEM_00" or "\\menu\\" in p or "\\sound\\amb" in p:
                continue
            add(t, "se", "", key, pos=bool(e.get("sub")))
        elif k == "effect_spawned" and side == "ours":
            fk = fx_key(e.get("efl"))
            if fk:
                add(t, "fx", "", fk, by=e.get("by"))
        elif k == "unit_spawned":
            # the load's own bulk appears differently on both sides (pools, sleeping units); carried weapons (W) come
            # and go with their owners
            if t > t_start + 3.0 and e.get("k") != "W":
                add(t, "spawn", e.get("class", "?"), e.get("class", "?"))
        elif k == "unit_killed":
            cls = e.get("class", "?")
            add(t, "kill", cls, "broken" if e.get("k") == "O" else "killed")
        elif k == "unit_state":
            add(t, "obj", e.get("class", "?"), "state")
    # ---------------- LP1 effects (Frida tracer, wall clock -> ring clock through the gotos)
    if side == "lp1" and fx_lines:
        f = ring_clock(js.get("marks", []), [t for t, _ in tps])
        if f:
            for x in fx_lines:
                if x.get("k") == "fx" and fx_key(x.get("path")):
                    add(f(x["w"]), "fx", "", fx_key(x.get("path")), caller=x.get("caller"))
    # ---------------- acts (sampler clock -> ring clock)
    if js.get("acts"):
        f = ring_clock(js.get("marks", []), [t for t, _ in tps])
        if f:
            seen = {}
            for t, ref, cls, mode, step, life in js["acts"]:
                tt = f(t)
                prev = seen.get(ref)
                seen[ref] = (mode, step)
                if prev is None:
                    continue   # first sight: not a transition
                if prev[0] != mode and mode in (3, 4):
                    add(tt, "act_mode", cls, "mode%d" % mode)
                add(tt, "act", cls, "%d/%02X" % (mode, step))
    recs.sort(key=lambda r: r[0])
    # Sound12 2026-12-02: every LP1 tour teleport makes Wayne land and turn in place (HM_0000 1 / 143, turn-stop 22 / 86 /
    # 85 / 82 / 84, MT_FOOT_BOOTS 0 within 0.35 s); ours' door teleport does neither. SEs in the first 0.5 s after each
    # teleport are left out on both sides (a tour artifact, not the game).
    tp_t = sorted(t for t, _ in tps)
    if tp_t:
        import bisect
        def after_tp(t):
            i = bisect.bisect_right(tp_t, t) - 1
            return i >= 0 and t - tp_t[i] < 0.5
        recs = [r for r in recs if not (r[1] == "se" and after_tp(r[0]))]
    # effects: the door's effect_spawned is one per path + starter per 0.25 s; LP1's tracer logs every create. Both
    # sides are cut to one per name per 0.25 s so the counts compare (bursts, not particles)
    last, out = {}, []
    for r in recs:
        if r[1] == "fx":
            if r[0] - last.get(r[3], -1e9) < 0.25:
                continue
            last[r[3]] = r[0]
        out.append(r)
    return out, tps, t_start


# =============================================================== alignment
def monotone(pairs):
    """longest chain increasing in both coordinates (anchors that cross are dropped)"""
    pairs = sorted(pairs)
    n = len(pairs)
    if not n:
        return []
    best, prev = [1] * n, [-1] * n
    for i in range(n):
        for j in range(i):
            if pairs[j][0] < pairs[i][0] and pairs[j][1] < pairs[i][1] and best[j] + 1 > best[i]:
                best[i], prev[i] = best[j] + 1, j
    i = max(range(n), key=lambda x: best[x])
    out = []
    while i >= 0:
        out.append(pairs[i])
        i = prev[i]
    return out[::-1]


def interp(pts):
    """ours time -> LP1 time: seconds after the last anchor (as timeline.py: "after arriving at the same spot"). Not a
    stretch between anchors: the two tours wait different wall times between steps (LP1's loads, hint pages), and a
    stretch moved s111's message 50 from +10.4 s to +6.3 s"""
    def f(x):
        if not pts:
            return x
        if x <= pts[0][0]:
            return pts[0][1] + (x - pts[0][0])
        a, b = pts[0]
        for a1, b1 in pts[1:]:
            if a1 > x + 0.15:   # our door posts a teleport's `change` a frame or two after what it set off (timeline.cut)
                break
            a, b = a1, b1
        return b + (x - a)
    return f


def step_of(t, tps):
    i = 0
    for j, (tt, _) in enumerate(tps):
        if tt <= t + 0.1:
            i = j + 1
    return i


def align(lp1, ours):
    """(coarse, fine) maps ours ring time -> LP1 ring time, and the paired steps"""
    (lr, ltp, l0), (orr, otp, o0) = lp1, ours
    ls = [(None, l0, [])] + [(p, t, []) for t, p in ltp if t >= l0 - 0.5]
    os_ = [(None, o0, [])] + [(p, t, []) for t, p in otp if t >= o0 - 0.5]
    pairs = T.pair_steps(ls, os_)
    base = monotone([(os_[j][1], ls[i][1]) for i, j in pairs])
    coarse = interp(base)
    # scripted events both sides share: k-th occurrence of a key, within the scripted window on the coarse map
    occ_l, occ_o = defaultdict(list), defaultdict(list)
    for t, c, cls, k, a in lr:
        if c in ("flag", "zone", "group", "msg"):
            occ_l[(c, k)].append(t)
    for t, c, cls, k, a in orr:
        if c in ("flag", "zone", "group", "msg"):
            occ_o[(c, k)].append(t)
    extra = []
    for key in set(occ_l) & set(occ_o):
        for a, b in zip(occ_l[key], occ_o[key]):
            if abs(coarse(b) - a) <= WINDOW["scripted"]:
                extra.append((b, a))
    fine = interp(monotone(base + extra))
    return coarse, fine, pairs, ls, os_


def match(a, b, window):
    """in-order matching of two sorted time lists: [(i, j)] minimising |a-b| with skips costing `window`"""
    n, m = len(a), len(b)
    if not n or not m:
        return []
    if n * m > 250000:   # greedy for big lists (footsteps): nearest unused within the window, in order
        out, j = [], 0
        for i, x in enumerate(a):
            while j < m and b[j] < x - window:
                j += 1
            if j < m and abs(b[j] - x) <= window:
                out.append((i, j))
                j += 1
        return out
    INF = float("inf")
    D = [[0.0] * (m + 1) for _ in range(n + 1)]
    for i in range(1, n + 1):
        D[i][0] = i * window
    for j in range(1, m + 1):
        D[0][j] = j * window
    for i in range(1, n + 1):
        for j in range(1, m + 1):
            d = abs(a[i - 1] - b[j - 1])
            D[i][j] = min(D[i - 1][j] + window, D[i][j - 1] + window, D[i - 1][j - 1] + d if d <= window else INF)
    out, i, j = [], n, m
    while i > 0 and j > 0:
        d = abs(a[i - 1] - b[j - 1])
        if d <= window and D[i][j] == D[i - 1][j - 1] + d:
            out.append((i - 1, j - 1))
            i, j = i - 1, j - 1
        elif D[i][j] == D[i - 1][j] + window:
            i -= 1
        else:
            j -= 1
    return out[::-1]


# =============================================================== per-reference comparison
def remap_classes(lr, orr):
    ours_cls = {cls for _, _, cls, _, _ in orr if cls}
    out = []
    for t, c, cls, k, a in lr:
        if cls and cls not in ours_cls and CLASS_REMAP.get(cls) in ours_cls:
            a = dict(a, lp1_class=cls)
            cls = CLASS_REMAP[cls]
            if c == "spawn":
                k = cls
        out.append((t, c, cls, k, a))
    return out


def compare_ref(lp1, ours, quick=False, fx_counts=None):
    """one LP1 reference vs ours -> {(cat, cls, key): stats}. fx_counts = (ours fxtwin counts, LP1 raw creates): for
    those effect names the counts are both sides' every create (Fx4: the door's effect_spawned is rate limited and misses
    parented spawns: sh0003 / ak1502 read "never" while fxtwin counted 5 / 10)"""
    coarse, fine, pairs, ls, os_ = align(lp1, ours)
    lr = remap_classes(lp1[0], ours[0])
    orr = ours[0]
    l0, o0 = lp1[2], ours[2]
    A, B = defaultdict(list), defaultdict(list)
    for t, c, cls, k, a in lr:
        A[(c, cls, k)].append((t, a))
    for t, c, cls, k, a in orr:
        B[(c, cls, k)].append((t, a))
    out = {}
    for key in set(A) | set(B):
        c = key[0]
        mp = coarse if c in SCRIPTED else fine
        win = WINDOW["scripted"] if c in SCRIPTED else WINDOW["other"]
        a = [t for t, _ in A.get(key, [])]
        b = [mp(t) for t, _ in B.get(key, [])]
        m = match(a, b, win)
        offs = [b[j] - a[i] for i, j in m]
        miss = [a[i] for i in sorted(set(range(len(a))) - {i for i, _ in m})]
        extra = [b[j] for j in sorted(set(range(len(b))) - {j for _, j in m})]
        pos_a = [x.get("pos") for _, x in A.get(key, []) if "pos" in x]
        pos_b = [x.get("pos") for _, x in B.get(key, []) if "pos" in x]
        ltp = [(t, p) for p, t, _ in ls[1:]]
        out[key] = {"n_lp1": len(a), "n_ours": len(b), "matched": len(m),
                    "first_lp1": round(a[0] - l0, 2) if a else None,
                    "first_ours": round(b[0] - l0, 2) if b else None,
                    "offset_med": round(statistics.median(offs), 2) if offs else None,
                    "offset_first": round(offs[0], 2) if offs else None,
                    "miss_t": [round(x - l0, 2) for x in miss[:8]], "extra_t": [round(x - l0, 2) for x in extra[:8]],
                    "miss_step": step_of(miss[0], ltp) if miss else None,
                    "extra_step": step_of(extra[0], ltp) if extra else None,
                    "pos_lp1": (sum(pos_a) / len(pos_a)) if pos_a else None,
                    "pos_ours": (sum(pos_b) / len(pos_b)) if pos_b else None}
    if fx_counts and fx_counts[0]:
        oc, lc = fx_counts
        for k, n in oc.items():
            key = ("fx", "", k)
            st = out.setdefault(key, {"n_lp1": 0, "n_ours": 0, "matched": 0, "first_lp1": None, "first_ours": None,
                                      "offset_med": None, "offset_first": None, "miss_t": [], "extra_t": [],
                                      "miss_step": None, "extra_step": None, "pos_lp1": None, "pos_ours": None})
            st["n_ours"] = n
            st["n_lp1"] = lc.get(k, 0)
            st["counted"] = "every create (ours fxtwin, LP1 Frida)"
    return out, {"steps_lp1": len(ls), "steps_ours": len(os_), "paired": len(pairs),
                 "duration_lp1": round(max((r[0] for r in lp1[0]), default=l0) - l0, 1),
                 "duration_ours": round(max((r[0] for r in ours[0]), default=o0) - o0, 1)}


# =============================================================== verdicts
def weight_of(cat, key):
    if cat == "se":
        b = key.split(":")[0]
        if OBJ_SE.match(b):
            return WEIGHT["se_obj"]
        if CU.unit_bank(b):
            return WEIGHT["se_unit"]
        return WEIGHT["se"]
    return WEIGHT.get(cat, 1.0)


def describe_key(cat, cls, key):
    if cat in ("spawn",):
        return "spawn %s" % key
    if cat == "kill":
        return "%s %s" % (cls, key)
    if cat == "obj":
        return "%s state change" % cls
    if cat in ("act", "act_mode"):
        return "%s act %s" % (cls, key)
    return "%s %s" % (cat, key)


def verdicts(per_ref, tol, quick):
    """per_ref: [stats dicts per reference] -> ranked items"""
    keys = set()
    for s in per_ref:
        keys |= set(s)
    R = len(per_ref)
    items = []
    for key in keys:
        cat, cls, k = key
        st = [s.get(key, {"n_lp1": 0, "n_ours": 0, "matched": 0, "offset_med": None}) for s in per_ref]
        nl = [x["n_lp1"] for x in st]
        no = max(x["n_ours"] for x in st)   # the same ours run in every comparison
        w = weight_of(cat, k)
        prim = st[0]
        base = {"cat": cat, "cls": cls, "key": k, "what": describe_key(cat, cls, k), "lp1_n": nl, "ours_n": no,
                "lp1_first": prim.get("first_lp1"), "ours_first": prim.get("first_ours")}
        has = sum(1 for n in nl if n > 0)
        if no == 0 and has:
            agree = has / R
            n = statistics.median([x for x in nl if x > 0])
            items.append(dict(base, kind="MISSING", agree=round(agree, 2),
                              score=round(w * (1 + math.log2(1 + min(n, 30))) * agree, 2),
                              where=_where(prim, "miss"), detail="LP1 %s x (%s refs), ours never" % (_rng(nl), has)))
            continue
        if no > 0 and has < R:
            agree = (R - has) / R
            if has == 0:
                items.append(dict(base, kind="EXTRA", agree=1.0, score=round(w * (1 + math.log2(1 + min(no, 30))), 2),
                                  where=_where(prim, "extra"), detail="ours %d x, LP1 never (%d refs)" % (no, R)))
                continue
            if agree >= 0.5:   # LP1 itself does it only sometimes: a COUNT item at most, weighted by agreement
                items.append(dict(base, kind="EXTRA", agree=round(agree, 2),
                                  score=round(w * (1 + math.log2(1 + min(no, 30))) * agree * 0.5, 2),
                                  where=_where(prim, "extra"),
                                  detail="ours %d x; LP1 only in %d of %d refs (%s)" % (no, has, R, _rng(nl))))
                continue
        if not no or not has:
            continue
        lo, hi = min(nl), max(nl)
        # rate-limited loggers: one per bank + request per 0.25 s (2D) / 1 s (positional): counts are request bursts
        if no < lo or no > hi:
            bound = lo if no < lo else hi
            r = abs(math.log2((no + 1.0) / (bound + 1.0)))
            if r >= 0.5 and abs(no - bound) >= 2 or (cat in SCRIPTED | {"kill", "obj", "clear"} and no != bound):
                items.append(dict(base, kind="COUNT", agree=1.0, score=round(w * min(3.0, max(r, 0.5)), 2),
                                  where=_where(prim, "miss" if no < lo else "extra"),
                                  detail="LP1 %s (refs), ours %d" % (_rng(nl), no)))
        # timing: scripted keys and rare others; every reference beyond tol with the same sign
        if cat in SCRIPTED or max(nl) <= 3:
            if quick and cat in ("voice", "page", "music", "music_off"):
                continue
            offs = [x.get("offset_first") for x in st if x.get("offset_first") is not None]
            ttol = tol if cat in SCRIPTED else max(tol, 2.0)
            if len(offs) == R and all(abs(o) > ttol for o in offs) and (all(o > 0 for o in offs) or all(o < 0 for o in offs)):
                med = statistics.median(offs)
                items.append(dict(base, kind="TIMING", agree=1.0,
                                  score=round(w * 0.6 * min(4.0, abs(med) / ttol) * (0.3 if quick else 1.0), 2),
                                  where={"lp1_s": prim.get("first_lp1"), "ours_s": prim.get("first_ours")},
                                  detail="ours %+.1f s (refs %s)%s" % (med, ", ".join("%+.1f" % o for o in offs),
                                                                       " (--quick: game time at speed 3, approximate; "
                                                                       "confirm at 1x)" if quick else "")))
        if cat == "se" and prim.get("pos_lp1") is not None and prim.get("pos_ours") is not None:
            pa, pb = prim["pos_lp1"], prim["pos_ours"]
            if abs(pa - pb) >= 0.7:
                items.append(dict(base, kind="POSITIONAL", agree=1.0, score=round(w * 0.8, 2),
                                  detail="LP1 %s, ours %s" % (_posword(pa), _posword(pb))))
    items.sort(key=lambda x: -x["score"])
    return items


def _rng(ns):
    lo, hi = min(ns), max(ns)
    return "%d" % lo if lo == hi else "%d..%d" % (lo, hi)


def _posword(f):
    return "positional" if f >= 0.8 else "2D" if f <= 0.2 else "%d%% positional" % round(f * 100)


def _where(st, side):
    if side == "miss":
        return {"lp1_s": (st.get("miss_t") or [None])[0], "step": st.get("miss_step")}
    return {"ours_s": (st.get("extra_t") or [None])[0], "step": st.get("extra_step")}


# =============================================================== views
def view_scores(refdir, oursdir, names):
    jobs, keep = [], []
    for n in names:
        a, b = os.path.join(refdir, "%s_lp1.png" % n), os.path.join(oursdir, "%s_ours.png" % n)
        if os.path.exists(a) and os.path.exists(b):
            jobs.append([a, b, None])
            keep.append(n)
    if not jobs:
        return {}
    jp = os.path.join(oursdir, "flip_jobs.json")
    json.dump(jobs, open(jp, "w"))
    r = subprocess.run([sys.executable, os.path.join(HERE, "flipdiff.py"), "batch", jp], capture_output=True, text=True,
                       creationflags=0x08000000)
    try:
        res = json.loads(r.stdout)
    except ValueError:
        log("views: flipdiff failed: %s" % (r.stderr or r.stdout)[-400:])
        return {}
    out = {}
    for n, x in zip(keep, res):
        if isinstance(x, dict) and "mean" in x:
            out[n] = {"flip_mean": round(x["mean"], 3), "pct_over_05": round(x.get("pct_over_05", 0), 1)}
    return out


def luma_stats(path):
    try:
        from PIL import Image
        im = Image.open(path).convert("L").resize((160, 90))
        px = list(im.getdata())
        return {"luma": round(sum(px) / len(px), 1), "black": round(100.0 * sum(1 for p in px if p < 8) / len(px), 1),
                "white": round(100.0 * sum(1 for p in px if p > 247) / len(px), 1)}
    except Exception:   # noqa: BLE001  (no PIL in this Python)
        return {}


def view_items(scores, ref0, oursdir, base_flip):
    items = []
    for n, s in scores.items():
        la = luma_stats(os.path.join(ref0, "%s_lp1.png" % n))
        lb = luma_stats(os.path.join(oursdir, "%s_ours.png" % n))
        flat = (lb.get("black", 0) - la.get("black", 0) > 25) or (lb.get("white", 0) - la.get("white", 0) > 25)
        sc = WEIGHT["view"] * max(0.0, s["flip_mean"] - base_flip) * 10 + (8 if flat else 0)
        d = "FLIP %.3f, %.0f%% clearly visible" % (s["flip_mean"], s["pct_over_05"])
        if la and lb:
            d += "; luma LP1 %.0f / ours %.0f" % (la["luma"], lb["luma"])
        if flat:
            d += "; ours flat black/white over %.0f%% more of the frame" % max(lb["black"] - la["black"], lb["white"] - la["white"])
        items.append({"cat": "view", "cls": "", "key": n, "what": "view %s" % n, "kind": "VIEW", "agree": 1.0,
                      "score": round(sc, 2), "detail": d, "flip": s, "lp1_n": [], "ours_n": None,
                      "png": [os.path.join(ref0, "%s_lp1.png" % n), os.path.join(oursdir, "%s_ours.png" % n)]})
    return items


# =============================================================== parity checklist hints
def parity_rows(stage):
    rows = []
    try:
        txt = open(os.path.join(ROOT, "notes", "lp1-m01-parity.md"), encoding="utf-8", errors="replace").read()
    except OSError:
        return rows
    for line in txt.splitlines():
        m = re.match(r"^\|\s*\**((?:%s|m01)-[A-Z]{2}\d+)\**\s*\|(.*)" % stage, line)
        if m:
            rows.append((m.group(1), m.group(2)))
    return rows


TOKEN_RX = re.compile(r"\b(?:u[A-Z][a-z]\w{2,5}|[A-Z]{2,3}_[A-Z0-9_]{2,}|BGM\d{5}|h\d{1,2}|1[3-6]/\d+|ef\w+|EF_\w+|group \d+)\b")


def checklist_hint(item, rows):
    """open checklist rows naming the item's class / bank / zone / flag (a hint, not a verdict)"""
    toks = set()
    if item.get("cls"):
        toks.add(item["cls"])
    k = item.get("key", "")
    if item["cat"] in ("se", "menu"):
        toks.add(k.split(":")[0])
    elif item["cat"] == "flag":
        toks.add(k.split("=")[0])
    elif item["cat"] in ("zone", "music"):
        toks.add(k)
    elif item["cat"] == "group":
        toks.add("group %s" % k)
    elif item["cat"] == "view":
        toks.add(k)
    out = []
    for rid, text in rows:
        cols = text.split("|")
        m = re.match(r"\W*(MATCH|GAP|UNKNOWN|BY DESIGN|by design)", cols[2] if len(cols) > 2 else "")
        status = m.group(1) if m else ""
        if any(re.search(r"\b%s\b" % re.escape(t), text) for t in toks if t):
            out.append("%s%s" % (rid, " (%s)" % status if status else ""))
    return out[:4]


# =============================================================== report
def fmt_item(i, it):
    w = it.get("where") or {}
    at = []
    if w.get("lp1_s") is not None:
        at.append("LP1 +%.1f s" % w["lp1_s"])
    if w.get("ours_s") is not None:
        at.append("ours +%.1f s" % w["ours_s"])
    if w.get("step") is not None:
        at.append("step %s" % w["step"])
    hint = (" - rows: " + ", ".join(it["rows"])) if it.get("rows") else ""
    return "%d. **%s** %s %s: %s%s%s" % (i, it["kind"], it.get("stage", ""), it["what"], it["detail"],
                                         " (%s)" % "; ".join(at) if at else "",
                                         " [agree %.0f%%]" % (it["agree"] * 100) if it["agree"] < 1 else "") + hint


def grouped(items):
    """the ranking's view: one line per (stage, kind, SE bank) and per (stage, kind, class) for acts, so one bank's
    15 requests don't fill the top 20; score = the best + a quarter of the rest (capped at 2x the best)"""
    out, groups = [], defaultdict(list)
    for it in items:
        if it["cat"] == "se" and it["kind"] in ("MISSING", "EXTRA", "COUNT", "POSITIONAL"):
            groups[(it["stage"], it["kind"], "se", it["key"].split(":")[0])].append(it)
        elif it["cat"] == "fx" and it["kind"] in ("MISSING", "EXTRA", "COUNT"):
            fam = fx_family(it["key"])
            groups[(it["stage"], it["kind"], "fx", fam)].append(it)
        elif it["cat"] in ("act", "act_mode") and it["kind"] in ("MISSING", "EXTRA", "COUNT"):
            groups[(it["stage"], it["kind"], "act", it["cls"])].append(it)
        else:
            out.append(it)
    for (stage, kind, cat, name), its in groups.items():
        if len(its) == 1:
            out.append(its[0])
            continue
        its.sort(key=lambda x: -x["score"])
        best = its[0]["score"]
        sc = min(2 * best, best + 0.25 * sum(x["score"] for x in its[1:]))
        keys = ", ".join(("%s %s" % (x["key"].split(":")[-1], _rng(x["lp1_n"]) + "/%s" % x["ours_n"]) if kind == "COUNT"
                          else x["key"].split(":")[-1] if cat == "se" else x["key"].split("/")[-1]) for x in its[:12])
        g = dict(its[0], score=round(sc, 2), group=len(its),
                 what=("se %s" % name) if cat == "se" else ("fx %s" % name) if cat == "fx" else "%s acts" % name,
                 detail="%d %s (%s%s); top: %s" % (len(its), {"se": "requests", "fx": "effects"}.get(cat, "acts"), keys,
                                                   ", ..." if len(its) > 12 else "", its[0]["detail"]))
        out.append(g)
    out.sort(key=lambda x: -x["score"])
    return out


def write_report(outdir, target, stages_res, args, t_total):
    items = grouped([it for s in stages_res for it in s["items"]])
    top = items[:args.top]
    md = ["# missiondiff %s: LP1 vs ours (%s)" % (target, time.strftime("%Y-%m-%d %H:%M")), ""]
    md.append("Command: `python work\\tools\\missiondiff.py %s`; run time %.0f s." % (" ".join(sys.argv[1:]), t_total))
    md.append("")
    for s in stages_res:
        md.append("- **%s**: ours `%s` (%s, %s); LP1 refs %d: %s; steps LP1 %d / ours %d, paired %d; ours tour %.0f s%s" % (
            s["stage"], s["ours_dir"], s["ours_started"], s["ours_build"], len(s["refs"]),
            ", ".join(os.path.relpath(r, ROOT) for r in s["refs"]), s["align"]["steps_lp1"], s["align"]["steps_ours"],
            s["align"]["paired"], s.get("ours_seconds") or 0, "; " + "; ".join(s["notes"]) if s["notes"] else ""))
    md.append("")
    md.append("Kinds: MISSING (LP1 has it, ours never), EXTRA (ours only), COUNT (ours outside LP1's min..max over the "
              "references), TIMING (offset beyond %.1f s in every reference, same sign), POSITIONAL (2D vs 3D), VIEW "
              "(FLIP). Times: seconds after the stage load. `agree` < 100%% = not every LP1 reference agrees. Rows = "
              "checklist rows in notes\\lp1-m01-parity.md naming the same class / bank / zone / flag (a hint)." % args.tol)
    md.append("")
    md.append("## Top %d" % len(top))
    md.append("")
    for i, it in enumerate(top, 1):
        md.append(fmt_item(i, it))
    md.append("")
    counts = Counter((it["stage"], it["kind"]) for s in stages_res for it in s["items"])
    md.append("## Counts")
    md.append("")
    md.append("| stage | MISSING | EXTRA | COUNT | TIMING | POSITIONAL | VIEW |")
    md.append("|---|---|---|---|---|---|---|")
    for s in stages_res:
        st = s["stage"]
        md.append("| %s | %s |" % (st, " | ".join(str(counts.get((st, k), 0)) for k in
                                                ("MISSING", "EXTRA", "COUNT", "TIMING", "POSITIONAL", "VIEW"))))
    md.append("")
    top20 = list(md)
    for s in stages_res:
        md.append("## %s: every item by category" % s["stage"])
        md.append("")
        bycat = defaultdict(list)
        for it in s["items"]:
            bycat[it["cat"]].append(it)
        for cat in sorted(bycat, key=lambda c: -max(x["score"] for x in bycat[c])):
            md.append("### %s (%d)" % (cat, len(bycat[cat])))
            md.append("")
            for i, it in enumerate(bycat[cat], 1):
                md.append(fmt_item(i, it) + "  (score %.1f)" % it["score"])
            md.append("")
        if s.get("views"):
            md.append("### views (FLIP mean, LP1 vs ours)")
            md.append("")
            md.append("| view | FLIP | >0.5 % |")
            md.append("|---|---|---|")
            for n, v in sorted(s["views"].items(), key=lambda x: -x[1]["flip_mean"]):
                md.append("| %s | %.3f | %.0f |" % (n, v["flip_mean"], v["pct_over_05"]))
            md.append("")
        md.append("### scripted order (LP1 primary ref / ours)")
        md.append("")
        for cat in ("zone", "msg", "voice", "group", "music"):
            a, b = s["order"].get(cat, ([], []))
            if a or b:
                md.append("- **%s** (%s): LP1 `%s`" % (cat, "same" if a == b else "DIFFERS", " ".join(a) or "-"))
                md.append("  ours `%s`" % (" ".join(b) or "-"))
        md.append("")
    open(os.path.join(outdir, "report.md"), "w", encoding="utf-8").write("\n".join(md) + "\n")
    open(os.path.join(outdir, "top20.md"), "w", encoding="utf-8").write("\n".join(top20) + "\n")
    json.dump({"target": target, "args": vars(args), "seconds": round(t_total, 1),
               "stages": [{k: v for k, v in s.items() if k != "items"} for s in stages_res],
               "ranked": items, "items": [it for s in stages_res for it in s["items"]]},
              open(os.path.join(outdir, "report.json"), "w"), indent=1, default=str)
    latest = os.path.join(OUTROOT, target, "latest")
    os.makedirs(latest, exist_ok=True)
    for f in ("report.md", "top20.md", "report.json"):
        shutil.copy2(os.path.join(outdir, f), os.path.join(latest, f))
    open(os.path.join(latest, "FROM.txt"), "w").write(outdir + "\n")
    return top


# =============================================================== main
def build_of(copy):
    try:
        b = json.load(open(os.path.join(ROOT, "game", copy, "LPC.build.json")))
        return "build %s" % (b.get("commit") or b.get("host", "")[:10] or "?")
    except (OSError, ValueError):
        return "build ?"


def copy_resolution(copy):
    try:
        for l in open(os.path.join(ROOT, "game", copy, "LPC.ini"), encoding="utf-8", errors="replace"):
            m = re.match(r"\s*Resolution\s*=\s*(\d+)\s*x\s*(\d+)", l, re.I)
            if m:
                return int(m.group(1)), int(m.group(2))
    except OSError:
        pass
    return None


def check_resolution(copy, refdir, any_res=False):
    """Lumen12 2026-12-02: views shot at another aspect than the LP1 reference (a 2560x720 copy: 32:9) add ~+0.2 FLIP
    to every view from the framing alone. The copy must render the reference's aspect (LP1 references: 1280x720; test
    copies' 1600x900 is the same 16:9 and FLIP compares at LP1's size). Refuses otherwise (--any-res overrides)."""
    pngs = sorted(glob.glob(os.path.join(refdir, "*_lp1.png")))
    if not pngs:
        return
    try:
        from PIL import Image
        rw, rh = Image.open(pngs[0]).size
    except Exception:   # noqa: BLE001
        return
    cr = copy_resolution(copy)
    if not cr:
        return
    if abs(cr[0] / cr[1] - rw / rh) > 0.01 and not any_res:
        raise SystemExit("game\\%s renders %dx%d (%.2f:1), the LP1 reference's views are %dx%d (%.2f:1): the views would "
                         "differ by framing alone (~+0.2 FLIP). Set [Display] Resolution=1600x900 (16:9) in game\\%s\\LPC.ini "
                         "and restart the copy, or run with --no-views (or --any-res to compare anyway)."
                         % (copy, cr[0], cr[1], cr[0] / cr[1], rw, rh, rw / rh, copy))


def run_stage(stage, args, outdir):
    sdir = os.path.join(outdir, stage)
    os.makedirs(sdir, exist_ok=True)
    notes = []
    # ---- LP1 reference(s)
    if args.lp1_live:
        if L.chris_running():
            raise SystemExit("Chris's game\\LP2 runs: no LP1 now (record the reference later, or use --lp1-ref)")
        L.set_instance(args.lp1_live)
        base = ref_dirs(stage, args.lp1_ref, 1)
        ref_new = os.path.join(OUTROOT, "lp1ref", stage, time.strftime("%Y%m%d-%H%M%S"))
        os.makedirs(ref_new, exist_ok=True)
        if base:
            js0 = json.load(open(os.path.join(base[0], "lp1.json")))
            steps, C.NO_NOTARGET = plan_from_ref(js0, stage), not notarget_of(js0)
        else:
            steps = C.parse_views(os.path.join(WORK, "lp1ref", "views", "%s.txt" % stage), stage)
            C.NO_NOTARGET = True
        side = Lp1MD(args.lp1_live, os.path.join(ref_new, "lp1_fx.jsonl"), args.sample)
        log("%s: recording a new LP1 reference in %s (%s)" % (stage, args.lp1_live, ref_new))
        try:
            record_side(side, stage, steps, ref_new, args.settle, "missiondiff lp1-live")
        finally:
            side.stop_tracer()
            if not args.keep_lp1:
                if L.door_open():
                    L.stop()
                else:
                    L.restore_save()
    refs = ref_dirs(stage, args.lp1_ref, args.refs)
    if not refs:
        raise SystemExit("%s: no LP1 reference (record one with --lp1-live LP1x, or name it with --lp1-ref)" % stage)
    ref_js = [json.load(open(os.path.join(r, "lp1.json"))) for r in refs]
    steps = plan_from_ref(ref_js[0], stage)
    C.NO_NOTARGET = not notarget_of(ref_js[0])
    # ---- ours
    if args.ours_json:
        src = args.ours_json if os.path.exists(os.path.join(args.ours_json, "ours.json")) else os.path.join(args.ours_json, stage)
        ours_dir = src
        ours_js = json.load(open(os.path.join(src, "ours.json")))
    else:
        ours_dir = sdir
        if not args.no_views:
            check_resolution(args.ours, refs[0], args.any_res)
        side = OursMD(args.ours, args.speed, args.seed, args.sample)
        if args.no_views:
            steps = [s for s in steps if s[0] != "view"]
        log("%s: ours tour in %s (%d steps, %s, speed %s)" % (stage, args.ours, len(steps),
                                                              "god only" if C.NO_NOTARGET else "god + notarget", args.speed))
        ours_js = record_side(side, stage, steps, sdir, args.settle, "missiondiff ours")
        ours_js["build"] = build_of(args.ours)
        json.dump(ours_js, open(os.path.join(sdir, "ours.json"), "w"), indent=1)
    if ours_js.get("notes"):
        notes += ["ours: " + n for n in ours_js["notes"] if "lost" in n or n.startswith("tour:")]
    # ---- normalise + compare against every reference
    fx_lines = []
    ours_n = norm_side(ours_js, "ours", stage)
    per_ref, aligns = [], []
    for r, js in zip(refs, ref_js):
        fxp = os.path.join(r, "lp1_fx.jsonl")
        fx = [json.loads(l) for l in open(fxp) if l.strip()] if os.path.exists(fxp) else []
        if r == refs[0]:
            fx_lines = fx
        lp1_n = norm_side(js, "lp1", stage, fx)
        oc = ours_js.get("fxtwin_counts") or {}
        lc = Counter(fx_key(x.get("path")) for x in fx if x.get("k") == "fx") if oc else {}
        st, al = compare_ref(lp1_n, ours_n, args.speed != 1.0, (oc, lc) if (oc and fx) else None)
        # categories a reference doesn't record (fx / acts before missiondiff): leave them out of that reference
        if not fx:
            st = {k: v for k, v in st.items() if k[0] != "fx"}
        if not js.get("acts"):
            st = {k: v for k, v in st.items() if k[0] not in ("act", "act_mode")}
        per_ref.append(st)
        aligns.append(al)
    # objects ours draws as LP1 stand-ins (lp1_doors / lp1_break uScr: door 'mission break') are no LP2 units: their
    # state changes can't be logged (their breaks are: kill ... broken), so LP1's rno changes of those classes are left out
    standins = {u["class"] for snap in ours_js.get("snaps", {}).values() for u in snap if u.get("standin")}
    if standins:
        per_ref = [{k: v for k, v in st.items() if not (k[0] == "obj" and k[1] in standins)} for st in per_ref]
        notes.append("object state changes not compared for ours' stand-ins %s (breaks are)" % ", ".join(sorted(standins)))
    lp1_classes = set()
    for js in ref_js:
        lp1_classes |= {e.get("class") for e in js.get("events", []) if e.get("class")}
        lp1_classes |= {u.get("lp1_class", u.get("class")) for snap in js.get("snaps", {}).values() for u in snap}
    lp1_classes |= {CLASS_REMAP.get(c) for c in list(lp1_classes)}
    # every category is judged on the references that record it (fx / acts: only missiondiff's own LP1 references)
    items = []
    cats = {k[0] for st in per_ref for k in st}
    for cat in cats:
        sts = []
        for st, js, r in zip(per_ref, ref_js, refs):
            if cat == "fx" and not os.path.exists(os.path.join(r, "lp1_fx.jsonl")):
                continue
            if cat in ("act", "act_mode") and not js.get("acts"):
                continue
            sts.append({k: v for k, v in st.items() if k[0] == cat})
        if sts:
            items += verdicts(sts, args.tol, args.speed != 1.0)
    if not fx_lines:
        notes.append("no LP1 effect trace in the references: fx not compared (record one: --lp1-live LP1x)")
    if not ref_js[0].get("acts"):
        notes.append("no LP1 act samples in the references: acts not compared (--lp1-live)")
    if not any(e.get("kind") == "effect_spawned" for e in ours_js["events"]):
        notes.append("ours: no effect_spawned events (older ours.json or `who events` off)")
    # ---- views
    views = {}
    if not args.no_views:
        names = [n for n in ref_js[0].get("views", {})]
        views = view_scores(refs[0], ours_dir, names)
        base_flip = statistics.median([v["flip_mean"] for v in views.values()]) if len(views) >= 4 else 0.25
        base_flip = min(base_flip, 0.3)
        items += view_items(views, refs[0], ours_dir, base_flip)
    # a spawn LP1 makes mid-stage that ours never logs, of a class ours has in its snapshots: ours made it at the load,
    # asleep until its zone (compare.py: dormant units), so no unit_spawned. Not a gap by itself (its wake / kill is).
    ours_present = {u["class"] for snap in ours_js.get("snaps", {}).values() for u in snap}
    ours_present |= {a[2] for a in ours_js.get("acts", [])}
    dropped = [it for it in items if it["cat"] == "spawn" and it["kind"] in ("MISSING", "COUNT")
               and (it["cls"] in ours_present or CLASS_REMAP.get(it["cls"]) in ours_present)]
    if dropped:
        items = [it for it in items if it not in dropped]
        notes.append("spawns not judged for classes ours makes at the load (dormant): %s" %
                     ", ".join(sorted({it["cls"] for it in dropped})))
    # effects: LP1 names effect SETS (effect\sl_HM\hm__50), ours logs EFLs (LP2's own effect\efl_HM\..., our
    # conversions lpc\fx\...). Only families both sides show are name-matched; the rest (LP1 sets ours replaces with
    # LP2 effects, LP2-only effects) stay listed at a quarter of the score, so they don't bury the rest of the ranking
    fam_l = {fx_family(k[2]) for st in per_ref for k, v in st.items() if k[0] == "fx" and v["n_lp1"]}
    fam_o = {fx_family(k[2]) for st in per_ref for k, v in st.items() if k[0] == "fx" and v["n_ours"]}
    for it in items:
        if it["cat"] == "fx" and fx_family(it["key"]) not in (fam_l & fam_o):
            it["score"] = round(it["score"] * 0.25, 2)
            it["detail"] += " (family %s only on one side: not name-matched)" % fx_family(it["key"])
    oc = ours_js.get("fxtwin_counts") or {}
    rows = parity_rows(stage)
    for it in items:
        it["stage"] = stage
        if it["cat"] == "fx" and it["key"] in oc and fx_lines:
            it["detail"] += " (counts: every create, ours fxtwin / LP1 Frida)"
        k = known(it)
        if k:
            it["known"] = k
            it["detail"] += " [known: %s]" % k
            it["score"] = round(it["score"] * 0.2, 2)
        if it.get("cls") and it["cls"] not in lp1_classes and it["kind"] == "EXTRA":
            it["detail"] += " (an LP2 class: LP1's stage has none)"
            it["score"] = round(it["score"] * 0.5, 2)
        it["rows"] = checklist_hint(it, rows)
    items.sort(key=lambda x: -x["score"])
    # scripted order (primary reference)
    lp1_p = norm_side(ref_js[0], "lp1", stage, fx_lines)
    order = {}
    for cat in ("zone", "msg", "voice", "group", "music"):
        order[cat] = ([k for _, c, _, k, _ in lp1_p[0] if c == cat], [k for _, c, _, k, _ in ours_n[0] if c == cat])
    res = {"stage": stage, "refs": refs, "ours_dir": os.path.relpath(ours_dir, ROOT),
           "ours_started": ours_js.get("started"), "ours_build": ours_js.get("build", "?"),
           "ours_seconds": ours_js.get("seconds"), "align": aligns[0], "aligns": aligns, "views": views,
           "notes": notes, "order": order, "items": items,
           "speed": ours_js.get("achieved_speed") or ours_js.get("speed") or 1.0}
    json.dump({k: v for k, v in res.items()}, open(os.path.join(sdir, "stage.json"), "w"), indent=1, default=str)
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", help="s223 | s104 | s111 | m0 (= s223) | m1 (= s104 s111) | several, comma-separated")
    ap.add_argument("--lp1-ref", default="auto", help="auto, or reference folders (with lp1.json), comma-separated")
    ap.add_argument("--refs", type=int, default=4, help="how many LP1 references (auto) for LP1's own spread")
    ap.add_argument("--lp1-live", help="record a new LP1 reference first in this LP1 test copy (lp1safe, Frida fx)")
    ap.add_argument("--keep-lp1", action="store_true")
    ap.add_argument("--ours", default=os.environ.get("LPC_DOOR_INSTANCE"), help="your claimed game copy (LP2x)")
    ap.add_argument("--ours-json", help="reuse an ours.json (folder) instead of touring")
    ap.add_argument("--speed", type=float, default=1.0)
    ap.add_argument("--quick", action="store_true", help="= --speed 3 --seed 7 (voice / music timings not judged)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--settle", type=float, default=4.0)
    ap.add_argument("--sample", type=float, default=0.5, help="act sampling period (s)")
    ap.add_argument("--partners", action="store_true", help="ours: keep the copy's co-op enemy-life factor ([Rules] "
                    "Lp1Partners); default = solo factor as LP1 (compare.py: `mission tough humans 1 bots 0`)")
    ap.add_argument("--no-views", action="store_true")
    ap.add_argument("--any-res", action="store_true", help="shoot the views even when the copy's aspect differs from "
                    "the LP1 reference's (by default: refused, the framing alone adds ~+0.2 FLIP)")
    ap.add_argument("--tol", type=float, default=2.0, help="timing tolerance (s)")
    ap.add_argument("--top", type=int, default=20)
    ap.add_argument("--out")
    a = ap.parse_args()
    if a.quick:
        a.speed, a.seed = 3.0, a.seed or 7
    C.PARTNERS = a.partners
    stages = []
    for t in a.target.split(","):
        stages += TARGETS.get(t, [t])
    stages = [L.norm_stage(s) for s in stages]
    if not a.ours_json and not a.ours:
        raise SystemExit("--ours LP2x (your claimed copy) or --ours-json DIR")
    if a.ours and a.ours.upper() == "LP2":
        raise SystemExit("never game\\LP2 (Chris's copy)")
    target = a.target.replace(",", "+")
    outdir = a.out or os.path.join(OUTROOT, target, time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(outdir, exist_ok=True)
    t0 = time.time()
    res = []
    for st in stages:
        if stop_requested():
            log("work\\STOP: stopping before %s" % st)
            break
        log("== %s" % st)
        res.append(run_stage(st, a, outdir))
    top = write_report(outdir, target, res, a, time.time() - t0)
    print()
    print("TOP %d (%s, %.0f s): %s" % (len(top), target, time.time() - t0, os.path.join(outdir, "report.md")))
    for i, it in enumerate(top, 1):
        print(" " + fmt_item(i, it).replace("**", ""))


if __name__ == "__main__":
    main()
