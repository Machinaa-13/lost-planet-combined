"""The wire pirates' LP1 motion as an LP2 motion list (Pirate2, 2026-12-24). Stdlib only.

  python lp1_wiremot.py [--out <game>\\nativePC\\lpc] [--dry]        writes <out>\\motion\\lp1_hm40.lmt

LP1's pirates of kind 0x20 (s121-s124 groups 54 / 55, s221 21, s413 4) come down on a wire: act (0, 0x45) plays bank 3
motion 0x50 (motion\\hm\\hm40\\hm40_03, 80 frames): they turn to the edge, step 80 cm out (frames 0-33), drop (from 42) and
fire the wire at frame 50 (event bit 0, which the act waits for). LP2 kept the act but its motion 0x350 (hmf8_3000) is
another one, a tumble on the spot without root motion and without the event. This writes LP1's into slot 0x50 of a list the
DLL (src\\lp1\\lp1_odds.cpp) hangs on such a pirate as bank 0xC, so LP1 0x350 = our 0xC50. Bones and retarget as
lp1_leadermot.py, from the bind of LP1's pirate body model\\hm\\hm40\\hm40."""
import argparse, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_leadermot as LM   # noqa: E402
import lp1_lmt               # noqa: E402

SLOTS = (0x50,)
LM.LP1_ARC = "m20_s120"                      # LP1 Mission 2's stage pack
LM.MODEL1 = r"model\hm\hm40\hm40"
HM40 = r"motion\hm\hm40\hm40_03"
OUT_REL = os.path.join("motion", "lp1_hm40.lmt")


def build():
    import lmt as lmt2
    d, arc = LM.lp1_list(HM40)
    src = lp1_lmt.load(d)
    b1, b2 = LM.binds()
    out = lmt2.LMT()
    for i in range(max(SLOTS) + 1):
        m = src[i] if i in SLOTS else None
        if m is None:
            out.motions.append(None)
            continue
        n = lmt2.Motion()
        n.frames, n.loop, n.end_trans, n.end_rot = m.frames, m.loop, m.end_trans, m.end_rot
        n.events = [(ids, runs) for ids, runs in m.events] + [(b"\0" * 0x40, []), (b"\0" * 0x40, [])]
        n.src_events = [None] * 4
        n.src_tracks = None
        n.tracks = [t2 for t2 in (lp1_lmt.convert_track(t, m.frames, LM.BONE_MAP, keep_ik=True)
                                  for t in LM.retarget(m, b1, b2)) if t2]
        out.motions.append(n)
    m = src[SLOTS[0]]
    return out.save(), "LP1 %s (%s) motion 0x%02X: %d frames, root %s, event runs %s" % (
        HM40, arc, SLOTS[0], m.frames, tuple(round(v, 1) for v in m.end_trans[:3]), m.events[0][1])


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=LM.GAME_LPC, help="the copy's nativePC\\lpc (default game\\LP2's)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args(argv)
    data, rep = build()
    print(rep)
    p = os.path.join(a.out, OUT_REL)
    if a.dry:
        print("dry: %d bytes for %s" % (len(data), p))
        return 0
    print("%s %s (%d bytes)" % ("wrote" if LM.write(p, data) else "unchanged", p, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
