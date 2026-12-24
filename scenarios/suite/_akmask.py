r"""Hive10 2026-12-23: is LP1's specular mask (_MM) really on our Akrid? LP2 ships a white dummy for these models; without
LP1's map their sheen is up to 6 x LP1's. The picture and light checks of s111_walker_sheen / s111_akrid_sheen pass
without it too, so this looks at the installed files (python lp1-port/lp1_akspec.py)."""
import os
import struct
import sys

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SPEC = "lpc\\akrid\\spec\\"
MASKED = ("ak05", "ak0a", "ak0b", "ak12", "ak16", "ak17", "ak1c", "ak20", "ak21", "ak25")   # LP2's _MM is white


def lpc_of(s):
    return os.path.join(os.path.dirname(WORK), "game", s.copy, "nativePC", "lpc")


def mask_mean(path):
    """Mean of a converted _MM's colour, 0..255 (LP1's 40..150, a missing mask 255)."""
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_texdec
    t = open(path, "rb").read()
    _, b, c, f = struct.unpack_from("<IIII", t, 4)
    px = lp1_texdec.decode(19 if f in (19, 25) else 23, (b >> 17) & 0x1FFF, c & 0x1FFF, t[struct.unpack_from("<I", t, 0x14)[0]:])
    v = [px[i] for i in range(len(px)) if i % 4 != 3]
    return sum(v) / len(v)


def bad_masks(lpc, keys=MASKED):
    """-> ({model: why}, {model: mask mean}); no entry in the first = LP1's mask is bound, listed and not white."""
    bad, mean = {}, {}
    try:
        table = open(os.path.join(lpc, "akrid", "redirect_lp1_akspec.txt"), encoding="latin1").read().lower()
    except OSError:
        return {k: "no redirect_lp1_akspec.txt" for k in keys}, mean
    for k in keys:
        try:
            d = open(os.path.join(lpc, "akrid", "spec", k + ".mod"), "rb").read()
        except OSError:
            bad[k] = "no " + k + ".mod"
            continue
        h = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
        tex = [d[h[12] + 64 * i:h[12] + 64 * i + 64].split(b"\0")[0].decode("latin1").lower() for i in range(h[8])]
        mm = [t for t in tex if "_mm" in t.split("\\")[-1]]
        ours = [t for t in mm if t.startswith(SPEC)]
        if "\t" + SPEC + k not in table:
            bad[k] = "model not in the table"
        elif not mm or len(ours) != len(mm):
            bad[k] = "LP2's mask bound: %s" % ([t for t in mm if t not in ours] or "none")
        else:
            for t in ours:
                p = os.path.join(lpc, *t.split("\\")[1:]) + ".tex"
                if "rtexture\t" + t + "\t" not in table:
                    bad[k] = t + " not in the table"
                elif not os.path.exists(p):
                    bad[k] = t + ".tex missing"
                else:
                    mean[k] = round(mask_mean(p))
                    if mean[k] > 200:
                        bad[k] = "%s is white (%d)" % (t, mean[k])
    return bad, mean
