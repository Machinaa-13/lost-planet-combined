"""LP1's VS entry motions for LP1 stages (Board2, 2026-11-26). Python 3 stdlib only.

python lp1_vsboard.py --out <game copy>\\nativePC\\lpc [--dry]
  (--out is required and never game\\LP2 by itself: the lead runs it into game\\LP2 at install.)

Reads the player's own LP1 files (source-files\\LP1 copies of core.arc and m00_s220.arc, else game\\LP1ref\\nativePC):
  core.arc      motion\\hm\\hmE0\\hmE0     LP1's human VS motions (Wayne's motion bank 8: LP1 FUN_0082EE70)
  m00_s220.arc  motion\\vs\\vs00\\vs00_mot LP1's vs00 / vs08 motions (uVs00 and uVs08 both load it)
and writes (new files only):
  lpc\\motion\\lp1_vsride_hm.lmt   LP1 hmE0 slots 0x0D / 0x0E / 0x13 / 0x72 / 0x74 (the climb into a VS: LP1 uVs00
                                  0x007CE980 -> 0x872 (0x874 when the VS's +0xEB8 is 2), uVs04 / uVs05 0x007ECAA0 ->
                                  0x80D / 0x80E by the side you come from, 0x813), on LP2's human bone IDs:
                                  LP1 0 -> 0 (hips: LP2's centre, both halves hang from it), LP1 1..20 -> 2..21
                                  (Kin's lp1_char map), plus a constant identity rotation on LP2 bone 1 (lower body),
                                  LP1's extra bones (21+) dropped. LP1's IK goal tracks and joint types are kept: LP2's
                                  binder (uModel::bindMotionTracks 0x004F1850) knows LP1's types 5..8 (arms 5 / 6,
                                  legs 7 / 8: chain = the goal's bone + the next two IDs), so the hands and feet follow
                                  LP1's goals on our skeleton.
  lpc\\motion\\lp1_vspark_vs.lmt   LP1 vs00_mot slots 0x74 / 0x75 (parked + the hood closing during the entry, then the
                                  VS's own 0x0105 settle), bone IDs kept (lp1_vs08.py puts LP1's VS mesh on LP2 vs00's
                                  skeleton by the same IDs), IK goals kept.
The DLL (src\\lp1\\lp1_vspilot.cpp) puts them in motion bank 0xD of your character / the LP1 stage uVs00 and plays
them instead of LP2's bank-4 ride motions / LP2's vs00 0x74 / 0x75 ([LP1Test] VsPilotLp1, VsParkPoseLp1).
"""
import argparse, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
import mtlib, lp1_lmt
import lmt as lmt2
import lp1_char as K

B = chr(92)
HM_SLOTS = (0x0D, 0x0E, 0x13, 0x72, 0x74)
VS_SLOTS = (0x74, 0x75)
SOURCES = [os.path.join(mtlib.ROOT, "source-files", "LP1"),
           os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2"),
           os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack1")]


def lp1_entry(arc, name):
    for base in SOURCES:
        p = os.path.join(base, arc)
        if os.path.exists(p):
            for e in mtlib.Arc(p).entries:
                if e.name.lower() == name.lower():
                    return e.data
    raise FileNotFoundError("%s:%s (looked in %s)" % (arc, name, "; ".join(SOURCES)))


def human_bone_map():
    m = {0: 0}
    for b in range(1, 21):
        m[b] = b + 1
    return m


def lp2_list(arc_rel, name):
    """An LP2 motion list from the player's LP2 install (lp1_char._lp2_file: game/LP2, else the Steam folder)."""
    return lmt2.LMT(K._arc_entry(K._lp2_file(*arc_rel), name, mtlib.type_id("rMotionList")))


def convert(d, slots, bone_map=None, lower_body_identity=False, events_from=None):
    """lp1_lmt.to_lp2 on the chosen slots only (keep_ik), optional constant identity rotation on LP2 bone 1.
    events_from: an LP2 list whose same slot gives the motion events. LP1's event bits mean other things in LP2
    (LP1 hmE0 0x72's group-1 0x80000 at frame 2 lit our pilot up with a green shimmer for ~10 frames); LP2's own copy
    of the motion has LP2's events at the same frame count."""
    full = lmt2.LMT(lp1_lmt.to_lp2(d, bone_map=bone_map, keep_root=True, keep_ik=True))
    out = lmt2.LMT()
    for i, m in enumerate(full.motions):
        if i not in slots or m is None:
            out.motions.append(None)
            continue
        if lower_body_identity and not any(t.bone == 1 and t.usage == 0 for t in m.tracks):
            m.tracks.append(lp1_lmt._track2(2, 0, 0, 1, 1.0, (0.0, 0.0, 0.0, 1.0)))
        src = events_from.motions[i] if events_from is not None and i < len(events_from.motions) else None
        if src is not None and src.frames == m.frames:
            m.events = [(ids, None if runs is None else list(runs)) for ids, runs in src.events]
        else:
            m.events = [(bytes(0x40), [(0, m.frames)]) for _ in range(4)]
        m.src_events = [None] * 4
        out.motions.append(m)
    while out.motions and out.motions[-1] is None:
        out.motions.pop()
    return out.save()


def main():
    ap = argparse.ArgumentParser(description="LP1 VS entry motions -> lpc\\motion (Board2)")
    ap.add_argument("--out", required=True, help="<game copy>\\nativePC\\lpc")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    hm = lp1_entry("core.arc", B.join(("motion", "hm", "hmE0", "hmE0")))
    vs = lp1_entry("m00_s220.arc", B.join(("motion", "vs", "vs00", "vs00_mot")))
    hm2 = lp2_list(("arcXmlTmpPC", "aPowerOn.arc"), B.join(("motion", "hm", "hmf8", "hmf8_4000", "hmf8_4000")))
    vs2 = lp2_list(("arcLp2Xml", "autoArc", "uVs00.arc"), B.join(("motion", "vs", "vs00", "vs00_00")))
    files = {
        "lp1_vsride_hm.lmt": convert(hm, HM_SLOTS, human_bone_map(), lower_body_identity=True, events_from=hm2),
        "lp1_vspark_vs.lmt": convert(vs, VS_SLOTS, events_from=vs2),
    }
    for fn, data in files.items():
        back = lmt2.LMT(data)
        used = [hex(i) for i, m in enumerate(back.motions) if m]
        print("%s: %d bytes, slots %s, frames %s" % (fn, len(data), used,
                                                    [back.motions[int(s, 16)].frames for s in used]))
    if a.dry:
        return 0
    out_dir = os.path.join(a.out, "motion")
    os.makedirs(out_dir, exist_ok=True)
    for fn, data in files.items():
        p = os.path.join(out_dir, fn)
        with open(p + ".tmp", "wb") as f:
            f.write(data)
        os.replace(p + ".tmp", p)
    print("written to", out_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
