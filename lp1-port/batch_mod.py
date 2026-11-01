"""Batch the visible side + environment for every LP1 stage in campaign order (track B, job 06). Python 3 stdlib.

python batch_mod.py [--stages s223,s104,...] [--redo] [--list-only]

For each stage (LP1 campaign order from work\\structure\\lp1\\mission_tables.csv = the flow table at LostPlanetDX10.exe
0x00B57D58): stage_mod.py (scenery, lightmaps, Scr scheduler) and env_mod.py (fog, lights, weather), both borrowing
aArea_1_08. Then refreshes env_mod for stages whose walk table (Permafrost's build_stage.py) has appeared since, and
rewrites game\\LP2\\nativePC\\lpc\\stages.txt (the dev overlay's stage list: only stages with a full table).

Resumable: progress in work\\scratch\\lp1port-B\\batch_progress.json (a stage is redone only with --redo or when its
LP1 archive is newer); stops cleanly between stages when work\\STOP exists. Per-stage time is logged for the pace log.
"""
import argparse, csv, json, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib

PY = sys.executable
LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
PROGRESS = os.path.join(mtlib.WORK, "scratch", "lp1port-B", "batch_progress.json")

# Short place names, only where the stage's own data says what it is (model / texture names are Japanese romaji:
# souko = warehouse, uwamono = buildings, kouzyou = factory, umarubil = buried building, gareki = rubble,
# toride = fort, yogan = lava, tobira = door; plus what Chris saw in game for s211 / s112 / s113). Stages without
# such evidence get no place name rather than a guess.
PLACES = {
    "s223": "Metal facility", "s104": "Warehouse district", "s102": "Snow-buried city", "s105": "City and railway",
    "s106": "City rubble", "s121": "Rocky approach", "s124": "Fortress", "s211": "Snowfield", "s112": "Ice caves",
    "s113": "Caves", "s221": "Dome gate", "s222": "Dome interior", "s224": "Dome depths", "s401": "Lava fields",
    "s402": "Lava slopes", "s413": "Lava canyon", "s411": "Mecha facility", "s412": "Boss arena",
    "s501": "Lava facility", "s502": "Lava facility core", "s603": "Facility gate",
}

# Official LP1 mission titles: the "Mission Objectives" PDA screen in LP1's English message data
# (nativePC\message\mes_usa\msg_eng_00.msg, MSG1, from offset 0x60E2: objective text, title, hint per mission).
# The 12 titles follow in this order; mapped to the flow table's Mission01..11 by content (fortress = s124 'toride'
# in Mission02, tunnel = s112/s113 caves in Mission05, lava = Mission08/09, elevator = Mission10/11). The 12th title
# comes last in the file and is assigned to Mission00 (s223, a metal facility); that one is not confirmed.
MISSION_TITLES = {
    1: "Akrid Hive", 2: "Pirate Fortress", 3: "On the Snow Plains", 4: "Mountain Peak", 5: "End of the Road",
    6: "Inside the Dome", 7: "Behind the Fortress", 8: "Volcano Dome Approach", 9: "Canyon Depths",
    10: "Elevator Prep Facility", 11: "Orbital Elevator", 0: "NEVEC Research Facility (?)",
}


def campaign_order():
    """[(stage, mission label, part)] in LP1 campaign order."""
    rows = list(csv.DictReader(open(os.path.join(mtlib.WORK, "structure", "lp1", "mission_tables.csv"), encoding="utf-8")))
    order = [r["name"] for r in rows if r["table"] == "campaign" and r["name"].startswith("Mission")]
    out = []
    for mis in order:
        stages = [r for r in rows if r["table"] == "stages:" + mis]
        stages.sort(key=lambda r: int(r["index"]))
        for k, r in enumerate(stages):
            num = mis[len("Mission"):]                  # "05", "06_0", "06_1"
            base, _, half = num.partition("_")
            label = "Mission %d%s" % (int(base), (" " + "AB"[int(half)]) if half else "")
            out.append(("s" + r["name"][len("Stage"):].lower(), label, k + 1))
    return out


def full_table(stage):
    return "redirect_env_full.txt" if stage == "s112" else "redirect_env_full_%s.txt" % stage


def stage_tables(st):
    """The table column of a stage's stages.txt line: the full table, plus Echo's LP1 sound table
    (lpc\\redirect_sound_<stage>.txt, LP1 music) when it exists, separated by ';' (job 06)."""
    tabs = ["lpc\\" + full_table(st)]
    snd = "redirect_sound_%s.txt" % st
    if os.path.exists(os.path.join(LPC, snd)):
        tabs.append("lpc\\" + snd)
    return ";".join(tabs)


def write_stage_list():
    lines = ["LP2 - Prologue (no LP1 content)\t\tLP2's own prologue, no redirects"]
    seen = set()
    for st, mis, part in campaign_order():
        if st in seen:
            continue
        seen.add(st)
        if os.path.exists(os.path.join(LPC, full_table(st))):
            mnum = int(mis.split()[1])
            title = MISSION_TITLES.get(mnum)
            label = "LP1 - %s%s - part %d%s (%s)" % (mis, ": " + title if title else "", part,
                                                      " - " + PLACES[st] if st in PLACES else "", st)
            lines.append("%s\t%s\tLP1 %s on LP2's aArea_1_08: walk + scenery + environment" % (label, stage_tables(st), st))
    extra = sorted(os.path.basename(p)[:-4] for p in __import__("glob").glob(os.path.join(SRC1, "s[0-9]*.arc")))
    for st in extra:
        if st not in seen and os.path.exists(os.path.join(LPC, full_table(st))):
            lines.append("LP1 - extra - %s (%s)\t%s\tnot in the campaign flow table" % (PLACES.get(st, "stage"), st, stage_tables(st)))
    tmp = os.path.join(LPC, "stages.txt.tmp")
    with open(tmp, "wb") as f:
        f.write(("\r\n".join(lines) + "\r\n").encode("utf-8"))
    os.replace(tmp, os.path.join(LPC, "stages.txt"))
    return len(lines) - 1


def run(args):
    t = time.time()
    p = subprocess.run([PY] + args, cwd=HERE, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr, round(time.time() - t, 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stages", default="")
    ap.add_argument("--redo", action="store_true")
    ap.add_argument("--list-only", action="store_true")
    ap.add_argument("--area", default="aArea_1_08")
    a = ap.parse_args()
    prog = json.load(open(PROGRESS)) if os.path.exists(PROGRESS) else {}
    want = [s for s, _, _ in campaign_order()]
    want = list(dict.fromkeys(want))
    if a.stages:
        want = [s for s in a.stages.split(",") if s]
    if not a.list_only:
        for st in want:
            if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
                print("work\\STOP present: stopping before", st)
                break
            arc = os.path.join(SRC1, st + ".arc")
            done = prog.get(st, {})
            if done.get("ok") and not a.redo and done.get("arc_mtime", 0) >= os.path.getmtime(arc):
                # still refresh env_mod if a walk table appeared since
                if not os.path.exists(os.path.join(LPC, full_table(st))):
                    rc, out, sec = run(["env_mod.py", "--stage", st, "--area", a.area])
                    if os.path.exists(os.path.join(LPC, full_table(st))):
                        print(st, "full table built (walk table appeared)", sec, "s")
                continue
            rec = dict(arc_mtime=os.path.getmtime(arc), started=time.strftime("%H:%M:%S"))
            rc1, out1, s1 = run(["stage_mod.py", "--stage", st, "--area", a.area])
            rc2, out2, s2 = (1, "skipped", 0) if rc1 else run(["env_mod.py", "--stage", st, "--area", a.area])
            rec.update(ok=rc1 == 0 and rc2 == 0, stage_seconds=s1, env_seconds=s2,
                       stage_log=[l for l in out1.splitlines() if l.startswith(("model", "textures", "scheduler", "redirects", "Traceback")) or "Error" in l][:40],
                       env_log=[l for l in out2.splitlines() if not l.startswith("{")][-14:],
                       full_table=os.path.exists(os.path.join(LPC, full_table(st))))
            prog[st] = rec
            json.dump(prog, open(PROGRESS, "w"), indent=1)
            print("%s %s stage %.0fs env %.0fs full=%s" % (st, "ok" if rec["ok"] else "FAILED", s1, s2, rec["full_table"]))
            if not rec["ok"]:
                print("\n".join((out1 + out2).splitlines()[-15:]))
    n = write_stage_list()
    print("stages.txt:", n, "LP1 stages listed")


if __name__ == "__main__":
    main()
