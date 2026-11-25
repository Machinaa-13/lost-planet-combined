#!/usr/bin/env python3
r"""Break / collapse sequences in real LP1, frame by frame (Crumble 2026-11-24, WP-Q).

The LP1 door's `rec` command (lp1door.cpp RecFrame) appends one record per frame to game\<copy>\shots\rec_<name>.bin:
mission words, then per recorded unit its flags / rno / pos / quat / scale / group and every joint's world matrix.
This file reads those recordings and drives LP1 through the events of Missions 0 / 1:

    python work\lp1ref\crumble_rec.py run <plan> [--lp1 LP1o]     plans: hatch, nevec, roof, mound, panels
    python work\lp1ref\crumble_rec.py dump <rec.bin> [--unit cls]  summary: per unit first / last frame, rno changes,
                                                                    joint motion
Plans follow Parity's events tour (work\lp1ref\events\<stage>.txt gotos) and record the objects around the event,
plus shots from a fixed free-camera pose at set times. Output: work\scratch\crumble\lp1\<plan>\ (rec.bin copy,
events.json, shots).
"""
import argparse
import json
import math
import os
import shutil
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.dirname(ROOT) if os.path.basename(ROOT).lower().startswith("work") else ROOT
sys.path.insert(0, HERE)
os.environ.setdefault("LPC_AGENT", "crumble")


# ---------------------------------------------------------------- reader
class Unit:
    __slots__ = ("addr", "vt", "flags", "rno", "pos", "quat", "scale", "group", "joints", "cls")


class Frame:
    __slots__ = ("frame", "t", "words", "units")

    def word(self, kind):
        return self.words[kind - 8]

    def flag(self, kind, no):
        return bool(self.words[kind - 8] & (0x80000000 >> no))


def read_rec(path):
    d = open(path, "rb").read()
    o, out = 0, []
    while o + 4 <= len(d):
        if d[o:o + 4] != b"FRM1":
            break
        f = Frame()
        f.frame, f.t = struct.unpack_from("<Id", d, o + 4)
        f.words = list(struct.unpack_from("<16I", d, o + 16))
        n = struct.unpack_from("<I", d, o + 80)[0]
        o += 84
        f.units = []
        for _ in range(n):
            u = Unit()
            u.addr, u.vt, u.flags, u.rno = struct.unpack_from("<4I", d, o)
            v = struct.unpack_from("<10f", d, o + 16)
            u.pos, u.quat, u.scale = v[0:3], v[3:7], v[7:10]
            u.group, nj = struct.unpack_from("<II", d, o + 56)
            o += 64
            u.joints = [struct.unpack_from("<16f", d, o + 64 * j) for j in range(nj)]
            o += 64 * nj
            u.cls = d[o:o + 64].split(b"\0")[0].decode("latin1")
            o += 64
            f.units.append(u)
        out.append(f)
    return out


def dump(path, cls=None):
    fr = read_rec(path)
    if not fr:
        print("empty"); return
    print("%d frames, t %.2f .. %.2f (%.1f fps)" % (len(fr), fr[0].t, fr[-1].t, (len(fr) - 1) / max(1e-6, fr[-1].t - fr[0].t)))
    # mission word changes
    for k in range(8, 24):
        last = fr[0].word(k)
        for f in fr[1:]:
            w = f.word(k)
            if w != last:
                ch = w ^ last
                for no in range(32):
                    if ch & (0x80000000 >> no):
                        print("  t %.2f flag %d/%d = %d" % (f.t - fr[0].t, k, no, 1 if w & (0x80000000 >> no) else 0))
                last = w
    seen = {}
    for f in fr:
        for u in f.units:
            if cls and not u.cls.startswith(cls):
                continue
            s = seen.get(u.addr)
            if s is None:
                seen[u.addr] = s = dict(cls=u.cls, first=f.t, last=f.t, rno=[(f.t, u.rno)], flags=[(f.t, u.flags & 0x807)],
                                        pos0=u.pos, j0=u.joints, maxj=0.0, pos=u.pos)
            s["last"] = f.t
            s["pos"] = u.pos
            if u.rno != s["rno"][-1][1]:
                s["rno"].append((f.t, u.rno))
            if (u.flags & 0x807) != s["flags"][-1][1]:
                s["flags"].append((f.t, u.flags & 0x807))
            if u.joints and s["j0"] and len(u.joints) == len(s["j0"]):
                for a, b in zip(u.joints, s["j0"]):
                    s["maxj"] = max(s["maxj"], math.dist(a[12:15], b[12:15]))
    t0 = fr[0].t
    for a, s in seen.items():
        print("%08X %-10s t %.2f..%.2f pos %s -> %s, joints %d moved up to %.0f cm" % (
            a, s["cls"], s["first"] - t0, s["last"] - t0, [round(x) for x in s["pos0"]], [round(x) for x in s["pos"]],
            len(s["j0"] or []), s["maxj"]))
        print("    rno", ["%.2f:%08X" % (t - t0, r) for t, r in s["rno"]][:12])
        print("    flags", ["%.2f:%03X" % (t - t0, x) for t, x in s["flags"]][:12])


# ---------------------------------------------------------------- driving LP1
def gotos(stage, until=None, after=None):
    """the events tour's goto lines of a stage (work-Parity / work lp1ref\\events\\<stage>.txt), optionally between
    two capture names"""
    for base in (os.path.join(ROOT, "work-Parity", "lp1ref", "events"), os.path.join(HERE, "events"),
                 os.path.join(ROOT, "work", "lp1ref", "events")):
        p = os.path.join(base, stage + ".txt")
        if os.path.exists(p):
            break
    out, on = [], after is None
    for line in open(p, encoding="utf-8"):
        w = line.split("#")[0].split()
        if not w:
            continue
        if w[0] == "capture" and after and w[1] == after:
            on = True
            continue
        if w[0] == "capture" and until and w[1] == until:
            break
        if on and w[0] == "goto":
            out.append([float(x) for x in w[1:5]])
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd")
    ap.add_argument("arg", nargs="?")
    ap.add_argument("--unit")
    a = ap.parse_args(argv)
    if a.cmd == "dump":
        dump(a.arg, a.unit)
    else:
        ap.error("unknown command (plans are driven from crumble_plans.py in work\\scratch\\crumble)")


if __name__ == "__main__":
    main(sys.argv[1:])
