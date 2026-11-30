#!/usr/bin/env python3
r"""Mission auditor: a verdict for every LP1-vs-ours difference, and an audit of the parity checklist (Auditor, 2026-11-25).

    python work\tools\audit.py s223 s104 s111 [--out DIR] [--no-page] [--summary notes\lp1-m01-audit.md]
           [--parity-run RUN] [--sound-run RUN] [--review DIR] [--repeats RUN,RUN,...]

Run selectors (Retour 2026-11-26): by default each source is the newest by file time; --parity-run / --sound-run /
--review pin one run. --repeats names the Parity runs of the same tour repeated (each with lp1.json, ours.json and
cues.md): a timing difference becomes GAP only when it has the same sign in every run and is larger than the measured
pace spread (each side's own run-to-run spread), NOISE when it stays inside it or another run matches LP1 within 2 s
(tour drift), else UNVERIFIED; a one-sided event / cue that the other side shows in some run is tour-dependent
(UNVERIFIED). Example (Retour's runs on main):
    python work\tools\audit.py --parity-run run3_retour_d --sound-run run6 --review work\scratch\retour\review
           --repeats run3_retour_a,run3_retour_b,run3_retour_c,run3_retour_d

For each stage it takes every difference the mission inspector (inspector.py) finds, plus the evidence that already
exists, and gives each one a verdict:
  GAP        a player would see or hear it differently from LP1;
  REMAP      deliberate: an LP1 class standing in as an LP2 one, a converter mapping, or one of Chris's decisions
             (each cites its source: the converter table / rule, or the decision line in the notes);
  NOISE      sampling / timing jitter, moving swarms, units parked at 0,0 or pooled below the map, sleeping units;
  UNVERIFIED not enough evidence (or the evidence predates a merged fix): the item says what would settle it.

Evidence read (all read-only, nothing is run in a game):
  * inspector.build(): LP1 ObjSet vs our OSF / doors.txt placements, Parity's newest live snaps and event times;
  * Parity's event logs (work\scratch\parity\<run>\<stage>\{lp1,ours}.json) through lp1ref\timeline.py;
  * Sound's cue diffs (newest work\scratch\sound\run*\<stage>\cues.md);
  * review.py's metrics (newest work\scratch\**\<stage>\metrics.json: region scores, flags, FLIP);
  * Play's runs (work\scratch\play\<tag>\<stage>\{lp1,ours}.json, when they exist);
  * scenario results (every *.json with "results" under work\scratch: scenarios, merge, gate, trains, teammates);
  * main's merge history (git log --first-parent -m --name-only) to tell evidence older than a merged fix;
  * notes\lp1-m01-parity.md: rows give known GAPs / design decisions / owners, and are themselves audited:
    MATCH rows without evidence, with missing files, failing scenarios, files changed on main after the evidence,
    or contradicted by the current data; GAP (branch) rows whose branch is now on main.

Writes (gitignored: game content):
  work\scratch\audit\<stage>.md, <stage>.json (verdicts, read by inspector.py to colour its page), checklist.md,
  the inspector page work\scratch\inspector\<stage>.html with the verdicts, and the summary notes\lp1-m01-audit.md.
Cheap: about 10 s for the three stages; re-run after every merge train (Train.md "post-merge routine").
"""
import argparse
import collections
import glob
import json
import math
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(WORK, "lp1ref"))

import inspector   # noqa: E402

SCRATCH = os.path.join(ROOT, "work", "scratch")
OUT = os.path.join(SCRATCH, "audit")
NOTES = os.path.join(ROOT, "notes")
CHECKLIST = os.path.join(NOTES, "lp1-m01-parity.md")
SUMMARY = os.path.join(NOTES, "lp1-m01-audit.md")
SHARED = r"C:\Users\CK\AppData\Local\Claude-Data\claude_pzs8sxrjxfjjc\side-session-notes\local_e3e062e0-8df7-4f16-abff-de5a0dc3a3a6"
MAIN_REPO = os.path.join(ROOT, "work")
VERDICTS = ["GAP", "REMAP", "NOISE", "UNVERIFIED"]

FRAME = 1.0 / 30.0
NOISE_S = 2 * FRAME + 0.005       # +-2-frame capture
GAP_S = 2.0                       # Parity's timeline tolerance ("later / earlier by more than 2.0 s")
PARKED_Y = -10000.0               # LP2 pools park units ~200 m below the map
SWARM = {"uAk00", "uAk01", "uAk0B", "uAk0D", "uAk0E", "uAk09"}   # small Akrid that run around in groups
# run selectors (Retour 2026-11-26; --parity-run / --sound-run / --review / --repeats): None = the newest run
SOUND_RUN = None      # folder name under work\scratch\sound (or a path) holding <stage>\cues.md
REVIEW_DIR = None     # folder holding <stage>\metrics.json (review.py --outroot)
REPEATS = []          # Parity run folders (names under work\scratch\parity, or paths) of the same tour, for the spread
VIS = {"msg": 8, "voice": 8, "music": 8, "hint": 8, "zone": 5, "se": 5, "group": 5, "kill": 4, "flag": 3,
       "row": 2, "cue": 5, "Vs": 7, "Hm": 7, "Ak": 6, "Om": 5, "Wp": 3, "view": 6}


def jload(p):
    with open(p, encoding="utf-8") as f:
        return json.load(f)


def rel(p):
    try:
        return os.path.relpath(p, ROOT)
    except ValueError:
        return p


def fmt_t(ts):
    return time.strftime("%m-%d %H:%M", time.localtime(ts)) if ts else "?"


def parse_local(s):
    """'2026-11-24 17:05:22' or '2026-11-24T17:05:22' (local time) -> epoch."""
    if not s:
        return None
    try:
        return time.mktime(time.strptime(s[:19].replace("T", " "), "%Y-%m-%d %H:%M:%S"))
    except ValueError:
        return None


# ====================================================================== knowledge: deliberate differences
# Each rule: what it matches (item source / key regex / side / stage), the verdict, why, and its source. Only things
# with a written source go here; everything else is judged from the checklist rows and the defaults below.
RULES = [
    dict(src="live", key=r"^live uOm8317 g0 (lp1 missing|ours extra)", verdict="UNVERIFIED",
         why="the mode-1 doors uOm8317 (LP2-native, flags mirrored) stand 5 m lower in ours than in LP1 in every snap "
             "before 13/23: either ours' doors are shut from the load (LP1: open until h31 / 13/23), or only the unit "
             "position differs while the drawn door is up",
         cite="s223-WC06 (doors MATCH, but the ours row of doors_shut_sheet.jpg doesn't frame the door)",
         settle="one door `read` of a mode-1 door's draw / act state at the load, or a free-camera shot of "
                "(6512, 2371, -60479) before h31 on both sides", owner="Hive2 (doors, WP-K)"),
    dict(src="live", key=r"^live uOm8606\b", side="lp1", verdict="REMAP",
         why="LP1's invisible collision partner of the NEVEC structures uOm8604; ours gives them walk / push collision "
             "in walk_props.sbc instead of a unit",
         cite="WP-D (Flicker2, merged 6d97fa3): lp1_doors.py WALK_FROM_OBJA / PROPS; s223-CO02, s223-OB03"),
    dict(src="live", key=r"^live uOm8601 g42\b", side="ours", stage="s104", verdict="REMAP",
         why="LP1 creates the roof pieces at group 42's wake; ours makes them at the load and keeps them hidden until "
             "the wake",
         cite="s104-FL03 (lp1_final.cpp group-42 rule; final_s104_roof_pieces.py)"),
    dict(src="event", key=r"^row ", side="lp1", verdict="REMAP",
         why="LP1 logs its flow-table rows (demos, mission rows); ours plays the same flow through our own code and "
             "logs no rows",
         cite="s223-FL13, m01-FL01 (lp1_demo / Flow); our report after every mission: Chris 2026-11-25 (m01-FL20)"),
    dict(src="event", key=r"^group 0$", side="lp1", verdict="NOISE",
         why="logging only: ours makes group 0 at the load without a wake event", cite="s223-FL03"),
    dict(src="event", key=r"^(clear|cleared)\b", verdict="NOISE",
         why="end-of-run bookkeeping of the logger (units_cleared / clear request), not a game event",
         cite="timeline.py categories"),
    dict(src="cue", key=r"^cue bank (HM_2600|EP1_PL_VO)", side="ours", verdict="REMAP",
         why="you play Wayne on LP2's uHm22 rig with LP2's motion / voice set: LP2's player banks load",
         cite="m01-PF06 / m01-PF07 (by design, CLAUDE.md decisions)"),
    dict(key=r"^(cue )?voice 9\b", side="ours", stage="s223", verdict="NOISE",
         why="tour artifact: LP1 drops message 9 \"Don't fall behind.\" when the tour teleports straight into zone h17; "
             "walked in, LP1 shows and speaks it as ours does",
         cite="s223-AU09 (MATCH, real play: work\\scratch\\sound\\msg9\\run1.log)"),
    dict(src="event", key=r"^flag (13/15|13/5|1/1|2/1)=1 timing$", stage="s223", verdict="NOISE",
         why="set in the tutorial Akrid's death frame on both sides; when it dies follows the squad's fight: 11.8-11.9 s "
             "after its wake in ours, 11.0-15.6 s in LP1 (3 tours each), so the tour-step time moves with it",
         cite="s223-FL06 / s223-SQ04 (Retour 2026-11-26: work\\scratch\\parity\\run3_retour_*\\s223)"),
    dict(src="cue", key=r"^cue music demo:", side="ours", verdict="UNVERIFIED",
         why="ours logs the cut-scene's music cue; LP1's lp1door hook may not see a demo's own sound track",
         cite="Cine2 (music after cut-scenes), lp1door music hook",
         settle="Ear's loudness / fingerprint compare of the d22x06 opening on both sides"),
    dict(src="cue", key=r"^cue click ", verdict="UNVERIFIED",
         why="radio click counts follow how many radio pages were open; one extra / missing line changes them",
         cite="WP-O (Sound) rules", settle="re-count after the msg / voice items of this stage are settled"),
    dict(src="live", key=r"^live uVs00 g0\b", side="ours", stage="s223", verdict="GAP",
         why="the squad's uVs08 (tan, LP1) is LP2's camo uVs00 in ours", cite="s223-SQ02 / WP-E", owner="Squad5"),
    dict(src="live", key=r"^live uVs08 g0\b", side="lp1", stage="s223", verdict="GAP",
         why="the squad's uVs08 (tan, LP1) is LP2's camo uVs00 in ours", cite="s223-SQ02 / WP-E", owner="Squad5"),
    dict(src="placement", key=r"^place class uVs08->uVs00", verdict="GAP",
         why="the squad VS record is converted to LP2's uVs00", cite="s223-SQ02 / WP-E", owner="Squad5"),
]

# Fixes merged into main that touch an item's area: a GAP seen in evidence older than the merge becomes UNVERIFIED
# (re-run that evidence on main). (branch, key regex, stage or None, what the merge changed)
FIXES = [
    ("team/sound", r"^(msg|voice|music|cue (voice|music|click))\b", None,
     "radio pacing (LP1 pages n / 60 s), the queue refusing a repeat, BGM00005 / BGM00006 rules (WP-H / WP-O)"),
    ("team/hive2", r"^(cue se (EF_SUITEKI|EF_TAKI|EF_HAMUSHI|EF_NADARE|EF_WATER|OM_83)|live uOm8300|live uOm8634|live uOm862e|kill uOm8634)", None,
     "positional SE + reverb zones (hive / s104 / s223), iris, uAk40 and its rock rain (WP-F / WP-I / WP-K)"),
    ("team/crumble", r"^(kill uOm86|live uOm86(04|01|53)|cue se OM_86)", None,
     "breakables collapse / fall as LP1 (WP-Q)"),
    ("team/squad3", r"^(flag (14/|13/15|13/5|1/1|2/1|13/10)|zone h11|msg 2:4|cue voice 4|live uHm|kill uHm|live uVs04|group 30)", "s223",
     "squad fights the tutorial Akrid, 13/15 at its death, split-up flags, VS route (WP-C / WP-M)"),
    ("team/akfix", r"^(kill uAk|live uAk|cue se EF_AK|cue bank AK_)", None,
     "Green Eye lunges, entrance SE, swarm trickle, damage / names"),
    ("team/flow", r"^(row |live uHm41 g-1)", None, "partners off by default on LP1 stages, end screens"),
    ("team/hint", r"^flag (0|1|2)/", None, "LP1's hint screens and their global hint flags (WP-B)"),
]

# Chris's design decisions (lead-handover.md / parity "Chris's design calls"); used when a row cites them.
DESIGN = [
    ("partners", "AI partners on LP1 stages: host rule, default OFF (Chris 2026-11-24; m01-SQ01, WP-A)"),
    ("report", "our Action Report after every mission, Mission 0 included (Chris 2026-11-25; m01-FL20)"),
    ("teng", "THERMAL ENERGY modifier: default Normal, LP1 drain optional (Chris 2026-11-24; m01-PF05, WP-P)"),
    ("weather", "small weather particles (Chris; Blizzard / Flake notes)"),
    ("hints", "co-op hints (Chris; Hint notes)"),
]

AREA_OWNER = {"Vs": "Squad5", "Hm": "Squad5", "Ak": "Akfix", "Wp": "Sweep (converter remaps)",
              "msg": "Sound", "voice": "Sound", "music": "Sound", "se": "Sound", "cue": "Sound",
              "kill": "Akfix", "view": "Lumen4", "zone": "lead (scripting)", "group": "lead (scripting)",
              "row": "Flow2"}


SUCCESSOR = {"Squad3": "Squad5", "Squad4": "Squad5", "Squad2": "Squad5", "Lumen3": "Lumen4", "Hive": "Hive2",
             "Flow": "Flow2", "Cine": "Cine3", "Cine2": "Cine3", "Flake3": "Flake", "Flake4": "Flake"}


def owner_for(kind, cls="", key=""):
    if kind == "Om":
        if cls.startswith("uOm83"):
            return "Hive2 (doors, WP-K)"
        if cls.startswith("uOm86"):
            return "Crumble (breakables, WP-Q)"
        return "Props (unowned)"
    if kind == "flag":
        return "Squad5" if key.startswith("14/") else "lead (stage script)"
    return AREA_OWNER.get(kind, "-")


# ====================================================================== git / merges
_MERGES = None


def merges():
    """[(epoch, sha, branch, subject, files)] of main's first-parent merges, newest first."""
    global _MERGES
    if _MERGES is not None:
        return _MERGES
    try:
        out = subprocess.run(["git", "-C", MAIN_REPO, "log", "main", "--first-parent", "-m", "--name-only",
                              "--format=@@%ct %h %s", "-n", "400"], capture_output=True, text=True,
                             encoding="utf-8", errors="replace", timeout=60).stdout
    except (OSError, subprocess.SubprocessError):
        out = ""
    res, cur = [], None
    for line in out.splitlines():
        if line.startswith("@@"):
            ts, sha, subj = line[2:].split(" ", 2)
            m = re.search(r"Merge (?:branch '?)?(team/[\w.-]+)", subj)
            cur = [int(ts), sha, m.group(1) if m else "", subj, []]
            res.append(cur)
        elif line.strip() and cur:
            cur[4].append(line.strip().replace("\\", "/"))
    _MERGES = res
    return res


def branch_merged(branch):
    """Newest time the branch was merged into main (first-parent merge subject), or None."""
    for ts, sha, b, subj, files in merges():
        if b == branch:
            return ts, sha
    return None


def branch_tip_on_main(branch):
    try:
        r = subprocess.run(["git", "-C", MAIN_REPO, "merge-base", "--is-ancestor", branch, "main"],
                           capture_output=True, timeout=30)
        return r.returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def sha_on_main(sha):
    try:
        r = subprocess.run(["git", "-C", MAIN_REPO, "merge-base", "--is-ancestor", sha, "main"],
                           capture_output=True, timeout=30)
        return r.returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def merges_after(ts, basenames):
    """Main merges after ts touching a file whose basename (without extension) is in basenames."""
    hits = []
    for mts, sha, b, subj, files in merges():
        if mts <= ts:
            continue
        touched = sorted({f for f in files if os.path.splitext(os.path.basename(f))[0] in basenames})
        if touched:
            hits.append((mts, sha, b or subj[:40], touched))
    return hits


def main_head():
    try:
        return subprocess.run(["git", "-C", MAIN_REPO, "rev-parse", "--short", "main"], capture_output=True,
                              text=True, timeout=30).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return "?"


# ====================================================================== scenario results
def scenario_index():
    """{scenario file: [(epoch, verdict, result file, on_main_copy)]} from every results json under work\\scratch.
    Cached by path + mtime in work\\scratch\\audit\\scen_cache.json."""
    cache_p = os.path.join(OUT, "scen_cache.json")
    try:
        cache = jload(cache_p)
    except (OSError, ValueError):
        cache = {}
    new = {}
    idx = collections.defaultdict(list)
    for p in glob.glob(os.path.join(SCRATCH, "**", "*.json"), recursive=True):
        if os.sep + "audit" + os.sep in p or os.sep + "inspector" + os.sep in p:
            continue
        try:
            st = os.stat(p)
        except OSError:
            continue
        if st.st_size > 3_000_000:
            continue
        k = "%s|%d" % (p, int(st.st_mtime))
        if k in cache:
            rows = cache[k]
        else:
            rows = []
            try:
                with open(p, "rb") as f:
                    head = f.read(4096)
                if b'"results"' in head or b'"verdict"' in head:
                    j = jload(p)
                    if isinstance(j, dict) and isinstance(j.get("results"), list):
                        t0 = parse_local(j.get("started")) or st.st_mtime
                        for r in j["results"]:
                            if isinstance(r, dict) and r.get("scenario") and r.get("verdict"):
                                rows.append([os.path.basename(r["scenario"]), r["verdict"], t0])
            except (OSError, ValueError, UnicodeDecodeError):
                rows = []
        new[k] = rows
        on_main = (os.sep + "merge" + os.sep) in p
        for name, verdict, t0 in rows:
            idx[name].append((t0, verdict, rel(p), on_main))
    try:
        os.makedirs(OUT, exist_ok=True)
        with open(cache_p + ".tmp", "w", encoding="utf-8") as f:
            json.dump(new, f)
        os.replace(cache_p + ".tmp", cache_p)
    except OSError:
        pass
    for v in idx.values():
        v.sort(reverse=True)
    return idx


SUITE = os.path.join(ROOT, "work", "scenarios", "suite")


# ====================================================================== checklist
ROW_RX = re.compile(r"^\*?\*?((?:s223|s104|s111|m01)-[A-Z]{2}\d+)\*?\*?$")
STATUS_START = re.compile(r"^\**(MATCH|GAP|UNKNOWN|BY DESIGN|[Bb]y design)")   # case matters: "match" is prose


def checklist_rows():
    rows = []
    if not os.path.exists(CHECKLIST):
        return rows
    for ln, line in enumerate(open(CHECKLIST, encoding="utf-8"), 1):
        if not line.startswith("|"):
            continue
        cells = [c.strip() for c in line.rstrip("\n").strip().strip("|").split("|")]
        m = ROW_RX.match(cells[0]) if cells else None
        if not m:
            continue
        si = None
        for i in range(2, len(cells)):
            if STATUS_START.match(cells[i]):
                si = i
                break
        if si is None:
            si = 3 if len(cells) >= 6 else len(cells) - 2
        rid = m.group(1)
        st = cells[si].replace("**", "")
        r = {"id": rid, "stage": rid.split("-")[0], "line": ln, "status": st, "cells": cells,
             "what": " | ".join(cells[1:si]), "evidence": cells[si + 1] if si + 1 < len(cells) else "",
             "owner": cells[-1].replace("**", "") if len(cells) > si + 2 else "", "text": " | ".join(cells[1:])}
        r["klass"] = status_class(st)
        r["tokens"] = row_tokens(r["text"])
        rows.append(r)
    return rows


def status_class(st):
    s = st.lower()
    if s.startswith("match"):
        if "design" in s or "chris" in s:
            return "MATCH-design"
        return "MATCH"
    if s.startswith("gap"):
        if "branch" in s:
            return "GAP-branch"
        if "design" in s or "parked" in s:
            return "GAP-design"
        return "GAP"
    if "design" in s:
        return "GAP-design"
    return "UNKNOWN"


TOK = [
    ("cls", re.compile(r"\bu(?:Om|Ak|Hm|Vs|Wp)[0-9A-Fa-f]{2,4}\b")),
    ("zone", re.compile(r"(?<![\w/\\.])([hs]\d{1,2})(?![\w/])")),
    ("flag", re.compile(r"(?<![\w/.:])(\d{1,2}/\d{1,2})(?![\w/.])")),
    ("msg", re.compile(r"(?<![\w:./])(\d{1,2}:\d{1,2})(?![\w:])")),
    ("bgm", re.compile(r"\bBGM\d{5}\b")),
    ("se", re.compile(r"\b(?:EF|OM|AK|HM|RV|SYSTEM|MT|WP)_[A-Z0-9_]+\b")),   # MT / WP: m01-AU07 / AU08 banks (Retour)
    ("voice", re.compile(r"\bvoice (\d{1,3})\b")),
    ("view", re.compile(r"\b(cp\d|start|a_[a-z_]+|z_[a-z_]+)\b")),
]


def row_tokens(text):
    out = set()
    for kind, rx in TOK:
        for m in rx.finditer(text):
            v = m.group(1) if rx.groups else m.group(0)
            if kind == "zone" and re.match(r"h\d", v) and re.search(r"\d\s*%s\b" % v, text):
                pass
            out.add("%s:%s" % (kind, v))
    return out


def item_tokens(it):
    """Checklist tokens an audit item answers to."""
    k = it["key"]
    out = set()
    for kind, rx in TOK:
        for m in rx.finditer(k):
            out.add("%s:%s" % (kind, m.group(1) if rx.groups else m.group(0)))
    m = re.match(r"^(?:cue )?voice (\d+)", k)
    if m:
        out.add("voice:" + m.group(1))
    m = re.match(r"^flag (\d+/\d+)=", k)
    if m:
        out.add("flag:" + m.group(1))
    m = re.match(r"^view (\S+)", k)
    if m:
        out.add("view:" + m.group(1))
    # 'zone h11' -> zone token only; drop accidental msg / flag tokens from positions
    return {t for t in out if not (t.startswith("flag:") and not k.startswith(("flag", "cue")))}


# ====================================================================== evidence of one stage
def tour_events(ja, jb, stage):
    """timeline.py's own pipeline: normalise both logs, drop ours' zones LP1 doesn't log (only fire-once zones are
    logged by LP1), cut both at the tour's teleports and pair the steps by position.
    Returns {side: {key: (count, first t, step index, t - step start)}}, pairs {lp1 step: ours step}, step starts."""
    import timeline
    L = timeline.norm_lp1(ja.get("events", []), stage)
    O = timeline.norm_ours(jb.get("events", []), stage)
    fz = timeline.fire_once_zones(stage)
    if fz is not None:
        O = [x for x in O if not (x[1] == "zone" and x[2] not in fz)]
    out, starts = {}, {}
    for side, ev in (("lp1", L), ("ours", O)):
        t0, steps = timeline.cut(ev, stage)
        starts[side] = steps
        d = {}
        for si, (pos, ts, evs) in enumerate(steps):
            for t, c, k in evs:
                if c in ("tp", "load", "spawn"):
                    continue
                key = ("%s %s" % (c, k)).strip()
                if key in d:
                    d[key][0] += 1
                else:
                    d[key] = [1, round(t - t0, 2), si, round(t - ts, 2)]
        out[side] = d
    pairs = dict(timeline.pair_steps(starts["lp1"], starts["ours"]))
    return out, pairs, starts


def newest(pattern_dirs, name):
    best = None
    for d in pattern_dirs:
        p = os.path.join(d, name)
        if os.path.exists(p):
            t = os.path.getmtime(p)
            if best is None or t > best[0]:
                best = (t, p)
    return best


def sound_cues(stage):
    """Newest Sound cues.md of the stage: [(cue, lp1 count, ours count)] for the rows marked differs."""
    if SOUND_RUN:
        b = newest([os.path.join(SOUND_RUN if os.path.isabs(SOUND_RUN) else os.path.join(SCRATCH, "sound", SOUND_RUN),
                                 stage)], "cues.md")
    else:
        b = newest(glob.glob(os.path.join(SCRATCH, "sound", "run*", stage)), "cues.md")
    if not b:
        return None, []
    out = []
    for line in open(b[1], encoding="utf-8", errors="replace"):
        m = re.match(r"^\|\s*([^|]+?)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*\*\*differs\*\*", line)
        if m:
            out.append((m.group(1), int(m.group(2)), int(m.group(3))))
    return b, out


def review_metrics(stage):
    if REVIEW_DIR:
        b = newest([os.path.join(REVIEW_DIR if os.path.isabs(REVIEW_DIR) else os.path.join(ROOT, REVIEW_DIR), stage)],
                   "metrics.json")
        try:
            return (b, jload(b[1])) if b else (None, None)
        except (OSError, ValueError):
            return b, None
    dirs = [d for d in glob.glob(os.path.join(SCRATCH, "**", stage), recursive=True) if os.path.isdir(d)]
    after = [d for d in dirs if "before" not in d.lower()]     # a before / after pair: the after side is the build
    b = newest(after or dirs, "metrics.json")
    if not b:
        return None, None
    try:
        return b, jload(b[1])
    except (OSError, ValueError):
        return b, None


def play_runs(stage):
    out = []
    for d in glob.glob(os.path.join(SCRATCH, "play", "*", stage)):
        a, b = os.path.join(d, "lp1.json"), os.path.join(d, "ours.json")
        if os.path.exists(a) and os.path.exists(b):
            out.append((max(os.path.getmtime(a), os.path.getmtime(b)), d))
    return sorted(out, reverse=True)


# ====================================================================== items
def mk(stage, src, key, title, **kw):
    it = {"stage": stage, "src": src, "key": key, "title": title, "verdict": None, "why": "", "cite": [],
          "owner": "", "evidence": [], "settle": "", "rows": [], "vis": 3, "link": None}
    it.update(kw)
    return it


def placement_items(stage, d):
    items = []
    for n, r in enumerate(d["lp1"]):
        if r["diff"] == ["same"]:
            continue
        o = d["ours"][r["ours"]] if r.get("ours") is not None else None
        for df in r["diff"]:
            if df == "remap":
                items.append(mk(stage, "placement", "place remap %s->%s" % (r["cls"], o["cls"]),
                                "LP1 %s[%d] %s g%d stands in as %s" % (r["k"], r["i"], r["cls"], r["grp"], o["cls"]),
                                verdict="REMAP", why="known class remap of the converter",
                                cite=["lp1_osf.REMAP / PICKUP_REMAP, inspector SQUAD_REMAP (%s -> %s)" % (r["cls"], o["cls"])],
                                vis=VIS.get(r["k"], 3), link={"t": "lp1", "id": n}, cls=r["cls"], kind=r["k"]))
            elif df == "class":
                items.append(mk(stage, "placement", "place class %s->%s" % (r["cls"], o["cls"]),
                                "LP1 %s[%d] %s g%d is a %s in ours" % (r["k"], r["i"], r["cls"], r["grp"], o["cls"]),
                                vis=VIS.get(r["k"], 3), link={"t": "lp1", "id": n}, cls=r["cls"], kind=r["k"]))
            elif df == "missing":
                it = mk(stage, "placement", "place missing %s" % r["cls"],
                        "LP1 %s[%d] %s g%d has no record in ours" % (r["k"], r["i"], r["cls"], r["grp"]),
                        vis=VIS.get(r["k"], 3), link={"t": "lp1", "id": n}, cls=r["cls"], kind=r["k"])
                if r.get("why"):
                    it.update(verdict="REMAP", why=r["why"], cite=["objset_manifest.json report.skipped (lp1_osf.py)"])
                if r.get("tmpl"):
                    it.update(verdict="REMAP", why="pilot template, never spawns by itself", cite=["lp1_osf.is_template"])
                items.append(it)
            elif df == "moved":
                items.append(mk(stage, "placement", "place moved %s" % r["cls"],
                                "LP1 %s[%d] %s moved %.1f m in ours" % (r["k"], r["i"], r["cls"], r.get("moved_cm", 0) / 100.0),
                                vis=VIS.get(r["k"], 3) - 1, link={"t": "lp1", "id": n}, cls=r["cls"], kind=r["k"]))
            elif df == "group":
                items.append(mk(stage, "placement", "place group %s" % r["cls"],
                                "LP1 %s[%d] %s group %d is group %s in ours" % (r["k"], r["i"], r["cls"], r["grp"], o["grp"]),
                                vis=3, link={"t": "lp1", "id": n}, cls=r["cls"], kind=r["k"]))
    for n, r in enumerate(d["ours"]):
        if r["diff"] == ["extra"]:
            items.append(mk(stage, "placement", "place extra %s" % r["cls"],
                            "ours %s[%s] %s g%s (%s) has no LP1 record" % (r["k"], r["i"], r["cls"], r["grp"], r.get("src")),
                            vis=VIS.get(r["k"], 3), link={"t": "ours", "id": n}, cls=r["cls"], kind=r["k"]))
    return items


def parked(u):
    return abs(u["pos"][0]) + abs(u["pos"][2]) < 50 or u["pos"][1] < PARKED_Y


def live_items(stage, d, remaps):
    """Aggregate live-snap differences per (class, group, side) over all snaps."""
    if not d["live"]:
        return []
    agg = collections.OrderedDict()
    nsnaps = len(d["live"])
    for snap, sn in d["live"].items():
        # per class counts after removing parked / pooled and dormant units
        for side in ("lp1", "ours"):
            for i, u in enumerate(sn[side]):
                if u["diff"] == "same":
                    continue
                cls = u["cls"] or "?"
                why = None
                if parked(u):
                    why = "parked"
                elif side == "ours" and u.get("dormant"):
                    why = "dormant"
                k = (cls, u["grp"], side, u["diff"], why)
                a = agg.setdefault(k, {"snaps": set(), "n": 0, "first": (snap, side, i), "pos": []})
                a["snaps"].add(snap)
                a["n"] += 1
                if len(a["pos"]) < 3:
                    a["pos"].append([round(v) for v in u["pos"]])
    # count balance per class / snap (moving units are 'missing' on one side and 'extra' on the other); ours units
    # carry their LP1 class when they have one, else the remapped LP2 class
    inv = collections.defaultdict(list)
    for x, y in remaps.items():
        if x != y:
            inv[y].append(x)

    def bkey(cls, side):
        """characters move between groups and the squad leader shows as uHm04 or uHm41: balance Hm per kind;
        Akrid per class, ours' LP2 host classes (uAk20 for LP1's uAk10) mapped back when unique"""
        if cls[1:3] in ("Hm", "Wp"):
            return cls[1:3]
        if side == "ours" and len(inv.get(cls, [])) == 1:
            return inv[cls][0]
        return cls
    cnt = collections.defaultdict(collections.Counter)
    for snap, sn in d["live"].items():
        for side in ("lp1", "ours"):
            for u in sn[side]:
                if parked(u) or (side == "ours" and u.get("dormant")) or u["diff"] == "same":
                    continue
                cnt[(snap, side)][bkey(u["cls"], side)] += 1

    def balanced_in(snap, cls, side):
        k = bkey(cls, side)
        return cnt[(snap, "lp1")][k] == cnt[(snap, "ours")][k]

    items = []
    for (cls, grp, side, diff, why), a in agg.items():
        snaps = sorted(a["snaps"])
        avg = a["n"] / max(1, len(snaps))
        kind = cls[1:3] if cls.startswith("u") else "?"
        key = "live %s g%s %s %s%s" % (cls, grp, side, diff, " (%s)" % why if why else "")
        title = "%s %s %s g%s: %s in %d of %d snaps (about %.0f per snap), e.g. %s" % (
            "LP1" if side == "lp1" else "ours", cls, diff, grp, diff, len(snaps), nsnaps, avg,
            ", ".join("(%d, %d, %d)" % tuple(p) for p in a["pos"][:2]))
        it = mk(stage, "live", key, title, vis=VIS.get(kind, 3), cls=cls, kind=kind, side=side,
                link={"t": "live", "snap": a["first"][0], "side": a["first"][1], "id": a["first"][2]},
                evidence=[d["run"]["dir"]] if d.get("run") else [])
        if why == "parked":
            it.update(verdict="NOISE", why="parked / pooled unit (at 0,0 or below the map): not drawn in play",
                      cite=["inspector 'hide dormant / pooled' rule"])
        elif why == "dormant":
            it.update(verdict="NOISE", why="sleeping unit: ours makes the group at the load and keeps it dormant; "
                      "LP1 creates it at the wake (not drawn before it)", cite=["s223-FL12 (structure, not visible)"])
        else:
            # balanced counts in most snaps = the same units at other spots (AI moves them)
            balanced = sum(1 for s in snaps if balanced_in(s, cls, side))
            if cls == "uOm7000":
                it.update(verdict="UNVERIFIED", why="thermal-energy drops: they come from kills, so they follow the fight",
                          settle="Play's scripted fights on both sides (same kills, then compare the drops)")
            elif kind in ("Ak", "Hm", "Wp") and diff == "moved":
                it.update(verdict="NOISE", why="a moving unit (AI, swarm, carried gun) 1-3 m off at the capture",
                          cite=["Parity tolerance: characters 15 m"])
            elif kind in ("Ak", "Hm", "Wp") and balanced >= max(1, len(snaps) // 2):
                it.update(verdict="NOISE", why="moving units (characters and the guns they carry): same count of %s on both sides in %d of %d snaps, other spots"
                          % (cls, balanced, len(snaps)), cite=["count balance per snap"])
            elif kind in ("Ak",) and cls in SWARM:
                it.update(verdict="UNVERIFIED", why="swarm counts differ (%s); swarms move and die between captures" % cls,
                          settle="count the group's spawns / kills in Play's run (play.py) or a wake-time snap on both sides")
            if diff == "moved" and kind not in ("Ak", "Hm"):
                it["title"] += " (moved 1-3 m)"
        items.append(it)
    return items


def event_items(stage, d, run):
    """One-sided / count / timing differences of Parity's event logs (timing per paired tour step, as timeline.md)."""
    if not run:
        return [], None
    t, rd, ja, jb = run
    ev, pairs, steps = tour_events(ja, jb, stage)
    L, O = ev["lp1"], ev["ours"]
    ev_time = max(parse_local(ja.get("started")) or 0, parse_local(jb.get("started")) or 0) or t
    items = []
    evid = [rel(os.path.join(rd, "timeline.md")) if os.path.exists(os.path.join(rd, "timeline.md")) else rel(rd)]
    for k in sorted(set(L) | set(O), key=lambda k: (L.get(k) or O.get(k))[1]):
        cat = k.split(" ")[0]
        if cat in ("tp", "load", "spawn", "other"):
            continue
        a, b = (L[k][0] if k in L else 0), (O[k][0] if k in O else 0)
        vis = VIS.get(cat, 3)
        if a and not b:
            items.append(mk(stage, "event", k, "%s: LP1 %d, ours never (LP1 first at +%.1f s, tour step %d)" % (
                k, a, L[k][1], L[k][2]), side="lp1", vis=vis + 1, evidence=list(evid), kind=cat, ev_time=ev_time,
                link=ev_link(k)))
            continue
        if b and not a:
            items.append(mk(stage, "event", k, "%s: ours %d, LP1 never (ours first at +%.1f s, tour step %d)" % (
                k, b, O[k][1], O[k][2]), side="ours", vis=vis, evidence=list(evid), kind=cat, ev_time=ev_time,
                link=ev_link(k)))
            continue
        if a != b and cat not in ("flag",):
            it = mk(stage, "event", k + " count", "%s: LP1 %d times, ours %d" % (k, a, b), vis=vis - 1,
                    evidence=list(evid), kind=cat, ev_time=ev_time, link=ev_link(k))
            if cat in ("kill", "se"):
                it.update(verdict="UNVERIFIED", why="player-driven count (who shot what, how many hits)",
                          settle="Play's scripted fights (play.py) on both sides, or a scenario counting %s" % k)
            items.append(it)
        if cat in ("kill", "se", "row", "cleared", "clear"):
            continue
        li, lo = L[k][2], O[k][2]
        oj = pairs.get(li)
        if oj is None:
            continue
        # time after arriving at the same tour spot (LP1 step li <-> ours step oj)
        t_ours_abs = O[k][1]
        ours_step_start = steps["ours"][oj][1] - steps["ours"][0][1]
        lp1_off = L[k][3]
        ours_off = t_ours_abs - ours_step_start
        relt = ours_off - lp1_off
        if abs(relt) <= NOISE_S:
            continue
        title = "%s: %+.2f s against LP1 (after arriving at tour step %d: LP1 +%.2f s, ours +%.2f s)" % (
            k, relt, li, lp1_off, ours_off)
        it = mk(stage, "event", k + " timing", title, vis=max(1, vis - 2), evidence=list(evid), kind=cat,
                ev_time=ev_time, link=ev_link(k), dt=round(relt, 2))
        vk = "voice " + k.split(":")[-1] if cat == "msg" else None
        if vk and vk in L and vk in O:
            it.update(verdict="NOISE", why="logger: LP1 logs a radio message when it is requested, ours when it is "
                      "shown; judged on '%s' instead" % vk, cite=["timeline.py norm_lp1 (lp1_msg) / norm_ours"])
        elif li == 0 and ours_off < 6.0 and (lp1_off < 6.0 or any(
                kk.startswith("row Mission") and 0 <= L[k][1] - L[kk][1] < 6.0 for kk in L)):
            it.update(verdict="NOISE", why="stage-start clock: LP1's load event comes before its flow rows / "
                      "cut-scene end, ours' at the load; both happen at the start", cite=["s223-FL13, s223-FL03"])
        elif abs(relt) <= 0.35:
            it.update(verdict="NOISE", why="within the capture / poll jitter of the two loggers (%+.2f s)" % relt,
                      cite=["door / lp1door event polling"])
        elif abs(relt) <= GAP_S:
            it.update(verdict="UNVERIFIED", why="%+.2f s off; inside the tour-pace spread (Parity: 2.0 s)" % relt,
                      settle="repeat timeline.py's tour 3 times per side; a spread under %.1f s makes it a GAP" % abs(relt))
        items.append(it)
    return items, ev_time


def ev_link(k):
    m = re.match(r"^zone ([hs]\d+)$", k)
    if m:
        return {"t": "zone", "id": m.group(1)}
    m = re.match(r"^flag (\d+/\d+)=", k)
    if m:
        return {"t": "flag", "id": m.group(1)}
    m = re.match(r"^group (\d+)$", k)
    if m:
        return {"t": "group", "id": int(m.group(1))}
    return None


def step_timing(k, ev, pairs, steps):
    """(ours - LP1, LP1 offset, ours offset) of key k's first time, both measured from arriving at the paired tour
    step (as event_items), or None when k is on one side only / its LP1 step has no ours partner."""
    L, O = ev["lp1"], ev["ours"]
    if k not in L or k not in O:
        return None
    oj = pairs.get(L[k][2])
    if oj is None:
        return None
    ours_off = O[k][1] - (steps["ours"][oj][1] - steps["ours"][0][1])
    return ours_off - L[k][3], L[k][3], ours_off


def repeat_stats(stage):
    """Per event key over the REPEATS runs (same tour, LP1 and ours each run again): how many runs saw it on each
    side, and its timing (ours - LP1, plus each side's own offset) per run. {key: {...}}, [run dirs used]."""
    out, used = {}, []
    for r in REPEATS:
        d = os.path.join(r if os.path.isabs(r) else os.path.join(inspector.PARITY, r), stage)
        a, b = os.path.join(d, "lp1.json"), os.path.join(d, "ours.json")
        if not (os.path.exists(a) and os.path.exists(b)):
            continue
        try:
            ev, pairs, steps = tour_events(jload(a), jload(b), stage)
        except (OSError, ValueError, KeyError, IndexError):
            continue
        used.append(d)
        for k in set(ev["lp1"]) | set(ev["ours"]):
            x = out.setdefault(k, {"lp1": 0, "ours": 0, "lp1_n": [], "ours_n": [], "rel": [], "lp1_off": [],
                                   "ours_off": []})
            x["lp1"] += k in ev["lp1"]
            x["ours"] += k in ev["ours"]
            x["lp1_n"].append(ev["lp1"][k][0] if k in ev["lp1"] else 0)
            x["ours_n"].append(ev["ours"][k][0] if k in ev["ours"] else 0)
            tm = step_timing(k, ev, pairs, steps)
            if tm:
                x["rel"].append(round(tm[0], 2))
                x["lp1_off"].append(round(tm[1], 2))
                x["ours_off"].append(round(tm[2], 2))
    return out, used


def repeat_cues(stage):
    """{cue: [(lp1 n, ours n) per repeat run]} from each REPEATS run's own cues.md (cues.py --out <run>\\<stage>\\cues.md)."""
    out, used = collections.defaultdict(list), []
    for r in REPEATS:
        p = os.path.join(r if os.path.isabs(r) else os.path.join(inspector.PARITY, r), stage, "cues.md")
        if not os.path.exists(p):
            continue
        seen = set()
        for line in open(p, encoding="utf-8", errors="replace"):
            if line.startswith("## Per tour step"):
                break
            m = re.match(r"^\|\s*([a-z_]+ [^|]+?)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|", line)
            if m and m.group(1) not in seen:
                seen.add(m.group(1))
                out[m.group(1)].append((int(m.group(2)), int(m.group(3))))
        for k in out:
            if k not in seen:
                out[k].append((0, 0))
        used.append(p)
    return out, used


def apply_repeats(items, stats, cues, n_runs, n_cue_runs):
    """After judging: with the same tour repeated, a timing difference is judged against the measured pace spread
    (each side's own run-to-run spread of the same key), and a one-sided event / cue seen on both sides in some runs
    is tour-dependent, not a GAP."""
    for it in items:
        if it["src"] == "event" and n_runs >= 2:
            k = it["key"]
            if k.endswith(" timing"):
                x = stats.get(k[:-7])
                if not x or len(x["rel"]) < 2 or it["verdict"] in ("NOISE", "REMAP"):   # logger / clock rules stay
                    continue
                rel_, lo, oo = x["rel"], x["lp1_off"], x["ours_off"]
                spread = max(max(lo) - min(lo), max(oo) - min(oo))
                tol = max(spread, 0.35) + NOISE_S
                txt = "%d runs: ours - LP1 %s s; pace spread %.2f s (LP1 %s, ours %s)" % (
                    len(rel_), "/".join("%+.2f" % v for v in rel_), spread, "/".join("%.2f" % v for v in lo),
                    "/".join("%.2f" % v for v in oo))
                it["repeats"] = txt
                same_sign = all(v > 0 for v in rel_) or all(v < 0 for v in rel_)
                if same_sign and min(abs(v) for v in rel_) > tol:
                    old = it["why"] if it["verdict"] == "GAP" else ""
                    it["verdict"] = "GAP"
                    it["why"] = "consistent over the repeats and beyond the pace spread: " + txt + \
                        ("; " + old if old else "")
                    it["settle"] = ""
                elif max(abs(v) for v in rel_) <= tol:
                    it["verdict"] = "NOISE"
                    it["why"] = "inside the measured pace spread: " + txt
                    it["settle"] = ""
                elif spread > GAP_S and min(abs(v) for v in rel_) <= GAP_S:
                    near = sum(1 for v in rel_ if abs(v) <= GAP_S)
                    it["verdict"] = "NOISE"
                    it["why"] = ("tour drift: within %.1f s of LP1 in %d of %d runs; in the others it came at another "
                                 "tour step (" % (GAP_S, near, len(rel_))) + txt + ")"
                    it["settle"] = ""
                else:
                    it["verdict"] = "UNVERIFIED"
                    it["why"] = "varies between runs of the same tour: " + txt
                    it["settle"] = "a fixed-position check (stand at the spot, no teleports) on both sides"
            elif not k.endswith(" count") and it.get("side") in ("lp1", "ours"):
                x = stats.get(k)
                if not x:
                    continue
                other = "ours" if it["side"] == "lp1" else "lp1"
                txt = "LP1 in %d / ours in %d of %d runs" % (x["lp1"], x["ours"], n_runs)
                it["repeats"] = txt
                it["title"] += " [%s]" % txt
                if x[other] and it["verdict"] == "GAP":
                    it["verdict"] = "UNVERIFIED"
                    it["why"] = "tour-dependent (%s); %s" % (txt, it["why"])
                    it["settle"] = "the step where it happens, walked instead of teleported, on both sides"
                elif not x[other] and x[it["side"]] == n_runs:
                    it["why"] = (it["why"] + "; " if it["why"] else "") + "every run: " + txt
                    if it["verdict"] == "UNVERIFIED" and it.get("kind") == "kill" and it["side"] == "lp1" and n_runs >= 3:
                        # LP1 breaks / kills it in every repeat of the same tour, ours never: not fight luck any more
                        # (ours-only kills stay UNVERIFIED: our silent deletes s5 / s9 / s2 are logged as kills)
                        it["verdict"] = "GAP"
                        it["settle"] = ""
        elif it["src"] == "cue" and n_cue_runs >= 2:
            cue = it["key"][4:]
            runs = cues.get(cue)
            if not runs:
                continue
            diff = sum(1 for a, o in runs if a != o)
            txt = "differs in %d of %d runs (%s)" % (diff, len(runs), ", ".join("%d/%d" % r for r in runs))
            it["repeats"] = txt
            it["title"] += " [%s]" % txt
            if diff < len(runs) and it["verdict"] == "GAP":
                it["verdict"] = "UNVERIFIED"
                it["why"] = "tour-dependent (%s); %s" % (txt, it["why"])
                it["settle"] = "the step where it happens, walked instead of teleported, on both sides"


def cue_items(stage):
    b, rows = sound_cues(stage)
    items = []
    if not b:
        return items, None
    t_run = b[0]      # the run's start (ours.json 'started'), not the report's write time
    try:
        t_run = parse_local(jload(os.path.join(os.path.dirname(b[1]), "ours.json")).get("started")) or b[0]
    except (OSError, ValueError):
        pass
    for cue, a, o in rows:
        cat = cue.split(" ")[0]
        k = "cue " + cue
        title = "%s: LP1 %d, ours %d (Sound's cue list)" % (cue, a, o)
        it = mk(stage, "cue", k, title, vis=VIS.get(cat, 5), evidence=[rel(b[1])], kind=cat if cat != "bank" else "cue",
                side="lp1" if a > o else "ours", ev_time=t_run)
        if a and o and cat in ("se", "click"):
            it.update(verdict="UNVERIFIED", why="count differs (%d vs %d): play-driven (door / fight / page) counts" % (a, o),
                      settle="Play's run of the stage with the same route on both sides")
        items.append(it)
    return items, b


def visual_items(stage):
    b, m = review_metrics(stage)
    items = []
    if not m:
        return items, b
    for name, v in m.get("views", {}).items():
        flags = [f for f in v.get("flags", []) if not f.startswith("MOSTLY_DIFFERENT")]
        dl = abs(v.get("luma_lp1", 0) - v.get("luma_ours", 0))
        if not flags and v.get("score", 0) < 6 and dl < 20:
            continue
        top = v.get("regions", [])[:2]
        fl = v.get("flip") or {}
        title = "view %s: score %.1f, %s; luma LP1 %s / ours %s%s; top: %s" % (
            name, v.get("score", 0), ", ".join(flags) or "no flags", v.get("luma_lp1"), v.get("luma_ours"),
            ("; FLIP mean %.3f" % fl["mean"]) if isinstance(fl, dict) and fl.get("mean") is not None else "",
            "; ".join("%s %s (%.1f %%)" % (r["kind"], r.get("where", ""), r["area_pct"]) for r in top))
        sheet = v.get("sheet") or os.path.join(os.path.dirname(b[1]), "%s_sheet.png" % name)
        it = mk(stage, "visual", "view %s" % name, title, vis=VIS["view"] + (2 if "LARGE_DIFF" in flags else 0),
                evidence=[rel(sheet), rel(b[1])], kind="view", ev_time=b[0], score=v.get("score", 0))
        items.append(it)
    return items, b


# ====================================================================== judging
def judge(items, rows, stage, ev_times):
    by_tok = collections.defaultdict(list)
    for r in rows:
        if r["stage"] in (stage, "m01"):
            for t in r["tokens"]:
                by_tok[t].append(r)
    for it in items:
        # 1. rules
        for ru in RULES:
            if ru.get("src") and ru["src"] != it["src"]:
                continue
            if ru.get("stage") and ru["stage"] != stage:
                continue
            if ru.get("side") and ru["side"] != it.get("side"):
                continue
            if not re.search(ru["key"], it["key"]):
                continue
            if it["verdict"] is None:
                it["verdict"] = ru["verdict"]
                it["why"] = ru["why"]
                it["cite"] = [ru["cite"]]
                it["settle"] = ru.get("settle", "")
                it["owner"] = ru.get("owner", "")
            break
        # 2. checklist rows that name the same thing
        toks = item_tokens(it)
        cand = {}
        for t in toks:
            for r in by_tok.get(t, []):
                cand[r["id"]] = r
        if it["src"] == "visual":     # a view is a place: only look / object / world-change rows describe it
            cand = {k: r for k, r in cand.items() if r["id"].split("-")[1][:2] in ("VI", "OB", "WC", "SQ")}
        rows_hit = sorted(cand.values(), key=lambda r: ({"GAP": 0, "GAP-branch": 1, "GAP-design": 2, "MATCH-design": 2,
                                                         "UNKNOWN": 3, "MATCH": 4}[r["klass"]], r["id"]))
        it["rows"] = [(r["id"], r["status"]) for r in rows_hit[:4]]
        if it["verdict"] is None and rows_hit:
            r = rows_hit[0]
            row_verdict(it, r)
        # 3. defaults
        if it["verdict"] is None:
            default_verdict(it)
        if not it["owner"] or it["owner"] == "-":
            it["owner"] = owner_for(it.get("kind", ""), it.get("cls", ""), it["key"].split(" ", 1)[-1])
        # evidence older than a merged fix in the item's area -> UNVERIFIED
        if it["verdict"] == "GAP" and it.get("ev_time"):
            for br, rx, st, what in FIXES:
                if (st and st != stage) or not re.search(rx, it["key"]):
                    continue
                m = branch_merged(br)
                if m and m[0] > it["ev_time"]:
                    it["verdict"] = "UNVERIFIED"
                    it["why"] = (it["why"] + "; " if it["why"] else "") + "seen before %s was merged" % br
                    it["settle"] = ("%s (merged %s, %s: %s) came after this evidence (%s): re-run it on main" % (
                        br, fmt_t(m[0]), m[1], what, fmt_t(it["ev_time"])))
                    break
        # evidence older than a merged fix of the row -> UNVERIFIED
        if it["verdict"] == "GAP" and it.get("ev_time") and it.get("fix_branches"):
            later = [(b, m) for b, m in it["fix_branches"] if m and m[0] > it["ev_time"]]
            if later:
                b, m = later[0]
                it["verdict"] = "UNVERIFIED"
                it["settle"] = ("the fix (%s) was merged into main %s (%s), after this evidence (%s): re-run the "
                                "evidence on main" % (b, fmt_t(m[0]), m[1], fmt_t(it["ev_time"])))
    return items


def row_verdict(it, r):
    it["cite"].append("%s (%s)" % (r["id"], r["status"][:60]))
    own = re.split(r"[(\",;]", r["owner"].replace("**", ""))[0].strip(" -*")
    if own:
        it["owner"] = " / ".join(SUCCESSOR.get(o.strip(), o.strip()) for o in own.split("/") if o.strip())
    k = r["klass"]
    if k in ("GAP-design", "MATCH-design") and it["src"] == "visual" and "FLAT_OVER_25PCT_OURS" in it.get("title", ""):
        # Retour2 2026-11-29: a look decision (grade, exposure) can't explain a quarter of OUR frame flat black / white
        # where LP1's isn't (s111 z_entry: a black slab in front of the camera was REMAPped by Lumen8's exposure row)
        it["verdict"] = "GAP"
        it["why"] = ("ours flat black / white over 25 %% of the frame where LP1 isn't: an object or geometry, not the "
                     "grade (%s is a look decision)" % r["id"])
        return
    if k in ("GAP-design", "MATCH-design"):
        it["verdict"] = "REMAP"
        it["why"] = "a design decision covers it: " + r["status"][:120]
        return
    if k == "GAP":
        it["verdict"] = "GAP"
        it["why"] = "known GAP " + r["id"]
        return
    if k == "GAP-branch":
        brs = sorted(set(re.findall(r"team/[\w.-]+", r["text"])))
        if not brs and own:
            brs = ["team/" + own.split("/")[0].strip().lower()]
        it["fix_branches"] = [(b, branch_merged(b)) for b in brs]
        on = [b for b, m in it["fix_branches"] if m]
        off = [b for b, m in it["fix_branches"] if not m]
        it["verdict"] = "GAP"
        it["why"] = "known GAP %s; fix on %s" % (r["id"], ", ".join(brs) or "a branch")
        if off and not on:
            it["why"] += " (not on main yet)"
        return
    if k == "UNKNOWN":
        return        # defaults judge it; the row is cited
    if k == "MATCH":
        it["contradicts"] = r["id"]


def default_verdict(it):
    src, side, cat = it["src"], it.get("side"), it.get("kind", "")
    if src == "placement":
        it["verdict"] = "GAP"
        it["why"] = "placement differs and no converter rule or decision explains it"
    elif src == "live":
        if it["key"].endswith(" moved"):
            it["verdict"] = "UNVERIFIED"
            it["why"] = "same unit 1-3 m off in the live snaps; the static records match"
            it["settle"] = "a door `read` of the unit on both sides at the same moment"
        else:
            it["verdict"] = "GAP" if it.get("vis", 0) >= 5 else "UNVERIFIED"
            it["why"] = "present on one side only in the live snaps (not parked, not dormant)"
            if it["verdict"] == "UNVERIFIED":
                it["settle"] = "a door `read` of the unit's draw state on both sides (is it drawn?)"
    elif src == "event":
        if it["key"].endswith((" count", " timing")):
            if it["verdict"] is None:
                it["verdict"] = "GAP"
                it["why"] = "%s differs beyond the 2.0 s tour tolerance" % it["key"]
        elif cat in ("kill",):
            it["verdict"] = "UNVERIFIED"
            it["why"] = "kills depend on who fought what in the tour"
            it["settle"] = "Play's run (scripted fights) on both sides"
        elif cat in ("flag",) and side == "ours":
            it["verdict"] = "UNVERIFIED"
            it["why"] = "ours sets a flag LP1 never set in this tour (may be a later / earlier step's flag)"
            it["settle"] = "timeline.py with --full on a second LP1 tour"
        else:
            it["verdict"] = "GAP"
            it["why"] = "%s happens on one side only" % cat
    elif src == "cue":
        it["verdict"] = "GAP" if it["key"].split(" ")[1] in ("voice", "music", "se") else "UNVERIFIED"
        it["why"] = "Sound's cue list differs"
        if it["verdict"] == "UNVERIFIED":
            it["settle"] = "which sounds of the bank play in LP1 and not in ours (Sound's cue diff per SE)"
    elif src == "visual":
        it["verdict"] = "UNVERIFIED"
        it["why"] = "review.py flags this view; a region score can't tell an object from lighting or weather"
        it["settle"] = "look at the sheet (regions numbered) and name what differs; then a checklist row"
    else:
        it["verdict"] = "UNVERIFIED"


# ====================================================================== checklist audit
PATH_RX = re.compile(r"`?((?:work|notes|game|source-files|tools)\\[^`|;,()\s]+)")
REL_RX = re.compile(r"`([\w.-]+\\[^`]+)`")
PY_RX = re.compile(r"\b([\w-]+\.py)\b")
MD_RX = re.compile(r"\b([A-Z][\w-]*\.md|[a-z][\w.-]*\.md)\b")
FILE_RX = re.compile(r"\b((?:lp1|stage|env|mission|ui|walk|lp1ref)[\w-]*\.(?:cpp|h|py))\b|\b(stage_mod|lp1_[a-z0-9_]+)\b")
DATE_RX = re.compile(r"\b(?:2026-)?(11)-(\d{2})\b")
SHA_RX = re.compile(r"\b([0-9a-f]{7,10})\b")
TEAMMATES = None


def teammates():
    global TEAMMATES
    if TEAMMATES is None:
        TEAMMATES = {os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(SHARED, "*.md"))}
    return TEAMMATES


def resolve(path):
    p = path.rstrip(".`'\")")
    full = p if os.path.isabs(p) else os.path.join(ROOT, p)
    if "<" in p:
        return None, True          # template path (<stage>), not checkable
    if "/" in p:                   # "cmp_page1/2/3/6.png": a list written as one path; check the first
        m = re.match(r"(.*?)(\d+)((?:/\d+)+)(\.\w+)$", p)
        if m:
            p = m.group(1) + m.group(2) + m.group(4)
        else:
            return None, True
    full = p if os.path.isabs(p) else os.path.join(ROOT, p)
    if any(c in p for c in "*?"):
        g = glob.glob(full)
        return (max(g, key=os.path.getmtime) if g else None), False
    if os.path.exists(full):
        return full, False
    # the evidence often names a file under a folder named earlier in the cell
    return None, False


def audit_rows(rows, scen, items_by_stage, mj_zones):
    out = []
    for r in rows:
        ev = r["evidence"]
        res = {"id": r["id"], "status": r["status"], "klass": r["klass"], "line": r["line"], "flags": [],
               "files": [], "missing": [], "scen": [], "notes": []}
        found_dirs = []
        for m in PATH_RX.finditer(ev):
            p, tmpl = resolve(m.group(1))
            if tmpl:
                continue
            if p:
                res["files"].append(p)
                found_dirs.append(os.path.dirname(p) if os.path.isfile(p) else p)
            else:
                res["missing"].append(m.group(1))
        for m in REL_RX.finditer(ev):
            s = m.group(1)
            if PATH_RX.match(s):
                continue
            hit = None
            for dd in found_dirs + [SCRATCH]:
                p, tmpl = resolve(os.path.join(dd, s))
                if p:
                    hit = p
                    break
            if hit:
                res["files"].append(hit)
        for py in set(PY_RX.findall(r["text"])):
            runs = scen.get(py, [])
            in_suite = os.path.exists(os.path.join(SUITE, py))
            if not runs and not in_suite:
                continue
            last = runs[0] if runs else None
            last_main = next((x for x in runs if x[3]), None)
            res["scen"].append({"name": py, "in_suite": in_suite, "last": last, "last_main": last_main})
        for md in set(MD_RX.findall(ev)):
            if os.path.exists(os.path.join(NOTES, md)) or os.path.exists(os.path.join(SHARED, md)):
                res["notes"].append(md)
        names = [w for w in re.findall(r"\b([A-Z][a-z]+\d?)\b", ev) if w in teammates()]
        refs = [x for x in re.findall(r"\b((?:s223|s104|s111|m01)-[A-Z]{2}\d+)\b", ev) if x != r["id"]]
        if refs:     # "see that row": its evidence counts (checked on that row)
            res["notes"].append("row " + ", ".join(sorted(set(refs))))
        res["notes"] += sorted(set(names))
        # evidence time: newest cited file, else the newest date named in the text
        times = [os.path.getmtime(p) for p in res["files"] if os.path.exists(p)]
        ev_t = max(times) if times else None
        if ev_t is None:
            ds = [time.mktime((2026, int(mo), int(dd), 23, 59, 0, 0, 0, -1)) for mo, dd in DATE_RX.findall(r["text"])]
            ev_t = max(ds) if ds else None
        res["ev_time"] = ev_t
        k = r["klass"]
        lp1_side = re.search(r"lp1|LP1", ev) is not None
        if k.startswith("MATCH"):
            if not ev.strip():
                res["flags"].append("NO EVIDENCE: the evidence column is empty")
            elif not res["files"] and not res["scen"] and not res["notes"]:
                res["flags"].append("NO EVIDENCE: nothing checkable is cited (%s)" % ev[:80])
            elif not res["files"] and not res["scen"]:
                res["flags"].append("PROSE ONLY: cites notes / teammates (%s), no data file or scenario"
                                    % ", ".join(res["notes"][:4]))
            if res["missing"]:
                res["flags"].append("MISSING FILE: %s" % ", ".join(res["missing"][:4]))
            if (res["files"] or res["scen"]) and not lp1_side and not re.search(r"LP1|lp1", r["what"]):
                res["flags"].append("ONE-SIDED? the evidence names no LP1 side")
            for s in res["scen"]:
                lm, la = s["last_main"], s["last"]
                if lm and lm[1] not in ("PASS", "XFAIL"):
                    res["flags"].append("STALE: scenario %s %s on main's smoke %s (%s)" % (s["name"], lm[1], fmt_t(lm[0]), lm[2]))
                elif la and la[1] not in ("PASS", "XFAIL") and (not lm or la[0] > lm[0]):
                    res["flags"].append("CHECK: scenario %s last %s (%s, %s)" % (s["name"], la[1], fmt_t(la[0]), la[2]))
                if not s["in_suite"]:
                    res["flags"].append("scenario %s is not in main's suite" % s["name"])
            if ev_t:
                bases = set()
                for m in FILE_RX.finditer(r["text"]):
                    bases.add(os.path.splitext(m.group(1) or m.group(2))[0])
                bases.discard("lp1_osf")      # touched by nearly every converter merge; too broad
                hits = merges_after(ev_t, bases) if bases else []
                if hits:
                    res["flags"].append("STALE? files it names changed on main after the evidence (%s): %s" % (
                        fmt_t(ev_t), "; ".join("%s %s %s" % (fmt_t(h[0]), h[2], ",".join(os.path.basename(f) for f in h[3][:3]))
                                               for h in hits[:3])))
            # contradicted by the current audit
            toks = r["tokens"]
            for st in ([r["stage"]] if r["stage"] != "m01" else list(items_by_stage)):
                for it in items_by_stage.get(st, []):
                    if it["verdict"] == "GAP" and r["id"] in [rid for rid, _ in it["rows"]]:
                        res["flags"].append("CONTRADICTED: %s %s says %s" % (st, it["key"], it["title"][:90]))
            zs = [t.split(":")[1] for t in toks if t.startswith("zone:")]
            if r["stage"] in mj_zones:
                gone = [z for z in zs if z not in mj_zones[r["stage"]]]
                if gone:
                    res["flags"].append("zone(s) %s not in the current mission.json" % ", ".join(gone))
        if k == "GAP-branch":
            brs = sorted(set(re.findall(r"team/[\w.-]+", r["text"])))
            shas = [s for s in set(SHA_RX.findall(r["text"])) if not s.isdigit()]
            st = []
            for b in brs:
                m = branch_merged(b)
                st.append((b, m))
            merged = [(b, m) for b, m in st if m]
            pend = [b for b, m in st if not m]
            res["branches"] = st
            if merged:
                after = []
                for s in res["scen"]:
                    lm = s["last_main"]
                    if lm and lm[0] > max(m[0] for b, m in merged):
                        after.append("%s %s (%s)" % (s["name"], lm[1], fmt_t(lm[0])))
                txt = "ON MAIN: %s" % ", ".join("%s merged %s (%s)" % (b, fmt_t(m[0]), m[1]) for b, m in merged)
                if pend:
                    txt += "; still off main: %s" % ", ".join(pend)
                if after:
                    txt += "; scenarios run on main since: %s" % ", ".join(after)
                    if all(" PASS " in a + " " for a in after) and not pend:
                        txt += " -> can become MATCH (with its LP1 evidence)"
                else:
                    txt += " -> re-run its check on main (%s) to close it" % (
                        ", ".join(s["name"] for s in res["scen"]) or "the evidence named in the row")
                res["flags"].append(txt)
            elif shas:
                on = [s for s in shas if sha_on_main(s)]
                if on:
                    res["flags"].append("ON MAIN (commit %s) -> re-run its check on main" % ", ".join(on))
            if not brs and not shas:
                res["flags"].append("GAP (branch) names no branch or commit")
        out.append(res)
    return out


# ====================================================================== output
def stage_md(stage, items, srcs, d, head):
    cnt = collections.Counter(it["verdict"] for it in items)
    L = ["# Audit %s: LP1 vs ours, judged (audit.py, %s, main %s)" % (stage, time.strftime("%Y-%m-%d %H:%M"), head), ""]
    L.append("Counts: " + ", ".join("**%s %d**" % (v, cnt.get(v, 0)) for v in VERDICTS) + "  (%d items)" % len(items))
    L.append("")
    L.append("Evidence used:")
    for k, v in srcs.items():
        L.append("- %s: %s" % (k, v))
    L.append("")
    for v in VERDICTS:
        sel = [it for it in items if it["verdict"] == v]
        if not sel:
            continue
        sel.sort(key=lambda it: (-it["vis"], it["key"]))
        L.append("## %s (%d)" % (v, len(sel)))
        L.append("")
        L.append("| vis | item | why | source / rows | owner | evidence |" if v != "UNVERIFIED" else
                 "| vis | item | why | what would settle it | rows | evidence |")
        L.append("|---|---|---|---|---|---|")
        for it in sel:
            rows = ", ".join(r for r, _ in it["rows"][:3])
            cite = "; ".join(it["cite"])
            ev = "; ".join("`%s`" % e for e in it["evidence"][:2])
            if v == "UNVERIFIED":
                L.append("| %d | %s | %s | %s | %s | %s |" % (it["vis"], esc(it["title"]), esc(it["why"]),
                                                             esc(it["settle"] or "-"), rows, ev))
            else:
                L.append("| %d | %s | %s | %s | %s | %s |" % (it["vis"], esc(it["title"]), esc(it["why"]),
                                                             esc(cite + ((" / rows " + rows) if rows and rows not in cite else "")),
                                                             esc(it["owner"]), ev))
        L.append("")
    return "\n".join(L) + "\n"


def esc(s):
    return str(s).replace("|", "\\|").replace("\n", " ")


def checklist_md(aud, head):
    L = ["# Checklist audit (audit.py, %s, main %s)" % (time.strftime("%Y-%m-%d %H:%M"), head), ""]
    groups = collections.OrderedDict([("NO EVIDENCE", []), ("MISSING FILE", []), ("STALE", []), ("CONTRADICTED", []),
                                      ("PROSE ONLY", []), ("ONE-SIDED", []), ("ON MAIN", []), ("other", [])])
    for a in aud:
        for f in a["flags"]:
            g = next((k for k in groups if f.startswith(k)), "other")
            if g == "other" and f.startswith("STALE?"):
                g = "STALE"
            groups[g].append((a, f))
    for g, lst in groups.items():
        if not lst:
            continue
        L.append("## %s (%d)" % (g, len(lst)))
        L.append("")
        for a, f in lst:
            L.append("- **%s** (%s, line %d): %s" % (a["id"], a["status"][:50], a["line"], f))
        L.append("")
    return "\n".join(L) + "\n"


def run(stages, out, page=True):
    os.makedirs(out, exist_ok=True)
    t_start = time.time()
    head = main_head()
    rows = checklist_rows()
    scen = scenario_index()
    items_by_stage, srcs_by_stage, mj_zones = {}, {}, {}
    for st in stages:
        d = inspector.build(st, inspector.PARITY)
        mj_zones[st] = {z["id"] for z in d["zones"]}
        remaps = dict(inspector.lp1_osf.REMAP)
        remaps.update(inspector.lp1_osf.PICKUP_REMAP)
        remaps.update(inspector.SQUAD_REMAP)
        prun = inspector.parity_run(st, inspector.PARITY)
        items = placement_items(st, d) + live_items(st, d, remaps)
        ev, ev_time = event_items(st, d, prun)
        cues, cue_src = cue_items(st)
        if cues:   # Sound's cue list is the audio evidence; drop the event log's audio items it covers
            ev = [it for it in ev if it.get("kind") not in ("voice", "music", "se") or it["key"].endswith(" timing")]
            # a radio message's count: LP1 logs it once and each subtitle page as a voice, ours each page as a
            # message; when the cue list's voice / page rows of that message match, the count is the logger (Retour)
            differs = {it["key"][4:] for it in cues}
            for it in ev:
                m = re.match(r"^msg \d+:(\d+) count$", it["key"])
                if m and it["verdict"] is None and "voice " + m.group(1) not in differs and \
                        not any(d.startswith("page %s/" % m.group(1)) for d in differs):
                    it.update(verdict="NOISE", why="logger: LP1 logs a message once (its pages as voices), ours each "
                              "page; the cue list's voice %s / page rows match" % m.group(1),
                              cite=["%s (voice / page rows)" % rel(cue_src[1])])
        for it in items:      # live snaps come from the same Parity run as the events
            if it["src"] == "live" and not it.get("ev_time"):
                it["ev_time"] = ev_time
        vis, vis_src = visual_items(st)
        items += ev + cues + vis
        srcs = collections.OrderedDict()
        srcs["placements"] = "inspector.build (LP1 %s vs ours lpc\\%s\\%s)" % (d["lp1_src"], st, d["ours_src"])
        srcs["live snaps + events"] = ("Parity `%s` (LP1 %s, ours %s)" % (d["run"]["dir"], d["run"]["lp1"], d["run"]["ours"])
                                       if d.get("run") else "none")
        srcs["audio cues"] = "`%s` (%s)" % (rel(cue_src[1]), fmt_t(cue_src[0])) if cue_src else "none"
        srcs["visual"] = "`%s` (%s)" % (rel(vis_src[1]), fmt_t(vis_src[0])) if vis_src else "none"
        pr = play_runs(st)
        srcs["Play"] = ("`%s` (%s): not judged yet (format pending)" % (rel(pr[0][1]), fmt_t(pr[0][0]))) if pr else \
            "no run with lp1.json + ours.json yet (work\\scratch\\play in progress)"
        stale_merges = [(fmt_t(m[0]), m[2] or m[3][:30]) for m in merges() if ev_time and m[0] > ev_time]
        if stale_merges:
            srcs["merged after the Parity run"] = ", ".join("%s %s" % x for x in stale_merges[:20]) + \
                (" (+%d more)" % (len(stale_merges) - 20) if len(stale_merges) > 20 else "")
        judge(items, rows, st, ev_time)
        if REPEATS:
            rs, rs_used = repeat_stats(st)
            rc, rc_used = repeat_cues(st)
            apply_repeats(items, rs, rc, len(rs_used), len(rc_used))
            srcs["repeats (pace spread)"] = "%d tour runs (%s); cue lists from %d" % (
                len(rs_used), ", ".join("`%s`" % rel(x) for x in rs_used), len(rc_used))
        items_by_stage[st] = items
        srcs_by_stage[st] = srcs
        for n, it in enumerate(items):
            it["n"] = n
        with open(os.path.join(out, st + ".md"), "w", encoding="utf-8") as f:
            f.write(stage_md(st, items, srcs, d, head))
        with open(os.path.join(out, st + ".json"), "w", encoding="utf-8") as f:
            json.dump({"stage": st, "generated": time.strftime("%Y-%m-%d %H:%M"), "main": head,
                       "items": [{k: v for k, v in it.items() if k not in ("fix_branches",)} for it in items],
                       "page": page_data(items)},
                      f, indent=1, default=list)
        if page:
            d["audit"] = page_data(items)
            p = os.path.join(inspector.OUT, st + ".html")
            os.makedirs(inspector.OUT, exist_ok=True)
            with open(p + ".tmp", "w", encoding="utf-8") as f:
                f.write(inspector.page(d))
            os.replace(p + ".tmp", p)
    aud = audit_rows(rows, scen, items_by_stage, mj_zones)
    with open(os.path.join(out, "checklist.md"), "w", encoding="utf-8") as f:
        f.write(checklist_md(aud, head))
    with open(os.path.join(out, "checklist.json"), "w", encoding="utf-8") as f:
        json.dump(aud, f, indent=1, default=list)
    return items_by_stage, srcs_by_stage, aud, head, time.time() - t_start


def page_data(items):
    return [{"n": it["n"], "v": it["verdict"], "key": it["key"], "title": it["title"], "why": it["why"],
             "cite": it["cite"], "settle": it["settle"], "owner": it["owner"], "rows": [r for r, _ in it["rows"]],
             "ev": it["evidence"], "link": it["link"], "vis": it["vis"]} for it in items]


def summary_md(ibs, sbs, aud, head, secs):
    L = ["# LP1 Missions 0 / 1: audit (Auditor, generated by `work\\tools\\audit.py`, %s, main %s)" % (
        time.strftime("%Y-%m-%d %H:%M"), head), "",
        "Every LP1-vs-ours difference the mission inspector finds, plus the existing evidence (Parity's tours and "
        "events, Sound's cue lists, review.py, scenario results, main's merge history), judged: **GAP** (a player "
        "would notice), **REMAP** (deliberate, with its source), **NOISE** (capture / timing jitter, parked or "
        "sleeping units, moving swarms), **UNVERIFIED** (says what would settle it). Re-run: "
        "`python work\\tools\\audit.py s223 s104 s111` (%.0f s). Per stage: `work\\scratch\\audit\\<stage>.md`; "
        "checklist audit: `work\\scratch\\audit\\checklist.md`; the inspector pages colour each difference by "
        "verdict (`work\\scratch\\inspector\\<stage>.html`, Audit tab)." % secs, ""]
    L.append("## Counts")
    L.append("")
    L.append("| stage | GAP | REMAP | NOISE | UNVERIFIED | items |")
    L.append("|---|---|---|---|---|---|")
    tot = collections.Counter()
    for st, items in ibs.items():
        c = collections.Counter(it["verdict"] for it in items)
        tot.update(c)
        L.append("| %s | %d | %d | %d | %d | %d |" % (st, c["GAP"], c["REMAP"], c["NOISE"], c["UNVERIFIED"], len(items)))
    L.append("| all | %d | %d | %d | %d | %d |" % (tot["GAP"], tot["REMAP"], tot["NOISE"], tot["UNVERIFIED"], sum(tot.values())))
    L.append("")
    L.append("## GAPs, most visible first")
    L.append("")
    L.append("| vis | stage | item | why / rows | owner | evidence |")
    L.append("|---|---|---|---|---|---|")
    gaps = [it for items in ibs.values() for it in items if it["verdict"] == "GAP"]
    gaps.sort(key=lambda it: (-it["vis"], it["stage"], it["key"]))
    for it in gaps:
        rows = ", ".join(r for r, _ in it["rows"][:3])
        L.append("| %d | %s | %s | %s%s | %s | %s |" % (it["vis"], it["stage"], esc(it["title"]), esc(it["why"]),
                                                     (" (" + rows + ")") if rows and rows not in it["why"] else "",
                                                     esc(it["owner"]), "; ".join("`%s`" % e for e in it["evidence"][:2])))
    L.append("")
    unv = [it for items in ibs.values() for it in items if it["verdict"] == "UNVERIFIED" and "merged" in it["settle"] and "re-run" in it["settle"]]
    if unv:
        L.append("## Known GAPs whose fix merged after the evidence (re-run on main to close or reopen)")
        L.append("")
        for it in sorted(unv, key=lambda it: (-it["vis"], it["key"])):
            L.append("- %s %s: %s. %s" % (it["stage"], esc(it["title"]), esc(it["why"]), esc(it["settle"])))
        L.append("")
    L.append("## Checklist audit")
    L.append("")
    m_rows = [a for a in aud if a["klass"].startswith("MATCH")]
    noev = [a for a in m_rows if any(f.startswith(("NO EVIDENCE", "MISSING FILE")) for f in a["flags"])]
    prose = [a for a in m_rows if any(f.startswith("PROSE ONLY") for f in a["flags"]) and a not in noev]
    stale = [a for a in m_rows if any(f.startswith(("STALE", "CONTRADICTED", "zone(s)")) for f in a["flags"])]
    onmain = [a for a in aud if a["klass"] == "GAP-branch" and any(f.startswith("ON MAIN") for f in a["flags"])]
    can = [a for a in onmain if any("can become MATCH" in f for f in a["flags"])]
    L.append("%d MATCH rows: **%d without checkable evidence** (none, or a cited file is missing), %d with prose "
             "only (a note or a teammate, no data file or scenario), **%d stale or contradicted** (a cited scenario fails "
             "on main, a file the row names changed on main after the evidence, or the current data disagrees). %d "
             "GAP (branch) rows are on main now (%d with a passing check on main since the merge)." % (
                 len(m_rows), len(noev), len(prose), len(stale), len(onmain), len(can)))
    L.append("")
    for title, lst, pref in (("MATCH without checkable evidence", noev, ("NO EVIDENCE", "MISSING FILE")),
                             ("MATCH stale or contradicted", stale, ("STALE", "CONTRADICTED", "zone(s)")),
                             ("GAP (branch) now on main", onmain, ("ON MAIN",))):
        if not lst:
            continue
        L.append("### %s (%d)" % (title, len(lst)))
        L.append("")
        for a in lst:
            L.append("- **%s** (%s): %s" % (a["id"], esc(a["status"][:40]), " / ".join(esc(f) for f in a["flags"] if f.startswith(pref))))
        L.append("")
    if prose:
        L.append("### MATCH with prose-only evidence (%d)" % len(prose))
        L.append("")
        L.append(", ".join(a["id"] for a in prose))
        L.append("")
    L.append("## Evidence used per stage")
    L.append("")
    for st, s in sbs.items():
        L.append("**%s**" % st)
        for k, v in s.items():
            L.append("- %s: %s" % (k, v))
        L.append("")
    L.append("## How the verdicts are made")
    L.append("")
    L.append("1. `RULES` in audit.py: deliberate differences with a written source (converter tables, Chris's decisions, "
             "teammates' mappings). 2. The parity checklist: a row naming the same class / zone / flag / message / "
             "voice / BGM / SE / view gives its status (GAP -> GAP, GAP (design) -> REMAP, GAP (branch) -> GAP, or "
             "UNVERIFIED when its fix merged into main after the evidence was taken). 3. Defaults: parked or pooled "
             "units, sleeping (dormant) units and balanced moving characters are NOISE; event timing within 2 frames "
             "or 0.35 s of the logger jitter is NOISE, up to 2.0 s UNVERIFIED (tour pace), beyond GAP; one-sided "
             "scripted events and unexplained placements are GAP; kills, SE counts and review.py regions are "
             "UNVERIFIED until a row names them.")
    L.append("")
    return "\n".join(L) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("stages", nargs="*", default=["s223", "s104", "s111"])
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--summary", default=SUMMARY, help="summary notes file ('' = none)")
    ap.add_argument("--no-page", action="store_true", help="don't rewrite the inspector pages")
    ap.add_argument("--parity-run", help="Parity run folder (name under work\\scratch\\parity, or a path) for the live "
                                         "snaps + events (default: the newest run of each stage with both sides)")
    ap.add_argument("--sound-run", help="Sound run folder (name under work\\scratch\\sound, or a path) holding "
                                        "<stage>\\cues.md (default: the newest)")
    ap.add_argument("--review", help="review.py output root holding <stage>\\metrics.json (default: the newest anywhere)")
    ap.add_argument("--repeats", help="comma-separated Parity run folders of the same tour (incl. --parity-run): timing "
                                      "is judged against their measured pace spread, one-sided events / cues seen on "
                                      "both sides in some runs become tour-dependent")
    a = ap.parse_args(argv)
    global SOUND_RUN, REVIEW_DIR, REPEATS
    inspector.RUN = a.parity_run
    SOUND_RUN = a.sound_run
    REVIEW_DIR = a.review
    REPEATS = [x.strip() for x in (a.repeats or "").split(",") if x.strip()]
    stages = [s.lower() for s in a.stages]
    ibs, sbs, aud, head, secs = run(stages, a.out, page=not a.no_page)
    for st, items in ibs.items():
        c = collections.Counter(it["verdict"] for it in items)
        print("%s: %s (%d items) -> %s" % (st, ", ".join("%s %d" % (v, c.get(v, 0)) for v in VERDICTS), len(items),
                                            os.path.join(a.out, st + ".md")))
    m_rows = [x for x in aud if x["klass"].startswith("MATCH")]
    print("checklist: %d rows, %d MATCH; flagged MATCH rows %d -> %s" % (
        len(aud), len(m_rows), sum(1 for x in m_rows if x["flags"]), os.path.join(a.out, "checklist.md")))
    if a.summary:
        with open(a.summary + ".tmp", "w", encoding="utf-8") as f:
            f.write(summary_md(ibs, sbs, aud, head, secs))
        os.replace(a.summary + ".tmp", a.summary)
        print("summary ->", a.summary)
    print("%.1f s" % secs)


if __name__ == "__main__":
    main()
