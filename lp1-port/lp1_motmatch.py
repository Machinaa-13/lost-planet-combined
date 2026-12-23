r"""LP2 human motion -> nearest LP1 hm00 motion by pose (Sound6, 2026-11-26). Python 3 stdlib only.

    python work\lp1-port\lp1_motmatch.py <LP2 motion hex> [...]      e.g. 156 1E4 (bank << 8 | index of hmf8)
    python work\lp1-port\lp1_motmatch.py --top 5 156

Why: LP1 plays a human's motion SEs from the motion's own event table (playMotionSe 0x0068DDF0: hm00_motion, LP1
numbers); ours runs LP2's hmf8 banks (other numbers, other lengths), so a squad / Wayne action sound needs "which LP1
motion is this LP2 motion". Both skeletons share the core joints (LP1 id = LP2 id - 1, lp1_char.py CORE), so a motion
is compared by its joint rotations: each joint's local rotation at 12 phases of the motion (0 .. 1), distance
1 - |q1 . q2| averaged over the leg / spine / arm joints both animate, plus a length term. The rest poses of the two
skeletons differ slightly; the term is the same for every candidate, so the ranking holds (checked: LP2's run cycle
0x156 -> LP1's run 8 / 9 / 10).
"""
import math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
import mtlib  # noqa: E402
import lp1_lmt  # noqa: E402
import lmt as lmt2  # noqa: E402

B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
LP2_HMF8 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC", "aPowerOn.arc")   # read only
PHASES = 12
JOINTS = range(1, 21)       # LP1 core ids 1..20 (LP2 2..21)


def _nlerp(a, b, t):
    d = sum(x * y for x, y in zip(a, b))
    if d < 0:
        b = tuple(-x for x in b)
    q = tuple(x + (y - x) * t for x, y in zip(a, b))
    n = math.sqrt(sum(x * x for x in q)) or 1.0
    return tuple(x / n for x in q)


def _at(keys, f):
    """keys [(frame, quat)] (each key starts its segment) -> quat at frame f"""
    if not keys:
        return None
    for k in range(len(keys) - 1):
        f0, q0 = keys[k]
        f1, q1 = keys[k + 1]
        if f0 <= f < f1:
            return _nlerp(q0, q1, (f - f0) / float(f1 - f0))
    return keys[-1][1]


def lp1_motions():
    for a in ("m00_s220", "core_eng", "core"):
        for e in mtlib.Arc(os.path.join(SRC1, a + ".arc")).entries:
            if e.name.lower() == B.join(("motion", "hm", "hm00", "hm00_motion")) and e.data[:4] == b"LMT\0":
                return lp1_lmt.load(e.data)
    raise SystemExit("LP1 hm00_motion not found")


def lp1_profile(m):
    out = {}
    for t in m.tracks:
        if t.usage != 0 or t.bone not in JOINTS or t.jtype not in (0, 2):
            continue
        try:
            ks = t.keys(m.frames)
        except ValueError:
            continue
        if t.comp == 4:
            ks = [(0, ks[0][1])]
        if not ks or len(ks[0][1]) != 4:
            continue
        out[t.bone] = [_at(ks, p / (PHASES - 1.0) * max(m.frames - 1, 0)) for p in range(PHASES)]
    return out


_lp2 = None


def lp2_banks():
    global _lp2
    if _lp2 is None:
        _lp2 = {}
        for e in mtlib.Arc(LP2_HMF8).entries:
            n = e.name.lower()
            if e.data[:4] == b"LMT\0" and "hmf8_" in n:
                bank = int(n.split("hmf8_")[-1][:1], 16)
                _lp2[bank] = lmt2.LMT(e.data)
    return _lp2


def lp2_profile(no):
    L = lp2_banks().get(no >> 8)
    if L is None or (no & 0xFF) >= len(L.motions) or L.motions[no & 0xFF] is None:
        return None, 0
    m = L.motions[no & 0xFF]
    out = {}
    for t in m.tracks:
        if t.usage != 0 or (t.bone - 1) not in JOINTS or t.jtype not in (0, 2):
            continue
        ks = t.keys()
        if not ks or len(ks[0][1]) != 4:
            continue
        out[t.bone - 1] = [_at(ks, p / (PHASES - 1.0) * max(m.frames - 1, 0)) for p in range(PHASES)]
    return out, m.frames


def distance(a, b, fa, fb):
    common = [j for j in a if j in b]
    if len(common) < 6:
        return 9.0
    d = 0.0
    for j in common:
        for qa, qb in zip(a[j], b[j]):
            d += 1.0 - abs(sum(x * y for x, y in zip(qa, qb)))
    d /= len(common) * PHASES
    return d + 0.02 * abs(math.log(max(fa, 1) / float(max(fb, 1))))


def match(nos, top=3):
    l1 = lp1_motions()
    prof = {i: (lp1_profile(m), m.frames) for i, m in enumerate(l1) if m is not None}
    res = {}
    for no in nos:
        p2, f2 = lp2_profile(no)
        if not p2:
            res[no] = []
            continue
        sc = sorted((distance(p2, p1, f2, f1), i, f1) for i, (p1, f1) in prof.items() if p1)
        res[no] = [(i, round(d, 4), f1) for d, i, f1 in sc[:top]] + [("frames", f2)]
    return res


def main():
    a = sys.argv[1:]
    top = 3
    if a[:1] == ["--top"]:
        top, a = int(a[1]), a[2:]
    for no, r in match([int(x, 16) for x in a], top).items():
        print("LP2 %X ->" % no, r)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
