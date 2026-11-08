# Blend 2026-11-07
"""Refresh already-converted LP1 scenery models with the _AM layer uv fix (lp1_mod.AM_UV_STREAM2) without a full
stage rebuild: only the vertex buffer changes (the uv2 of lightmap_am vertices), so textures, baked lightmaps,
materials and everything else stay byte-identical.

  python am_uv_patch.py --tree <nativePC\\lpc root> s104 s102 ...   [--dry]

For every model listed in <tree>\\<stage>\\manifest_mod.json: converts the LP1 model twice (old uv / stream-2 uv, same
arguments stage_mod uses), checks that the old conversion's vertex buffer equals the file's (else the file was built
with other options: skipped, rebuild the stage with stage_mod / convert_all instead), and writes the file with the new
vertex buffer (atomic replace: a new file, so hard-linked game copies keep theirs until relink.py).
"""
import argparse, json, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtlib, lp1_mod


def write(path, data):
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tree", required=True, help="nativePC\\lpc folder of the game copy to patch")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("stages", nargs="+")
    a = ap.parse_args()
    total = 0
    for st in a.stages:
        man = json.load(open(os.path.join(a.tree, st, "manifest_mod.json")))
        arc = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", st + ".arc"))
        by = {e.name.lower(): e for e in arc.entries if e.type == mtlib.lp1_type_id("rModel")}
        soft = man.get("soft_alpha") or {}
        stats = dict(patched=0, unchanged=0, skipped=[], meshes=0)
        for mm in man["models"]:
            e = by.get(mm["lp1"].lower())
            dst = os.path.join(os.path.dirname(a.tree), mm["lp2"] + ".mod")
            if not e or not os.path.exists(dst):
                stats["skipped"].append((mm["lp1"], "missing"))
                continue
            kw = dict(flat_nm="f", black_mm="m", black_cm="c", white_lm="w", soft_alpha=soft,
                      lp1_lod=e.name.lower() in getattr(__import__("stage_mod"), "LP1_LOD_MODELS", set()) or None)
            old, _ = lp1_mod.convert(e.data, "lpc\\", am_uv_stream2=False, **kw)
            new, rep = lp1_mod.convert(e.data, "lpc\\", am_uv_stream2=True, **kw)
            cur = open(dst, "rb").read()
            m_cur, m_old, m_new = lp1_mod.Lp2Model(cur), lp1_mod.Lp2Model(old), lp1_mod.Lp2Model(new)
            if m_old.vb == m_new.vb:
                stats["unchanged"] += 1
                continue
            if m_cur.vb not in (m_old.vb, m_new.vb) or len(m_cur.meshes) != len(m_old.meshes):
                stats["skipped"].append((mm["lp1"], "file built with other options"))
                continue
            if m_cur.vb == m_new.vb:
                stats["unchanged"] += 1
                continue
            o_vb = struct.unpack_from("<I", cur, 0x34)[0]
            out = cur[:o_vb] + m_new.vb + cur[o_vb + len(m_new.vb):]
            assert lp1_mod.Lp2Model(out).vb == m_new.vb
            stats["patched"] += 1
            stats["meshes"] += rep["dropped"].get("_AM layer uv from LP1's second vertex stream (was the +24 uv)", 0)
            if not a.dry:
                write(dst, out)
        total += stats["meshes"]
        print(st, "models patched %d, unchanged %d, AM meshes %d" % (stats["patched"], stats["unchanged"],
                                                                     stats["meshes"]),
              "skipped %s" % stats["skipped"] if stats["skipped"] else "", "(dry)" if a.dry else "")
    print("total AM meshes", total)


if __name__ == "__main__":
    main()
