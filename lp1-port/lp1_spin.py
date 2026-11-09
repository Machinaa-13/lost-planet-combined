"""LP1 windmill rotors (uOm8207) for our runtime (Odds 2026-11-08). Read by work\\dll\\src\\lp1\\lp1_odds.cpp.

LP1 (LostPlanetDX10.exe): uOm8207::vfunc_53 0x0087B460 adds 0.2 deg x the frame factor (sPlanetMain +0x68, 1 = 1/30 s)
to the rotor's roll (angle z, about its axle = the model's local z) every frame: 6 deg/s. On its first frame it adds
userData[0] x 19 deg (vfunc +0x14C(0) = userData[0]) to the record's angle. s123 has two (Om[179] / Om[180], the towers
above the arena; userData[0] 0 / 1).

Ours: a scenery uScr can't take a transform (lp1_doors.py "bake"), so each rotor becomes a flipbook: the model baked
into world space at N roll angles over a full turn, and the DLL swaps the uScr's model by the time. The rotor has 4
blades, but they are not alike (90 deg maps 1/3 of the vertices more than 5 cm off and 40 % get other UVs), so a
90 deg loop would pop: 360 deg at 1 deg per frame (360 models of 49 KB per rotor; --step / --period change it). Writes (new files only, never Capcom's):
  lpc\\<stage>\\spin.txt                       spin <n> cls= rec= frames=<path with %03d> nframes= step= rate= start= pos=
  lpc\\<stage>\\spin\\rotor<n>_<k>.mod          rotor n at roll angle(record) + k x step
  lpc\\doors\\<model>\\<model>.mod + textures    the local model (as lp1_doors.py writes it)
lp1_doors.py leaves uOm8207 out (marked edit there), so the rotors are not drawn twice.

    python lp1_spin.py [stage ...] [--step 1] [--period 360] [--out <lpc dir>]     (default: s123)
"""
# Odds 2026-11-08
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_doors as D
import lp1_mod, lp1_tex

SPUN = {"uOm8207": dict(rate=6.0, start_per_ud0=19.0)}   # LP1 0x0087B460: 0.2 deg / frame at 30 fps, ud[0] x 19 deg
DEFAULT_STAGES = ["s123"]


def convert_stage(stage, out_root, step=1.0, period=360.0, dry=False, lm_grey=0.55):
    nat = os.path.dirname(out_root)
    packs, recs = D.lp1_records(stage)
    recs = [(c, r) for c, r in recs if c in SPUN]
    rep = dict(stage=stage, rotors=[], files=[])
    if not recs:
        return rep
    scr = D.stage_scr_dir(stage)
    lines = ["# LP1 turning objects of %s (work\\lp1-port\\lp1_spin.py, Odds 2026-11-08). Read by work\\dll\\src\\lp1\\lp1_odds.cpp." % stage,
             "# spin <n> cls= rec=Om[i] frames=<model path, %03d = frame> nframes=N step=<deg> rate=<deg/s> start=<deg> pos=x,y,z ang=ax,ay,az"]
    models = {}
    n = 0
    for cls, r in recs:
        mname = cls[1:].lower()
        if mname not in models:
            e = D.find_entry(packs, "model\\om\\%s\\%s" % (mname, mname), D.T_MODEL1)
            if e is None:
                raise ValueError("%s: model of %s not found in %s" % (stage, cls, packs))
            lm = "lpc\\doors\\%s\\lpc_door_LM" % mname
            cm = (scr + "\\lpc_area_CM") if scr else None
            flat_nm = (scr + "\\lpc_flat_NM") if scr else None
            black_mm = (scr + "\\lpc_black_MM") if scr else None
            data, mrep = D.convert_model(e.data, "lpc\\", lm, cm, flat_nm, black_mm)
            mpath = "lpc\\doors\\%s\\%s" % (mname, mname)
            D.write(os.path.join(nat, mpath + ".mod"), data, dry)
            D.write(os.path.join(nat, lm + ".tex"), D.grey_lm_tex(lm_grey), dry)
            rep["files"] += [mpath + ".mod", lm + ".tex"]
            for t in mrep["textures"]:   # the same texture handling as lp1_doors.convert_stage
                if not t.startswith("lpc\\model\\"):
                    continue
                te = D.find_entry(packs, t[4:], D.T_TEX1)
                if te is None:
                    continue
                tdata, info = lp1_tex.convert(te.data, te.name)
                tag = lp1_mod.slot_tag(t)
                if tag in (1, 2):
                    tdata, how = D.fix_format(tdata, "NM" if tag == 1 else "MM")
                D.write(os.path.join(nat, t + ".tex"), tdata, dry)
                rep["files"].append(t + ".tex")
            models[mname] = data
        data = models[mname]
        nframes = max(1, int(round(period / step)))
        n += 1
        ang = list(r["angle"][:3])
        spec = SPUN[cls]
        prefix = "lpc\\%s\\spin\\rotor%d_" % (stage, n)
        for k in range(nframes):
            a = [ang[0], ang[1], ang[2] + k * period / nframes]
            path = prefix + "%03d" % k
            D.write(os.path.join(nat, path + ".mod"), D.bake(data, D.lp1_matrix(r["pos"], a)), dry)
        rep["files"].append(prefix + "000..%03d.mod" % (nframes - 1))
        start = r["userData"][0] * spec["start_per_ud0"]
        f = lambda v: ",".join("%.1f" % x for x in v)
        lines.append("spin %d cls=%s rec=Om[%d] frames=%s%%03d nframes=%d step=%.4f rate=%.3f start=%.3f pos=%s ang=%s" % (
            n, cls, r["index"], prefix, nframes, period / nframes, spec["rate"], start, f(r["pos"]), f(ang)))
        rep["rotors"].append(dict(n=n, cls=cls, rec="Om[%d]" % r["index"], pos=[round(x, 1) for x in r["pos"]], angle=ang,
                                  userData=r["userData"][:4], period=period, nframes=nframes, start=start, frames=prefix))
    D.write(os.path.join(out_root, stage, "spin.txt"), ("\r\n".join(lines) + "\r\n").encode(), dry)
    D.write(os.path.join(out_root, stage, "spin_report.json"), json.dumps(rep, indent=1, default=str).encode(), dry)
    rep["files"].append("lpc\\%s\\spin.txt" % stage)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=D.GAME_LPC)
    ap.add_argument("--step", type=float, default=1.0, help="degrees between flipbook frames")
    ap.add_argument("--period", type=float, default=360.0, help="degrees after which the frames repeat (90 = 4 blades, pops)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    for s in a.stages or DEFAULT_STAGES:
        if os.path.exists(D.STOP):
            print("STOP file found; stopping before", s)
            break
        rep = convert_stage(s, a.out, a.step, a.period, a.dry)
        for r in rep["rotors"]:
            print("%s spin %d %s %s at %s angle %s: period %.0f deg, %d frames, start %.0f deg" % (
                s, r["n"], r["cls"], r["rec"], r["pos"], r["angle"], r["period"], r["nframes"], r["start"]))
        if not rep["rotors"]:
            print("%s: no turning objects" % s)


if __name__ == "__main__":
    main()
