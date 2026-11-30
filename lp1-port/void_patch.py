"""Rewrite only the void textures of converted LP1 stages that have no LP1 sky (stage_mod "fog_dome" stages):
lpc_fogsky_BM (LP2's two sky domes) and lpc_backdrop_BM (the backdrop sphere), in LP1's void colour
(stage_mod.void_colour: fog colour x fog density; LP1 clears to black). Tex 2026-11-08. A full stage_mod rebuild
gives the same files; this only saves the rebuild.

  python void_patch.py [--tree <game>\\nativePC\\lpc] [--dry] [stages...]      (default: every fog_dome stage)

Writes new files with os.replace (game copies hard-link these to game\\LP2: never write through a link).
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import stage_mod, env_mod


def patch(tree, stage, dry=False):
    man_p = os.path.join(tree, stage, "manifest_mod.json")
    if not os.path.exists(man_p):
        return "%s: no manifest_mod.json" % stage
    man = json.load(open(man_p))
    if man.get("sky_mode", {}).get("mode") != "fog_dome":
        return "%s: has an LP1 sky (%s): unchanged" % (stage, man.get("sky_mode", {}).get("mode"))
    fc = env_mod.lp1_env(stage)["fog"]["color"]
    vc = stage_mod.void_colour(fc, stage)   # Lumen9 2026-11-29: VOID_BLACK_STAGES
    root = os.path.dirname(tree)
    out = []
    fs = man.get("fog_sky", {}).get("texture")
    if fs:
        out.append((os.path.join(root, fs + ".tex"), stage_mod.fog_sky_tex(vc)))
    bd = man.get("backdrop", {}).get("texture")
    if bd:
        b = stage_mod.srgb_bytes(vc)
        out.append((os.path.join(root, bd + ".tex"), stage_mod.backdrop_tex(b, b)))
    changed = 0
    for path, data in out:
        if os.path.exists(path) and open(path, "rb").read() == data:
            continue
        changed += 1
        if not dry:
            stage_mod.write(path, data)         # tmp + os.replace
    return "%s: fog %s -> void %s (sRGB %s), %d file(s) %s" % (
        stage, [round(x, 3) for x in fc], [round(x, 3) for x in vc[:3]], stage_mod.srgb_bytes(vc), changed,
        "would change" if dry else "written")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--tree", default=os.path.join(stage_mod.mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    stages = a.stages or sorted(d for d in os.listdir(a.tree) if d.startswith("s") and d[1:].isdigit()
                                and os.path.exists(os.path.join(a.tree, d, "manifest_mod.json")))
    for s in stages:
        print(patch(a.tree, s, a.dry))


if __name__ == "__main__":
    main()
