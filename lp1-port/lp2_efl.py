"""LP2 rEffectList (.efl, 'EFL\\0' v0x20090611) field table, parser and writer.

Evidence addresses refer to the unwrapped LP2DX11.exe (see notes/engine/effects.md).
Usage:
    python lp2_efl.py file.efl [...]        print elements with named fields
    python lp2_efl.py --survey out.txt dir  survey every .efl under dir

Layout:
    header 0x20: 'EFL\\0', u32 0x20090611, u32 bodySize, u32 elementCount,
                 u32 listCommon (offset<<8|kind, 0 = none), u32 listMotion (same),
                 f32 baseFps (30.0), u32 0
    body (file+0x20, memcpy'd): elementCount records of 4 u32 (offset<<8 | kind)
        [0] common  block (kind 1 = one-shot/single emitter, 2 = continuous emitter), 0x210 bytes
        [1] draw    block (kind = element type 0..0x2F)
        [2] envelope block (kind 0 none, 1/2 fade in/hold/out on alpha/RGB, 3/4 curve), 0x10 bytes
        [3] motion  block (kind 0 locked to emitter, 1 ballistic, 2.. see findings), 0x10/0x50/0xC0/0x80
    Offsets are relative to the body. Curves inside a block are referenced by
    block-relative offsets, so a block (with its trailing curves) is relocatable.
"""
import struct, sys, os, glob, collections

MAGIC, VERSION = 0x4C4645, 0x20090611

# (fmt, name, note). fmt: struct code, 's64' = path string, 'hex' = u32 shown hex.
COMMON = {
    0x000: ('hex', 'groupMask', '& uEffect Group bits (scheduler Group bools); 0x005b4c30'),
    0x004: ('hex', 'mask2', '& uEffect+0x1ac; 0x005b4c30'),
    0x008: ('H', 'maxParticles', 'pool size; x5/16 or x9/16 at low quality unless flags1E0 bit2; 0x0065e190'),
    0x00A: ('B', 'b0A', 'list-level only -> uEffect+0x116 (?)'),
    0x00B: ('B', 'seedCount', '<2: seed[0], else random pick of seeds; 0x005b4ea0'),
    0x010: ('8i', 'seeds', 'RNG seeds, -1 = random'),
    0x030: ('3f', 'pos', 'emitter offset (parent space); 0x005b4ea0 -> inst+0x30'),
    0x03C: ('i', 'joint', 'parent joint/attach id, -1 none'),
    0x040: ('4f', 'rot', 'quaternion xyzw'),
    0x050: ('3f', 'pos2', 'second attach point (line emitter when spawnInterp=2)'),
    0x05C: ('i', 'joint2', ''),
    0x060: ('4f', 'rot2', 'quaternion'),
    0x070: ('hex', 'attach', 'bits0-3 rotOrder, 4-7 posMode(0 parent+scale,2 no parent rot,3 world), 12-15 posMode2, 20-23 LOD group(6 none), 24-27 scaleMode, 28-31 scaleMode2; 0x005b4ea0/0x005b62a0'),
    0x074: ('2H', 'delay', 'start delay frames base, rand'),
    0x078: ('6f', 'emitScale', 'x base,rand, y base,rand, z base,rand -> inst+0x150'),
    0x090: ('6f', 'shape', 'shape params S0..S5 (box half-size x=S0,y=S2,z=S4; radial: S0 r, S1 r-extra, ...); 0x005ed830'),
    0x0A8: ('2H', 'count', 'particles per emitting frame base, rand; 0x0065eee0'),
    0x0AC: ('2H', 'cycles', 'emit cycles base, rand; 0 = forever'),
    0x0B0: ('2H', 'emitFrames', 'frames emitting per cycle base, rand'),
    0x0B4: ('2H', 'pauseFrames', 'frames paused per cycle base, rand'),
    0x0B8: ('f', 'emitGrow', 'emitFrames growth per cycle'),
    0x0BC: ('f', 'pauseGrow', 'pauseFrames growth per cycle'),
    0x0C0: ('2f', 'instScale', 'particle size multiplier base, rand -> inst+0x74/0x78'),
    0x0C8: ('B', 'shapeKind', '0 point, 1-3 box (sequential axis x/y/z), 4-6 cylinder/ring, 7 sphere, 8 hemisphere(?)'),
    0x0C9: ('B', 'dirMode', 'initial dir from shape: 0 none(or unit dir), 1 outward, 2 inward; vfunc_49 0x005ee840'),
    0x0CA: ('H', 'spawnFlags', 'bit0 ?, 0x10 snap to ground (ray C+0x134), 0x20 ray along dir'),
    0x0CB: ('B', 'spawnInterp', '1 lerp prev->cur emitter pos (sub-frame), 2 lerp attach1->attach2'),
    0x0CC: ('hex', 'flagsCC', '0x400 ...'),
    0x0D0: ('s64', 'strip', 'rEffectStrip path'),
    0x110: ('2f', 'radialBlend', 'blend velocity dir toward spawn-offset dir base, rand; 0x005be8b0'),
    0x118: ('6f', 'shapeScale', 'shape scale x,y,z (base,rand) -> inst+0x210'),
    0x130: ('I', 'sequential', '!=0: ordered (not random) sampling along shape axis'),
    0x134: ('f', 'groundRay', 'ground snap ray length'),
    0x138: ('f', 'f138', 'ray related (?)'),
    0x13C: ('4B', 'vib', 'vibration mode(0 none,1 global,2 at emitter,3 at joint), ?, p1, p2'),
    0x140: ('s64', 'vibration', 'rVibration path'),
    0x180: ('s64', 'sound', 'rSoundRequest path'),
    0x1C0: ('HBB', 'vibParam', 'u16, flags(bit0), ?'),
    0x1C4: ('I', 'vibParam2', ''),
    0x1C8: ('H', 'soundNo', 'sound request index'),
    0x1CC: ('5I', 'curves', 'block-relative curve offsets: scale, ?, ?, position, rotation(euler)'),
    0x1E0: ('hex', 'flags1E0', 'bit0 fade particles out when emitter ends, bit1 loop (restart after loopWait), bit2 no quality cut, bit3 use unit dir, 0x100/0x200/0x400/0x800 re-randomise per cycle, 0x1000000 sphere cull, 0x2000000 box cull'),
    0x1E4: ('2H', 'loopWait', 'frames before restart base, rand'),
    0x1E8: ('f', 'f1E8', '!=0 -> extra emit step (?)'),
    0x1EC: ('f', 'cullRadius', 'emitter visibility sphere radius'),
    0x1F0: ('3f', 'cullMin', 'visibility box min (relative)'),
    0x200: ('3f', 'cullMax', 'visibility box max (relative)'),
}

# Prefix shared by the sprite-like types (0,1,2,3,0xC,0xD,0x11,0x12,0x13-0x15,0x17).
DRAW_PREFIX = {
    0x000: ('B', 'pass', 'draw layer mask -> inst+0x1da'),
    0x001: ('B', 'layer', 'render-target layer 0..3 -> sPrimitive target set 9/0xF/0xB/7 (FUN_00493170); NOT the blend'),
    0x002: ('B', 'flags02', 'bit0 alt drawer (+0x1A/+0x16 types), 0x40 history buffer'),
    0x003: ('B', 'flags03', 'high nibble = light emission type'),
    0x004: ('hex', 'flags04', '0x200, 0x400 (3rd-texture params), 0x40000, 0x100000, 0x200000 (orientation)'),
    0x008: ('I', 'u08', '-> inst+0x1e8'),
    0x00C: ('i', 'depthBias', 'packed into vertex with shaderParam (guess: depth offset)'),
    0x010: ('hex', 'flags10', 'byte 0x12 low nibble = BLEND index (BLEND_MODES); bits20-23 colour/light modulation; byte 0x13 low nibble = trail/history mode'),
    0x018: ('2f', 'shaderParam', 'base, rand, clamp 0..127, x256 into vertex (unknown meaning)'),
    0x020: ('2f', 'size', 'base, rand (x emitter instScale)'),
    0x028: ('2f', 'sizeVel', 'size change per frame base, rand'),
    0x030: ('I', 'shaderParamCurve', 'curve offset'),
    0x034: ('I', 'sizeCurve', 'curve offset'),
    0x038: ('I', 'u38', '?'),
    0x03C: ('f', 'sizeVelMul', 'sizeVel *= this each frame'),
    0x040: ('H', 'colourMode', 'low nibble !=0: random lerp colour0..colour1, 0x10 per channel; 0x100 frame curve mode'),
    0x042: ('H', 'colourCurve', 'curve offset (RGBA keys)'),
    0x044: ('H', 'frameCurve', 'curve offset'),
    0x048: ('hex', 'colour0', 'RGBA bytes (R low byte)'),
    0x04C: ('hex', 'colour1', 'RGBA'),
    0x050: ('hex16', 'animFlags', 'bit0 animate, 1 loop, 2 reverse, 3 die at end, 0x100 flipU, 0x200 flipV, 0x400 rnd flipU, 0x800 rnd flipV, 0x1000 rotate UV'),
    0x052: ('2B', 'pattern', 'rEffectAnim pattern base, rand'),
    0x054: ('2H', 'startFrame', 'base, rand'),
    0x058: ('f', 'frameSpeed', 'frames per tick'),
    0x05C: ('f', 'frameMax', 'clamp for curve-driven frame'),
    0x060: ('2I', 'u60', '? (0x80,0x80 typical)'),
    0x068: ('2H', 'tex2Param', 'x0.001 -> shader const (3rd texture)'),
    0x06C: ('f', 'tex2Param3', '-> shader const'),
    0x070: ('s64', 'tex0', 'rTexture'),
    0x0B0: ('s64', 'tex1', 'rTexture'),
    0x0F0: ('s64', 'tex2', 'rTexture'),
    0x130: ('s64', 'anim', 'rEffectAnim (UV frames)'),
}
TYPE0 = dict(DRAW_PREFIX)
TYPE0.update({
    0x170: ('2f', 'angle', 'initial angle base, rand (radians)'),
    0x178: ('2f', 'angleVel', 'angular speed base, rand'),
    0x180: ('2f', 'v180', 'value 0..15.94 base, rand (vertex 4.4 fixed; guess: stretch/intensity)'),
    0x188: ('2f', 'v180Vel', 'per frame change'),
    0x190: ('f', 'angleVelMul', 'angleVel *= this per frame'),
    0x194: ('I', 'angleRandSign', '!=0: random sign of angleVel'),
    0x198: ('I', 'angleCurve', 'curve offset'),
    0x19C: ('I', 'u19C', ''),
})
TYPE2 = dict(DRAW_PREFIX)
TYPE2.update({
    0x170: ('6f', 'rot', 'initial rotation x,y,z (base,rand) radians'),
    0x188: ('6f', 'rotVel', 'rotation speed x,y,z (base,rand) (needs orient bit28)'),
    0x1A0: ('hex', 'orient', 'bits0-3 ?, 4-7 align sub-mode, 8-11 orientation mode (6 = emitter axes), 0x1000/2000/4000 reset rot x/y/z, bit28 rotVel on, bit29 random sign'),
    0x1A4: ('f', 'rotVelMul', 'rotVel *= this per frame'),
    0x1A8: ('I', 'uvScroll', 'block offset of UV scroll data (used when no rEffectAnim) (?)'),
    0x1AC: ('I', 'rotCurve', 'curve offset'),
    0x1B0: ('I', 'scaleXCurve', ''),
    0x1B4: ('I', 'scaleYCurve', ''),
    0x1C0: ('2f', 'scaleX', 'quad width scale base, rand'),
    0x1C8: ('2f', 'scaleY', 'quad height scale base, rand'),
    0x1D0: ('2f', 'scaleXVel', 'per frame'),
    0x1D8: ('2f', 'scaleYVel', 'per frame'),
    0x1E0: ('4f', 'f1E0', '? (1,1,1,1 typical)'),
})
TYPE5 = {o: DRAW_PREFIX[o] for o in DRAW_PREFIX if o < 0x50}   # Puff 2026-11-24: model particles (init 0x005C4BC0)
TYPE5.update({
    0x050: ('s64', 'model', 'rModel path'),
    0x090: ('6f', 'scaleXYZ', 'per-axis scale (base, rand) x 3'),
    0x0A8: ('6f', 'scaleXYZVel', 'per frame'),
    0x0C0: ('6f', 'angles', 'radians (base, rand) x 3'),
    0x0D8: ('6f', 'angleVel', 'per frame, used when 0xFC bit 24 (bit 25 random sign)'),
    0x0F0: ('hex', 'meshGroup', 'bits 0-3 / 4-7 order / basis, 12-21 mesh group base, 22-31 group rand'),
    0x0F4: ('f', 'groupMax', 'clamp for a curve-chosen group'),
    0x0FC: ('hex', 'flagsFC', 'bit 24 angle speed on, bit 25 random sign, bit 26 camera distance'),
})
TYPE10 = {   # Puff 2026-11-24: point / spot light per particle (init 0x005C7B70, light 0x005F14C0)
    0x008: ('hex', 'lightGroup', 'uLight mGroup'),
    0x018: ('2f', 'brightness', 'colour = RGB * A * brightness / 65025'),
    0x020: ('2f', 'scale', 'base, rand'), 0x028: ('2f', 'scaleVel', ''),
    0x040: ('hex', 'lightAttr', 'low byte -> uLight mAttr (| 0x40)'),
    0x044: ('2B', 'colourMode', 'low nibble random lerp, 0x10 per channel; byte 0x45 low nibble 1 = spot light'),
    0x048: ('hex', 'colour0', 'RGBA'), 0x04C: ('hex', 'colour1', 'RGBA'),
    0x050: ('2f', 'start', 'mStart = start * scale (cm)'), 0x058: ('2f', 'startVel', ''),
    0x060: ('2f', 'end', 'mEnd = end * scale (cm)'), 0x068: ('2f', 'endVel', ''),
}
ENVELOPE = {  # kinds 1 (alpha) / 2 (RGB)
    0x0: ('2H', 'fadeIn', 'frames base, rand'),
    0x4: ('2H', 'hold', 'frames base, rand (0 = skip)'),
    0x8: ('2H', 'fadeOut', 'frames base, rand; particle dies after fade out'),
    0xC: ('2H', 'flags', 'u16 ?, u16 bit0 hold-until-emitter-end'),
}
MOTION_HDR = {
    0x00: ('hex', 'flags', 'bits0-1 collision (1 = collide, 3 = dead), bit1 -> scale gravity by emitter Y, 0x08/0x20 bounce, bit31 ?'),
    0x04: ('hex', 'flags2', 'low byte: 1 = wind on (0xE weather wind); bits 8-11 base axis (0+X,1-X,2+Y,3-Y,4/6+Z,5-Z); bits 12-15 euler order'),
    0x08: ('2f', 'wind', 'wind influence base, rand: pos += unit.mWindForceVec(+0x200) * this per frame (uEffect::vfunc_50 0x005eea90 / 0x00ddc3a0)'),
}
MOTION1 = dict(MOTION_HDR)
MOTION1.update({
    0x10: ('6f', 'dir', 'velocity direction x,y,z (base,rand) in emitter space'),
    0x28: ('2f', 'speed', 'base, rand'),
    0x30: ('2f', 'gravity', 'base, rand (x uEffect mGravityCoef); +down'),
    0x38: ('2H', 'dirCurve/speedCurve', 'curve offsets'),
    0x40: ('2f', 'accel', 'acceleration along dir base, rand'),
    0x48: ('2H', 'bounces', 'base, rand'),
})
# Type 8 (simple camera-facing sprite, no rotation; area0_snow2 weather snow). Block 0xE0. Init FUN_005c7130, update FUN_005e1af0.
TYPE8 = {o: DRAW_PREFIX[o] for o in DRAW_PREFIX if o < 0x60}
TYPE8.update({
    0x052: ('2B', 'pattern', 'pattern (rand byte unused by type 8)'),
    0x060: ('s64', 'anim', 'rEffectAnim'),
    0x0A0: ('s64', 'tex0', 'rTexture'),
})
# Motion kind 2 (0x50): like kind 1 but 0x40 is a per-frame DAMPING factor (vel *= d, speed *= d), no accel. FUN_005bcbe0 / FUN_005ea9e0.
MOTION2 = dict(MOTION1)
MOTION2[0x40] = ('2f', 'damping', 'velocity multiplier per frame base, rand (LP1 vel *= d)')
DRAW_TABLES = {0: TYPE0, 2: TYPE2, 5: TYPE5, 8: TYPE8, 1: DRAW_PREFIX, 3: DRAW_PREFIX, 0xC: DRAW_PREFIX, 0xD: DRAW_PREFIX,
               10: TYPE10}   # Puff 2026-11-24: + 10
# Puff 2026-11-24: kind 1 history mode 1 (draw byte 0x170 = 1, 0x005CD6E0 / 0x005D0F60): parameter block at +0x1B0
# (0x70: scale x/y/z pairs, scale speed pairs, angle pairs, angle speed pairs, +0x60 flags (bits 4-7 / 8-11 order / basis,
# 0x1000 angle speed, 0x2000 random sign), +0x68 / +0x6C curve offsets), then draw byte 0x171 points (vec4) at +0x220

# Blend index (draw byte 0x12 low nibble -> prim dword0 bits 5..; sPrimitive::vfunc_18 0x00675690 picks cBlendState
# handle at sPrimitive+0x128+i*4, +14 = colour-write-RGB-only variant). Descs read from Lp2Shader_11.mfx.
BLEND_MODES = {
    0: ('BSBlendAddAlpha', 'SRC_ALPHA, ONE, ADD (additive by alpha)'),
    1: ('BSBlendBlendAlpha', 'SRC_ALPHA, INV_SRC_ALPHA, ADD (normal alpha)'),
    2: ('BSBlendAddColor', 'SRC_COLOR, ONE, ADD'),
    3: ('BSBlendBlendColor', 'SRC_COLOR, INV_SRC_ALPHA, ADD'),
    4: ('BSBlendAdd', 'ONE, ONE, ADD'),
    5: ('BSBlendRevSubAlpha', 'SRC_ALPHA, ONE, REV_SUBTRACT (dst - src*a, darkens)'),
    6: ('BSBlendRevSubBlendAlpha', 'SRC_ALPHA, INV_SRC_ALPHA, REV_SUBTRACT'),
    7: ('BSBlendRevSubColor', 'SRC_COLOR, ONE, REV_SUBTRACT'),
    8: ('BSBlendRevSubBlendColor', 'SRC_COLOR, INV_SRC_ALPHA, REV_SUBTRACT'),
    9: ('BSBlendRevSub', 'ONE, ONE, REV_SUBTRACT'),
    10: ('BSBlendMinAlpha', 'SRC_ALPHA, ONE, MIN'),
    11: ('BSBlendMaxAlpha', 'SRC_ALPHA, ONE, MAX'),
    12: ('BSBlendAddDestColor', 'DEST_COLOR, ONE, ADD'),
    13: ('BSBlendBlendAddDestColor', 'DEST_COLOR, INV_SRC_ALPHA, ADD'),
}



def _read(fmt, b, o):
    if fmt == 's64':
        return b[o:o + 64].split(b'\0')[0].decode('latin1')
    if fmt == 'hex':
        return hex(struct.unpack_from('<I', b, o)[0])
    if fmt == 'hex16':
        return hex(struct.unpack_from('<H', b, o)[0])
    v = struct.unpack_from('<' + fmt, b, o)
    if len(v) == 1:
        v = v[0]
    if isinstance(v, float):
        v = round(v, 5)
    elif isinstance(v, tuple):
        v = tuple(round(x, 5) if isinstance(x, float) else x for x in v)
    return v


def named(table, blk):
    out = collections.OrderedDict()
    for o in sorted(table):
        fmt, name, _ = table[o]
        if o < len(blk):
            try:
                out[name] = _read(fmt, blk, o)
            except struct.error:
                pass
    return out


class Element:
    def __init__(self, kinds, blocks, offs=None):
        self.kinds = kinds      # [common, type, env, motion]
        self.blocks = blocks    # bytes or None
        self.offs = offs        # original body offsets (parse only); used to keep layout


def parse(path_or_bytes):
    d = path_or_bytes if isinstance(path_or_bytes, bytes) else open(path_or_bytes, 'rb').read()
    magic, ver, size, n, lc, lm, fps, z = struct.unpack_from('<4I2IfI', d, 0)
    assert magic == MAGIC and ver == VERSION, 'not EFL v0x20090611'
    body = d[0x20:0x20 + size]
    recs = [struct.unpack_from('<4I', body, i * 16) for i in range(n)]
    offs = sorted({r >> 8 for rr in recs for r in rr if r >> 8} | {x >> 8 for x in (lc, lm) if x >> 8} | {len(body)})
    def blk(r):
        o = r >> 8
        if not o:
            return None
        e = next(a for a in offs if a > o)
        return body[o:e]
    els = [Element([r & 0xff for r in rr], [blk(r) for r in rr], [r >> 8 for r in rr]) for rr in recs]
    hdr = dict(fps=fps, listCommon=(lc & 0xff, blk(lc), lc >> 8), listMotion=(lm & 0xff, blk(lm), lm >> 8))
    return hdr, els


def describe(el):
    c, t, e, m = el.blocks
    ck, tk, ek, mk = el.kinds
    out = {'kinds': dict(common=ck, type=tk, env=ek, motion=mk)}
    if c: out['common'] = named(COMMON, c)
    if t:
        out['drawSize'] = hex(len(t))
        if tk in DRAW_TABLES:
            out['draw'] = named(DRAW_TABLES[tk], t)
            if 0x12 in DRAW_TABLES[tk] or 0x10 in DRAW_TABLES[tk]:
                out['draw']['blendMode'] = BLEND_MODES.get(t[0x12] & 0xf, ('?',))[0]
        else: out['draw'] = {'raw': t[:0x40].hex()}
    if e: out['env'] = named(ENVELOPE, e)
    if m: out['motion'] = named(MOTION1 if mk == 1 else MOTION2 if mk == 2 else MOTION_HDR, m); out['motionSize'] = hex(len(m))
    return out


def build(elements, fps=30.0, list_common=None, list_motion=None):
    """elements: list of Element (blocks = bytes incl. trailing curves, or None).
    list_common / list_motion: (kind, bytes) or None. Identical blocks are stored once
    (the game's files share blocks the same way). Blocks of parsed elements keep their
    original order, so parse()+build() rebuilds Capcom files byte-for-byte.
    Returns EFL bytes."""
    n = len(elements)
    items = []  # (sortkey, bytes)
    for i, el in enumerate(elements):
        for j, b in enumerate(el.blocks):
            if b:
                key = el.offs[j] if el.offs else 1 << 30 | (i * 4 + j)
                items.append((key, b))
    extra = [x for x in (list_common, list_motion) if x]
    for x in extra:
        items.append((x[2] if len(x) > 2 else 1 << 31, x[1]))
    body = bytearray(n * 16)
    placed = {}
    for key, b in sorted(items, key=lambda t: t[0]):
        k = (key, b) if key < 1 << 30 else b
        if k in placed or b in placed:
            placed.setdefault(k, placed.get(b)); continue
        while len(body) % 16: body.append(0)
        placed[k] = placed[b] = len(body); body.extend(b)
    while len(body) % 16: body.append(0)
    def ref(key, b, kind):
        if not b: return kind & 0xff
        k = (key, b) if key < 1 << 30 else b
        return placed.get(k, placed[b]) << 8 | (kind & 0xff)
    for i, el in enumerate(elements):
        r = [ref(el.offs[j] if el.offs else 1 << 30, b, k) for j, (k, b) in enumerate(zip(el.kinds, el.blocks))]
        struct.pack_into('<4I', body, i * 16, *r)
    lc = ref(list_common[2] if list_common and len(list_common) > 2 else 1 << 31, list_common[1], list_common[0]) if list_common else 0
    lm = ref(list_motion[2] if list_motion and len(list_motion) > 2 else 1 << 31, list_motion[1], list_motion[0]) if list_motion else 0
    return struct.pack('<4I2IfI', MAGIC, VERSION, len(body), n, lc, lm, fps, 0) + bytes(body)


def setf(blk, off, fmt, *vals):
    """Patch a field in a block (bytearray)."""
    if fmt == 's64':
        s = vals[0].encode('latin1')[:63]
        blk[off:off + 64] = s + b'\0' * (64 - len(s))
    else:
        struct.pack_into('<' + fmt, blk, off, *vals)


def dump(path, f=sys.stdout):
    hdr, els = parse(path)
    print('== %s  fps=%s elements=%d listCommon=%s' % (path, hdr['fps'], len(els), hdr['listCommon'][0]), file=f)
    for i, el in enumerate(els):
        d = describe(el)
        print(' [%d] kinds %s drawSize %s motionSize %s' % (i, d['kinds'], d.get('drawSize'), d.get('motionSize')), file=f)
        for sec in ('common', 'draw', 'env', 'motion'):
            if sec in d:
                items = ['%s=%s' % (k, v) for k, v in d[sec].items() if v not in ('', 0, '0x0', (0, 0), (0.0, 0.0))]
                print('   %s: %s' % (sec, '; '.join(items)), file=f)


def roundtrip_ok(path):
    d = open(path, 'rb').read()
    hdr, els = parse(d)
    lc = hdr['listCommon'] if hdr['listCommon'][1] else None
    lm = hdr['listMotion'] if hdr['listMotion'][1] else None
    return build(els, hdr['fps'], lc, lm) == d[:0x20 + struct.unpack_from('<I', d, 8)[0]]


def survey(out, roots):
    files = []
    for r in roots:
        files += glob.glob(os.path.join(r, '**', '*.efl'), recursive=True)
    st = collections.defaultdict(collections.Counter)
    with open(out, 'w', encoding='utf-8') as f:
        rt = 0
        for p in sorted(files):
            try:
                hdr, els = parse(p)
            except Exception as ex:
                print('ERR', p, ex, file=f); continue
            rt += roundtrip_ok(p)
            for el in els:
                ck, tk, ek, mk = el.kinds
                st['kinds(c,t,e,m)'][tuple(el.kinds)] += 1
                c, t, e, m = el.blocks
                if c:
                    cd = named(COMMON, c)
                    st['shapeKind'][cd['shapeKind']] += 1
                    st['posMode'][(int(cd['attach'], 16) >> 4) & 0xf] += 1
                    st['loop flags1E0&3'][int(cd['flags1E0'], 16) & 3] += 1
                    st['cycles(kind2)'][(ck, cd['cycles'][0])] += 1
                if t and tk in (0, 1, 2, 3):
                    td = named(DRAW_PREFIX, t)
                    st['blend index by type'][(tk, BLEND_MODES.get(t[0x12] & 0xf, ('?',))[0])] += 1
                    st['layer by type'][(tk, td['layer'])] += 1
                if t:
                    st['drawSize by type'][(tk, len(t))] += 1
                if m:
                    st['motionSize by kind'][(mk, len(m))] += 1
        print('files %d, byte-exact rebuilds %d' % (len(files), rt), file=f)
        for k, c in st.items():
            print('%s: %s' % (k, c.most_common(25)), file=f)
        print(file=f)
        focus = [p for p in files if ('efl_SCR' in p and 'ep0' in p) or 'd020' in p]
        for p in sorted(focus):
            dump(p, f)


if __name__ == '__main__':
    import safeargs
    safeargs.check(__doc__)
    if sys.argv[1] == '--survey':
        survey(sys.argv[2], sys.argv[3:])
    else:
        for p in sys.argv[1:]:
            dump(p)
