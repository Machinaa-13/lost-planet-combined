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
                  motion=B.join(("motion", "ak", "ak20", "ak20")), collision=B.join(("collision", "ak", "ak20", "ak20"))),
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
SHELL_DATA = (0x00CA4188, 0x00CA4288, 0x00CA4248, 0x00CA42C8)   # stomp, lunge, fixed-point lines (0x15 / 0x16) x2
ATTACK_ENTRIES, ATTACK_ENTRY_COUNT = 0x00CA1E90, 11   # uAk10 parameter block +0x1128: attack entries 0..10 (Crumble2)
FOOT_SHAPES = tuple(range(0x27, 0x30)) + (0x3E,)       # hit shapes footEffects arms (0x00779060) (Crumble2)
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
    # LP1 attack data blocks the acts hand to the shell ctor 0x00915BA0 (0x40 bytes each; the DLL widens them to LP2's
    # layout) and the fixed s223 points of acts 0x15 / 0x16 (0x00780550)
    shells = {"%08X" % a: pe.raw(a, 0x40).hex() for a in SHELL_DATA}
    points = {"%08X" % a: round(f32(pe, a), 3) for a in range(0x00B7C4B0, 0x00B7C510, 4)}
    consts = {k: round(f32(pe, a), 4) for k, a in CONSTS.items()}
    # Crumble2 2026-11-26: what the Green Eye does to the NEVEC structures. uAk10::footEffects (0x007813C0) arms hit
    # shapes 0x27..0x2F / 0x3E during each motion's attack window (event group 0 bit 2; the kind = the group's u16 id 2)
    # with entries of the parameter block uAk10 +0x1128 (0x28 bytes each, LP1 0x00CA1E90); only entries whose target word
    # (+0x20) has bit 31 damage a uOm8604. The shapes come from LP1's HIT list (collision\ak\ak10\ak10, 52 bytes each).
    entries = pe.raw(ATTACK_ENTRIES, 0x28 * ATTACK_ENTRY_COUNT).hex()
    hit, _ = lp1_collision()
    foot = []
    if hit:
        n = struct.unpack_from("<I", hit, 8)[0]
        foot = [{"index": i, "hex": hit[12 + 52 * i:12 + 52 * (i + 1)].hex()} for i in FOOT_SHAPES if i < n]
    return dict(records=recs, tables=tables, cmd_pos=cmdpos, consts=consts, shell_data=shells, points=points,
                attack_entries={"addr": "%08X" % ATTACK_ENTRIES, "count": ATTACK_ENTRY_COUNT, "hex": entries}, foot_shapes=foot)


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


# ---------------------------------------------------------------- collision: LP1 HIT / OBJA v0x20060531 -> LP2 v0x20080625
# Rule read off Capcom's own LP1 -> LP2 conversion of ak09 (LP1 m00_s220.arc collision\ak\ak09 vs LP2 uAk09.arc):
#  HIT  entry 13 words -> 21: w0 (kind byte; the rest is fill), w1 bytes (k, j0, j1, 0) -> (k, 0, j0, j1),
#       w2..w4 as is + 2 zero words, radius (LP1 w5 -> w7), the two points (LP1 w6..w11 -> w8..w13), 6 zero words,
#       -1 (LP1 w12 -> w20); after the entries one byte 0 + 3 fill bytes (LP1 4 bytes).
#  OBJA entry 14 words -> 22: w0 bytes (k, j0, j1, 0) -> (k, 0, j0, j1), w1 / w2 as is, 2 zero words, LP1 w3 -> w5,
#       radius LP1 w4 -> w6, the points LP1 w5..w10 -> w7..w12, 6 zero words, LP1 w11..w13 -> w19..w21.
HIT_V1, HIT_V2 = 0x20060531, 0x20080625


def _swap_joint_bytes(w):
    b = w.to_bytes(4, "little")
    return int.from_bytes(bytes((b[0], 0, b[1], b[2])), "little")


def convert_hit(d):
    magic, ver, n = struct.unpack_from("<4sII", d, 0)
    assert magic == b"HIT " and ver == HIT_V1 and len(d) == 12 + 52 * n + 4, (magic, hex(ver), n, len(d))
    out = bytearray(struct.pack("<4sII", b"HIT ", HIT_V2, n))
    for i in range(n):
        w = list(struct.unpack_from("<13I", d, 12 + 52 * i))
        o = [w[0] & 0xFF, _swap_joint_bytes(w[1])] + w[2:5] + [0, 0] + [w[5]] + w[6:12] + [0] * 6 + [w[12]]
        out += struct.pack("<21I", *o)
    out += b"\0\0\0\0"
    return bytes(out)


def convert_obja(d):
    magic, ver, n = struct.unpack_from("<4sII", d, 0)
    assert magic == b"OBJA" and ver == HIT_V1 and len(d) == 12 + 56 * n, (magic, hex(ver), n, len(d))
    out = bytearray(struct.pack("<4sII", b"OBJA", HIT_V2, n))
    for i in range(n):
        w = list(struct.unpack_from("<14I", d, 12 + 56 * i))
        o = [_swap_joint_bytes(w[0]), w[1], w[2], 0, 0, w[3], w[4]] + w[5:11] + [0] * 6 + w[11:14]
        out += struct.pack("<22I", *o)
    return bytes(out)


def lp1_collision():
    a = mtlib.Arc(os.path.join(lp1_osf.SRC1, "m00_s220.arc"))
    name = B.join(("collision", "ak", "ak10", "ak10"))
    hit = oba = None
    for e in a.entries:
        if e.name == name and e.data[:4] == b"HIT ":
            hit = e.data
        elif e.name == name and e.data[:4] == b"OBJA":
            oba = e.data
    return hit, oba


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
    # Ak10 2026-11-03: LP1's own hit shapes (68) and push boxes (9), converted (convert_hit / convert_obja)
    lines += ["rHit\t%s\tlpc\\ak10\\ak10" % hp["collision"], "rObjAdj\t%s\tlpc\\ak10\\ak10" % hp["collision"]]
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
    res = {}
    brain = brain_data(pe)
    brain.update(generated_by="work\\lp1-port\\lp1_ak10.py (Ak10, 2026-11-03)", source="LostPlanetDX10.exe + m00_s220.arc (LP1, read only)",
                 host=a.host, host_class_id="0x%08X" % HOSTS[a.host]["cls_id"], scripts=scripts,
                 note="LP1 addresses. Script ACT/ACTW arg = act << 8 | mode (LP1 0x00702340: unit +0xB96 mode, +0xB97 act).")
    # Ak10 2026-11-03: uAk10's SE banks (LP1 AK_1000 = its own, AK_COMMON_00 = requests >= 0x100) as 2D LP2 banks under
    # lpcoice (Chime's converter, lp1_voice.build_se_bank; the DLL plays them through Lp1AudioCue("se <bank> <req>"))
    if not a.dry:
        import lp1_voice as V
        man = {"banks": {}}
        for arc, path, name in (("m00_s220", B.join(("AK", "AK_1000", "AK_1000")), "AK_1000"),
                                ("core", B.join(("AK_COMMON", "AK_COMMON_00", "AK_COMMON_00")), "AK_COMMON_00")):
            if os.path.exists(os.path.join(V.OUT, name + ".srq")) and os.path.exists(os.path.join(V.OUT, name + ".spc")):
                res["se " + name] = "same (delete the bank files to rebuild)"
                continue
            V.build_se_bank(arc, path, name, man)
            res["se " + name] = man["banks"].get(name, {}).get("requests", "MISSING %s" % man.get("missing"))
    hit, oba = lp1_collision()
    res["ak10.hit"] = backup_write(os.path.join(a.out, "ak10", "ak10.hit"), convert_hit(hit), a.dry)
    res["ak10.oba"] = backup_write(os.path.join(a.out, "ak10", "ak10.oba"), convert_obja(oba), a.dry)
    sd = os.path.join(a.out, STAGE, "ak10")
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
