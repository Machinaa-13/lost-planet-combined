"""Upper-body-only copies of the human swap motions, for playing a swap on overlay layer 4 while running.

    python upper_body.py            build game\\LP2\\nativePC\\lpc\\motion\\hmf8_1000_lpc.lmt + lpc\\redirect_motion.txt
    python upper_body.py --check    only the byte-for-byte round trip of every hmf8 bank (no output)

Why (notes\\motion.md): uModel blends overlay layers per joint with weight = track weight x layer blend, and a joint
the layer's motion has no track for gets weight 0 (FUN_004f11a0 clears the bindings, FUN_004f1850 binds only the
tracks present). Root motion is lerped the same way through the motion's root tracks. The full-body swap motions
(0x146 etc.) have the legs (bones 0-7) and a constant root translation track, so on layer 4 they replace the run
cycle's legs and zero its root motion: you stop. The reload motions (0x176/0x17B/0x17C) and Capcom's own upper-body
swap 0x99C (uHuman::vfunc_567/568) carry only bones 8-21 and no root track.

Source: motion\\hm\\hmf8\\hmf8_1000\\hmf8_1000 (bank 1) from nativePC\\arcXmlTmpPC\\aPowerOn.arc, read only.
Output: the same LMT with 4 slots appended (246 -> 250); every original motion is unchanged.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "lp1-port"))   # this checkout's
import lmt  # noqa: E402
import lpcio  # noqa: E402
from mtlib import Arc  # noqa: E402

NATIVE = os.path.join(ROOT, "game", "LP2", "nativePC")
SRC_ARC = os.path.join(NATIVE, "arcXmlTmpPC", "aPowerOn.arc")
BANK_PATH = "motion\\hm\\hmf8\\hmf8_%X000\\hmf8_%X000"
OUT_REL = "lpc\\motion\\hmf8_1000_lpc"
OUT = os.path.join(NATIVE, OUT_REL + ".lmt")
TABLE = os.path.join(NATIVE, "lpc", "redirect_motion.txt")

# new motion number -> (source motion, what it is)
NEW = [
    (0x1F6, 0x146, "gun swap (uHuman::vfunc_565/566), upper body; same pose as Capcom's 0x99C, plus 0x146's events"),
    (0x1F7, 0x1E4, "gun swap when mStatus & 0x200, upper body (no Capcom equivalent)"),
    (0x1F8, 0x1F4, "T-ENG swap (uHuman::vfunc_569/570, mode 2 steps 0x28/0x29), upper body"),
    (0x1F9, 0x1F5, "T-ENG swap when mStatus & 0x200, upper body"),
]
LOWER_BONES = set(range(8))  # 0 hips/centre, 1 pelvis, 2-4 right leg, 5-7 left leg (model\hm\pl00 skeleton)


def upper_body(m):
    u = m.copy()
    u.tracks = [t for t in u.tracks if t.usage <= 2 and t.bone != 255 and t.bone not in LOWER_BONES]
    u.end_trans = (0.0, 0.0, 0.0, 0.0)
    u.end_rot = (0.0, 0.0, 0.0, 1.0)
    return u


def banks():
    a = Arc(SRC_ARC)
    out = {}
    for e in a.entries:
        n = e.name.lower()
        for b in range(16):
            if n == (BANK_PATH % (b, b)).lower():
                out[b] = e.data
    return out


def check(data):
    for b, d in sorted(data.items()):
        ok = lmt.LMT(d).save() == d
        print("bank %X  %8d bytes  round trip %s" % (b, len(d), "OK" if ok else "MISMATCH"))
        if not ok:
            raise SystemExit("writer does not reproduce bank %X" % b)


def main():
    data = banks()
    check(data)
    if "--check" in sys.argv:
        return
    src = data[1]
    L = lmt.LMT(src)
    orig = list(L.motions)
    for no, from_no, what in NEW:
        b, i = lmt.bank_index(no)
        assert b == 1 and lmt.bank_index(from_no)[0] == 1
        while len(L.motions) <= i:
            L.motions.append(None)
        assert L.motions[i] is None, "slot %#x in use" % no
        L.motions[i] = upper_body(orig[from_no & 0xFF])
    out = L.save()
    # the result reloads to the same bytes, and every original motion is unchanged
    R = lmt.LMT(out)
    assert R.save() == out
    for i, m in enumerate(orig):
        a = lmt.LMT(); a.motions = [m]
        c = lmt.LMT(); c.motions = [R.motions[i]]
        assert a.save() == c.save(), "motion %d changed" % i
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with lpcio.open(OUT, "wb") as f:
        f.write(out)
    with lpcio.open(TABLE, "w", newline="\r\n") as f:
        f.write("# LPC resource redirect: human motion bank 1 with upper-body swap motions appended (work\\motion\\upper_body.py).\n")
        f.write("# All scenes. New motions: " + ", ".join("%#x = upper(%#x)" % (n, s) for n, s, _ in NEW) + "\n")
        f.write("rMotionList\t%s\t%s\t*\n" % (BANK_PATH % (1, 1), OUT_REL))
    print("wrote %s (%d bytes, %d slots)" % (OUT, len(out), len(L.motions)))
    print("wrote %s" % TABLE)
    for no, from_no, what in NEW:
        m = R.motions[no & 0xFF]
        print("  %#x (%d) <- %#x: %d frames, %d tracks, rot %s pos %s  %s" % (
            no, no, from_no, m.frames, len(m.tracks), sorted(t.bone for t in m.tracks if t.usage == 0),
            sorted(t.bone for t in m.tracks if t.usage == 1), what))


if __name__ == "__main__":
    main()
