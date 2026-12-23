#!/usr/bin/env python3
r"""LP1 camera style: matched shots and numbers, real LP1 vs ours LP1-style vs ours Combined (Optic 2026-11-08).

    python work-Optic\scenarios\lp1cam_compare.py ours s104 [--copy LP2q]        ours: Combined + LP1 style
    python work-Optic\scenarios\lp1cam_compare.py lp1 s104 [--instance LP1q]     real LP1 (already in that stage)
    python work-Optic\scenarios\lp1cam_compare.py report s104                     index.html + summary.md

Same pose on both sides: the stage's pose (position, yaw) below, the camera put behind the character (ours: door
`mission tut camreset 1`; LP1: lp1door `camreset`), level. Then: standing, running (W held 1 s, shot while running),
aiming (ours: dev.keys2 Z = LP2's zoom in; LP1: no zoom key reaches it through the rig, so LP1's zoom is the FOV rule
50 / 2 from its zoom table). Numbers per shot: camera height above the feet, distance behind, sideways offset, pitch,
FOV. Out: work\scratch\optic\compare\<stage>\ (<view>_lp1.png, _lp1style.png, _combined.png, <side>.json).
"""
import json
import math
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "work", "scratch", "optic", "compare")
sys.path.insert(0, os.path.join(ROOT, "work", "door"))
sys.path.insert(0, os.path.join(ROOT, "work", "lp1ref"))

POSES = {   # stage: position (cm, the player's feet) and camera yaw (degrees, atan2(x, z) of the view direction)
    "s104": {"pos": (1849.0, -17447.2, 7402.0), "yaw": -30.0},   # ours starts facing -30 (LP1 -35)
    "s223": {"pos": (19497.0, 3.7, -49330.0), "yaw": -90.0},   # the stage start, facing the first gate
}


def geo(pp, cp, ct, fov):
    dx, dz = cp[0] - pp[0], cp[2] - pp[2]
    tx, tz = ct[0] - cp[0], ct[2] - cp[2]
    th = math.hypot(tx, tz)
    return {"height": round(cp[1] - pp[1], 1), "back": round(-(dx * tx + dz * tz) / th, 1) if th else 0.0,
            "side": round((dx * tz - dz * tx) / th, 1) if th else 0.0,
            "pitch": round(math.degrees(math.atan2(ct[1] - cp[1], th)), 2), "fov": round(float(fov), 2),
            "yaw": round(math.degrees(math.atan2(tx, tz)), 1)}


# ------------------------------------------------------------------ ours
class Ours:
    def __init__(self, copy):
        import door as D
        self.D, self.copy = D, copy

    def c(self, *a):
        return self.D.call(a[0], *[str(x) for x in a[1:]], instance=self.copy, agent="Optic")

    def snap(self):
        self.c("time", "pause")
        time.sleep(0.15)
        cam, pl = self.c("read", "camera"), self.c("read", "player")
        g = geo(pl["pos"], cam["pos"], cam["target"], cam["fov"])
        g["pos"] = [round(v, 1) for v in pl["pos"]]
        r = self.c("shot")
        self.c("time", "resume")
        g["shot"] = r.get("path") or r.get("file") or r.get("png")
        return g

    def behind(self, yaw=None):
        if yaw is not None:  # face the pose's yaw: uCoord mQuat (+0x40) about y, the same convention as LP1's teleport
            h = math.radians(yaw) / 2
            self.c("write", "@player+0x44:f32", "%.6f" % math.sin(h), "--unsafe")
            self.c("write", "@player+0x4C:f32", "%.6f" % math.cos(h), "--unsafe")
            time.sleep(0.3)
        self.c("mission", "tut", "camreset", "1")
        time.sleep(0.6)

    def run(self, stage):
        res = {}
        self.c("write", "shot.hideParty", "0")
        self.c("party", "off")
        pose = POSES[stage]
        for style, tag in ((0, "combined"), (1, "lp1style")):
            self.c("write", "feel.lp1CamStyle", style)
            if pose["pos"]:
                self.c("teleport", *pose["pos"])
            time.sleep(1.0)
            self.behind(pose["yaw"])
            self.behind()
            res["stand_" + tag] = self.snap()
            self.c("write", "dev.keys", 1)
            time.sleep(1.0)
            res["run_" + tag] = self.snap()
            self.c("write", "dev.keys", 0)
            time.sleep(0.8)
            if pose["pos"]:
                self.c("teleport", *pose["pos"])
            time.sleep(0.8)
            self.behind(pose["yaw"])
            self.behind()
            self.c("write", "dev.keys2", 1)
            time.sleep(0.15)
            self.c("write", "dev.keys2", 0)
            time.sleep(1.3)
            res["aim_" + tag] = self.snap()
            self.c("write", "dev.keys2", 1)   # zoom back out (LP2's Z cycles: normal -> zoom -> normal)
            time.sleep(0.15)
            self.c("write", "dev.keys2", 0)
            time.sleep(1.0)
        return res


# ------------------------------------------------------------------ LP1
class Lp1:
    def __init__(self, inst):
        import lp1door as L
        L.set_instance(inst)
        os.environ.setdefault("LPC_AGENT", "Optic")
        self.L = L

    def snap(self, name):
        st = self.L.call("status")
        p, cam = st["player"], st["camera"]
        g = geo(p["pos"], cam["pos"], cam["target"], cam["fov"])
        g["pos"] = [round(v, 1) for v in p["pos"]]
        g["shot"] = (self.L.shot("optic_" + name) or {}).get("png")
        return g

    def run(self, stage, yaw=None, pos=None):
        res = {}
        L = self.L
        L.call("god", "on")
        L.call("notarget", "on")
        pose = POSES[stage]
        pos = pos or pose["pos"]
        yaw = pose["yaw"] if yaw is None else yaw
        if pos:
            L.call("teleport", *[str(v) for v in pos], str(yaw))
        time.sleep(1.0)
        L.call("camreset")
        time.sleep(0.8)
        res["stand_lp1"] = self.snap("stand")
        L.call("hold", "11", "1")   # DIK W
        time.sleep(1.0)
        res["run_lp1"] = self.snap("run")
        L.call("hold", "11", "0")
        return res


def save(stage, side, data):
    d = os.path.join(OUT, stage)
    os.makedirs(d, exist_ok=True)
    for k, g in data.items():
        src = g.get("shot")
        if src and os.path.exists(src):
            dst = os.path.join(d, "%s.png" % k)
            shutil.copyfile(src, dst)
            g["shot"] = dst
    with open(os.path.join(d, side + ".json"), "w") as f:
        json.dump(data, f, indent=1)
    for k, g in data.items():
        print(k, {x: g[x] for x in ("height", "back", "side", "pitch", "fov")})


def report(stage):
    d = os.path.join(OUT, stage)
    data = {}
    for side in ("ours", "lp1"):
        p = os.path.join(d, side + ".json")
        if os.path.exists(p):
            data.update(json.load(open(p)))
    rows = []
    for view in ("stand", "run", "aim"):
        for tag in ("lp1", "lp1style", "combined"):
            g = data.get("%s_%s" % (view, tag))
            if g:
                rows.append("| %s | %s | %.1f | %.1f | %.1f | %.2f | %.1f |" % (view, tag, g["height"], g["back"], g["side"], g["pitch"], g["fov"]))
    md = ["# LP1 camera style, %s: real LP1 vs ours" % stage, "",
          "| view | camera | height above feet (cm) | behind (cm) | sideways (cm) | pitch (deg) | FOV |",
          "|---|---|---|---|---|---|---|"] + rows
    open(os.path.join(d, "summary.md"), "w").write("\n".join(md) + "\n")
    html = ["<html><body style='background:#111;color:#ddd;font-family:sans-serif'><h2>LP1 camera style %s</h2>" % stage]
    for view in ("stand", "run", "aim"):
        html.append("<h3>%s</h3><div style='display:flex;gap:8px'>" % view)
        for tag in ("lp1", "lp1style", "combined"):
            if os.path.exists(os.path.join(d, "%s_%s.png" % (view, tag))):
                g = data["%s_%s" % (view, tag)]
                html.append("<figure><img src='%s_%s.png' width=520><figcaption>%s: %.0f cm up, %.0f back, %.0f side, FOV %.0f</figcaption></figure>"
                            % (view, tag, tag, g["height"], g["back"], g["side"], g["fov"]))
        html.append("</div>")
    open(os.path.join(d, "index.html"), "w").write("\n".join(html) + "</body></html>")
    print("\n".join(md))


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    side, stage = sys.argv[1], sys.argv[2]
    opt = dict(zip(sys.argv[3::2], sys.argv[4::2]))
    if side == "ours":
        save(stage, "ours", Ours(opt.get("--copy", "LP2q")).run(stage))
    elif side == "lp1":
        yaw = float(opt["--yaw"]) if "--yaw" in opt else None
        pos = tuple(float(v) for v in opt["--pos"].split(",")) if "--pos" in opt else None
        save(stage, "lp1", Lp1(opt.get("--instance", "LP1q")).run(stage, yaw, pos))
    else:
        report(stage)
