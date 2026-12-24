"""LP1's shine on lightmapped scenery: how strongly each spot reflects its own cube (Hive10 2026-12-22, s111-VI24).

LP1 (XfMaterialStandard):       cube x mask x fresnel x _SM x _OM x env power (+0x4C)
LP2 (lightmap scenery PS):      cube x mask x fresnel x L.g x vertex w x fEnvMapPower (word 19),  L = lightmap x scale (words 20..22)
(RenderDoc, PS 73f2bde00811ac61.) We dropped _SM and LP1's power, so the wet rock looked matte (the nest trunk 2.5 x too
little). _SM is nearly the same picture as the lightmap (correlation 0.7-0.99 per material), so one strength per material does it:
  word 19 = P = sum(_SM x _OM x E1) / sum(L.g)   over the material's vertices (a least-squares fit was no better: 7.0 %, below).
The light under it was too strong: words 20..22 were a601's 1.2 on top of LP1's own scale (already in the bake). Now they
bring the baked lightmap to LP1's level: sum(LM.rgb x LM.a x range x LP1's scale) / sum(baked) = 1.01-1.08, and 1.17 / 1.30
on s111_p, whose light the bake clips at 1. LP1's _OM on the light is left out as before (with it: 9.2 %).
Mean distance to LP1's luma over the 20 look views (2026-12-23): matte 8.4 %, shine at 1.2 13.0 %, shine at LP1's level 5.7 %.
The first version (12-22) put the ratio per vertex into w: wrong, w multiplies base map x light too (the PS's line 51), so rock
with a weak _SM went dark (s111 9.2 % from LP1 over the 20 look views against 7.6 % without it).
Only materials whose LP1 material has its own _CM, an _SM and a lightmap.

  python lp1_scnshine.py --stage s111 --out <lpc root>      rewrites the stage's converted .mod files (reads the game's)
stage_mod calls run() for SHINE_STAGES as its last step, so a full rebuild gives the same files."""
import argparse, os, struct, sys
import numpy as np
import lp1_geo, lp1_mod, lp1_tex, lp1_texdec, mtlib

SHINE_STAGES = set(s for s in os.environ.get("LPC_SHINE_STAGES", "s111").split(",") if s)
P_MAX = 4.0


def f32(u):
    return struct.unpack("<f", struct.pack("<I", u))[0]


def u32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def pixels(t):
    """LP2 TEX bytes -> float array h x w x 4 (0..1)."""
    b, c, f, off = struct.unpack_from("<IIII", t, 8)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    bc1 = f in (19, 20, 25, 26, 30, 41)
    n = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * (8 if bc1 else 16)
    return np.frombuffer(bytes(lp1_texdec.decode(19 if bc1 else 23, w, h, t[off:off + n])), np.uint8).reshape(h, w, 4) / 255.0


def sample(px, uv):
    """bilinear, wrapped"""
    h, w = px.shape[:2]
    x, y = uv[:, 0] * w - 0.5, uv[:, 1] * h - 0.5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    g = lambda yy, xx: px[yy % h, xx % w]
    return ((g(y0, x0) * (1 - fx) + g(y0, x0 + 1) * fx) * (1 - fy)
            + (g(y0 + 1, x0) * (1 - fx) + g(y0 + 1, x0 + 1) * fx) * fy)


def apply(mdl, lp1_data, read_tex, lm_range):
    """Set words 19 (shine) and 20..22 (light level) of mdl (lp1_mod.Lp2Model, material i = LP1 material i). read_tex(path) -> bytes of
    a converted texture or None; lm_range(LP1 path) = that lightmap's own range. Returns [(material, base map, P, light level, old power)]."""
    m1 = lp1_geo.Lp1Model(lp1_data)
    mats1 = lp1_mod.lp1_materials(m1)
    if len(mats1) != len(mdl.materials):
        raise ValueError("material count LP1 %d vs LP2 %d" % (len(mats1), len(mdl.materials)))
    done, px = [], {}

    def tex(p):
        if p not in px:
            t = read_tex(p)
            px[p] = pixels(t) if t else None
        return px[p]

    for i, (w, m) in enumerate(zip(mdl.materials, mats1)):
        n1 = lp1_mod.fix_slots([m1.textures[k - 1] if k else None for k in m["slots"]])
        n1 += [None] * (9 - len(n1))
        if not n1[lp1_mod.SLOT_CM] or not n1[lp1_mod.SLOT_SM] or not n1[lp1_mod.SLOT_LM] or not w[3 + lp1_mod.SLOT_LM]:
            continue
        sm, om = tex("lpc\\" + n1[lp1_mod.SLOT_SM]), tex("lpc\\" + n1[8]) if n1[8] else None
        lm = tex(mdl.textures[w[3 + lp1_mod.SLOT_LM] - 1])
        lm1 = tex("lpc\\" + n1[lp1_mod.SLOT_LM])
        if sm is None or lm is None or lm1 is None:
            continue
        uv = []
        for me in mdl.meshes:
            if (me["packed"] >> 12) & 0xFFF != i:
                continue
            st, uo = me["stride"], {lp1_mod.VF_LM: 24, lp1_mod.VF_LM_AM: 28}[me["vfmt"]]
            base = me["voff"] + st * (me["vstart"] + me["ibase"])
            for k in range(me["vcount"]):
                uv.append(struct.unpack_from("<2e", mdl.vb, base + st * k + uo))
        if not uv:
            continue
        uv = np.array(uv, float)
        r = sample(sm, uv)[:, 0] * (sample(om, uv)[:, 0] if om is not None else 1.0) * f32(m["raw"][0x4C // 4])
        t, l = sample(lm1, uv), sample(lm, uv)[:, :3]
        have = l.sum(0)
        t = (t[:, :3] * t[:, 3:4]).sum(0) * lm_range(n1[lp1_mod.SLOT_LM])
        k = [float(max(1.0, t[c] * f32(m["raw"][20 + c]) / max(1e-6, have[c]))) for c in range(3)]   # >= 1: point lights are baked in too
        p = float(min(P_MAX, r.sum() / max(1e-3, have[1] * k[1])))
        done.append((i, n1[0].split("\\")[-1], round(p, 3), round(k[1], 3), round(f32(w[19]), 3)))
        w[19:23] = [u32(p)] + [u32(x) for x in k]
    return done


def run(stage, game, out, log=print):
    """Rewrite the stage's converted scenery models from lpc root game into out. Returns {model: [materials]}."""
    import stage_mod
    arc = mtlib.Arc(os.path.join(stage_mod.SRC1, stage + ".arc"))
    static, sky, anim = stage_mod.lp1_scenery(arc, stage)
    by = {e.name.lower(): e for e in arc.entries if e.type == mtlib.lp1_type_id("rModel")}
    texs = {e.name.lower(): e for e in arc.entries}
    rep = {}

    def lm_range(p):
        return stage_mod.lp1_tex_scale(texs[p.lower()].data)

    def read(p):
        p = os.path.join(game, p[4:] + ".tex")
        return open(p, "rb").read() if os.path.exists(p) else None
    for wn in static + anim:
        e = by.get(wn.lower())
        src = os.path.join(game, e.name + ".mod") if e else ""
        if not os.path.exists(src):
            continue
        mdl = lp1_mod.Lp2Model(open(src, "rb").read())
        done = apply(mdl, e.data, read, lm_range)
        if not done:
            continue
        mdl.tex_raw = None
        dst = os.path.join(out, e.name + ".mod")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.exists(dst):
            os.remove(dst)      # pool copies hold hard links: never write one in place
        open(dst, "wb").write(mdl.encode())
        rep[e.name] = done
        log(e.name)
        for d in done:
            log("   material %2d %-12s env power %.2f light x %.2f (env power was %.2f)" % d)
    return rep


def main():
    import stage_mod
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s111")
    ap.add_argument("--game", default=stage_mod.GAME_LPC, help="lpc root to read the converted files from")
    ap.add_argument("--out", default=stage_mod.GAME_LPC)
    a = ap.parse_args()
    run(a.stage, a.game, a.out)


if __name__ == "__main__":
    main()
