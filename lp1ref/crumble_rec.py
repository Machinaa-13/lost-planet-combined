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


# ---------------------------------------------------------------- recording plans (Crumble 2026-11-24, lead's follow-up)
# What LP1 records at run time is LP1's own animation: it never goes in git. `record` regenerates it from the player's
# LP1 copy into work\scratch\crumble\lp1\<plan>\ (rec_<plan>.bin + events.json); lp1-port\lp1_crumble.py extract then
# writes lp1-port\crumble_data\*.npz (git-ignored). Same plans as the 2026-11-24 runs in game\LP1o.
RAW = os.path.join(ROOT, "work", "scratch", "crumble", "lp1")


# s223 tour points (the compare tour's zone spots, Parity's events\s223.txt): start -> the hatch, the hatch -> h0
S223_TO_HATCH = [(19500, 30, -49350), (19450, 30, -49205), (18900, 30, -49000), (17855, 40, -49192), (17100, 100, -48950), (17074, 100, -48754), (17064, 1443, -50021), (17590, 1518, -50455), (17585, 1518, -50465), (17475, 1518, -50850), (17448, 1518, -52000)]
S223_HATCH_TO_H0 = [(17448, 1518, -52500), (17475, 1518, -52720), (17465, 1250, -53735), (17017, -37, -54000), (16900, -14, -53500), (16842, -27, -55753), (16895, -2, -56125), (16862, 7, -56208), (15675, 101, -55700), (13425, 86, -54925), (13250, 86, -54802), (13402, 102, -54006), (12477, 102, -54292), (12477, 102, -54292), (12450, 86, -53769)]
S223_AFTER_HATCH = [(17448, 1518, -52500), (17475, 1518, -52720)]   # h4 (13/4), h9 (13/11)


def _flags14(L):
    m = L.call("flags").get("mission", [])
    return int(m[6], 16) if len(m) > 6 else 0


def _plan_hatch(L, C, lp, out):
    """s223: the leader's walk to the hatch; h5 again once his 14/0 is set; record the hatch + leader 25 s"""
    lp.load("s223")
    for p in S223_TO_HATCH:
        lp.goto(p); time.sleep(1.8); lp.recover(None)
    t = time.time()
    while not (_flags14(L) & 0x80000000) and time.time() - t < 20:     # the leader works the lock: 14/0
        time.sleep(0.5)
    print(L.call("rec", "start", "hatch", 119 * 25, "class=uOm863f", "class=uHm04"))
    for _ in range(12):                                                  # h5 clears 14/0 (the hatch walk starts)
        if not (_flags14(L) & 0x80000000):
            break
        lp.goto([17448, 1518, -52000]); time.sleep(1.0)
    for p in S223_AFTER_HATCH:
        lp.goto(p); time.sleep(1.0)
    t = time.time()
    while not (_flags14(L) & 0x20000000) and time.time() - t < 30:     # 14/2 = the burst
        time.sleep(0.1)
    time.sleep(10.0)                                                     # LP1 removes it 8.67 s later
    print(L.call("rec", "stop"))


def _plan_nevec(L, C, lp, out):
    """s223 on from the hatch to h0: the quake, 13/1 and the Green Eye; record the two group-50 structures 15 s"""
    for p in S223_HATCH_TO_H0:
        lp.goto(p); time.sleep(1.8); r = lp.recover(None)
    print(L.call("rec", "start", "nevec2", 119 * 15, "class=uOm8604@14344,125,-58060,3500", "class=uOm8606@14344,125,-58060,3500"))
    t = time.time()
    while time.time() - t < 12:                                          # teleports can fail while you hang on a ledge
        L.call("teleport", 11900, 69, -53750); time.sleep(1.5)
        if any(e.get("kind") == "lp1_group_woken" and e.get("group") == 10 for e in L.call("events", "--limit", "60").get("events", [])):
            break
    time.sleep(12.0)
    print(L.call("rec", "stop"))


PLANS = {"hatch": (_plan_hatch, "hatch"), "nevec": (_plan_nevec, "nevec2")}


def record(instance, plans):
    import shutil
    import lp1door as L
    import compare as C
    L.set_instance(instance)
    C.AGENT = os.environ.get("LPC_AGENT", "crumble")
    lp = C.Lp1()
    try:
        for name in plans:
            fn, raw = PLANS[name]
            out = os.path.join(RAW, raw)
            os.makedirs(out, exist_ok=True)
            seq = L.call("events", "seq")["seq"] if L.door_open() else 0
            fn(L, C, lp, out)
            src = os.path.join(L.RUN, "shots", "rec_%s.bin" % raw)
            shutil.copy(src, out)
            json.dump(L.call("events", "since", seq, "--limit", "0"), open(os.path.join(out, "events.json"), "w"), indent=1)
            print("%s: %s" % (name, os.path.join(out, "rec_%s.bin" % raw)))
    finally:
        if L.door_open():
            L.stop()


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd")
    ap.add_argument("arg", nargs="?")
    ap.add_argument("--unit")
    ap.add_argument("--lp1", default=os.environ.get("LP1_INSTANCE", "LP1o"))
    ap.add_argument("--plans", default="hatch,nevec")
    a = ap.parse_args(argv)
    if a.cmd == "dump":
        dump(a.arg, a.unit)
    elif a.cmd == "record":
        record(a.lp1, [x for x in a.plans.split(",") if x])
    else:
        ap.error("commands: dump <rec.bin> [--unit cls] | record [--lp1 LP1x] [--plans hatch,nevec]")


if __name__ == "__main__":
    main(sys.argv[1:])
