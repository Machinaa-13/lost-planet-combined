#!/usr/bin/env python3
r"""Akrid size check, LP1 vs ours (Mirror 2026-11-07; Chris: "the Akrid sizes might be too big on LP1").

    python work\lp1ref\measure_akrid.py ours [--copy LP2z]     our build (door)
    python work\lp1ref\measure_akrid.py lp1                    real LP1 (lp1door; starts it safely if needed)
    python work\lp1ref\measure_akrid.py report                 -> work\scratch\compare\akrid\report.md

Per Akrid unit: mScale (uCoord +0x50) and the **effective skeleton scale** = median over bones of
|world(joint) - world(parent)| / bind bone length (bind lengths from the model file each game loads: LP1's MOD for
LP1, the LP2 MOD for ours). Bone lengths are rigid, so this is pose independent and includes every scale the game
applies (unit, class, variant, joint scale). Joints: LP1 unit +0x2D0 count / +0x2D4 array, ours +0x250 / +0x254
(0x90 each, world translation at +0x80). Also one free-camera shot per class (same offset from the unit, FOV 50,
time paused) and the player's standing skeleton height.
"""
import json
import math
import os
import shutil
import statistics
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "work", "door"))
sys.path.insert(0, os.path.join(ROOT, "work", "lp1-port"))
import mtlib  # noqa: E402

OUT = os.path.join(ROOT, "work", "scratch", "compare", "akrid")
os.environ.setdefault("LPC_AGENT", "mirror")
G = os.path.join(ROOT, "game")
LP1ARC = {"ak00": r"LP1ref\nativePC\ZZPack1\m10_s100.arc", "ak01": r"LP1ref\nativePC\ZZPack1\m00_s220.arc",
          "ak09": r"LP1ref\nativePC\ZZPack1\m00_s220.arc", "ak0b": r"LP1ref\nativePC\ZZPack1\m10_s100.arc",
          "ak0d": r"LP1ref\nativePC\ZZPack1\m00_s220.arc", "ak15": r"LP1ref\nativePC\ZZPack1\m10_s110.arc",
          "ak89": r"LP1ref\nativePC\ZZPack1\m20_s100.arc", "ak80": r"LP1ref\nativePC\ZZPack1\m20_s100.arc"}
A2 = r"LP2\nativePC\arcLp2Xml\autoArc"
LP2ARC = {"ak00": A2 + r"\uAk00.arc", "ak01": A2 + r"\uAk01.arc", "ak09": A2 + r"\uAk09.arc", "ak0b": A2 + r"\uAk0B.arc",
          "ak65": A2 + r"\uAk0D.arc", "ak15": A2 + r"\uAk15.arc", "ak89": A2 + r"\uAk89.arc", "ak80": A2 + r"\uAk72.arc"}
# class -> (LP1 model, our model)
MODEL = {"uAk00": ("ak00", "ak00"), "uAk01": ("ak01", "ak01"), "uAk09": ("ak09", "ak09"), "uAk0B": ("ak0b", "ak0b"),
         "uAk0D": ("ak0d", "ak65"), "uAk0E": ("ak0d", "ak65"), "uAk40": ("ak15", "ak15"), "uAk89": ("ak89", "ak89"),
         "uAk80": ("ak80", "ak80")}
FOLDER = {"ak89": "ak09", "ak80": "ak00", "ak65": "ak65"}
# where to look (stage, teleports that wake the groups)
PLAN = [("s104", [(-5746, -17974, 2156), (-2780, -17449, 9803), (-15761, -17239, -3067), (-12343, -17298, -14986)]),
        ("s111", [(475, 130, -14668), (873, 1579, -32286)]),
        ("s102", [(10530, -17033, -2871), (11196, -16918, -3253), (23235, -17173, 2415)])]

_bind = {}


def bind_lengths(side, key):
    """bone index -> (parent index, bind length) from the model file that side draws"""
    if (side, key) in _bind:
        return _bind[side, key]
    arc = (LP1ARC if side == "lp1" else LP2ARC)[key]
    want = ("model\\ak\\%s\\%s" % (FOLDER.get(key, key), key)).lower()
    for e in mtlib.Arc(os.path.join(G, arc)).entries:
        if e.name.lower().replace("/", "\\") == want and e.type in (0x1041BD9E, 0x58A15856):
            d = e.data
            nb = struct.unpack_from("<H", d, 6)[0]
            ob = struct.unpack_from("<I", d, 0x2C if side == "lp1" else 0x24)[0]
            _bind[side, key] = [struct.unpack_from("<BBBBff", d, ob + 24 * i)[1:6:4] for i in range(nb)]
            return _bind[side, key]
    raise KeyError(want)


def eff_scale(side, cls, joints, pos=None):
    key = MODEL[cls][0 if side == "lp1" else 1]
    bl = bind_lengths(side, key)
    if len(bl) != len(joints):
        return None, "joint count %d vs model %d" % (len(joints), len(bl))
    if pos and math.dist(joints[0], pos) > 3000:   # joints not posed here (asleep / not drawn yet): no measure
        return None, "joints %.0f m from the unit (not updated)" % (math.dist(joints[0], pos) / 100)
    r = []
    for i, (par, ln) in enumerate(bl):
        if par == 255 or ln < 5:
            continue
        a, b = joints[i], joints[par]
        r.append(math.dist(a, b) / ln)
    return (statistics.median(r) if r else None), "%d bones" % len(r)


class Ours:
    def __init__(self, copy):
        import door
        self.D, self.copy = door, copy

    def c(self, *a):
        return self.D.call(*[str(x) for x in a], instance=self.copy, agent="mirror")

    def reads(self, paths):
        out = []
        with open(self.D.PIPE_DIR + "lpc-door-" + self.copy, "r+b", buffering=0) as f:
            for i in range(0, len(paths), 50):
                ch = paths[i:i + 50]
                f.write("".join(json.dumps({"cmd": "read", "args": [p], "agent": "mirror"}) + chr(10) for p in ch).encode())
                buf = b""
                while buf.count(b"\n") < len(ch):
                    buf += f.read(65536)
                out += [json.loads(l).get("value") for l in buf.decode().splitlines() if l.strip()]
        return out

    def load(self, stage):
        self.c("warp", "lp1", stage[1:])
        time.sleep(9)
        self.c("cheat", "god", "on")
        self.c("cheat", "notarget", "on")
        self.c("party", "off")

    def goto(self, p):
        self.c("teleport", *p)

    def units(self):
        r = self.c("units", "--kind", "AH", "--limit", "0", "--raw")
        return [(u["class"], u["addr"], u.get("you", False), u["pos"]) for u in r.get("units", [])]

    def unit_info(self, addr):
        n, arr = self.reads(["@%s+0x250:u32" % addr, "@%s+0x254:u32" % addr])
        sc = self.reads(["@%s+0x50:vec3" % addr])[0]
        if not n or not arr or n > 300:
            return sc, []
        js = self.reads(["@0x%08X:vec3" % (arr + 0x90 * i + 0x80) for i in range(n)])
        return sc, [tuple(j[:3]) for j in js if j]

    def pause(self, on):
        self.c("time", "pause" if on else "resume")

    def shot(self, name, pose):
        self.c("freecam", "on")
        self.c("freecam", "pose", *pose, 50)
        time.sleep(1.2)
        a = self.c("shot")
        time.sleep(1.0)
        self.c("freecam", "off")
        if a.get("ok"):
            dst = os.path.join(OUT, name + "_ours.png")
            shutil.copy2(a["file"], dst)
            return dst


class Lp1:
    def __init__(self):
        import lp1door as L
        self.L = L

    def load(self, stage):
        L = self.L
        if not L.door_open():
            L.start(1200, agent="mirror")
            L.newgame(stage=stage)
        else:
            L.warp(stage)
        L.call("god", "on")
        L.call("notarget", "on")

    def goto(self, p):
        self.L.guard()
        self.L.call("teleport", *p)

    def units(self):
        r = self.L.call("units", "--kind", "AH", "--limit", "0", "--raw")
        return [(u["class"], u["addr"], u.get("you", False), u["pos"]) for u in r.get("units", [])]

    def _f(self, addr, n):
        v = self.L.call("read", "0x%08X" % addr, n).get("values") or []
        return [x[1] for x in v if x]

    def _u(self, addr):
        v = self.L.call("read", "0x%08X" % addr, 1).get("values") or []
        return int(v[0][0], 16) if v and v[0] else 0

    def unit_info(self, addr):
        a = int(addr, 16)
        sc = self._f(a + 0x50, 3)
        n, arr = self._u(a + 0x2D0), self._u(a + 0x2D4)
        if not n or not arr or n > 300:
            return sc, []
        return sc, [tuple(self._f(arr + 0x90 * i + 0x80, 3)) for i in range(n)]

    def pause(self, on):
        self.L.call("time", "pause" if on else "resume")

    def shot(self, name, pose):
        L = self.L
        L.call("freecam", "pose", *pose, 50)
        time.sleep(1.2)
        a = L.shot(name + "_lp1")
        L.call("freecam", "off")
        if a.get("ok"):
            dst = os.path.join(OUT, name + "_lp1.png")
            shutil.copy2(a["png"], dst)
            return dst


def measure(side_name, side):
    os.makedirs(OUT, exist_ok=True)
    res = {"side": side_name, "time": time.strftime("%Y-%m-%d %H:%M:%S"), "units": [], "player": [], "shots": {}}
    shot_done = set()
    for stage, tps in PLAN:
        side.load(stage)
        for tp in tps:
            side.goto(tp)
            time.sleep(5)
            side.pause(True)
            per = {}
            for cls, addr, you, pos in side.units():
                if you:
                    sc, js = side.unit_info(addr)
                    if js:
                        res["player"].append({"stage": stage, "class": cls, "scale": sc, "height": max(j[1] for j in js) - min(j[1] for j in js)})
                    continue
                if cls not in MODEL or per.get(cls, 0) >= 4:
                    continue
                per[cls] = per.get(cls, 0) + 1
                sc, js = side.unit_info(addr)
                e, why = eff_scale(side_name, cls, js, pos) if js else (None, "no joints")
                res["units"].append({"stage": stage, "class": cls, "pos": pos, "scale": sc, "eff": e, "why": why})
                if cls not in shot_done and e:
                    # camera 6 m out on +x/+z and 3 m up from the unit, looking at it 1.5 m up (same in both games)
                    pose = [pos[0] + 425, pos[1] + 300, pos[2] + 425, pos[0], pos[1] + 150, pos[2]]
                    res["shots"][cls] = side.shot("%s_%s" % (cls, stage), pose)
                    shot_done.add(cls)
            side.pause(False)
    with open(os.path.join(OUT, side_name + ".json"), "w") as f:
        json.dump(res, f, indent=1)
    print(side_name, len(res["units"]), "units,", len(res["shots"]), "shots")


def report():
    s = {k: json.load(open(os.path.join(OUT, k + ".json"))) for k in ("lp1", "ours") if os.path.exists(os.path.join(OUT, k + ".json"))}
    md = ["# Akrid size, LP1 vs ours (measure_akrid.py, %s)" % time.strftime("%Y-%m-%d %H:%M"), "",
          "| class | LP1 mScale | LP1 skeleton scale (median, n) | ours mScale | ours skeleton scale (median, n) | ours / LP1 |", "|---|---|---|---|---|---|"]
    classes = sorted({u["class"] for d in s.values() for u in d["units"]})
    for c in classes:
        cell = {}
        for k, d in s.items():
            us = [u for u in d["units"] if u["class"] == c and u["eff"]]
            sc = sorted({tuple(round(v, 3) for v in u["scale"]) for u in d["units"] if u["class"] == c and u["scale"]})
            cell[k] = (statistics.median(u["eff"] for u in us) if us else None, len(us), sc)
        a, b = cell.get("lp1", (None, 0, [])), cell.get("ours", (None, 0, []))
        ratio = "%.3f" % (b[0] / a[0]) if a[0] and b[0] else "-"
        md.append("| %s | %s | %s | %s | %s | %s |" % (c, a[2][:3], "%.3f (%d)" % (a[0], a[1]) if a[0] else "-", b[2][:3],
                                                     "%.3f (%d)" % (b[0], b[1]) if b[0] else "-", ratio))
    md += ["", "Player standing skeleton height (max - min joint y): " + "; ".join(
        "%s %s %.0f cm" % (k, d["player"][0]["class"], statistics.median(p["height"] for p in d["player"])) for k, d in s.items() if d["player"])]
    open(os.path.join(OUT, "report.md"), "w").write("\n".join(md) + "\n")
    print("\n".join(md))


if __name__ == "__main__":
    w = sys.argv[1] if len(sys.argv) > 1 else "report"
    if w == "ours":
        copy = sys.argv[sys.argv.index("--copy") + 1] if "--copy" in sys.argv else "LP2z"
        measure("ours", Ours(copy))
    elif w == "lp1":
        import lp1door as L
        try:
            measure("lp1", Lp1())
        finally:
            if L.door_open() and L.mine("mirror"):
                L.stop()
    report()
