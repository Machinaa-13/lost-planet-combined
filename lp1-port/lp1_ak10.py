"""LP1's uAk10 (Green Eye) in s223 on LP2's engine: stage files + its brain data (Ak10, 2026-11-03).

python lp1_ak10.py [--out <game>\\nativePC\\lpc] [--dry] [--host uAk20]

uAk10 is an LP1-only class (LP2's exe has no uAk10 code; only cThinkNetPuppetAK10). The port (notes\\lp1-missions.md
"The real uAk10 (Ak10, 2026-11-03)"):
  * body   = an LP2 Akrid we host it in (default uAk20: model + motion list + collision of its own, not used in s223 or
             in the borrowed 1-08). Its model and motion list are redirected to LP1's uAk10 model / motions converted by
             lp1_ak10_model.py (lpc\\ak10\\ak10.mod / .lmt, own 85-bone skeleton, LP1 motion numbers = LP2 bank 0).
  * acts   = src\\lp1\\lp1_ak10.cpp patches the host class's act-mode slots 92..96 (LP1 uAk10 slots 59..63) for our three
             units and runs ports of LP1's uAk10 acts (0x00773B00 / 0x00781760 / 0x00783B40 ...) with LP1's motions.
  * brain  = LP1's cThinkEmAk10 script (cThinkScript bytecode, table 0x00C7C46C by register 0; s223 starts at 5),
             decoded here (same decoder as lp1_events.py) and run by the DLL; the host's own LP2 brain is paused.

Writes (new files only, under lpc\\):
  s223\\ak10\\ObjSet_ak10.osf          = the squad ObjSet (lpc\\s223\\squad\\ObjSet_squad.osf) + the 3 uAk10 records
  s223\\ak10\\ObjSet_ak10_nosquad.osf  = lp1_osf.py's ObjSet_lp1.osf + the 3 records (for [LP1Test] Squad=0)
  s223\\ak10\\lp1_units_ak10.arc       = the squad's unit archive + the host's autoArc (uAk20 resources)
  s223\\ak10\\lp1_units_ak10_nosquad.arc
  s223\\ak10\\ak10_s223.json           = records, scripts, tables, constants for src\\lp1\\lp1_ak10.cpp
  redirect_ak10_s223.txt / redirect_ak10_nosquad_s223.txt  (put in front of the stage's tables by the DLL, [LP1Test] Ak10=1)
Records (m00_s220.arc ObjSet, LP1): Ak #1 group 110 variant 2 (3048, 71, -55141); Ak #2 group 100 variant 1 and Ak #3
group 10 variant 0, both (13846, 71, -60605); think 0x1A031000. LP2 links a unit to its record by unit +0x1170 =
(kind << 16) | (id + 1000) (Ak kind 2), so the DLL finds them by id.
Resumable / idempotent (rewrites only what changed; backs up an existing file first). Never reads D:\\Steam.
"""
import argparse, json, os, shutil, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib            # noqa: E402
import lp1_osf          # noqa: E402
from lp1_osf import osf  # noqa: E402
import lp1_events as EV  # noqa: E402  (Script's cThinkScript decoder; read only)

GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
LPC = os.path.join(GAME2, "lpc")
AUTOARC = os.path.join(GAME2, "arcLp2Xml", "autoArc")
BACKUP = os.path.join(mtlib.WORK, "scratch", "ak10", "backup")
STAGE = "s223"
B = chr(92)

HOSTS = {  # LP2 host class -> its think, model / motion paths (cResMan loads them by these names)
    "uAk20": dict(think="cThinkEmAk20", cls_id=0x03200000, model=B.join(("model", "ak", "ak20", "ak20")),
                  motion=B.join(("motion", "ak", "ak20", "ak20"))),
}

# ---------------------------------------------------------------- LP1 cThinkEmAk10 data (LostPlanetDX10.exe)
SCRIPT_TABLE = 0x00C7C46C          # cThinkEmAk10 slot 44 (0x006E7C20): script = table[register 0]
SCRIPT_COUNT = 15
DAMAGE_SCRIPT = 0x00C7C1FC         # slot 42 (0x006E7C00)
S223_START = 5                     # ctor 0x006E7940: s223 -> FUN_006cf8a0(0, 5)
TABLES = {  # ctor 0x006E7940, s223: name -> (address, floats per entry, count, what)
    "root": (0x00C7D530, 4, 7, "+0x210C mRootTarget table: x y z radius (cond 6 / 0x19: unit inside entry n; cmd 5 sets +0x1CB0)"),
    "root2": (0x00C7D5A0, 4, 8, "+0x2110 second point table (cmd 3 -> unit +0x2B90)"),
    "box": (0x00C7D208, 5, 3, "+0x2114 player boxes: xmin zmin xmax zmax ymin (cond 0x14/0x15/0x17)"),
    "path13": (0x00CA6970, 4, 9, "act (0x13, 1) path of the shell it aims (uAk10 0x00776430)"),
    "path14": (0x00CA6A00, 4, 8, "act (0x14, 1) path"),
}
CMD_POS = {  # cThinkEmAk10 commands 0xA / 0xB / 0xC (0x006E8260 / 82D0 / 8340): unit x [z] and rotation (0,0,0,1)
    "A": [0x00B67A7C, None], "B": [0x00B67A7C, 0x00B67A80], "C": [0x00B67A88, 0x00B67A84],
}
CONSTS = {  # floats the acts use (uAk10 code), by address
    "blend20": 0x00C5CF24, "blend30": 0x00C5D064, "blend15": 0x00C5D158, "blend25": 0x00B5C6BC, "blend_turn": 0x00C5CF14,
    "attack_delay": 0x00C5CED0, "act17_hold": 0x00C5CED4, "act4_switch_frame": 0x00B75F88, "act18_free_frame": 0x00B74F1C,
    "path_speed_near": 0x00C5CDD8, "path_speed_far": 0x00C5CDD0, "path_near": 0x00C5D110, "path_far": 0x00B4F52C,
    "path_k1": 0x00B7C354, "path_k2": 0x00B7C350, "path_lift": 0x00C5CE1C,
}


def f32(pe, a):
    return struct.unpack("<f", pe.raw(a, 4))[0]


def decode_scripts(pe):
    roots = {"dmg": DAMAGE_SCRIPT}
    for i in range(SCRIPT_COUNT):
        v = pe.u32(SCRIPT_TABLE + 4 * i)
        if 0x00C00000 <= v < 0x00D00000:
            roots[str(i)] = v
    funcs, todo = {}, list(roots.values())
    while todo:
        a = todo.pop()
        if EV.h(a) in funcs:
            continue
        ins = EV.decode_npc_func(pe, a)
        funcs[EV.h(a)] = [{"a": EV.h(x["addr"]), "op": x["op"], "args": x["args"], "end": x["end"]} for x in ins]
        todo += [x["args"][0] for x in ins if x["op"] == 0xD]
    return {"table": {k: EV.h(v) for k, v in roots.items()}, "start_s223": S223_START, "funcs": funcs}


def listing(scripts):
    out = []
    for k, a in sorted(scripts["table"].items(), key=lambda kv: (len(kv[0]), kv[0])):
        out.append("== script %s %s" % (k, a))
    for f, ins in sorted(scripts["funcs"].items()):
        out.append("== %s" % f)
        d = 0
        for x in ins:
            if x["op"] in (3, 4, 7, 0x11, 0x1A, 0x24, 0x1B, 0x1C) and d > 0:
                d -= 1
            out.append("%s %s%s %s" % (x["a"], "  " * d, EV.NPC_NAME[x["op"]], " ".join("%X" % v for v in x["args"])))
            if x["op"] in (1, 2, 3, 5, 6, 0x10, 0x19, 0x1B, 0x1C, 0x23):
                d += 1
    return "\n".join(out)


def lp1_records():
    a = mtlib.Arc(os.path.join(lp1_osf.SRC1, "m00_s220.arc"))
    for e in a.entries:
        if e.type == mtlib.lp1_type_id("rObjSet"):
            return [r for r in lp1_osf.read_lp1_osf(e.data)["Ak"] if (r["cls"] >> 16) == 0x0310]
    return []


def brain_data(pe):
    recs = [dict(id=r["id"], group=r["group"], variant=r["variant"], think=EV.h(r["think"]),
                 pos=[round(v, 3) for v in r["pos"]], angle=[round(v, 3) for v in r["angle"]]) for r in lp1_records()]
    tables = {}
    for k, (a, n, cnt, what) in TABLES.items():
        tables[k] = dict(addr=EV.h(a), what=what,
                         rows=[[round(f32(pe, a + 4 * (n * i + j)), 3) for j in range(n)] for i in range(cnt)])
    cmdpos = {k: [round(f32(pe, x), 3) if x else None for x in v] for k, v in CMD_POS.items()}
    consts = {k: round(f32(pe, a), 4) for k, a in CONSTS.items()}
    return dict(records=recs, tables=tables, cmd_pos=cmdpos, consts=consts)


def make_records(template, host):
    rows = []
    for r in lp1_records():
        j = json.loads(json.dumps(template))
        j["group"] = r["group"]
        j["controlStatus"] = r["controlStatus"]
        j["control"] = {"enable": 1, "ctrl": "uCtrlEnemy", "think": HOSTS[host]["think"], "boss": r["boss"]}
        j["unit"] = {"enable": 1, "class": host, "kind": 0}
        j["position"] = [float(v) for v in r["pos"]]
        j["angle"] = [float(v) for v in r["angle"]]
        j["userData"] = [0] * 16
        j["id"] = r["id"]
        rows.append(j)
    return rows


def backup_write(path, data, dry):
    if os.path.exists(path):
        if open(path, "rb").read() == data:
            return "same"
        if not dry:
            os.makedirs(BACKUP, exist_ok=True)
            shutil.copyfile(path, os.path.join(BACKUP, os.path.basename(path) + ".bak"))
    if dry:
        return "would write"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    return "written"


def build_objset(base_osf, host):
    j = osf.to_json(open(base_osf, "rb").read())
    ak = j["sets"]["Ak"]
    if not ak:
        raise ValueError("%s: no Ak record to use as a template" % base_osf)
    ids = {r["id"] for r in ak}
    new = make_records(ak[0], host)
    clash = [r["id"] for r in new if r["id"] in ids]
    if clash:
        raise ValueError("record id clash %s in %s" % (clash, base_osf))
    for i, r in enumerate(new):
        r["#"] = len(ak) + i
    j["sets"]["Ak"] = ak + new
    data = osf.from_json(j)
    assert osf.from_json(osf.to_json(data)) == data
    return data, len(ak)


def build_arc(base_arc, host):
    a = mtlib.Arc(base_arc)
    seen = {(e.name.lower(), e.type) for e in a.entries}
    h = mtlib.Arc(os.path.join(AUTOARC, host + ".arc"))
    n = 0
    for e in h.entries:
        if (e.name.lower(), e.type) not in seen:
            a.add(e.name, e.type, e.data, e.flags)
            seen.add((e.name.lower(), e.type))
            n += 1
    tmp = os.path.join(mtlib.WORK, "scratch", "ak10", "units.tmp")
    a.version = 8
    a.save(tmp)
    data = open(tmp, "rb").read()
    os.remove(tmp)
    return data, n


def redirect_table(objset_rel, arc_rel, host, tex):
    hp = HOSTS[host]
    lines = ["# LP1 uAk10 (Ak10, lp1_ak10.py): loaded IN FRONT of the s223 tables only with [LP1Test] Ak10=1",
             "# (src\\lp1\\lp1_ak10.cpp). ObjSet / unit archive = the squad's (or lp1_osf.py's) + the 3 uAk10 records hosted",
             "# in %s; the host's model and motion list become LP1's uAk10 (lp1_ak10_model.py)." % host,
             "rObjSet\tlpc\\%s\\ObjSet_lp1\t%s" % (STAGE, objset_rel),
             "rArchive\tlpc\\%s\\lp1_units\t%s" % (STAGE, arc_rel),
             "rModel\t%s\tlpc\\ak10\\ak10" % hp["model"],
             "rMotionList\t%s\tlpc\\ak10\\ak10" % hp["motion"]]
    lines += ["rTexture\t%s\t%s" % (t, t) for t in tex]
    return ("\n".join(lines) + "\n").encode()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--host", default="uAk20", choices=sorted(HOSTS))
    ap.add_argument("--list", action="store_true", help="print the decoded scripts")
    a = ap.parse_args()
    if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
        print("work\\STOP present: not starting")
        return
    pe = mtlib.PE(mtlib.LP1_EXE)
    scripts = decode_scripts(pe)
    if a.list:
        print(listing(scripts))
    model_json = os.path.join(a.out, "ak10", "ak10_model.json")
    if not os.path.exists(os.path.join(a.out, "ak10", "ak10.mod")):
        raise SystemExit("run lp1_ak10_model.py build first (lpc\\ak10\\ak10.mod missing)")
    tex = json.load(open(model_json))["textures"] if os.path.exists(model_json) else []
    brain = brain_data(pe)
    brain.update(generated_by="work\\lp1-port\\lp1_ak10.py (Ak10, 2026-11-03)", source="LostPlanetDX10.exe + m00_s220.arc (LP1, read only)",
                 host=a.host, host_class_id="0x%08X" % HOSTS[a.host]["cls_id"], scripts=scripts,
                 note="LP1 addresses. Script ACT/ACTW arg = act << 8 | mode (LP1 0x00702340: unit +0xB96 mode, +0xB97 act).")
    sd = os.path.join(a.out, STAGE, "ak10")
    res = {}
    res["json"] = backup_write(os.path.join(sd, "ak10_s223.json"), json.dumps(brain, indent=1).encode(), a.dry)
    variants = [("", os.path.join(a.out, STAGE, "squad", "ObjSet_squad.osf"), os.path.join(a.out, STAGE, "squad", "lp1_units_squad.arc")),
                ("_nosquad", os.path.join(a.out, STAGE, "ObjSet_lp1.osf"), os.path.join(a.out, STAGE, "lp1_units.arc"))]
    for suf, base_osf, base_arc in variants:
        if not os.path.exists(base_osf) or not os.path.exists(base_arc):
            print("skip variant %r: %s or %s missing" % (suf, base_osf, base_arc))
            continue
        data, nak = build_objset(base_osf, a.host)
        res["ObjSet_ak10%s" % suf] = backup_write(os.path.join(sd, "ObjSet_ak10%s.osf" % suf), data, a.dry) + " (Ak %d + 3)" % nak
        arc, n = build_arc(base_arc, a.host)
        res["lp1_units_ak10%s" % suf] = backup_write(os.path.join(sd, "lp1_units_ak10%s.arc" % suf), arc, a.dry) + " (+%d host entries)" % n
        tab = redirect_table("lpc\\%s\\ak10\\ObjSet_ak10%s" % (STAGE, suf), "lpc\\%s\\ak10\\lp1_units_ak10%s" % (STAGE, suf), a.host, tex)
        res["redirect%s" % suf] = backup_write(os.path.join(a.out, "redirect_ak10%s_%s.txt" % (suf, STAGE)), tab, a.dry)
    print(json.dumps(res, indent=1))
    print("records:", [(r["id"], r["group"], r["variant"], r["pos"]) for r in brain["records"]])
    print("scripts:", len(scripts["funcs"]), "functions,", sum(len(v) for v in scripts["funcs"].values()), "instructions")


if __name__ == "__main__":
    main()
