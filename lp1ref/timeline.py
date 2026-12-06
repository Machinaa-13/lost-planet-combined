#!/usr/bin/env python3
r"""LP1 vs ours as a timeline (Parity 2026-11-24).

    python work\lp1ref\timeline.py <stage> [--dir DIR] [--lp1 FILE] [--ours FILE] [--out FILE] [--full] [--tol 2.0]

Reads the two event logs compare.py writes (work\scratch\compare\<stage>\lp1.json / ours.json; --lp1 / --ours take
any pair, e.g. an older LP1 run against a fresh ours run made with the same views file) and lines them up:

  * both sides are cut into tour steps at their teleports (LP1 `teleport`, ours door `change` teleport), and the steps
    are paired by target position (within 3 m, in order), so every reaction is compared with what the other game did
    after arriving at the same spot;
  * events are reduced to comparable keys:
        msg  <file:no>          LP1 lp1_msg / ours lp1_radio (zone and radio-list subtitles)
        voice <no>              LP1 lp1_radio_voice / ours "speak mN message N" (LP1's hook misses some lines)
        flag <kind/no=v>        both lp1_flag
        group <n>               LP1 lp1_group_woken / ours "sN: group N woken"
        zone <hN>               fire-once AreaHit zones only (LP1 logs no others): message / jump / checkpoint zones
        music <BGMnnnnn>        LP1 lp1_music / ours "music: BGMnnnnn" or a bgm request mapped by stage_music.txt
        se <bank:req>           LP1 lp1_se (EF_* banks; SYSTEM_00 = menu / hint-screen sounds) / ours SE lines
        spawn <class>, kill <class>, cleared, clear
  * per step: what only LP1 did, what only ours did, and keys on both sides whose time after arrival differs by more
    than --tol seconds.

Output: markdown (stdout or --out): totals per category, the step table, then (--full) both timelines.
Ours' LPC.log lines (`ours_log`, wall clock) are put on the door's clock by matching lines that also came through the
door ring (lp1_log), else by the radio subtitles.
"""
import argparse
import json
import math
import os
import re
import statistics
import sys
from collections import Counter, defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
GAME = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")
CATS = ["zone", "msg", "voice", "flag", "group", "music", "se", "spawn", "kill", "cleared", "clear", "row", "other"]


def stage_music(stage):
    m = {}
    try:
        for l in open(os.path.join(GAME, "voice", "stage_music.txt")):
            p = l.split()
            if len(p) >= 3 and p[0] == stage:
                m[int(p[2])] = "BGM%05d" % int(p[1])
    except OSError:
        pass
    return m


def fire_once_zones(stage):
    """AreaHit zones LP1's event log reports (message 0x1, jump 0x2, checkpoint 0x200)"""
    try:
        mj = json.load(open(os.path.join(GAME, stage, "mission.json")))
    except OSError:
        return None
    return {"h%d" % z["index"] for z in mj.get("hit", []) if z.get("success", 0) & 0x203}


def wall(text):
    m = re.match(r"\[(\d+):(\d+):(\d+)\.(\d+)\]", text)
    if not m:
        return None
    h, mi, s, ms = (int(x) for x in m.groups())
    return h * 3600 + mi * 60 + s + ms / 1000.0


def strip_wall(text):
    return re.sub(r"^\[[\d:.]+\]\s*", "", text)


def ours_clock(events):
    """offset so that t = wall + off for ours_log lines"""
    ring = {}
    for e in events:
        if e["kind"] == "lp1_log" and "t" in e:
            ring.setdefault(e["text"].strip(), e["t"])
    offs = []
    for e in events:
        if e["kind"] != "ours_log":
            continue
        w = wall(e["text"])
        if w is None:
            continue
        txt = strip_wall(e["text"])
        txt = re.sub(r"^lp1 mission: ", "", txt).strip()
        if txt in ring:
            offs.append(ring[txt] - w)
    if not offs:   # radio subtitles: "speak ... message N" vs lp1_radio of that key
        radio = [e for e in events if e["kind"] == "lp1_radio" and "t" in e]
        speaks = [e for e in events if e["kind"] == "ours_log" and "speak m" in e["text"]]
        for a, b in zip(radio, speaks):
            w = wall(b["text"])
            if w is not None:
                offs.append(a["t"] - w)
    return statistics.median(offs) if offs else None


def norm_lp1(ev, stage):
    out = []
    # MissionDiff 2026-12-02 (Map104): lp1_se is only LP1's playSeByName (once a second per name); every SE request
    # goes through the sSound request hooks (lp1_se_req: s104's roof entrance EF_AK00_TOJO 2 / 6 come only there), so
    # when a run has them they are the LP1 side's SEs (as cues.py does)
    has_req = any(e.get("kind") == "lp1_se_req" for e in ev)
    for e in ev:
        k, t = e["kind"], e.get("t")
        if t is None:
            continue
        key = None
        if k == "lp1_msg":
            key = ("msg", e["key"])
        elif k == "lp1_radio_voice":
            key = ("voice", str(e["msg"]))
        elif k == "lp1_flag":
            key = ("flag", "%d/%d=%d" % (e["fkind"], e["no"], e["value"]))
        elif k == "lp1_group_woken":
            key = ("group", str(e["group"]))
        elif k == "lp1_zone_fired":
            key = ("zone", "h" + str(e["zone"]))   # AreaHit zones (slot = the stage part, not hit / set)
        elif k == "lp1_music":
            key = ("music", e["bgm"])
        elif k == "lp1_se" and not has_req:
            key = ("se", "%s:%s" % (e["se"].split("\\")[-1], e.get("request")))
        elif k == "lp1_se_req":
            bank = (e.get("path") or "").split("\\")[-1]
            if bank.upper().startswith(("EF_", "OM_", "SYSTEM_00")):   # the categories ours' RX logs (scripted / menu)
                key = ("se", "%s:%s" % (bank, e.get("request")))
        elif k == "unit_spawned":
            key = ("spawn", e.get("class", "?"))
        elif k == "unit_killed":
            key = ("kill", e.get("class", "?"))
        elif k == "units_cleared":
            key = ("cleared", "")
        elif k in ("lp1_clear", "lp1_clear_requested"):
            key = ("clear", k)
        elif k == "lp1_row":
            key = ("row", e.get("name", ""))
        elif k == "teleport":
            out.append((t, "tp", e["pos"], e))
            continue
        elif k == "lp1_stage_loaded":
            out.append((t, "load", e.get("stage"), e))
            continue
        if key:
            out.append((t, key[0], key[1], e))
    return out


RX = [
    (re.compile(r"^zone (h\d+) fired"), "zone"),
    (re.compile(r"^s\d+: group (\d+) woken"), "group"),
    (re.compile(r"speak m\d+ message (\d+)"), "voice"),
    (re.compile(r"music: (BGM\d{5})\b"), "music"),
    (re.compile(r"SE (EF_\w+|OM_\w+|AK_\w+|RV_\w+) request (\d+) played"), "se2"),
    (re.compile(r"cue (quake|results)\b.*?(EF_\w+|BGM\d+)?"), "cue"),
    (re.compile(r"ak10 #\d+: SE (0x[0-9A-Fa-f]+)"), "seraw"),
    (re.compile(r"sound\\bgm request (\d+) requested"), "bgmreq"),
    (re.compile(r"MISSION \d+ COMPLETE|mission cleared|requestMissionClear|Lp1MissionRequestClear"), "clear"),
    (re.compile(r"exposition page (\d+)"), "hint"),
]


def ours_clock_fn(events):
    """Turbo 2026-11-29: wall -> door clock for ours_log lines. A tour run under `time speed` (compare.py --speed:
    events carry "wt", t is game time) gets a piecewise-linear map through every line seen in both the ring and LPC.log
    (the game clock runs at another rate than the wall clock there); a normal run the constant offset as before."""
    if not any("wt" in e for e in events):
        off = ours_clock(events)
        return None if off is None else (lambda w: w + off)
    ring = {}
    for e in events:
        if e["kind"] == "lp1_log" and "t" in e:
            ring.setdefault(e["text"].strip(), e["t"])
    pts = []
    for e in events:
        if e["kind"] != "ours_log":
            continue
        w = wall(e["text"])
        txt = re.sub(r"^lp1 mission: ", "", strip_wall(e["text"])).strip()
        if w is not None and txt in ring:
            pts.append((w, ring[txt]))
    pts = sorted(set(pts))
    if len(pts) < 2:
        off = ours_clock(events)
        return None if off is None else (lambda w: w + off)

    def f(w):
        if w <= pts[0][0]:
            return pts[0][1] + (w - pts[0][0])
        for (w0, t0), (w1, t1) in zip(pts, pts[1:]):
            if w <= w1:
                return t0 + (t1 - t0) * ((w - w0) / (w1 - w0) if w1 > w0 else 0.0)
        return pts[-1][1] + (w - pts[-1][0])
    return f


def norm_ours(ev, stage):
    out = []
    clock = ours_clock_fn(ev)
    bgm = stage_music(stage)
    seen_txt = set()
    for e in ev:
        k = e["kind"]
        t = e.get("t")
        if k == "ours_log":
            w = wall(e["text"])
            if w is None or clock is None:
                continue
            t = clock(w)
            txt = strip_wall(e["text"])
            txt = re.sub(r"^lp1 mission: ", "", txt).strip()
            # lines that also came through the door ring are taken from there
            if txt in seen_txt:
                continue
        elif t is None:
            continue
        key = None
        if k == "lp1_radio":
            key = ("msg", e.get("key", e.get("text", "")))
        elif k == "lp1_flag":
            key = ("flag", "%d/%d=%d" % (e["fkind"], e["no"], e["value"]))
        elif k == "unit_spawned":
            key = ("spawn", e.get("class", "?"))
        elif k == "unit_killed":
            key = ("kill", e.get("class", "?"))
        elif k == "units_cleared":
            key = ("cleared", "")
        elif k == "change" and e.get("ckind") == "teleport":
            try:
                pos = [float(x) for x in str(e.get("new", "")).split(",")[:3]]
                out.append((t, "tp", pos, e))
            except ValueError:
                pass
            continue
        elif k == "lp1_stage_loaded":
            out.append((t, "load", e.get("stage"), e))
            continue
        elif k in ("lp1_log", "ours_log"):
            txt = strip_wall(e["text"])
            txt = re.sub(r"^lp1 (mission|voice): ", "", txt).strip()
            if k == "lp1_log":
                seen_txt.add(e["text"].strip())
            for rx, cat in RX:
                m = rx.search(txt)
                if not m:
                    continue
                if cat == "se2":
                    key = ("se", "%s:%s" % (m.group(1), m.group(2)))
                elif cat == "cue":
                    key = ("se", "EF_QUAKE:0") if m.group(1) == "quake" else ("music", "BGM00036")
                elif cat == "seraw":
                    key = ("se", "raw:" + m.group(1))
                elif cat == "bgmreq":
                    b = bgm.get(int(m.group(1)))
                    key = ("music", b) if b else ("music", "req" + m.group(1))
                elif cat == "clear":
                    key = ("clear", "lp1_clear")
                elif cat == "hint":
                    key = ("other", "hint page " + m.group(1))
                else:
                    key = (cat, m.group(1))
                break
        if key:
            out.append((t, key[0], key[1], e))
    out.sort(key=lambda x: x[0])
    # one music start can log twice (BGM line + request line): keep the first within 0.2 s
    ded, last = [], {}
    for x in out:
        if x[1] == "music":
            lt = last.get(x[2])
            last[x[2]] = x[0]
            if lt is not None and x[0] - lt < 0.2:
                continue
        ded.append(x)
    return ded


def cut(stage_events, stage):
    """events from this stage's load on, split at teleports -> [(pos, t0, [events])]"""
    t_load = None
    for t, c, k, e in stage_events:
        if c == "load" and k == stage:
            t_load = t   # the last load of this stage wins (LP1 runs may load other stages first)
    if t_load is None:
        t_load = stage_events[0][0] if stage_events else 0
    steps = [(None, t_load, [])]
    for t, c, k, e in stage_events:
        if t < t_load - 0.5:
            continue
        if c == "load":
            if k != stage and t > t_load:
                break   # left the stage (jump to the next one)
            continue
        if c == "tp":
            # our door posts the teleport's `change` a frame or two after the zone it fired: events within 0.1 s
            # before a teleport belong to the new spot
            prev = steps[-1][2]
            moved = [x for x in prev if x[0] >= t - 0.1]
            del prev[len(prev) - len(moved):]
            steps.append((k, t, moved))
            continue
        steps[-1][2].append((t, c, k))
    return t_load, steps


def pair_steps(a, b, tol=300.0):
    """pair tour steps of the two sides by target position, in order"""
    pairs, j = [(0, 0)], 1
    for i in range(1, len(a)):
        pa = a[i][0]
        for jj in range(j, min(j + 6, len(b))):
            pb = b[jj][0]
            if pb and pa and math.dist(pa, pb) <= tol:
                pairs.append((i, jj))
                j = jj + 1
                break
    return pairs


def bag(events, cats):
    c = Counter()
    first = {}
    for t, cat, k in events:
        if cat in cats:
            c[(cat, k)] += 1
            first.setdefault((cat, k), t)
    return c, first


def fmt_key(ck):
    cat, k = ck
    return "%s %s" % (cat, k) if k != "" else cat


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("--dir")
    ap.add_argument("--lp1")
    ap.add_argument("--ours")
    ap.add_argument("--out")
    ap.add_argument("--full", action="store_true")
    ap.add_argument("--tol", type=float, default=2.0)
    ap.add_argument("--no-spawn", action="store_true", help="leave unit spawns out of the step table")
    a = ap.parse_args()
    d = a.dir or os.path.join(ROOT, "work", "scratch", "compare", a.stage)
    lp1 = json.load(open(a.lp1 or os.path.join(d, "lp1.json")))
    ours = json.load(open(a.ours or os.path.join(d, "ours.json")))
    fz = fire_once_zones(a.stage)
    L = norm_lp1(lp1["events"], a.stage)
    O = norm_ours(ours["events"], a.stage)
    if fz is not None:   # ours logs every zone; LP1 only fire-once ones
        O = [x for x in O if not (x[1] == "zone" and x[2] not in fz)]
    lt0, ls = cut(L, a.stage)
    ot0, os_ = cut(O, a.stage)
    pairs = pair_steps(ls, os_)
    cats = set(CATS) - ({"spawn"} if a.no_spawn else set())
    w = []
    w.append("# Timeline LP1 vs ours: %s\n" % a.stage)
    w.append("- LP1: `%s` (%s, %d events); ours: `%s` (%s, %d events)" % (
        a.lp1 or os.path.join(d, "lp1.json"), lp1.get("started"), len(lp1["events"]),
        a.ours or os.path.join(d, "ours.json"), ours.get("started"), len(ours["events"])))
    w.append("- tour steps: LP1 %d, ours %d, paired %d; times are seconds after the stage load (LP1 %.1f, ours %.1f)\n"
             % (len(ls), len(os_), len(pairs), lt0, ot0))
    # totals
    la, _ = bag([x for s in ls for x in s[2]], cats)
    ob, _ = bag([x for s in os_ for x in s[2]], cats)
    w.append("## Totals per category (whole stage)\n")
    w.append("| category | LP1 only | ours only |")
    w.append("|---|---|---|")
    for cat in CATS:
        if cat not in cats:
            continue
        only_l = [(k, n - ob.get(k, 0)) for k, n in la.items() if k[0] == cat and n > ob.get(k, 0)]
        only_o = [(k, n - la.get(k, 0)) for k, n in ob.items() if k[0] == cat and n > la.get(k, 0)]
        if not only_l and not only_o:
            continue
        f = lambda xs: ", ".join("%s%s" % (k[1] or k[0], " x%d" % n if n > 1 else "") for k, n in sorted(xs)) or "-"
        w.append("| %s | %s | %s |" % (cat, f(only_l), f(only_o)))
    # sequences (order) for the scripted categories
    w.append("\n## Order (scripted categories)\n")
    for cat in ("zone", "msg", "voice", "group", "music", "se", "clear"):
        sl = [k for s in ls for (t, c, k) in s[2] if c == cat]
        so = [k for s in os_ for (t, c, k) in s[2] if c == cat]
        if not sl and not so:
            continue
        same = "same" if sl == so else "DIFFERS"
        w.append("- **%s** (%s): LP1 `%s`" % (cat, same, " ".join(sl) or "-"))
        w.append("  ours `%s`" % (" ".join(so) or "-"))
    # per step
    w.append("\n## Per tour step (after arriving at the same spot)\n")
    w.append("| step | at | LP1 only | ours only | later / earlier by more than %.1f s |" % a.tol)
    w.append("|---|---|---|---|---|")
    for i, j in pairs:
        pl, tl, el = ls[i]
        po, to, eo = os_[j]
        bl, fl = bag(el, cats - {"spawn"})
        bo, fo = bag(eo, cats - {"spawn"})
        sl_, so_ = Counter(k for (t, c, k) in el if c == "spawn"), Counter(k for (t, c, k) in eo if c == "spawn")
        only_l = [fmt_key(k) + ("@%.1f" % (fl[k] - tl)) for k in bl if bo.get(k, 0) == 0]
        only_o = [fmt_key(k) + ("@%.1f" % (fo[k] - to)) for k in bo if bl.get(k, 0) == 0]
        if "spawn" in cats:
            for cls in set(sl_) | set(so_):
                if sl_[cls] != so_[cls]:
                    (only_l if sl_[cls] > so_[cls] else only_o).append("spawn %s x%d" % (cls, abs(sl_[cls] - so_[cls])))
        late = []
        for k in bl:
            if k in bo:
                dl, do = fl[k] - tl, fo[k] - to
                if abs(do - dl) > a.tol:
                    late.append("%s LP1 %.1f / ours %.1f" % (fmt_key(k), dl, do))
        if only_l or only_o or late:
            at = "start" if pl is None else "%d %d %d" % tuple(pl)
            w.append("| %d | %s (LP1 +%.0f s, ours +%.0f s) | %s | %s | %s |" % (
                i, at, tl - lt0, to - ot0, "; ".join(only_l) or "-", "; ".join(only_o) or "-", "; ".join(late) or "-"))
    unl = [i for i in range(len(ls)) if i not in {p[0] for p in pairs}]
    if unl:
        w.append("\nLP1 steps without an ours step at the same spot: %s" % unl)
    if a.full:
        for name, steps, t0 in (("LP1", ls, lt0), ("ours", os_, ot0)):
            w.append("\n## %s timeline\n" % name)
            for p, ts, evs in steps:
                w.append("- **%.1f** %s" % (ts - t0, "start" if p is None else "-> %d %d %d" % tuple(p)))
                for t, c, k in evs:
                    if c == "spawn" and a.no_spawn:
                        continue
                    w.append("  - %.1f %s %s" % (t - t0, c, k))
    txt = "\n".join(w) + "\n"
    if a.out:
        os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
        open(a.out, "w", encoding="utf-8").write(txt)
        print("wrote", a.out)
    else:
        sys.stdout.write(txt)


if __name__ == "__main__":
    main()
