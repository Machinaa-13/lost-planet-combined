"""LP1's Akrid sheen on LP1 stages: LP1's specular / fresnel / reflection material words and LP1's neutral
reflection cube for LP2's own Akrid models (Lumen12, 2026-12-02). Python 3 stdlib only.

    python lp1_akspec.py [--out <game>\\nativePC] [--dry] [--only ak01,ak0b]

Reads the player's own files (read only): LP2's Akrid archives (game\\LP2\\nativePC\\arcLp2Xml\\autoArc\\uAk*.arc) and
LP1's packs (source-files\\LP1\\*.arc). Writes only new files under <out>\\lpc\\akrid\\spec\\ and the redirect table
<out>\\lpc\\akrid\\redirect_lp1_akspec.txt (src\\lp1\\lp1_akrid.cpp appends it to every LP1 table set: LP1 stages only;
[LP1Look] AkridLp1Spec=1). Never Capcom's files. Refuses an --out inside game\\LP2 only when told to by the caller (the
lead's install runs it into game\\LP2 on purpose, like every converter).

Why (notes\\engine\\rendering.md "Akrid on LP1 stages: LP1's sheen (Lumen12)"): our Akrid read near black next to
LP1's on every LP1 stage. Their diffuse light is not the gap (ours >= LP1's: LP1 0.5 x (hemisphere SH + attr-2 sun +
attr-8 sun x mDiffuseFactor); ours LP1's lights x 0.5 + LP2's SceneBox ambient). The gap is everything LP1 adds on top
of the albedo:
  * LP1 XfMaterialStandard (shader10.arc, e.g. blob 0x11809c): colour = albedo x diffuse + (env(reflect) x
    gXfEnvMapFactor + sum of attr-8 lights' colour x pow(N.H, power)) x MM x (1 - saturate((1 - N.V)^5 x F + B)),
    x 0.5. LP1's Akrid materials (words 16..19 = F, B, power, env): (0.02, 0.5, 16, 1) (ak01 / 09 / 0d / 15),
    (0.02, 0.3, 16, 1) (ak0b), (0.02, 0.3, 30, 1) (ak10): 50-70 % of the sheen always shows.
  * LP2's own Akrid materials (same words, same shader term: RenderDoc s111, ps 2bcae2b60af634dc / 06fd7e830ad76095 /
    a7206257c8a1b1fe): F -0.01..0.2, B 1.0..1.36 -> 1 - saturate(B + ...) = 0: NO specular and NO reflection at all.
  * LP1 reflects system\\texture\\XfEnvCube, which uEnvMap re-renders around the player; on a unit it acts like a
    near-neutral white x 1.2 (VsModel2's fit on LP1 VSs). LP2 binds its area cube (s111: a dark 32 x 32 room cube)
    unless the material's own _CM slot (word 9) holds one.
So each LP2 Akrid model that has an LP1 model of the same name gets LP1's words 16..19 (per material when the
counts match, else LP1's first lit material's) and VsModel2's neutral cube (lp1_vs08.env_cube_tex / add_env_cube) in
its _CM slot. Mesh, skeleton, textures, LP2's own glow words 20..22 (lp1_akglow.cpp drives them) stay LP2's.
The light half (LP1's warm attr-8 specular sun) is env_mod.py's (Lumen12).

The mask (Hive8, 2026-12-22): MM in the formula above. LP2 could ship a white 8 x 8 dummy as the _MM of models whose own
materials show no sheen; LP1's _MM of the same models averages 40..150 of 255. With LP1's words and LP2's white mask the
sheen was up to 6x LP1's: the hive's walkers (ak0b, LP1 76) were chrome. A model whose LP2 _MM is white now uses LP1's
_MM (<out>\\lpc\\akrid\\spec\\<name>, bound in the model's texture list). Models where LP2 kept a real mask (ak00, 02, 04,
08, 0f, 11, 13, 15, 18: LP1's, within 2 of 255) are left alone.
"""
import argparse, glob, math, os, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_char, lp1_vs08, lp1_shade  # noqa: E402

B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
AUTOARC = os.path.join(GAME2, "arcLp2Xml", "autoArc")
SUB = "lpc" + B + "akrid" + B + "spec" + B
TABLE = "lpc" + B + "akrid" + B + "redirect_lp1_akspec.txt"
TABLE_NEST = "lpc" + B + "akrid" + B + "redirect_lp1_akspec_nest.txt"   # only with lp1_akrid's nests on (ak65 key)
CUBE = SUB + "lp1_env_CM"
T_MOD1, T_MOD2 = mtlib.lp1_type_id("rModel"), mtlib.type_id("rModel")
STOP = os.path.join(mtlib.WORK, "STOP")


def arc_find(path, want):
    """{name.lower(): data} for entries of `path` whose (type, name) `want(type, name)` accepts; decompresses only those."""
    d = open(path, "rb").read()
    magic, _ver, n = struct.unpack_from("<4sHH", d, 0)
    if magic != b"ARC\0":
        return {}
    out = {}
    for i in range(n):
        o = 8 + 0x50 * i
        name = d[o:o + 64].split(b"\0")[0].decode("latin1")
        typ, csize, sz, off = struct.unpack_from("<IIII", d, o + 64)
        if not want(typ, name):
            continue
        raw = d[off:off + csize]
        out[name.lower()] = zlib.decompress(raw) if csize != (sz & 0x1FFFFFFF) or raw[:1] == b"\x78" else raw
    return out


def is_ak_model(name):
    p = name.lower().split(B)
    return len(p) == 4 and p[0] == "model" and p[1] == "ak" and p[2] == p[3]


def lp1_models():
    """LP1 Akrid models by name (first pack that has it; packs sorted, so the same file every run)."""
    out = {}
    for p in sorted(glob.glob(os.path.join(SRC1, "*.arc"))):
        for name, data in arc_find(p, lambda t, n: t == T_MOD1 and is_ak_model(n)).items():
            out.setdefault(name.split(B)[-1], data)
    return out


def lp2_models():
    out = {}
    for p in sorted(glob.glob(os.path.join(AUTOARC, "uAk*.arc"))):
        for name, data in arc_find(p, lambda t, n: t == T_MOD2 and is_ak_model(n)).items():
            out.setdefault(name.split(B)[-1], (name, data))
    return out


def lit(w):
    """a colour material (not a shadow caster: kind 7 without textures)"""
    return not ((w[0] & 0xFF) == 7 and not any(w[3:15]))


def lp1_words(data):
    sk = lp1_char.Lp1Skin(data)
    return [list(w[16:20]) if lit(w) and any(w[6:15]) else None for w in sk.mats]


def patch(d2, words1):
    """LP2 MOD bytes with LP1's words 16..19 in every lit material; returns (bytes, [(i, old floats, new floats)])."""
    d = bytearray(d2)
    hdr = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    nmat, ntex, o_tex = hdr[3], hdr[8], hdr[12]
    mo = o_tex + 64 * ntex
    good = [w for w in words1 if w]
    same = len(words1) == nmat
    log = []
    f = lambda ws: [round(struct.unpack("<f", struct.pack("<I", x))[0], 3) for x in ws]
    for i in range(nmat):
        w = list(struct.unpack_from("<40I", d, mo + 0xA0 * i))
        if (w[0] & 0xFF) == 7 and not any(w[3:12]):
            continue
        new = (words1[i] if same and words1[i] else None) or good[0]
        log.append((i, f(w[16:20]), f(new)))
        w[16:20] = new
        struct.pack_into("<40I", d, mo + 0xA0 * i, *w)
    return bytes(d), log


def lp1_akrid_masks():
    """LP1's Akrid _MM textures by lower-case path (first pack that has each)."""
    t1, out = mtlib.lp1_type_id("rTexture"), {}
    for p in sorted(glob.glob(os.path.join(SRC1, "*.arc"))):
        for n, d in arc_find(p, lambda t, n: t == t1 and n.lower().startswith(B.join(("model", "ak", "")))
                             and "_mm" in n.lower().split(B)[-1]).items():
            out.setdefault(n, d)
    return out


def lp2_white_masks():
    """Paths of LP2's Akrid _MM textures that are plain white (no mask)."""
    import lp1_texdec
    t2, out = mtlib.type_id("rTexture"), set()
    for p in sorted(glob.glob(os.path.join(AUTOARC, "uAk*.arc"))):
        for n, t in arc_find(p, lambda y, n: y == t2 and "_mm" in n.lower().split(B)[-1]).items():
            _, b, c, f = struct.unpack_from("<IIII", t, 4)
            w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
            if f not in (19, 23, 25) or w * h > 1024:     # the dummies are 8 x 8 / 32 x 32
                continue
            px = lp1_texdec.decode(19 if f in (19, 25) else 23, w, h, t[struct.unpack_from("<I", t, 0x14)[0]:])
            if min(px[i] for i in range(0, len(px)) if i % 4 != 3) >= 250:
                out.add(n)
    return out


def bind_masks(d, white, masks):
    """MOD bytes with each white LP2 _MM in its texture list replaced by LP1's; (bytes, {our path: LP1 texture})."""
    d, use = bytearray(d), {}
    hdr = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    for i in range(hdr[8]):
        o = hdr[12] + 64 * i
        path = bytes(d[o:o + 64]).split(b"\0")[0].decode("latin1").lower()
        if path not in white:
            continue
        # a model with more masks in LP2 than in LP1 (ak16_MM-01..): LP1's first one
        src = path if path in masks else min((k for k in masks if k.rsplit(B, 1)[0] == path.rsplit(B, 1)[0]), default=None)
        if src:
            ours = SUB + src.split(B)[-1]
            use[ours] = masks[src]
            d[o:o + 64] = ours.encode("latin1").ljust(64, b"\0")
    return bytes(d), use


# Paint2 2026-12-22: LP2 ships these Akrid with LP1's meshes but 255 as every vertex's shade (lp1_shade.py). LP1's goes
# back in, vertex by vertex: same uv, nearest position (the meshes agree within 0.1 cm); where LP2 moved the uv or added
# backs, the same position. The pieces LP2 remodelled (the petals of ak0b / ak17 / ak1c, parts of ak12: median 8..15 cm
# from LP1's surface) take the nearest LP1 vertex's shade, an approximation. The models in layout 0xBDE5301A (ak11, ak15,
# ak16, ak18) already have LP1's shade in LP2's own file and are left alone.
UV_AT = {0x14D40019: 20, 0xC31F2014: 16}     # vertex layouts with position +0, tangent +12
SHADE_REACH = 45.0                           # cm; a vertex further from LP1's mesh keeps 255


def carry_shade(d2, d1):
    """LP2 MOD bytes with LP1's per-vertex shade; (bytes, same vertex, nearest vertex, in all)."""
    d, s1, s2 = bytearray(d2), lp1_char.Lp1Skin(d1, absolute=True), lp1_char.Lp2Skin(d2)
    by, near, seen = {}, {}, set()
    for me in s1.meshes:
        if s1.is_shadow(me["material"]):
            continue
        for tri in s1.m.triangles(me):
            for k in tri:
                if k not in seen:
                    seen.add(k)
                    v = s1.vertex(k, me["pal"])
                    by.setdefault(d1[s1.m.o_vb + 32 * k + 24:s1.m.o_vb + 32 * k + 28], []).append((v["p"], v["shade"]))
                    near.setdefault(tuple(int(x // SHADE_REACH) for x in v["p"]), []).append((v["p"], v["shade"]))
    done, same, close, n = {}, 0, 0, 0
    for m in s2.meshes:
        if m["vfmt"] not in UV_AT:
            continue
        for k in range(m["vstart"], m["vstart"] + m["vcount"]):
            o, n = s2.o_vb + m["voff"] + m["stride"] * k, n + 1
            q = struct.unpack_from("<3h", d2, o)
            p = [s2.qmin[a] + q[a] / 32767 * s2.S for a in range(3)]
            uv = UV_AT[m["vfmt"]]
            best = min(((math.dist(p, x[0]), x[1]) for x in by.get(d2[o + uv:o + uv + 4], ())), default=(9e9, 255))
            if best[0] > 1.0:
                if q not in done:
                    c = [int(x // SHADE_REACH) for x in p]
                    done[q] = min(((math.dist(p, x[0]), x[1]) for i in (-1, 0, 1) for j in (-1, 0, 1) for l in (-1, 0, 1)
                                   for x in near.get((c[0] + i, c[1] + j, c[2] + l), ())), default=(9e9, 255))
                best = done[q]
            if best[0] <= SHADE_REACH:
                d[o + 15] = best[1]
                same += best[0] <= 1.0
                close += best[0] > 1.0
    return bytes(d), same, close, n


def write(path, data, dry):
    if dry:
        return "dry"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == data:
        return "same"
    tmp = path + ".tmp"
    with open(tmp, "wb") as fh:
        fh.write(data)
    os.replace(tmp, path)   # never written through a hard link
    return "written"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=GAME2, help="the game's nativePC folder (files go to <out>\\lpc\\akrid\\spec)")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    # --out may name an lpc folder itself (install.py's game\LP2\nativePC\lpc, or the merge train's empty
    # <copy>\nativePC\lpc-train-data whose files it then copies into the copy's lpc): files go to <out>\akrid\...;
    # else --out is a nativePC folder: <out>\lpc\akrid\... (Lumen18 2026-12-04: only a folder named exactly "lpc"
    # was recognised, so the train's lpc-train-data got an extra lpc\ level, the smoke copies got
    # lpc\lpc\akrid\..., the DLL never loaded the table and s111_akrid_sheen failed)
    lpc_mode = os.path.basename(os.path.normpath(out)).lower().startswith("lpc")

    def dst(rel):
        return os.path.join(out, rel[4:] if lpc_mode and rel.lower().startswith("lpc" + B) else rel)
    only = {x.strip().lower() for x in a.only.split(",") if x.strip()}
    m1, m2 = lp1_models(), lp2_models()
    white, masks = lp2_white_masks(), lp1_akrid_masks()
    lines = ["# LP1's Akrid sheen (lp1_akspec.py, Lumen12): LP2's Akrid models with LP1's specular / fresnel / reflection"
             " words and LP1's neutral reflection cube. LP1 stages only (src\\lp1\\lp1_akrid.cpp, [LP1Look] AkridLp1Spec)."]
    n = 0
    for key in sorted(m2):
        if os.path.exists(STOP):
            print("STOP file: stopping cleanly"); break
        if only and key not in only:
            continue
        if key not in m1:
            print("%-6s no LP1 model of that name: left as LP2's" % key)
            continue
        name2, d2 = m2[key]
        words1 = lp1_words(m1[key])
        if not any(words1):
            print("%-6s LP1 model has no lit material: skipped" % key)
            continue
        d, log = patch(d2, words1)
        d, used = bind_masks(d, white, masks)
        if lp1_shade.on(key):
            ds, same, close, nv = carry_shade(d, m1[key])
            if same * 2 > nv:                      # ak0a is mostly LP2's own mesh: left at 255
                d = ds
            print("       %s shade: %d of %d vertices from the same LP1 vertex, %d from the nearest%s" % (
                key, same, nv, close, "" if same * 2 > nv else ": not used"))
        d = lp1_vs08.add_env_cube(d, CUBE)
        rel = SUB + key
        st = write(dst(rel + ".mod"), d, a.dry)
        print("%-6s %s -> %s.mod (%s): %s" % (key, name2, rel, st, "; ".join("m%d %s -> %s" % x for x in log[:3]) +
                                              (" ..." if len(log) > 3 else "")))
        lines.append("rModel\t%s\t%s" % (name2, rel))
        for ours, src in sorted(used.items()):
            import lp1_ak10_model
            tex = lp1_ak10_model.convert_texture(src, ours.split(B)[-1])[0]
            print("       mask %s.tex (%s): LP1's for LP2's white one" % (ours, write(dst(ours + ".tex"), tex, a.dry)))
            line = "rTexture\t%s\t%s" % (ours, ours)   # not in any archive: loaded from the file
            if line not in lines:
                lines.append(line)
        n += 1
    # the nests: Kin2's LP1 ak0d (lp1_akrid.py, LP1's own words already) drawn for LP2's ak65; same model again with the
    # cube, under the same key, in its own table (lp1_akrid.cpp lists it before redirect_lp1_akrid.txt, nests on only)
    if (not only or "ak0d" in only) and not os.path.exists(STOP):
        import lp1_akrid
        spec = lp1_akrid.MODELS["ak0d"]
        mod, _rep = lp1_akrid.convert_model(lp1_akrid.lp1_res(spec["lp1_model"], lp1_akrid.T_MOD1), lp1_akrid.PREFIX,
                                            spec.get("groups"))
        rel = SUB + "ak0d"
        st = write(dst(rel + ".mod"), lp1_vs08.add_env_cube(mod, CUBE), a.dry)
        print("ak0d   %s (lp1_akrid's LP1 nest, textures lpc/akrid/ak0d_*) -> %s.mod (%s): + cube" % (spec["lp2_model"], rel, st))
        nest = [lines[0], "rModel" + chr(9) + "%s" % spec["lp2_model"] + chr(9) + rel]
        print("table", TABLE_NEST, write(dst(TABLE_NEST), (chr(10).join(nest) + chr(10)).encode("latin1"), a.dry))
    cube = lp1_vs08.env_cube_tex(*lp1_vs08.ENV_CUBE[:3], scale=lp1_vs08.ENV_CUBE[3])
    print("cube", CUBE + ".tex", write(dst(CUBE + ".tex"), cube, a.dry))
    print("table", TABLE, write(dst(TABLE), ("\n".join(lines) + "\n").encode("latin1"), a.dry),
          "(%d models)" % n)


if __name__ == "__main__":
    main()
