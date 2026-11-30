#!/usr/bin/env python3
r"""Audio cue lists, LP1 vs ours (Sound 2026-11-24).

    python work\lp1ref\cues.py <stage> [--dir DIR] [--lp1 FILE] [--ours FILE] [--out FILE.md] [--tol 0.5]
                               [--baseline FILE.json]     write LP1's cue list per tour step (scenario baseline)
                               [--check FILE.json]        compare an ours.json against a baseline; exit 1 on a miss

Reads the event logs compare.py writes (lp1.json / ours.json, same views file on both sides) and reduces them to the
sounds each game actually requested:

  LP1 (lp1door.cpp hooks)                               ours (lp1_cuelog.cpp / lp1_voice.cpp door events)
  music <BGM>   playBgm start (lp1_music_slot restart,   cue_stream start of lpc\<st>\sound\bgm (request ->
                lp1_music not noop) or a zone start        BGM by stage_music.txt) / lpc\voice\cues #10 (BGM00036)
                (lp1_music_res restart)
  music_call    playBgm on a slot already playing it    "layer BGMnnnnn: already plays" / "BGMnnnnn already plays"
  music_off     fadeBgm with stop (frames -> end time)  cue_stream_end
  music_level   fadeBgm without stop / level zones      cue_stream_level (after the start's own fade-in)
  voice <no>    lp1_radio_voice flag 0                  "speak mN message N"
  page <no/i>   lp1_radio_voice flag i > 0              2nd.. subtitle page of a message (lp1_radio)
  click <req>   RV bank request 1 / 3 / 4               cue_se lpc\voice\RV_xxxx request 1 / 3 / 4
  se <bank:req> any other SE request (lp1_se_req)       cue_se / cue_sev (SE voice starts of lpc\ packages)
  amb <bank>    SEQ_BGS_* ambience requests             cue_sev of lpc\<st>\sound\SEQ_BGS_*
Both sides are cut into tour steps at their teleports and paired by target position (timeline.py), so each cue's
time is "seconds after arriving at the same spot". Menu sounds (SYSTEM_00) and the InterMission screen are listed
apart (ours has no InterMission screen yet: Flow).
"""
import argparse
import json
import os
import re
import sys
from collections import Counter, defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import timeline as T  # noqa: E402

DIFF_CATS = ["music", "music_off", "music_call", "voice", "page", "click", "se", "amb"]
BGM_RX = re.compile(r"BGM(\w{5})", re.I)


def bgm_of_path(p):
    """file-name digits, as LP1's BGM%05x of the id (BGM00020 = id 0x20)"""
    m = BGM_RX.search(p or "")
    return "BGM" + m.group(1).upper() if m else None


UNIT_BANK = re.compile(r"^(AK|HM|VS|WP|SH|MT|PL|EM|NPC)_|_VOICE|^SE_", re.I)


def unit_bank(bank):
    """unit / weapon / material banks (footsteps, Akrid and soldier sounds, guns, VS): LP1 plays its own, ours LP2's
    (parity m01-AU07..AU10); listed per stage as "bank" cues, not per request. OM_ / EF_ (scripted objects and
    events) stay "se" with their request number."""
    return bool(UNIT_BANK.search(bank or ""))


def bank_of(p):
    return (p or "?").replace("/", "\\").split("\\")[-1]


def norm_lp1(ev, stage):
    out = []
    has_slot = any(e["kind"] == "lp1_music_slot" for e in ev)
    has_req = any(e["kind"] == "lp1_se_req" for e in ev)
    for e in ev:
        k, t = e["kind"], e.get("t")
        if t is None:
            continue
        key = None
        if k == "teleport":
            out.append((t, "tp", e["pos"], e)); continue
        if k == "lp1_stage_loaded":
            out.append((t, "load", e.get("stage"), e)); continue
        if k == "lp1_music":
            if e.get("noop"):
                key = ("music_call", e["bgm"].upper())
            elif not has_slot:
                key = ("music", e["bgm"].upper())
        elif k in ("lp1_music_slot", "lp1_music_res"):
            b = bgm_of_path(e.get("path"))
            if b and e.get("restart", True):
                key = ("music", b.upper())
            elif not b:
                key = ("music", "demo:" + bank_of(e.get("path")))
        elif k == "lp1_music_fade":
            if e.get("stop"):
                out.append((t + e.get("frames", 0) / 30.0, "music_off", e["bgm"].upper(), e)); continue
            key = ("music_level", "%s>%d" % (e["bgm"].upper(), e.get("level", 0)))
        elif k == "lp1_music_level":
            key = ("music_level", "%s>%d" % (e["bgm"].upper(), e.get("level", 0)))
        elif k == "lp1_radio_voice":
            key = ("voice", str(e["msg"])) if not e.get("flag") else ("page", "%d/%d" % (e["msg"], e["flag"]))
        elif k == "lp1_se_req" or (k == "lp1_se" and not has_req):
            bank = bank_of(e.get("path") or e.get("se"))
            req = e.get("request")
            if bank.startswith("RV_"):
                if req in (1, 3, 4):
                    key = ("click", str(req))
            elif bank.startswith("SEQ_BGS"):
                key = ("amb", bank)
            elif bank == "SYSTEM_00":
                key = ("menu", "%s:%s" % (bank, req))
            elif unit_bank(bank):
                key = ("bank", bank.upper())
            else:
                key = ("se", "%s:%s" % (bank.upper(), req))
        elif k == "lp1_row":
            key = ("row", e.get("name", ""))
        if key:
            out.append((t, key[0], key[1], e))
    out.sort(key=lambda x: x[0])
    return out


SPEAK = re.compile(r"speak m\d+ message (\d+)")
CALL = re.compile(r"(?:layer )?(BGM\d{5}):? already plays")


def norm_ours(ev, stage):
    out = []
    bgm = T.stage_music(stage)
    started = {}
    pages = defaultdict(int)
    last_key, last_key_t = None, -1e9
    for e in ev:
        k, t = e["kind"], e.get("t")
        if t is None:
            continue
        key = None
        if k == "change" and e.get("ckind") == "teleport":
            try:
                out.append((t, "tp", [float(x) for x in str(e.get("new", "")).split(",")[:3]], e))
            except ValueError:
                pass
            continue
        if k == "lp1_stage_loaded":
            out.append((t, "load", e.get("stage"), e)); continue
        p = (e.get("path") or "").lower()
        if k in ("cue_stream", "cue_stream_end", "cue_stream_level"):
            if "\\menu\\" in p:
                continue
            if p.endswith("\\sound\\bgm"):
                st = p.split("\\")[1] if p.startswith("lpc\\") else stage   # a track left from another stage
                bm = bgm if st == stage else T.stage_music(st)
                name = bm.get(int(e.get("request", -1)))
                if not name:   # level / fade requests 1000 (k+1) + r of track k
                    r = int(e.get("request", -1))
                    name = next((v for q, v in bm.items() if q // 1000 == r // 1000), "req%d" % r)
            elif p.endswith("voice\\cues"):
                name = "BGM00036" if e.get("request") == 10 else "cues#%s" % e.get("request")
            elif "\\demo\\" in p:
                name = "demo:" + p.split("\\")[-1]
            else:
                name = p
            if k == "cue_stream":
                started[e.get("voice")] = t
                key = ("music", name.upper() if name.lower().startswith("bgm") else name)
            elif k == "cue_stream_end":
                key = ("music_off", name.upper() if name.lower().startswith("bgm") else name)
            else:
                if t - started.get(e.get("voice"), -1e9) < 2.5:   # the start's own fade-in
                    continue
                key = ("music_level", "%s>%d" % (name.upper(), round(float(e.get("level", 0)) * 127)))
        elif k == "cue_se" or k == "cue_sev":
            bank = bank_of(e.get("path"))
            req = e.get("request")
            if p.startswith("lpc\\voice\\sound\\") and bank.upper().endswith("P"):
                bank = bank[:-1]   # lp1_se3d.py's positional copy of LP1 bank X is XP
            if bank.upper().startswith("RV_"):
                if req in (1, 3, 4):
                    key = ("click", str(req))
            elif bank.upper().startswith("SEQ_BGS") or "\\sound\\amb" in p:
                if k == "cue_sev":   # the bed's voice (its package); the zone's request (amb.srq) says the same
                    key = ("amb", bank.upper())
            elif k == "cue_se" and bank.upper() == "SYSTEM_00":
                key = ("menu", "SYSTEM_00:%s" % req)   # Sound10: LP1's system sounds (lpc\voice\SYSTEM_00: hint pages)
            elif k == "cue_se" and not unit_bank(bank):
                key = ("se", "%s:%s" % (bank.upper(), req))
            elif k == "cue_sev" and not p.startswith("lpc\\"):
                key = ("bank", bank.upper())    # an LP2 bank (its own units, footsteps, weapons)
            elif k == "cue_se" and "\\sound\\unit\\" in p.lower():
                key = ("bank", bank.upper())    # Sound5: an LP1 unit bank (lp1_unitsfx.py); counts: unitcues.py
        elif k == "lp1_audio":
            m = SPEAK.search(e.get("text", ""))
            if m:
                key = ("voice", m.group(1))
            m2 = CALL.search(e.get("text", ""))
            if m2:
                key = ("music_call", m2.group(1))
        elif k == "lp1_radio":
            kk = e.get("key", "")
            if kk == last_key and t - last_key_t < 30:
                pages[kk] += 1
                no = kk.split(":")[-1]
                key = ("page", "%s/%d" % (no, pages[kk]))
            else:
                pages[kk] = 0
            last_key, last_key_t = kk, t
        if key:
            out.append((t, key[0], key[1], e))
    out.sort(key=lambda x: x[0])
    return out


def stage_filter(norm, stage):
    """drop tracks of other stages (a previous stage's track ending at the load: depends on the route, not on the
    stage) and repeat requests of an ambience sequence (LP1 restarts SEQ_BGS_* every period, 11.57 s in s111; ours
    loops one baked wave of that period: lp1-sound.md "LP1 ambience")"""
    own = set(T.stage_music(stage).values()) | {"BGM00036"}
    seen_amb = set()
    out = []
    # a start stopped again within 0.25 s (ours: the s223 opening hush of a track still at level 0) is not heard
    gone = set()
    for i, x in enumerate(norm):
        if x[1] == "music":
            for y in norm[i + 1:]:
                if y[0] - x[0] > 0.25:
                    break
                if y[1] == "music_off" and y[2] == x[2]:
                    gone.add(id(x)); gone.add(id(y))
                    break
    for x in norm:
        if id(x) in gone:
            continue
        t, c, k, e = x
        if c in ("music", "music_off", "music_call", "music_level"):
            b = str(k).split(">")[0]
            if b.upper().startswith("BGM") and b.upper() not in own:
                continue
        if c == "music_off" and str(k).startswith("demo:"):
            continue   # a cut-scene soundtrack ends with its demo (LP1 never fades it; ours sees the voice end)
        if c in ("amb", "bank"):
            if (c, k) in seen_amb:
                continue
            seen_amb.add((c, k))
        out.append(x)
    return out


def steps_of(norm, stage):
    t_load, steps = T.cut(norm, stage)
    return t_load, steps


def collapse(evs):
    """music_level runs (a fade = many level reports) -> the first and the last"""
    out, run = [], None
    for x in evs:
        if x[1] == "music_level":
            nm = x[2].split(">")[0]
            if run and run[0] == nm and x[0] - run[2][0] < 1.0:
                run[2] = x
                continue
            if run:
                out.append(run[2])
            run = [nm, x, x]
            out.append(x)
            continue
        out.append(x)
    if run and run[2] is not run[1]:
        out.append(run[2])
    out.sort(key=lambda x: x[0])
    return out


def per_step(steps, cats):
    """[(pos, [(dt, cat, key)])] with dt = seconds after arriving at the step's spot"""
    res = []
    for pos, t0, evs in steps:
        res.append((pos, [(round(t - t0, 2), c, k) for t, c, k in collapse(evs) if c in cats]))
    return res


def first_times(evs):
    d = {}
    cnt = Counter()
    for dt, c, k in evs:
        cnt[(c, k)] += 1
        d.setdefault((c, k, cnt[(c, k)]), dt)
    return d


def diff(lp1s, ours, pairs, tol):
    rows = []
    for i, j in pairs:
        a = first_times(lp1s[i][1])
        b = first_times(ours[j][1])
        only_a = sorted([(v, k) for k, v in a.items() if k not in b])
        only_b = sorted([(v, k) for k, v in b.items() if k not in a])
        late = sorted([(a[k], b[k], k) for k in a if k in b and abs(a[k] - b[k]) > tol])
        rows.append((i, j, lp1s[i][0], only_a, only_b, late))
    return rows


def fk(k):
    c, key, n = k
    return "%s %s%s" % (c, key, " #%d" % n if n > 1 else "")


def grouped(items):
    """[(t, (cat, key, n))] -> 'cat key@t', repeats of a key folded into 'cat key x12 @t0..t1'"""
    by = {}
    order = []
    for v, k in items:
        kk = (k[0], k[1])
        if kk not in by:
            by[kk] = []
            order.append(kk)
        by[kk].append(v)
    out = []
    for kk in order:
        ts = by[kk]
        name = "%s %s" % kk if kk[1] != "" else kk[0]
        out.append("%s@%.1f" % (name, ts[0]) if len(ts) == 1 else "%s x%d @%.1f..%.1f" % (name, len(ts), ts[0], ts[-1]))
    return "; ".join(out)


def report(stage, lp1, ours, pairs, rows, tol, lp1_norm, ours_norm):
    L = ["# Audio cues LP1 vs ours: %s" % stage, ""]
    L.append("Cue lists from compare.py's event logs (LP1: lp1door hooks; ours: lp1_cuelog / lp1_voice door events). "
             "Times = seconds after arriving at the tour step's spot; tolerance %.1f s." % tol)
    L.append("")
    tot_a = Counter((c, k) for _, evs in lp1 for _, c, k in evs)
    tot_b = Counter((c, k) for _, evs in ours for _, c, k in evs)
    L.append("## Totals per cue (whole stage, LP1 / ours)")
    L.append("")
    L.append("| cue | LP1 | ours | |")
    L.append("|---|---|---|---|")
    for ck in sorted(set(tot_a) | set(tot_b), key=lambda x: (DIFF_CATS.index(x[0]) if x[0] in DIFF_CATS else 99, x[1])):
        if ck[0] == "music_level":
            continue
        a, b = tot_a.get(ck, 0), tot_b.get(ck, 0)
        L.append("| %s %s | %d | %d | %s |" % (ck[0], ck[1], a, b, "" if a == b else "**differs**"))
    L.append("")
    L.append("## Per tour step")
    L.append("")
    L.append("| step | at | LP1 only | ours only | both, time differs > %.1f s (LP1 / ours) |" % tol)
    L.append("|---|---|---|---|---|")
    for i, j, pos, oa, ob, late in rows:
        if not (oa or ob or late):
            continue
        at = "start" if pos is None else "%.0f %.0f %.0f" % tuple(pos)
        L.append("| %d | %s | %s | %s | %s |" % (
            i, at, grouped(oa) or "-", grouped(ob) or "-",
            "; ".join("%s %.1f / %.1f" % (fk(k), a, b) for a, b, k in late) or "-"))
    L.append("")
    for name, norm in (("LP1", lp1_norm), ("ours", ours_norm)):
        L.append("## %s cue list (seconds after the stage load)" % name)
        L.append("")
        t_load = T.cut(norm, stage)[0]
        for t, c, k, e in collapse([x for x in norm if x[1] not in ("tp", "load")]):
            if t >= t_load - 60:
                L.append("- %.2f %s %s" % (t - t_load, c, k))
        L.append("")
    return "\n".join(L)


def check(base, ours_ev, stage, tol=None):
    """ours' cue list (an ours.json's events) against a baseline from --baseline:
    {"paired", "steps", "diffs": [(MISSING|EXTRA|TIMING, step, cue, lp1 s, ours s)]}; base["ignore"] = cue keys
    ("cat key") that are known differences (listed apart in the notes)"""
    tol = base.get("tol", 0.5) if tol is None else tol
    cats = set(base["check_cats"])
    ign = set(base.get("ignore", []))
    tign = set(base.get("timing_ignore", []))   # cues whose time depends on something else (InterMission: Flow)
    on = stage_filter(norm_ours(ours_ev, stage), stage)
    _, osteps = steps_of(on, stage)
    ours = per_step(osteps, cats)
    lp1 = [(st["pos"], [tuple(x) for x in st["cues"] if x[1] in cats and "%s %s" % (x[1], x[2]) not in ign]) for st in base["steps"]]
    ours = [(p, [x for x in c if "%s %s" % (x[1], x[2]) not in ign]) for p, c in ours]
    pairs = T.pair_steps([(p, 0, []) for p, _ in lp1], [(p, 0, []) for p, _ in ours])
    diffs = []
    # a cue may land one step early / late on either side (step boundaries are teleports): match leftovers across
    # neighbouring steps by absolute order before calling them missing
    rows = diff(lp1, ours, pairs, tol)
    istep = base.get("ignore_steps", {})   # {"<LP1 step>": ["cat key", ...]}: known differences at one step only
    for i, j, pos, oa, ob, late in rows:
        here = set(istep.get(str(i), []))
        for v, k in oa:
            if "%s %s" % (k[0], k[1]) not in here:
                diffs.append(["MISSING", i, fk(k), v, None])
        for v, k in ob:
            if "%s %s" % (k[0], k[1]) not in here:
                diffs.append(["EXTRA", i, fk(k), None, v])
        for x, y, k in late:
            if "%s %s" % (k[0], k[1]) in tign or "%s %s" % (k[0], k[1]) in here:
                continue
            diffs.append(["TIMING", i, fk(k), x, y])
    miss = [d for d in diffs if d[0] == "MISSING"]
    extra = [d for d in diffs if d[0] == "EXTRA"]
    for m in list(miss):   # the same cue reported missing in one step and extra in the next / previous one
        for e in extra:
            if e[2] == m[2] and abs(e[1] - m[1]) <= 1:
                diffs.remove(m); diffs.remove(e); extra.remove(e)
                break
    # Sound6 2026-11-26: the same across a step boundary when the other side's copy isn't a diff of its own (it sits in
    # a step whose ignore_steps hides it, or the step pairing put it elsewhere): a cue extra in ours that LP1 has one
    # step before / after, or missing in ours that ours has one step before / after, moved with the teleport (the zone
    # fired just before / after it: s223 voice 8 at the end of step 34 vs LP1's step 35, s223 d22x01 at the end of step
    # 27 vs LP1's 28, s104 page 48/1 0.1 s into step 18 vs LP1's 4.05 s into 17, s111 click 1)
    base_keys = [{"%s %s" % (x[1], x[2]) for x in st["cues"]} for st in base["steps"]]
    jof = dict(pairs)
    ours_keys = [{"%s %s" % (x[1], x[2]) for x in c} for _, c in ours]

    def near_ours(i, key):
        js = {jof.get(i)} | {jof.get(i - 1), jof.get(i + 1)}
        js |= {j + d for j in list(js) if j is not None for d in (-1, 1)}
        return any(j is not None and 0 <= j < len(ours_keys) and key in ours_keys[j] for j in js)

    for d in list(diffs):
        key = d[2].split(" #")[0]
        if d[0] == "EXTRA" and any(0 <= s < len(base_keys) and key in base_keys[s] for s in (d[1] - 1, d[1] + 1)):
            diffs.remove(d)
        elif d[0] == "MISSING" and near_ours(d[1], key):
            diffs.remove(d)
    return {"paired": len(pairs), "steps": len(lp1), "diffs": [tuple(d) for d in diffs]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage")
    ap.add_argument("--dir")
    ap.add_argument("--lp1")
    ap.add_argument("--ours")
    ap.add_argument("--out")
    ap.add_argument("--tol", type=float, default=None, help="seconds (default 0.5; --check: the baseline's)")
    ap.add_argument("--baseline", help="write LP1's per-step cue list here")
    ap.add_argument("--check", help="baseline json to check ours against (no lp1.json needed)")
    a = ap.parse_args()
    d = a.dir or os.path.join(T.ROOT, "work", "scratch", "sound", "run1", a.stage)
    cats = set(DIFF_CATS + ["music_level", "menu", "row", "bank"])
    ours_ev = json.load(open(a.ours or os.path.join(d, "ours.json")))["events"]
    on = stage_filter(norm_ours(ours_ev, a.stage), a.stage)
    _, osteps = steps_of(on, a.stage)
    ours = per_step(osteps, cats)
    if a.check:
        res = check(json.load(open(a.check)), ours_ev, a.stage, a.tol)
        for kind, step, key, x, y in res["diffs"]:
            print("%-7s step %d: %s (LP1 %s / ours %s)" % (kind, step, key, x, y))
        print("%s: %d of %d step(s) paired, %d difference(s)" % (a.stage, res["paired"], res["steps"], len(res["diffs"])))
        sys.exit(1 if res["diffs"] else 0)
    if a.tol is None:
        a.tol = 0.5
    lp1_ev = json.load(open(a.lp1 or os.path.join(d, "lp1.json")))["events"]
    ln = stage_filter(norm_lp1(lp1_ev, a.stage), a.stage)
    _, lsteps = steps_of(ln, a.stage)
    lp1 = per_step(lsteps, cats)
    pairs = T.pair_steps(lsteps, osteps)
    rows = diff([(p, [x for x in c if x[1] in DIFF_CATS]) for p, c in lp1],
                [(p, [x for x in c if x[1] in DIFF_CATS]) for p, c in ours], pairs, a.tol)
    md = report(a.stage, lp1, ours, pairs, rows, a.tol, ln, on)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(md)
        print("wrote", a.out)
    else:
        print(md)
    if a.baseline:
        json.dump({"stage": a.stage, "tol": a.tol, "ignore": [], "timing_ignore": [],
                   "check_cats": ["music", "music_off", "music_call", "voice", "page", "click", "se", "amb"],
                   "steps": [{"pos": p, "cues": c} for p, c in lp1]}, open(a.baseline, "w"), indent=1)
        print("wrote", a.baseline)


if __name__ == "__main__":
    main()
