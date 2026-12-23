"""LP1 rEffectSetDataList (.esl) / rEffectAnimation (.efa) field tables + printer.

Field meanings come from LostPlanetDX10.exe (decoded by Flake's helpers 2026-11-03 (notes/engine/effects.md)).
Confidence tags in notes:  [C] confirmed from code,  [L] likely,  [G] guess,  [?] unknown.

Units: frames/ticks are effect ticks at 30 Hz (sPlanetEffect base fps 30.0, 0x007BC4E0),
distances in cm, angles in s16 units where 4096 = 360 deg unless noted.

usage: python lp1_esl.py file.esl [...]      (prints every instance/element with named fields)
       python lp1_esl.py file.efa
"""
import struct, sys, os, glob

TYPE_SIZE = [0x140, 0x150, 0x170, 0x130, 0xD0, 0x160, 0x1A0, 0x130, 0xD0, 0x140, 0x1C0, 0x100, 0x160, 0x170, 0x180, 0x100]  # 0x00C4C580
FADE_SIZE = [0, 0x10, 0x10, 0x10, 0x10, 0]                       # 0x00C4C17C  (b1 kind)
MOTION_SIZE = [0, 0x30, 0xD0, 0x30, 0xD0, 0x90, 0x30, 0x80, 0x130, 0xD0, 0x120]  # 0x00C4C554 (b2 kind)
D3DBLEND = {1: 'ZERO', 2: 'ONE', 3: 'SRCCOLOR', 4: 'INVSRCCOLOR', 5: 'SRCALPHA', 6: 'INVSRCALPHA', 7: 'DESTALPHA',
            8: 'INVDESTALPHA', 9: 'DESTCOLOR', 10: 'INVDESTCOLOR', 11: 'SRCALPHASAT'}
D3DBLENDOP = {1: 'ADD', 2: 'SUBTRACT', 3: 'REVSUBTRACT', 4: 'MIN', 5: 'MAX'}
SHAPES = {0: 'box (seq t on X)', 1: 'cylinder around Y', 2: 'sphere', 3: 'cylinder around X', 4: 'cylinder around Z',
          5: 'box (seq t on Y)', 6: 'box (seq t on Z)', 7: 'sphere (alt)'}
AXES = {0: '+X', 1: '-X', 2: '+Y', 3: '-Y', 4: '+Z', 5: '-Z', 6: '+Z'}

# ---------------------------------------------------------------- tables: offset -> (fmt, name, note)
FILE_HEADER = {
    0x00: ('4s', 'magic', "'ESL\\0' [C]"),
    0x04: ('I', 'version', '0x20060714 [C]'),
    0x08: ('I', 'nInstances', 'instance records (0x40 each) [C]'),
    0x0C: ('B', 'setMotionKind0', 'size of set motion block 0 via 0x00C4C554 [C 0x00494210]'),
    0x0D: ('B', 'setMotionKind1', 'size of set motion block 1 [C]'),
    0x0E: ('B', 'generatorFlag', '!=0: ScrList mType 4 spawns uPlanetEffectGenerator, else uPlanetEffectField [C 0x00679A70]'),
    0x10: ('I', 'setOff', 'body offset of the 0xB0 set header [C]'),
    0x14: ('I', 'setCurveSize', 'bytes of the set curve block after the set motion blocks [C 0x00494210]'),
}

INSTANCE = {   # 0x40, body + i*0x40   (0x004D8390, 0x004D7EB0, 0x00509210)
    0x00: ('I', 'elemOff', 'element offset in body [C]'),
    0x04: ('i', 'groupNo', 'only spawned when unit mGroupNo matches (-1 any) [C 0x004D7EB0]'),
    0x08: ('i', 'materialNo', 'only spawned when unit mMaterialNo matches (-1 any) [C]'),
    0x0C: ('i', 'jointNo', 'owner model joint to attach to (byte used) [L 0x00509210]'),
    0x10: ('B', 'coordMode', 'bits0-2; 1 = world (owner rotation not applied) [L]'),
    0x11: ('B', 'baseAxis', 'emitter forward axis 0..5 (+X,-X,+Y,-Y,+Z,-Z), 6 = owner direction [L 0x00509210/0x004CF350]'),
    0x14: ('h', 'delay', 'start delay ticks [C 0x004D8390 -> 0x004D9150]'),
    0x16: ('H', 'delayRand', '+ rand(0..n) ticks [C]'),
    0x18: ('i', 'seed', 'random seed, -1 = element seed [C]'),
    0x20: ('3f', 'pos', 'position offset cm (scenery sets: world position) [C]'),
    0x30: ('3f', 'rot', 'rotation radians (euler; order = motion block +0xD) [C 0x004DB0D0]'),
}

ELEM_COMMON = {   # shared by every element type (0x00..0xFF)
    0x00: ('B', 'type', 'draw type 0..15 [C]'),
    0x01: ('B', 'fadeKind', '0 none, 1 alpha fade, 2 RGB fade (additive), 3/4 = 1/2 driven by curve; block 0x10 [C 0x004EC690/0x004E3440]'),
    0x02: ('B', 'motionKind', '0 static, 1 velocity+gravity, 2 = 1+collision, 3 damped+accel. gravity, 4 = 3+collision, 5..10 other [C]'),
    0x03: ('B', 'drawLayer', 'pass: 0->6, 1->10, 2->7 (6 in one mode), 3->5 [C 0x004D86F0; meaning of passes G]'),
    0x04: ('B', 'typeCurves', '1 = type params use the curve block (bigger particle state) [C 0x004D8390/0x004D85C0]'),
    0x06: ('B', 'motionCurves', '1 = motion params use the curve block [C 0x004DB0D0]'),
    0x07: ('B', 'unitFlags', "OR'd into unit byte +6 (1/3) [? 0x004D85C0]"),
    0x08: ('i', 'seed', 'random seed (-1 random) [C 0x004D8390]'),
    0x0C: ('B', 'nPoints', 'point records (0x10) after the motion block; type 0 uses point[0] as emitter offset [C]'),
    0x0D: ('B', 'trailSegs', 'types 1/3/4/6/13: trail segments per particle (x0x40) [C 0x00508ED0]'),
    0x0E: ('H', 'maxParticles', 'particle pool size [C 0x00508750]'),
    0x10: ('6f', 'shapeParams', 'per axis (base, range) or radius pairs; see shape [C 0x004EC970]'),
    0x28: ('B', 'shape', 'emitter shape (SHAPES) [C 0x004EC970]'),
    0x29: ('B', 'emitBasis', '6 = identity (no instance rotation) else axis [L 0x00509210]'),
    0x2A: ('B', 'dirMode', '0 motion axis only, 1 radial outward from shape centre, 2 inward [C 0x004ED940]'),
    0x2B: ('B', 'dirFlags', 'bit1 = add emitter direction to spawn dir; bit0 -> group flag 8 [C/?]'),
    0x2C: ('H', 'seqCount', '!=0: shape parameter t = (index mod n)/n (even spacing), else random [C]'),
    0x30: ('64s', 'stripPath', 'rEffectStrip (path emitter); empty = shape emitter [C 0x00493AC0]'),
    0x70: ('B', 'stripLine', 'strip line index [C 0x004EE1E0]'),
    0x71: ('B', 'stripMode', 'strip emit mode 0..4 [C 0x004D2FA0]'),
    0x72: ('B', 'stripFlags', '0x20 random line, 0x01 sequential, 0x02 reverse sequential, 0x04 zero direction [C]'),
    0x73: ('B', 'b73', '[?] (6 in 98%)'),
    0x74: ('h', 'depthOffset', 'per-vertex s16 (z bias toward camera, cm?) [G 0x00449080]'),
    0x76: ('H', 'fixedSortDepth', 'sort depth when renderFlags&0x20 [C 0x004F1A40]'),
    0x78: ('I', 'renderFlags', 'see findings: 0x20 fixed depth, 0x80 depth-test off(G), 0x400/0x800/0x1000 shader variants [C/L 0x004D89A0]'),
    0x7C: ('f', 'f7C', '[?] 220..8000 (cull/bounding radius cm? G)'),
    0x80: ('2H', 'countPerTick', '(base, rand) particles per tick while emitting [C 0x004D9150]'),
    0x84: ('2H', 'loops', '(base, rand) emit cycles, 0 = forever [C]'),
    0x88: ('2H', 'emitTicks', '(base, rand) emitting ticks per cycle [C 0x005087E0]'),
    0x8C: ('2H', 'waitTicks', '(base, rand) pause ticks between cycles [C 0x005088B0]'),
    0x90: ('f', 'emitRamp', '!=0: emit ticks grow by this per cycle, clamped to base+rand [C]'),
    0x94: ('f', 'waitRamp', 'same for wait [C]'),
    0x98: ('I', 'curveSize', 'bytes of the curve block after the textures [C 0x004D8390]'),
    0x9C: ('I', 'extra2Size', 'bytes of a second extra block (always 0) [C]'),
    0xA0: ('4B', 'colorA', 'B,G,R,A [C 0x004E31D0 / swizzle in 0x00449080]'),
    0xA4: ('4B', 'colorB', 'B,G,R,A; colour = lerp(B, A, rand) on masked channels [C]'),
    0xA8: ('B', 'colorRandMask', '1 R, 2 G, 4 B, 8 A, 0x10 independent random per channel [C]'),
    0xA9: ('B', 'ownerTint', '0 none, 2 replace RGB with owner colour, 3/4 blend to owner colour [C 0x008FFA00]'),
    0xAA: ('H', 'localSpace', '!=0: particles drawn in emitter space (follow emitter rotation) [L 0x004F1A40/0x004EF3E0]'),
    0xAC: ('B', 'srcBlend', 'D3DBLEND = v+1 [C 0x004573B0 + 0x004D6270]'),
    0xAD: ('B', 'dstBlend', 'D3DBLEND = v+1 (1 -> ONE additive, 5 -> INVSRCALPHA) [C]'),
    0xAE: ('B', 'blendOp', 'D3DBLENDOP = v+1 [C]'),
    0xAF: ('B', 'softDepth', 'per-vertex byte; !=0 selects soft technique 2/5/6 (soft-particle fade distance? G) [C/G 0x004564B0]'),
    0xB0: ('B', 'nTextures', 'texture records (0xC0 = 3 rTexture paths) [C 0x00493660]'),
    0xB2: ('B', 'windMode', '1 add unit wind*k to position, 2 steer velocity to unit wind by k, other = none [C 0x004EDBC0]'),
    0xB3: ('B', 'sizeMode', '0 static random size, !=0 recomputed per tick [L 0x004E6CD0]'),
    0xB4: ('2h', 'sizeModeParam', '(base, +-rand) used by sizeMode!=0 [L]'),
    0xB8: ('f', 'brightness', 'RGB multiplier (VS: rgb *= v2.w*128 = this; XfPrim VS) - NOT a size [C 0x004DDEC0 + XfPrim.bfx]'),
    0xBC: ('f', 'brightnessRand', '+- random [C]'),
    0xC0: ('64s', 'animPath', 'rEffectAnimation (.efa) for types 0,1,2,3,6,9,12,13,14 [C 0x00493AC0]'),
}

TYPE0 = {   # sprite particles; init 0x004DDEC0, tick 0x004E6CD0, draw 0x004F1BB0
    0x100: ('2f', 'uvScale', '1/1024 in 99.9% [G texel->UV]'),
    0x110: ('2B', 'animSeq', '(base, rand) .efa sequence index [C]'),
    0x112: ('2B', 'animStart', '(base, rand) start frame inside the sequence [C]'),
    0x114: ('B', 'spriteFlags', '0x80 animate, 0x01 play reverse, 0x02 swap U/V (rot 90), 0x04 flip U, 0x08 flip V [C 0x004D18B0/0x004D6270]'),
    0x115: ('B', 'spriteRandMask', 'randomise: 1->0x80, 2->0x01, 4->0x04, 8->0x08 [C 0x004E3100]'),
    0x116: ('B', 'animSeqMax', 'clamp for curve-chosen sequence [C]'),
    0x118: ('2h', 'rot', '(base, +-rand) initial roll, 4096 = 360 [C]'),
    0x11C: ('2h', 'rotSpeed', '(base, +-rand) roll per tick [C]'),
    0x120: ('2f', 'scale', '(base, +-rand) world size: halfH = scale*rect.h/2 cm, halfW = scale*aspect*rect.w/2 cm; <0 -> 0 [C VS]'),
    0x128: ('2f', 'scaleSpeed', '(base, +-rand) scale change per tick; dies at scale<=0 [C]'),
    0x130: ('2f', 'aspect', '(base, +-rand) width stretch (byte = x*16, max 15.94): halfW *= aspect [C VS]'),
    0x138: ('2f', 'aspectSpeed', '(base, +-rand) per tick; dies at <=0 [C]'),
}

TYPE1 = {   # trails / ribbons (0x150); init 0x004DE910 (anim/flip fields same as TYPE0 0x110..0x116)
    0x110: ('2B', 'animSeq', '[C]'), 0x112: ('2B', 'animStart', '[C]'), 0x114: ('B', 'spriteFlags', '[C]'),
    0x115: ('B', 'spriteRandMask', '[C]'), 0x116: ('B', 'animSeqMax', '[C]'),
    0x120: ('B', 'tailColorOn', '!=0: tail colour from +0x128/+0x12C (same mask +0xA8), else tail = head [C]'),
    0x124: ('B', 'tailWidthOn', '!=0: tail width/speed from +0x138/+0x148, else = head [C]'),
    0x128: ('4B', 'tailColorA', 'BGRA [C]'), 0x12C: ('4B', 'tailColorB', 'BGRA [C]'),
    0x130: ('2f', 'headWidth', '(base, +-) [C]'), 0x138: ('2f', 'tailWidth', '(base, +-) [C]'),
    0x140: ('2f', 'headWidthSpeed', 'per tick [C]'), 0x148: ('2f', 'tailWidthSpeed', 'per tick [C]'),
    # +0xB1 (header) = trail build mode 0/1/2 (0x004E3500 / 0x004E3730 / 0x004E3920); type 6 uses 0x004E3FF0; segments = +0x0D
}

TYPE2 = {   # oriented 3D quads (0x170); init 0x004DF380; also footprint marks (uPlanetEffectMark)
    0x110: ('2B', 'animSeq', '[C]'), 0x112: ('2B', 'animStart', '[C]'), 0x114: ('B', 'spriteFlags', '[C]'),
    0x115: ('B', 'spriteRandMask', '[C]'), 0x116: ('B', 'animSeqMax', '[C]'),
    0x120: ('2f', 'width', '(base, +-) HALF width W cm (see pivot) [C 0x004F1140]'),
    0x128: ('2f', 'height', '(base, +-) HALF height H cm [C]'),
    0x130: ('2f', 'widthSpeed', 'per tick [C]'), 0x138: ('2f', 'heightSpeed', 'per tick [C]'),
    0x140: ('6h', 'angles', '3x (base, +-rand) s16, 4096=360: initial orientation [C]'),
    0x14C: ('B', 'plane', 'quad plane: 0/1 YZ (normal X), 2/3 XZ (normal Y, flat on ground), 4/5/6 XY (normal Z); odd = mirrored [C 0x004F1140]'),
    0x14D: ('B', 'rotOrder', 'euler order for angles/spin [C]'),
    0x14F: ('B', 'useEmitterRot', 'post pass 0x004EF3E0 [L]'),
    0x15C: ('B', 'pivot', '0 centred (x=+-W, y=+-H); 1 x -2W..0 y -2H..0; 2 x 0..2W y -2H..0; 4 x 0..2W y 0..2H; 5 x +-W y -2H..0; 6 x +-W y 0..2H; 7 x -2W..0 y +-H; 8 x 0..2W y +-H [C]'),
    0x160: ('4f', 'cornerScale', 'per-corner multipliers (1.0 in all data) [C]'),
    0x150: ('6h', 'spin', '3x (base, +-rand) s16 per tick [C]'),
}

TYPE5 = {   # rModel particles (partial; 0x004E09D0)
    0xC0: ('2f', 'scale', '(base,+-) uniform scale; <0 -> 0 [C]'), 0xC8: ('2f', 'scaleSpeed', 'per tick [C]'),
    0xD0: ('2f', 'scaleX', '(base,+-) x uniform [C]'), 0xD8: ('2f', 'scaleXSpeed', '[C]'),
    0xE0: ('2f', 'scaleY', '[C]'), 0xE8: ('2f', 'scaleYSpeed', '[C]'),
    0xF0: ('2f', 'scaleZ', '[C]'), 0xF8: ('2f', 'scaleZSpeed', '[C]'),
    0x100: ('6h', 'angles', '3x (base, +-rand) s16 initial rotation [C]'),
    0x110: ('6h', 'spin', '3x (base, +-rand) s16 per tick [C]'),
    0x11C: ('2B', 'motionNo', '(base, rand) model motion id (searched in the model motion list) [C]'),
    0x120: ('64s', 'modelPath', 'rModel [C 0x00493AC0]'),
    # Puff 2026-11-24: +0x10C axis / +0x10D order of the angle block (motion-header layout, 0x004E50E0); +0x11C is a
    # mesh GROUP id (first mesh of that group in the model's mesh list, 0x004E09D0) -> LP2 kind 5 draw +0xF0
    0x10C: ('B', 'axis', 'angle block base axis [C]'), 0x10D: ('B', 'rotOrder', '[C]'),
}
TYPE15 = {   # Puff 2026-11-24: point light per particle (uPointLight); init 0x004E2B40, light 0x004E65C0 / 0x004F0F10
    0xAA: ('H', 'lightGroup', 'light mGroup (LP1 bits: 2 scenery, 4 squad, 8 Akrid, 16 humans, 64 eyes) [C]'),
    0xC0: ('B', 'lightAttr', 'light mAttr (| 0x40) [C]'),
    0xD0: ('2f', 'start', '(base, +-) mStart = start * scale, cm [C]'), 0xD8: ('2f', 'startSpeed', 'per tick [C]'),
    0xE0: ('2f', 'end', '(base, +-) mEnd = end * scale, cm [C]'), 0xE8: ('2f', 'endSpeed', 'per tick [C]'),
    0xF0: ('2f', 'scale', '(base, +-) [C]'), 0xF8: ('2f', 'scaleSpeed', 'per tick [C]'),
}
TYPE10 = {   # Puff 2026-11-24: parametric 3D mesh (rings x segments); init 0x004E1C90, draw 0x004F6A50 (LP2 kind 6 is its successor)
    0xC0: ('2f', 'scale', '(base, +-) [C]'), 0xC8: ('2f', 'scaleSpeed', '[C]'),
    0xD0: ('2f', 'sizeX', '[C]'), 0xD8: ('2f', 'sizeXSpeed', '[C]'), 0xE0: ('2f', 'sizeY', '[C]'),
    0xE8: ('2f', 'sizeYSpeed', '[C]'), 0xF0: ('2f', 'sizeZ', '[C]'), 0xF8: ('2f', 'sizeZSpeed', '[C]'),
    0x100: ('6h', 'angles', '3 x (base, +-) s16 [C]'), 0x10C: ('B', 'axis', '[C]'), 0x10D: ('B', 'rotOrder', '[C]'),
    0x110: ('6h', 'spin', '[C]'), 0x11C: ('2B', 'animSeq', '[C]'), 0x11E: ('2B', 'animStart', '[C]'),
    0x120: ('64s', 'animPath', 'rEffectAnimation [C]'), 0x160: ('2f', 'uvScale', '[G]'),
    0x168: ('B', 'spriteFlags', '[C]'), 0x169: ('B', 'spriteRandMask', '[C]'), 0x16A: ('B', 'animSeqMax', '[C]'),
    0x16C: ('B', 'drawMode', '0..3: drawers 0x004FE310 / 0x004FF410 / 0x00501800 / 0x00502900 [C]'),
    0x16D: ('B', 'meshAxis', '0 / 1 / 2: which axis the rings run along [C 0x00504CF0]'),
    0x170: ('4B', 'tailColorA', '[C]'), 0x174: ('4B', 'tailColorB', '[C]'), 0x178: ('B', 'tailColorOn', '[C]'),
    0x180: ('H', 'segments', 'around (U) [C]'), 0x184: ('H', 'segFirst', '[C]'), 0x186: ('H', 'segLast', '[C]'),
    0x188: ('H', 'rings', 'along (V) - 1 [C]'), 0x18C: ('H', 'ringFirst', '[C]'), 0x18E: ('H', 'ringLast', '[C]'),
    0x190: ('2f', 'radiusA', '-> particle +0x80 [L]'), 0x198: ('2f', 'radiusA2', '[L]'),
    0x1A0: ('2f', 'lengthA', '-> particle +0x120 [L]'), 0x1A8: ('2f', 'lengthA2', '[L]'),
    0x1B0: ('2f', 'radiusB', '-> particle +0x88 [L]'), 0x1B8: ('2f', 'radiusB2', '[L]'),
}

TYPE12 = dict(TYPE0); TYPE12.update({   # glow sprite with view-cone + distance fade (+ optional occlusion); init 0x004DDEC0, draw 0x004F6B30
    0x140: ('f', 'coneAngle', 'full cone angle (rad): alpha *= 1 - 2*acos(axis.dirToCam)/cone, hidden outside; 0 = off [C]'),
    0x144: ('f', 'fadeDist', 'alpha *= 1 - dist/fadeDist, hidden beyond; 0 = off [C]'),
    0x148: ('B', 'occlusion', '1 = occlusion-tested (PRIM_EX OCCLUSION, needs sEffect+0x8A34) [C]'),
    0x14C: ('f', 'occlusionRadius', 'cm, sent with the position for the occlusion test [L]'),
    0x150: ('16s', 'axisBlock', 'motion-header layout: s16 angX/angY/angZ at +0,+4,+8, axis +0xC, order +0xD -> cone axis [C]'),
})
TYPE14 = dict(TYPE2); TYPE14.update({   # type 2 oriented quad + type 12 style fades; draw 0x004FB4A0
    # cone axis = quad normal (plane +0x14C rotated by angles) [L]
    0x170: ('f', 'coneAngle', '[C]'), 0x174: ('f', 'fadeDist', '[C]'),
    0x178: ('B', 'occlusion', '[C]'), 0x17C: ('f', 'occlusionRadius', '[L]'),
})
TYPE7 = {   # lens flare (screen-space sprites along light->mirror line); init 0x004E1470, draw 0x004F52D0; sub-sprites in the extra2 block
    0x100: ('B', 'nSprites', 'number of 0x20 sub-sprite records in extra2 (+0x9C = n*0x20) [C]'),
    0x104: ('f', 'edgeFade', 'fade when off-screen: width = (W+H)*k/clipW * this [C]'),
    0x110: ('f', 'coneAngle', 'as TYPE12 [C]'), 0x114: ('f', 'fadeDist', 'as TYPE12 [C]'),
    0x118: ('B', 'occlusion', '[C]'), 0x11C: ('f', 'occlusionRadius', '[L]'),
    0x120: ('16s', 'axisBlock', 'light axis (motion-header layout) [C]'),
}
FLARE_SPRITE = {   # 0x20 records in extra2
    0x00: ('4B', 'color', 'BGRA; alpha *= flare fade [C]'),
    0x04: ('B', 'animSeq', '.efa sequence -> first frame rect [C]'),
    0x05: ('B', 'flags', '2 swap U/V, 4 flip U, 8 flip V [C]'),
    0x06: ('h', 'roll', '[C]'),
    0x08: ('f', 'scale', 'screen-space size (2D prim path; halfsize ~ scale*rect/2 px, L) [C/L]'),
    0x0C: ('f', 't', 'position on the line: 0 = light, 1 = point mirrored through screen centre [C]'),
    0x10: ('f', 'f10', '[?] (0 or 1.0)'),
}
TYPE9 = {   # GPU point sprites (sGpuParticle, XfPrimGPU vs+gs); init 0x004E1620, draw 0x004F6450
    0x110: ('2B', 'animSeq', '(base, rand) [C]'), 0x112: ('2B', 'animStart', '(base, rand) [C]'),
    0x114: ('B', 'spriteFlags', '[C]'), 0x115: ('B', 'spriteRandMask', '[C]'), 0x116: ('B', 'animSeqMax', '[C]'),
    0x120: ('I', 'gpuPattern', 'index of the .efa extra record (PatternSize / rows / total / first frame) [C]'),
    0x130: ('2f', 'scale', '(base, +-) <0 -> 0; camera-facing square, no roll, no aspect [C]'),
    0x138: ('2f', 'scaleSpeed', '(base, +-) per tick; dies at <= 0 [C]'),
}

FADE = {   # b1 kind 1/2 (0x10); 0x004DADF0 init, 0x004EC690 tick
    0x0: ('2H', 'fadeIn', '(base, rand) ticks: alpha (or RGB) 0 -> 1 [C]'),
    0x4: ('2H', 'hold', '(base, rand) ticks at 1 [C]'),
    0x8: ('2H', 'fadeOut', '(base, rand) ticks: 1 -> 0, then the particle dies; life = in+hold+out [C]'),
    0xC: ('B', 'holdWhileEmitting', '1: hold lasts while the emitter is alive (max holdMax ticks) [C 0x00508C90]'),
    0xE: ('H', 'holdMax', '[C]'),
}

MOTION_HDR = {   # first 0x10 of motion kinds 1..4 (direction); 0x004DB0D0 / 0x004D6330
    0x0: ('2h', 'angX', '(base, +-rand) 4096 = 360, added to instance rot.x [C]'),
    0x4: ('2h', 'angY', '[C]'),
    0x8: ('2h', 'angZ', '[C]'),
    0xC: ('B', 'axis', 'base direction 0 +X,1 -X,2 +Y,3 -Y,4/6 +Z,5 -Z (rotated by the angles) [C 0x004CF350]'),
    0xD: ('B', 'rotOrder', 'euler order 0..5 (0x00642640..0x00643DF0) [C]'),
    0xE: ('B', 'parentBasis', 'parent matrix selector [L]'),
    0xF: ('B', 'useParent', '1 = also apply owner matrix [L]'),
}
MOTION1 = dict(MOTION_HDR); MOTION1.update({   # kinds 1/2; tick 0x004EA760
    0x10: ('2f', 'speed', '(base, +-rand) cm/tick along direction [C]'),
    0x18: ('2f', 'accel', '(base, +-rand) cm/tick^2 along direction [C]'),
    0x20: ('2f', 'gravity', '(base, +-rand) cm/tick^2 downward (vel.y -= g) [C]'),
    0x28: ('2f', 'windK', '(base, +-rand) wind follow factor (with windMode) [C]'),
})
MOTION3 = dict(MOTION_HDR); MOTION3.update({   # kinds 3/4; tick 0x004EAED0
    0x10: ('2f', 'speed', '(base, +-rand) cm/tick [C]'),
    0x18: ('2f', 'damping', '(base, +-rand) velocity multiplier per tick [C]'),
    0x20: ('2f', 'gravityAccel', '(base, +-rand): fall speed grows by this per tick [C]'),
    0x28: ('2f', 'windK', '[C]'),
})
MOTION5 = dict(MOTION_HDR); MOTION5.update({   # kinds 5/8: follow an rEffectStrip path, then fly off; init 0x004DC410, tick 0x004EB460, path pos 0x004DD480
    # header angles/axis/order rotate the PATH (path local -> world: R(angles + instance rot) * pathPoint + spawn pos)
    0x10: ('2f', 'pathSpeed', '(base, +-) cm/tick along the path (distance += speed) [C]'),
    0x18: ('2f', 'pathAccel', '(base, +-) speed += accel per tick; speed<0 -> stop at 0 [C]'),
    0x20: ('2f', 'pathStart', '(base, +-) start distance along the path, cm [C]'),
    0x30: ('64s', 'pathFile', 'rEffectStrip path (resolved by 0x00493630 into record +8) [C]'),
    0x70: ('B', 'pathLine', 'strip line index [C]'),
    0x71: ('B', 'pathInterp', '1 linear, 2 linear w/ lookahead, 3 Catmull-Rom spline [C 0x00499060/0x00499440/0x00499810]'),
    0x72: ('B', 'pathFlags', '0x08 wrap (loop distance), 0x40 path follows owner model [C]'),
    0x73: ('B', 'pathClosed', 'bit 0x08 (u32 +0x70 bit 0x80000): closed loop [C]'),
    0x74: ('I', 'pathSubdiv', 'samples per segment when interp != 1 [L]'),
    0x78: ('2H', 'pathTicks', '(base, rand) ticks on the path before release [C]'),
    0x7C: ('B', 'releaseMode', '0 velocity = tangent*speed, 1 = last displacement, 2 = never release [C]'),
    0x80: ('2f', 'releaseGravity', '(base, +-) gravity after release (then behaves like kind 1) [C]'),
    0x88: ('2f', 'releaseWindK', '(base, +-) wind factor after release [L]'),
})
MOTION6 = dict(MOTION_HDR); MOTION6.update({   # kinds 6/9: init 0x004DCB20, tick 0x004EBA90 (brief)
    0x10: ('2H', 'ticks', '(base, rand) ticks in this mode [C]; behaviour 0x004DDD80 not decoded [?]'),
})
MOTION7 = {   # kinds 7/10: along a path from the emitter; init 0x004DD050, path 0x004E42C0 / 0x004E4340, position 0x004DDAE0, tick 0x004EC0D0 (Puff 2026-11-24)
    0x00: ('2f', 'speed', '(base, +-) cm/tick along the path [C]'), 0x08: ('2f', 'accel', '(base, +-) speed += per tick [C]'),
    0x10: ('2f', 'startDist', '(base, +-) start distance on the path [C]'), 0x18: ('2H', 'ticks', '(base, rand) ticks on the path [C]'),
    0x1C: ('B', 'releaseMode', 'at the path end: 0 fly on (last direction x speed), 1 last displacement, 2 stay [C]'),
    0x1D: ('B', 'pathPoints', 'points of the path (element instance +0xB8 buffer, 0x30 each + 0x50) [C 0x00508ED0]'),
    0x20: ('2f', 'releaseGravity', '[C]'), 0x28: ('2f', 'releaseWindK', '[L]'),
    0x30: ('2f', 'pathLength', '(base, +-) cm, split into pathPoints - 1 segments [C]'),
    0x38: ('6f', 'pathBend', '3 x (base, +-) used by the bent path (+0x68) [L]'),
    0x50: ('16s', 'pathAxis', 'motion-header layout: angles, axis +0x5C (4 = +Z), order +0x5D, useParent +0x5F [C 0x004D2CC0]'),
    0x68: ('B', 'pathBent', '!= 0: bent path with the angles at +0x70 [C]'),
}

COLLISION = {   # +0x30 in kinds 2/4/9 (0xA0); 0x004DD3B0, 0x004EDC40
    0x00: ('B', 'flags', 'bit0: randomise bounce params [L]'),
    0x08: ('H', 'u08', '[?] copied to particle'),
    0x0C: ('2H', 'bounceTicks?', '(base, rand) [?]'),
    0x10: ('2f', 'bounce?', '(base, +-rand) [?]'),
    0x20: ('64s', 'hitEsl0', 'child rEffectSetDataList spawned on hit [C 0x00493AC0]'),
    0x60: ('64s', 'hitEsl1', 'second child ESL [C]'),
}

POINT = {0x0: ('3f', 'pos', 'emitter offset (type 0: point[0]) / trail end points (type 1) [C]'), 0xC: ('2H', 'u0C', '[?] often junk')}
TEXREC = {0x00: ('64s', 'tex0', 'rTexture (base map)'), 0x40: ('64s', 'tex1', 'rTexture 2 (selects shader variant)'),
          0x80: ('64s', 'tex2', 'rTexture 3 (+ binds a global buffer, distortion? G)')}

SET_HEADER = {   # 0xB0 at body+setOff; 0x004D8AC0 / 0x004D8BF0 / 0x004D9150 / 0x00494440
    0x00: ('B', 'motionKind0', 'set-level mover (only used when the unit has a set index >= 0) [C]'),
    0x01: ('B', 'motionKind1', '[C]'),
    0x02: ('B', 'shape', '[C]'), 0x03: ('B', 'emitBasis', '[C]'), 0x04: ('H', 'seqCount', '[C]'),
    0x08: ('6f', 'shapeParams', '[C]'),
    0x20: ('2H', 'countPerTick', '[C]'), 0x24: ('2H', 'loops', '[C]'),
    0x28: ('2H', 'emitTicks', '[C]'), 0x2C: ('2H', 'waitTicks', '[C]'),
    0x30: ('B', 'windMode', '[C]'), 0x32: ('B', 'motionCurves', '[C]'),
    0x34: ('B', 'dirMode', '[C]'), 0x35: ('B', 'dirFlags', '[C]'),
    0x3C: ('B', 'stripLine', '[C]'), 0x3D: ('B', 'stripMode', '[C]'), 0x3E: ('B', 'stripFlags', '[C]'),
    0x40: ('64s', 'stripPath', 'rEffectStrip [C 0x00494440]'),
    0x80: ('f', 'emitRamp', '[C]'), 0x84: ('f', 'waitRamp', '[C]'),
    0x90: ('i', 'seed', '-1 random [C]'),
}

# ---------------------------------------------------------------- helpers
def cstr(b):
    s = b.split(b'\0')[0]
    try: return s.decode('ascii')
    except UnicodeDecodeError: return repr(s)

def fmt_val(fmt, b, off):
    v = struct.unpack_from('<' + fmt, b, off)
    if fmt.endswith('s'): return repr(cstr(v[0]))
    out = []
    for x in v:
        if isinstance(x, float): out.append('%g' % round(x, 6))
        else: out.append(str(x))
    return out[0] if len(out) == 1 else '(' + ', '.join(out) + ')'

def dump_table(name, table, b, base, indent='    ', notes=False, skip_empty_str=True):
    lines = []
    for off in sorted(table):
        fmt, nm, note = table[off]
        if base + off + struct.calcsize('<' + fmt) > len(b): continue
        s = fmt_val(fmt, b, base + off)
        if skip_empty_str and fmt.endswith('s') and s == "''": continue
        lines.append('%s+%03X %-16s %s%s' % (indent, off, nm, s, ('   # ' + note) if notes else ''))
    return '%s%s\n' % (indent[:-2], name) + '\n'.join(lines)

def explain(e):
    """short human summary of an element (type 0 focus)"""
    t, fk, mk = e['type'], e['fadeKind'], e['motionKind']
    src = D3DBLEND.get(e['srcBlend'] + 1, '?'); dst = D3DBLEND.get(e['dstBlend'] + 1, '?')
    blend = 'additive' if dst == 'ONE' else ('alpha' if dst == 'INVSRCALPHA' else src + '/' + dst)
    return 'type %d, %s blend, shape %s, fade %d, motion %d' % (t, blend, SHAPES.get(e['shape'], e['shape']), fk, mk)

def read(b, off, fmt):
    v = struct.unpack_from('<' + fmt, b, off)
    return v[0] if len(v) == 1 else v

def parse(path, out=sys.stdout, notes=False):
    d = open(path, 'rb').read()
    if d[:4] == b'EFA\0':
        return parse_efa(path, out)
    w = lambda s: out.write(s + '\n')
    n = read(d, 8, 'I'); setoff = read(d, 0x10, 'I'); body = d[0x20:]
    w('=' * 100); w('%s  (%d bytes)' % (path, len(d)))
    w(dump_table('file header', FILE_HEADER, d, 0, notes=notes))
    offs = []
    for i in range(n):
        w(dump_table('instance %d' % i, INSTANCE, body, i * 0x40, notes=notes))
        offs.append(read(body, i * 0x40, 'I'))
    for o in sorted(set(offs)):
        t, fk, mk = body[o], body[o + 1], body[o + 2]
        if t > 15 or fk > 5 or mk > 10:
            w('  element @%X: bad kinds %d %d %d' % (o, t, fk, mk)); continue
        e = {nm: read(body, o + off, f) for off, (f, nm, _) in ELEM_COMMON.items() if not f.endswith('s')}
        w('  element @0x%X  -- %s' % (o, explain(e)))
        w(dump_table('common header', ELEM_COMMON, body, o, indent='      ', notes=notes))
        w('      blend: %s %s %s' % (D3DBLEND.get(e['srcBlend'] + 1), D3DBLENDOP.get(e['blendOp'] + 1), D3DBLEND.get(e['dstBlend'] + 1)))
        if t == 0: w(dump_table('type 0 block', TYPE0, body, o, indent='      ', notes=notes))
        elif t == 5: w(dump_table('type 5 block', TYPE5, body, o, indent='      ', notes=notes))
        elif t in (1, 6, 13): w(dump_table('type 1 block', TYPE1, body, o, indent='      ', notes=notes))
        elif t == 2: w(dump_table('type 2 block', TYPE2, body, o, indent='      ', notes=notes))
        elif t == 14: w(dump_table('type 14 block', TYPE14, body, o, indent='      ', notes=notes))
        elif t == 12: w(dump_table('type 12 block', TYPE12, body, o, indent='      ', notes=notes))
        elif t == 7: w(dump_table('type 7 block', TYPE7, body, o, indent='      ', notes=notes))
        elif t == 9: w(dump_table('type 9 block', TYPE9, body, o, indent='      ', notes=notes))
        elif t == 15: w(dump_table('type 15 block (point light, Puff)', TYPE15, body, o, indent='      ', notes=notes))
        elif t == 10: w(dump_table('type 10 block (3D mesh, Puff)', TYPE10, body, o, indent='      ', notes=notes))
        q = o + TYPE_SIZE[t]
        if FADE_SIZE[fk]:
            w(dump_table('fade block (kind %d)' % fk, FADE, body, q, indent='      ', notes=notes))
            q += FADE_SIZE[fk]
        if MOTION_SIZE[mk]:
            tbl = {1: MOTION1, 2: MOTION1, 3: MOTION3, 4: MOTION3, 5: MOTION5, 8: MOTION5,
                   6: MOTION6, 9: MOTION6, 7: MOTION7, 10: MOTION7}.get(mk, {})
            if tbl: w(dump_table('motion block (kind %d)' % mk, tbl, body, q, indent='      ', notes=notes))
            else: w('      motion block kind %d (0x%X bytes, not decoded)' % (mk, MOTION_SIZE[mk]))
            if mk in (2, 4, 9): w(dump_table('collision sub-block', COLLISION, body, q + 0x30, indent='        ', notes=notes))
            elif mk == 8: w(dump_table('collision sub-block', COLLISION, body, q + 0x90, indent='        ', notes=notes))
            elif mk == 10: w(dump_table('collision sub-block', COLLISION, body, q + 0x80, indent='        ', notes=notes))
            q += MOTION_SIZE[mk]
        for k in range(e['nPoints']):
            w(dump_table('point %d' % k, POINT, body, q, indent='      ', notes=notes)); q += 0x10
        for k in range(e['nTextures']):
            w(dump_table('texture record %d' % k, TEXREC, body, q, indent='      ', notes=notes)); q += 0xC0
        if e['curveSize']:
            slots = [read(body, q + 4 * s, 'I') for s in range(min(0x14, e['curveSize'] // 4))]
            w('      curve block 0x%X bytes, slot offsets: %s' % (e['curveSize'], ' '.join('%d:%X' % (s, v) for s, v in enumerate(slots) if v)))
            q += e['curveSize']
        if t == 7:
            for k in range(min(body[o + 0x100], e['extra2Size'] // 0x20)):
                w(dump_table('flare sprite %d' % k, FLARE_SPRITE, body, q + k * 0x20, indent='      ', notes=notes))
    w(dump_table('set header @0x%X' % setoff, SET_HEADER, body, setoff, notes=notes))

EFA_HEADER = {0x0: ('4s', 'magic', "'EFA\\0'"), 0x4: ('I', 'version', '0x20051116'), 0x8: ('H', 'nRects', ''),
              0xA: ('H', 'nFrames', ''), 0xC: ('B', 'nSeqs', ''), 0xE: ('H', 'nExtra', 'x0x10 at the end (unused?)')}

def parse_efa(path, out=sys.stdout):
    """EFA: header 0x10, rects[nRects] 0x10, seqStart u32[nSeqs] (align 16), frames u32[nFrames] (align 16), extra[nExtra] 0x10.
    rect: u16 x,y,w,h (texels), s16 pivotX,pivotY (= -w/2,-h/2), u8 texRecord, pad3.
    frame: u16 rect index; u8 ctl: bits0-4 ticks, 0x20 first-of-seq, 0x40 last-of-seq, 0x80 one-shot (kill/stop at end);
           u8 loopLen (frames to jump back from last / forward from first)."""
    d = open(path, 'rb').read(); w = lambda s: out.write(s + '\n')
    nr, nf, ns, ne = read(d, 8, 'H'), read(d, 0xA, 'H'), d[0xC], read(d, 0xE, 'H')
    al = lambda x: (x + 15) & ~15
    pr = 0x10; ps = pr + nr * 0x10; pf = ps + al(ns * 4); pe = pf + al(nf * 4)
    w('%s rects %d seqs %d frames %d extra %d (size ok: %s)' % (path, nr, ns, nf, ne, pe + ne * 0x10 == len(d)))
    for i in range(nr):
        x, y, ww, hh, px, py, ti = struct.unpack_from('<4H2hB', d, pr + i * 0x10)
        w('  rect %2d x %4d y %4d w %4d h %4d offset (%d,%d) tex %d' % (i, x, y, ww, hh, px, py, ti))
    starts = [read(d, ps + 4 * i, 'I') for i in range(ns)]
    for i, s in enumerate(starts):
        fr = []; j = s
        while j < nf:
            r, c, ln = struct.unpack_from('<HBB', d, pf + 4 * j)
            tag = ('F' if c & 0x20 else '') + ('L' if c & 0x40 else '') + ('!' if c & 0x80 else '')
            fr.append('r%d/%dt%s%s' % (r, c & 0x1f, tag, ('<%d' % ln) if ln else ''))
            j += 1
            if c & 0x40: break
        w('  seq %2d start %2d: %s' % (i, s, ' '.join(fr)))

if __name__ == '__main__':
    import safeargs
    safeargs.check(__doc__)
    args = sys.argv[1:]
    notes = '--notes' in args
    for a in [x for x in args if x != '--notes']:
        for p in sorted(glob.glob(a, recursive=True)):
            parse(p, notes=notes)
