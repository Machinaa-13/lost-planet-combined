"""LP1's shine on lightmapped scenery: how strongly each spot reflects its own cube (Hive10 2026-12-22, s111-VI24).

LP1 (XfMaterialStandard):       cube x mask x fresnel x _SM x _OM x vertex w x env power (+0x4C)
LP2 (lightmap scenery PS):      cube x mask x fresnel x lightmap.g   x vertex w x env power (word 19)
(notes\\engine\\rendering.md "Mirror floors", "LP1 scenery reflects ..."). We dropped _SM, so the reflection followed our
dim baked lightmap and the template's 0.8: s111's tunnel floors reflected 1.5 x too little, the nest trunk 2.4 x (matte
rock where LP1's looks wet). LP2's vertex w (tangent byte 3) multiplies nothing but this term, so it carries the missing
ratio per vertex:   R = _SM x _OM x w1 x E1 / lightmap.g ;  word 19 = P = the material's 97 % point of R ;  w = R / P.
Only materials whose LP1 material has its own _CM, an _SM and a lightmap.

  python lp1_scnshine.py --stage s111 --out <lpc root>      rewrites the stage's converted .mod files (reads the game's)
stage_mod calls run() for SHINE_STAGES as its last step, so a full rebuild gives the same files."""
import argparse, os, struct, sys
import numpy as np
import lp1_geo, lp1_mod, lp1_tex, lp1_texdec, mtlib

# Doors1 2026-12-23 (lead): off until the s111 look is refitted with it (team/hive11): 9.2 % from LP1 over the stops
# against 7.6 % without, 7 of 20 lp1_look_match views off. LPC_SHINE_STAGES=s111 switches it on.
SHINE_STAGES = set(s for s in os.environ.get("LPC_SHINE_STAGES", "").split(",") if s)
LM_FLOOR = 0.02     # below this lightmap level the ratio is noise
P_MAX = 8.0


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


def apply(mdl, lp1_data, read_tex):
    """Set word 19 and the vertices' w of mdl (lp1_mod.Lp2Model, material i = LP1 material i). read_tex(path) -> bytes of
    a converted texture or None. Returns [(material, base map, P, old power, mean ratio to before)]."""
    m1 = lp1_geo.Lp1Model(lp1_data)
    mats1 = lp1_mod.lp1_materials(m1)
    if len(mats1) != len(mdl.materials):
        raise ValueError("material count LP1 %d vs LP2 %d" % (len(mats1), len(mdl.materials)))
    vb, done, px = bytearray(mdl.vb), [], {}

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
        if sm is None or lm is None:
            continue
        at, uv = [], []
        for me in mdl.meshes:
            if (me["packed"] >> 12) & 0xFFF != i:
                continue
            st, uo = me["stride"], {lp1_mod.VF_LM: 24, lp1_mod.VF_LM_AM: 28}[me["vfmt"]]
            base = me["voff"] + st * (me["vstart"] + me["ibase"])
            for k in range(me["vcount"]):
                at.append(base + st * k + 19)
                uv.append(struct.unpack_from("<2e", vb, base + st * k + uo))
        if not at:
            continue
        at, uv = np.array(at), np.array(uv, float)
        r = sample(sm, uv)[:, 0] * (sample(om, uv)[:, 0] if om is not None else 1.0) * f32(m["raw"][0x4C // 4])
        r = r / np.maximum(sample(lm, uv)[:, 1], LM_FLOOR)
        p = float(min(P_MAX, max(0.01, np.percentile(r, 97))))
        for a, x in zip(at, np.clip(np.round(r / p * 255), 0, 255).astype(int)):
            vb[a] = int(x)
        done.append((i, n1[0].split("\\")[-1], round(p, 3), round(f32(w[19]), 3), round(float(np.minimum(r, p).mean()), 3)))
        w[19] = u32(p)
    mdl.vb = bytes(vb)
    return done


def run(stage, game, out, log=print):
    """Rewrite the stage's converted scenery models from lpc root game into out. Returns {model: [materials]}."""
    import stage_mod
    arc = mtlib.Arc(os.path.join(stage_mod.SRC1, stage + ".arc"))
    static, sky, anim = stage_mod.lp1_scenery(arc, stage)
    by = {e.name.lower(): e for e in arc.entries if e.type == mtlib.lp1_type_id("rModel")}
    rep = {}

    def read(p):
        p = os.path.join(game, p[4:] + ".tex")
        return open(p, "rb").read() if os.path.exists(p) else None
    for wn in static + anim:
        e = by.get(wn.lower())
        src = os.path.join(game, e.name + ".mod") if e else ""
        if not os.path.exists(src):
            continue
        mdl = lp1_mod.Lp2Model(open(src, "rb").read())
        done = apply(mdl, e.data, read)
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
            log("   material %2d %-12s env power %.2f (was %.2f), mean factor over lightmap.g %.2f" % d)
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
