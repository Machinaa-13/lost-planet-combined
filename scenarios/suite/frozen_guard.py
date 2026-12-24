r"""Cine9 2026-12-22 (m01-CS18, the rare d70000 crash and its two twins in s223 / s111: live objects overwritten with
0x80808080). Cause: lp1_akrid.cpp's frozen-Akrid look walked move line 23 without asking for the class. That line starts
with the stage's uPlanetCamera (0xF0 bytes); when the memory behind the camera happened to look like a frozen unit
(+0x1D94 != 0, +0xB20 byte 2 = 1, +0x1D88 -> +4 = 0) it wrote 32 bytes of alpha 128 at camera +0xD0C, into whatever was
allocated there (joints, a cEfcMotSync). This test makes that memory look frozen on purpose, only where it is unused
(all zero), waits, and checks that nothing was written; then puts it back. Before the fix: 8 of 8 words every time.
Stages s223, s104, s111 and once during the d70000 cut-scene. Where that memory is in use nothing is planted; at least
one place must be free (one is enough: the old build wrote there every time), else the stages are loaded again. ~1 min."""
import struct

NAME = "memory behind the stage camera stays untouched (0x80808080 crashes: d70000, s223, s111)"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "s111", "demo", "stability", "frozenguard")
XFAIL = None
CAM_VT = 0x0138DAD8                 # uPlanetCamera
WORK = 0x01428A78                   # LP2 .rdata: +4 = 0 (ice), +0x64 = 1.0 (freeze step still running): read only
WATCH = [0x14C, 0xB20, 0xD84, 0x1D88, 0x1D94] + [0xD0C + 4 * i for i in range(8)]


def u32(s, a):
    return s.read("@0x%X:u32" % a) or 0


def cameras(s):
    u = u32(s, u32(s, 0x018D0CD0) + 0x20 + 23 * 0x18 + 0xC)
    out = []
    for _ in range(400):
        if not u:
            break
        if u32(s, u) == CAM_VT:
            out.append(u)
        u = u32(s, u + 0xC)
    return out


def plant(s, where):
    """returns (planted, words changed by the game)"""
    planted = hits = 0
    for c in cameras(s):
        old = {o: u32(s, c + o) for o in WATCH}
        if any(old.values()):
            continue                # someone's memory: leave it alone
        put = {0x1D88: WORK, 0xB20: 0x00010000, 0x1D94: 1}
        try:
            for o, v in put.items():
                s.write("@0x%X:u32" % (c + o), v, unsafe=True, undo=False)
            s.wait_frames(20)
            now = {o: u32(s, c + o) for o in WATCH}
        finally:
            for o, v in put.items():   # only what is still ours: the game may have handed this memory out
                if u32(s, c + o) == v:
                    s.write("@0x%X:u32" % (c + o), 0, unsafe=True, undo=False)
        wrong = {hex(o): "%08X" % v for o, v in now.items() if v != put.get(o, 0)}
        for o, v in now.items():
            if v == 0x80808080:
                s.write("@0x%X:u32" % (c + o), 0, unsafe=True, undo=False)
        # Turbo3 2026-12-23: the memory was free when we planted, but the game may hand it out within the 20 frames and
        # clear it. That is no write by the freeze look: the plant itself is gone and the bug's alpha 128 isn't there.
        # Such a place says nothing: not counted, the next one is taken
        if any(now[o] != v for o, v in put.items()) and 0x80808080 not in now.values():
            s.log("    %s: camera %08X: the memory behind it was handed out meanwhile: not counted" % (where, c))
            continue
        planted += 1
        hits += len(wrong)
        s.check("%s: nothing written behind the camera" % where, not wrong, wrong=wrong)
    return planted, hits


def run(s):
    assert struct.unpack("<f", struct.pack("<I", u32(s, WORK + 0x64)))[0] == 1.0 and u32(s, WORK + 4) == 0
    done = {}
    for n in range(3):
        for st in ("223", "104", "111"):
            s.warp("lp1 " + st)
            s.sleep(3)
            done["s%s #%d" % (st, n + 1)] = plant(s, "s" + st)
        if any(p for p, _ in done.values()):
            break
    s.warp("lp1 223")
    s.sleep(3)
    s.call("mission", "demo", "play", "d70000")
    for _ in range(100):
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" and d.get("frame", 0) > 60:
            break
        s.sleep(0.1)
    done["d70000"] = plant(s, "d70000")
    s.call("mission", "demo", "skip")
    s.number("planted_and_words_written", {k: list(v) for k, v in done.items()})
    s.check("the test ran at all (free memory behind a camera)", any(p for p, _ in done.values()), done=done)
