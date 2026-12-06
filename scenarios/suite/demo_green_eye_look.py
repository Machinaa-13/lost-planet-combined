r"""Cine11 2026-12-04 (m01-CS14, Chris: the Green Eye in the cut-scenes "does not look right"). Three converter rules:
  - LP1 demo lights by mAttr (lp1_demo.LIGHT_ATTR): attr 2 = SH, diffuse only -> LP2 colour / 2, mDiffuseFactor 2
    (mBalance 1: no specular); attr 8 = per-pixel -> colour x (1 + d) / 2, mDiffuseFactor 2d / (1 + d). The Green Eye's
    lights (ak_front / ak_back, group 8 -> 0x800000) are attr 2: before, they put a blue-white specular on it.
  - Demo Akrid models get a uniform scene-grey reflection cube in their _CM slot (lp1_demo.AK_CUBE; LP2's area cube
    made the body chrome).
  - Strip emitters of the Green Eye's demo sets (effect\em_AK\em_ak1000, d22x01_02_a / d22x02_031 sac halos) sit on
    their strip line's joint (lp1_demo_fx.DEMO_STRIPS, GreenEye2's strip_place).
Checks: data (cube in ak10.mod, strip_placed in both fx reports); game: d22x01 at f712, the demo's Akrid lights have
mBalance 1 and the attr-8 sp_Light a balance below 0 (2d / (1 + d) - 1); a shot."""
import json
import os
import struct
import sys
import time

NAME = "Green Eye in the cut-scenes: LP1 light attributes, scene-grey reflection, sac halos on their strips (Cine11)"
NEEDS = "lp1 223"
TAGS = ("lp1", "demo", "s223", "ak10", "greeneye", "cine11")
XFAIL = None

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))     # D:\Lost Planet Combined
AKRID_GROUP = 0x800000                                            # LP1 group 8 << 20 (lp1_demo.lp2_light_group)


def mod_textures_and_cm(path):
    d = open(path, "rb").read()
    n, o = struct.unpack_from("<I", d, 0x1C)[0], struct.unpack_from("<I", d, 0x2C)[0]
    names = [d[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(n)]
    om = o + 64 * n
    cm = []
    for k in range(struct.unpack_from("<H", d, 0x0A)[0]):
        w = struct.unpack_from("<40I", d, om + 0xA0 * k)
        if (w[0] & 0xFF) == 7 and not any(w[3:12]):
            continue
        cm.append(w[9])
    return names, cm


def play_to(s, demo, frame, timeout=150.0):
    for i in range(120):
        if s.call("mission", "demo", "status").get("state") == "idle":
            break
        if i % 5 == 4:
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", demo)
    t0 = time.time()
    fr = -1
    while time.time() - t0 < timeout:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", -1)
        if d.get("state") == "playing" and fr >= frame:
            s.pause()
            return fr
        s.sleep(0.05)
    return fr


def run(s):
    nat = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    mod = os.path.join(nat, "demo", "model", "ak10.mod")
    s.check("lpc\\demo\\model\\ak10.mod converted", os.path.exists(mod))
    if os.path.exists(mod):
        names, cm = mod_textures_and_cm(mod)
        k = next((i + 1 for i, n in enumerate(names) if n.lower().endswith("ak_env_cm")), 0)
        s.check("ak10.mod lists the scene-grey cube ak_env_CM", k > 0, textures=names)
        s.check("every colour material of ak10 uses it (_CM slot)", k > 0 and cm and all(c == k for c in cm), slots=cm[:6])
        s.check("ak_env_CM.tex written", os.path.exists(os.path.join(nat, "demo", "model", "ak10", "ak_env_CM.tex")))
    for demo in ("d22x01", "d22x02"):
        rp = os.path.join(nat, "fx", "demo", demo, "fx_report.json")
        rep = json.load(open(rp)) if os.path.exists(rp) else {}
        s.number("%s_strip_placed" % demo, rep.get("strip_placed", 0))
        s.check("%s: Green Eye strip elements placed on their lines" % demo, rep.get("strip_placed", 0) > 0)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("mission", "demo", "skip")))
    fr = play_to(s, "d22x01", 712)
    s.check("d22x01 reached frame 712", fr >= 712, frame=fr)
    ak, spec = [], []
    for u in s.ok("units", "--class", "uInfiniteLight", "--kind", "all", "--raw", "--limit", "0")["units"]:
        if u.get("line") != 8:
            continue
        g = s.read("@%s+0x28:u32" % u["addr"], 0)
        b = s.read("@%s+0x2C:f32" % u["addr"], 0.0)
        if g == AKRID_GROUP:
            ak.append(round(b, 3))
        elif g & 0x1000000 and g & 0x400000:   # sp_Light: LP1 group 20 (humans + squad), attr 8
            spec.append(round(b, 3))
    s.check("the demo's Akrid lights are diffuse only (mBalance 1)", len(ak) >= 2 and all(abs(b - 1.0) < 1e-3 for b in ak), balances=ak)
    s.check("sp_Light (attr 8) keeps a specular balance below 0", bool(spec) and all(-1.0 <= b < 0.0 for b in spec), balances=spec)
    f = s.shot()
    if f:
        s.log("   d22x01 f%.0f shot: %s" % (fr, f))
    s.resume()
    s.call("mission", "demo", "skip")
    s.sleep(3.0)
