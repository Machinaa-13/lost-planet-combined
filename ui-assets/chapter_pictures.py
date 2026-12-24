"""Chapter preview pictures for the campaign menu (Pixel, 2026-11-02).

Reads the player's own game data and writes one PNG per playable level plus an index:
  <out>\\lp2_<ep>_<ch>.png   LP2 chapters (keys match the area classes aArea_<ep>_<ch>)
  <out>\\lp1_s<NNN>.png      LP1 stages (keys from nativePC\\lpc\\stages.txt)
  <out>\\chapters.csv        key, title, source, width, height, kind

Sources:
  LP2: the campaign menu's own per-part pictures, arcXmlTmpPC\\aCampaign.arc, rTexture
       flash\\dds\\ID100_C_BG<ep><part:02>_ID_HQ (21 of them: one per episode part, 512x512, a circular picture).
       Texture format 42 = BC3 blocks holding YCbCr: alpha = Y, red = Cr, blue = Cb (green unused, always 255).
       Every chapter of a part gets that part's picture. Episode 1 part 0 (aArea_1_08 / 1_14) has no picture of its
       own and gets part 1's (written as a fallback in the csv). Output: the circle cropped to a square, RGBA, outside
       the circle transparent.
  LP1: source-files\\LP1 holds no mission-select pictures (only PDA maps). Until LP1's menu archives are available,
       frames from LP1's own title movies are used where Thermal placed them on a stage (notes\\lp1-visual-qa.md):
       work\\scratch\\thermal\\ref\\<movie>\\<frame>.bmp, 640x360. Other stages are left missing (menu placeholder).

The PNGs are derived from Capcom content: never commit them. Stdlib only.

  python -I chapter_pictures.py [--lp2 <nativePC>] [--frames <dir>] [--out <dir>] [--force]
Stops cleanly between pictures when work\\STOP exists; already written pictures are skipped unless --force.
"""
import argparse, csv, os, re, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.append(os.path.join(WORK, "lp1-port"))
import lpcio  # noqa: E402

TEXTURE = 0x241F5DEB  # CRC-based MT type ID of rTexture (LP2)

# LP1 stage -> title-movie frame (Thermal's placement, notes\lp1-visual-qa.md §2 and §5)
LP1_FRAMES = {
    "s111": ("tm1", "tm1_040006", "high: titlemenu1 = s111 hive core"),
    "s131": ("tm2", "tm2_112512", "high: titlemenu2 = s131 red-domed fortress"),
    "s104": ("demo", "demo_005005", "medium-high: demoloop slope town"),
    "s602": ("tm3", "tm3_025025", "probable: titlemenu3 elevated road"),
    "s601": ("tm3", "tm3_065031", "probable: titlemenu3 dunes and bunker"),
}


# ------------------------------------------------------------------ small readers / writers
def arc_textures(path, want):
    """{name: data} for the rTexture entries of an MT .arc whose name satisfies want(name)."""
    out = {}
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"ARC\0":
        raise ValueError(path + ": not an ARC")
    n = struct.unpack_from("<H", d, 6)[0]
    for i in range(n):
        o = 8 + 0x50 * i
        name = d[o:o + 64].split(b"\0")[0].decode("latin1")
        typ, csize, size, off = struct.unpack_from("<IIII", d, o + 64)
        if typ != TEXTURE or not want(name):
            continue
        raw = d[off:off + csize]
        out[name] = zlib.decompress(raw) if csize != (size & 0x1FFFFFFF) or raw[:1] == b"\x78" else raw
    return out


def _c565(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


def bc3_decode(d, off, w, h):
    """BC3 (DXT5) -> RGBA bytes."""
    px = bytearray(w * h * 4)
    bw = (w + 3) // 4
    for by in range((h + 3) // 4):
        for bx in range(bw):
            o = off + (by * bw + bx) * 16
            a0, a1 = d[o], d[o + 1]
            abits = int.from_bytes(d[o + 2:o + 8], "little")
            if a0 > a1:
                ap = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
            else:
                ap = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
            c0, c1, bits = struct.unpack_from("<HHI", d, o + 8)
            p0, p1 = _c565(c0), _c565(c1)
            pal = [p0, p1, tuple((2 * a + b) // 3 for a, b in zip(p0, p1)), tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))]
            for k in range(16):
                x, y = bx * 4 + (k & 3), by * 4 + (k >> 2)
                if x < w and y < h:
                    i = (y * w + x) * 4
                    px[i:i + 3] = bytes(pal[(bits >> (2 * k)) & 3])
                    px[i + 3] = ap[(abits >> (3 * k)) & 7]
    return px


def write_png(path, w, h, px, ch):
    ct = {3: 2, 4: 6}[ch]
    stride = w * ch
    raw = b"".join(b"\0" + bytes(px[y * stride:(y + 1) * stride]) for y in range(h))

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)

    with lpcio.open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ct, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def read_bmp(path):
    """24/32-bit uncompressed BMP -> (w, h, RGB bytes)."""
    d = open(path, "rb").read()
    if d[:2] != b"BM":
        raise ValueError(path + ": not a BMP")
    off = struct.unpack_from("<I", d, 10)[0]
    w, h, _, bpp, comp = struct.unpack_from("<iiHHI", d, 18)
    if bpp not in (24, 32) or comp not in (0, 3):
        raise ValueError(path + ": unsupported BMP (%d bpp, compression %d)" % (bpp, comp))
    bytespp, flip = bpp // 8, h > 0
    h = abs(h)
    stride = (w * bytespp + 3) & ~3
    rgb = bytearray(w * h * 3)
    for y in range(h):
        row = off + (h - 1 - y if flip else y) * stride
        for x in range(w):
            b, g, r = d[row + x * bytespp:row + x * bytespp + 3]
            i = (y * w + x) * 3
            rgb[i], rgb[i + 1], rgb[i + 2] = r, g, b
    return w, h, rgb


# ------------------------------------------------------------------ LP2 campaign pictures
def lp2_part_picture(tex):
    """ID100_C_BG texture (format 42, YCbCr in BC3) -> (size, RGBA) of the circle cropped to a square."""
    a, b, fmt = struct.unpack_from("<III", tex, 8)
    w, h = (a >> 17) & 0x1FFF, b & 0x1FFF
    off = struct.unpack_from("<I", tex, 0x14)[0]
    if fmt != 42:
        raise ValueError("unexpected texture format %d (expected 42)" % fmt)
    px = bc3_decode(tex, off, w, h)
    # the picture is a disc; outside it Y = 0. Bounding box of Y > 0 gives centre and radius.
    xs, ys = [], []
    for y in range(h):
        row = px[y * w * 4 + 3:(y + 1) * w * 4:4]
        lit = [x for x, v in enumerate(row) if v > 2]
        if lit:
            ys.append(y); xs.append(lit[0]); xs.append(lit[-1])
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    cx, cy = (x0 + x1 + 1) / 2.0, (y0 + y1 + 1) / 2.0
    r = min(x1 - x0 + 1, y1 - y0 + 1) / 2.0
    s = int(2 * r)
    sx, sy = int(round(cx - r)), int(round(cy - r))
    cl = lambda v: 0 if v < 0 else 255 if v > 255 else int(v + 0.5)
    out = bytearray(s * s * 4)
    for y in range(s):
        for x in range(s):
            X, Y = sx + x, sy + y
            if not (0 <= X < w and 0 <= Y < h):
                continue
            dist = ((X + 0.5 - cx) ** 2 + (Y + 0.5 - cy) ** 2) ** 0.5
            alpha = cl(255 * min(1.0, max(0.0, r - dist)))  # 1 px soft edge
            if not alpha:
                continue
            i = (Y * w + X) * 4
            cr, lum, cb = px[i] - 128, px[i + 3], px[i + 2] - 128
            j = (y * s + x) * 4
            out[j:j + 4] = bytes((cl(lum + 1.402 * cr), cl(lum - 0.344 * cb - 0.714 * cr), cl(lum + 1.772 * cb), alpha))
    return s, out


def lp2_chapters(area_csv):
    """[(ep, ch_str, part)] for the LP2 campaign chapters (episodes 1-6, same set Warp lists)."""
    rows = []
    with open(area_csv, newline="") as f:
        for r in csv.DictReader(f):
            m = re.fullmatch(r"aArea_(\d)_(\d\d)", r["area"])
            if not m or not 1 <= int(r["episode"]) <= 6 or int(r["chapter"]) in (0, 99):
                continue
            rows.append((int(m.group(1)), m.group(2), int(r["part"]), r["cutscene_only"] == "1"))
    return rows


def lp1_stages(stages_txt):
    """[(stage, title)] in campaign order from nativePC\\lpc\\stages.txt."""
    out = []
    for line in open(stages_txt, encoding="utf-8", errors="replace"):
        label = line.rstrip("\r\n").split("\t")[0]
        m = re.search(r"\((s\d{3})\)\s*$", label)
        if m and not line.startswith("#"):
            out.append((m.group(1), label[:m.start()].strip()))
    return out


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lp2", default=os.path.join(ROOT, "game", "LP2", "nativePC"))
    ap.add_argument("--frames", default=os.path.join(WORK, "scratch", "thermal", "ref"))
    ap.add_argument("--out", default=None, help="default: <lp2>\\lpc\\ui\\chapters")
    ap.add_argument("--area-table", default=os.path.join(WORK, "structure", "area_table.csv"))
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    out = a.out or os.path.join(a.lp2, "lpc", "ui", "chapters")
    os.makedirs(out, exist_ok=True)
    stop = os.path.join(WORK, "STOP")
    index = []

    # LP2
    arc = os.path.join(a.lp2, "arcXmlTmpPC", "aCampaign.arc")
    tex = arc_textures(arc, lambda n: re.fullmatch(r"flash\\dds\\ID100_C_BG\d\d\d_ID_HQ", n) is not None)
    pics = {}  # (ep, part) -> texture name
    for n in tex:
        m = re.search(r"BG(\d)(\d\d)_", n)
        pics[(int(m.group(1)), int(m.group(2)))] = n
    print("LP2: %d part pictures in %s" % (len(pics), arc))
    decoded = {}
    for ep, ch, part, cut in lp2_chapters(a.area_table):
        if os.path.exists(stop):
            print("work\\STOP found: stopping"); break
        key = "lp2_%d_%s" % (ep, ch)
        src, note = pics.get((ep, part)), ""
        if not src and part == 0:
            src, note = pics.get((ep, 1)), " (part 0 has none: part 1's picture)"
        if not src:
            index.append((key, "", "", 0, 0, "missing")); continue
        path = os.path.join(out, key + ".png")
        if src not in decoded and (a.force or not os.path.exists(path)):
            decoded[src] = lp2_part_picture(tex[src])
        if src in decoded:
            s, px = decoded[src]
            write_png(path, s, s, px, 4)
        size = struct.unpack_from(">II", open(path, "rb").read(24), 16)
        title = "LP2 Episode %d part %d, aArea_%d_%s%s" % (ep, part, ep, ch, " (cutscene)" if cut else "")
        index.append((key, title, "aCampaign.arc:%s%s" % (src, note), size[0], size[1], "lp2-circle"))
        print(" ", key, "<-", src.split("\\")[-1] + note)

    # LP1
    stages = lp1_stages(os.path.join(a.lp2, "lpc", "stages.txt"))
    for st, title in stages:
        if os.path.exists(stop):
            print("work\\STOP found: stopping"); break
        key = "lp1_" + st
        fr = LP1_FRAMES.get(st)
        bmp = fr and os.path.join(a.frames, fr[0], fr[1] + ".bmp")
        if not bmp or not os.path.exists(bmp):
            index.append((key, title, "", 0, 0, "missing")); continue
        path = os.path.join(out, key + ".png")
        if a.force or not os.path.exists(path):
            w, h, rgb = read_bmp(bmp)
            write_png(path, w, h, rgb, 3)
        size = struct.unpack_from(">II", open(path, "rb").read(24), 16)
        index.append((key, title, "LP1 title movie frame %s.bmp (%s)" % (fr[1], fr[2]), size[0], size[1], "lp1-movie-frame"))
        print(" ", key, "<-", fr[1])

    with lpcio.open(os.path.join(out, "chapters.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["key", "title", "source", "width", "height", "kind"])
        w.writerows(index)
    have = [r for r in index if r[5] != "missing"]
    lp2 = [r for r in index if r[0].startswith("lp2")]
    lp1 = [r for r in index if r[0].startswith("lp1")]
    print("coverage: LP2 %d/%d, LP1 %d/%d -> %s" % (sum(r[5] != "missing" for r in lp2), len(lp2),
                                                     sum(r[5] != "missing" for r in lp1), len(lp1), out))
    missing = [r[0] for r in index if r[5] == "missing"]
    if missing:
        print("missing:", " ".join(missing))
    return 0 if have else 1


if __name__ == "__main__":
    sys.exit(main())
