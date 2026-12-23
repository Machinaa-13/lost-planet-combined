#!/usr/bin/env python3
r"""LP1's InterMission screen picture for our InterMission screen (Flow, 2026-11-24).

    python lp1_intermission.py [--out LP2<x>] [--dry]

LP1 shows its InterMission screen (uIdInterMission00, flow rows InterMission01..11) over one picture for every
mission: ZZPack2\InterMission.arc etc\intermission\itmbg_00_BM (1280x720 DXT1, a briefing room). Its texts are a
sprite sheet (itmid_00_BM / itmid_00_<lang>_BM) we don't need: our screen draws LP1's own message text
(lpc\lp1_objectives.json, lp1_objectives.py) in our fonts. BGM00001 under the screen comes from lp1_voice.py ("cues").

Writes (new files, never Capcom's):
  nativePC\lpc\ui\lp1\intermission\itmbg_00.png        the picture as LP1 has it (RGB)
  nativePC\lpc\ui\lp1\intermission\itmbg_00_blur.png   a small blurred copy for the sides on wider screens (fill rule)
into game\LP2 (default; the lead's install) or game\<copy> with --out.
Sources (read only, first found): source-files\LP1\InterMission.arc, game\LP1ref\nativePC\ZZPack2\InterMission.arc
(the player's own LP1 files). Nothing from them goes into git.
"""
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_texdec  # noqa: E402

SOURCES = [os.path.join(mtlib.ROOT, "source-files", "LP1", "InterMission.arc"),
           os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2", "InterMission.arc")]
ENTRY = "etc\\intermission\\itmbg_00_BM"


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def ch(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    data = (b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            ch(b"IDAT", zlib.compress(raw, 9)) + ch(b"IEND", b""))
    with open(path + ".tmp", "wb") as f:   # new file + rename: copies hard-link generated files
        f.write(data)
    os.replace(path + ".tmp", path)


def lp1_texture(arc_path, name):
    for e in mtlib.Arc(arc_path).entries:
        if e.name.lower() == name.lower() and e.data[:4] == b"TEX\0":
            d = e.data
            w, h = struct.unpack_from("<HH", d, 0x0C)
            fcc = d[0x14:0x18].decode("latin1")
            off = struct.unpack_from("<I", d, 0x28)[0]
            rgba = lp1_texdec.decode(fcc, w, h, d[off:])
            rgb = bytearray(w * h * 3)
            for i in range(w * h):
                rgb[i * 3:i * 3 + 3] = rgba[i * 4:i * 4 + 3]
            return w, h, rgb
    return None


def blurred(w, h, rgb, f=8, passes=3):
    """downscale by f (box average), then a few 3x3 box passes; the GPU's bilinear upscale smooths the rest"""
    sw, sh = w // f, h // f
    small = [[0, 0, 0] for _ in range(sw * sh)]
    for y in range(sh):
        for x in range(sw):
            acc = [0, 0, 0]
            for yy in range(y * f, y * f + f):
                o = (yy * w + x * f) * 3
                for xx in range(f):
                    acc[0] += rgb[o]; acc[1] += rgb[o + 1]; acc[2] += rgb[o + 2]
                    o += 3
            n = f * f
            small[y * sw + x] = [acc[0] // n, acc[1] // n, acc[2] // n]
    for _ in range(passes):
        nxt = []
        for y in range(sh):
            for x in range(sw):
                acc = [0, 0, 0]
                c = 0
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        xx, yy = min(max(x + dx, 0), sw - 1), min(max(y + dy, 0), sh - 1)
                        p = small[yy * sw + xx]
                        acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]
                        c += 1
                nxt.append([acc[0] // c, acc[1] // c, acc[2] // c])
        small = nxt
    out = bytearray(sw * sh * 3)
    for i, p in enumerate(small):
        out[i * 3:i * 3 + 3] = bytes(p)
    return sw, sh, out


def main():
    argv = sys.argv[1:]
    copy = "LP2"
    if "--out" in argv:
        copy = argv[argv.index("--out") + 1]
    dry = "--dry" in argv
    src = next((s for s in SOURCES if os.path.exists(s)), None)
    if not src:
        sys.exit("no InterMission.arc (looked in: %s)" % "; ".join(SOURCES))
    t = lp1_texture(src, ENTRY)
    if not t:
        sys.exit("%s has no %s" % (src, ENTRY))
    w, h, rgb = t
    out = os.path.join(mtlib.ROOT, "game", copy, "nativePC", "lpc", "ui", "lp1", "intermission")
    print("source: %s (%s, %dx%d)" % (src, ENTRY, w, h))
    if dry:
        print("dry: would write into", out)
        return
    os.makedirs(out, exist_ok=True)
    png(os.path.join(out, "itmbg_00.png"), w, h, rgb)
    bw, bh, b = blurred(w, h, rgb)
    png(os.path.join(out, "itmbg_00_blur.png"), bw, bh, b)
    print("wrote %s\\itmbg_00.png (%dx%d), itmbg_00_blur.png (%dx%d)" % (out, w, h, bw, bh))


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
