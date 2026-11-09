"""LP1 friendly NPCs (Wayne's squad, uCtrlNpc humans) for LP1 stages in LP2 (Squad1, 2026-11-02).

python lp1_squad.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--no-leader] [--team 0|1]

Default stages: every stage whose LP1 ObjSet has uCtrlNpc humans (only s223: 12 uHm41 + the leader uHm04).
lp1_osf.py skips these records (LP2 has no think 0x19014100, and without a brain they crash LP2 at spawn in
uTeamAI::vfunc_15). This tool writes a SEPARATE set of files that only the DLL's squad switch loads
([LP1Test] Squad=1, src\\lp1\\lp1_squad.cpp, which also gives them a brain); the normal stage files stay as they are:

  lpc\\<stage>\\squad\\ObjSet_squad.osf      = lp1_osf.py's ObjSet_lp1.osf for the stage + the squad records
  lpc\\<stage>\\squad\\lp1_units_squad.arc   = lp1_osf.py's lp1_units.arc + LP2's uHm41 resources
  lpc\\<stage>\\squad\\squad.json            = one row per squad member (record index, id, group, LP1 member no ...)
  lpc\\redirect_squad_<stage>.txt           = the two redirects (put in front of the stage's tables by the DLL)

It runs lp1_osf.convert_stage() itself (into a scratch folder) with two changes, so everything else about the stage is
byte-for-byte what lp1_osf.py makes today: uCtrlNpc humans that aren't pilot templates are kept, and (default) the
leader uHm04, which LP2 has no resources for, is drawn as a uHm41. The squad records then get:
  control: enabled, ctrl uCtrlNpc, think 0x19014100 kept (LP2's uControl::vfunc_14 builds the think id from the
           controller kind and the unit class anyway: uCtrlNpc + uHm41 = 0x19014100; the DLL hooks the think factory)
  userData[6] = 0   LP1's squad member no. (1..6); in LP2 unit +0xBA0 (= userData[6]) puts units into a uTeamAI team,
                    which is what crashed. Kept in squad.json as `member` (event scripts address members by it).
  userData[12] = 1  (--team 1, default) LP2's Hm spawner copies a non-zero userData[12] into unit +0xCE2/+0xCE3, the
                    side-team bytes the target searches compare: 1 = the players' team (same as you and the partners).
Resumable and idempotent; stops between stages on work\\STOP. Self-check: the OSF round-trips through tools\\osf.
"""
import argparse, json, os, shutil, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib
import lp1_osf
from lp1_osf import osf

SCRATCH = os.path.join(mtlib.WORK, "scratch", "squad1", "convert")
NPC_THINK = 0x19014100            # LP1 cThink id of uHm41 (category 0x19 = LP1 NPC brains); not in LP2
LEADER_REMAP = {"uHm04": "uHm41"}  # LP1 uHm04 (the leader, "Follow me.") has no LP2 resources
VS_REMAP = {"0x02080000": "uVs04"}  # uVs08, LP1-only squad VS (no LP2 class): LP2's uVs04, the squad's other VS (look: a stand-in)
# Props2 2026-11-08 (audit #8): LP2 still has LP1's leader class uHm04 (0x00C20C50: same code as uHm41, model
# model\hm\hm44\hm44, which LP2 doesn't ship). With LP1_LEADER the leader (and the uVs08 pilot template) stay uHm04
# and the squad table redirects that model to Kin's converted LP1 hm44 (lp1_char.py: lpc\char\hm44\hm44_full).
# uVs08 is LP1 vs00's variant (vs08 has vs00's skeleton: bones 0..9, 14..19, 25, 73 ... with the same parents), so its
# stand-in is LP2's uVs00 (vs25\vs00, the same bone IDs; LP2 brain cThinkEmVs00 0x1A020000), not uVs04.
LP1_LEADER = True
VS_REMAP_LP1 = {"0x02080000": "uVs00"}
LEADER_MODEL = ("model\\hm\\hm44\\hm44", "lpc\\char\\hm44\\hm44_full")
SQUAD_CLASSES = ("uHm41", "uHm04")


def leader_redirects(out_root):
    """Props2 2026-11-08: the redirect lines for uHm04's model (+ its textures, so they load from lpc\\char)."""
    p = os.path.join(os.path.dirname(out_root), LEADER_MODEL[1] + ".mod")
    if not os.path.exists(p):
        return ""
    d = open(p, "rb").read()
    n, off = struct.unpack_from("<I", d, 0x1C)[0], struct.unpack_from("<I", d, 0x2C)[0]
    tex = sorted({d[off + 64 * i:off + 64 * i + 64].split(b"\0")[0].decode() for i in range(n)})
    return ("# Props2 2026-11-08: LP1's leader uHm04 (LP2's own class) drawn with LP1's hm44 (Kin's lp1_char.py)\n"
            "rModel\t%s\t%s\n" % LEADER_MODEL + "".join("rTexture\t%s\t%s\n" % (t, t) for t in tex))


def npc_stages():
    """Stages whose LP1 ObjSet (their pack) has uCtrlNpc humans that lp1_osf.py skips."""
    out = []
    for s, _ in lp1_osf.qa_inventory.stage_list():
        packs = lp1_osf.qa_inventory.pack_names(s)
        found = False
        for p in packs[:1]:
            for e in mtlib.Arc(os.path.join(lp1_osf.SRC1, p + ".arc")).entries:
                if e.type == mtlib.lp1_type_id("rObjSet"):
                    d = lp1_osf.read_lp1_osf(e.data)
                    found = found or any(lp1_osf.npc_without_think(r) and not lp1_osf.is_template(r) for r in d["Hm"])
        if found:
            out.append(s)
    return out


def lp1_members(stage):
    """LP1 Hm records of the stage's pack keyed by (class name after remap, record id): the LP1 member number etc."""
    pack = lp1_osf.qa_inventory.pack_names(stage)[0]
    for e in mtlib.Arc(os.path.join(lp1_osf.SRC1, pack + ".arc")).entries:
        if e.type == mtlib.lp1_type_id("rObjSet"):
            d = lp1_osf.read_lp1_osf(e.data)
            return {r["id"]: r for r in d["Hm"] if lp1_osf.npc_without_think(r) and not lp1_osf.is_template(r)}
    return {}


def lp1_vs_records(stage):
    """LP1 Vs records of the stage's pack by id whose rider is a squad pilot (uCtrlNpc template)."""
    pack = lp1_osf.qa_inventory.pack_names(stage)[0]
    for e in mtlib.Arc(os.path.join(lp1_osf.SRC1, pack + ".arc")).entries:
        if e.type == mtlib.lp1_type_id("rObjSet"):
            d = lp1_osf.read_lp1_osf(e.data)
            return {r["id"]: r for r in d["Vs"] if 0 <= r["riderParam"] < len(d["Hm"]) and lp1_osf.npc_without_think(d["Hm"][r["riderParam"]])}
    return {}


def convert(stage, out_root, dry=False, leader=True, team=1, vs=True):
    lp1 = lp1_members(stage)
    if not lp1:
        print("%s: no LP1 squad records" % stage)
        return None
    orig_npc = lp1_osf.npc_without_think
    orig_remap = dict(lp1_osf.REMAP)
    tmp = os.path.join(SCRATCH, stage)
    try:
        # keep the squad; their pilot templates come along as the riders of the squad's VS (lp1_osf keeps a template
        # only when a kept VS points at it, so nothing else changes)
        lp1_osf.npc_without_think = lambda r: False
        if leader and not LP1_LEADER:   # Props2 2026-11-08: LP1_LEADER keeps uHm04
            lp1_osf.REMAP.update(LEADER_REMAP)
        if leader and LP1_LEADER:
            lp1_osf.lp2_availability().setdefault("uhm04", ("global", None))   # Props2: its model comes via the squad table
        if vs:
            lp1_osf.REMAP.update(VS_REMAP_LP1 if LP1_LEADER else VS_REMAP)   # Props2 2026-11-08: uVs08 -> uVs00
        lp1_osf.LIFT_MODE = getattr(lp1_osf, "LIFT_MODE", "interactive")
        lp1_osf.DIG_PILES = getattr(lp1_osf, "DIG_PILES", "on")
        lp1_osf.OSF_ONLY = False
        os.makedirs(tmp, exist_ok=True)
        rep, data = lp1_osf.convert_stage(stage, tmp, dry=dry)
    finally:
        lp1_osf.npc_without_think = orig_npc
        lp1_osf.REMAP.clear()
        lp1_osf.REMAP.update(orig_remap)
    j = osf.to_json(data)
    npc_ctrl = osf.id_to_json(osf.id_from_json("uCtrlNpc"))
    rows = []
    for i, r in enumerate(j["sets"]["Hm"]):
        src = lp1.get(r["id"])
        if src is None or str(r["unit"]["class"]) not in SQUAD_CLASSES or r["position"] == [0.0, 0.0, 0.0]:   # Props2 2026-11-08: + uHm04
            continue
        member = src["userData"][6]
        r["control"]["enable"] = 1
        r["control"]["ctrl"] = npc_ctrl
        r["control"]["think"] = osf.id_to_json(NPC_THINK)
        ud = list(r["userData"])
        ud[6] = 0
        ud[12] = team
        r["userData"] = ud
        rows.append(dict(index=i, id=r["id"], group=r["group"], member=member,
                         lp1_class=lp1_osf.name_of(src["cls"]), variant=r["unit"]["kind"],
                         leader=lp1_osf.name_of(src["cls"]) != "uHm41",
                         pos=[round(float(v), 1) for v in r["position"][:3]], angle=round(float(r["angle"][1]), 1),
                         arms=[str(r[a]["class"]) for a in ("rightArm", "leftArm", "reserve") if r[a]["enable"]]))
    # the squad's VS (LP1 controlStatus 2 + a squad pilot): uCtrlNpc like the squad, LP2's enemy VS brain via the DLL
    vs_rows = []
    lp1_vs = lp1_vs_records(stage)
    for i, r in enumerate(j["sets"]["Vs"]):
        rp = r.get("riderParam", -1)
        if not (0 <= rp < len(j["sets"]["Hm"])):
            continue
        pilot = j["sets"]["Hm"][rp]
        src = lp1_vs.get(r["id"])
        if not vs or src is None or str(pilot["unit"]["class"]) not in SQUAD_CLASSES:   # Props2 2026-11-08: + uHm04
            continue
        r["control"]["enable"] = 1
        r["control"]["ctrl"] = npc_ctrl
        ud = list(r["userData"]); ud[6] = 0; ud[12] = team; r["userData"] = ud
        pilot["control"]["enable"] = 1
        pilot["control"]["ctrl"] = npc_ctrl
        pud = list(pilot["userData"]); pmember = pud[6]; pud[6] = 0; pud[12] = team; pilot["userData"] = pud
        vs_rows.append(dict(index=i, id=r["id"], group=r["group"], cls=str(r["unit"]["class"]),
                            lp1_class=lp1_osf.name_of(src["cls"]), pilot_index=rp, pilot_id=pilot["id"], member=pmember,
                            pos=[round(float(v), 1) for v in r["position"][:3]], angle=round(float(r["angle"][1]), 1)))
    out = osf.from_json(j)
    assert osf.from_json(osf.to_json(out)) == out    # round trip
    print("%s: %d squad members %s, groups %s; VS %s" % (stage, len(rows), [x["lp1_class"] + "#%d" % x["id"] for x in rows],
                                                  sorted({x["group"] for x in rows}),
                                                  ["%s(%s)#%d pilot #%d" % (v["cls"], v["lp1_class"], v["id"], v["pilot_id"]) for v in vs_rows]))
    if dry:
        return rows
    d = os.path.join(out_root, stage, "squad")
    os.makedirs(d, exist_ok=True)
    lp1_osf.qa_write(os.path.join(d, "ObjSet_squad.osf"), out)
    arc_src = os.path.join(tmp, stage, "lp1_units.arc")
    shutil.copyfile(arc_src, os.path.join(d, "lp1_units_squad.arc.tmp"))
    os.replace(os.path.join(d, "lp1_units_squad.arc.tmp"), os.path.join(d, "lp1_units_squad.arc"))
    meta = dict(generated_by="work\\lp1-port\\lp1_squad.py (Squad1)", stage=stage, think=hex(NPC_THINK), team=team,
                leader_remap=LEADER_REMAP if leader else {}, vs_remap=VS_REMAP if vs else {}, members=rows, vs=vs_rows,
                classes=rep.get("classes"), skipped=rep.get("skipped"),
                note="record index = position in the OSF's Hm list; LP2 links a unit to its record by unit +0x1170 "
                     "= (kind << 16) | (id + 1000) (kind 0 = Hm); group = unit +0x1160")
    lp1_osf.qa_write(os.path.join(d, "squad.json"), json.dumps(meta, indent=1).encode())
    tab = ("# LP1 squad (Squad1, lp1_squad.py): loaded IN FRONT of the stage's tables only when [LP1Test] Squad=1\n"
           "# (src\\lp1\\lp1_squad.cpp). Same ObjSet and unit archive as lp1_osf.py's, plus Wayne's squad.\n"
           "rObjSet\tlpc\\%s\\ObjSet_lp1\tlpc\\%s\\squad\\ObjSet_squad\n"
           "rArchive\tlpc\\%s\\lp1_units\tlpc\\%s\\squad\\lp1_units_squad\n") % (stage, stage, stage, stage)
    if leader and LP1_LEADER:
        tab += leader_redirects(out_root)   # Props2 2026-11-08
    lp1_osf.qa_write(os.path.join(out_root, "redirect_squad_%s.txt" % stage), tab.encode())
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=lp1_osf.GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--no-leader", action="store_true", help="leave out LP1's leader uHm04 (no LP2 resources)")
    ap.add_argument("--no-vs", action="store_true", help="leave the squad's VS empty (no squad pilots)")
    ap.add_argument("--team", type=int, default=1, help="userData[12] for the squad (1 = the players' team, 0 = LP2 default)")
    a = ap.parse_args()
    stages = a.stages or npc_stages()
    for s in stages:
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("STOP file found; stopping before", s)
            break
        convert(s, a.out, a.dry, not a.no_leader, a.team, not a.no_vs)


if __name__ == "__main__":
    main()
