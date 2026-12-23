r"""s111 boss arena looks as LP1 (Hive2, 2026-11-24): LP1's skin for the falling rocks of uAk40's rock rain and their
fragments, and (switched off by default) LP1's skin for the boss / its ice carcass. Python 3 stdlib only.

    python lp1_boss.py [--out <game copy>\nativePC] [--dry]          (default: game\LP2\nativePC)

What LP1 shows (game\LP1r, work\scratch\hive2\lp1b\rocks.jpg): LP1's uAk40 runs the same rock rain as LP2's uAk15
(LP1 uAk15 slot 466 0x007A3370 = LP2 uAk15::vfunc_485 0x00A74450: uOm862e, 50 m up, around (-280, -33600), every 30
frames while it crawls on the ceiling), but LP1's rocks are tan boulders; ours were LP2's grey rock.
LP2's lp1_units.arc carries LP2's own om862e / om4023 / ak15 models: the SAME meshes as LP1's (28 / 68 / 30 meshes,
same vertex counts, same texture names), with LP2's lower-resolution copies of the same textures (same average colour).
The colour difference is the skin: LP1's uOm862e draw (slot 19, 0x008DD320) swaps in its resource slot 6,
model\om\om862e\om8633_BM-00 (a tan rock skin), when userData[3] != 0, and the rain's spawn record (LP1 0x007A3370)
sets userData[3] = 1. LP2's uOm862e loads that texture too (vfunc_41 0x00D560C0, +0x2088) but never draws with it.
s111 has no placed uOm862e (all its rocks are the rain); s104's 11 placed rocks have userData[3] 0 (grey, as ours).
  lpc\boss\redirect_s111.txt        s111 only (lp1_redirect.cpp loads lpc\boss\redirect_<stage>.txt after the stage's
                                    tables): om862e-00_BM -> LP1's om8633_BM-00, NM / MM / om8633_BM -> LP1's
                                    ([LP1Test] BossLp1Rocks=1, default on)
  lpc\boss\redirect_lp1_skin.txt    Model\Ak\ak15\ak15_BM/NM/MM/TM-00 (uAk40 itself and its ice carcass uOm4023)
                                    -> LP1's ([LP1Test] BossLp1Skin, default 0: Akfix owns the boss's sac colour)
Textures through lp1_ak10_model.convert_texture (LP1 TEX -> LP2, colour-format BM, flat NM when LP1's isn't a DXT5
normal map). New files only (lpc\boss\), written through temp file + rename; never Capcom's.
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_ak10_model as A  # noqa: E402

B = chr(92)
T = chr(9)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
STOP = os.path.join(mtlib.WORK, "STOP")
ARC1 = "m10_s110"       # LP1 Mission 1 pack with uAk40 (ak15, om862e, om4023)
T_TEX1 = mtlib.lp1_type_id("rTexture")


def P(*parts):
    return B.join(parts)


ROCK = P("model", "om", "om862e")
EGG = P("model", "om", "om860f")
# Hive8 2026-12-22 (parity s111-VI04, the eggs uOm860f): no bake. Map111's BM x (1.2 + 1.4 TM) + warm term made up for a
# quarter of LP1's sun, half its hemisphere (Doors1 put LP1's values back) and for LP2's own egg effect
# (act_om8612_and_egglight: an orange halo + a dark card facing the camera), which lp1_fxtwin.py now swaps for LP1's
# om861002. With LP1's light, LP1's _BM / _MM as they are and LP1's material words 16..22 (EGG_MODEL below) the eggs
# measure LP1 144 / 101 / 59, ours 159 / 113 / 72 at r15 and 128 / 85 / 42, ours 137 / 93 / 55 at r11.
EGG_MODEL = P(EGG, "om860f")
BAKE = {# Map111 2026-12-02 (parity s111-VI06, the bridge / chamber nests uAk0D = LP1's ak0d via lp1_akrid.py; source
        # pack m10_s100, lp1_akrid.ARC1). Hive7 2026-12-22 (s111-OB04): the old bake (1 + 1.6 TM) x (1, 0.62, 0.55) made
        # the ring red against LP2's orange glow and the hair black. lp1_akglow.cpp now gives the nests LP1's own glow
        # ([LP1Test] NestGlowLp1), so the bake is the albedo lifted for s111's dark look curve, a touch redder where the
        # glow map is and less blue. Fitted on real LP1 at b02 / a_nests / r11 (work\scratch\hive6\nest_final.jpg).
        "nest": dict(arc="m10_s100", bm=P("model", "ak", "ak0d", "ak0d_BM-00"), tm=P("model", "ak", "ak0d", "ak0d_TM-00"),
                     kd=6.0, kt=(1.0, 0.0, 0.0), mul=(1.0, 1.0, 0.85))}
AK15 = P("model", "ak", "ak15")
# table -> (what, switch, [(texture path the LP2 model names, LP1 texture to use or None = the same path)])
GROUPS = {
    "redirect_s111.txt": ("s111: uAk40's rock rain (uOm862e userData[3] 1 -> LP1's om8633 skin) and its fragments",
                          "BossLp1Rocks=1",
                          [(P(ROCK, "om862e-00_BM"), P(ROCK, "om8633_BM-00")), (P(ROCK, "om862e-00_NM"), None),
                           (P(ROCK, "om862e-00_MM"), None), (P(ROCK, "om8633_BM-00"), None),
                           # Map111 2026-12-02: the eggs uOm860f (LP2's own class + model); Hive8 2026-12-22: LP1's _BM as it is
                           (P(EGG, "om860f_BM-00"), None), (P(EGG, "om860f_MM-00"), None),
                           (P("lpc", "akrid", "ak0d_BM-00"), "bake:nest")]),
    "redirect_lp1_skin.txt": ("uAk40 (model ak15) and its ice carcass uOm4023: LP1's skin", "BossLp1Skin=1 (default 0)",
                              [(P(AK15, "ak15_BM-00"), None), (P(AK15, "ak15_NM-00"), None),
                               (P(AK15, "ak15_MM-00"), None), (P(AK15, "ak15_TM-00"), None)]),
}
LP2_CASE = {P("model", "ak", "ak15") + B: P("Model", "Ak", "ak15") + B}   # LP2's ak15 model names its textures so


def lp1_tex(arc, path):
    for e in mtlib.Arc(os.path.join(SRC1, arc + ".arc")).entries:
        if e.type == T_TEX1 and e.name.lower() == path.lower():
            return e.data
    return None


def bake_tm(bm_tex, tm_tex, b):
    """Map111 2026-12-02: LP2 TEX _BM x (kd + kt x _TM grey) x mul + add -> an LP2 TEX with mips (see BAKE). A BC1 base
    map stays BC1; a BC3 one (alpha-tested hair / cut-outs, ak0d) stays BC3 with its alpha."""
    import struct, lp1_texdec, dev_room
    def dec(t):
        a, bb, c, f = struct.unpack_from("<IIII", t, 4)
        w, h = (bb >> 17) & 0x1FFF, c & 0x1FFF
        return w, h, f, lp1_texdec.decode(19 if f in (19, 25) else 23, w, h, t[struct.unpack_from("<I", t, 0x14)[0]:])
    w, h, fmt, bm = dec(bm_tex)
    tw, th, _, tm = dec(tm_tex)
    add = b.get("add", (0, 0, 0))   # LP1's warm specular / blue hemisphere: the egg's highlights are gold, not red
    mul = b.get("mul", (1.0, 1.0, 1.0))
    kt = b["kt"] if isinstance(b["kt"], tuple) else (b["kt"],) * 3   # Hive7: per channel

    def px(x, y):
        o = (y * w + x) * 4
        to = ((y * th // h) * tw + x * tw // w) * 4
        t = (tm[to] + tm[to + 1] + tm[to + 2]) / 765.0
        k = [b["kd"] + g * t for g in kt]
        return tuple(max(0, min(255, int(bm[o + i] * k[i] * mul[i] + add[i] * (0.4 + 0.6 * t) + 0.5))) for i in range(3))
    if fmt in (19, 25):
        return dev_room.tex_bc1(w, h, px, fmt=19, group=1)
    cur = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            o = (y * w + x) * 4
            cur[o:o + 3] = bytes(px(x, y))
            cur[o + 3] = bm[o + 3]
    a0, b0, c0, f0 = struct.unpack_from("<IIII", bm_tex, 4)
    nm = (b0 >> 4) & 31
    levels, lw, lh = [], w, h
    while True:
        levels.append(lp1_texdec.encode_dxt5(lw, lh, bytes(cur)))
        if len(levels) >= nm or lw <= 32 or lh <= 32:
            break
        nw, nh = lw // 2, lh // 2
        nx = bytearray(nw * nh * 4)
        for y in range(nh):
            for x in range(nw):
                for k in range(4):
                    i0 = ((2 * y) * lw + 2 * x) * 4 + k
                    i1 = i0 + lw * 4
                    nx[(y * nw + x) * 4 + k] = (cur[i0] + cur[i0 + 4] + cur[i1] + cur[i1 + 4] + 2) // 4
        cur, lw, lh = nx, nw, nh
    hdr = bm_tex[:8] + struct.pack("<I", (b0 & ~(31 << 4)) | (len(levels) << 4)) + bm_tex[12:20]
    start = len(hdr) + 4 * len(levels)
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return hdr + bytes(table) + bytes(body)


def write(path, data, dry):
    if dry:
        return False
    if os.path.exists(path) and open(path, "rb").read() == data:
        return False
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    return True


def egg_model():
    """Hive8 2026-12-22: LP2's om860f with LP1's own material words 16..22 (fresnel, bias, power, env, glow scale)."""
    import glob, struct, lp1_akspec as K
    m1 = lp1_res_model(EGG_MODEL)
    m2 = None
    for p in sorted(glob.glob(os.path.join(K.AUTOARC, "uOm860f*.arc"))):
        for n, d in K.arc_find(p, lambda t, n: t == K.T_MOD2 and n.lower() == EGG_MODEL).items():
            m2 = m2 or d
    if not m1 or not m2:
        print("egg model: not found in LP1 or LP2, LP2's stays")
        return None
    words = next(w[16:23] for w in K.lp1_char.Lp1Skin(m1).mats if K.lit(w))
    d = bytearray(m2)
    hdr = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    for i in range(hdr[3]):
        struct.pack_into("<7I", d, hdr[12] + 64 * hdr[8] + 0xA0 * i + 64, *words)
    return bytes(d)


def lp1_res_model(path):
    for e in mtlib.Arc(os.path.join(SRC1, ARC1 + ".arc")).entries:
        if e.type == mtlib.lp1_type_id("rModel") and e.name.lower() == path.lower():
            return e.data
    return None


def build(native, dry=False):
    # Map111 2026-12-02: --out may also name an lpc folder itself (the merge train's --out <copy>\nativePC\lpc-train-data,
    # install.py's lpc): then files go to <out>\boss\..., else to <out>\lpc\boss\... as before
    if os.path.basename(os.path.normpath(native)).lower().startswith("lpc"):
        lpc_root = native
        join = lambda rel: os.path.join(lpc_root, rel[4:] if rel.lower().startswith("lpc" + B) else rel)
    else:
        join = lambda rel: os.path.join(native, rel)
    out = join(P("lpc", "boss"))
    rep = dict(tables={}, textures={})
    for table, (what, switch, paths) in GROUPS.items():
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", table)
            break
        lines = ["# %s (Hive2, work\\lp1-port\\lp1_boss.py). Loaded by src\\lp1_redirect.cpp /" % what,
                 "# src\\lp1\\lp1_boss.cpp ([LP1Test] %s): LP1 stages only. Generated from the player's own LP1 files:" % switch,
                 "# never commit."]
        for p, use in paths:
            bake = None
            if use and use.startswith("bake:"):   # Map111 2026-12-02
                bake, use = BAKE[use[5:]], None
            src_path = (bake or {}).get("bm") or use or p
            src = lp1_tex((bake or {}).get("arc", ARC1), src_path)
            if src is None:
                rep["textures"][p] = "missing in %s.arc" % ARC1
                continue
            base = src_path.split(B)[-1]
            data, note = A.convert_texture(src, base)
            if bake:   # Map111 2026-12-02
                data = bake_tm(data, A.convert_texture(lp1_tex(bake.get("arc", ARC1), bake["tm"]), bake["tm"].split(B)[-1])[0], bake)
                note = note + ["baked BM x (%g + %s x TM) + %s" % (bake["kd"], bake["kt"], bake.get("add"))]
            ours = P("lpc", "boss", base)
            changed = write(join(ours + ".tex"), data, dry)
            lp2 = p
            for k, v in LP2_CASE.items():
                if lp2.lower().startswith(k.lower()):
                    lp2 = v + lp2[len(k):]
            lines.append(T.join(("rTexture", lp2, ours)))
            if lp2 != p:
                lines.append(T.join(("rTexture", p, ours)))
            rep["textures"][p] = dict(lp1=src_path, ours=ours, bytes=len(data), notes=note, changed=changed)
        if table == "redirect_s111.txt":
            d = egg_model()
            if d:
                write(join(P("lpc", "boss", "om860f.mod")), d, dry)
                lines.append(T.join(("rModel", EGG_MODEL, P("lpc", "boss", "om860f"))))
                rep["egg_model"] = len(d)
        write(os.path.join(out, table), (chr(10).join(lines) + chr(10)).encode(), dry)
        rep["tables"][table] = len(lines) - 3
    write(os.path.join(out, "boss.json"), json.dumps(rep, indent=1).encode(), dry)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC"),
                    help="a game copy's nativePC (default game\\LP2\\nativePC)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    print(json.dumps(build(a.out, a.dry), indent=1))


if __name__ == "__main__":
    main()
