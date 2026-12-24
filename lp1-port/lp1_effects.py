"""LP1 particle effects (rEffectSetDataList .esl + rEffectAnimation .efa + rTexture) -> LP2 effect lists
(rEffectList .efl + rEffectAnim .ean + rTexture). Flake, 2026-11-04. Python 3 stdlib only.

  python lp1_effects.py --stage s104 [--out <game>\\nativePC\\lpc] [--only s10413,core00] [--dump]

What it converts (Missions 0/1 for now: s223, s104, s111; the code is general for every stage):
  * the stage's scenery effect sets (LP1 rScrList mType 4: mPara1 = cull distance cm, mPara2 = pre-warm ticks,
    mPara3 bit 0 = horizontal-distance cull) and its "core" weather set (mType 3: 11 camera-following tiles);
  * every instance of a set becomes one LP2 element (common + draw + envelope + motion block, cloned from 1-08's
    ap0_moya element 0 and patched), at its LP1 world position. Identical blocks are shared (lp2_efl.build).

Element types: LP1 0 (sprite) and 9 (simple sprite) -> LP2 0 (camera-facing billboard; same vertex packing and size
formula in both games: halfH = size * frameH / 2 cm, halfW = size * aspect * frameW / 2). LP1 1 (trail) -> LP2 0
sprites with the head width (approximation: no ribbon). LP1 2 / 14 (3D quad) -> LP2 type 2 is not decoded far enough
yet -> sprite approximation (logged). Others (5 models, 7 / 12 flares, ...) are logged as skipped.
Motion: LP1 kind 0 -> LP2 0 (follows emitter), 1/2 -> 1 (velocity + accel + gravity), 3/4 -> 2 (damping + growing fall),
5.. -> 0 (logged). Fade (LP1 b1) == LP2 envelope. All timing is 30 ticks/s in both games, distances cm.
Float pairs: LP1 base +- r, LP2 base + rnd01 * rand -> (b - r, 2 r). u16 pairs are the same in both.

Output (new files only; regenerated files are backed up to work\\scratch\\flake\\backup\\ first):
  lpc\\fx\\<stage>\\<set>.efl                     one per set
  lpc\\fx\\effect\\<lp1 path>.ean / _BM.tex       shared EFA / texture conversions (same LP1 path = same file)
  lpc\\fx\\<stage>\\fx.txt                        what src\\lp1\\lp1_fx.cpp spawns (format at write_list())
  lpc\\fx\\<stage>\\fx_report.json                counts, skipped elements, warnings
Field tables: lp1_esl.py (LP1), lp2_efl.py (LP2); evidence in notes\\engine\\effects.md.
"""
import argparse, json, math, os, shutil, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "xfs"))
import mtlib, lp1_esl as E, lp2_efl as L, lp1_tex
import lp1_fxtypes as PT   # Puff 2026-11-24: LP1 element types 5 / 15 and trail mode 1

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
BACKUP = os.path.join(mtlib.WORK, "scratch", "flake", "backup")
B = chr(92)
PREFIX = "lpc" + B + "fx" + B          # resource-path prefix of our converted files

T_ESL = mtlib.lp1_type_id("rEffectSetDataList")
T_EFA = mtlib.lp1_type_id("rEffectAnimation")
T_TEX = mtlib.lp1_type_id("rTexture")
T_RSL = mtlib.lp1_type_id("rScrList")
T_EFL2 = mtlib.type_id("rEffectList")

R = E.read
TWO_PI = 2.0 * math.pi


# ------------------------------------------------------------------ helpers
def pair(b, off):
    """LP1 float (base, +-r) -> LP2 (base - r, 2r)."""
    v, r = R(b, off, "2f")
    r = abs(r)
    return (v - r, 2.0 * r)


# Cine6 2026-11-26 (see the motion kind 1 branch): LP1 speed curves. "demo" (default) = cut-scene sets only (checked
# against LP1 in d22x01); "all" = stage sets too (core hm__01/02/03/05, wp0301, wp4200, vs__05: not checked); "0" = off
SPEED_CURVE = os.environ.get("LP1FX_SPEED_CURVE", "demo")
# Room1 2026-12-24 (d70000, Gale's breath): LP1 key curve 6 = a sprite's size over its life; LP1 0x004DDEC0 / 0x004E6CD0 take it INSTEAD of
# the size at +0x120. d70000_05_w has 1.0 there (2.56 m, whited out the picture) and 0.04 -> 0.15 in the curve (10 -> 38 cm). LP2's sprites have
# the same curve (draw +0x34, tick 0x005DCEE0), so it goes over 1:1. "demo" (default) = cut-scene sets only; "all" = stage sets too
# (core hm__01 / 02 / 03 / 05, hm0001, vs__05, om70000x: not checked against LP1); "0" = off.
SIZE_CURVE = os.environ.get("LP1FX_SIZE_CURVE", "demo")


# Cine7 2026-11-26: LP1 draws an element in the pass its header byte +0x03 names (0x004D86F0: 3 -> 5, 0 -> 6, 2 -> 7,
# 1 -> 10), passes in that order, depth-sorted only inside a pass. d22x01 f712: the dark puffs (G-eye_ashimoto, layer 1 =
# pass 10) draw over the smoke haze (building_smk2, layer 2 = pass 7) in LP1; sorted by depth alone ours put the haze
# over them and the puffs vanished. draw_order turns the pass into a sort-key band: rank x PASS_STEP cm (positive =
# drawn earlier), big sprites +PASS_BIG inside a band. "demo" (default) = cut-scene sets, "all", "0" = off
PASS_ORDER = os.environ.get("LP1FX_PASS_ORDER", "demo")
PASS_RANK = {3: 3, 0: 2, 2: 1, 1: 0}   # LP1 layer -> bands drawn first .. last (passes 5, 6, 7, 10)
PASS_STEP = 8000.0
PASS_BIG = 4000.0


def pass_order(cv):
    return PASS_ORDER == "all" or (PASS_ORDER == "demo" and getattr(cv, "demo_sets", False))


# Cine10 2026-12-03: LP1 renderFlags 0x20 = a fixed sort key. LP1 0x004F1A40 (from the sprite drawer 0x004F1BB0) returns
# element +0x76 as the key instead of the view depth (0x00449010: view z x a camera scale, clamped to 0xFFE); 0xFFF sorts
# behind everything. d22x06's sky clouds (30_s, 4 elements) are 0xFFF: in LP1 they are always drawn before the lightning
# bolt (50_s, depth-sorted, 126 km away); the sky-flash quads (51_s / 52_s, key 0) after everything. LP2 clamps a
# computed key to 32765 cm (327 m), so the bolt and the clouds 72-177 km away had equal keys and were drawn in no fixed
# order: the bolt showed in some runs only, under a cloud (pale lavender, soft) in others. Ours: LP2 fixed key (flags04
# bit 1, u16 draw +0x10): 0xFFF -> 32766 (LP2's own backdrops use 32761-32766), else k / 4095 x 32766 = 8 cm a unit
# (keeps LP1's order; LP1's depth scale, camera-ish object +0x2A90 -> +0x1F0, is not decoded: d22x02_191's smoke layers,
# keys 40..1100 for 5..207 m, suggest 10-20 cm a unit: GUESS for keys other than 0 / 0xFFF). Six demos: d22x06 18
# elements, d22x02 72, others 0. "demo" (default) = cut-scene sets, "all", "0" = off.
FIXED_SORT = os.environ.get("LP1FX_FIXED_SORT", "demo")


def fixed_sort_on(cv):
    return FIXED_SORT == "all" or (FIXED_SORT == "demo" and getattr(cv, "demo_sets", False))


def fixed_sort(el2, el):
    """Cine10: LP1 renderFlags 0x20 -> LP2 fixed sort key (see FIXED_SORT)."""
    b, o = el.b, el.o
    if not struct.unpack_from("<I", b, o + 0x78)[0] & 0x20 or el2.kinds[1] == 10 or not el2.blocks[1] \
            or len(el2.blocks[1]) < 0x18:
        return False
    k = struct.unpack_from("<H", b, o + 0x76)[0] & 0xFFF
    key = 32766 if k >= 0xFFF else min(32765, int(round(k * 32766.0 / 4095.0)))
    d = bytearray(el2.blocks[1])
    f04 = struct.unpack_from("<I", d, 0x04)[0]
    L.setf(d, 0x004, "I", (f04 & ~0x80000001) | 2)
    L.setf(d, 0x010, "H", key)
    L.setf(d, 0x014, "f", 0.0)
    el2.blocks[1] = bytes(d)
    el2.lp1_fixed_key = key
    return True


# End9 2026-12-10 (m01-CS06): LP1 key curve 2 animates an element's colour (Lp1Element.colour_keys); without it the
# elements drew their file colour (d22x00 / d22x02 cockpit buttons all red instead of LP1's green / orange / red).
# LP2's element has no colour curve we write, so the element gets the keys' time-weighted mean, held. "demo" (default)
# = demo sets only (as SPEED_CURVE; ~300 instances in the six M0/M1 demos: cockpit lamps, arm / helmet lights), "all" =
# stage and event sets too (not checked yet), "0" = the old file colour.
COLOUR_KEYS = os.environ.get("LP1FX_COLOUR_KEYS", "demo")
# End9 2026-12-10 (m01-CS06): LP1 type 2 / 14 quads have a half width (+0x120) and a half height (+0x128); the sprite
# took the height only and the cell's own shape, so d22x00_03_v's screen veil (16.1 x 8.5) drew as a dark round patch
# mid-screen and the text lines (3.5 x 0.5 on 96 x 32 cells) came out a third as long. The sprite aspect now gives
# LP1's width, camera-facing quads (+0x14C plane 4) take LP1's roll (+0x140: the screen's bar graph lies on its side)
# and lp1_demo_fx draws plane 2 / 3 quads flat (quad_lp2: the light streak over the screen was a big diagonal band).
# "demo" (default) = demo sets only, "all" = stages too (not checked; quad_lp2 stays demo / unit sets), "0" = before.
QUAD_ASPECT = os.environ.get("LP1FX_QUAD_ASPECT", "demo")
# Only quads up to QUAD_MAX_CM half width / height: d22x02_181_v's 40-80 cm black shading quads, widened and stood
# up, blacked out the cockpit at f2277 (LP1 shows it); they keep the old square sprite. The screen quads are <= 16.1.
QUAD_MAX_CM = float(os.environ.get("LP1FX_QUAD_MAX_CM", "20"))


# Hive10 2026-12-22: stage sets whose LP1 type 2 / 14 quads keep LP1's own plane and angles (quad_exact) instead of a
# camera-facing sprite. s104 s10405 = the webs and dark stains on the floor under the Akrid nests (12 quads, 2.4-4 m, at
# the nests' own points): as sprites they stood up around the nest and were cut off in hard horizontal lines by the floor.
# LP1FX_STAGE_QUADS="" = before.
STAGE_QUADS = set(x for x in os.environ.get("LP1FX_STAGE_QUADS", "s104/s10405,s111/s11104,s111/s11106,s111/s11107").split(",") if x)


def quad_ok(el):
    """End9 2026-12-10: an LP1 type 2 / 14 quad that QUAD_ASPECT / quad_lp2's stand apply to (size cap)."""
    return el.type in (2, 14) and max(el.f(0x120, "f"), el.f(0x128, "f")) <= QUAD_MAX_CM


def colour_key_mean(keys):
    """(colour B, colour A) bytes: the time-weighted mean of LP1 colour keys (one key: that key)."""
    if len(keys) == 1 or keys[-1][0] <= keys[0][0]:
        return list(keys[0][1]), list(keys[0][2])
    out = []
    for slot in (1, 2):
        acc = [0.0] * 4
        for k0, k1 in zip(keys, keys[1:]):
            dt = k1[0] - k0[0]
            for c in range(4):
                acc[c] += dt * (k0[slot][c] + k1[slot][c]) / 2.0
        span = float(keys[-1][0] - keys[0][0])
        out.append([max(0, min(255, int(round(a / span)))) for a in acc])
    return out[0], out[1]


def curves_on(cv):
    """Cine6 2026-11-26: LP1 key curves (speed 13, type-5 scale 6) for this converter's sets (SPEED_CURVE)"""
    return SPEED_CURVE == "all" or (SPEED_CURVE == "demo" and getattr(cv, "demo_sets", False))


def curve_at(keys, t):
    """LP1 key curve value at tick t (constant before the first key / after the last, linear between)"""
    if t <= keys[0][0]:
        return keys[0][1]
    for (t0, v0, _), (t1, v1, _) in zip(keys, keys[1:]):
        if t <= t1:
            return v0 + (v1 - v0) * (t - t0) / float(max(1, t1 - t0))
    return keys[-1][1]


def curve_path(keys, life, accel, push):
    """Cine6 2026-11-26: LP1's motion with a speed curve (0x004EA980 + moveKind1) for one particle that starts along
    its base axis: each tick v = |v|-normalised x curve(age), pos += v, v += accel along the axis + (0, push, 0).
    -> per-tick motion along the axis and up (lists of length life)."""
    vx, vy = 1.0, 0.0
    along, up = [], []
    for t in range(int(life)):
        n = math.hypot(vx, vy) or 1.0
        s = curve_at(keys, t)
        vx, vy = vx / n * s, vy / n * s
        along.append(vx)
        up.append(vy)
        vx += accel
        vy += push
    return along, up


def line_fit(vs):
    """least-squares line through vs[0..n-1]: (value at 0, change per tick), never running below 0 before the end"""
    ts = list(range(len(vs)))
    mt, mv = sum(ts) / len(ts), sum(vs) / len(vs)
    den = sum((t - mt) ** 2 for t in ts)
    a = sum((t - mt) * (v - mv) for t, v in zip(ts, vs)) / den if den else 0.0
    s0 = mv - a * mt
    if s0 + a * len(vs) < 0.0:
        a = -s0 / len(vs)
    return s0, a


def lp1_axis(b, off):
    """LP1 axis block (s16 angX / angY / angZ at +0 / +4 / +8, base axis +0xC, order +0xD) -> unit vector (0x004D6330,
    row vectors). Only order 2 (Y, X, Z) is decoded (0x00642D80), the only one LP1's glow sprites use."""
    if b[off + 0xD] != 2 or b[off + 0xC] > 6:
        return None
    ax, ay, az = (struct.unpack_from("<h", b, off + k)[0] * TWO_PI / 4096.0 for k in (0, 4, 8))
    x, y, z = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1), (0, 0, 1))[b[off + 0xC]]
    x, z = x * math.cos(ay) + z * math.sin(ay), z * math.cos(ay) - x * math.sin(ay)
    y, z = y * math.cos(ax) - z * math.sin(ax), y * math.sin(ax) + z * math.cos(ax)
    x, y = x * math.cos(az) - y * math.sin(az), x * math.sin(az) + y * math.cos(az)
    return x, y, z


def ang_pair(b, off):
    """LP1 s16 (base, +-r), 4096 = 360 deg -> LP2 radians (base - r, 2r)."""
    v, r = R(b, off, "2h")
    r = abs(r)
    k = TWO_PI / 4096.0
    return ((v - r) * k, 2.0 * r * k)


def rgba(b4):
    """LP1 colour bytes B, G, R, A (D3DCOLOR) -> LP2 colour u32 with R in the low byte (tested in game: 0xFF0000FF
    draws red)."""
    bb, g, r, a = b4
    return r | g << 8 | bb << 16 | a << 24


def quat_y(a):
    return (0.0, math.sin(a / 2.0), 0.0, math.cos(a / 2.0))


def rot_y(v, a):
    c, s = math.cos(a), math.sin(a)
    return (v[0] * c + v[2] * s, v[1], -v[0] * s + v[2] * c)


# blend: LP1 bytes are D3DBLEND - 1 / D3DBLENDOP - 1. LP2 index = BLEND_MODES (draw byte 0x12 low nibble).
D3D_SRCALPHA, D3D_INVSRCALPHA, D3D_ONE, D3D_SRCCOLOR, D3D_DESTCOLOR = 5, 6, 2, 3, 9
def blend_index(src, dst, op):
    src, dst, op = src + 1, dst + 1, op + 1
    rev = op == 3
    if src == D3D_ONE and dst == D3D_ONE:
        return 9 if rev else 4
    if src == D3D_SRCALPHA and dst == D3D_ONE:
        return 5 if rev else 0
    if src == D3D_SRCALPHA and dst == D3D_INVSRCALPHA:
        return 6 if rev else 1
    if src == D3D_SRCCOLOR and dst == D3D_ONE:
        return 7 if rev else 2
    if src == D3D_SRCCOLOR and dst == D3D_INVSRCALPHA:
        return 8 if rev else 3
    if src == D3D_DESTCOLOR:
        return 12 if dst == D3D_ONE else 13
    return 1 if dst == D3D_INVSRCALPHA else 0


# ------------------------------------------------------------------ LP1 side
class Lp1Element:
    """One LP1 element blob (body offset o) split into its blocks."""
    def __init__(self, body, o):
        self.o = o
        self.type, self.fk, self.mk = body[o], body[o + 1], body[o + 2]
        self.b = body                       # all offsets below are absolute in body
        q = o + E.TYPE_SIZE[self.type]
        self.fade = q if E.FADE_SIZE[self.fk] else None
        q += E.FADE_SIZE[self.fk]
        self.motion = q if E.MOTION_SIZE[self.mk] else None
        q += E.MOTION_SIZE[self.mk]
        self.points = [R(body, q + 0x10 * k, "3f") for k in range(body[o + 0xC])]
        q += 0x10 * body[o + 0xC]
        self.textures = [E.cstr(body[q + 0xC0 * k:q + 0xC0 * k + 0x40]) for k in range(body[o + 0xB0])]
        q += 0xC0 * body[o + 0xB0] + R(body, o + 0x98, "I")
        self.extra2 = q                     # type 7: flare sub-sprites (0x20 each)

    def f(self, off, fmt):
        return R(self.b, self.o + off, fmt)

    def curve(self, idx):
        """Cine6 2026-11-26: LP1 per-element key curve idx, or None. The element's key data follows its textures
        (size o + 0x98): 20 u32 offsets (0 = none), each curve u32 n, u32 id, n keys of (u32 tick, f32 value, f32
        +-random). LP1 uses them when the element instance has +0x9C bit 25 (0x004DB0D0 / 0x004EA980), which d22x01's
        15_s instances all have at run time (read in the LP1c copy) although the file's header byte 3 differs (1 / 2): the
        key data being there is the test used here. Index 13 = particle speed over its life (motion kinds 1 / 2: LP1
        sets |velocity| to it every tick)."""
        b, o = self.b, self.o
        if not R(b, o + 0x98, "I") or idx >= 20:
            return None
        q = (o + E.TYPE_SIZE[self.type] + E.FADE_SIZE[self.fk] + E.MOTION_SIZE[self.mk] + 0x10 * b[o + 0xC]
             + 0xC0 * b[o + 0xB0])
        x = R(b, q + 4 * idx, "I")
        if not x or q + x + 8 > len(b):
            return None
        n, cid = R(b, q + x, "2I")
        if n < 1 or n > 16 or cid != idx:
            return None
        keys = [R(b, q + x + 8 + 12 * k, "Iff") for k in range(n)]
        if any(keys[k + 1][0] < keys[k][0] for k in range(n - 1)):
            return None
        return keys

    def size_curve_lp2(self, grow, idx=6):
        """Room1 2026-12-24: LP1 key curve 6 (sprite size) as an LP2 curve block, or None. LP1 header: u16 count, u8 loop, u8
        interpolation (0 linear, 1 three-point, 2 spline, 3 hold), u8 id, u8 clock (0 / 1 = particle age), u8 "only at birth"; LP2 packs the
        same into one u32 (0x005B0BB0, 0x0076E1C0). Keys (u32 tick, value, spread): LP1 value +- spread, LP2 value + rnd01 x spread.
        LP1 adds the growth +0x128 as a constant while the curve runs (grow = its base; the spread of it is left out)."""
        b, o = self.b, self.o
        if not R(b, o + 0x98, "I"):
            return None
        q = (o + E.TYPE_SIZE[self.type] + E.FADE_SIZE[self.fk] + E.MOTION_SIZE[self.mk] + 0x10 * b[o + 0xC]
             + 0xC0 * b[o + 0xB0])
        x = R(b, q + 4 * idx, "I")
        if not x or q + x + 8 > len(b):
            return None
        n, loop, interp, cid, clock, birth, _ = R(b, q + x, "H6B")
        if not 1 <= n <= 255 or cid != idx or interp > 3 or clock > 1 or q + x + 8 + 12 * n > len(b):
            return None
        out = struct.pack("<I", n | interp << 27 | (1 << 30 if loop else 0) | (1 << 31 if birth else 0))
        for k in range(n):
            t, v, r = R(b, q + x + 8 + 12 * k, "Iff")
            v, r = v + (0.0 if birth else grow), abs(r)
            out += struct.pack("<Iff", t, v - r, 2.0 * r)
        return out, bool(birth)

    def colour_keys(self):
        """End9 2026-12-10 (m01-CS06): LP1 key curve 2 = the element colour over time: n keys of (u32 tick, colour B,
        colour A) as D3DCOLOR bytes B, G, R, A, 12 bytes each, same table as curve(). d22x00_03_v's cockpit buttons (LP1
        elements 6800 / 7472 / 8144) carry red (14, 14, 253) as their colour and pulse green / orange / red through this
        curve (ticks 0 / 8 / 16). None when absent."""
        b, o = self.b, self.o
        if not R(b, o + 0x98, "I"):
            return None
        q = (o + E.TYPE_SIZE[self.type] + E.FADE_SIZE[self.fk] + E.MOTION_SIZE[self.mk] + 0x10 * b[o + 0xC]
             + 0xC0 * b[o + 0xB0])
        x = R(b, q + 8, "I")
        if not x or q + x + 8 > len(b):
            return None
        n, _loop, cid = R(b, q + x, "HHI")   # u16 count, u16 flags (1 on the buttons: they loop), u32 curve id
        if n < 1 or n > 16 or cid != 2 or q + x + 8 + 12 * n > len(b):
            return None
        keys = [(R(b, q + x + 8 + 12 * k, "I"), list(b[q + x + 12 + 12 * k:q + x + 16 + 12 * k]),
                 list(b[q + x + 16 + 12 * k:q + x + 20 + 12 * k])) for k in range(n)]
        if any(keys[k + 1][0] < keys[k][0] for k in range(n - 1)):
            return None
        return keys

    def shape_curve(self):
        """Cine7 2026-11-26: LP1 key curve 1 = the emitter shape parameters (+0x10, 6 floats) over the element's emit
        ticks: n keys of (u32 tick, 6 f32), 28 bytes each (d22x01_03_s's freeze road: box x 0+-200 / z 0+-200 at tick 0
        -> x -100+-400 / z 200+-2000 at tick 30, the ice running 20 m down the road). None when absent."""
        b, o = self.b, self.o
        if not R(b, o + 0x98, "I"):
            return None
        q = (o + E.TYPE_SIZE[self.type] + E.FADE_SIZE[self.fk] + E.MOTION_SIZE[self.mk] + 0x10 * b[o + 0xC]
             + 0xC0 * b[o + 0xB0])
        x = R(b, q + 4, "I")
        if not x or q + x + 8 > len(b):
            return None
        n, cid = R(b, q + x, "2I")
        if n < 1 or n > 16 or cid != 1 or q + x + 8 + 28 * n > len(b):
            return None
        keys = [(R(b, q + x + 8 + 28 * k, "I"), R(b, q + x + 12 + 28 * k, "6f")) for k in range(n)]
        if any(keys[k + 1][0] < keys[k][0] for k in range(n - 1)):
            return None
        return keys

    @property
    def efa(self):
        return E.cstr(self.b[self.o + 0xC0:self.o + 0x100]) if self.type in (0, 1, 2, 3, 6, 7, 9, 12, 13, 14) else ""


class Lp1Set:
    def __init__(self, name, d):
        if d[:4] != b"ESL\0":
            raise ValueError("not an ESL: " + name)
        self.name = name
        n = R(d, 8, "I")
        body = d[0x20:]
        self.instances = []
        self.elements = {}
        for i in range(n):
            o = R(body, i * 0x40, "I")
            inst = dict(elem=o, group=R(body, i * 0x40 + 4, "i"), material=R(body, i * 0x40 + 8, "i"),
                        delay=R(body, i * 0x40 + 0x14, "hH"), pos=R(body, i * 0x40 + 0x20, "3f"),
                        rot=R(body, i * 0x40 + 0x30, "3f"),
                        joint=R(body, i * 0x40 + 0x0C, "i"),   # Puff 2026-11-24: owner joint (element joints, demos)
                        axis=body[i * 0x40 + 0x11])            # Puff 2026-11-24: base axis, 6 = the owner's direction
            self.instances.append(inst)
            if o not in self.elements:
                self.elements[o] = Lp1Element(body, o)


class Efa:
    """rEffectAnimation: rects (x, y, w, h) and sequences of (rect, ticks, ctl)."""
    def __init__(self, d):
        if d[:4] != b"EFA\0":
            raise ValueError("not an EFA")
        nr, nf, ns = R(d, 8, "H"), R(d, 0xA, "H"), d[0xC]
        al = lambda x: (x + 15) & ~15
        pr = 0x10; ps = pr + nr * 0x10; pf = ps + al(ns * 4)
        self.rects = [R(d, pr + 0x10 * i, "4H") for i in range(nr)]
        starts = [R(d, ps + 4 * i, "I") for i in range(ns)]
        self.seqs = []
        for s in starts:
            fr, j = [], s
            while j < nf:
                r, c, ln = struct.unpack_from("<HBB", d, pf + 4 * j)
                fr.append((r, max(1, c & 0x1F), c))
                j += 1
                if c & 0x40:
                    break
            self.seqs.append(fr)

    def oneshot(self, seq):
        fr = self.seqs[seq] if seq < len(self.seqs) else []
        return bool(fr and fr[-1][2] & 0x80)

    def expanded_index(self, seq, k):
        fr = self.seqs[seq] if seq < len(self.seqs) else []
        return sum(t for _, t, _ in fr[:k])

    def uniform_ticks(self, seq):
        fr = self.seqs[seq] if seq < len(self.seqs) else []
        ts = {t for _, t, _ in fr}
        return ts.pop() if len(ts) == 1 else None


def efa_to_ean(efa):
    """LP2 'EAN\\0' v0x20060501: header 0x10 (bodySize, nPatterns), patterns 0x20 each (u32 frameOff (body-relative),
    u16 nFrames, u16 0, u32 halfW, u32 halfH, u32 u0, u32 v0, u16 cols, u16 nFrames, u16 w, u16 h), then frames 8 B
    (u16 u, v, w, h). Frames are repeated by their LP1 tick count, so LP2 plays them at frameSpeed 1."""
    pats = []
    for fr in efa.seqs:
        frames = []
        for r, t, _ in fr:
            x, y, w, h = efa.rects[r] if r < len(efa.rects) else (0, 0, 1, 1)
            frames += [(x, y, w, h)] * t
        pats.append(frames or [(0, 0, 1, 1)])
    body = bytearray(0x20 * len(pats))
    fo = len(body)
    for i, frames in enumerate(pats):
        x, y, w, h = frames[0]
        struct.pack_into("<IHHIIIIHHHH", body, 0x20 * i, fo, len(frames), 0, w // 2, h // 2, x, y, 1, len(frames), w, h)
        fo += 8 * len(frames)
    for frames in pats:
        for fr in frames:
            body += struct.pack("<4H", *fr)
    return struct.pack("<4sIII", b"EAN\0", 0x20060501, len(body), len(pats)) + bytes(body)


# ------------------------------------------------------------------ LP2 templates
class Templates:
    def __init__(self):
        a = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", "aArea_1_08.arc"))
        moya = next(e.data for e in a.entries if e.type == T_EFL2 and e.name.lower().endswith("ap0_moya"))
        _, els = L.parse(moya)
        el = els[0]
        assert el.kinds == [2, 0, 1, 1], el.kinds
        self.common, self.draw0, self.env, self.motion1 = (bytearray(x) for x in el.blocks)
        # neutral defaults for the fields we don't map
        L.setf(self.draw0, 0x30, "I", 0); L.setf(self.draw0, 0x34, "I", 0)
        L.setf(self.draw0, 0x42, "HH", 0, 0); L.setf(self.draw0, 0x198, "I", 0)
        L.setf(self.common, 0x1CC, "5I", 0, 0, 0, 0, 0)


# ------------------------------------------------------------------ element conversion
# Tex 2026-11-08: lamp flares as small soft glows (Converter.FLARE_*); LP1FX_FLARE_TEX=0 = the earlier flares
FLARE_TEX = os.environ.get("LP1FX_FLARE_TEX", "1") != "0"
# Lumen11 2026-12-02: LP1's type-7 flares are screen-space (uEffectEdit draw case 7 0x004F5B00): every sub-sprite is
# written (the ghosts too, tpos = their place on the line light -> mirrored point) with an fx.txt 'flare' line; lp1_fx.cpp
# sizes / places / fades them per frame like LP1 ([LP1Test] FxFlareScreen). LP1FX_FLARE_SCREEN=0 = Tex's world sprites at
# the light only.
FLARE_SCREEN = os.environ.get("LP1FX_FLARE_SCREEN", "1") != "0"
SOFT_PARTICLES = os.environ.get("LP1FX_SOFT", "1") != "0"   # test switch: LP1FX_SOFT=0 turns LP2's soft particles off
TYPE9_SCALE = 2.0
# Flake 2026-11-25: LP1 type-9 flakes get LP2's soft-particle byte (draw +0x38) so they fade where they meet geometry and
# characters instead of clipping through enemies (Chris: "they clip with enemies"). LP1 has none for them; at flake size
# it only shows at intersections. LP1FX_FLAKE_SOFT=0 = off (LP1's).
FLAKE_SOFT = int(os.environ.get("LP1FX_FLAKE_SOFT", "10"))
# Flake2 2026-11-06: LP1 type 2 / 14 3D quads are drawn as camera-facing sprites (approximation). A giant one (s10408
# element 0: a 54-size black quad emitted every tick, rising 6 m a tick from 40 m under the ground) turned into a
# screen-filling dark billboard near x -14000..-18500 that changed every tick: a 30 Hz brightness strobe (whole-frame
# mean -15, sawtooth). Quads at least this big and shorter-lived are skipped until LP2's type 2 is decoded.
TRAILS_AS_SPRITES = False   # Flake2 2026-11-06: LP1 type 1 trails (ribbons) are not drawn until LP2's trail type is decoded
# Flake4 2026-11-08: LP1 type 1 trails -> LP2's own trail type (EFL draw kind 1, drawn by uEffect type-1 drawer
# 0x005F8DC0, particle init 0x005C2180). Both games share the design: a particle keeps a position history of n points
# (LP1 element +0x0D, LP2 draw byte 0x171) filled by one of the same build modes (LP1 header +0xB1 0/1/2 =
# 0x004E3500 / 0x004E3730 / 0x004E3920; LP2 draw byte 0x170, mode 0 init 0x005CD450 is the same code as LP1's
# 0x004E3500), drawn as a camera-facing ribbon from head to tail with the .efa frame stretched along it.
# LP2 type-1 block after the shared prefix (0..0x16F):
#   0x170 u8 history mode, 0x171 u8 points, 0x172 low nibble tail colour on (particle flag 0x1000),
#   0x174 low nibble tail width on (flag 0x2000), 0x176 low nibble mode-5 sub-mode, 0x178 / 0x17C tail colours,
#   0x180 head width (base, rand), 0x188 head width speed, 0x190 tail width, 0x198 tail width speed (cm; x the draw
#   size 0x20 and the instance scale), 0x1A0 / 0x1A4 / 0x1A8 curve offsets (tail colour, head / tail width), 0x1B0
#   mode parameters (modes 1..6). s111's waterfalls (s11106) and drips (s11103) are LP1 mode-0 trails.
# LP1FX_TRAILS=0 = the old behaviour (trails skipped).
TRAILS_LP2 = os.environ.get("LP1FX_TRAILS", "1") != "0"
TYPE13_TRAIL = os.environ.get("LP1FX_TYPE13", "1") != "0"
GLARE_CONE_SKIP = os.environ.get("LP1FX_GLARE_CONE", "1") != "0"   # Lumen10 2026-12-02 (type 14 view cone)   # Lumen10 2026-12-02: LP1 type 13 drawn as its type-1 trail
# Hive6 2026-12-22: LP1 type 12 (glow sprite) fades with the view: alpha x (1 - 2 acos(axis . to camera) / cone), hidden
# past it, and x (1 - distance / fadeDist) (draw 0x004F6B30; axis = base axis turned by the s16 angles, 0x004D6330).
# s111's 7 hive glows (s11104, cone 3.6 rad, axes pointing back into the chamber) are invisible from the front; ours
# were always on and filled the hive's sac holes with haze. Written as fx.txt "cone" lines, applied in lp1_fx.cpp.
GLARE_FADE = os.environ.get("LP1FX_GLARE_FADE", "1") != "0"
TRAIL_BLOCK = 0x1C0
# Cine9 2026-12-02: LP1 trail build mode 2 (init 0x004E3920, per tick 0x004E99D0) = LP2 history mode 2 (init
# 0x005CDD90, per tick 0x005E5EB0), the same code: the history shifts one point a tick from the particle, and each
# point i is pulled toward an end point (the instance offset in emitter space, moved by the emitter matrix) by
# (i / (n - 1))^2, the last point sits on it: a ribbon from the particle to the emitter. LP2 adds a 2-float block
# at draw +0x1B0 (base, rand: a time the end point stays anchored; 0 = forever, as LP1) and a detach flag (2).
# d22x06_50_s (lightning) is one: 2 points, head 150 m below the emitter, head width 100 m -> 10 cm tail, the
# jagged bolt is the lp8100 texture cell. LP1FX_TRAIL2 = demo (default: cut-scene sets only, cv.demo_sets) | all
# (stage sets too: s223 lamp glows, s111 hive, s123, ak1040) | 0 (skipped as before).
# Lumen10 2026-12-02: default all (s223 / s111 stage sets checked in game; static beams: lp1_fxtypes.trail_mode2_fixed)
TRAIL2 = os.environ.get("LP1FX_TRAIL2", "all")
# Cine14 2026-12-24: a mode-2 ribbon whose particle starts at the element's own offset p0 (d22x02's gun flame, 238 cm):
# LP1's ribbon ends at the instance point, without p0. The converter leaves p0 at draw +0x1B8, the DLL takes it off.
SWAP_UV = os.environ.get("LP1FX_SWAP", "1") != "0"   # Cine14 2026-12-24: muzzle flash petals, blood, breath (LP1 +0x114 bit 2, never carried over before)
RIBBON_TAIL = os.environ.get("LP1FX_RIBBON_TAIL", "demo")   # demo | all | 0
TYPE6 = os.environ.get("LP1FX_TYPE6", "demo")   # Cine14 2026-12-24: LP1 type 6 as LP2's chain ribbon: demo = cut-scene sets | all | 0 = off
# Cine9 2026-12-02 (d22x06 bolt colour): LP1 blend SRC_COLOR / ONE = out = src.rgb x src.rgb + dst (the element colour
# x texture, squared: (255, 210, 192) x a white bolt cell -> orange-red, white where it clips). LP2 index 2 names the
# same D3D blend, but our bolt came out pale pink-white. LP1FX_SRCCOLOR = demo (cut-scene sets) | all: such elements
# get the square baked in: colour0 / colour1 rgb squared, the texture as a <tex>_SQ copy with every DXT5 colour
# endpoint squared (texture_sq), and LP2 blend SRCCOLOR_BLEND (default 4 = ONE / ONE, LP2 BSBlendAdd: like LP1's
# SRC_COLOR / ONE it ignores alpha). lp2 = LP2 index 2 as before.
SRCCOLOR = os.environ.get("LP1FX_SRCCOLOR", "lp2")
SRCCOLOR_BLEND = int(os.environ.get("LP1FX_SRCCOLOR_BLEND", "4"))
SRCCOLOR_TEX = os.environ.get("LP1FX_SRCCOLOR_TEX", "1") == "1"   # 0 = colour squared only, the texture as is
REFRACT_WHITE = os.environ.get("LP1FX_REFRACT", "white") == "white"
REFRACT_ALPHA = float(os.environ.get("LP1FX_REFRACT_ALPHA", "0.25"))
# Map111 2026-12-02 (s111 route tour vs LP1r, work\scratch\map111\ab\mist2.jpg): s111's waterfall bodies (s11106 refraction
# trails) at 0.25 were bright white columns; LP1's are faint see-through streaks. 0.1 matches by eye at r02 / r03 / r22 /
# r24. Per stage; LP1FX_REFRACT_ALPHA (env) still overrides every stage.
REFRACT_ALPHA_STAGE = {} if os.environ.get("LP1FX_REFRACT_ALPHA") else {"s111": 0.1}
# Map111 2026-12-02: s111's waterfall-base mist (s11106's type-0 sprites) is thinner than LP1's (r03 / r22 / r24):
# their alpha x gain (LP1FX_MIST_GAIN overrides; 1 = off)
MIST_GAIN = {("s111", "s11106"): float(os.environ.get("LP1FX_MIST_GAIN", "1.7"))}
# Lumen17 2026-12-04: s104's garage lamp glows (s10400, now at the lamps): their added light at r14 was 0.78 of LP1's
# (s10400 alone hidden in both: mean +22.1 vs +28.3 levels, p90 73 vs 108; LP1 adds them before its convex level
# correct, ours after our grade): the sprites' brightness (draw +0x18; alpha changed nothing on these additive sprites)
# x gain, by measurement (LP1FX_LAMP_GAIN overrides; 1 = off)
# Look9 2026-12-23: 1.3 -> 1. The missing 1.2 was the scenery around them being 1.2 too bright (stage_mod.LP1_OWN_LM_STAGES).
BRIGHT_GAIN = {("s104", "s10400"): float(os.environ.get("LP1FX_LAMP_GAIN", "1"))}
# Lumen17 2026-12-04: s104's core00 GPU flakes (type 9) read fainter than LP1's at the same resolution and size (real LP1
# LP1t 1600x900 at s1 / s4 / s2: flake top-hat height +42 / +40 / +33 levels over the snow, ours +32 / +33 / +30). Their
# brightness (draw +0x18) x gain per stage (LP1FX_FLAKE_BRIGHT overrides; 1 = off). x1.4 gave +40 / +44 / +42 (mean 41.8
# vs LP1 38.8, ours 33.0 at x1): 1.25 (Look9 2026-12-23: still needed with LP1's own scenery light: s1 cover 1.1 % at x1, LP1 2.6-4.4). Size in LP1 mode already matches LP1 at 1600x900 (blob area p90 19-21 vs 22-35).
FLAKE_BRIGHT = {"s104": float(os.environ.get("LP1FX_FLAKE_BRIGHT", "1.25"))}
# Lumen17 2026-12-04: generator sets (ESL +0x0E != 0: the ScrList row makes a uPlanetEffectFieldGenerator, LP1
# 0x00679A70 / 0x009023A0) have their instances at (0, 0, 0); LP1 spawns one uPlanetEffectField per emitter point. For
# s10400 (the garage ceiling lamps' halo, streak sprites and the light cone under each lamp) the 13 fields read live in
# real LP1 (LP1t, unit +0x40) sit on the 13 light_LM lamp panels of uwamono6 mesh 43: panel centre x / z within 7 cm,
# y = the panels' top (-17899.3). We had them all at the world origin (nothing at the lamps). (model, mesh) per set;
# LPC_GEN_POINTS=0 = the old placement.
GENERATOR_POINTS = {("s104", "s10400"): ("uwamono6", 43)}


def generator_points(stage, model, mesh):
    """Centre x / z and top y of each lamp panel (vertex clusters 2 m apart) of an LP1 scenery mesh."""
    import stage_mod, lp1_mod
    arc1 = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    e = [e for e in arc1.entries if e.type == mtlib.lp1_type_id("rModel") and e.name.lower().endswith(B + model)]
    if not e:
        return []
    m = lp1_mod.lp1_geo.Lp1Model(e[0].data)
    me = m.meshes[mesh]
    st = me["stride"] or 32
    cl = []
    for i in m.vertices(me):
        p = struct.unpack_from("<3f", m.d, m.o_vb + st * i)
        for c in cl:
            if abs(c[0][0] - p[0]) < 200 and abs(c[0][2] - p[2]) < 200:
                c[1].append(p)
                break
        else:
            cl.append([p, [p]])
    out = []
    for _, q in cl:
        mn = [min(v[k] for v in q) for k in range(3)]
        mx = [max(v[k] for v in q) for k in range(3)]
        out.append(((mn[0] + mx[0]) / 2, mx[1], (mn[2] + mx[2]) / 2))
    return out


def trail_block(d, b, o):
    """LP2 type-1 draw block from the converted type-0 prefix + the LP1 trail fields (Flake4 2026-11-08)."""
    t = bytearray(d[:0x170]) + bytearray(TRAIL_BLOCK - 0x170)
    L.setf(t, 0x020, "ff", 1.0, 0.0)            # size: the widths below are absolute
    L.setf(t, 0x028, "ff", 0.0, 0.0)
    t[0x170] = b[o + 0xB1] if b[o + 0xB1] <= 6 else 0
    t[0x171] = max(2, b[o + 0x0D])
    t[0x172] = 1 if b[o + 0x120] else 0
    L.setf(t, 0x174, "BBBB", 1 if b[o + 0x124] else 0, 0, 4, 0)
    L.setf(t, 0x178, "I", rgba(R(b, o + 0x12C, "4B")))   # as colour0 / colour1 = LP1 colour B / A
    L.setf(t, 0x17C, "I", rgba(R(b, o + 0x128, "4B")))
    L.setf(t, 0x180, "ff", *pair(b, o + 0x130))
    L.setf(t, 0x188, "ff", *pair(b, o + 0x140))
    L.setf(t, 0x190, "ff", *pair(b, o + 0x138))
    L.setf(t, 0x198, "ff", *pair(b, o + 0x148))
    return t


QUAD_MAX_SIZE = 20.0
QUAD_MIN_LIFE = 30   # ... unless they live at least a second (s10410's slow sky sheets, fade 40 + 10 + 40, stay)
# Near fade on every converted sprite, not only where LP1 set renderFlags 0x10. Survey of s104 (2026-11-05, 168 points
# on the walkable route, game camera turning 360 degrees at each): the flashes while turning were snowflakes within a
# metre or two of the third-person camera, which orbits the player. Each was a big soft blob, drawn for one frame at
# a spot far from where it was the frame before and after. With the near fade (alpha 0 inside 2.56 m, full from
# 5.12 m) those blobs are gone: whole-frame flashes 1-5 -> 0 per 330 turning frames. The remaining region changes
# follow the camera's uneven per-frame steps. Not for the unit sets (foot snow at the player's feet, 3-4 m from the
# camera, would fade).
# Blizzard 2026-11-24: LP1's rule by default for stage sets: only elements with renderFlags 0x10 get the near fade
# (LP1 0x004D89A0: 0x10 -> draw flag 0x100 = gXfPrimDepthBlend, sPrim near fade 256 / 512 cm). s104's GPU flakes
# (type 9, renderFlags 0) and the haze puffs of the tile in front (renderFlags 2) have none in LP1: near flakes are
# drawn as LP1 draws them. The flicker Flake fixed with the blanket fade had other causes found later (the temp vertex
# buffer, Flake2; the depth offset, Flicker2): flicker_s104 checked with LP1's rule. LP1FX_NEAR_FADE_ALL=1 = the old
# blanket fade. Cut-scene sets (lp1_demo_fx.py) keep it (cv.near_fade_all, Cine2's d22x06 camera snow).
NEAR_FADE_ALL = os.environ.get("LP1FX_NEAR_FADE_ALL", "0") == "1"
TYPE9_ALPHA = 1.0
SHAPE_MAP = {0: 1, 5: 2, 6: 3, 1: 5, 3: 4, 4: 6, 2: 7, 7: 7}     # LP1 shape -> LP2 shapeKind


class Converter:
    def __init__(self, stage, out, log):
        self.stage, self.out, self.log = stage, out, log
        self.tpl = Templates()
        self.arcs = [mtlib.Arc(os.path.join(SRC1, stage + ".arc"))]
        for extra in ("core.arc",):
            p = os.path.join(SRC1, extra)
            if os.path.exists(p):
                self.arcs.append(mtlib.Arc(p))
        self.efas = {}
        self.done_files = set()
        self.report = dict(stage=stage, sets=[], skipped={}, warnings=[], files=[])
        self.resources = []      # (class, path): LP2 effect lists ask for their textures / anims cache-only (flag 0x80),
                                 # so lp1_fx.cpp loads these first (fx.txt "res" lines)

    # -- resources
    def find(self, typ, name):
        n = name.lower()
        for a in self.arcs:
            for e in a.entries:
                if e.type == typ and e.name.lower() == n:
                    return e.data
        return None

    def write(self, rel, data):
        parts = rel.split(B)
        if parts[0].lower() == "lpc":
            parts = parts[1:]
        path = os.path.join(self.out, *parts)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if os.path.exists(path):
            with open(path, "rb") as f:
                if f.read() == data:
                    return path
            bk = os.path.join(BACKUP, time.strftime("%Y%m%d-%H%M%S"), *parts)
            os.makedirs(os.path.dirname(bk), exist_ok=True)
            shutil.copy2(path, bk)
        # Flake2 2026-11-06: write a new file and replace (os.replace): game copies hard-link these files to game\LP2,
        # and writing in place went through the link into game\LP2 and every copy (--out <copy>\nativePC\lpc)
        tmp = path + ".tmp"
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
        self.report["files"].append(rel)
        return path

    def efa(self, path):
        if path not in self.efas:
            d = self.find(T_EFA, path)
            self.efas[path] = Efa(d) if d else None
            if d:
                self.write(path.replace("effect" + B, PREFIX + "effect" + B, 1) + ".ean", efa_to_ean(self.efas[path]))
                self.resources.append(("rEffectAnim", PREFIX + path))
            else:
                self.report["warnings"].append("efa not found: " + path)
        return self.efas[path]

    def strip_ring(self, path, line):
        """LP1 rEffectStrip ('EFS', 0x20060725): +0x10 nLines, +0x20 line offsets (from +0x20); a line = u32 count +
        0x20-byte points (x, y, z at +4). Returns (centre, radius, y0, y1) of the line, relative to the emitter."""
        d = self.find(mtlib.lp1_type_id("rEffectStrip"), path) if path else None
        if not d or d[:4] != b"EFS" + bytes(1):
            return None
        n = R(d, 0x10, "I")
        if line >= n:
            return None
        base = 0x20 + R(d, 0x20 + 4 * line, "I")
        cnt = R(d, base, "I")
        pts = [R(d, base + 4 + 0x20 * i + 4, "3f") for i in range(cnt)]
        if not pts:
            return None
        cx = sum(p[0] for p in pts) / len(pts); cz = sum(p[2] for p in pts) / len(pts)
        ys = [p[1] for p in pts]
        r = sum(math.hypot(p[0] - cx, p[2] - cz) for p in pts) / len(pts)
        return (cx, min(ys), cz), r, 0.0, max(ys) - min(ys)

    def texture(self, path):
        if path and getattr(self, "tex_lit", None) and path in self.tex_lit:   # Lumen10 2026-12-02: footprints
            return self.texture_print_lit(path, self.tex_lit[path])
        lp2 = PREFIX + path
        if path and path not in self.done_files:
            self.done_files.add(path)
            d = self.find(T_TEX, path)
            if d is None:
                self.report["warnings"].append("texture not found: " + path)
            else:
                data, _ = lp1_tex.convert(d, path)
                # TEX byte 7 = size shift (LP2 PC textures are stored at half their logical size; .ean frame
                # coordinates are in logical pixels: efc_tex/ls0003 = 1024 px, shift 1, frames up to 2048).
                # LP1's .efa rects are in real texels, so our effect textures use shift 0.
                data = data[:7] + bytes([0]) + data[8:]
                self.write(lp2 + ".tex", data)
                self.resources.append(("rTexture", lp2))
        return lp2 if path else ""

    def texture_print_lit(self, path, pm_path):
        """Lumen10 2026-12-02: LP1 lights its footprints (hm__10 / hm__51, lp0100_BM print cells) through the _PM map
        (tangent-space normal in RGB, depth in alpha) with the scene's lights; LP2's oriented quad is unlit, so the
        prints were a flat grey that barely showed on the snow. This bakes the relief: each print texel x
        (hemisphere(N) + sun x max(0, N.L)) / the same for a flat texel, with s104's LP1 light balance (hemisphere ~0.5,
        sun 1.0 at 38 degrees elevation; LP1's real direction turns with the print, a fixed one from the toe-left side
        here). Flat snow keeps its colour; the print's walls facing away go darker, the lit rims brighter. One mip
        (the prints are small on screen). PRINT_LIT=0 = the plain texture."""
        lp2 = PREFIX + path + "_lit"
        key = path + "|lit"
        if key in self.done_files:
            return lp2
        self.done_files.add(key)
        import lp1_texdec as TD
        d, pm = self.find(T_TEX, path), self.find(T_TEX, pm_path)
        if d is None or pm is None:
            self.report["warnings"].append("print lighting: texture not found (%s / %s)" % (path, pm_path))
            return self.texture(path) if path not in self.tex_lit else (PREFIX + path)
        w, h = struct.unpack_from("<HH", d, 12)
        o = struct.unpack_from("<I", d, 0x28)[0]
        bm = bytearray(TD.decode("DXT5", w, h, d[o:o + w * h]))
        pw, ph = struct.unpack_from("<HH", pm, 12)
        po = struct.unpack_from("<I", pm, 0x28)[0]
        el_, az = math.radians(PRINT_SUN_ELEV), math.radians(PRINT_SUN_AZ)
        Lx, Ly, Lz = math.cos(el_) * math.cos(az), math.cos(el_) * math.sin(az), math.sin(el_)
        flat = PRINT_HEMI + PRINT_SUN * Lz
        x0, x1, y0, y1 = PRINT_CELLS
        for y in range(y0, y1):
            for x in range(x0, x1):
                q = po + 4 * ((y * ph // h) * pw + x * pw // w)
                bb, gg, rr = pm[q], pm[q + 1], pm[q + 2]          # A8R8G8B8 stored B G R A
                nx, ny, nz = rr / 127.5 - 1.0, gg / 127.5 - 1.0, bb / 127.5 - 1.0
                L_ = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                nx, ny, nz = nx / L_, ny / L_, nz / L_
                sh = PRINT_HEMI * (0.5 + 0.5 * nz) + PRINT_SUN * max(0.0, nx * Lx + ny * Ly + nz * Lz)
                f = max(0.5, min(1.3, sh / flat))
                i = 4 * (y * w + x)
                for c in range(3):
                    bm[i + c] = min(255, int(bm[i + c] * f + 0.5))
        body = TD.encode_dxt5(w, h, bytes(bm))
        hdr = bytearray(b"TEX" + bytes(1)) + struct.pack("<IIIII", 0x87, 2 | (1 << 4) | (1 << 9) | (w << 17), h | (1 << 13),
                                                         lp1_tex.FMT_DXT5_COLOUR, 0x18)
        self.write(lp2 + ".tex", bytes(hdr) + body)
        self.resources.append(("rTexture", lp2))
        return lp2

    def texture_white(self, path):
        """Flake4 2026-11-08: the texture with every DXT5 block's colour set to white (alpha kept): LP1 elements drawn
        with its refraction technique (renderFlags 0x400 -> technique bit 1, LP1 0x004D89A0) sample a normal-map cell,
        whose RGB is a direction, not a colour; LP2 has no such technique for our elements, so they draw their colour x
        the cell's alpha (s111's waterfall bodies: colour 0xEAEFEE, brightness 2.0)."""
        lp2 = PREFIX + path + "_WA"
        key = path + "|WA"
        if path and key not in self.done_files:
            self.done_files.add(key)
            d = self.find(T_TEX, path)
            if d is None:
                self.report["warnings"].append("texture not found: " + path)
                return ""
            data, _ = lp1_tex.convert(d, path)
            data = bytearray(data[:7] + bytes([0]) + data[8:])
            info = lp1_tex.parse_lp2(bytes(data))
            if info["format"] not in (lp1_tex.FMT_DXT5_COLOUR, lp1_tex.FMT_DXT5_LIGHT, lp1_tex.FMT_DXT5_NORMAL):
                self.report["warnings"].append("white variant: %s is not DXT5 (format %d)" % (path, info["format"]))
                return self.texture(path)
            mips = (struct.unpack_from("<I", data, 8)[0] >> 4) & 0x1F
            offs = list(struct.unpack_from("<%dI" % mips, data, 0x14)) + [len(data)]
            for k in range(mips):
                for q in range(offs[k], offs[k + 1] - 15, 16):
                    data[q + 8:q + 16] = bytes([255, 255, 255, 255, 0, 0, 0, 0])
            self.write(lp2 + ".tex", bytes(data))
            self.resources.append(("rTexture", lp2))
        return lp2 if path else ""

    def texture_sq(self, path):
        """Cine9 2026-12-02: the texture with every DXT5 colour endpoint squared (c x c / 255 per channel; the four
        block colours are lerps of the endpoints, so close to squared too), alpha kept (see SRCCOLOR)."""
        lp2 = PREFIX + path + "_SQ"
        key = path + "|SQ"
        if path and key not in self.done_files:
            self.done_files.add(key)
            d = self.find(T_TEX, path)
            if d is None:
                self.report["warnings"].append("texture not found: " + path)
                return ""
            data, _ = lp1_tex.convert(d, path)
            data = bytearray(data[:7] + bytes([0]) + data[8:])
            info = lp1_tex.parse_lp2(bytes(data))
            if info["format"] != lp1_tex.FMT_DXT5_COLOUR:
                self.report["warnings"].append("squared variant: %s is not DXT5 (format %d)" % (path, info["format"]))
                return self.texture(path)
            def sq565(c):
                r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
                return ((r * r + 15) // 31) << 11 | ((g * g + 31) // 63) << 5 | ((b * b + 15) // 31)
            mips = (struct.unpack_from("<I", data, 8)[0] >> 4) & 0x1F
            offs = list(struct.unpack_from("<%dI" % mips, data, 0x14)) + [len(data)]
            for k in range(mips):
                for q in range(offs[k], offs[k + 1] - 15, 16):
                    c0, c1 = struct.unpack_from("<HH", data, q + 8)
                    struct.pack_into("<HH", data, q + 8, sq565(c0), sq565(c1))
            self.write(lp2 + ".tex", bytes(data))
            self.resources.append(("rTexture", lp2))
        return lp2 if path else ""

    FLARE_K = 3.0   # LP1 flare sub-sprites are screen-space (half ~ scale * rect / 2 px); as world sprites: x this
    # Tex 2026-11-08 (visual review P7: s104's warehouse lamps drawn as hard-edged blue slabs over the doorways; LP1
    # shows a small soft glow). Three things made the world-sprite flare wrong:
    #  * the anamorphic streak sub-sprites (a 256 x 8 / 256 x 16 lp8100 strip at scale 3-5.6: a line across LP1's
    #    screen) became 30-40 m wide additive billboards that the walls cut into slabs. Elongated rects are dropped.
    #  * FLARE_K 3 sized the rest for ~23 m; LP1 draws them in screen pixels (720-line reference), so a world size
    #    is only right at one distance: 1.3 cm per pixel = 10 m at LP1's 50 degree view, a lamp across a room.
    #  * no soft-particle fade, so where a big glow met a wall or the floor the cut was a hard line: 40 (LP1's own
    #    soft value range is 20-40 on the stage sprites).
    FLARE_K_TEX = 1.3
    FLARE_MAX_ASPECT = 4.0
    FLARE_SOFT = 40

    def flare(self, inst, el):
        """LP1 type 7 lens flare -> the sub-sprites that sit at the light (t < 0.2) as permanent additive world sprites
        (no screen-space ghosts, no occlusion test, no edge / distance fade)."""
        out = []
        b = el.b
        for k in range(min(b[el.o + 0x100], el.f(0x9C, "I") // 0x20)):
            q = el.extra2 + 0x20 * k
            col, seq, scale, tpos = b[q:q + 4], b[q + 4], R(b, q + 8, "f"), R(b, q + 0xC, "f")
            if (tpos > 0.2 and not FLARE_SCREEN) or scale <= 0:
                continue
            efa = self.efa(el.efa) if el.efa else None
            streak = False
            if FLARE_TEX and efa and seq < len(efa.seqs) and efa.seqs[seq]:
                rw, rh = efa.rects[efa.seqs[seq][0][0]][2:4]
                streak = bool(rh and rw / rh >= self.FLARE_MAX_ASPECT or rw and rh / rw >= self.FLARE_MAX_ASPECT)
                # Lumen11 2026-12-02: screen-space flares keep the streaks (LP1 draws them in pixels, nothing cuts them)
                if not FLARE_SCREEN and (rh and rw / rh >= self.FLARE_MAX_ASPECT or rw and rh / rw >= self.FLARE_MAX_ASPECT):
                    self.report.setdefault("flare_streaks_dropped", 0)
                    self.report["flare_streaks_dropped"] += 1
                    continue
            k = self.FLARE_K_TEX if FLARE_TEX else self.FLARE_K
            e2, _ = self.element(inst, el, force_sprite=dict(colour=col, seq=seq, size=scale * k))
            if e2:
                if FLARE_SCREEN:   # Lumen11 2026-12-02: el scale tpos fade (+0x114) edge (+0x104) occlusion (+0x118 ? +0x11C) light
                    occ = el.f(0x11C, "f") if b[el.o + 0x118] else 0.0
                    e2.lp1_flare = (scale, tpos, el.f(0x114, "f"), el.f(0x104, "f"), occ,
                                    struct.unpack_from("<3f", e2.blocks[0], 0x30), int(streak))
                out.append(e2)
        return out

    # -- one LP1 instance -> one LP2 element
    def element(self, inst, el, world_pos=True, force_sprite=None):
        el2, warn = self._element(inst, el, world_pos, force_sprite)
        if el2 is not None and pass_order(self):
            el2.lp1_layer = el.b[el.o + 3]   # Cine7 2026-11-26: LP1 draw pass (draw_order)
        if el2 is not None and fixed_sort_on(self):
            fixed_sort(el2, el)              # Cine10 2026-12-03 (see FIXED_SORT)
        return el2, warn

    SHAPE_SLICES = 6

    def shape_slices(self, inst, el, el2):
        """Cine7 2026-11-26: LP1 key curve 1 (the emitter shape over the emit ticks, Lp1Element.shape_curve) for
        cut-scene sets (curves_on). LP2's emitter shape is fixed, so the element is written as SHAPE_SLICES copies, each
        emitting one slice of the emit ticks (delay = slice start, its share of the cycles) from the box the curve has at
        the slice's middle; each slice holds its particles as much longer as it stops emitting earlier (LP1 fade
        'hold while emitting' holds until the whole element stops). Box shapes (0 / 5 / 6) only. Returns [el2] when the
        element has no shape curve."""
        keys = el.shape_curve() if curves_on(self) else None
        b, o = el.b, el.o
        if not keys or b[o + 0x28] not in (0, 5, 6) or el2 is None or not el2.blocks[0]:
            return [el2]
        loops, _ = el.f(0x84, "2H")
        emit, _ = el.f(0x88, "2H")
        wait, _ = el.f(0x8C, "2H")
        per = max(1, emit + wait)
        if not loops:
            return [el2]
        n = min(self.SHAPE_SLICES, loops)
        total = loops * per
        rate = sum(el.f(0x80, "2H"))
        out = []
        local = el.points[0] if el.points else (0.0, 0.0, 0.0)
        ry = inst["rot"][1]
        ip = inst["pos"]
        start_loop = 0
        for k in range(n):
            nl = loops * (k + 1) // n - start_loop
            t0, t1 = start_loop * per, (start_loop + nl) * per
            p = [curve_at([(kk[0], kk[1][i], 0.0) for kk in keys], (t0 + t1) / 2.0) for i in range(6)]
            c = bytearray(el2.blocks[0])
            off = rot_y((local[0] + p[0], local[1] + p[2], local[2] + p[4]), ry)
            L.setf(c, 0x030, "3f", ip[0] + off[0], ip[1] + off[1], ip[2] + off[2])
            L.setf(c, 0x090, "6f", abs(p[1]), 0.0, abs(p[3]), 0.0, abs(p[5]), 0.0)
            dl, dr = struct.unpack_from("<HH", c, 0x074)
            L.setf(c, 0x074, "HH", dl + t0, dr)
            L.setf(c, 0x0AC, "HH", nl, 0)
            L.setf(c, 0x008, "H", min(65000, max(1, rate * max(1, emit) * nl * 3 // 2)))
            blocks = [bytes(c)] + list(el2.blocks[1:])
            env = el2.blocks[2]
            if env and len(env) >= 8 and total - t1 > 0:
                e = bytearray(env)
                h, hr = struct.unpack_from("<HH", e, 4)
                L.setf(e, 0x004, "HH", min(65535, h + total - t1), hr)
                blocks[2] = bytes(e)
            e3 = L.Element(list(el2.kinds), blocks)
            for a in ("lp1_gpu", "lp1_layer", "lp1_cone"):
                if hasattr(el2, a):
                    setattr(e3, a, getattr(el2, a))
            out.append(e3)
            start_loop += nl
        return out

    def _element(self, inst, el, world_pos=True, force_sprite=None):
        t = el.type
        if os.environ.get("LP1FX_SKIP_TYPES") and str(t) in os.environ["LP1FX_SKIP_TYPES"].split(","):
            return None, "type %d skipped (LP1FX_SKIP_TYPES, test)" % t
        # GreenEye2 2026-11-29 (opt-in per converter, lp1_ak10_fx.py sets both): LP1 type 6 = a type-1 ribbon whose
        # points are a straight generated path (init 0x004DE910 -> 0x004E3FF0 / 0x004E4170: length +0x150 +- +0x154
        # cm in +0x0D segments, path 0x004E4340), drawn by the type-1 drawers (uEffectEdit::vfunc_09 cases 1 / 6:
        # 0x004F2A70 / 0x004F2DB0); trail build mode 2 (0x004E3920) is not decoded either. With type6_sprites /
        # trail_mode2_sprites they go the type-1 sprite way (head width as the size, random roll); a type-6 sprite
        # is stretched to its path length (aspect) so it reads as LP1's ray / streak through the emit point.
        trail_sprite = (t == 6 and getattr(self, "type6_sprites", False)) or \
            (t == 1 and getattr(self, "trail_mode2_sprites", False) and el.b[el.o + 0xB1] == 2)
        ray = t == 6 and trail_sprite
        if ray and getattr(self, "type6_skip_ribbon_cells", False) and any("lp2000" in x for x in el.textures):
            # Break4 2026-12-10: lp2000's cells are ribbon cross-sections (256 x 256, sampled along LP1's strand); as a
            # camera-facing square sprite cell 0 is a purple spiky disc (ak0020 on s104's roof Akrid, parity s104-WC02)
            return None, "type 6 ribbon on lp2000's strand cells (as a sprite: a disc)"
        if trail_sprite:
            t = 1
        if t == 14 and GLARE_CONE_SKIP and not force_sprite and 0.0 < el.f(0x170, "f") < math.pi:
            # Lumen10 2026-12-02: LP1 type 14 = type 2 + a 0x10 glare block at +0x170 (view cone, distance, occlusion):
            # alpha x (1 - 2 acos(view . quad axis) / cone), nothing past it. s223's 44 lamp quads (s22301 / s22304)
            # have cone 1.71 rad: seen from the corridors (90 degrees off their axis) LP1 draws nothing, ours drew them
            # as always-on sprites = the big white glows over v06 / v07 (real LP1: a thin lamp line). LP2's sprites
            # have no such fade, so they are left out (LP1FX_GLARE_CONE=0 = drawn as before).
            return None, "type 14 glare quad with LP1's view-cone fade (%.0f degrees): not drawn" % math.degrees(el.f(0x170, "f"))
        if t == 13 and TYPE13_TRAIL and not force_sprite:   # Lumen10 2026-12-02: LP1 type 13 = type 1 + a 0x20 glare block (init / tick are
            t = 1                      # type 1's, Puff2): its trail as type 1 (the glare-pass halo: lp1_demo_fx GLARE_HALO)
        trails_lp2 = TRAILS_LP2 and not trail_sprite
        chain6 = t == 6 and trails_lp2 and not force_sprite and (TYPE6 == "all" or (TYPE6 == "demo" and getattr(self, "demo_sets", False)))
        if chain6:   # Cine14 2026-12-24: hanging ribbons (PT.type6_chain)
            t = 1
        if t not in (0, 9, 1, 2, 12, 14) + PT.TYPES and not force_sprite:   # Puff 2026-11-24: + PT.TYPES
            return None, "type %d" % t
        if t != 1 and not force_sprite and el.f(0x78, "I") & 0x400 and PT.REFRACT_SPRITES_SKIP:   # Puff 2026-11-24
            return None, "type %d with LP1's refraction technique (renderFlags 0x400): heat distortion, not drawn" % t
        if t == 1 and trails_lp2 and not force_sprite and el.f(0x78, "I") & 0x400 and not REFRACT_WHITE:   # Flake4 2026-11-08
            # LP1 renderFlags 0x400 = technique bit 1 with a normal-map cell (lp2000 row 2); drawn as colour it is a
            # rainbow ribbon. REFRACT_WHITE draws it as colour x the cell's alpha instead (texture_white)
            return None, "type 1 trail with LP1's refraction technique (renderFlags 0x400)"
        modes = ((0, 1) if PT.TRAIL1 else (0,)) + \
            ((2,) if TRAIL2 == "all" or (TRAIL2 == "demo" and getattr(self, "demo_sets", False)) else ())   # Cine9 2026-12-02 (Lumen10: default all)
        if t == 1 and trails_lp2 and not force_sprite and el.b[el.o + 0xB1] not in modes:   # Flake4 2026-11-08 (Puff 2026-11-24: mode 1)
            # LP1 build modes 1 (a fixed polyline from the element's points, 0x004E3730) and 2 (0x004E3920) differ from
            # LP2's modes of the same number (LP2 mode 1 reads a 0x6C-byte parameter block at draw +0x1B0 and crashed
            # in 0x005CD6E0 with our empty one); only mode 0 (the same code in both games) is ported
            return None, "type 1 trail build mode %d (not ported)" % el.b[el.o + 0xB1]
        if t == 1 and trails_lp2 and not force_sprite:   # Flake4 2026-11-08: LP2's own trail type (see trail_block)
            pass
        elif t == 1 and trail_sprite:   # GreenEye2 2026-11-29 (see above)
            pass
        elif t == 1 and el.b[el.o + 0xAD] + 1 == D3D_ONE:
            # additive trails (s111's flying insects, glow streaks) drawn as sprites came out as blue-white blobs
            # (their .efa frames are ribbon strips); skipped until LP2's trail type is decoded
            return None, "type 1 additive trail"
        elif t == 1 and not TRAILS_AS_SPRITES:   # Flake2 2026-11-06 (Flake4 2026-11-08: elif)
            # alpha-blended trails too: s111's s11106 elements 32-37 (and s11104's) sample lp2000's ribbon cells
            # (pattern 4/5 = a strip texture that looks like a rainbow normal map as a square) and showed up in the
            # hive as cyan / rainbow-edged puffs (Chris, 2026-11-06 19:18). Same cause as the additive ones above.
            return None, "type 1 trail (alpha)"
        tpl = self.tpl
        c = bytearray(tpl.common)
        d = bytearray(tpl.draw0)
        env = bytearray(tpl.env)
        b = el.b
        o = el.o
        # ---- common (emitter)
        # pool: LP2 cuts maxParticles to 5/16 or 9/16 at lower quality settings unless flags1E0 bit 2 is set, and a
        # full pool recycles live particles (snow flakes vanishing mid-air = flicker); LP1's pool + 50 % headroom
        L.setf(c, 0x008, "H", min(65000, max(1, el.f(0x0E, "H") * 3 // 2)))
        L.setf(c, 0x1E0, "I", struct.unpack_from("<I", c, 0x1E0)[0] | 0x4)
        L.setf(c, 0x010, "8i", *([el.f(0x08, "i")] + [-1] * 7))
        shape = b[o + 0x28]
        p = list(el.f(0x10, "6f"))
        centre = (p[0], p[2], p[4]) if shape in (0, 5, 6) else (0.0, 0.0, 0.0)
        local = el.points[0] if el.points else (0.0, 0.0, 0.0)
        ry = inst["rot"][1]
        off = rot_y((local[0] + centre[0], local[1] + centre[1], local[2] + centre[2]), ry)
        ip = inst["pos"]
        L.setf(c, 0x030, "3f", ip[0] + off[0], ip[1] + off[1], ip[2] + off[2])
        L.setf(c, 0x040, "4f", *quat_y(ry))
        if getattr(self, "element_joints", False) and inst.get("joint", -1) >= 0:   # Puff 2026-11-24
            # LP1 puts each instance on its own joint of the owner (ESL instance +0x0C); LP2's element common +0x3C is
            # the same thing (element instance +0x3C -> uEffect::parentJointMatrix 0x005B8CD0 on the unit's mpParent).
            # Without it a set's instances all sat on the record's one mParentNo (d22x01_14_a: joints 43 / 45 / 47 / 49)
            L.setf(c, 0x03C, "i", inst["joint"] & 0xFF)
        attach = struct.unpack_from("<I", c, 0x70)[0]
        attach = (attach & ~0xF0) | ((2 if world_pos else 0) << 4)   # posMode 2 = scenery (unit at origin), 0 = follow unit
        L.setf(c, 0x070, "I", attach)
        dl, dr = inst["delay"]
        L.setf(c, 0x074, "HH", max(0, dl), dr)
        if shape in (0, 5, 6):
            sk, s = SHAPE_MAP[shape], (abs(p[1]), 0.0, abs(p[3]), 0.0, abs(p[5]), 0.0)
            if not any(s):
                sk = 0
        elif shape in SHAPE_MAP:
            sk = SHAPE_MAP[shape]
            s = (p[0] - abs(p[1]), 2 * abs(p[1]), p[2] - abs(p[3]), 2 * abs(p[3]), p[4] - abs(p[5]), 2 * abs(p[5]))
        else:
            sk, s = 0, (0.0,) * 6
        L.setf(c, 0x090, "6f", *s)
        L.setf(c, 0x0C8, "B", sk)
        L.setf(c, 0x0C9, "B", b[o + 0x2A] if b[o + 0x2A] in (0, 1, 2) else 0)
        L.setf(c, 0x130, "I", el.f(0x2C, "H"))
        L.setf(c, 0x0A8, "HH", *el.f(0x80, "2H"))
        L.setf(c, 0x0AC, "HH", *el.f(0x84, "2H"))
        L.setf(c, 0x0B0, "HH", *el.f(0x88, "2H"))
        L.setf(c, 0x0B4, "HH", *el.f(0x8C, "2H"))
        L.setf(c, 0x0B8, "ff", el.f(0x90, "f"), el.f(0x94, "f"))
        L.setf(c, 0x0C0, "ff", 1.0, 0.0)
        # ---- draw (type 0 billboard)
        d[0x12] = (d[0x12] & 0xF0) | blend_index(b[o + 0xAC], b[o + 0xAD], b[o + 0xAE])
        # flags04: 0x4 = near-camera "Depth Blend" fade (LP1 renderFlags 0x10: alpha ramps in from 2.56 to 5.12 m,
        # LP2's sPrimitive defaults are the same 256 / 512); 0x2000 = skip LP2's tone map (the template's haze has
        # it; LP1 sprites go through LP1's tone map like everything else, so it is cleared)
        f04 = struct.unpack_from("<I", d, 0x04)[0] & ~0x2004
        if ((NEAR_FADE_ALL or getattr(self, "near_fade_all", False)) and not getattr(self, "unit_sets", False)) or el.f(0x78, "I") & 0x10:
            f04 |= 0x4
        L.setf(d, 0x004, "I", f04)
        L.setf(d, 0x00C, "i", el.f(0x74, "h"))
        L.setf(d, 0x018, "ff", *pair(b, o + 0xB8))                 # brightness
        L.setf(d, 0x038, "I", SOFT_PARTICLES and b[o + 0xAF])      # soft-particle byte (LP2 0x38 / 0x39 "Volume Blend")
        if t == 9 and SOFT_PARTICLES and FLAKE_SOFT > 0 and not b[o + 0xAF]:
            L.setf(d, 0x038, "I", FLAKE_SOFT)                       # Flake 2026-11-25 (see FLAKE_SOFT)
        mask = b[o + 0xA8]
        L.setf(d, 0x040, "H", (0x10 if mask & 0x10 else 0) | (0xF if mask & 0xF else 0))
        cb, ca = list(el.f(0xA4, "4B")), list(el.f(0xA0, "4B"))
        ck_on = COLOUR_KEYS == "all" or (COLOUR_KEYS == "demo" and getattr(self, "demo_sets", False))
        ck = el.colour_keys() if ck_on else None
        if ck:   # End9 2026-12-10 (see colour_keys / COLOUR_KEYS)
            cb, ca = colour_key_mean(ck)
        if t == 9:
            cb[3], ca[3] = int(cb[3] * TYPE9_ALPHA), int(ca[3] * TYPE9_ALPHA)
        L.setf(d, 0x048, "I", rgba(cb))                            # colour0 = LP1 colour B
        L.setf(d, 0x04C, "I", rgba(ca))                            # colour1 = LP1 colour A
        if t in (0, 9, 12):
            seq, seqr = b[o + 0x110], b[o + 0x111]
            st, str_ = b[o + 0x112], b[o + 0x113]
            sf, rm = b[o + 0x114], b[o + 0x115]
        else:                                                       # 1 / 2 / 14 share the 0x110.. anim fields
            seq, seqr, st, str_, sf, rm = b[o + 0x110], b[o + 0x111], b[o + 0x112], b[o + 0x113], b[o + 0x114], b[o + 0x115]
        if t in (0, 12):                                            # 12 = glow sprite (type 0 + view-cone / distance fades: GLARE_FADE)
            size, sizev = pair(b, o + 0x120), pair(b, o + 0x128)
            aspect, aspectv = pair(b, o + 0x130), pair(b, o + 0x138)
            roll, rollv = ang_pair(b, o + 0x118), ang_pair(b, o + 0x11C)
        elif t == 9:
            # LP1 GPU point sprite (XfPrimGPU): its geometry shader scales the cell by a CPU constant we don't have;
            # 1:1 gave sub-centimetre flakes that LP2 draws as flickering sub-pixel dots. TYPE9_SCALE is set by eye
            # against LP1's s104 frames (flakes 2-4 px at 5-10 m).
            size, sizev = pair(b, o + 0x130), pair(b, o + 0x138)
            size, sizev = (size[0] * TYPE9_SCALE, size[1] * TYPE9_SCALE), (sizev[0] * TYPE9_SCALE, sizev[1] * TYPE9_SCALE)
            aspect, aspectv, roll, rollv = (1.0, 0.0), (0.0, 0.0), (0.0, 0.0), (0.0, 0.0)
        elif t == 1:                                                # trail: head width as a sprite (no ribbon)
            size, sizev = pair(b, o + 0x130), pair(b, o + 0x140)
            aspect, aspectv, roll, rollv = (1.0, 0.0), (0.0, 0.0), (0.0, TWO_PI), (0.0, 0.0)
        else:                                                       # 2 / 14 quads: half sizes in cm -> sprite size
            size, sizev = pair(b, o + 0x128), pair(b, o + 0x138)
            aspect, aspectv, roll, rollv = (1.0, 0.0), (0.0, 0.0), (0.0, 0.0), (0.0, 0.0)
        efa = self.efa(el.efa) if el.efa else None
        anim = 0
        frame_speed = 1.0
        if sf & 0x80:
            anim |= 1
            anim |= 8 if (efa and efa.oneshot(seq)) else 2
        if sf & 0x01: anim |= 4
        if sf & 0x02 and SWAP_UV: anim |= 0x1000   # Cine14 2026-12-24: both games: primitive flag 0x8000 = the picture turned 90 degrees
        if sf & 0x04: anim |= 0x100
        if sf & 0x08: anim |= 0x200
        if rm & 0x04: anim |= 0x400
        if rm & 0x08: anim |= 0x800
        if t in (1, 2, 14) and efa and efa.rects and size[0] > 0:
            # LP1 sizes for these are cm, LP2 sprite size scales the frame: halfH = size * h / 2
            rect = efa.rects[efa.seqs[seq][0][0] if seq < len(efa.seqs) and efa.seqs[seq] else 0]
            h = rect[3] or 1
            k = 2.0 / h
            if ray:   # GreenEye2: halfW = size * aspect * w / 2 = half the path length (LP1 +0x150 base +- +0x154)
                ln = el.f(0x150, "f") + 0.5 * abs(el.f(0x154, "f"))
                if ln > 0.0 and rect[2]:
                    aspect = (min(15.9, (ln / 2.0) / size[0] * h / rect[2]), 0.0)
            size, sizev = (size[0] * k, size[1] * k), (sizev[0] * k, sizev[1] * k)
            qa_on = QUAD_ASPECT == "all" or (QUAD_ASPECT == "demo" and getattr(self, "demo_sets", False))
            if qa_on and not ray and quad_ok(el) and rect[2] and size[0] > 0:   # End9 2026-12-10 (see QUAD_ASPECT)
                w = el.f(0x120, "f")
                if w > 0.0:
                    aspect = (max(0.05, min(15.9, w * h / (el.f(0x128, "f") * rect[2]))), 0.0)
                if b[o + 0x14C] == 4:   # facing the camera: LP1's first angle pair (+0x140) is the roll (d22x00 bars -90)
                    roll = ang_pair(b, o + 0x140)
        if force_sprite:                                            # flare sub-sprite at the light
            size, sizev = (force_sprite["size"], 0.0), (0.0, 0.0)
            seq, seqr, anim = force_sprite["seq"], 0, 0
            aspect, aspectv, roll, rollv = (1.0, 0.0), (0.0, 0.0), (0.0, 0.0), (0.0, 0.0)
            L.setf(d, 0x048, "I", rgba(force_sprite["colour"])); L.setf(d, 0x04C, "I", rgba(force_sprite["colour"]))
            L.setf(d, 0x040, "H", 0)
            L.setf(c, 0x008, "H", 1); L.setf(c, 0x0A8, "HH", 1, 0); L.setf(c, 0x0AC, "HH", 0, 0)
            if FLARE_TEX:                                           # soft edge where the glow meets geometry (Tex)
                L.setf(d, 0x038, "I", self.FLARE_SOFT if SOFT_PARTICLES else 0)
        L.setf(d, 0x020, "ff", *size)
        L.setf(d, 0x028, "ff", *sizev)
        L.setf(d, 0x03C, "f", 1.0)
        L.setf(d, 0x050, "H", anim)
        L.setf(d, 0x052, "BB", seq, seqr)
        if efa:
            u = efa.uniform_ticks(seq) or 1
            L.setf(d, 0x054, "HH", efa.expanded_index(seq, st), str_ * u)
        else:
            L.setf(d, 0x054, "HH", st, str_)
        L.setf(d, 0x058, "f", frame_speed)
        L.setf(d, 0x05C, "f", 0.0)
        refract = t == 1 and el.f(0x78, "I") & 0x400   # Flake4 2026-11-08: see texture_white
        sqc = (SRCCOLOR == "all" or (SRCCOLOR == "demo" and getattr(self, "demo_sets", False)) or
               getattr(self, "srccolor_sq", False)) and not refract and \
            b[o + 0xAC] + 1 == D3D_SRCCOLOR and b[o + 0xAD] + 1 == D3D_ONE and b[o + 0xAE] + 1 != 3 and t not in PT.TYPES   # Cine9 2026-12-02
        L.setf(d, 0x070, "s64", (self.texture_white if refract else self.texture_sq if sqc and SRCCOLOR_TEX else self.texture)(el.textures[0]) if el.textures and t not in PT.TYPES else "")   # Puff 2026-11-24: not for 5 / 15
        if sqc:   # Cine9 2026-12-02: LP1 SRC_COLOR / ONE with the square baked in (see SRCCOLOR)
            d[0x12] = (d[0x12] & 0xF0) | SRCCOLOR_BLEND
            for q in (0x048, 0x04C):
                col = struct.unpack_from("<I", d, q)[0]
                sq = [((col >> s) & 255) ** 2 // 255 for s in (0, 8, 16)]
                L.setf(d, q, "I", sq[0] | sq[1] << 8 | sq[2] << 16 | (col & 0xFF000000))
        if refract:   # a see-through shimmer in LP1, not an opaque sheet: alpha and brightness scaled (by eye vs LP1)
            for q in (0x048, 0x04C):
                col = struct.unpack_from("<I", d, q)[0]
                L.setf(d, q, "I", (col & 0xFFFFFF) | int((col >> 24) * REFRACT_ALPHA_STAGE.get(self.stage, REFRACT_ALPHA)) << 24)
            L.setf(d, 0x018, "ff", 1.0, 0.0)
        L.setf(d, 0x0B0, "s64", "")
        L.setf(d, 0x0F0, "s64", "")
        L.setf(d, 0x130, "s64", (PREFIX + el.efa) if el.efa and efa else "")
        L.setf(d, 0x170, "ff", *roll)
        L.setf(d, 0x178, "ff", *rollv)
        L.setf(d, 0x180, "ff", min(aspect[0], 15.9), aspect[1])
        L.setf(d, 0x188, "ff", *aspectv)
        L.setf(d, 0x190, "f", 1.0)
        L.setf(d, 0x194, "I", 0)
        if t in (0, 12) and not force_sprite and (SIZE_CURVE == "all" or (SIZE_CURVE == "demo" and getattr(self, "demo_sets", False))):
            sc6 = el.size_curve_lp2(el.f(0x128, "f"))
            if sc6:   # Room1 2026-12-24 (see SIZE_CURVE)
                while len(d) % 16:
                    d.append(0)
                L.setf(d, 0x034, "I", len(d))
                d += sc6[0]
                if not sc6[1]:
                    L.setf(d, 0x028, "ff", 0.0, 0.0)
        # ---- envelope
        ek = 0
        if el.fade is not None:
            ek = {1: 1, 2: 2, 3: 1, 4: 2}.get(el.fk, 0)
            env = bytearray(b[el.fade:el.fade + 0xC]) + struct.pack("<HH", 0, 1 if b[el.fade + 0xC] else 0)
        # ---- motion
        mk = el.mk
        mo = el.motion
        warn = None
        m7 = PT.motion7(self, el, tpl.motion1) if mk in (7, 10) and mo is not None else None   # Puff 2026-11-24
        if m7 is not None:   # LP1 motion kinds 7 / 10: along a path from the emitter (see lp1_fxtypes.motion7)
            m, lk, warn = m7
            if inst.get("axis") == 6 and not world_pos:   # owner direction: attach posMode PT.M7_POSMODE (motion7)
                L.setf(c, 0x070, "I", (struct.unpack_from("<I", c, 0x70)[0] & ~0xF0) | PT.M7_POSMODE << 4)
        elif mo is None or mk == 0 or mk > 4:
            if mk in (5, 8):
                ring = self.strip_ring(E.cstr(b[mo + 0x30:mo + 0x70]), b[mo + 0x70])
                if ring:
                    # LP1 moves these particles along an rEffectStrip line (s111: rings round the hive core at
                    # 2 cm/tick). LP2 can't follow an LP1 strip, so they are spread over the same ring and stay.
                    (cx, cy, cz), r, y0, y1 = ring
                    ip = inst["pos"]
                    L.setf(c, 0x030, "3f", ip[0] + cx, ip[1] + cy, ip[2] + cz)
                    L.setf(c, 0x090, "6f", r, 0.0, y0, y1 - y0, r, 0.0)
                    L.setf(c, 0x0C8, "B", 5)
                    L.setf(c, 0x130, "I", 0)
                    warn = "motion kind %d (strip path) -> particles spread on the ring" % mk
                else:
                    warn = "motion kind %d -> static" % mk
            elif mk > 4:
                warn = "motion kind %d -> static" % mk
            m = bytearray(0x10)
            ax, order = (b[mo + 0xC], b[mo + 0xD]) if mo is not None and mk <= 4 else (2, 0)
            L.setf(m, 0, "I", 4)
            L.setf(m, 4, "I", (ax & 0xF) << 8 | (order & 0xF) << 12)
            lk = 0
        else:
            m = bytearray(tpl.motion1)
            lk = 1 if mk in (1, 2) else 2
            ax, order = b[mo + 0xC], b[mo + 0xD]
            wind_mode = b[o + 0xB2]
            wk = pair(b, mo + 0x28) if wind_mode in (1, 2) else (0.0, 0.0)
            if wind_mode == 2:
                wk = (wk[0] * 1.0, wk[1])               # steer-to-wind approximated as drift (LP2 has only drift)
            flags2 = (1 if wind_mode in (1, 2) else 0) | (ax & 0xF) << 8 | (order & 0xF) << 12
            L.setf(m, 0x04, "I", flags2)
            # template flags 0x80000010: bits 0-1 = collision; LP1 motion kinds 1 / 3 don't collide, 2 / 4 bounce
            L.setf(m, 0x00, "I", (struct.unpack_from("<I", m, 0)[0] & ~0x13) | (1 if mk in (2, 4) else 0))
            L.setf(m, 0x08, "ff", *wk)
            L.setf(m, 0x10, "6f", *ang_pair(b, mo + 0), *ang_pair(b, mo + 4), *ang_pair(b, mo + 8))
            L.setf(m, 0x28, "ff", *pair(b, mo + 0x10))
            L.setf(m, 0x30, "ff", *pair(b, mo + 0x20))
            L.setf(m, 0x38, "HH", 0, 0)
            if lk == 1:
                L.setf(m, 0x40, "ff", *pair(b, mo + 0x18))      # accel along dir
            else:
                L.setf(m, 0x40, "ff", *pair(b, mo + 0x18))      # damping per tick
            L.setf(m, 0x48, "HH", 0, 0)
            sc = el.curve(13) if lk == 1 and curves_on(self) else None
            if sc:
                # Cine6 2026-11-26 (d22x01 f716's smoke haze, building_smk2 / 15_s): with a speed curve LP1 sets the
                # velocity to dir x curve(age) every tick (0x004EA980) and only then adds the acceleration (+0x18 along
                # dir, -gravity +0x20 on y): the push is constant and turns the velocity toward it instead of speeding
                # it up. LP2's gravity accumulated: the haze rose 33 m in 80 ticks (LP1 7.5 m). LP2 has no curve: LP1's
                # rule is run here for one particle over its life (fade in + hold + out); if it mostly rises (smoke),
                # base axis +Y with its mean rise per tick as the speed and no LP2 gravity; else (d22x00_17_a's
                # 100 cm/tick landing burst) the axis stays, speed + accel = the line fitted to the along-axis motion,
                # the rise as LP2 gravity over the life. LP1FX_SPEED_CURVE=0 = the old rule.
                life = 60
                if el.fade is not None and el.fk in (1, 2, 3, 4):
                    fi, _, ho, _, fo, _ = struct.unpack_from("<6H", b, el.fade)
                    life = max(8, fi + ho + fo)
                grav = R(b, mo + 0x20, "f")
                along, up = curve_path(sc, life, R(b, mo + 0x18, "f"), -grav)
                rng = sum(abs(k[2]) for k in sc) / len(sc)
                if grav < 0.0 and sum(up) > sum(along):
                    s0, acc = sum(up) / life, 0.0
                    L.setf(m, 0x04, "I", (struct.unpack_from("<I", m, 4)[0] & ~0xF00) | 2 << 8)
                    L.setf(m, 0x30, "ff", 0.0, 0.0)
                else:
                    s0, acc = line_fit(along)
                    L.setf(m, 0x30, "ff", -2.0 * sum(up) / float(life * life), 0.0)
                L.setf(m, 0x28, "ff", max(0.0, s0 - rng), 2.0 * rng)
                L.setf(m, 0x40, "ff", acc, 0.0)
                warn = "LP1 speed curve -> %.2f %+.3f/tick" % (s0, acc)
        if t in PT.TYPES and not force_sprite:   # Puff 2026-11-24: models (LP2 kind 5) and point lights (kind 10)
            return PT.finish(self, inst, el, c, d, env, m, ek, lk, warn)
        if force_sprite:
            ek = 1
            env = bytearray(struct.pack("<HHHHHHHH", 0, 0, 65535, 0, 0, 0, 0, 0))
            warn = "type 7 flare: the sprites at the light only"
        elif t not in (0, 9, 12):
            warn = (warn + "; " if warn else "") + "type %d drawn as sprites" % t
        if t == 1 and trails_lp2 and not force_sprite:   # Flake4 2026-11-08
            d = trail_block(d, b, o)
            if chain6:
                d = PT.type6_chain(el, d)
            elif b[o + 0xB1] == 1:   # Puff 2026-11-24: build mode 1 (fixed polyline) -> LP2 history mode 1
                d, c, why = PT.trail_mode1(self, inst, el, d, c)
                if d is None:
                    return None, why
            elif b[o + 0xB1] == 2:   # Lumen10 2026-12-02: a static lamp beam (see PT.trail_mode2_fixed)
                r2 = PT.trail_mode2_fixed(self, inst, el, d, c, bytes(m) if m else None)
                if r2 is not None:
                    d, c, why = r2
                    if d is None:
                        return None, why
                elif el.points and (RIBBON_TAIL == "all" or (RIBBON_TAIL == "demo" and getattr(self, "demo_sets", False))):
                    d = bytearray(d)
                    if max(abs(v) for v in el.points[0]) >= 1.0:   # DLL RibbonInitDetour takes it off the tail again
                        L.setf(d, 0x1B8, "H3h", 0x4C50, *(max(-32767, min(32767, int(round(v)))) for v in el.points[0]))
            warn = "; ".join(w for w in (warn or "").split("; ") if w and "drawn as sprites" not in w) or None
            el2 = L.Element([2, 1, ek, lk], [bytes(c), bytes(d), bytes(env) if ek else None, bytes(m)])
            return el2, warn
        # Cine9 2026-11-29: cv.keep_strobes (lp1_demo_fx: d22x06's lightning sets, hundreds of metres away) keeps them
        if t in (2, 14) and not force_sprite and size[0] >= QUAD_MAX_SIZE and not getattr(self, "keep_strobes", False):   # Flake2 2026-11-06
            fi, _, ho, _, fo, _ = struct.unpack_from("<6H", env, 0) if ek else (0, 0, 0, 0, 0, 0)
            if fi + ho + fo < QUAD_MIN_LIFE:
                return None, "type %d quad of size %.1f living %d ticks: a screen-filling strobe as a sprite (skipped)" % (t, size[0], fi + ho + fo)
        el2 = L.Element([2, 0, ek, lk], [bytes(c), bytes(d), bytes(env) if ek else None, bytes(m)])
        if t == 12 and GLARE_FADE and not force_sprite:   # Hive6 2026-12-22 (see GLARE_FADE)
            cone, fade, axis = el.f(0x140, "f"), el.f(0x144, "f"), lp1_axis(b, o + 0x150)
            if (cone > 0.0 or fade > 0.0) and (axis or cone <= 0.0):
                el2.lp1_cone = (cone, fade) + (axis or (0.0, 0.0, 1.0))
        el2.lp1_gpu = t == 9 and not force_sprite   # Blizzard 2026-11-24: fx.txt "gpu" (LP1's clip-space flake size, lp1_fx.cpp)
        return el2, warn


# ------------------------------------------------------------------ sets, clusters, list file
CORE_TILES = [  # LP1 0x00905050: (dx in s, dz in s, groupNo); y = 200 (+/- (s+v) for tiles 5/6)
    (0, 1, 0), (0, 3, 1), (0, -1, 3), (2, 1, 1), (-2, 1, 1), (0, 1, 4), (0, 1, 5),
    (2, 3, 2), (-2, 3, 2), (2, -1, 3), (-2, -1, 3)]


def scrlist_sets(stage):
    import xfs8
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    for e in a.entries:
        if e.type == T_RSL:
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") in (3, 4) and r.get("mListName"):
                    yield r


def clusters(points, radius, maxn=31):
    """Greedy clustering of instance positions (for per-group distance culling); <= maxn groups."""
    cs = []
    for p in points:
        for c in cs:
            if math.dist(p, c[0]) < radius:
                c[1].append(p); break
        else:
            cs.append([p, [p]])
    while len(cs) > maxn:
        radius *= 1.5
        pts = [p for c in cs for p in c[1]]
        cs = []
        for p in pts:
            for c in cs:
                if math.dist(p, c[0]) < radius:
                    c[1].append(p); break
            else:
                cs.append([p, [p]])
    return [(tuple(sum(q[k] for q in c[1]) / len(c[1]) for k in range(3)), max(math.dist(c[0], q) for q in c[1])) for c in cs]


# Draw order. LP2 sorts effect sprites by one key per element (uEffect type-0 updater 0x005F7840 -> 0x005F7090, record
# dword 2 bits 12-26; door "fx probe" logs them): unless draw flags04 bit 0 (per particle) or bit 1 (fixed key) is set,
# the key is the view depth of the element's emitter in cm, clamped to 0 .. 32765 (0 behind the camera). flags04 bit 31
# adds draw +0x14 cm to it (positive = farther = drawn first; LP2's own effects use -200 .. -5000 to come forward).
# LP1's weather tiles follow the camera's yaw, so their haze and flakes had equal keys (all tiles behind the camera: 0)
# and drew in a different order from frame to frame. Distinct keys alone did not end the flashes (s104, Flake
# 2026-11-04: 263-304 flashes per 1,200 frames); drawing every haze sprite before every flake did (0). So a core set's
# elements are drawn in tiers by sprite size, biggest first (s104: haze 2.55, flakes 0.24, flakes 0.14), then in
# instance order. CORE_TIER exceeds a weather set's depth spread (tiles reach ~1,200 cm around the eye) so the tiers
# never mix; the base keeps tiles behind the camera above the 0 clamp. The biggest tier (the haze) goes to CORE_TOP,
# before every other sprite of the frame: with another set's sprites sorted before it (s10405, 130 m away and not even
# in view) the haze vanished and came back for single frames (upper-right haze level 140 -> 75, 18-26 flashes per
# 200 frames; with the haze first: 140, 0). Measured with a fixed free camera, door fx stats / fx probe.
# The same holds between sets: s10411's blowing-snow clouds (size 1.2 / 2.95) sorted among the core flakes flickered
# at the cliff edge (16-29 one-frame flashes per 300 frames in the top-left regions at the s104 start, 2026-11-05);
# with the clouds +20000 (drawn before all small sprites): 0-1. So in scenery sets, sprites of size >= BIG_SIZE get
# SCENERY_BIG on top of their index step; they still sort by depth among themselves and behind the core haze.
SORT_STEP = 16.0
SORT_BASE_CORE = 2000.0
CORE_TIER = 4000.0
CORE_TOP = 28000.0
BIG_SIZE = 1.0
SCENERY_BIG = 20000.0
# Scenery sets now use fixed keys instead (flags04 bit 1, key = u16 at draw +0x10; LP2's own effects use this too,
# 32761-32766 for backdrops, 0 for overlays). Placed sets sorted by depth still flickered against the core weather where
# they overlap ("when the two effects meld together, the background gets messed up", Chris 2026-11-05: core00 +
# s10411 20-90 region flashes per 300 frames, each alone 0; the two units are drawn from different render contexts
# every frame). With s10411 on a fixed key band below every core key: 0 in six runs; above the core: worse. So every
# scenery set gets its own band of fixed keys below the core weather's (core keys stay >= ~800: base 2000 minus a tile
# behind the camera): band = SCENERY_KEY_BASE + SCENERY_KEY_SLOT x (scenery set number in the ScrList); inside a set
# the biggest sprites first, then LP1's order.
SCENERY_KEY_BASE = 100
SCENERY_KEY_SLOT = 48
# Sets of only giant sprites (size >= BACKDROP_SIZE: s10410's sky-high cloud sheets, size 234, 400+ m away) are backdrops:
# their band goes above everything (like LP2's own backdrop effects at 32761-32766), so they never cover nearer sprites.
BACKDROP_KEY_BASE = 32000 - 48 * 12
BACKDROP_SIZE = 50.0


def backdrop(els):
    return bool(els) and all(el.blocks[1] and len(el.blocks[1]) >= 0x24 and struct.unpack_from("<f", el.blocks[1], 0x20)[0] >= BACKDROP_SIZE
                             for el in els)   # every sprite giant (s10408 has one 54-size glow among smoke: not a backdrop)


def draw_order(els, core=False, key_base=None):
    n = len(els)
    def size(el):
        if getattr(el, "sort_size", None) is not None:
            return round(el.sort_size, 3)
        return round(struct.unpack_from("<f", el.blocks[1], 0x20)[0], 3) if el.blocks[1] and len(el.blocks[1]) >= 0x24 else 0.0
    sizes = sorted({size(el) for el in els}, reverse=True) if core else [0.0]
    tiers = len(sizes)
    if not core and key_base is not None:
        order = sorted(range(n), key=lambda i: (-size(els[i]), i))
        if n > SCENERY_KEY_SLOT:   # Lumen10 2026-12-02: s22304 has 69 with its mode-2 lamp glows: share keys, stay in the band
            print("  note: %d elements > SCENERY_KEY_SLOT %d: keys shared within the set's band" % (n, SCENERY_KEY_SLOT))
        for rank, i in enumerate(order):
            el = els[i]
            if not el.blocks[1] or len(el.blocks[1]) < 0x18 or el.kinds[1] == 10:   # Puff 2026-11-24: not lights
                continue
            d = bytearray(el.blocks[1])
            f04 = struct.unpack_from("<I", d, 0x04)[0]
            if f04 & 1:
                continue
            L.setf(d, 0x004, "I", (f04 & ~0x80000000) | 2)
            L.setf(d, 0x010, "H", key_base + (n - 1 - rank) * min(n, SCENERY_KEY_SLOT) // n)
            L.setf(d, 0x014, "f", 0.0)
            el.blocks[1] = bytes(d)
        return els
    for i, el in enumerate(els):
        if not el.blocks[1] or len(el.blocks[1]) < 0x18 or el.kinds[1] == 10:   # Puff 2026-11-24: not lights
            continue
        d = bytearray(el.blocks[1])
        f04 = struct.unpack_from("<I", d, 0x04)[0]
        if f04 & 3:
            continue
        off = SORT_STEP * (n - 1 - i)
        layer = getattr(el, "lp1_layer", None)
        if layer is not None and not core:   # Cine7 2026-11-26: LP1 pass bands (PASS_ORDER)
            off += PASS_RANK.get(layer, 2) * PASS_STEP + (PASS_BIG if size(el) >= BIG_SIZE else 0.0)
        elif core:
            k = sizes.index(size(el))
            off += CORE_TOP if k == 0 and tiers > 1 else SORT_BASE_CORE + CORE_TIER * (tiers - 1 - k)
        elif size(el) >= BIG_SIZE:
            off += SCENERY_BIG
        if off == 0:
            continue
        L.setf(d, 0x004, "I", f04 | 0x80000000)
        L.setf(d, 0x014, "f", off)
        el.blocks[1] = bytes(d)
    return els


MAX_POOL = 4500   # an LP2 effect whose element asks for a bigger particle pool dies at once (tested: 3000 lives,
                  # core00's 6000 does not); LP1's GPU snow (type 9) needs more, so such elements are split


def split_big(el2):
    c = el2.blocks[0]
    m = struct.unpack_from("<H", c, 8)[0]
    if m <= MAX_POOL:
        return [el2]
    n = -(-m // MAX_POOL)
    base, rnd = struct.unpack_from("<HH", c, 0xA8)
    out = []
    for i in range(n):
        b = bytearray(c)
        L.setf(b, 0x008, "H", -(-m // n))
        L.setf(b, 0x0A8, "HH", max(1, (base + i) // n), (rnd + i) // n)
        e3 = L.Element(list(el2.kinds), [bytes(b)] + list(el2.blocks[1:]))
        e3.lp1_gpu = getattr(el2, "lp1_gpu", False)   # Blizzard 2026-11-24
        e3.lp1_cone = getattr(el2, "lp1_cone", None)   # Hive6 2026-12-22
        if hasattr(el2, "lp1_layer"):
            e3.lp1_layer = el2.lp1_layer   # Cine7 2026-11-26
        out.append(e3)
    return out


def scenebox_zones(stage):
    """LP1 rSceneBoxLayout zones as fx.txt 'zone' lines. A zone only overrides what its SUCCESS mask names
    (2 weather, 8 wind, 0x80 effect colour); LP1 takes, per field, the most specific (lowest PRIORITY) zone that sets it
    (LP1 0x00695EE0 / 0x00693CF0). So a prio-80 zone with SUCCESS 0x80 does not switch the weather off."""
    import xfs8

    class X(xfs8.XFS):
        def _val(self, pr):
            if pr["type"] in (15, 21):
                v = self.d[self.pos:self.pos + pr["size"]]
                self.pos += pr["size"]
                return v
            return xfs8.XFS._val(self, pr)
    out = []
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    for e in a.entries:
        if e.type == mtlib.lp1_type_id("rSceneBoxLayout"):
            for o in X(e.data).root["mpLayoutInfoList"]:
                if not o:
                    continue
                on = 1 if (o["SUCCESS WEATHER TYPE GENERATOR"] or o["SUCCESS WEATHER TYPE SCROLL"]) else 0
                wd = o["SUCCESS WIND DIRECTION"]
                c = " ".join("%.1f %.1f" % (o["p->mSetPos%d" % k][0], o["p->mSetPos%d" % k][2]) for k in range(4))
                # Geo 2026-11-26: + effect colour bytes, intensity, rate (SUCCESS 0x80; lp1_zonecolor.cpp). The older
                # readers (lp1_fx.cpp / lp1_weather.cpp) scan 17 fields and ignore the rest.
                col = bytes(o["SUCCESS EFFECT COLOR"])[:3]
                out.append("zone %d %.1f %.1f %d %d %.3f %.4f %.4f %.4f %s %d %d %d %.3f %.3f" % (
                    o["PRIORITY"], o["p->mPosY"], o["p->mPosY"] + o["p->mHeight"], o["SUCCESS"], on,
                    o["SUCCESS WIND FORCE"], wd[0], wd[1], wd[2], c, col[0], col[1], col[2],
                    o["SUCCESS EFFECT INTENSITY"], o["SUCCESS EFFECT RATE"]))
    return out


def ground_map(stage, cell=200.0):
    """Highest upward-facing walk-collision surface per cell (x/z grid) for lp1_fx's weather tiles: LP1 stops a tile
    when the ray from the camera to it hits collision (0x009042C0); a tile whose centre is under the ground (a slope in
    front of you) is the common case. Format: 'GRD1', f32 x0, z0, cell, i32 nx, nz, then nx*nz f32 heights (-1e9 none)."""
    import lp1_geo
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    faces, verts = [], None
    for e in a.entries:
        if e.type == mtlib.lp1_type_id("rCollision") and "atari" in e.name.lower():
            c = lp1_geo.Lp1Collision(e.data)
            base = len(verts) if verts else 0
            verts = (verts or []) + list(c.verts)
            faces += [(f[0] + base, f[1] + base, f[2] + base) for f in c.faces]
    if not faces:
        return None
    xs = [v[0] for v in verts]; zs = [v[2] for v in verts]
    x0, z0 = min(xs), min(zs)
    nx, nz = int((max(xs) - x0) / cell) + 2, int((max(zs) - z0) / cell) + 2
    h = [-1e9] * (nx * nz)
    for ia, ib, ic in faces:
        A, Bv, C = verts[ia], verts[ib], verts[ic]
        ux, uy, uz = Bv[0] - A[0], Bv[1] - A[1], Bv[2] - A[2]
        vx, vy, vz = C[0] - A[0], C[1] - A[1], C[2] - A[2]
        ny = uz * vx - ux * vz
        ln = math.sqrt((uy * vz - uz * vy) ** 2 + ny ** 2 + (ux * vy - uy * vx) ** 2) or 1.0
        if abs(ny) / ln < 0.3:
            continue
        det = ux * vz - uz * vx
        if abs(det) < 1e-6:
            continue
        i0 = max(0, int((min(A[0], Bv[0], C[0]) - x0) / cell)); i1 = min(nx - 1, int((max(A[0], Bv[0], C[0]) - x0) / cell) + 1)
        j0 = max(0, int((min(A[2], Bv[2], C[2]) - z0) / cell)); j1 = min(nz - 1, int((max(A[2], Bv[2], C[2]) - z0) / cell) + 1)
        for j in range(j0, j1 + 1):
            pz = z0 + j * cell
            for i in range(i0, i1 + 1):
                px = x0 + i * cell
                dx, dz = px - A[0], pz - A[2]
                s = (dx * vz - dz * vx) / det
                tt = (ux * dz - uz * dx) / det
                if s < -0.01 or tt < -0.01 or s + tt > 1.01:
                    continue
                y = A[1] + s * uy + tt * vy
                k = j * nx + i
                if y > h[k]:
                    h[k] = y
    return struct.pack("<4s3f2i", b"GRD1", x0, z0, cell, nx, nz) + struct.pack("<%df" % len(h), *h)


def convert_stage(stage, out, only=None, log=print):
    cv = Converter(stage, out, log)
    lines = ["# lp1_fx list for %s (lp1_effects.py, Flake). Generated; do not edit." % stage,
             "# set <efl> <kind scenery|core> <cullDist cm, 0 = none> <prewarm ticks> <flags: 1 horizontal cull, 2 static (no indoor cull)>",
             "# gpu <i,j,...>                           elements converted from LP1 type-9 GPU flakes (LP1's clip-space size)",
             "# flare <el> <scale> <tpos> <fade cm> <edge cm> <occlusion cm> <x y z> <streak>  LP1 screen-space lens flare sub-sprite (Lumen11)",
             "# cone <el> <full cone rad> <fade cm> <axis xyz>   LP1 type-12 glow sprite: view-cone and distance fade (Hive6)",
             "# group <bit> <x> <y> <z> <radius>        scenery: elements of that group bit are near this point",
             "# tile <bit> <ox> <oy> <oz> <half>         core: tile offset in the camera-yaw frame, half size (zone test)",
             "# res <class> <path>                       loaded (flag 1) before any set is spawned",
             "# zone <prio> <y0> <y1> <SUCCESS mask> <weather 0|1> <wind force> <wind dir xyz> <x0 z0 .. x3 z3> <effect r g b> <intensity> <rate>  (LP1 SceneBox)"]
    body = []
    scen_no = 0
    for r in scrlist_sets(stage):
        if r["mType"] != 3:
            scen_no += 1   # every scenery set has its own key band, also with --only
        name = r["mListName"]
        short = name.split(B)[-1]
        if only and short not in only:
            continue
        d = cv.find(T_ESL, name)
        if d is None:
            cv.report["warnings"].append("set not in the stage archive: " + name)
            continue
        s = Lp1Set(name, d)
        gp = GENERATOR_POINTS.get((stage, short))
        if d[0x0E] and gp and os.environ.get("LPC_GEN_POINTS", "1") != "0":   # Lumen17 2026-12-04: one field per point
            pts = generator_points(stage, *gp)
            s.instances = [dict(i, pos=(i["pos"][0] + p[0], i["pos"][1] + p[1], i["pos"][2] + p[2]))
                           for p in pts for i in s.instances]
            log("%s %s: generator set at %d emitter points (%s mesh %d)" % (stage, short, len(pts), gp[0], gp[1]))
        core = r["mType"] == 3
        els, skipped, warns = [], {}, []
        if core:
            # tile size from the groupNo-0 / -5 instances' element half size p1 (LP1 0x00905050)
            def half(g):
                for i in s.instances:
                    if i["group"] == g:
                        return abs(s.elements[i["elem"]].f(0x10, "6f")[1])
                return 300.0
            sz, v = half(0), half(5)
            tile_lines = []
            for k, (dx, dz, g) in enumerate(CORE_TILES):
                oy = 200.0 + (sz + v if k == 5 else -(sz + v) if k == 6 else 0.0)
                tpos = (dx * sz, oy, dz * sz)
                tile_lines.append("tile %d %.1f %.1f %.1f %.1f" % (k, tpos[0], tpos[1], tpos[2], sz))
                for inst in s.instances:
                    if inst["group"] != g:
                        continue
                    i2 = dict(inst, pos=(inst["pos"][0] + tpos[0], inst["pos"][1] + tpos[1], inst["pos"][2] + tpos[2]))
                    # world-space emitters (posMode 2, unit at the origin): lp1_fx moves each element instance's
                    # emitter to camera + yaw(offset) every frame, so the particles stay where they were emitted
                    # (LP1: particles are world-space after spawn; posMode 0 glued them to the camera)
                    el2, why = cv.element(i2, s.elements[inst["elem"]], world_pos=True)
                    if el2 is not None and s.elements[inst["elem"]].type == 9 and FLAKE_BRIGHT.get(stage, 1.0) != 1.0:
                        dd = bytearray(el2.blocks[1])   # Lumen17 2026-12-04: GPU flakes' brightness (see FLAKE_BRIGHT)
                        b0, b1 = struct.unpack_from("<ff", dd, 0x018)
                        struct.pack_into("<ff", dd, 0x018, b0 * FLAKE_BRIGHT[stage], b1 * FLAKE_BRIGHT[stage])
                        el2.blocks[1] = bytes(dd)
                    if el2 is None:
                        skipped[why] = skipped.get(why, 0) + 1; continue
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 1 << k); el2.blocks[0] = bytes(blk)
                    for e3 in split_big(el2):
                        px, py, pz = struct.unpack_from("<3f", e3.blocks[0], 0x30)
                        tile_lines.append("core_el %d %d %.2f %.2f %.2f" % (len(els), k, px, py, pz))
                        els.append(e3)
                    if why: warns.append(why)
            extra = tile_lines
            kind, cull, pre = "core", 0, 30
        else:
            cull = float(r.get("mPara1") or 0)
            pre = int(r.get("mPara2") or 0)
            pts = [i["pos"] for i in s.instances]
            groups = clusters(pts, max(1000.0, cull / 4.0 if cull else 5000.0)) if pts else []
            extra = ["group %d %.1f %.1f %.1f %.1f" % (k, g[0][0], g[0][1], g[0][2], g[1]) for k, g in enumerate(groups)]
            for inst in s.instances:
                el = s.elements[inst["elem"]]
                if el.type == 7:
                    made, why = cv.flare(inst, el), "type 7 flare: the sprites at the light only"
                else:
                    el2, why = cv.element(inst, el)
                    if el2 is not None and el.type in (2, 14) and stage + "/" + short in STAGE_QUADS:   # Hive10 2026-12-22
                        q2 = quad_exact(el2, el)
                        if q2 is not el2:
                            dd = bytearray(q2.blocks[1])   # LP1's own soft fade (0 for s104's webs, 2 .. 20 on s111)
                            dd[0x38:0x3C] = el2.blocks[1][0x38:0x3C]
                            q2.blocks[1] = bytes(dd)
                            # Hive10 2026-12-23 (s111-VI28): draw_order draws big elements first, but quad_exact writes size 1.0:
                            # s11104's 20 m sheet came last, over the ceiling pits' glows (LP1: the glows lie on top of it)
                            q2.sort_size = struct.unpack_from("<f", el2.blocks[1], 0x20)[0]
                            el2 = q2
                    if el2 is not None and el.type == 0 and (stage, short) in MIST_GAIN:   # Map111 2026-12-02
                        dd = bytearray(el2.blocks[1])
                        for q in (0x048, 0x04C):
                            col = struct.unpack_from("<I", dd, q)[0]
                            a8 = min(255, int((col >> 24) * MIST_GAIN[(stage, short)] + 0.5))
                            struct.pack_into("<I", dd, q, (col & 0xFFFFFF) | a8 << 24)
                        el2.blocks[1] = bytes(dd)
                    if el2 is not None and el.type == 0 and (stage, short) in BRIGHT_GAIN:   # Lumen17 2026-12-04
                        dd = bytearray(el2.blocks[1])
                        b0, b1 = struct.unpack_from("<ff", dd, 0x018)
                        struct.pack_into("<ff", dd, 0x018, b0 * BRIGHT_GAIN[(stage, short)], b1 * BRIGHT_GAIN[(stage, short)])
                        el2.blocks[1] = bytes(dd)
                    made = [el2] if el2 else []
                if not made:
                    skipped[why] = skipped.get(why, 0) + 1; continue
                k = min(range(len(groups)), key=lambda j: math.dist(inst["pos"], groups[j][0]))
                for el2 in made:
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 1 << k); el2.blocks[0] = bytes(blk)
                    els += split_big(el2)
                if why: warns.append(why)
            kind = "scenery"
        rel = PREFIX + stage + B + short
        if els:
            cv.write(rel + ".efl", L.build(draw_order(els, kind == "core", None if kind == "core" else (BACKDROP_KEY_BASE if backdrop(els) else SCENERY_KEY_BASE) + SCENERY_KEY_SLOT * (scen_no - 1))))
            # Lumen17 2026-12-04: flag 2 = every element has motion kind 0 (nothing moves, so nothing can drift in from
            # outside): lp1_fx.cpp never indoor-culls it (s10400's garage lamp glows were faded out at the ceiling)
            still = not core and all(s.elements[i["elem"]].mk == 0 for i in s.instances)
            body.append("set %s %s %.0f %d %d" % (rel, kind, cull, pre, (int(r.get("mPara3") or 0) & 1) | (2 if still else 0)))
            body += extra
            gpu = [str(i) for i, e in enumerate(els) if getattr(e, "lp1_gpu", False)]   # Blizzard 2026-11-24
            if gpu:
                body.append("gpu " + ",".join(gpu))
            for i, e in enumerate(els):   # Lumen11 2026-12-02: LP1 screen-space flare sub-sprites (lp1_fx.cpp)
                fl = getattr(e, "lp1_flare", None)
                if fl:
                    # el scale tpos fade edge occlusion x y z streak (lp1_fx.cpp hides ghosts / streaks when FxFlareScreen=0)
                    body.append("flare %d %.4f %.4f %.1f %.1f %.1f %.1f %.1f %.1f %d" % ((i,) + tuple(fl[:5]) + tuple(fl[5]) + (fl[6],)))
            for i, e in enumerate(els):   # Hive6 2026-12-22: LP1 glow sprites' view-cone / distance fade (lp1_fx.cpp)
                if getattr(e, "lp1_cone", None):
                    body.append("cone %d %.4f %.1f %.4f %.4f %.4f" % ((i,) + tuple(e.lp1_cone)))
        cv.report["sets"].append(dict(set=name, kind=kind, instances=len(s.instances), elements=len(els),
                                      skipped=skipped, notes=sorted(set(warns))))
        for k2, v2 in skipped.items():
            cv.report["skipped"][k2] = cv.report["skipped"].get(k2, 0) + v2
        log("%s %-6s %-8s instances %3d -> elements %3d  skipped %s %s" % (stage, kind, short, len(s.instances), len(els),
                                                                         skipped or "", sorted(set(warns)) or ""))
    lines += ["res %s %s" % r for r in cv.resources] + scenebox_zones(stage) + body
    cv.write(PREFIX + stage + B + "fx.txt", ("\n".join(lines) + "\n").encode())
    g = ground_map(stage)
    if g:
        cv.write(PREFIX + stage + B + "ground.bin", g)
    sn = snow_ground(stage)
    if sn:
        cv.write(PREFIX + stage + B + "snow.bin", sn)
    co = ray_collision(stage)   # Flake4 2026-11-08
    if co:
        cv.write(PREFIX + stage + B + "col.bin", co)
    cv.write(PREFIX + stage + B + "fx_report.json", json.dumps(cv.report, indent=1).encode())
    for w in cv.report["warnings"]:
        log("  warning: " + w)
    return cv.report


# Flake4 2026-11-08: LP1 switches a core weather tile off when the segment camera (+30 cm towards the tile) -> tile
# centre hits collision: uPlanetEffectWeather::tick 0x009042C0 -> FUN_0043AE50(seg, 0, 2, 0x63000) (sCollision, faces
# whose attribute has any of 0x63000; 0x3FFFFF00 = ordinary walls / floors). Every static (part -1) face of such a
# collision with such an attribute -> lpcx\<stage>\col.bin for lp1_fx.cpp: 'COL1', u32 n, n x 9 f32.
# Lumen6 2026-11-26: the collision is the WALK collision (atari), not the bullet one (tama). FUN_0043AE50's 2 is a
# slot mask over sCollision's 32 resource slots (0x0043B7D0: slot +0x0C & mask), and tama's snow ground carries material
# attributes (0x80000100 snow, 0x80000200 deep snow) that never pass 0x63000, so with tama the tiles under / into the
# snow stayed on: the tile below the camera (tile 6, -5 m) and the ones in a slope kept emitting haze between the
# camera and the ground (s104 s1 / s8 / s4: an even grey veil over the near ground where LP1 is crisp). Read live in
# real LP1 (game\LP1d, per-tile live haze counts, work\scratch\lumen6\lp1_count.py): at s8 tiles 1, 6, 7, 8 and one
# back tile are off, at s1 tile 6 and one back tile; the atari set gives the same tiles (s8 exactly, s1 but one back
# tile), tama gave none / 1, 7. atari's own invisible walls / caps (0x80080000, 0x80004000) fail the mask.
# LP1FX_RAY_TAMA=1 = the old tama set.
# Indoor 2026-11-28: both halves of that were half right. (1) The list mask 2 is the BULLET collision (tama), from the
# stage's own rScrList: cScr::load 0x009CB680 registers every mType-2 row through 0x009C9B90 -> sCollision add-slot
# 0x00438680, slot +0x0C = mask = mPara2 1 -> 1, 2 -> 2, other -> 3; every M0 / M1 / M2 stage lists atari with mPara2 1 and
# tama with 2. (2) The face filter is not `attr & 0x63000`: 0x0043AFB0 takes q = 0x63000 & 0x3FFFFF00, flips it
# (q ^= 0x3FFFFF00) for a face with bit 31 set, and hits when attr & 0x3FFFFF00 & q. So tama's snow ground (0x80000100 /
# 0x80000200 / 0x80000800 / 0x80010000) DOES block (that is why tile 6 under the camera is off in LP1), and the special
# faces whose own bits are inside 0x63000 (s223 tama 0x80040000, atari's 0x80080000 / 0x80004000 caps) don't. atari only
# matched at s104 because it has the ground too; it has no ceilings in s223's facility (3,422 faces vs tama's 26,832), so
# every indoor tile there counted as open sky = core30 snowing inside the building (Chris, 2026-11-28).
# LP1FX_RAY_SET=atari|tama|list (default list = LP1's rule); LP1FX_RAY_TAMA=1 = Flake4's tama with the plain & mask.
RAY_ATTR = 0x63000
RAY_TAMA = os.environ.get("LP1FX_RAY_TAMA") == "1"
RAY_SET = os.environ.get("LP1FX_RAY_SET", "list").lower()
RAY_LIST_MASK = 2   # uPlanetEffectWeather::tick 0x009042C0: FUN_0043AE50(seg, 0, 2, 0x63000)


def ray_face_hits(attr, want=RAY_ATTR):
    """LP1 0x0043AFB0's per-face attribute test for a query mask (sCollision attrFilterTraverse)."""
    q = want & 0x3FFFFF00
    if attr & 0x80000000:
        q ^= 0x3FFFFF00
    return (attr & 0x3FFFFF00 & q) != 0


def ray_collision_sets(stage):
    """[(rCollision entry, list mask)] the weather ray tests: the stage's rScrList mType-2 rows whose mask (from mPara2,
    as 0x009CB680) has bit RAY_LIST_MASK. Falls back to the names (tama = bullet = 2) when the list names none."""
    import xfs8
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    by = {e.name.lower(): e for e in a.entries if e.type == mtlib.lp1_type_id("rCollision")}
    out = []
    for e in a.entries:
        if e.type != T_RSL:
            continue
        for r in xfs8.XFS(e.data).root["mpArray"]:
            if r and r.get("mType") == 2 and (r.get("mListName") or "").lower() in by:
                p2 = r.get("mPara2")
                mask = 1 if p2 == 1 else 2 if p2 == 2 else 3
                out.append((by[r["mListName"].lower()], mask))
    if not out:
        out = [(e, 2 if "tama" in n else 1) for n, e in by.items()]
    return out


def ray_collision(stage):
    import lp1_geo
    out = []
    if RAY_TAMA:
        sets, rule = [e for e in ray_collision_sets(stage) if "tama" in e[0].name.lower()], False
    elif RAY_SET in ("atari", "tama"):
        sets, rule = [e for e in ray_collision_sets(stage) if RAY_SET in e[0].name.lower()], RAY_SET == "tama"
    else:
        sets, rule = [e for e in ray_collision_sets(stage) if e[1] & RAY_LIST_MASK], True
    for e, _mask in sets:
        c = lp1_geo.Lp1Collision(e.data)
        for k, f in enumerate(c.faces):
            ok = ray_face_hits(f[3]) if rule else bool(f[3] & RAY_ATTR)
            if ok and c.parts[c.face_part[k]]["part_id"] == -1:
                out.append(struct.pack("<9f", *c.verts[f[0]], *c.verts[f[1]], *c.verts[f[2]]))
    return struct.pack("<4sI", b"COL1", len(out)) + b"".join(out) if out else None


# ------------------------------------------------------------------ snow under the feet (milestone b)
UNIT_SETS = [   # (LP1 archive, ESL, our name, materialNo filter, groupNo filter)  LP1 0x0083CF40 / 0x0067D9E0
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__00", "foot_snow", 0, None),        # foot puff, ordinary snow
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__00", "foot_deepsnow", 100, None),  # foot puff, deep snow (variant 100)
]
# SnowFeel 2026-11-28 (lp1_snowfeel.cpp): LP1 0x0067ECE0 ids, path table 0x00C6A1B8; deep snow -> variant 100 (case 3 / 0xC
# / 0xE of its switch set materialVariant's second argument). foot = you (0x4000026 / 30), squad = others (0x400002B / 31),
# jump 0x4000027, land 0x4000028, roll 0x400002A (motion 0x2A event 0x10), down 0x4000029 (knock-down landing).
# SnowFeel2 2026-11-28: every floor variant the sets have (sPlanetEffect::materialVariant 0x0067B2E0 of the LP1 Havok
# material, second argument 1): <kind>_v<n> for 1 / 2 / 4 / 9 / 10 / 11 / 12 (0 = _snow, 100 = _deepsnow as before), and
# the footprints (createFootMark 0x0067D9E0: hm__10 you / hm__51 others, ordinary snow = variant 0 only; group 0 / 1 =
# the two feet) as LP2 oriented ground quads (quad_lp2).
UNIT_KINDS = [("hm__00", "foot"), ("hm__50", "squad"), ("hm__01", "jump"), ("hm__02", "land"), ("hm__05", "roll"),
              ("hm__03", "down")]
UNIT_VARIANTS = [(0, "snow"), (100, "deepsnow"), (1, "v1"), (2, "v2"), (4, "v4"), (9, "v9"), (10, "v10"), (11, "v11"),
                 (12, "v12")]
for _esl, _kind in UNIT_KINDS:
    for _v, _vn in UNIT_VARIANTS:
        if _esl == "hm__00" and _v in (0, 100):
            continue
        UNIT_SETS.append(("core.arc", "effect" + B + "sl_HM" + B + _esl, "%s_%s" % (_kind, _vn), _v, None))
UNIT_SETS += [
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__10", "print_l", 0, 0),    # your footprints, ~14 s
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__10", "print_r", 0, 1),
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__51", "printsq_l", 0, 0),  # others' footprints, ~7 s
    ("core.arc", "effect" + B + "sl_HM" + B + "hm__51", "printsq_r", 0, 1),
]
QUAD_SCALE = float(os.environ.get("LP1FX_QUAD_SCALE", "1"))   # SnowFeel2: LP1 half width / height -> LP2 scaleX / Y
# SnowFeel2 2026-11-28: LP1 lights its footprints with the _PM normal map; LP2's quad is unlit. LP1's own colour (182, 186,
# 189) is kept ("0"); LP1FX_PRINT_TINT=r,g,b overrides it (test knob: e.g. darker / bluer if they read too faint).
PRINT_TINT = os.environ.get("LP1FX_PRINT_TINT", "0")
# Lumen10 2026-12-02: footprint relief from LP1's lp0100_PM (Converter.texture_print_lit)
PRINT_LIT = os.environ.get("LP1FX_PRINT_LIT", "1") != "0"
PRINT_CELLS = (0, 256, 512, 896)          # lp0100_BM texels of the six print cells (x0, x1, y0, y1)
PRINT_SUN_ELEV, PRINT_SUN_AZ = 38.0, 225.0
PRINT_HEMI, PRINT_SUN = 0.5, 1.0


# Cine9 2026-12-22 (m01-CS08): LP1 plane (+0x14C) -> LP2 kind-2 plane, extra turn about Y (rad), anchor mirror (x, y).
# LP1 corners 0x004F1140, LP2 corners 0x005A7D40; both apply the Y angle first for rotation order 2.
QUAD_PLANES = {0: (4, math.pi / 2, -1, 1), 1: (4, -math.pi / 2, 1, 1), 2: (2, math.pi, 1, -1), 3: (3, math.pi, -1, -1),
               4: (4, 0.0, 1, 1), 5: (4, math.pi, -1, 1), 6: (4, 0.0, 1, 1)}
# anchor byte -> where the quad lies from its point (x, y: -1 / 0 / 1 = left / centred / right, down / centred / up)
QUAD_ANCHOR_LP1 = {0: (0, 0), 1: (-1, -1), 2: (1, -1), 3: (-1, 1), 4: (1, 1), 5: (0, -1), 6: (0, 1), 7: (-1, 0), 8: (1, 0)}
QUAD_ANCHOR_LP2 = {(0, 0): 0, (1, -1): 1, (-1, -1): 2, (1, 1): 3, (-1, 1): 4, (0, -1): 5, (0, 1): 6, (1, 0): 7, (-1, 0): 8}


def quad_exact(el2, lp1el):
    """Cine9 2026-12-22: an LP1 type 2 / 14 quad -> LP2 kind 2 with LP1's own plane, angles, rotation order, anchor,
    corner scales and spin. LP1 never turns these to the camera (quad tick 0x004EF3E0). LP2 draw +0x1A0: bits 0-3
    plane, 4-7 rotation order, 8-11 direction axis (6 = the emitter's own axes), 16-19 anchor, 28 spin on.
    Returns el2 unchanged for a layout it can't express."""
    b, o = lp1el.b, lp1el.o
    plane, order, anchor = b[o + 0x14C], b[o + 0x14D], b[o + 0x15C]
    if lp1el.type not in (2, 14) or plane not in QUAD_PLANES or order > 5 or anchor not in QUAD_ANCHOR_LP1:
        return el2
    plane2, turn, mx, my = QUAD_PLANES[plane]
    if turn and order != 2:   # the extra turn only adds to the Y angle when Y comes first
        return el2
    ax, ay = QUAD_ANCHOR_LP1[anchor]
    d = bytearray(0x1F0)
    d[:0x170] = el2.blocks[1][:0x170]
    L.setf(d, 0x020, "ff", 1.0, 0.0)                                    # size 1: the quad is scaleX x scaleY
    L.setf(d, 0x028, "ff", 0.0, 0.0)
    rot = [v for k in range(3) for v in ang_pair(b, o + 0x140 + 4 * k)]
    rot[2] += turn
    spin = [v for k in range(3) for v in ang_pair(b, o + 0x150 + 4 * k)]
    L.setf(d, 0x170, "6f", *rot)
    L.setf(d, 0x188, "6f", *spin)
    L.setf(d, 0x1A0, "I", plane2 | order << 4 | 6 << 8 | QUAD_ANCHOR_LP2[(ax * mx, ay * my)] << 16
           | (0x10000000 if any(spin) else 0))
    L.setf(d, 0x1A4, "f", 1.0)
    L.setf(d, 0x1C0, "ff", *pair(b, o + 0x120))
    L.setf(d, 0x1C8, "ff", *pair(b, o + 0x128))
    L.setf(d, 0x1D0, "ff", *pair(b, o + 0x130))
    L.setf(d, 0x1D8, "ff", *pair(b, o + 0x138))
    L.setf(d, 0x1E0, "4f", *(lp1el.f(0x160 + 4 * k, "f") for k in range(4)))
    return L.Element([el2.kinds[0], 2, el2.kinds[2], el2.kinds[3]], [el2.blocks[0], bytes(d), el2.blocks[2], el2.blocks[3]])


def quad_lp2(el2, lp1el, tint=None, stand=None):
    """SnowFeel2 2026-11-28: an LP1 type-2 quad lying flat (plane 2 = XZ, normal Y; footprints) -> LP2 draw kind 2
    (oriented quad, the layout of LP2's own ground rings, e.g. aArea_1_01 hit_sh06_ikd_vs_grenad_chaku element 51:
    orient 0x642 = flat, emitter axes; rot = 3 x (base, rand) radians; scaleX / scaleY = the quad's size; size 1).
    The common / envelope / motion blocks stay the sprite conversion's. Other planes stay sprites (no LP2 sample)."""
    b, o = lp1el.b, lp1el.o
    plane = b[o + 0x14C]
    if lp1el.type not in (2, 14) or plane not in ((2, 3) if stand is None else (0, 1, 2, 3)):
        return el2
    d0 = bytearray(el2.blocks[1])
    d = bytearray(0x1F0)
    d[:0x170] = d0[:0x170]
    L.setf(d, 0x020, "ff", 1.0, 0.0)                                    # size 1: the quad is scaleX x scaleY
    L.setf(d, 0x038, "I", 0)   # no soft-particle depth fade: a quad lying on the floor would fade to nothing
    L.setf(d, 0x028, "ff", 0.0, 0.0)
    rot = []
    for k in range(3):
        rot += list(ang_pair(b, o + 0x140 + 4 * k))
    if stand is not None and plane in (0, 1):   # End9 2026-12-10: a standing quad = the flat one turned (degrees x, y, z)
        for k in range(3):
            rot[2 * k] += math.radians(stand[plane][k])
    L.setf(d, 0x170, "6f", *rot)
    L.setf(d, 0x188, "6f", 0, 0, 0, 0, 0, 0)
    L.setf(d, 0x1A0, "I", 0x642)
    L.setf(d, 0x1A4, "f", 1.0)
    w, h = pair(b, o + 0x120), pair(b, o + 0x128)
    L.setf(d, 0x1C0, "ff", w[0] * QUAD_SCALE, w[1] * QUAD_SCALE)
    L.setf(d, 0x1C8, "ff", h[0] * QUAD_SCALE, h[1] * QUAD_SCALE)
    L.setf(d, 0x1D0, "ff", *pair(b, o + 0x130))
    L.setf(d, 0x1D8, "ff", *pair(b, o + 0x138))
    L.setf(d, 0x1E0, "4f", 1.0, 1.0, 1.0, 1.0)
    if tint:
        a = d[0x4B]
        col = tint[0] | tint[1] << 8 | tint[2] << 16 | a << 24
        L.setf(d, 0x048, "I", col); L.setf(d, 0x04C, "I", col)
    return L.Element([el2.kinds[0], 2, el2.kinds[2], el2.kinds[3]], [el2.blocks[0], bytes(d), el2.blocks[2], el2.blocks[3]])


def convert_unit_sets(out, log=print):
    """LP1 effects spawned at a unit (foot puffs) -> lpc/fx/unit/<name>.efl, elements relative to the spawn point.
    lp1_fx.cpp spawns them per footstep. Also writes lpc/fx/unit/fx.txt (res lines)."""
    cv = Converter("s104", out, log)
    cv.arcs = [mtlib.Arc(os.path.join(SRC1, "core.arc"))]
    cv.unit_sets = True   # no blanket near fade (NEAR_FADE_ALL) for puffs at the player's feet
    for arc, esl, name, mat, grp in UNIT_SETS:
        cv.tex_lit = {"effect" + B + "lp01" + B + "lp0100_BM": "effect" + B + "lp01" + B + "lp0100_PM"}             if name.startswith("print") and PRINT_LIT else None   # Lumen10 2026-12-02
        d = cv.find(T_ESL, esl)
        s = Lp1Set(esl, d)
        els = []
        for inst in s.instances:
            if mat is not None and inst["material"] != mat:
                continue
            if grp is not None and inst["group"] != grp:
                continue
            el2, why = cv.element(inst, s.elements[inst["elem"]])
            if el2:
                tint = [int(x) for x in PRINT_TINT.split(",")] if name.startswith("print") and PRINT_TINT != "0" else None
                el2 = quad_lp2(el2, s.elements[inst["elem"]], tint)   # SnowFeel2 2026-11-28
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                els.append(el2)
        if not els:   # SnowFeel2 2026-11-28: LP1 spawns nothing for this variant (no instances): no file
            log("unit %-14s %s materialNo %s: no elements (not written)" % (name, esl, mat))
            continue
        cv.write(PREFIX + "unit" + B + name + ".efl", L.build(draw_order(els)))
        log("unit %-14s %s materialNo %s: %d elements" % (name, esl, mat, len(els)))
    cv.write(PREFIX + "unit" + B + "fx.txt", (chr(10).join("res %s %s" % r for r in cv.resources) + chr(10)).encode())


def snow_ground(stage):
    """LP1 snow under the feet: triangles of the bullet collision (tama) with a snow material.
    Deep snow (LP1 Havok material 1; Wayne's deep-snow walk, heavy puffs) = tama faces with attribute 0x80000200 (same
    triangles: s104 8,458 vs 8,459). Ordinary snow (Havok material 0 / 8: puffs + footprints) comes from the per-triangle
    Havok material list (rHkMaterial), which follows the tama faces without the 0x80000100 ones (a few extra triangles
    inserted, re-synchronised on the deep-snow runs). Format: 'SNW1', u32 n, n x (9 f32 xyz, u32 material)."""
    import lp1_geo
    a = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    tama = [e for e in a.entries if e.type == mtlib.lp1_type_id("rCollision") and "tama" in e.name.lower()]
    hkm = [e.data for e in a.entries if e.type == mtlib.lp1_type_id("rHkMaterial")]
    if not tama:
        return None
    c = lp1_geo.Lp1Collision(tama[0].data)
    mats = [hkm[0][i * 4] for i in range(len(hkm[0]) // 4)] if hkm else []
    faces = [f for f in c.faces if f[3] != 0x80000100]
    out, k = [], 0
    for i, f in enumerate(faces):
        deep = f[3] == 0x80000200
        while deep and i + k < len(mats) and mats[i + k] != 1 and k < 8:
            k += 1                                   # an inserted Havok triangle: re-synchronise
        m = mats[i + k] if i + k < len(mats) else 0xFF
        if deep:
            mat = 1
        elif m in (0, 8):
            mat = 0
        else:
            continue
        v = [c.verts[x] for x in f[:3]]
        out.append(struct.pack("<9fI", *v[0], *v[1], *v[2], mat))
    return struct.pack("<4sI", b"SNW1", len(out)) + b"".join(out)


# Flake3 2026-11-07: LP1's weather limits for stages whose effects are not converted (Mission 2 so far): which core
# weather set LP1 runs (none = LP1 has no falling snow on that stage at all: s121) and its SceneBox zones with their
# SUCCESS masks. lp1_fx.cpp reads it (when there is no fx.txt) to keep 1-08's LP2 weather out of LP1 interiors and off
# stages without LP1 weather (lp1_weather.cpp). Format: "core <name|none>" then fx.txt's zone lines.
def write_zones(stage, out, log=print):
    cores = [r["mListName"].split(B)[-1] for r in scrlist_sets(stage) if r["mType"] == 3]
    zl = scenebox_zones(stage)
    lines = ["# LP1 weather limits for %s (lp1_effects.py --zones-only, Flake3). Generated; do not edit." % stage,
             "# core <LP1 core weather set | none>; zone lines as in fx.txt", "core %s" % (cores[0] if cores else "none")] + zl
    path = os.path.join(out, "fx", stage, "zones.txt")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write((chr(10).join(lines) + chr(10)).encode())
    os.replace(tmp, path)          # never through a copy's hard link
    log("%s: core %s, %d zones -> %s" % (stage, cores[0] if cores else "none", len(zl), path))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--stage", required=True, help="LP1 stage, e.g. s104 (comma list ok)")
    ap.add_argument("--out", default=GAME_LPC, help="lpc folder (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--only", default="", help="comma list of set names (s10413,core00)")
    ap.add_argument("--dump", action="store_true", help="print the written EFLs with lp2_efl")
    ap.add_argument("--no-unit", action="store_true", help="skip the foot-puff unit effects (lpc/fx/unit)")
    ap.add_argument("--zones-only", action="store_true", help="only lpc/fx/<stage>/zones.txt (LP1 weather limits; Flake3)")
    a = ap.parse_args()
    if a.zones_only:   # Flake3 2026-11-07
        for st in a.stage.split(","):
            write_zones(st, a.out)
        return
    only = set(x for x in a.only.split(",") if x)
    if not a.no_unit:
        convert_unit_sets(a.out)
    for st in a.stage.split(","):
        rep = convert_stage(st, a.out, only)
        if a.dump:
            for f in rep["files"]:
                if f.endswith(".efl"):
                    L.dump(os.path.join(a.out, *f.split(B)[1:]))


if __name__ == "__main__":
    main()
