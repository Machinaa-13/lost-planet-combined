"""QA (Thermal): decode an LP1 (v0x70) or LP2 (v0x87) TEX top mip to PNG (DXT1/DXT5/BGRA8). Stdlib only.
python qa_tex_png.py <arc> <entry name> <out.png> [lp1|lp2]"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import mtlib
from qa_render import png

def c565(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)

def decode(d, game):
    if game == "lp1":
        w, h = struct.unpack_from("<HH", d, 0x0C)
        fcc = d[0x14:0x18]
        cube = (d[6] & 15) == 3
        off = struct.unpack_from("<I", d, 0x28 + (0x6C if cube else 0))[0]
        kind = "DXT1" if fcc == b"DXT1" else ("DXT5" if fcc == b"DXT5" else "RAW")
    else:
        a, b, fmt = struct.unpack_from("<III", d, 8)
        w, h = (a >> 17) & 0x1FFF, b & 0x1FFF
        off = struct.unpack_from("<I", d, 0x14)[0]
        kind = "DXT1" if fmt in (19, 25) else ("RAW" if fmt == 39 else "DXT5")
    rgb = bytearray(w * h * 3)
    if kind == "RAW":
        for i in range(w * h):
            rgb[i*3:i*3+3] = bytes((d[off+i*4+2], d[off+i*4+1], d[off+i*4]))
        return w, h, rgb
    bs = 8 if kind == "DXT1" else 16
    bw, bh = max(1, w // 4), max(1, h // 4)
    for by in range(bh):
        for bx in range(bw):
            o = off + (by * bw + bx) * bs + (8 if bs == 16 else 0)
            c0, c1, bits = struct.unpack_from("<HHI", d, o)
            p0, p1 = c565(c0), c565(c1)
            if c0 > c1 or bs == 16:
                pal = [p0, p1, tuple((2*a+b)//3 for a, b in zip(p0, p1)), tuple((a+2*b)//3 for a, b in zip(p0, p1))]
            else:
                pal = [p0, p1, tuple((a+b)//2 for a, b in zip(p0, p1)), (0, 0, 0)]
            for py in range(4):
                for px in range(4):
                    x, y = bx*4+px, by*4+py
                    if x < w and y < h:
                        i = (y*w+x)*3
                        rgb[i:i+3] = bytes(pal[(bits >> (2*(py*4+px))) & 3])
    return w, h, rgb

if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    arcp, name, out = sys.argv[1:4]
    game = sys.argv[4] if len(sys.argv) > 4 else "lp1"
    a = mtlib.Arc(arcp)
    e = next(e for e in a.entries if e.name.lower() == name.lower() and e.type in (mtlib.lp1_type_id("rTexture"), mtlib.type_id("rTexture")))
    w, h, rgb = decode(e.data, game)
    png(out, w, h, rgb); print(out, w, h)
