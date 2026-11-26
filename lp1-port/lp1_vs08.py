"""LP1's uVs08 (the squad leader's VS in s223) on LP2's uVs00 (Props2, 2026-11-08; audit #8). Python 3 stdlib only.

python lp1_vs08.py [--out <game>\\nativePC\\lpc] [--model vs08|vs00] [--dry]
  (Squad4: --model vs00 = LP1's own vs00, the player's tan VS in s223 (s223-VI10) -> lpc\\vs\\vs00\\vs00_full)

LP1 uVs08 is a variant of LP1's vs00 (the open-cockpit VS): its model model\\vs\\vs08\\vs08 (m00_s220.arc, 77 bones,
65,901 vertices) has vs00's skeleton plus two hand bones (100 / 101 on the arms). LP2's uVs00 draws LP2's own copy of
vs00 (arcLp2Xml\\autoArc\\uVs00.arc model\\vs\\vs25\\vs00, 57 bones): 47 of LP1's bone IDs are there with the same parent
and the same offset, 8 differ by a few cm (the shoulders 10 / 14 sit 7 cm further out and 14 cm higher in LP2, the
hands 100 / 101 hang from 9 instead of 20 / 21), 22 LP1 bones (weapon / hatch / cable extras 40..72) are not in LP2.
So the conversion is Kin's (lp1_char.py, LP1 humans on LP2's human skeleton) with LP2's vs00 skeleton as the
reference: LP1's mesh stays as it is, each LP1 bone maps to the LP2 bone with the same ID, an extra to its mapped
parent, and the bind pose is LP2's, so LP2's uVs00 motions drive it.

Writes (new files only):
  lpc\\vs\\vs08\\vs08_full.mod       LP2 skinned MOD v0xC5 on LP2's vs00 skeleton (all 57 bones)
  lpc\\vs\\vs08\\vs08_*.tex          its textures (lp1_tex; DXT1 '_NM' that aren't normal maps -> flat, like lp1_char)
  lpc\\vs\\vs08\\report.json
The DLL (work\\dll\\src\\lp1\\lp1_squadlook.cpp) puts this model on the one uVs00 that stands in for LP1's uVs08
(lp1_squad.py VS_REMAP_LP1) when its unit is created; the player's own uVs00 keeps LP2's model.
"""
import argparse, collections, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex, stage_mod
import lp1_char as K

B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
LP1_ARC, LP1_MODEL = "m00_s220", B.join(("model", "vs", "vs08", "vs08"))
LP2_ARC, LP2_MODEL = ("arcLp2Xml", "autoArc", "uVs00.arc"), B.join(("model", "vs", "vs25", "vs00"))
OUT_REL = B.join(("lpc", "vs", "vs08")) + B


def vs_reference():
    """LP2's vs00 skeleton by bone ID, in the shape lp1_char.build_model wants (parent, local, mirror, world)."""
    d = K._arc_entry(K._lp2_file(*LP2_ARC), LP2_MODEL, K.T_MODEL2)
    src = K.Lp2Bones(d)
    ref = collections.OrderedDict()
    for i, (bid, par, mir, _z, _f, _l, _x, _y, _zz) in enumerate(src.info):
        ref[bid] = dict(parent=None if par == 255 else src.ids[par], local=src.loc[i],
                        mirror=None if mir == 255 else src.ids[mir])
    for bid, r in ref.items():   # parents come first
        r["world"] = r["local"] if r["parent"] is None else K.mat_mul(r["local"], ref[r["parent"]]["world"])
    return ref


def convert(lp1_data, prefix):
    ref = vs_reference()
    skin = K.Lp1Skin(lp1_data)
    bmap, how = {}, {}
    for i, bid in enumerate(skin.ids):          # parents before children in LP1's list
        if bid in ref:
            bmap[i], how[i] = bid, "same id"
        else:
            p = skin.par[i]
            bmap[i], how[i] = (bmap[p] if p != 255 else 0), "parent"
    vcache = {}

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            acc = collections.defaultdict(float)
            for b, w in v["bones"]:
                acc[bmap[b]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            vcache[(mi, k)] = v
        return vcache[(mi, k)]

    # 2 of vs08's 379 meshes (376, 378: palette 1, 16 bones) carry joint slots past their palette: left out
    d, ovb, bad = skin.d, skin.m.o_vb, []
    for mi, me in enumerate(skin.meshes):
        pal = skin.pals[me["pal"]] if me["pal"] < len(skin.pals) else []
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            j, w = d[ovb + 32 * k + 8:ovb + 32 * k + 12], d[ovb + 32 * k + 12:ovb + 32 * k + 16]
            if any(w[a] and j[a] >= len(pal) for a in range(4)) or (not any(w) and j[0] >= len(pal)):
                bad.append(mi)
                break
    tris = [(mi, t) for mi, me in enumerate(skin.meshes) if mi not in bad for t in skin.m.triangles(me)]
    data, rep = K.build_model(skin, ref, tris, vert, prefix, True, all_bones=True)
    rep["dropped_meshes"] = bad
    rep["bones_map"] = [dict(lp1_id=skin.ids[i], lp2_id=bmap[i], how=how[i]) for i in range(len(skin.ids))]
    return data, rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--model", default="vs08", choices=("vs08", "vs00"),
                    help="vs00 (Squad4): LP1's own vs00 (the player's tan VS in s223) -> lpc/vs/vs00/vs00_full")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    name = a.model
    lp1_model = B.join(("model", "vs", name, name))
    out_rel = B.join(("lpc", "vs", name)) + B
    out_dir = os.path.join(a.out, "vs", name)
    lp1 = K.lp1_resource(LP1_ARC, lp1_model, mtlib.lp1_type_id("rModel"))
    data, rep = convert(lp1, out_rel)
    problems = K.check(data)
    files = {name + "_full.mod": data}
    flat = []
    for t in rep["textures"]:
        base = t.split(B)[-1]
        src = K.lp1_resource(LP1_ARC, B.join(("model", "vs", name, base)), mtlib.lp1_type_id("rTexture"))
        files[base + ".tex"], tinfo = lp1_tex.convert(src, base)
        if "_NM" in base.upper() and (src[0x14:0x18] != b"DXT5" or (src[6] >> 4) != 3):
            files[base + ".tex"] = stage_mod.flat_normal_tex()
            flat.append(base)
        elif tinfo.get("scale_lost"):
            files[base + ".tex"] = K.bake_colour_scale(files[base + ".tex"], tinfo["scale"][:3])
    rep2 = dict(source="%s:%s" % (LP1_ARC, lp1_model), lp2_skeleton="%s:%s" % (B.join(LP2_ARC), LP2_MODEL),
                vertices=rep.get("vertices"), triangles=rep.get("triangles"), bones=len(rep.get("bones", [])),
                textures=rep["textures"], flat_normal=flat, check=problems, dropped_meshes=rep["dropped_meshes"],
                bones_map=rep["bones_map"])
    print(name + "_full.mod: %d bytes, %s vertices, %s triangles, %d bones, %d textures, check %s" % (
        len(data), rep.get("vertices"), rep.get("triangles"), len(rep.get("bones", [])), len(rep["textures"]),
        problems[:3] or "ok"))
    if a.dry:
        return
    os.makedirs(out_dir, exist_ok=True)
    files["report.json"] = json.dumps(rep2, indent=1).encode()
    for fn, d in files.items():
        p = os.path.join(out_dir, fn)
        with open(p + ".tmp", "wb") as f:
            f.write(d)
        os.replace(p + ".tmp", p)
    print("written to", out_dir)


if __name__ == "__main__":
    main()
