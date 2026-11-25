r"""Moving LP1 doors as flipbooks (Hive2, 2026-11-24): the s111 hive iris uOm8300 (LP1 motion 0, skinned) and the s223
NEVEC gate uOm8318 (rises 5 m). Used by lp1_doors.py (anim= in lpc\<stage>\doors.txt; src\lp1\lp1_doors.cpp swaps
the door uScr's model by time, as lp1_spin.py / lp1_odds.cpp do for the rotors: a scenery uScr can't take a transform).

uOm8300 (LP1 LostPlanetDX10.exe; seen in game\LP1r, work\scratch\hive2\lp1b\):
  25 root bones (no parents), motion 0 = 80 frames of position-only Hermite keys (bone 0 a constant rotation).
  Frame 0 = the bind pose = the membrane CLOSED over the hole; frame 79 = every bone pulled out to the rim = OPEN.
  init 0x00881170: userData[1] 1 -> motion 0 at its last frame (open) + push / hit collision off (+0xF40 / +0x10FC =
  1); 2 -> frame 0 (closed) + collision on, and the update is switched off (+0x17D0 = 1): a membrane that never moves.
  updateDoor 0x008839A0: s111 (stage 0x111) when mission [5] 0x2000000 (13/6, uAk40's set-up at its wake) is set:
  collision on, motion 0 from its last frame backwards at speed x2 (40 frames = 1.33 s at 30 fps) = it CLOSES behind
  you, SE request 12 of its bank (OM_8300), and in s111 it never opens again. Other stages: within 6 m in front it
  closes the same way, behind you it opens again (motion forwards from 0).
  So s111's Om[1] (the hive entrance) stands open when you arrive and shuts you in with the boss at the wake; Om[0]
  (userData[1] 2, high on the hall wall) is a closed membrane, lit from behind. (Hatch's first port had "open" and
  "closed" the other way round: bind pose drawn at the start, vanishing at 13/6.)
Frames are written closed (k = 0) -> open (k = N-1); motion frame = round(79 * k / (N - 1)).
"""
import math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_char, lp1_lmt  # noqa: E402

T_LMT1 = 0x139EE51D


def _qmat(q):
    return lp1_char.quat_mat(q, (0.0, 0.0, 0.0))


def _slerp(a, b, t):
    d = sum(x * y for x, y in zip(a, b))
    if d < 0:
        b, d = [-x for x in b], -d
    if d > 0.9995:
        r = [x + (y - x) * t for x, y in zip(a, b)]
    else:
        th = math.acos(max(-1.0, min(1.0, d)))
        s = math.sin(th)
        r = [(math.sin((1 - t) * th) * x + math.sin(t * th) * y) / s for x, y in zip(a, b)]
    n = math.sqrt(sum(x * x for x in r)) or 1.0
    return [x / n for x in r]


def track_at(t, frames, f):
    """value of an LP1 track at frame f: vec3 (pos) or quat"""
    if t.comp in (1, 2, 5):
        return t.sample(frames)[min(frames - 1, max(0, f))]
    ks = t.keys(frames)
    if len(ks) == 1:
        return ks[0][1]
    for i in range(len(ks) - 1):
        f0, q0 = ks[i]
        f1, q1 = ks[i + 1]
        if f0 <= f < f1:
            return _slerp(q0, q1, (f - f0) / float(f1 - f0))
    return ks[-1][1]


class Poser:
    """skinned positions of an LP1 object model at a frame of one of its motions"""
    def __init__(self, model_data, lmt_data, motion=0):
        self.skin = lp1_char.Lp1Skin(model_data)
        self.m = lp1_lmt.load(lmt_data)[motion]
        s = self.skin
        self.inv = [lp1_char.mat_inv_affine(w) for w in s.wmat]
        self.byid = {bid: i for i, bid in enumerate(s.ids)}

    def matrices(self, f):
        s, m = self.skin, self.m
        rot, pos = {}, {}
        for t in m.tracks:
            if t.bone == 255 or t.jtype not in (0, 2):
                continue
            v = track_at(t, m.frames, f)
            if t.usage == 0:
                rot[t.bone] = v
            elif t.usage == 1:
                pos[t.bone] = v
        wm = []
        for i, bid in enumerate(s.ids):
            loc = list(s.loc[i])
            if bid in rot:
                loc = lp1_char.quat_mat(rot[bid], pos.get(bid, loc[12:15]))
            elif bid in pos:
                loc[12:15] = list(pos[bid])
            par = s.par[i]
            wm.append(loc if par == 255 else lp1_char.mat_mul(loc, wm[par]))
        return [lp1_char.mat_mul(self.inv[i], wm[i]) for i in range(len(wm))]

    def pose_fn(self, f):
        """callable(k, pal, p) -> posed position, for lp1_doors.convert_model(pose=)"""
        sk = self.matrices(f)
        s = self.skin

        def pose(k, pal, p):
            v = s.vertex(k, pal)
            acc = [0.0, 0.0, 0.0]
            tot = 0.0
            for b, w in v["bones"]:
                q = lp1_char.xform(p, sk[b])
                for a in range(3):
                    acc[a] += w * q[a]
                tot += w
            return tuple(c / tot for c in acc) if tot else p
        return pose


def iris_frames(D, model_data, lmt_data, tex_args, n=41):
    """[local-space LP2 model bytes] closed -> open (n frames over motion 0's 0..last frame)"""
    P = Poser(model_data, lmt_data, 0)
    last = P.m.frames - 1
    out = []
    for k in range(n):
        f = int(round(last * k / float(n - 1)))
        data, _ = D.convert_model(model_data, *tex_args, pose=P.pose_fn(f))
        out.append((f, data))
    return out


def rise_matrix(mat, dy):
    m = list(mat)
    m[13] += dy
    return m
