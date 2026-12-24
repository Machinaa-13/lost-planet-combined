r"""LP1's classic HUD (HudArt, 2026-12-24): pictures + tables for our HUD's "LP1 classic" style. Stdlib only.

    python lp1_hud.py [--out <copy>\nativePC\lpc] [--copy LP2f] [--lang eng] [--dry]
    python lp1_hud.py --check [--out ... | --copy ...]     compare what was written with the player's LP1 files

Reads the player's own LP1 files, read only (game\LP1ref\nativePC\ZZPack2 or source-files\LP1: core_<lang>.arc /
core.arc; LostPlanetDX10.exe for the weapon -> picture table). Writes generated files (never in git: LP1 art / data):
  lpc\ui\hud1\cockpit.png, scope.png, radio.png   the three whole pictures, straight RGBA, same size as LP1's
  lpc\ui\hud1\hud1.json                           sprites, elements and weapon tables (format agreed with End14)

hud1.json
  version 1, lang, units [1280, 720], tick 30 (LP1's animation steps a second)
  sets { cockpit | scope | radio }
    picture, size [w, h]
    sprites   [index = LP1's sprite number] list of parts [u, v, w, h, dx, dy, sx, sy]: u v w h in picture pixels,
              dx dy = top left from the element's anchor in 1280x720 units, sx sy = size factor, negative = mirrored
              inside the same box
    elements  { LP1's name: spr, x, y, sx, sy, rot (degrees, counter-clockwise), rgba, prio (lower = in front),
              blend "alpha" / "add" / "mul" (alpha with the background's colour) / "other", add (blend == "add"),
              shown (visible in LP1's file), group, rect [x0, y0, x1, y1] = all parts before rotation }
              On screen a part starts at x + dx * element.sx and is w * |sx| * element.sx wide (y the same).
  weapons   { LP1 weapon class (hex, "41"): [picture sprite, name sprite] };  grenades { LP1 kind: [...] }
  lp2       { LP2 "class/variant" or "class" (hex): [picture sprite, name sprite] }: only the LP2 weapons that have an
            LP1 twin; lp2_icon_right / lp2_icon_left = the same by LP2's own HUD icon number (cockpit slots)
  missing   what was not found ("picture cockpit", "sprite scope 9", "weapons"), [] = all there

Formats: notes\hud-lp1-classic.md 1.1. rSprLayout = XFS version 4 (tools\xfs reads only version 8), rSprAnm.
"""
import argparse, json, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_texdec, lp1_hints

T_LAYOUT, T_SPRITES, T_TEX = 0x34A8C353, 0x55A8FB34, 0x3CAD8076
# set: layout, sprite table, picture name start (the language letter differs: interf_01_u_BM, mess-design_f_BM ...)
SETS = {"cockpit": ("tool\\sprlayout\\cockpit01", "etc\\cockpit\\interf_01"),
        "scope": ("tool\\sprlayout\\cockpit02", "etc\\cockpit\\interf_02"),
        "radio": ("tool\\sprlayout\\message", "message\\design_jpn\\mess-design")}
WEAPONS, GRENADES = 0x00CBC958, 0x00CBC9A8      # u8 triples (class / kind, picture, name), 0xFF ends
# LP2 "class/variant" (or "class") -> LP1 weapon class / grenade kind. By LP2's own names (uBattleMessage::
# getWeaponMessageNo 0x008B1030 + MsgCommon) and, for the VS weapons, by model and skin (hud-lp1-classic.md 2.3).
LP2_AS_LP1 = {0x01: ("30/0", "30/1", "30/4"), 0x03: ("30/2", "30/5"), 0x05: ("31/0", "31/1", "31/4"),
              0x02: ("32/0", "32/1", "32/4", "32/5"), 0x06: ("32/2", "32/3", "32/6"), 0x04: ("33/0", "33/1", "33/4"),
              0x41: ("41",), 0x42: ("42",), 0x43: ("43",), 0x44: ("44",), 0x45: ("45",), 0x46: ("46",), 0x47: ("47",),
              0x4D: ("4D",), 0x4E: ("4E",), 0x4F: ("4F", "5F"), 0x50: ("50",), 0x51: ("51",)}
LP2_GRENADES = {2: ("15/0", "15/3", "15/4"), 0: ("16/0", "16/3", "16/4"), 3: ("17/0", "17/3", "17/4"),
                5: ("18/0", "18/3", "18/4"), 1: ("19/0", "19/3", "19/4")}
# the same by LP2's HUD icon number (uIdCockpitGFx::weaponIcon 0x00ED1E00, tables 0x0162FF80 right / 0x01630208 left)
ICONS_RIGHT = {0x01: (1, 2, 5), 0x03: (4, 7), 0x05: (8, 9, 12), 0x02: (15, 16, 19, 20), 0x06: (17, 18, 21),
               0x04: (22, 23, 26), 0x41: (38,), 0x44: (39,), 0x43: (40,), 0x45: (41,), 0x42: (42,), 0x46: (43,),
               0x47: (44,), 0x4E: (49,), 0x50: (50,)}
ICONS_LEFT = {0x41: (26,), 0x44: (27,), 0x43: (28,), 0x45: (29,), 0x42: (30,), 0x46: (31,), 0x47: (32,), 0x4E: (37,),
              0x50: (38,)}
ICONS_LEFT_GRENADE = {2: (1, 2, 3), 0: (6, 7, 8), 3: (11, 12, 13), 5: (16, 17, 18), 1: (21, 22, 23)}
SIZES = {3: 1, 4: 1, 5: 2, 6: 4, 8: 1, 9: 2, 10: 4, 12: 4, 15: 4}       # XFS field type -> bytes


# ---------------------------------------------------------------- readers
class Xfs4:
    """XFS version 4: header 'XFS\\0', u32 version, u32 class count, u32 data start (from +0x10), class offsets;
    class = u32 type id, u32 fields, fields x 24 bytes (u32 name, u8 type, u8 attribute, u16 size, 16 bytes run-time)"""
    def __init__(self, d):
        if d[:4] != b"XFS\0":
            raise ValueError("not an XFS file")
        self.d, n = d, struct.unpack_from("<I", d, 8)[0]
        start = struct.unpack_from("<I", d, 12)[0]
        self.classes = []
        for o in struct.unpack_from("<%dI" % n, d, 16):
            _, k = struct.unpack_from("<II", d, 16 + o)
            fs = []
            for i in range(k):
                so, t, _, size = struct.unpack_from("<IBBH", d, 16 + o + 8 + i * 24)
                fs.append((d[16 + so:d.index(b"\0", 16 + so)].decode("ascii"), t, size))
            self.classes.append(fs)
        self.root, self.end = self.obj(16 + start)

    def value(self, p, t, size):
        d = self.d
        if t == 14:
            e = d.index(b"\0", p)
            return d[p:e].decode("latin1"), e + 1
        if t in (1, 2):
            return self.obj(p)
        b = d[p:p + size]
        if t == 15:
            return tuple(b), p + size
        f = {1: "<B", 2: "<H", 4: "<i", 8: "<ii"}.get(size)
        if not f:
            return b, p + size
        v = struct.unpack(f, b)
        return (v if len(v) > 1 else v[0]), p + size

    def obj(self, p):
        c = struct.unpack_from("<H", self.d, p)[0]
        p += 4
        if not c & 1:
            return None, p
        p += 4                                  # byte length
        r = {}
        for name, t, size in self.classes[c >> 1]:
            n = struct.unpack_from("<I", self.d, p)[0]
            p += 4
            vs = []
            for _ in range(n):
                v, p = self.value(p, t, size)
                vs.append(v)
            r[name] = vs if t in (1, 2) or n != 1 else vs[0]
        return r, p


def read_sprites(P):
    """rSprAnm -> (anchor, [[part, ...], ...]), part = [u, v, w, h, dx, dy, sx, sy] with sx / sy still x 4096"""
    grid, n, tab = struct.unpack_from("<HHH", P, 2)
    cx, cy = ((grid & 0x7C) * 8 + 0x20) >> 1, ((grid >> 2 & 0x3E0) + 0x20) >> 1
    o, out = 8 + tab * 8, []
    for _ in range(n):
        k = struct.unpack_from("<I", P, o)[0]
        o += 4
        parts = []
        for _ in range(k):
            u, v, x, y, oh = struct.unpack_from("<BBBBH", P, o)
            w, h = struct.unpack_from("<hh", P, o + 8)
            hi, sx, sy = struct.unpack_from("<Hhh", P, o + 14)
            parts.append([u + (hi & 3) * 256, v + (hi >> 2 & 3) * 256, w, h,
                          x + (oh & 3) * 256 - cx, y + (oh >> 2 & 3) * 256 - cy, sx, sy])
            o += 20
        out.append(parts)
    if o != len(P):
        raise ValueError("sprite table: %d of %d bytes read" % (o, len(P)))
    return (cx, cy), out


def tex_head(t):
    w, h = struct.unpack_from("<HH", t, 0x0C)
    return w, h, bytes(t[0x14:0x18]), struct.unpack_from("<I", t, 0x28)[0]


def group_of(st, name):
    """End14's layout groups: vitals / weapon / radar / reticle / radio / names"""
    n = name.lower()
    if st != "cockpit":
        return {"scope": "reticle", "radio": "radio"}[st]
    for g, ks in (("radar", ("lader", "hougaku", "hitmark", "mokutekichi", "enemy_mark", "load", "_save_")),
                  ("names", ("tanin", "kojin", "team", "datapost", "fox")),
                  ("weapon", ("tamakazu", "tamaget", "mugen", "wpwaku", "weapon", "get_waku", "noteq", "boostgage")),
                  ("reticle", ("target", "tamagire", "centmark", "laser", "lockon", "center0", "renda", "danger",
                               "b-button"))):
        if any(k in n for k in ks) and not (g == "radar" and "reload" in n):
            return g
    if "reload" in n:
        return "reticle"
    return "vitals"


def find_core(lang):
    names = ["core.arc" if lang == "jpn" else "core_%s.arc" % lang, "core_eng.arc", "core.arc"]
    for n in names:
        for r in (os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2"),
                  os.path.join(mtlib.ROOT, "source-files", "LP1")):
            if os.path.exists(os.path.join(r, n)):
                return os.path.join(r, n)
    sys.exit("no LP1 core arc (game\\LP1ref or source-files\\LP1)")


def find_exe():
    for r in (os.path.join(mtlib.ROOT, "game", "LP1ref"), os.path.join(mtlib.ROOT, "source-files", "LP1")):
        p = os.path.join(r, "LostPlanetDX10.exe")
        if os.path.exists(p):
            return p


def exe_table(path, va):
    """u8 triples at a virtual address of the exe, up to 0xFF"""
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    base, secs = struct.unpack_from("<I", d, pe + 52)[0], pe + 24 + struct.unpack_from("<H", d, pe + 20)[0]
    for i in range(struct.unpack_from("<H", d, pe + 6)[0]):
        vs, v, rs, r = struct.unpack_from("<IIII", d, secs + 40 * i + 8)
        if v <= va - base < v + min(vs, rs):
            o, out = va - base - v + r, []
            while d[o] != 0xFF and len(out) < 64:
                out.append(tuple(d[o:o + 3]))
                o += 3
            return out
    return []


class Source:
    def __init__(self, core):
        self.core = core
        self.e = {(e.name.lower(), e.type): e.data for e in mtlib.Arc(core).entries}

    def layout(self, st):
        d = self.e.get((SETS[st][0], T_LAYOUT))
        return Xfs4(d).root["mpSprMap"] if d else None

    def sprites(self, st):
        d = self.e.get((SETS[st][1], T_SPRITES))
        return read_sprites(d)[1] if d else None

    def picture(self, st):
        pre = SETS[st][1]
        for (n, t), d in self.e.items():
            if t == T_TEX and n.startswith(pre) and n.endswith("_bm") and len(n) - len(pre) in (3, 5):
                return d
        return None


# ---------------------------------------------------------------- build
def element(m, sprites, st):
    b, g, r, a = m["color"]
    x, y = m["posHDTV"]
    sx, sy = (v / 256.0 for v in m["scaleHDTV"])
    blend = {(4, 5): "alpha", (4, 1): "add", (4, 2): "mul"}.get((m["srcAlpha"], m["dstAlpha"]), "other")
    out = dict(spr=m["sprId"], x=x, y=y, sx=sx, sy=sy, rot=round((m["rot"] & 0xFFF) * 360 / 4096.0, 3),
               rgba=[r, g, b, a], blend=blend, add=blend == "add", prio=m["prio"], shown=bool(m["isDisp"]),
               group=group_of(st, m["sprStr"]))
    ps = sprites[m["sprId"]] if 0 <= m["sprId"] < len(sprites) else []
    if ps:
        q = [(x + p[4] * sx, y + p[5] * sy, x + p[4] * sx + p[2] * abs(p[6]) / 4096.0 * sx,
              y + p[5] * sy + p[3] * abs(p[7]) / 4096.0 * sy) for p in ps]
        out["rect"] = [round(f(v[i] for v in q), 2) for i, f in enumerate((min, min, max, max))]
    else:
        out["rect"] = [x, y, x, y]
    return out


def build(core, lang):
    src, pics, missing = Source(core), {}, []
    out = dict(generated_by="work\\lp1-port\\lp1_hud.py",
               note="Generated from this PC's own LP1 files: never commit. Read by our HUD's LP1 classic style.",
               version=1, lang=lang, units=[1280, 720], tick=30, sets={})
    for st in SETS:
        lay, spr, tex = src.layout(st), src.sprites(st), src.picture(st)
        missing += ["%s %s" % (k, st) for k, v in (("layout", lay), ("sprites", spr), ("picture", tex)) if v is None]
        s = dict(picture=st + ".png", size=[0, 0], sprites=[], elements={})
        spr = spr or []
        if tex:
            w, h, fmt, off = tex_head(tex)
            pics[st] = (w, h, bytes(lp1_texdec.decode(fmt, w, h, tex[off:])))
            s["size"] = [w, h]
        s["sprites"] = [[p[:6] + [p[6] / 4096.0, p[7] / 4096.0] for p in ps] for ps in spr]
        for m in lay or []:
            if m["attrFlag"] != 4:
                raise ValueError("%s: attribute %#x not known" % (m["sprStr"], m["attrFlag"]))
            e = element(m, spr, st)
            s["elements"][m["sprStr"]] = e
            if not 0 <= e["spr"] < len(spr) or not spr[e["spr"]]:
                missing.append("sprite %s %d (%s)" % (st, e["spr"], m["sprStr"]))
        out["sets"][st] = s
    exe = find_exe()
    w = exe_table(exe, WEAPONS) if exe else []
    g = exe_table(exe, GRENADES) if exe else []
    if not w or not g:
        missing.append("weapons")
    out["weapons"] = {"%02X" % c: [p, n] for c, p, n in w}
    out["grenades"] = {str(c): [p, n] for c, p, n in g}
    ww, gg = {c: [p, n] for c, p, n in w}, {c: [p, n] for c, p, n in g}

    def keys(*tabs):
        return {str(k): t[c] for t, m in tabs for c, ks in m.items() for k in ks if c in t}
    out["lp2"] = keys((ww, LP2_AS_LP1), (gg, LP2_GRENADES))
    out["lp2_icon_right"] = keys((ww, ICONS_RIGHT))
    out["lp2_icon_left"] = keys((ww, ICONS_LEFT), (gg, ICONS_LEFT_GRENADE))
    out["missing"] = missing
    return out, pics


# ---------------------------------------------------------------- check
def png_rgba(path):
    """reads the PNGs png_bytes writes (8-bit RGBA, filter 0)"""
    d, o, idat, w, h = open(path, "rb").read(), 8, b"", 0, 0
    while o < len(d):
        n, t = struct.unpack_from(">I4s", d, o)
        if zlib.crc32(d[o + 4:o + 8 + n]) & 0xFFFFFFFF != struct.unpack_from(">I", d, o + 8 + n)[0]:
            raise ValueError("%s: bad CRC" % path)
        if t == b"IHDR":
            w, h = struct.unpack_from(">II", d, o + 8)
        elif t == b"IDAT":
            idat += d[o + 8:o + 8 + n]
        o += 12 + n
    raw = zlib.decompress(idat)
    if any(raw[y * (w * 4 + 1)] for y in range(h)):
        raise ValueError("%s: row filter not 0" % path)
    return w, h, b"".join(raw[y * (w * 4 + 1) + 1:(y + 1) * (w * 4 + 1)] for y in range(h))


def dxt5_pixel(data, w, x, y):
    """one pixel straight from the DXT5 blocks (written apart from lp1_texdec on purpose)"""
    o = ((y >> 2) * ((w + 3) >> 2) + (x >> 2)) * 16
    i = (y & 3) * 4 + (x & 3)
    a0, a1 = data[o], data[o + 1]
    k = int.from_bytes(data[o + 2:o + 8], "little") >> (3 * i) & 7
    if k < 2:
        a = (a0, a1)[k]
    elif a0 > a1:
        a = ((8 - k) * a0 + (k - 1) * a1) / 7.0
    else:
        a = 0 if k == 6 else 255 if k == 7 else ((6 - k) * a0 + (k - 1) * a1) / 5.0
    c0, c1, bits = struct.unpack_from("<HHI", data, o + 8)

    def rgb(c):
        return ((c >> 11) * 255 / 31.0, (c >> 5 & 63) * 255 / 63.0, (c & 31) * 255 / 31.0)
    p, q, k = rgb(c0), rgb(c1), bits >> (2 * i) & 3
    f = (0, 1, 1 / 3.0, 2 / 3.0)[k]
    return tuple(m + (n - m) * f for m, n in zip(p, q)) + (a,)


def check(core, folder):
    """every sprite of the written files against the LP1 files: table (all fields) and pixels (own DXT5 reader)"""
    j = json.load(open(os.path.join(folder, "hud1.json"), encoding="utf-8"))
    src, bad = Source(core), 0

    def fail(msg):
        nonlocal bad
        bad += 1
        if bad <= 20:
            print("  FAIL " + msg)
    for st in SETS:
        s, tex = j["sets"][st], src.picture(st)
        spr, raw = src.sprites(st), src.e[(SETS[st][1], T_SPRITES)]
        w, h, fmt, off = tex_head(tex)
        pw, ph, px = png_rgba(os.path.join(folder, s["picture"]))
        if [pw, ph] != [w, h] or s["size"] != [w, h]:
            fail("%s: picture %dx%d, LP1 %dx%d" % (st, pw, ph, w, h))
            continue
        if len(s["sprites"]) != len(spr) or len(s["sprites"]) != struct.unpack_from("<H", raw, 4)[0]:
            fail("%s: %d sprites, LP1 %d" % (st, len(s["sprites"]), len(spr)))
        if fmt != b"DXT5":
            fail("%s: picture format %r, the check reads only DXT5" % (st, fmt))
            continue
        blocks, parts, pixels = bytes(tex[off:]), 0, 0
        worst, seen = 0.0, set()
        for i, (a, b) in enumerate(zip(s["sprites"], spr)):
            if [p[:6] + [round(p[6] * 4096), round(p[7] * 4096)] for p in a] != b:
                fail("%s sprite %d: table differs" % (st, i))
            for u, v, pw2, ph2 in (p[:4] for p in a):
                parts += 1
                if u < 0 or v < 0 or u + pw2 > w or v + ph2 > h:
                    fail("%s sprite %d: outside the picture" % (st, i))
                    continue
                for y in range(v, v + ph2):
                    for x in range(u, u + pw2):
                        if (x, y) in seen:
                            continue
                        seen.add((x, y))
                        o, t = (y * w + x) * 4, dxt5_pixel(blocks, w, x, y)
                        dif = max(abs(px[o + c] - t[c]) for c in range(4))
                        worst = max(worst, dif)
                        pixels += 1
                        if dif >= 2.0:           # lp1_texdec works in whole numbers and rounds down
                            fail("%s sprite %d pixel %d,%d: %s, LP1 %s" % (st, i, x, y, tuple(px[o:o + 4]), t))
        lay = src.layout(st)
        if len(lay) != len(s["elements"]):
            fail("%s: %d elements, LP1 %d" % (st, len(s["elements"]), len(lay)))
        for m in lay:
            if s["elements"].get(m["sprStr"]) != element(m, spr, st):
                fail("%s element %s differs" % (st, m["sprStr"]))
        print("  %-8s %s %dx%d  %d sprites / %d parts, %d pixels compared (largest difference %.2f of 255), %d elements"
              % (st, fmt.decode("latin1"), w, h, len(spr), parts, pixels, worst, len(lay)))
    if j["missing"]:
        fail("missing: %s" % ", ".join(j["missing"]))
    print("lp1_hud check: %s" % ("OK" if not bad else "%d problems" % bad))
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="lpc folder to write into (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--copy", default=None, help="game copy name, e.g. LP2f (writes game\\<copy>\\nativePC\\lpc)")
    ap.add_argument("--lang", default="eng", help="LP1 language of the words in the pictures: eng fra ger ita spa kor jpn")
    ap.add_argument("--check", action="store_true", help="compare the written files with LP1's; exit code 1 on a difference")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lpc = a.out or os.path.join(mtlib.ROOT, "game", a.copy or "LP2", "nativePC", "lpc")
    folder = os.path.join(lpc, "ui", "hud1")
    core = find_core(a.lang)
    if a.check:
        sys.exit(1 if check(core, folder) else 0)
    out, pics = build(core, a.lang)
    text = json.dumps(out, separators=(",", ":"))
    for st, s in out["sets"].items():
        print("%-8s %4d x %-4d  %3d sprites  %3d elements" % (st, s["size"][0], s["size"][1], len(s["sprites"]),
                                                              len(s["elements"])))
    print("%s, %d LP1 weapons, %d LP2 weapons with an LP1 picture, missing: %s" % (
        os.path.basename(core), len(out["weapons"]), len(out["lp2"]), ", ".join(out["missing"]) or "nothing"))
    if a.dry:
        return
    os.makedirs(folder, exist_ok=True)
    for st, (w, h, rgba) in pics.items():
        with open(os.path.join(folder, st + ".png"), "wb") as f:
            f.write(lp1_hints.png_bytes(w, h, rgba))
    with open(os.path.join(folder, "hud1.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote %s (%d KB json)" % (folder, len(text) // 1024))


if __name__ == "__main__":
    main()
