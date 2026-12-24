r"""Paint2 2026-12-22: LP1's baked per-vertex shade (4th byte of the tangent) is in the models where it was measured to come
closer to LP1: the Vital Suits and the Dongo (lp1_shade.py ON; people, Sepias and cut-scenes were tried and are off).
Reads the copy's own model files, no stage needed.
  1. every model below: the shade's mean is what LP1's bytes give (+-6).
  2. the cut-scene faces (8-weight skin, LP1 has no shade there: its byte is a bone weight, 0) aren't blacked out: at
     most 5 % of a face model's vertices under 40.
Data: lp1_akspec.py; lp1_vs08.py --model vs04 | vs05 | vs08 | vs00. --vertex-shade none = the files of before."""
import os
import struct

NAME = "LP1's per-vertex shade in the Vital Suits and the Dongo (cut-scene faces stay unshaded)"
NEEDS = None
TAGS = ("lp1", "look", "data")
XFAIL = None

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
# means of our converted models, which copy LP1's bytes vertex by vertex (255 = the shade is lost)
MEAN = {"akrid/spec/ak09": 148, "vs/vs00/vs00_full": 132, "vs/vs04/vs04_full": 147, "vs/vs05/vs05_full": 134,
        "vs/vs08/vs08_full": 217}
FACES = ("demo/model/hm90", "demo/model/hm91", "demo/model/hm92", "demo/model/hm94")
LAYOUTS = (0x14D40019, 0xC31F2014, 0x01CB8011)     # position +0, tangent +12: the shade is byte 15


def shade(path):
    d = open(path, "rb").read()
    h = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
    nmesh, o_mesh, o_vb, out = h[2], h[13], h[14], []
    for i in range(nmesh):
        m = struct.unpack_from("<HHIBBBBIII", d, o_mesh + 0x30 * i)
        n, stride, first, off, fmt = m[1], m[5], m[7], m[8], m[9]
        if fmt in LAYOUTS:
            o = o_vb + off + stride * first + 15
            out += d[o:o + stride * n:stride]
    return out


def run(s):
    lpc = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    for rel, want in sorted(MEAN.items()):
        p = os.path.join(lpc, *rel.split("/")) + ".mod"
        w = shade(p) if os.path.exists(p) else []
        s.check("1. %s has LP1's shade" % rel, bool(w) and abs(sum(w) / len(w) - want) <= 6,
                mean=round(sum(w) / len(w), 1) if w else "no file", want=want)
    for rel in FACES:
        p = os.path.join(lpc, *rel.split("/")) + ".mod"
        w = shade(p) if os.path.exists(p) else []
        dark = sum(1 for x in w if x < 40) / len(w) if w else 1.0
        s.check("2. %s: no blacked-out face" % rel, dark <= 0.05, dark_share=round(dark, 3))
