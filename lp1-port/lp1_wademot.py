"""Wayne's LP1 deep-snow walk / run motions as an LP2 motion list for the player (Crumble7, 2026-12-02). Stdlib only.

  python lp1_wademot.py [--out <game>\\nativePC\\lpc] [--dry]        writes <out>\\motion\\lp1_hm00_wade.lmt
  python lp1_wademot.py info                                          the motions, read only

What LP1 does (LostPlanetDX10.exe; notes\\engine\\units-and-characters.md "LP1 deep snow under characters" and
"Deep-snow wading (Crumble7)"): every uHuman's walk / run step builds a 4-layer directional blend from a table of
8 directions x 4 layers (walk uHuman::vfunc_436, run vfunc_437 0x0082FF20). On deep snow (unit +0xB8E bit 3 = Havok
material 1) and not crouched it takes the deep-snow tables instead: walk 0x00BA0810, run 0x00BA0A10. LP2 kept the same
design with its own ids (walk 0x014D6088, run 0x014D6408: uHuman::vfunc_429 / 431) but no deep-snow tables.
    LP1 walk   4  FC/FD  210..219       deep 1A..1C  F6/F7  2AA..2B3
    LP1 run    8  FE/FF  2D0..2D9       deep 1D..1F  F8/F9  2B4..2BD
(0xNN = bank 0 hm00_motion, 0x2NN = bank 2 hm00_02.) This writes ONE LP2 LMT with the deep-snow motions at slots
1A..1F / F6..F9 (bank 0) and AA..BD (bank 2): the DLL (src\\lp1\\lp1_wade.cpp) hangs it on the player's uModel as
bank 0xC, so LP1 0x0NN / 0x2NN = our 0xCNN. Bones / retarget: as lp1_leadermot.py (LP1's human ids 0..20 -> LP2's
0, 2..21; the IK end goals and FK offsets moved from Wayne's LP1 bind (core.arc model\\hm\\hm00\\hm00) onto LP2's
skeleton, which Wayne's mesh is bound to (lp1_char.py "wayne")).
"""
import argparse, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
import mtlib          # noqa: E402
import lp1_lmt        # noqa: E402
import lp1_leadermot as LM   # noqa: E402

GAME_LPC = LM.GAME_LPC
OUT_REL = os.path.join("motion", "lp1_hm00_wade.lmt")
HM00 = r"motion\hm\hm00\hm00_motion"     # LP1 bank 0
HM00_02 = r"motion\hm\hm00\hm00_02"      # LP1 bank 2
WAYNE = r"model\hm\hm00\hm00"
BANK0 = [0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0xF6, 0xF7, 0xF8, 0xF9]
BANK2 = list(range(0xAA, 0xBE))          # LP1 0x2AA..0x2BD


def binds():
    import lp1_char
    d = lp1_char.lp1_resource("core", WAYNE, LM.T_MOD1)
    sk = lp1_char.Lp1Skin(d)
    for i, loc in enumerate(sk.loc):
        if sk.ids[i] in LM.BONE_MAP and max(abs(loc[k] - (1.0 if k in (0, 5, 10) else 0.0)) for k in range(11)) > 1e-4:
            raise ValueError("hm00 bone %d has a rotated bind (the retarget assumes translations only)" % sk.ids[i])
    b1 = {sk.ids[i]: (None if sk.par[i] == 255 else sk.ids[sk.par[i]], tuple(sk.world[i])) for i in range(len(sk.ids))}
    b2 = {bid: tuple(r["world"][12:15]) for bid, r in lp1_char.reference_skeleton().items()}
    return b1, b2


def lists():
    import lp1_char
    m0 = lp1_lmt.load(lp1_char.lp1_resource("m00_s220", HM00, LM.T_LMT))
    m2 = lp1_lmt.load(lp1_char.lp1_resource("m00_s220", HM00_02, LM.T_LMT))
    return m0, m2


def build(raw=False):
    import lmt as lmt2
    m0, m2 = lists()
    slots = [None] * 0x100
    for s in BANK0:
        slots[s] = m0[s]
    for s in BANK2:
        if slots[s] is not None:
            raise ValueError("slot 0x%X twice" % s)
        slots[s] = m2[s]
    while slots and slots[-1] is None:
        slots.pop()
    b1, b2 = (None, None) if raw else binds()
    out = lmt2.LMT()
    n_ok = 0
    for m in slots:
        if m is None:
            out.motions.append(None)
            continue
        n = lmt2.Motion()
        n.frames, n.loop, n.end_trans, n.end_rot = m.frames, m.loop, m.end_trans, m.end_rot
        n.events = [(ids, runs) for ids, runs in m.events] + [(b"\0" * 0x40, []), (b"\0" * 0x40, [])]
        n.src_events = [None] * 4
        n.src_tracks = None
        tracks = m.tracks if raw else LM.retarget(m, b1, b2)
        n.tracks = [t2 for t2 in (lp1_lmt.convert_track(t, m.frames, LM.BONE_MAP, keep_ik=True) for t in tracks) if t2]
        out.motions.append(n)
        n_ok += 1
    return out.save(), ["LP1 %s + %s (m00_s220): %d deep-snow walk / run motions -> %d slots, %s" % (
        HM00, HM00_02, n_ok, len(slots), "raw" if raw else "retargeted from Wayne's LP1 bind onto LP2's skeleton")]


def info():
    m0, m2 = lists()
    for name, ms, idx in (("bank 0", m0, BANK0), ("bank 2", m2, BANK2)):
        for i in idx:
            m = ms[i]
            print("%s 0x%02X: %s" % (name, i, "-" if m is None else "%3d frames, %2d tracks, root %s" % (
                m.frames, len(m.tracks), tuple(round(v, 1) for v in m.end_trans[:3]))))


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("cmd", nargs="?", default="build", choices=("build", "info"))
    ap.add_argument("--out", default=GAME_LPC, help="the copy's nativePC\\lpc (default game\\LP2's)")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--raw", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "info":
        info()
        return 0
    data, rep = build(raw=a.raw)
    for r in rep:
        print(r)
    p = os.path.join(a.out, OUT_REL)
    if a.dry:
        print("dry: %d bytes -> %s" % (len(data), p))
        return 0
    print("%s %s (%d bytes)" % ("wrote" if LM.write(p, data) else "unchanged", p, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
