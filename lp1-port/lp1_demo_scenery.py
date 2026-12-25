"""LP1 cut-scene sets (Cine2, 2026-11-06): scenery models a demo brings in its own archive that no stage conversion
gives us (d11x00 / d70000: scr\\stage7\\s700\\s700, the base where Mission 1's end and Mission 0's d70000 play), so
lp1_demo.py can place them instead of the black void. Python 3 stdlib only.

    python lp1_demo_scenery.py <demo> [--out LP2r | <folder>] [--raw-lightmaps] [--force [--only s700]]
(--force redoes sets that exist, also the stages' own s111_s / s131_*: name yours with --only)

Reads the demo's archive (game\\LP1ref\\nativePC\\ZZPack2\\<demo>.arc, read-only) and writes new files only under
game\\<copy>\\nativePC\\lpc\\ (default game\\LP2):
  lpc\\scr\\stage7\\s700\\*.tex           the set's LP1 textures (lp1_tex.convert, as build_stage / stage_mod do)
  lpc\\scr\\stage7\\s700\\*_lpcbake.tex   LP1's HDR lightmaps baked (rgb * alpha * range, stage_mod.bake_lightmap)
  lpc\\scr\\stage7\\s700\\s700.mod        the model (lp1_mod.convert, scenery MOD v0xC5) + neutral NM / MM / CM / LM
Then `lp1_demo.py build <demo> [--out ...]` finds lpc\\scr\\...\\s700.mod and keeps the uScr record (scenery placed
by the timeline, preloaded with its textures).
"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex, lp1_mod, stage_mod, lp1_demo

B = "\\"
MIRROR_SETS = os.environ.get("LP1DEMO_MIRRORS", "1") == "1"   # Cine9 2026-12-02: 0 = matte mirror materials (old)
# Doors1 2026-12-24: the mirror materials' reflection and light by LP1's formula (lp1_scnshine.apply_mirror); 0 = MIRROR_GAIN (old)
MIRROR_LP1 = os.environ.get("LP1DEMO_MIRROR_LP1", "1") == "1"


def main(argv):
    if not argv:
        print(__doc__)
        return 1
    demo = argv[0]
    copy = "LP2"
    if "--out" in argv:
        copy = argv[argv.index("--out") + 1]
        if not os.path.isabs(copy):
            assert copy != "LP2" and copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z) or a folder"
    raw_lm = "--raw-lightmaps" in argv
    if os.path.isabs(copy):
        # lead 2026-12-22: the merge train's data folder (<copy>\\nativePC\\lpc-train-data, lpc layout), as lp1_demo.py's
        # --out: the files go there, the copy's own nativePC is only read (the mirror cubes)
        out_lpc = os.path.abspath(copy)
        chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
        assert not (out_lpc + os.sep).lower().startswith(chris.lower()), "--out never into game\\LP2"
        root = os.path.dirname(out_lpc)
    else:
        root = os.path.join(mtlib.ROOT, "game", copy, "nativePC")
        out_lpc = os.path.join(root, "lpc")

    def dst(rel):   # "lpc\\..." -> the file's place in the output
        assert rel.lower().startswith("lpc" + B), rel
        return os.path.join(out_lpc, rel[4:])
    src = lp1_demo.Source(demo)
    s = lp1_demo.Sdl9(src.get("event" + B + demo + B + demo, b"SDL\0"))
    tmod = mtlib.lp1_type_id("rModel")
    ttex = mtlib.lp1_type_id("rTexture")
    # the scenery the timeline places: resource fields naming an rModel under scr\
    wanted = []
    for i in s.objects():
        vals, _ = s.field(i, "mpModel")
        for v in vals or []:
            if isinstance(v, tuple) and v[0] == "rModel" and v[1].lower().startswith("scr" + B) and v[1] not in wanted:
                wanted.append(v[1])
    if not wanted:
        print(demo, ": no scenery models in the timeline")
        return 0
    lp1tex = {e.name: e.data for e in src.arc.entries if e.type == ttex}
    only = argv[argv.index("--only") + 1].lower() if "--only" in argv else None   # Room1 2026-12-22: one set by name
    for path in wanted:
        if only and path.split(B)[-1].lower() != only:
            continue
        e = next((x for x in src.arc.entries if x.type == tmod and x.name.lower() == path.lower()), None)
        if e is None:
            print(path, ": not in", src.path)
            continue
        if struct.unpack_from("<H", e.data, 6)[0]:   # Room1 2026-12-24: a prop with bones (d71000 omc702 / omc703)
            print(path, ": has bones: lp1_demo.py build converts it as a model (lpc\\demo\\model)")
            continue
        if os.path.exists(os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc", path + ".mod")) and "--force" not in argv:
            # a stage set the stage converters already made (d11x00 shows s111_s too): theirs stays (lp1_demo uses it)
            print(path, ": converted by the stage pipeline already (game\\LP2\\nativePC\\lpc): left alone")
            continue
        dirrel = "lpc" + B + path.rsplit(B, 1)[0]
        prefix = path.rsplit(B, 1)[0].lower() + B
        # textures of this set (same folder in the archive)
        n = 0
        for name, data in lp1tex.items():
            if not name.lower().startswith(prefix):
                continue
            out, info = lp1_tex.convert(data, name)
            if info["lp2_format"] == lp1_tex.FMT_BGRA8:
                out = stage_mod.bgra_to_bc1(out)
            stage_mod.write(dst("lpc" + B + name + ".tex"), out)
            n += 1
        flat_nm, black_mm, black_cm = dirrel + "\\lpc_flat_NM", dirrel + "\\lpc_black_MM", dirrel + "\\lpc_black_CM"
        white_lm = dirrel + "\\lpc_white_LM"
        stage_mod.write(dst(flat_nm + ".tex"), stage_mod.flat_normal_tex())
        stage_mod.write(dst(black_mm + ".tex"), stage_mod.black_mask_tex())
        # the borrowed area's cube with black faces (its SH kept: the ambient), as stage_mod's lpc_area_CM; with
        # stage_mod.black_cube_tex() (zero SH) s700 never showed
        scr2 = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP2", "nativePC", "arcLp2Xml", "autoArc",
                                      "aArea_1_08_scr.arc"))
        stage_mod.write(dst(black_cm + ".tex"), stage_mod.noreflect_cube_tex(stage_mod.area_cube_tex(scr2)[0]))
        stage_mod.write(dst(white_lm + ".tex"), stage_mod.tex_solid(19, 1, struct.pack("<HHI", 0xFFFF, 0xFFFF, 0)))
        data, rep = lp1_mod.convert(e.data, "lpc\\", flat_nm=flat_nm, black_mm=black_mm, black_cm=black_cm,
                                    white_lm=white_lm)
        mdl = lp1_mod.Lp2Model(data)
        baked, lm7 = 0, []
        if not raw_lm:
            for k, t in enumerate(mdl.textures):
                lp1name = t[4:] if t.lower().startswith("lpc" + B) else t
                if "_LM" not in t.upper() or lp1name not in lp1tex:
                    continue
                srcp = dst(t + ".tex")
                dst_rel = t + "_lpcbake"
                scale = stage_mod.lp1_tex_scale(lp1tex[lp1name])
                stage_mod.write_baked(dst(dst_rel + ".tex"), open(srcp, "rb").read(), scale, None, 0.0)
                lm7.append(dst_rel)
                mdl.textures[k] = dst_rel
                baked += 1
            mdl.tex_raw = None
            data = mdl.encode()
        # Room1 2026-12-22 (d70000 / d11x00: door frames, doors and stools glowing white, a bright blue line on the frames):
        # s700_BM_HQ-01 is an LP1 "_HQ" base map (rgb near white, the picture in alpha, like its lightmaps); read as a
        # plain colour map only the white was left. Baked as rgb * alpha * scale, as stage_mod does for the stages (Tex
        # 2026-11-08). LPC_LIT_HQ=0 = before.
        if stage_mod.LIT_HQ_BASEMAPS:
            lit_hq = {}
            for w, mr in zip(mdl.materials, rep["materials"]):
                t = mdl.textures[w[3] - 1] if w[3] and mr["kind"] != "unlit" else None
                if not t or "_HQ" not in t.upper() or "_LM" in t.upper() or t in lit_hq:
                    continue
                raw = open(dst(t + ".tex"), "rb").read()
                if struct.unpack_from("<I", raw, 0x10)[0] not in (23, 32):
                    continue
                sc = stage_mod.lp1_tex_scale(lp1tex[t[4:]]) if t[4:] in lp1tex else 1.0
                stage_mod.write(dst(t + "_lpcalb.tex"),
                                stage_mod.bake_lightmap(raw[:0x10] + struct.pack("<I", 32) + raw[0x14:], sc))
                lit_hq[t] = t + "_lpcalb"
            if lit_hq:
                mdl.textures = [lit_hq.get(t, t) for t in mdl.textures]
                mdl.tex_raw = None
                data = mdl.encode()
                print("   HQ base maps baked:", ", ".join(sorted(lit_hq)))
        # Cine9 2026-12-02 (m01-CS12): a demo set's mirror materials (LP1 _AM = a uMirror target, d22x00's s222 corridor:
        # mirror512 / b / c / d) get the cube lp1_mirror.py captured at that mirror (lpc\scr\stage2\<set>\lpc_<rt>_CM),
        # LP1's fresnel words and fEnvMapPower, as stage_mod does for s223's floors; skipped while no cube exists.
        st = path.split(B)[2] if path.lower().startswith("scr" + B + "stage") and path.count(B) >= 3 else None
        if st and MIRROR_SETS and "--no-mirrors" not in argv:
            mats1 = lp1_mod.lp1_materials(lp1_mod.lp1_geo.Lp1Model(e.data))
            for mr in rep["materials"]:
                mr["lp1_raw"] = mats1[mr["lp1"]]["raw"]
            mf = stage_mod.mirror_floor_materials(mdl, rep, st.lower(), root)
            for mr in rep["materials"]:
                mr.pop("lp1_raw", None)
            if mf and MIRROR_LP1:
                import lp1_scnshine

                def conv(p):
                    p = dst(p + ".tex")
                    return open(p, "rb").read() if os.path.exists(p) else None
                for d in lp1_scnshine.apply_mirror(mdl, e.data, conv, lambda p: struct.unpack_from("<3f", lp1tex[p], 24) if p in lp1tex
                                                   else (1.0, 1.0, 1.0), flat_nm):
                    print("   mirror material %2d %-12s reflection %.2f -> %.2f, light x %.2f" % d)
            if mf:
                mdl.tex_raw = None
                data = mdl.encode()
                print("   mirrors: %d materials (%s)" % (len(mf), ", ".join(sorted({rt for _, rt, _ in mf}))))
        stage_mod.write(dst("lpc" + B + path + ".mod"), data)
        if lm7:   # Look7 2026-12-22: the BC7 twins (stage_mod.write_baked)
            stage_mod.write_lm7_table(out_lpc, path.replace(B, "_").lower(), lm7, root, dst)
        print("%s: %s.mod (%d textures, %d lightmaps baked, %d materials, %d meshes) -> %s" % (
            demo, "lpc" + B + path, n, baked, len(rep["materials"]), len(rep["meshes"]), copy))
        for k, v in rep["dropped"].items():
            print("   note:", k, v)
    return 0


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
