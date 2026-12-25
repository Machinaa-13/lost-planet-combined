"""Mission map for the campaign menu (Atlas3, 2026-11-06). Notes: notes\\new-ui.md "Mission map (Atlas3, 2026-11-06)".

Reads the player's own LP2 files and writes the world map of E.D.N. III plus where each episode happened, the way LP2's
own main menu shows it (its CAMPAIGN page: world map, one marker per episode, the best rank of each chapter):
  <out>\\lp2_worldmap.png   the map, cropped to its content, grey (luminance) so our UI can tint it steel; RGBA
  <out>\\lp2_map.txt        marker positions (fractions of the png) and the map's horizontal wrap

Source: nativePC\\arcLp2Xml\\ID_TITLE.arc
  - rTexture flash\\dds\\ID011_WORLDMAP_ID_HQ: 1024x512, format 42 (BC3 holding YCbCr, see radar_maps.py); the map
    itself is the 913x341 block at (55, 85), the rest is black.
  - rFlash flash\\mainmenu\\id011 (GFx): the map shape (a bitmap fill of the texture) is placed twice side by side
    908 px apart (the map wraps east-west); six clips mc_info0..mc_info5 (episode 1..6: the movie's mcArray is
    [mc_info0..mc_info5] and each calls updateMember(index) -> "EPISODE <index+1>") each hold a child mc_focusMap
    (the dot on the map). Marker = mc_info position + mc_focusMap offset, in stage pixels; converted here to the
    texture through the map copy that covers it.
  LP2 has no per-chapter positions: one marker per episode; the chapters (parts) of an episode share it.

The PNG is derived from Capcom content: never commit it. Stdlib only.
  python -I mission_map.py [--lp2 <nativePC>] [--out <dir>] [--force]
Stops before writing when work\\STOP exists.
"""
import argparse, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, HERE)
import radar_maps as rm  # arc reader, texture decode, PNG writer, SWF bit reader (Atrium)
import lpcio  # noqa: E402  (radar_maps put lp1-port on the path)

MAP_TEX = "flash\\dds\\ID011_WORLDMAP_ID_HQ"
MOVIE = "flash\\mainmenu\\id011"


def matrix(b):
    sx = sy = 1.0
    if b.u(1):
        n = b.u(5); sx = b.s(n) / 65536; sy = b.s(n) / 65536
    if b.u(1):
        n = b.u(5); b.s(n); b.s(n)
    n = b.u(5)
    return sx, sy, b.s(n) / 20, b.s(n) / 20


def cstr(t, q):
    e = t.index(b"\0", q)
    return t[q:e].decode("latin1"), e + 1


def tags(d, p, end):
    while p < end:
        cl = struct.unpack_from("<H", d, p)[0]; p += 2
        code, ln = cl >> 6, cl & 0x3F
        if ln == 0x3F:
            ln = struct.unpack_from("<I", d, p)[0]; p += 4
        yield code, p, ln
        if code == 0:
            return
        p += ln


def place(t, code):
    """PlaceObject2/3 -> (depth, character id or None, name or None, (tx, ty) or None)."""
    fl = t[0]; q = 1
    fl2 = 0
    if code == 70:
        fl2 = t[1]; q = 2
    depth = struct.unpack_from("<H", t, q)[0]; q += 2
    if code == 70 and (fl2 & 8 or (fl2 & 16 and fl & 2)):
        _, q = cstr(t, q)
    cid = None
    if fl & 2:
        cid = struct.unpack_from("<H", t, q)[0]; q += 2
    pos = None
    if fl & 4:
        b = rm.Bits(t, q); m = matrix(b); q = b.byte(); pos = (m[2], m[3])
    if fl & 8:
        b = rm.Bits(t, q); hm = b.u(1); hs = b.u(1); n = b.u(4)
        for _ in range(4 * hm + 4 * hs):
            b.s(n)
        q = b.byte()
    if fl & 16:
        q += 2
    name = None
    if fl & 32:
        name, q = cstr(t, q)
    return depth, cid, name, pos


def movie_layout(gfx):
    """{'map': [(x0, y0)...] texture origins on the stage, 'markers': {episode: (x, y)}, 'image': bitmap name}."""
    body = zlib.decompress(gfx[8:]) if gfx[:1] == b"C" else gfx[8:]
    b = rm.Bits(body, 0); rm.rect(b); p = b.byte() + 4
    images, shape_fill, sprites, top = {}, {}, {}, []
    for code, q, ln in tags(body, p, len(body)):
        t = body[q:q + ln]
        if code == 1001:  # GFx external image: id ... "name"
            images[struct.unpack_from("<H", t, 0)[0]] = t.split(b"\\")[-1].split(b"\0")[0].decode("latin1").rsplit(".", 1)[0]
        elif code in (2, 22, 32, 83):  # first clipped-bitmap fill of a shape: (bitmap id, fill translate)
            sid = struct.unpack_from("<H", t, 0)[0]
            bb = rm.Bits(t, 2); rm.rect(bb); k = bb.byte()
            if code == 83:
                bb = rm.Bits(t, k); rm.rect(bb); k = bb.byte() + 1
            cnt = t[k]; k += 1
            for _ in range(cnt if cnt != 0xFF else 0):
                ft = t[k]; k += 1
                if ft in (0x40, 0x41, 0x42, 0x43):
                    bid = struct.unpack_from("<H", t, k)[0]
                    mb = rm.Bits(t, k + 2); m = matrix(mb); k = mb.byte()
                    if bid != 0xFFFF:  # 0xFFFF = an empty bitmap fill (the map shape has one first)
                        shape_fill[sid] = (bid, m[2], m[3])
                        break
                elif ft == 0:
                    k += 4 if code >= 32 else 3
                else:
                    break
        elif code == 39:  # sprite: its named children
            sid = struct.unpack_from("<H", t, 0)[0]
            kids = {}
            for c2, q2, l2 in tags(body, q + 4, q + ln):
                if c2 in (26, 70):
                    d2, cid2, nm2, pos2 = place(body[q2:q2 + l2], c2)
                    if nm2 and pos2:
                        kids[nm2] = pos2
            sprites[sid] = kids
        elif code in (26, 70):
            top.append(place(t, code))
    out = {"map": [], "markers": {}, "image": None}
    for depth, cid, name, pos in top:
        if cid in shape_fill and pos and "WORLDMAP" in images.get(shape_fill[cid][0], "").upper():
            bid, fx, fy = shape_fill[cid]
            out["image"] = images[bid]
            out["map"].append((pos[0] + fx, pos[1] + fy))
        if name and name.startswith("mc_info") and name[7:].isdigit() and pos and cid in sprites:
            f = sprites[cid].get("mc_focusMap")
            if f:
                out["markers"][int(name[7:]) + 1] = (pos[0] + f[0], pos[1] + f[1])
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lp2", default=os.path.join(ROOT, "game", "LP2", "nativePC"))
    ap.add_argument("--out", default=None)
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    out = a.out or os.path.join(a.lp2, "lpc", "ui", "map")
    arc = os.path.join(a.lp2, "arcLp2Xml", "ID_TITLE.arc")
    ents = rm.arc_entries(arc, lambda n, t: (n == MAP_TEX and t == rm.TEXTURE) or (n == MOVIE and t == rm.FLASH))
    tex, gfx = ents.get((MAP_TEX, rm.TEXTURE)), ents.get((MOVIE, rm.FLASH))
    if not tex or not gfx:
        sys.exit("%s: %s / %s not found" % (arc, MAP_TEX, MOVIE))
    w, h, px = rm.tex_rgba(tex)
    lay = movie_layout(gfx)
    if len(lay["markers"]) != 6 or not lay["map"]:
        sys.exit("unexpected id011 layout: %r" % lay)
    # content block: rows / columns brighter than the black frame (green > 12)
    g = lambda x, y: px[(y * w + x) * 4 + 1]
    cols = [x for x in range(w) if max(g(x, y) for y in range(0, h, 4)) > 12]
    rows = [y for y in range(h) if max(g(x, y) for x in range(0, w, 4)) > 12]
    x0, x1, y0, y1 = cols[0], cols[-1] + 1, rows[0], rows[-1] + 1
    cw, ch = x1 - x0, y1 - y0
    origins = sorted(lay["map"])
    period = origins[1][0] - origins[0][0] if len(origins) > 1 else float(cw)
    lines = ["# Lost Planet Combined mission map (work\\ui-assets\\mission_map.py). Positions are fractions of lp2_worldmap.png.",
             "size\t%d\t%d" % (cw, ch),
             "wrap\t%.5f\t# the map repeats east-west every this fraction of the png width" % (period / cw)]
    for ep in sorted(lay["markers"]):
        sx, sy = lay["markers"][ep]
        # the map copy whose content covers this x (texture pixel = stage - origin)
        tx = ty = None
        for ox, oy in origins:
            if x0 <= sx - ox < x1:
                tx, ty = sx - ox, sy - oy
                break
        if tx is None:
            sys.exit("episode %d marker (%.1f, %.1f) is on no map copy" % (ep, sx, sy))
        u, v = (tx - x0) / cw, (ty - y0) / ch
        lines.append("ep\t%d\t%.5f\t%.5f\t# stage %.1f %.1f, texture %.1f %.1f" % (ep, u, v, sx, sy, tx, ty))
        print("episode %d: stage (%.1f, %.1f) -> map (%.3f, %.3f)" % (ep, sx, sy, u, v))
    if os.path.exists(os.path.join(WORK, "STOP")):
        print("STOP file: not writing"); return
    os.makedirs(out, exist_ok=True)
    png = os.path.join(out, "lp2_worldmap.png")
    if a.force or not os.path.exists(png):
        crop = bytearray(cw * ch * 4)
        for y in range(ch):
            for x in range(cw):
                i = ((y + y0) * w + x + x0) * 4
                lum = (px[i] * 77 + px[i + 1] * 151 + px[i + 2] * 28) >> 8
                crop[(y * cw + x) * 4:(y * cw + x) * 4 + 4] = bytes((lum, lum, lum, 255))
        rm.write_png(png, cw, ch, crop)
    with lpcio.open(os.path.join(out, "lp2_map.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("map %dx%d (texture block %d,%d), wrap %.1f px, 6 markers -> %s" % (cw, ch, x0, y0, period, out))


if __name__ == "__main__":
    main()
