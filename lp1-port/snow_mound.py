"""Snow-coloured dig mounds for LP1 stages (Cache, 2026-11-02).

LP2's dig mounds (uOm8100 / 8103 / 8104, the "Q Dig" piles over buried weapons and VS) use a dark dirt colour map.
In LP1's snow stages Chris wants them snow-coloured. This writes a recoloured copy of each mound's colour map
(`model\\om\\om810x\\om810x_BM-00`, BC3 512x512, 5 mips) to

    game\\LP2\\nativePC\\lpc\\snowmound\\om810x_BM-00.tex

Only the colour changes: every BC3 colour block keeps its indices and alpha; its two 565 end points are mapped through
one affine function of their luminance (dark dirt -> shaded snow, light dirt -> bright blue-white snow), so the
texture's own detail (clods, streaks) survives as snow relief. The normal map (`_NM-00`) and the mask (`_MM-00`) stay
LP2's, so the mound keeps its bumps and specular. The DLL also moves each mound from LP2's dim light group 0x800000
to the sun group 0x2000 in LP1 stages; without that even a white map comes out tan.

The textures are swapped in at run time, LP1 stages only (`work\\dll\\src\\lp1_snowmound.cpp`): the mound models are
always resident (aPowerOn, loaded at boot), so a scene-scoped redirect line never sees them requested again.

python snow_mound.py [--out <lpc>] [--dry]
Source: game\\LP2\\nativePC\\arcXmlTmpPC\\aPowerOn.arc (a copy of the Steam install; read only).
"""
import argparse, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_tex

POWERON = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC", "aPowerOn.arc")
OUT = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
# only uOm8100: the mound LP1 uses (all 15 LP1 piles have userData[2] = 0). uOm8103 / uOm8104 are LP2's rubble and
# scrap-metal piles (aArea_2_01 ...): snow would be wrong on them, and LP1 never asks for them.
MODELS = ("om8100",)
# snow albedo at the dirt texture's darkest / brightest luminance (sRGB bytes)
# (measured in LP2x s104 with the mound in light group 0x2000, see lp1_snowmound.cpp: these sit next to the snow
# ground in sun and in shade; the first try, 168..238, was blown out)
SNOW_DARK = (118, 130, 150)
SNOW_LIGHT = (185, 198, 215)
SHADOW_PASS = 0x0008   # rModel mesh pass-mask bit of the shadow-caster pass (LP2 terrain 0xFDF7 has it off)
MIN_SPAN = 80.0   # luminance span mapped onto SNOW_DARK..SNOW_LIGHT at least


def c565(c):
    return ((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def to565(r, g, b):
    r, g, b = (max(0, min(255, int(round(v)))) for v in (r, g, b))
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def lum(rgb):
    return 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2]


def recolor(tex):
    a, b, c, fmt = struct.unpack_from("<IIII", tex, 4)
    mips = (b >> 4) & 31
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    assert fmt == 23 and (b & 15) == 2 and ((b >> 9) & 0xFF) == 1, "expected a 2D BC3 colour map (format %d)" % fmt
    offs = list(struct.unpack_from("<%dI" % mips, tex, 0x14)) + [len(tex)]
    # luminance range of the top mip's end points (2nd / 98th percentile), so the mapping uses the whole snow range
    ls = []
    for o in range(offs[0], offs[1], 16):
        c0, c1 = struct.unpack_from("<HH", tex, o + 8)
        ls += [lum(c565(c0)), lum(c565(c1))]
    ls.sort()
    lo, hi = ls[len(ls) // 50], ls[-len(ls) // 50 - 1]
    if hi - lo < MIN_SPAN:                 # a near-uniform map (om8100): keep its detail subtle, not stretched
        mid = (lo + hi) / 2
        lo, hi = mid - MIN_SPAN / 2, mid + MIN_SPAN / 2
    out = bytearray(tex)
    for m in range(mips):
        for o in range(offs[m], offs[m + 1], 16):
            c0, c1 = struct.unpack_from("<HH", tex, o + 8)
            n = []
            for cc in (c0, c1):
                t = (lum(c565(cc)) - lo) / max(1.0, hi - lo)
                t = max(0.0, min(1.0, t))
                n.append(to565(*(d + (l - d) * t for d, l in zip(SNOW_DARK, SNOW_LIGHT))))
            # BC3 colour blocks always use 4-colour mode, so the order of the end points doesn't matter
            struct.pack_into("<HH", out, o + 8, n[0], n[1])
    return bytes(out), dict(w=w, h=h, mips=mips, lum_lo=round(lo, 1), lum_hi=round(hi, 1))


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    arc = mtlib.Arc(POWERON)
    tid = mtlib.type_id("rTexture")
    lines = ["# LP1 stages only: resident mound texture -> ours (work\\lp1-port\\snow_mound.py; read by "
             "work\\dll\\src\\lp1_snowmound.cpp)"]
    for m in MODELS:
        kinds = [("BM-00", recolor)]
        for suffix, fn in kinds:
            name = "model\\om\\%s\\%s_%s" % (m, m, suffix)
            e = next((e for e in arc.entries if e.type == tid and e.name.lower() == name.lower()), None)
            if e is None:
                print("missing in aPowerOn:", name)
                continue
            data, info = fn(e.data)
            assert lp1_tex.parse_lp2(data) == lp1_tex.parse_lp2(e.data) and len(data) == len(e.data)
            rel = "lpc\\snowmound\\%s_%s" % (m, suffix)
            print(name, "->", rel, info)
            lines.append("%s\t%s" % (e.name, rel))
            if not a.dry:
                write(os.path.join(a.out, "snowmound", "%s_%s.tex" % (m, suffix)), data)
        # no shadow: the mound's hard, near-black cast shadow on LP1 ground read as a dark plate along its edge (Chris).
        # Mesh pass-mask bit 0x0008 = the shadow-caster pass (tested: clearing it removes only the shadow); the DLL
        # clears it in LP1 stages. The line carries the first mesh's mask / vertex count so the DLL finds the table.
        mid = mtlib.type_id("rModel")
        e = next((e for e in arc.entries if e.type == mid and e.name.lower() == ("model\\om\\%s\\%s" % (m, m)).lower()), None)
        if e is not None:
            nmesh, = struct.unpack_from("<H", e.data, 8)
            moff, = struct.unpack_from("<I", e.data, 0x30)
            mask, verts = struct.unpack_from("<HH", e.data, moff)
            lines.append("meshmask\t%s\t%04x\t%d\t%d\t%04x" % (e.name, mask, verts, nmesh, SHADOW_PASS))
            print(e.name, "meshes", nmesh, "first mask %04X verts %d -> clear %04X" % (mask, verts, SHADOW_PASS))
    if not a.dry:
        write(os.path.join(a.out, "snowmound", "swap.txt"), ("\r\n".join(lines) + "\r\n").encode("ascii"))
    print("%d lines %s" % (len(lines) - 1, "checked (dry)" if a.dry else "written + snowmound\\swap.txt"))


if __name__ == "__main__":
    main()
