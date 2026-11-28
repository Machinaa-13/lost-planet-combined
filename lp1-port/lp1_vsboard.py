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
# Board3 2026-11-28: LP1's get-off (uHuman step 0x10 0x008394A0) from hm00_motion bank 0, into the same list (bank 0xD
# slots 0x10 / 0x15 / 0x17 / 0x18, free next to the climb's): 0x10 the jump (LP1 plays it from frame 6), 0x17 in the
# air, 0x15 / 0x18 the landing (fall speed <= -40 / else). LP2's twins (uHuman::vfunc_602 0x00C4DB90, hmf8_0000):
# 4 / 5 / 9 / 0x0C (motion events: exit_motions).
EXIT_SLOTS = {0x10: 0x04, 0x17: 0x05, 0x15: 0x09, 0x18: 0x0C}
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


def exit_motions(h0):
    """LP1 hm00_motion EXIT_SLOTS on LP2's human IDs (as the climb). Motion events: group 0 (the action windows:
    0x80000000 can move, 0x10..0x40000000 cancels) means the same in both games, so LP1's own (0x18's window opens at
    frame 15: LP1 is back in act 0 0.5 s after landing, not at the motion's end); groups 1..3 empty: LP2's twins carry
    LP2's sounds there (the pilot voice EP1_PL_VO_A at the jump, HM_2600_LEG_A at the landing); LP1's motion SEs come
    from lp1_vsride_se.txt instead."""
    full = lmt2.LMT(lp1_lmt.to_lp2(h0, bone_map=human_bone_map(), keep_root=True, keep_ik=True))
    src = lp1_lmt.load(h0)
    got = {}
    for k in EXIT_SLOTS:
        m = full.motions[k]
        if not any(t.bone == 1 and t.usage == 0 for t in m.tracks):
            m.tracks.append(lp1_lmt._track2(2, 0, 0, 1, 1.0, (0.0, 0.0, 0.0, 1.0)))
        ids, runs = src[k].events[0]
        m.events = [(ids, list(runs) if runs else [(0, m.frames)])] + [(bytes(0x40), [(0, m.frames)]) for _ in range(3)]
        m.src_events = [None] * 4
        got[k] = m
    return got


def se_rows(raw, hm, h0):
    """LP1's motion SEs (event group 1 bits 16..31 -> exe table 0x00C6B8C8) of the climb and get-off motions:
    'se <slot in bank 0xD> <frame> <SE slot> <request> <joint> <at pos>' (lp1_unitsfx.motion_events)"""
    import lp1_unitsfx as U
    rows = []
    for d, slots in ((hm, HM_SLOTS), (h0, tuple(EXIT_SLOTS))):
        ev = U.motion_events(d, raw)
        for k in slots:
            for fr, slot, req, joint, atpos in (ev.get(k) or (0, []))[1]:
                rows.append("se %d %d %d %d %d %d" % (k, fr, slot, req, joint, atpos))
    return rows


def main():
    ap = argparse.ArgumentParser(description="LP1 VS entry motions -> lpc\\motion (Board2)")
    ap.add_argument("--out", required=True, help="<game copy>\\nativePC\\lpc")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    hm = lp1_entry("core.arc", B.join(("motion", "hm", "hmE0", "hmE0")))
    vs = lp1_entry("m00_s220.arc", B.join(("motion", "vs", "vs00", "vs00_mot")))
    hm2 = lp2_list(("arcXmlTmpPC", "aPowerOn.arc"), B.join(("motion", "hm", "hmf8", "hmf8_4000", "hmf8_4000")))
    vs2 = lp2_list(("arcLp2Xml", "autoArc", "uVs00.arc"), B.join(("motion", "vs", "vs00", "vs00_00")))
    h0 = lp1_entry("core.arc", B.join(("motion", "hm", "hm00", "hm00_motion")))
    ride = lmt2.LMT(convert(hm, HM_SLOTS, human_bone_map(), lower_body_identity=True, events_from=hm2))
    for k, m in exit_motions(h0).items():   # Board3: the get-off next to the climb (bank 0xD)
        while len(ride.motions) <= k:
            ride.motions.append(None)
        ride.motions[k] = m
    import lp1_unitsfx as U
    raw = U.PE(U.EXE).read(0x00C6B8C8, 0x1838 * 3)
    se = ["# generated by work/lp1-port/lp1_vsboard.py (Board3): LP1's motion SEs of the climb (hmE0) and get-off (hm00)",
          "# se <slot in bank 0xD> <frame> <SE slot: 0 = HM_0000> <request> <joint> <at pos>"] + se_rows(raw, hm, h0)
    files = {
        "lp1_vsride_hm.lmt": ride.save(),
        "lp1_vspark_vs.lmt": convert(vs, VS_SLOTS, events_from=vs2),
        "lp1_vsride_se.txt": ("\r\n".join(se) + "\r\n").encode("ascii"),
    }
    for fn, data in files.items():
        if not fn.endswith(".lmt"):
            print("%s: %d rows" % (fn, data.count(b"\nse ")))
            continue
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
