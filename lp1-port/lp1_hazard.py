"""LP1 invisible damage zones (uOm8303 mode 4) for our runtime (Odds 2026-11-08). Read by work\\dll\\src\\lp1\\lp1_odds.cpp.

LP1 (LostPlanetDX10.exe): uOm8303 (uOm83XX, no model). userData[1] picks the mode (set-up vfunc_52 0x00887660,
resources vfunc_32 0x00887A90, update vfunc_59 0x00887730): 1 effect 0x600006E + one hit sphere, 2 / 3 effect
0x5000101, 4 = the hit shapes of its collision file (HIT v0x20060531, s124: collision\\om\\om8303\\om8303_s122: 7
capsules in world space) with LP1 attack data 0x00CB2698, re-armed every 30 frames (+0xB9C timer 30.0 - the frame
factor; 1 = 1/30 s). Data 0x00CB2698: +0x00 10 (damage), +0x18 0x133, +0x1C 0x10, +0x28 6 (frames), +0x2C 200.
Measured in game\\LP1m (s124 on Normal difficulty, measured on 2026-11-08): stepping into capsule 4 takes 10 of 1000 life and knocks you out
of it (act 0x0303, about 1-4 m); LP1's own regeneration gives the 10 back within a second.

Writes lpc\\<stage>\\hazards.txt (new file only):
  hazard <n> cls=uOm8303 rec=Om[i] mode=4 period=1.0 damage=10 lifemax=1000 pos=x,y,z
  shape <n> <ax>,<ay>,<az>,<bx>,<by>,<bz>,<r>          (capsule a-b with radius r, world space)

    python lp1_hazard.py [stage ...] [--out <lpc dir>]     (default: s124)
"""
# Odds 2026-11-08
import argparse, hashlib, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_osf, qa_inventory
import lp1_doors as D

DEFAULT_STAGES = ["s124"]
T_HIT1 = None   # matched by name + magic
DATA_0x00CB2698 = dict(damage=10, frames=30)   # LP1 attack data +0x00; re-arm timer 30 frames (vfunc_59)


def records(stage):
    packs = qa_inventory.pack_names(stage)
    osfs, seen = [], set()
    for p in packs:
        for e in mtlib.Arc(os.path.join(D.SRC1, p + ".arc")).entries:
            if e.type == mtlib.lp1_type_id("rObjSet"):
                h = hashlib.md5(e.data).hexdigest()
                if h not in seen:
                    seen.add(h)
                    osfs.append(lp1_osf.read_lp1_osf(e.data))
    fps = lp1_osf.footprints(lp1_osf.pack_stages(packs[0]))
    recs = [r for r in osfs[0]["Om"] if not lp1_osf.is_template(r) and lp1_osf.name_of(r["cls"]) == "uOm8303"]
    return packs, lp1_osf.assign(stage, recs, lambda r: r["pos"], fps)


def capsules(packs):
    for p in packs + ["core"]:
        f = os.path.join(D.SRC1, p + ".arc")
        if not os.path.exists(f):
            continue
        for e in mtlib.Arc(f).entries:
            if e.name.lower().startswith("collision\\om\\om8303\\") and e.data[:4] == b"HIT ":
                magic, ver, n = struct.unpack_from("<4sII", e.data, 0)
                out = []
                for i in range(n):
                    w = struct.unpack_from("<13f", e.data, 12 + 52 * i)
                    out.append(tuple(w[6:12]) + (w[5],))   # a xyz, b xyz, radius (lp1_ak10.py's HIT layout)
                return e.name, out
    return None, []


def convert_stage(stage, out_root, dry=False):
    packs, recs = records(stage)
    rep = dict(stage=stage, hazards=[])
    if not recs:
        return rep
    lines = ["# LP1 invisible damage zones of %s (work\\lp1-port\\lp1_hazard.py, Odds 2026-11-08). Read by work\\dll\\src\\lp1\\lp1_odds.cpp." % stage,
             "# hazard <n> cls= rec= mode= period=<s> damage=<LP1 life> lifemax=<LP1 player life> pos= / shape <n> ax,ay,az,bx,by,bz,r"]
    n = 0
    for r in recs:
        mode = r["userData"][1]
        if mode != 4:
            rep["hazards"].append(dict(rec="Om[%d]" % r["index"], mode=mode, left_out="mode %d (effect only) not ported" % mode))
            continue
        name, caps = capsules(packs)
        if not caps:
            continue
        n += 1
        lines.append("hazard %d cls=uOm8303 rec=Om[%d] mode=4 period=%.4f damage=%d lifemax=1000 pos=%s src=%s" % (
            n, r["index"], DATA_0x00CB2698["frames"] / 30.0, DATA_0x00CB2698["damage"], ",".join("%.1f" % x for x in r["pos"]), name))
        for c in caps:
            lines.append("shape %d %s" % (n, ",".join("%.1f" % x for x in c)))
        rep["hazards"].append(dict(n=n, rec="Om[%d]" % r["index"], pos=r["pos"], shapes=len(caps), src=name))
    if n:
        D.write(os.path.join(out_root, stage, "hazards.txt"), ("\r\n".join(lines) + "\r\n").encode(), dry)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=D.GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    for s in a.stages or DEFAULT_STAGES:
        if os.path.exists(D.STOP):
            print("STOP file found; stopping before", s)
            break
        rep = convert_stage(s, a.out, a.dry)
        print(s, rep["hazards"] or "no uOm8303")


if __name__ == "__main__":
    main()
