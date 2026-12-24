r"""LP1's classic HUD (HudArt, 2026-12-24): pictures + tables for our HUD's "LP1 classic" style. Stdlib only.

    python lp1_hud.py [--out <copy>\nativePC\lpc] [--copy LP2f] [--lang eng] [--dry] [--lp2 <folder>]
    python lp1_hud.py --check [--out ... | --copy ...]     compare what was written with the player's LP1 files

Reads the player's own LP1 files, read only (game\LP1ref\nativePC\ZZPack2 or source-files\LP1: core_<lang>.arc /
core.arc; LostPlanetDX10.exe for the weapon -> picture table) and, for the guns LP1 doesn't have, LP2's own HUD icons and
weapon names (game\LP2 or source-files\LP2: ID_CORE_<lang>_PC.arc, ID_FCORE_<lang>_PC.arc). Writes generated files (never in git: LP1 art / data):
  lpc\ui\hud1\cockpit.png, scope.png, radio.png   the three whole pictures, straight RGBA, same size as LP1's
  lpc\ui\hud1\lp2wp.png                          LP2's other weapons in LP1's thin white lines, cells of 128 x 56
  lpc\ui\hud1\hud1.json                           sprites, elements and weapon tables (format agreed with End14)

hud1.json
  version 1, lang, units [1280, 720], tick 30 (LP1's animation steps a second)
  sets { cockpit | scope | radio | lp2wp (no elements; not there without LP2's file: size [0, 0], no sprites) }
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
  lp2_new   { LP2 "class/variant" or "class": { set, spr, name, used } }: weapons without an LP1 twin. set + spr = the
            picture ("lp2wp", or "cockpit" where LP1's picture fits and only the name differs); spr -1 = no picture (the
            file was missing: leave it empty, still show the name). name = text, there is no name picture; "" = none.
            lp2_new_icon_right / lp2_new_icon_left = the same by LP2's icon number; used false = no weapon has it
  lp2_names { LP2 "class/variant" or "class": LP2's own name in this language } for all weapons ("Machine Gun II")
  missing_lp2  LP2 files / pictures not found (never an error)
  missing   what was not found ("picture cockpit", "sprite scope 9", "weapons"), [] = all there

Formats: notes\hud-lp1-classic.md 1.1. rSprLayout = XFS version 4 (tools\xfs reads only version 8), rSprAnm.
"""
import argparse, json, math, os, struct, sys, zlib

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
              0x4D: ("4D", "52"), 0x4E: ("4E",), 0x4F: ("4F", "5F"), 0x50: ("50",), 0x51: ("51",)}
LP2_GRENADES = {2: ("15/0", "15/3", "15/4"), 0: ("16/0", "16/3", "16/4"), 3: ("17/0", "17/3", "17/4"),
                5: ("18/0", "18/3", "18/4"), 1: ("19/0", "19/3", "19/4")}
# the same by LP2's HUD icon number (uIdCockpitGFx::weaponIcon 0x00ED1E00, tables 0x0162FF80 right / 0x01630208 left)
ICONS_RIGHT = {0x01: (1, 2, 5), 0x03: (4, 7), 0x05: (8, 9, 12), 0x02: (15, 16, 19, 20), 0x06: (17, 18, 21),
               0x04: (22, 23, 26), 0x41: (38,), 0x44: (39,), 0x43: (40,), 0x45: (41,), 0x42: (42,), 0x46: (43,),
               0x47: (44,), 0x4D: (61,), 0x4E: (49,), 0x50: (50,)}
ICONS_LEFT = {0x41: (26,), 0x44: (27,), 0x43: (28,), 0x45: (29,), 0x42: (30,), 0x46: (31,), 0x47: (32,), 0x4D: (47,),
              0x4E: (37,), 0x50: (38,)}
ICONS_LEFT_GRENADE = {2: (1, 2, 3), 0: (6, 7, 8), 3: (11, 12, 13), 5: (16, 17, 18), 1: (21, 22, 23)}
# LP2's other weapons: icon texture (ID751_PCxx_<this>_ID_HQ), LP2 classes, icon numbers right / left. The icon number is
# the frame of the weapon panel in LP2's movie id751; class -> icon from the tables above. No class = no weapon uses it.
LP2_NEW = [("WPR02", ("30/3", "30/6"), (3, 6), ()), ("WPR05", ("31/2", "31/5"), (10, 13), ()),
           ("WPR06", ("31/3", "31/6"), (11, 14), ()), ("WPR10", ("33/2", "33/5"), (24, 27), ()),
           ("WPR11", ("33/3", "33/6"), (25, 28), ()), ("WPR12", ("34/0", "34/4", "34/5"), (29, 33, 34), ()),
           ("WPR13", ("34/1", "34/2"), (30, 31), ()), ("WPR14", ("34/3", "34/6"), (32, 35), ()),
           ("WPR15", ("0C",), (36,), ()), ("WPR16", ("1A", "1C", "1E", "20", "22"), (37,), ()),
           ("OWN", ("0A",), (), (44,)), ("WPVS08", ("60",), (45,), (33,)), ("WPVS09", ("63",), (46,), (34,)),
           ("WPVS10", ("61",), (47,), (35,)), ("WPVS11", ("62",), (48,), (36,)), ("WPVS15", ("6D",), (52,), (40,)),
           ("WPVS16A", ("66", "67"), (53,), ()), ("WPVS16B", ("66", "67"), (), (41,)), ("WPVS17", ("69",), (54,), (42,)),
           ("WPVS18", ("68",), (55,), (43,)), ("WPVS25", ("65",), (63,), (49, 63)), ("WPVS19", ("6A/2",), (56,), ()),
           ("WPVS20", ("6A/1",), (57,), ()), ("WPVS21", ("6A/0",), (58,), ()), ("AKEGG", ("64",), (59,), ()),
           ("WPVS14", (), (51,), (39,)), ("WPVS22", (), (60,), (46,)), ("WPVS24", (), (62,), (48,)),
           ("WPVS26", (), (64,), (50,)), ("WPVS27", (), (65,), (51,)), ("WPVS28", (), (66,), (52,))]
# LP2's special grenades: LP1's picture (grenade kind) with LP2's name
LP2_NEW_GRENADES = {2: (("15/1", 4), ("15/2", 5)), 0: (("16/1", 9), ("16/2", 10)), 3: (("17/1", 14), ("17/2", 15)),
                    5: (("18/1", 19), ("18/2", 20)), 1: (("19/1", 24), ("19/2", 25))}
# number of the name in LP2's MsgCommon (uBattleMessage::getWeaponMessageNo 0x008B1030)
LP2_NAME_NO = {"0A": 0x25, "0C": 0x23, "41": 0x60, "42": 0x64, "43": 0x62, "44": 0x61, "45": 0x63, "46": 0x65, "47": 0x66,
               "60": 0x67, "61": 0x69, "62": 0x6A, "63": 0x68, "6A/0": 0xC9, "6A/1": 0xC7, "6A/2": 0xC8}
LP2_NAME_NO.update({"%02X" % c: 0x24 for c in range(0x1A, 0x24)})
for _c, _ns in ((0x15, (0x3D, 0x40, 0x41, 0x3E, 0x3F)), (0x16, (0x42, 0x45, 0x46, 0x43, 0x44)),
                (0x17, (0x47, 0x4A, 0x4B, 0x48, 0x49)), (0x18, (0x4C, 0x4F, 0x50, 0x4D, 0x4E)),
                (0x19, (0x51, 0x54, 0x55, 0x52, 0x53)), (0x30, (0, 1, 3, 2, 4, 6, 5)), (0x31, range(7, 14)),
                (0x32, (14, 15, 16, 17, 18, 19, 20)), (0x33, range(21, 28)), (0x34, range(28, 35))):
    LP2_NAME_NO.update({"%02X/%d" % (_c, _i): _n for _i, _n in enumerate(_ns)})
# LP2 has no name for these (its default is a placeholder): our own plain words, never a number on the screen
OUR_NAMES = {"65": "VS Gatling Gun", "66": "VS Weapon", "67": "VS Weapon", "68": "VS Weapon", "69": "VS Weapon",
             "6D": "VS Flamethrower", "64": "Akrid Egg"}
# used only when LP2's text file isn't there
PLAIN_NAMES = {"30/3": "Gun Sword", "31/2": "Revolver", "31/3": "Flamethrower", "31/6": "Akrid Launcher",
               "33/2": "Hand Cannon", "33/3": "Plasma Cannon", "34/0": "Shield", "34/1": "Injection Gun",
               "34/3": "V Device", "0C": "Handgun", "1A": "Battle Armor", "0A": "T-ENG Supplier", "60": "VS Pile Bunker",
               "61": "VS Rocket Pod", "62": "VS Laser Lance", "63": "VS Rifle", "30/6": "Gun Sword",
               "31/5": "Gold Revolver", "33/5": "Hand Cannon", "33/6": "Plasma Cannon", "34/2": "Injection Gun",
               "34/4": "Shield", "34/5": "Shield", "34/6": "V Device", "6A/0": "Wrath", "6A/1": "Devil Roar",
               "6A/2": "Cobalt"}
PLAIN_NAMES.update({_k: "Battle Armor" for _k in ("1C", "1E", "20", "22")})
LP2_LANGS = {"eng": ("EN", 1), "fra": ("FR", 2), "spa": ("SP", 3), "ger": ("GE", 4), "ita": ("IT", 5), "kor": ("EN", 6),
             "jpn": ("JA", 0)}                  # LP1 language -> LP2 archive letters, language number in its text files
LINE_CURVE = ((146, 0), (160, 58), (172, 85), (192, 132), (208, 160), (226, 255))   # LP2 alpha -> LP1 alpha, measured
CELL_W, CELL_H, CELLS = 128, 56, 8              # LP1's weapon picture size; pictures side by side
SHARED = (("WPR01", 60), ("WPR03", 62), ("WPR04", 64), ("WPR08", 65), ("WPR09", 63), ("WPVS12", 171), ("WPVS13", 214),
          ("WPL02", 205), ("WPL04", 204))       # drawn alike in both games: the check of the curve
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


# ---------------------------------------------------------------- LP2's weapons
class Lp2Source:
    """LP2's HUD icon textures and weapon names; everything may be missing"""
    def __init__(self, folder, lang):
        self.tex, self.names, self.missing = {}, {}, []
        letters, number = LP2_LANGS.get(lang, ("EN", 1))
        roots = [folder] if folder else [os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcLp2Xml"),
                                         os.path.join(mtlib.ROOT, "source-files", "LP2")]

        def arc(kind, letters):
            for r in roots:
                p = os.path.join(r, "%s_%s_PC.arc" % (kind, letters))
                if os.path.exists(p):
                    try:
                        return mtlib.Arc(p).entries
                    except Exception as e:
                        self.missing.append("%s: %s" % (os.path.basename(p), e))
        for e in arc("ID_CORE", letters) or arc("ID_CORE", "EN") or []:
            n = e.name.upper().split("\\")[-1]
            if n.startswith("ID751_PC") and n.endswith("_ID_HQ") and bytes(e.data[:4]) == b"TEX\0":
                self.tex.setdefault(n[:-6].split("_", 2)[2], bytes(e.data))
        for e in arc("ID_FCORE", letters) or arc("ID_FCORE", "EN") or []:
            if e.name.lower().endswith("\\msgcommon"):
                try:
                    t = read_messages(bytes(e.data))
                    t = t.get(number) or t[1]
                    self.names = {k: t[n] for k, n in LP2_NAME_NO.items() if n < len(t)}
                except (struct.error, KeyError, UnicodeDecodeError) as x:
                    self.missing.append("names: %s" % x)
        if not self.tex:
            self.missing.append("ID_CORE")
        if not self.names:
            self.missing.append("ID_FCORE")

    def name(self, k):
        return self.names.get(k) or OUR_NAMES.get(k) or PLAIN_NAMES.get(k) or ("Grenade" if "15" <= k < "1A" else "")


def read_messages(d):
    """LP2 rMessage: 'MES\\0', u32 12, u32 name length + name + 0, then per language u32 language, u32 count, strings
    (u32 length, utf-8, 0) -> {language: [text]}"""
    o, r = 12 + struct.unpack_from("<I", d, 8)[0] + 1, {}
    while o + 8 <= len(d):
        lang, n = struct.unpack_from("<II", d, o)
        o, t = o + 8, []
        for _ in range(n):
            k = struct.unpack_from("<I", d, o)[0]
            t.append(d[o + 4:o + 4 + k].decode("utf-8"))
            o += 5 + k
        r[lang] = t
    return r


def lp2_tex_size(d):
    b, c = struct.unpack_from("<2I", d, 8)
    return b >> 17 & 0x1FFF, c & 0x1FFF


def curve(a):
    for (x0, y0), (x1, y1) in zip(LINE_CURVE, LINE_CURVE[1:]):
        if a <= x1:
            return max(0.0, y0 + (a - x0) * (y1 - y0) / (x1 - x0)) if a > x0 else 0.0
    return 255.0


def lp2_lines(d):
    """LP2 icon (fill about 140, lines brighter) -> the lines alone as LP1 has them, cut to what is drawn: rows of 0..255"""
    w, h = lp2_tex_size(d)
    rgba = lp1_texdec.decode(b"DXT5", w, h, d[24:])
    rows = [[curve(rgba[(y * w + x) * 4 + 3]) for x in range(w)] for y in range(h)]
    ys = [y for y in range(h) if max(rows[y]) > 30]
    xs = [x for x in range(w) if max(r[x] for r in rows) > 30]
    if not ys:
        raise ValueError("empty picture")
    return [r[xs[0]:xs[-1] + 1] for r in rows[ys[0]:ys[-1] + 1]]


def fit(rows):
    """into LP1's cell (2 / 1 pixels free at the edges): never enlarged; shrunk pictures get brighter, their lines are thin"""
    h, w = len(rows), len(rows[0])
    s = min(1.0, (CELL_W - 4) / w, (CELL_H - 2) / h)
    if s < 1:
        def weights(n, m):                      # area of each source pixel under target pixel i
            out = []
            for i in range(m):
                a, b = i * n / m, (i + 1) * n / m
                out.append([(k, min(b, k + 1) - max(a, k)) for k in range(int(a), min(n, int(b) + 1))
                            if min(b, k + 1) > max(a, k)])
            return out
        nw, nh = max(1, round(w * s)), max(1, round(h * s))
        wx, wy, f = weights(w, nw), weights(h, nh), (1 + 0.9 * (1 - s)) * nw * nh / (w * h)
        rows = [[min(255.0, f * sum(rows[y][x] * b * a for y, b in ys for x, a in xs)) for xs in wx] for ys in wy]
    return rows


def supplier():
    """our own drawing of the T-ENG Supplier (LP2 has only a ring there): canister, energy ring, valve, grip, back plate"""
    def arc(cx, cy, r, a0, a1, n=24):
        return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n)))
                for i in range(n + 1)]
    body = arc(33, 19, 5, 180, 270, 6) + arc(79, 19, 5, 270, 360, 6) + arc(79, 37, 5, 0, 90, 6) + arc(33, 37, 5, 90, 180, 6)
    strokes = [(body + body[:1], 255), (arc(56, 28, 10, 0, 360), 255), (arc(56, 28, 5, 0, 360), 140),
               ([(38, 15), (38, 41)], 130), ([(74, 15), (74, 41)], 130),
               ([(84, 22), (94, 22), (94, 34), (84, 34)], 255), ([(94, 28), (104, 28)], 255), ([(104, 24), (104, 32)], 255),
               ([(28, 22), (20, 22), (20, 34), (28, 34)], 255), ([(48, 42), (45, 50), (55, 50), (58, 42)], 255)]
    out = [[0.0] * CELL_W for _ in range(CELL_H)]
    for pts, lum in strokes:
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            dx, dy = x1 - x0, y1 - y0
            n = dx * dx + dy * dy
            for y in range(max(0, int(min(y0, y1)) - 2), min(CELL_H, int(max(y0, y1)) + 3)):
                for x in range(max(0, int(min(x0, x1)) - 2), min(CELL_W, int(max(x0, x1)) + 3)):
                    t = 0 if n == 0 else max(0.0, min(1.0, ((x + 0.5 - x0) * dx + (y + 0.5 - y0) * dy) / n))
                    e = math.hypot(x + 0.5 - x0 - t * dx, y + 0.5 - y0 - t * dy)
                    out[y][x] = max(out[y][x], lum * max(0.0, min(1.0, 1.25 - e)))
    return out


def lp2_weapons(src, cockpit_grenades):
    """-> (set, picture, tables) for the weapons LP1 doesn't have"""
    cells, tabs = [], {"lp2_new": {}, "lp2_new_icon_right": {}, "lp2_new_icon_left": {}}

    def add(st, spr, classes, right, left, used=True):
        for i, k in enumerate(classes):
            tabs["lp2_new"].setdefault(k, dict(set=st, spr=spr, name=src.name(k), used=used))
        for side, icons in (("right", right), ("left", left)):
            for i, n in enumerate(icons):       # icon numbers stand in the order of the classes (SP, II ...)
                k = classes[min(i, len(classes) - 1)] if classes else None
                tabs["lp2_new_icon_" + side][str(n)] = dict(set=st, spr=spr, name=src.name(k) if k else "", used=used)
    for tex, classes, right, left in LP2_NEW:
        try:
            if tex != "OWN" and tex not in src.tex:
                raise KeyError("no picture")
            cells.append(supplier() if tex == "OWN" else fit(lp2_lines(src.tex[tex])))
            spr = len(cells) - 1
        except (KeyError, ValueError, IndexError, struct.error) as e:
            spr = -1
            if src.tex:
                src.missing.append("%s: %s" % (tex, e))
        add("lp2wp", spr, classes, right, left, bool(classes))
    for kind, ks in LP2_NEW_GRENADES.items():
        for k, n in ks:
            add("cockpit", cockpit_grenades[kind][0] if kind in cockpit_grenades else -1, (k,), (), (n,))
    w, h = CELL_W * CELLS, CELL_H * ((len(cells) + CELLS - 1) // CELLS)
    px = bytearray(b"\xc8\xc8\xc8\0" * (w * h))
    for i, c in enumerate(cells):
        ox, oy = i % CELLS * CELL_W + (CELL_W - len(c[0])) // 2, i // CELLS * CELL_H + (CELL_H - len(c)) // 2
        for y, r in enumerate(c):
            for x, v in enumerate(r):
                px[((oy + y) * w + ox + x) * 4 + 3] = int(v + 0.5)
    st = dict(picture="lp2wp.png", size=[w, h], elements={}, sprites=[
        [[i % CELLS * CELL_W, i // CELLS * CELL_H, CELL_W, CELL_H, -CELL_W // 2, -CELL_H // 2, 1.0, 1.0]]
        for i in range(len(cells))])
    names = {k: src.name(k) for k in sorted(set(LP2_NAME_NO) | set(OUR_NAMES)) if src.name(k)}
    return st, (w, h, bytes(px)), dict(tabs, lp2_names=names)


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


def build(core, lang, lp2=None):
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
    l2 = Lp2Source(lp2, lang)
    st, pic, tabs = lp2_weapons(l2, gg)
    out["sets"]["lp2wp"] = st
    if st["sprites"]:
        pics["lp2wp"] = pic
    out.update(tabs)
    out["missing_lp2"] = l2.missing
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


def check_lp2(core, folder, j, lang, lp2, fail):
    """LP2's weapons: (1) nine icons both games draw alike must come out as LP1's own pictures; (2) the written picture
    must hold the lines of LP2's icon: read again with the other DXT5 reader; (3) every table entry must have a name and
    a sprite that is there"""
    src, one, s = Lp2Source(lp2, lang), Source(core), j["sets"]["lp2wp"]
    if not src.tex:
        print("  lp2wp    no LP2 picture file here, nothing to compare")
        return
    tex, spr = one.picture("cockpit"), one.sprites("cockpit")
    w, _, _, off = tex_head(tex)
    worst = 1.0
    for n, i in SHARED:
        u, v, pw, ph = spr[i][0][:4]
        a = [[dxt5_pixel(bytes(tex[off:]), w, x, y)[3] for x in range(u, u + pw)] for y in range(v, v + ph)]
        ys, xs = [y for y in range(ph) if max(a[y]) > 30], [x for x in range(pw) if max(r[x] for r in a) > 30]
        a, b = [r[xs[0]:xs[-1] + 1] for r in a[ys[0]:ys[-1] + 1]], lp2_lines(src.tex[n])
        best = -1.0
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                p = [(a[y][x], b[y + dy][x + dx] if 0 <= y + dy < len(b) and 0 <= x + dx < len(b[0]) else 0.0)
                     for y in range(len(a)) for x in range(len(a[0]))]
                mx, my = (sum(q[k] for q in p) / len(p) for k in (0, 1))
                c = sum((q[0] - mx) * (q[1] - my) for q in p)
                best = max(best, c / math.sqrt(sum((q[0] - mx) ** 2 for q in p) * sum((q[1] - my) ** 2 for q in p)))
        worst = min(worst, best)
        if best < 0.95:
            fail("lp2wp: %s looks too different from LP1's sprite %d (%.3f)" % (n, i, best))
    pw, ph, px = png_rgba(os.path.join(folder, s["picture"]))
    if [pw, ph] != s["size"]:
        fail("lp2wp: picture %dx%d, table %s" % (pw, ph, s["size"]))
        return
    n = same = shrunk = 0
    for t, classes, _, _ in LP2_NEW:
        if t != "OWN" and t not in src.tex:
            continue
        u, v = s["sprites"][n][0][:2]
        n += 1
        if t == "OWN":
            continue
        d = src.tex[t]
        tw, th = lp2_tex_size(d)
        want = [[curve(dxt5_pixel(d[24:], tw, x, y)[3]) for x in range(tw)] for y in range(th)]
        got = [px[((v + y) * pw + u + x) * 4 + 3] for y in range(CELL_H) for x in range(CELL_W)]
        if len(fit(lp2_lines(d))) == len(lp2_lines(d)):     # not shrunk: the same pixels, only moved
            a, b = sorted(q for r in want for q in r if q > 40), sorted(q for q in got if q > 40)
            if abs(len(a) - len(b)) > 0.02 * len(a) or abs(sum(a) - sum(b)) > 0.02 * sum(a):
                fail("lp2wp %s: %d line pixels, LP2 %d" % (t, len(b), len(a)))
            same += 1
        else:
            shrunk += 1
            if max(got) < 150 or sum(q > 40 for q in got) < 150:
                fail("lp2wp %s: shrunk picture is empty or too dark" % t)
    if n != len(s["sprites"]):
        fail("lp2wp: %d sprites, expected %d" % (len(s["sprites"]), n))
    for tab in ("lp2_new", "lp2_new_icon_right", "lp2_new_icon_left"):
        for k, e in j[tab].items():
            if not e["name"] and e["used"]:
                fail("%s %s: no name" % (tab, k))
            if not -1 <= e["spr"] < len(j["sets"][e["set"]]["sprites"]):
                fail("%s %s: sprite %s" % (tab, k, e["spr"]))
    twice = [k for t in ("", "_icon_right", "_icon_left") for k in j["lp2" + t] if k in j["lp2_new" + t]]
    if twice:
        fail("in both tables: %s" % twice)
    print("  lp2wp    %dx%d  %d pictures: %d with LP2's own pixels, %d shrunk, 1 ours; likeness to LP1 on %d shared guns "
          "at least %.3f" % (pw, ph, n, same, shrunk, len(SHARED), worst))


def check(core, folder, lang="eng", lp2=None):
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
    check_lp2(core, folder, j, lang, lp2, fail)
    if j["missing"]:
        fail("missing: %s" % ", ".join(j["missing"]))
    print("lp1_hud check: %s" % ("OK" if not bad else "%d problems" % bad))
    return bad


def put(path, data):
    """write a new file and swap it in: a test copy's files are hard links to game\\LP2, writing into one changes them all"""
    tmp = path + ".new"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="lpc folder to write into (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--copy", default=None, help="game copy name, e.g. LP2f (writes game\\<copy>\\nativePC\\lpc)")
    ap.add_argument("--lang", default="eng", help="LP1 language of the words in the pictures: eng fra ger ita spa kor jpn")
    ap.add_argument("--lp2", default=None, help="folder with LP2's ID_CORE_*_PC.arc / ID_FCORE_*_PC.arc (default game\\LP2)")
    ap.add_argument("--check", action="store_true", help="compare the written files with LP1's; exit code 1 on a difference")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lpc = a.out or os.path.join(mtlib.ROOT, "game", a.copy or "LP2", "nativePC", "lpc")
    folder = os.path.join(lpc, "ui", "hud1")
    core = find_core(a.lang)
    if a.check:
        sys.exit(1 if check(core, folder, a.lang, a.lp2) else 0)
    out, pics = build(core, a.lang, a.lp2)
    text = json.dumps(out, separators=(",", ":"))
    for st, s in out["sets"].items():
        print("%-8s %4d x %-4d  %3d sprites  %3d elements" % (st, s["size"][0], s["size"][1], len(s["sprites"]),
                                                              len(s["elements"])))
    print("%s, %d LP1 weapons, %d LP2 weapons with an LP1 picture, missing: %s" % (
        os.path.basename(core), len(out["weapons"]), len(out["lp2"]), ", ".join(out["missing"]) or "nothing"))
    print("%d LP2 weapons without one (%d pictures), LP2 files missing: %s" % (
        len(out["lp2_new"]), len(out["sets"]["lp2wp"]["sprites"]), ", ".join(out["missing_lp2"]) or "nothing"))
    if a.dry:
        return
    os.makedirs(folder, exist_ok=True)
    for st, (w, h, rgba) in pics.items():
        put(os.path.join(folder, st + ".png"), lp1_hints.png_bytes(w, h, rgba))
    put(os.path.join(folder, "hud1.json"), text.encode("utf-8"))
    print("wrote %s (%d KB json)" % (folder, len(text) // 1024))


if __name__ == "__main__":
    main()
