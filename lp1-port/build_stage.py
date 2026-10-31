"""Assemble the LP2-side files for one LP1 stage (phase 1: what can be converted today).

python build_stage.py [--stage s112] [--template aArea_1_01] [--out <game>\\nativePC\\lpc]

Reads (never writes) source-files\\LP1\\<stage>.arc and LP2 templates in source-files\\LP2, writes under
game\\LP2\\nativePC\\lpc\\ (a new folder; no Capcom file in game\\LP2 is touched):

  lpc\\<LP1 path>.tex                 every LP1 texture of the stage, converted to LP2 TEX v0x87 (loose files; the
                                      engine loads nativePC\\<path>.<ext> when a resource isn't in a loaded archive)
  lpc\\<stage>\\ScrList.rsl            LP2 rScrList for the stage (from the LP2 template area): LP1 start position,
                                      LP1 collision paths, no enemies / objects / mission FSM            [staged]
  lpc\\<stage>\\InitPos.ips            LP2 rInitPosSet with the LP1 start position                       [staged]
  lpc\\redirect_texture_test.txt      DLL redirect table: LP2 area textures -> LP1 textures (in-game test now)
  lpc\\redirect_stage.txt             DLL redirect table for the full stage (enable once MOD/SBC exist)  [staged]
  lpc\\<stage>\\manifest.json          what was converted, what is still missing and why

Resumable/idempotent: re-running rewrites the same outputs. Python 3 stdlib only.
"""
import argparse, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex, lp1_geo
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8  # our LP2 XFS v8 reader/writer

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


def lp2_template(area, cls):
    """Find one resource of LP2 class `cls` in the area's arcXmlTmpPC archive (copy in source-files)."""
    p = os.path.join(SRC2, "arcXmlTmpPC", area + ".arc")
    for e in mtlib.Arc(p).entries:
        if e.type == mtlib.type_id(cls):
            return e
    raise FileNotFoundError("%s not in %s" % (cls, p))


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def lp1_start(arc):
    """LP1 rScrList entries mType 5 / 6 hold the start position / angle (same meaning as LP2's types 5 / 6)."""
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            root = xfs8.XFS(e.data).root
            pos = ang = None
            for r in root["mpArray"]:
                if r and r.get("mType") == 5:
                    pos = (r["mPara1"], r["mPara2"], r["mPara3"])
                if r and r.get("mType") == 6:
                    ang = (r["mPara1"], r["mPara2"], r["mPara3"])
            return pos, ang
    return None, None


def build_scrlist(template, stage, pos, ang, collisions):
    j = xfs8.to_json(xfs8.XFS(template.data))
    # keep from the LP2 template: 23 global scheduler, 35 draw distances, 26 flag present in every area,
    # 22 SceneBox (weather / fog zones; LP1 positions fall outside them, so defaults apply).
    # Dropped: 12/25 ObjSet (enemies, objects), 13/14 AreaHit/AreaSet, 15 Havok, 16/19 effects, 29-31 AI,
    # 32 area FSM, 33/38 effect providers, 39 event list.
    keep = {23, 35, 26, 22}
    out = []
    for r in j["root"]["mpArray"]:
        if r and r.get("mType") in keep:
            out.append(r)
    proto = next(r for r in j["root"]["mpArray"] if r)

    def entry(t, name="", p=(0, 0, 0, 0)):
        e = dict(proto)
        e.update(mType=t, mListName=name, mPara1=p[0], mPara2=p[1], mPara3=p[2], mPara4=p[3])
        return e
    for name, para in collisions:
        out.append(entry(2, name, para))
    out.append(entry(5, "", (pos[0], pos[1], pos[2], 0)))
    out.append(entry(6, "", (ang[0], ang[1], ang[2], 0) if ang else (0, 0, 0, 0)))
    out.append(entry(24, "lpc\\%s\\InitPos" % stage))   # player spawn set (LP2 lists it here, type 24)
    # keep the array length the template had (the loader may expect a fixed table); pad with empty rows
    n = len(j["root"]["mpArray"])
    out += [entry(0)] * (n - len(out))
    for i, r in enumerate(out):
        r["_inst"] = i + 1
    j["root"]["mpArray"] = out
    return xfs8.from_json(j)


def build_initpos(template, pos):
    j = xfs8.to_json(xfs8.XFS(template.data))
    n = 0

    def walk(o):
        nonlocal n
        if isinstance(o, dict):
            if "Pos" in o and isinstance(o["Pos"], list) and len(o["Pos"]) >= 3:
                # spread the 4 players 150 cm apart around the LP1 start
                o["Pos"] = [pos[0] + 150 * (n % 2), pos[1], pos[2] + 150 * (n // 2 % 2)] + list(o["Pos"][3:])
                n += 1
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(j["root"])
    return xfs8.from_json(j), n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s112")
    ap.add_argument("--template", default="aArea_1_01")
    ap.add_argument("--out", default=GAME_LPC)
    a = ap.parse_args()
    arc = mtlib.Arc(os.path.join(SRC1, a.stage + ".arc"))
    man = dict(stage=a.stage, template=a.template, converted=[], staged=[], missing=[])

    # 1. textures
    lp1_bm, lp1_nm = [], []
    for e in arc.entries:
        if e.type != mtlib.lp1_type_id("rTexture"):
            continue
        out, info = lp1_tex.convert(e.data, e.name)
        chk = lp1_tex.parse_lp2(out)
        assert (chk["w"], chk["h"], chk["mips"]) == (info["w"], info["h"], info["mips_out"]), e.name
        rel = "lpc\\" + e.name
        write(os.path.join(a.out, e.name + ".tex"), out)
        man["converted"].append(dict(path=rel, kind="tex", **{k: info[k] for k in ("w", "h", "fourcc", "lp2_format", "mips_out", "scale_lost")}))
        base = e.name.split("\\")[-1].upper()
        if base.startswith(("S1", "S2")) and "_BM" in base and info["w"] >= 256:
            lp1_bm.append(rel)
        if "_NM" in base:
            lp1_nm.append(rel)

    # 2. stage XFS from LP2 templates (staged: they point at collision files that don't exist yet)
    pos, ang = lp1_start(arc)
    man["lp1_start"] = dict(pos=pos, angle=ang)
    cols = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rCollision"):
            c = lp1_geo.Lp1Collision(e.data)
            tama = "tama" in e.name.lower()
            cols.append(("lpc\\" + e.name, (1, 2, 0, 0) if tama else (0, 1, 0, 0)))
            man["missing"].append(dict(path="lpc\\" + e.name + ".sbc", kind="sbc",
                                       why="SBC1 -> LP2 SBC (BVHC tree) writer not built yet",
                                       faces=c.nface, vertices=c.nvert))
        elif e.type == mtlib.lp1_type_id("rModel"):
            m = lp1_geo.Lp1Model(e.data)
            man["missing"].append(dict(path="lpc\\" + e.name + ".mod", kind="mod",
                                       why="MOD v0x99 -> v0xC5 writer not built yet (materials/vertex formats)",
                                       meshes=m.nmesh, vertices=m.nvert, triangles=m.unk14))
        elif e.type == mtlib.lp1_type_id("rHkCollision"):
            man["missing"].append(dict(path="lpc\\" + e.name + ".hkx", kind="hkx",
                                       why="Havok packfile v2 (LP1) vs Havok 6.6.0 (LP2); left out of the test, characters walk on SBC"))
    rsl = build_scrlist(lp2_template(a.template, "rScrList"), a.stage, pos, ang, cols)
    write(os.path.join(a.out, a.stage, "ScrList.rsl"), rsl)
    ips, nips = build_initpos(lp2_template(a.template, "rInitPosSet"), pos)
    write(os.path.join(a.out, a.stage, "InitPos.ips"), ips)
    man["staged"] += [dict(path="lpc\\%s\\ScrList" % a.stage, kind="rsl"),
                      dict(path="lpc\\%s\\InitPos" % a.stage, kind="ips", positions=nips)]

    # 3. redirect tables for the DLL draft (work\lp1-port\dll\lp1_redirect.cpp)
    lp2_scr = os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.template + "_scr.arc")
    tex_lines = ["# LPC resource redirects: <class> <TAB> <LP2 path> <TAB> <new path>  (no extensions; case-insensitive)",
                 "# Texture test: %s scenery textures -> LP1 %s textures. Generated by build_stage.py." % (a.template, a.stage)]
    if os.path.exists(lp2_scr):
        bm_i = nm_i = 0
        for e in mtlib.Arc(lp2_scr).entries:
            if e.type != mtlib.type_id("rTexture"):
                continue
            n = e.name.split("\\")[-1].upper()
            if "_BM-" in n and lp1_bm:
                tex_lines.append("rTexture\t%s\t%s" % (e.name, lp1_bm[bm_i % len(lp1_bm)])); bm_i += 1
            elif "_NM-" in n and lp1_nm:
                tex_lines.append("rTexture\t%s\t%s" % (e.name, lp1_nm[nm_i % len(lp1_nm)])); nm_i += 1
    write(os.path.join(a.out, "redirect_texture_test.txt"), ("\r\n".join(tex_lines) + "\r\n").encode())
    num = int(a.template.split("_")[1]), int(a.template.split("_")[2])
    stage_lines = [
        "# Full-stage redirect for %s -> LP1 %s. Enable only when lpc\\...\\%s.mod and the .sbc files exist." % (a.template, a.stage, a.stage),
        "rScrList\tTool\\ScrList\\%s\tlpc\\%s\\ScrList" % (a.template, a.stage),
        "rScheduler\ttool\\scheduler\\Scr\\%s_Scr_windows\tlpc\\%s\\Scr_windows" % (a.template, a.stage),
        "# (Light / Filter / Effect / Obj / Sound schedulers stay LP2's for the first test)",
    ]
    write(os.path.join(a.out, "redirect_stage.txt"), ("\r\n".join(stage_lines) + "\r\n").encode())
    man["missing"].append(dict(path="lpc\\%s\\Scr_windows.sdl" % a.stage, kind="sdl",
                               why="LP2 Scr scheduler that places the converted model: patch the template's model paths once the .mod exists"))
    write(os.path.join(a.out, a.stage, "manifest.json"), json.dumps(man, indent=1).encode())
    print("textures converted:", len(man["converted"]), "| staged:", [s["path"] for s in man["staged"]],
          "| missing:", [m["kind"] for m in man["missing"]], "| start", pos, ang,
          "| texture redirects:", len(tex_lines) - 2)


if __name__ == "__main__":
    main()
