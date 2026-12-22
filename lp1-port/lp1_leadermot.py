"""The s223 squad leader's LP1 gestures (uHm04 act mode 2) as an LP2 motion list (Leader, 2026-11-26). Stdlib only.

  python lp1_leadermot.py [--out <game>\\nativePC\\lpc] [--dry]        writes <out>\\motion\\lp1_hm04.lmt
  python lp1_leadermot.py info                                          the motions, read only

What LP1 plays (LostPlanetDX10.exe; notes\\engine\\units-and-characters.md "The squad leader's gestures (Leader)"):
  uHm04 (ctor 0x00824040) loads motion bank 0 = motion\\hm\\hm00\\hm00_motion and bank 3 = motion\\hm\\hm04\\hm04
  (0x008240D0), model\\hm\\hm44\\hm44 (21 bones, no fingers). Its act mode 2 (vtable slot 61 = 0x00824950, the
  cThinkNpcHm04 script's CMD B n = requestAction(2, n)) plays, through uModel layer 0 (slot 430 = play motion
  (no, blend, frame, speed, attr)):
    (2, 0) 0x31D loop, blend 10                       the leader waits for you at the grapple foot
    (2, 1) 0x308 blend 5 clamp (first 5 frames: slide onto the move target), then 0x315 blend 5   kneel + lock work
    (2, 2) 0x308 blend 5 clamp, then 0x316 blend 5                                                kneel + hatch work
    (2, 3) 0x308 blend 10 from frame 47 at speed -1 (back to standing)                            stands up
    (2, 4) bank 0 motion 4 blend 10 at speed -1, loop (a walk cycle played backwards)             backs off
    (2, 6) 0x317, (2, 7) 0x31A (blend 10, once)
Both lists come from the player's LP1 (m00_s220.arc). This writes ONE LP2 LMT v0x38 with LP1's bank 3 slots at their
LP1 index (0x08, 0x15, ...) and bank 0's motion 4 in slot 4 (empty in hm04): the DLL (src\\lp1\\lp1_leadermot.cpp)
hangs it on the leader's uModel as bank 0xE, so LP1 0x3NN = our 0xENN and LP1 0x004 = our 0xE04.

Bones: the leader is LP2's uHm04 drawn with Kin's hm44_full (LP2's 41-bone human skeleton, lp1_char.py). LP1's ids
0..20 map onto LP2's like this: LP1 0 (the hips, parent of both halves) -> LP2 0 (the centre both halves hang from;
LP2 1, the lower-body joint the pelvis is weighted to, stays at rest under it), LP1 1..20 -> LP2 2..21. LP1's limbs
are IK: end tracks (joint type 2: ankles 3 / 6, hands 14 / 18) carry the goal, joint types 7 / 8 (legs, on the thigh)
and 21 / 22 (arms, on the upper arm) mark the chains; LP2's binder takes the same types (uModel::bindMotionTracks
0x004F1850: the goal joint id + 1 / + 2 form the chain, so thigh 2 -> knee 3 -> ankle 4 and upper arm 13 -> forearm 14
-> hand 15 on LP2's ids) and solves them in uModel::vfunc_14 0x004EAE60 (types 7 / 8 0x00508030, 0x15 / 0x16
0x004F6BA0). So the IK tracks are kept as LP1 has them (lp1_lmt keep_ik), with the bone ids moved.
"""
import argparse, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
import mtlib       # noqa: E402
import lp1_lmt     # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
T_LMT = 0x139EE51D                 # LP1 rMotionList type id (lp1hash)
LP1_ARC = "m00_s220"               # LP1 Mission 0's stage pack (ZZPack1\\m00_s220.arc in an LP1 install)
HM04 = r"motion\hm\hm04\hm04"
HM00 = r"motion\hm\hm00\hm00_motion"
OUT_REL = os.path.join("motion", "lp1_hm04.lmt")
BANK0_SLOTS = {4: 4, 0xC: 0xC, 0xD: 0xD, 0xE: 0xE, 0xF: 0xF}   # our slot <- LP1 bank 0 index: (2, 4)'s backward walk;
# Squad7 2026-12-09: uHuman's turn act (0, 0x11) motions (LP1 0x00830F20: 0xC / 0xD = 90 deg left / right, 17 frames,
# for turns up to 0x500 of 4096; 0xE / 0xF = 180 deg, 25 frames), for the squad's ACT 0x1100 (lp1_leadermot.cpp
# Lp1SquadTurnMotion). hm04 has nothing in slots 0x09..0x0F.
TURN_SLOTS = (0xC, 0xD, 0xE, 0xF)  # root rotation (bone 255 track 3) taken out: the DLL turns the unit along LP1's curve
# LP1 bone id -> LP2 bone id (see the docstring)
BONE_MAP = {0: 0}
BONE_MAP.update({b: b + 1 for b in range(1, 21)})


def lp1_list(name):
    for f in (LP1_ARC,) + tuple(sorted(x[:-4] for x in os.listdir(SRC1) if x.endswith(".arc"))):
        p = os.path.join(SRC1, f + ".arc")
        if not os.path.exists(p):
            continue
        for e in mtlib.Arc(p).entries:
            if e.name.lower() == name.lower() and e.type == T_LMT:
                return e.data, f
    raise KeyError("%s not found in %s (copy LP1's ZZPack1 \\ %s.arc there)" % (name, SRC1, LP1_ARC))


MODEL1 = r"model\hm\hm44\hm44"      # the leader's LP1 model (m00_s220): the bind the motions were made for
T_MOD1 = 0x1041BD9E
END_BONES = (3, 6, 14, 18)         # LP1 IK ends (ankles, hands): model-space goal position + rotation (joint type 2)
FK_BONES = (8, 9, 10, 11, 15, 19, 20)   # LP1 FK bones that get a position track (exact skin, see retarget())


def binds():
    """LP1 hm44 bind (id -> (parent id, world position)) and LP2's human skeleton (id -> world position)."""
    import lp1_char
    d = None
    for e in mtlib.Arc(os.path.join(SRC1, LP1_ARC + ".arc")).entries:
        if e.name.lower() == MODEL1.lower() and e.type == T_MOD1:
            d = e.data
    if d is None:
        raise KeyError("%s not in %s.arc" % (MODEL1, LP1_ARC))
    sk = lp1_char.Lp1Skin(d)
    for i, loc in enumerate(sk.loc):
        if max(abs(loc[k] - (1.0 if k in (0, 5, 10) else 0.0)) for k in range(11)) > 1e-4:
            raise ValueError("hm44 bone %d has a rotated bind (the retarget assumes translations only)" % sk.ids[i])
    b1 = {sk.ids[i]: (None if sk.par[i] == 255 else sk.ids[sk.par[i]], tuple(sk.world[i])) for i in range(len(sk.ids))}
    b2 = {bid: tuple(r["world"][12:15]) for bid, r in lp1_char.reference_skeleton().items()}
    return b1, b2


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def qrot(q, v):
    """v rotated by q."""
    x, y, z, w = q
    t = qmul(qmul(q, (v[0], v[1], v[2], 0.0)), (-x, -y, -z, w))
    return t[:3]


def qsample(t, frames):
    """Per-frame quaternions of an LP1 rotation track (nlerp between keys; a key lasts its frame count)."""
    ks = t.keys(frames)
    out = []
    for k, (f, q) in enumerate(ks):
        nxt = ks[k + 1] if k + 1 < len(ks) else None
        n = (nxt[0] - f) if nxt else 1
        for j in range(n):
            if nxt is None or j == 0:
                out.append(q)
                continue
            r = nxt[1]
            if sum(a * b for a, b in zip(q, r)) < 0:
                r = tuple(-c for c in r)
            u = j / float(n)
            m = tuple(q[c] + (r[c] - q[c]) * u for c in range(4))
            ln = sum(c * c for c in m) ** 0.5 or 1.0
            out.append(tuple(c / ln for c in m))
    while len(out) < frames:
        out.append(out[-1])
    return out[:frames]


def vsample(t, frames):
    if t.comp in (1, 5):
        return t.sample(frames)
    return [tuple(t.keys(frames)[0][1][:3])] * frames


def vec_track(like, bone, jtype, vals):
    t = lp1_lmt.Track28()
    t.comp, t.usage, t.jtype, t.bone, t.weight = 1, 1, jtype, bone, like.weight if like else 1.0
    t.ref = tuple(vals[0]) + (1.0,)
    t.buf = b"".join(struct.pack("<3f", *v) for v in vals)
    return t


def retarget(m, b1, b2):
    """LP1 tracks made for hm44's bind -> tracks that give the leader's hm44 mesh (bound to LP2's skeleton by
    lp1_char.py) LP1's shape. A vertex v bound to joint j is drawn at W_j x B_j^-1 x v; both binds are pure
    translations, so with LP1's world rotation R_j it lands where LP1 draws it when our joint sits at
    t1_j + R_j (b2_j - b1_j) (b = bind world positions; LP2's legs are 13 cm shorter, its arms 7.5 cm):
      - IK ends (ankles, hands): the model-space goal moves by R_end d_end (R_end = the end's own model-space
        rotation track); LP2's solver bends its shorter chains onto it, so the feet stand where LP1's do;
      - FK bones with a rotation track (chest, neck, head, clavicles, weapon points): local position
        base + R_local d_j - d_parent (base = LP1's position track or bind offset): exact for the mesh.
    Everything else (hips, the root motion, the IK pole tracks) stays LP1's."""
    F = m.frames
    rot = {t.bone: t for t in m.tracks if t.usage == 0}
    pos = {t.bone: t for t in m.tracks if t.usage == 1}
    d = {j: tuple(b2[BONE_MAP[j]][c] - b1[j][1][c] for c in range(3)) for j in b1 if j in BONE_MAP and BONE_MAP[j] in b2}
    out = []
    for t in m.tracks:
        if t.usage == 1 and t.jtype == 2 and t.bone in END_BONES and t.bone in rot and t.bone in d:
            qs, ps = qsample(rot[t.bone], F), vsample(t, F)
            out.append(vec_track(t, t.bone, t.jtype, [tuple(p[c] + qrot(q, d[t.bone])[c] for c in range(3)) for q, p in zip(qs, ps)]))
            continue
        if t.usage == 1 and t.bone in FK_BONES and t.bone in rot:
            continue   # replaced below
        out.append(t)
    for j in FK_BONES:
        if j not in rot or j not in d or b1[j][0] not in d:
            continue
        par = b1[j][0]
        qs = qsample(rot[j], F)
        base = vsample(pos[j], F) if j in pos else [tuple(b1[j][1][c] - b1[par][1][c] for c in range(3))] * F
        vals = [tuple(bv[c] + qrot(q, d[j])[c] - d[par][c] for c in range(3)) for q, bv in zip(qs, base)]
        out.append(vec_track(pos.get(j), j, 0, vals))
    return out


def build(raw=False):
    """-> (LP2 LMT bytes, report lines). raw=True: LP1's tracks as they are (no retarget; for comparisons)."""
    import lmt as lmt2
    hm04, a1 = lp1_list(HM04)
    hm00, a0 = lp1_list(HM00)
    m04 = lp1_lmt.load(hm04)
    m00 = lp1_lmt.load(hm00)
    slots = list(m04)
    for our, src in BANK0_SLOTS.items():
        if slots[our] is not None:
            raise ValueError("hm04 slot %d is not empty" % our)
        slots[our] = m00[src]
    b1, b2 = (None, None) if raw else binds()
    out = lmt2.LMT()
    for m in slots:
        if m is None:
            out.motions.append(None)
            continue
        n = lmt2.Motion()
        n.frames, n.loop, n.end_trans, n.end_rot = m.frames, m.loop, m.end_trans, m.end_rot
        n.events = [(ids, runs) for ids, runs in m.events] + [(b"\0" * 0x40, []), (b"\0" * 0x40, [])]
        n.src_events = [None] * 4
        n.src_tracks = None
        tracks = m.tracks if raw else retarget(m, b1, b2)
        n.tracks = [t2 for t2 in (lp1_lmt.convert_track(t, m.frames, BONE_MAP, keep_ik=True) for t in tracks) if t2]
        if len(out.motions) in TURN_SLOTS and m is m00[len(out.motions)]:
            # Squad7 2026-12-09: the turn's root rotation stays still (identity); the unit itself turns (yaw = LP1's root
            # yaw curve of this motion, scaled to the turn, Lp1SquadTurnMotion): a root track would turn the drawn body
            # a second time on top of the unit, and LP2's own turn handling of it is not read (0x009B5B70, Ghidra).
            n.tracks = [lp1_lmt._track2(2, 3, 0, 255, t2.weight, (0.0, 0.0, 0.0, 1.0)) if (t2.bone == 255 and t2.usage == 3) else t2
                        for t2 in n.tracks]
            n.end_rot = (0.0, 0.0, 0.0, 1.0) + tuple(n.end_rot[4:])   # no root turn carried over either
        out.motions.append(n)
    rep = ["LP1 %s (%s, %d motions) + %s motion%s (%s) -> %d slots, %s"
           % (HM04, a1, sum(1 for m in m04 if m), HM00, "".join(" %d" % s for s in BANK0_SLOTS.values()), a0, len(slots),
              "LP1's tracks as they are (--raw)" if raw else "retargeted from hm44's bind onto LP2's skeleton")]
    return out.save(), rep


def write(path, data):
    """New inode (copies hard-link their nativePC into game\\LP2: never write through a link)."""
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return False
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)
    return True


def info():
    m04 = lp1_lmt.load(lp1_list(HM04)[0])
    m00 = lp1_lmt.load(lp1_list(HM00)[0])
    for name, ms, idx in [("hm04", m04, range(len(m04))), ("hm00", m00, sorted(BANK0_SLOTS.values()))]:
        for i in idx:
            m = ms[i]
            if m is None:
                continue
            print("%s 0x%02X: %3d frames, loop %3d, %2d tracks, root %s" % (name, i, m.frames, m.loop, len(m.tracks),
                  tuple(round(v, 1) for v in m.end_trans[:3])))
            if name == "hm00" and i in TURN_SLOTS:   # Squad7 2026-12-09: the root yaw per frame (lp1_leadermot.cpp kTurnCurve)
                print("    root yaw per frame: %s" % " ".join("%.0f" % y for y in root_yaw(m)))


def root_yaw(m):
    """Degrees per frame of the motion's root rotation track (bone 255, track 3)."""
    import math
    for t in m.tracks:
        if t.bone == 255 and t.usage == 3:
            return [math.degrees(2 * math.atan2(q[1], q[3])) for q in qsample(t, m.frames)]
    return []


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("cmd", nargs="?", default="build", choices=("build", "info"))
    ap.add_argument("--out", default=GAME_LPC, help="the copy's nativePC\\lpc (default game\\LP2's)")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--raw", action="store_true", help="LP1's tracks without the retarget (comparisons)")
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
    print("%s %s (%d bytes)" % ("wrote" if write(p, data) else "unchanged", p, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
