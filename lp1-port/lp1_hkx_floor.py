"""Rebuild only an LP1 stage's area Havok floor (lpc\\havokdata\\hav<stage>.hkx) from LP1's own havokdata mesh + MOPP.

Lead 2026-11-26. Same output as build_stage.py's default (--hkx-lp1, Map's lp1_mopp.py) without redoing the whole
stage (textures, models, collision), so an install can switch a stage's floor without rerunning env_mod / lp1_doors.

  python lp1-port/lp1_hkx_floor.py s223 s104 s111 [--out <lpc folder>]
"""
import argparse, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mtlib, lp1_hkx, lp1_mopp

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="+")
    ap.add_argument("--out", default=GAME_LPC)
    a = ap.parse_args()
    for s in a.stages:
        hkx, (hv, ht, _, code) = lp1_mopp.from_hav(lp1_mopp.lp1_hav(s))
        chk = lp1_hkx.check(hkx)
        if chk["bad"]:
            raise RuntimeError("%s hkx: %s" % (s, chk["bad"][:3]))
        path = os.path.join(a.out, "havokdata", "hav%s.hkx" % s)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = path + ".tmp"
        with open(tmp, "wb") as f:
            f.write(hkx)
        os.replace(tmp, path)
        print("%s: %s (%d bytes, %d triangles, %d vertices, MOPP %d bytes)" % (s, path, len(hkx), len(ht), len(hv), len(code)))


if __name__ == "__main__":
    main()
