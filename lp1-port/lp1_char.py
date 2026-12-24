"""LP1 character models (skinned MOD v0x99) -> LP2 skinned MOD v0xC5 on LP2's human skeleton (Kin, 2026-11-02).
Python 3 stdlib only. Reads the player's own LP1 files (source-files\\LP1, read only) and LP2's own reference skeleton
(game\\LP2\\nativePC, read only). Writes only new files under game\\LP2\\nativePC\\lpc\\char\\ (never Capcom's files).

  python lp1_char.py build [name ...] [--out DIR] [--dry]    convert the characters in CHARS (default: all), write
                                                             parts, whole models, textures, the redirect table
  python lp1_char.py convert <lp1.mod> <out_prefix> [--skeleton pl00|full] [--parts]   one model, no textures
  python lp1_char.py dump <lp1 or lp2 .mod>                  bones / meshes / materials
  python lp1_char.py check <lp2 .mod> ...                    parse an LP2 skinned MOD back, recompute bounds/boxes
  python lp1_char.py selftest                                LP2's own parts: decode -> recompute boxes -> compare
  python lp1_char.py render <lp2 .mod> [...] --out x.png [--motion 0x156 --frame 5] [--yaw 30]
                                                             offline check: software render, optionally posed with
                                                             an LP2 motion (bank/index from hmf8), textures sampled

Route (notes\\lp1-characters.md): LP1's mesh is kept as it is (same model space as LP2: cm, y up, hips at the origin,
character facing +z, its right side at -x), its bones are mapped onto LP2's human bone IDs, and the bind pose is LP2's
own skeleton, so LP2's motions drive it. Capcom did exactly this for LP2's own copy of Wayne (model\\hm\\hmf8\\hmff in
arcLp2Xml\\autoArc\\uHm41.arc): LP1's mesh unchanged, LP2's standard skeleton, LP1's materials with LP2's tail.

LP1 MOD v0x99, skinned (header as in lp1_geo.py; what is new here):
  +06 u16 boneCount  +28 u32 paletteCount  +2C u32 boneOffset (0x90)
  bones at boneOffset: boneCount x 24 (u8 id, u8 parent index, u8 mirror index, u8 0, f32 furthest, f32 length,
         f32[3] offset), boneCount x 64 local matrix, boneCount x 64 inverse bind, 256-byte remap (id -> index),
         then paletteCount x 36 (u32 n, u8[32] bone indices): LP1 (DX9) skins through palettes of <= 32 bones
  mesh 0x34: +06 u8 draw order (LP2 mesh +09; hm00's fur collar shells 19..55), +07 u8 weights per vertex (1..4),
         +2C u8 bbox count, +2D u8 palette index, +28 u8 5 (strips; lp1_geo.triangles)
  bboxes after the meshes: u32 count, count x 0x90 (u32 joint, as LP2)
  vertex (stride 32): s16[3] position, normalised per axis over the header AABB (p = min + q/32767 * (max - min)),
         s16 0x7FFF, u8[4] joints (palette slots), u8[4] weights (sum 255), u8[4] normal ((b-127)/127, w 0xFF),
         u8[4] tangent, f16[2] uv, f16[2] uv2 (= uv)
  material: +00 flags, +04 feature bits, +18..+38 texture slots (1-based), +3C 1.0, +40.. shader constants
  LP1 bone IDs: 0 hips, 1-3 right leg, 4-6 left leg, 7 upper-body root, 8 chest, 9 neck, 10 head, 11-14 right
         clavicle/upper arm/forearm/hand, 15-18 left, 19/20 weapon points; IDs from 21 differ per model
         (hm00: 0x15..0x1D extras; hm41/hm04: fingers)

LP2 MOD v0xC5, skinned (loader 0x00545F20; checked against LP2's own human parts, `selftest`):
  header as lp1_mod.py; +06 boneCount, +24 boneOffset 0x80, +40 sphere, +50/+60 AABB, +70 LOD 1000 3000 3 0
  bones at 0x80: n x 24 (u8 id, u8 parent index, u8 mirror index (self for centre bones, 255 none), u8 0,
         f32 furthest vertex, f32 length = |offset|, f32[3] offset), n x 64 local matrix, n x 64 inverse bind,
         256-byte remap. Inverse bind = dequantisation x inverse(bind world): positions are s16/32767 x S + AABB min
         (one S for all axes), so invbind row 3 = AABB min - bone world, diagonal S.
  groups 0x20 (u32 id, 0, 0, 0, sphere); meshes 0x30 as scenery but b8 0x21 (4 weights; 0x31 = 8), +09 draw order,
         group field = group ID; per mesh one 0x90 box per joint it uses: u32 joint index, sphere/AABB/OBB of the
         mesh's vertices weighted to that joint, relative to the joint's bind position
  vertex 0x14D40019 (28 B): s16[3] pos, s16 weight0 (/32767), u8[4] normal (w 0x7F), u8[4] tangent (w 0xFF),
         u8[4] joints (indices into the model's bone list), f16[2] uv, f16 weight1, f16 weight2 (w3 = rest)
  vertex 0x0CB6800E (20 B, shadow casters): s16[3] pos, u16 0, u8[4] joints, u8[4] weights (sum 255), u8[4] normal
  LP2 human bone IDs (model\\hm\\pl00\\pl00, 23 joints): 0 centre, 1 lower body, 2-4 / 5-7 legs, 8 upper body,
         9 chest, 10 neck, 11 head, 12-15 / 16-19 arms, 20 / 21 weapon points, 100 back. Whole models (hmff) add
         24/25 wrists, 26-31 fingers, 40-42 hip extras, 44/45 chest extras, 46/47 upper-arm twist; 101 = left
         forearm gadget (CustomParts bd26xx).
How the game builds a human (notes\\customization.md): four part models hd/bd/bk/lg
  (CustomParts\\<hd|bd|bk|lg><model><sub><colour>.arc, model path model\\hm\\hm<model>\\<slot><model><sub>\\...), each a
  cCustomParts::uCustomModel bound to the body's joints by ID. NPC classes use one whole model (uHm41: hmff).
"""
import collections, json, math, os, shutil, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_geo, lp1_tex, stage_mod, lp1_shade

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
STEAM2 = r"D:\Steam\steamapps\common\Lost Planet 2\nativePC"        # read only, fallback
OUT_DEFAULT = os.path.join(GAME2, "lpc", "char")
BACKUP = os.path.join(mtlib.WORK, "scratch", "kin", "backup")
STOP = os.path.join(mtlib.WORK, "STOP")
B = chr(92)

VF_SKIN4 = 0x14D40019
VF_SHADOW4 = 0x0CB6800E
_MESH = struct.Struct("<HHIBBBBIIIIIIHHHHI")
MESH_FIELDS = ("mask", "vcount", "packed", "b8", "order", "stride", "prim", "vstart", "voff", "vfmt",
               "istart", "icount", "ibase", "nbox", "batch", "imin", "imax", "ptr")
T_MODEL2, T_TEX2 = 0x58A15856, 0x241F5DEB
T_CHAIN2, T_CHAINCOL2 = 0x3E363245, 0x0026E7FF
T_EPV2 = 0x12191BA1   # rEffectProvider (.epv)

# LP2's pl00 proxy skeleton: what a custom-part model can bind to (notes\motion.md)
PL00 = set(range(22)) | {100}
# LP1 core IDs (same in every LP1 human checked: hm00, hm04, hm40, hm41, hm44, hm45, hm46) -> LP2 IDs.
# LP1's root 0 carries the pelvis; in LP2 that is bone 1 (lower body), 0 is the centre both halves hang from.
CORE = {0: 1, 1: 2, 2: 3, 3: 4, 4: 5, 5: 6, 6: 7, 7: 8, 8: 9, 9: 10, 10: 11, 11: 12, 12: 13, 13: 14, 14: 15,
        15: 16, 16: 17, 17: 18, 18: 19, 19: 20, 20: 21}
PART_OF = {}   # LP2 id -> part, filled by part_of()
PARTS = ("hd", "bd", "bk", "lg")
# Grip 2026-11-02: attach joints. LP2's parts define the joints weapons hang on, and the body (pl00) takes them from
# the parts: bd = 20 / 21 (right / left weapon point: hand weapon, grenade, anchor) and 101 (left forearm), bk = 100
# (stowed weapon on the back, slot 7). A part without them leaves pl00's fallback (100: 37 cm behind the chest,
# unrotated), so the stowed gun floated off the back. Every part now carries them with LP2's own bind (parent, local
# matrix, mirror) from the story part it replaces; the hand points come from bd2600 (the standard hand; 2602's are
# shifted ~9 cm for its own mesh, ours are LP1 hands on the standard skeleton). notes\lp1-characters.md "Weapons".
ATTACH = {"bd": (20, 21, 101), "bk": (100,)}
ATTACH_FROM = {"bd": "2600"}      # slot -> fixed LP2 part code; other slots: the code this character replaces
# Grip 2026-11-02 (Chris: "the canister in the back is clipping against the weapon ... the gun can be adjusted up
# more"): LP1 humans wear a T-ENG canister / pouches on the back of the belt (in their own mesh, up to ~12 cm above
# the hips, up to 36 cm behind), right where LP2's 100 (y 0.5, z -15.4 from the upper-body root) hangs the stowed
# gun. For our parts 100 keeps LP2's rotation (the diagonal carry) but moves up to HANG_Y cm above the hips, and its
# depth puts the gun's centre line HANG_GAP cm behind the deepest point of the character's own back along the gun
# (Chris: "the gun is not close to his back"; measured from the mesh, see hang_point()).
HANG_Y = 30.0
HANG_GAP = 3.5                    # the stowed gun's centre line to the back surface (about half an MG's thickness)
HANG_AXIS = (0.891, -0.454)       # the gun's long axis in model x/y: LP2's 100 local z row (bk2600-2602, measured)
HANG_BELT_Y = 18.0                # Grip 2026-11-03: below this (cm above the hips) the back is belt kit the gun must not enter
HANG_SINK = 1.0                   # Grip 2026-11-03: the stowed gun's median depth into the back (LP2's own: 3.5 into its backpack)
HANG_OFFSET = {}                  # per character (dy, dz) cm on top of the measured hang point, if one needs it
MATCH_CM = 4.5   # an LP1 extra bone takes an LP2 extra bone's ID if their bind positions are this close

# Characters (LP1 archive, model path) and where they go in LP2. See notes\lp1-characters.md.
CHARS = {
    "wayne": dict(arc="core", model=r"model\hm\hm00\hm00", what="Wayne Holden (LP1 player, uHm00)", snow=True),
    "hm46": dict(arc="m00_s220", model=r"model\hm\hm46\hm46", what="LP1 squad soldier (uHm41 default model)"),
    "hm44": dict(arc="m00_s220", model=r"model\hm\hm44\hm44", what="LP1 squad officer (uHm04's model)"),
    "hm41": dict(arc="s223", model=r"model\hm\hm41\hm41", what="LP1 squad soldier, high detail (s223)"),
    "hm04": dict(arc="s223", model=r"model\hm\hm04\hm04", what="LP1 squad officer, high detail (s223)"),
    "hm40": dict(arc="m20_s100", model=r"model\hm\hm40\hm40", what="uHm43 snow pirate (LP1 exe: uHm43 -> hm40; Grip 2026-11-03)"),
    "hm45": dict(arc="m60_s220", model=r"model\hm\hm45\hm45", what="uHm42 NEVEC soldier (LP1 exe: uHm42 -> hm45; Grip 2026-11-03)"),
    # Grip 2026-11-03: every other LP1 human body in the player's LP1 archives (inventory: notes\lp1-characters.md
    # "All LP1 humans"). Class -> model from LP1's exe strings. Cutscene face rigs (hm80/84/90-95) are not bodies.
    "fk00": dict(arc="core", model=r"model\hm\fk00\fk00", what="online character (uHm00 alternative look)"),
    "fk01": dict(arc="core", model=r"model\hm\fk01\fk01", what="online character (uHm00 alternative look)"),
    "hmfe": dict(arc="core", model=r"model\hm\hmfe\hmfe", what="online character (core.arc, hm01 textures)"),
    "lp1hmff": dict(arc="core", model=r"model\hm\hmff\hmff", what="online character (core.arc hmff, not LP2's hmff)"),
    "hm01": dict(arc="d71003", model=r"model\hm\hm01\hm01", what="story character uHm01 (cutscene archive d71003)"),
    "hm02": dict(arc="d71003", model=r"model\hm\hm02\hm02", what="story character uHm02 (cutscene archive d71003)"),
    "hm05": dict(arc="m30_s130", model=r"model\hm\hm05\hm05", what="uHm05, Mission 3 boss pilot (s131)"),
    "hm08": dict(arc="ma0_s610", model=r"model\hm\hm08\hm08", what="uHm08, Mission 10 boss pilot (s611/s612)"),
    "hm09": dict(arc="mb0_s620", model=r"model\hm\hm09\hm09", what="uHm09, Mission 11 boss pilot (s622)"),
    "hm62": dict(arc="m40_s200", model=r"model\hm\hm62\hm62", what="uHm40 snow pirate (Mission 4)"),
    "hmc0": dict(arc="d71003", model=r"model\hm\hmc0\hmc0", what="Wayne, cutscene body (with face rig hm90)"),
    "hmc2": dict(arc="s124", model=r"model\hm\hmc2\hmc2", what="pirate, cutscene body (s124)"),
}
# Who wears what in LP1 stages (LP2 1-08's party: you = hm26 2600, AI partners 2601 / 2602; LP2's uHm41 = hmff).
# Part swaps: LP2 part code -> character; whole-model swaps: LP2 model path -> character.
PART_SWAPS = {"2600": "wayne", "2601": "hm46", "2602": "hm44"}
# Opt-in (lpc\char\redirect_lp1_npcs.txt, not in the default table): not testable until s223's squad (uHm41) is placed
# again (Forge, lp1_osf.npc_without_think); LP2's uHm41 draws hmff = LP2's own copy of Wayne.
WHOLE_SWAPS = {r"model\hm\hmf8\hmff": "hm46"}
# Pirate1 2026-12-23 (Chris: Mission 2's pirates are invisible, only their guns show): LP1's enemy humans as custom
# parts. LP2 builds these classes from four parts (uHm43 hm20 <slot>20xx, uHm42 / uHm40 hm21), never from the whole
# models hma0 / hmba / hme1 in their autoArc (Grip's opt-in whole-model swap could not work: nothing asks for them),
# and the part archives aren't loaded in 1-08, the area LP1 stages borrow. lp1_chars.cpp (hkPartsForModel, its
# EnemyCode = this list) gives them part codes LP2 doesn't have; redirect_lp1_enemies.txt maps those to LP1's bodies.
ENEMY_PARTS = {"2010": "hm40",    # uHm43 pirate (LP1 exe: uHm43 -> model\hm\hm40)
               "2110": "hm45",    # uHm42 NEVEC soldier (LP1: hm45)
               "2111": "hm62"}    # uHm40 snow pirate (LP1: hm62)


# ------------------------------------------------------------------ small math (row vectors, row-major 4x4)
def mat_mul(a, b):
    return [sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def mat_inv_affine(m):
    """Inverse of an affine row-vector matrix (3x3 rotation/scale part + translation in row 3)."""
    a = [[m[r * 4 + c] for c in range(3)] for r in range(3)]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
           + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    inv = [[0.0] * 3 for _ in range(3)]
    for r in range(3):
        for c in range(3):
            minor = [[a[i][j] for j in range(3) if j != r] for i in range(3) if i != c]
            inv[r][c] = ((-1) ** (r + c)) * (minor[0][0] * minor[1][1] - minor[0][1] * minor[1][0]) / det
    t = m[12:15]
    ti = [-sum(t[k] * inv[k][c] for k in range(3)) for c in range(3)]
    return [inv[0][0], inv[0][1], inv[0][2], 0, inv[1][0], inv[1][1], inv[1][2], 0,
            inv[2][0], inv[2][1], inv[2][2], 0, ti[0], ti[1], ti[2], 1]


def xform(p, m):
    return tuple(p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c] for c in range(3))


def translation(x, y, z):
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1]


def quat_mat(q, t):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    return [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
            2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
            2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
            t[0], t[1], t[2], 1]


def half(h):
    return struct.unpack("<e", struct.pack("<H", h))[0]


def f16(x):
    return struct.unpack("<H", struct.pack("<e", x))[0]


def u8n(x):
    return max(0, min(254, int(round(x * 127 + 127))))


# ------------------------------------------------------------------ LP1 skinned model
class Lp1Skin:
    def __init__(self, d, absolute=False):
        """absolute=True (Geo 2026-11-26): meshes' vstart and m.triangles() in buffer vertex numbers (mesh +14 / +24
        base added; fk00's meshes and every model over 65,536 vertices need it). Default = as before (lp1_demo,
        lp1_ak10_model, lp1_akrid add the base themselves)."""
        self.d = d
        m = self.m = lp1_geo.Lp1Model(d, absolute=absolute)
        nb = m.bones
        if not nb:
            raise ValueError("LP1 model has no bones (scenery: use lp1_mod.py)")
        ob = struct.unpack_from("<I", d, 0x2C)[0]
        self.npal = struct.unpack_from("<I", d, 0x28)[0]
        self.binfo = [struct.unpack_from("<BBBBff3f", d, ob + 24 * i) for i in range(nb)]
        self.ids = [b[0] for b in self.binfo]
        self.par = [b[1] for b in self.binfo]
        self.loc = [list(struct.unpack_from("<16f", d, ob + 24 * nb + 64 * i)) for i in range(nb)]
        op = ob + 152 * nb + 256
        self.pals = []
        for i in range(self.npal):
            n = struct.unpack_from("<I", d, op + 36 * i)[0]
            self.pals.append(list(d[op + 36 * i + 4:op + 36 * i + 4 + n]))
        if op + 36 * self.npal != m.o_group:
            raise ValueError("bone section ends at %x, groups start at %x" % (op + 36 * self.npal, m.o_group))
        self.wmat = []
        for i in range(nb):
            self.wmat.append(self.loc[i] if self.par[i] == 255 else mat_mul(self.loc[i], self.wmat[self.par[i]]))
        self.world = [tuple(w[12:15]) for w in self.wmat]
        self.bmin = struct.unpack_from("<3f", d, 0x60)
        self.bmax = struct.unpack_from("<3f", d, 0x70)
        self.groups = []
        for i in range(m.ngroup):
            self.groups.append(struct.unpack_from("<I", d, m.o_group + 32 * i)[0])
        o = m.o_tex + 64 * m.ntex
        self.mats = [list(struct.unpack_from("<40I", d, o + 0xA0 * i)) for i in range(m.nmat)]
        self.meshes = []
        for i, me in enumerate(m.meshes):
            o = m.o_mesh + 0x34 * i
            me = dict(me)
            me["order"], me["nw"], me["nbox"], me["pal"] = d[o + 6], d[o + 7], d[o + 0x2C], d[o + 0x2D]
            self.meshes.append(me)
        # Grip 2026-11-03: meshes in the 8-weight layout (fk00 / fk01): +0C..+0F zero, +10..+17 sum to 255
        self.w8 = {}
        for me in self.meshes:
            ks = range(me["vstart"], me["vstart"] + me["vcount"])
            hits = sum(1 for k in ks if not any(d[m.o_vb + 32 * k + 12:m.o_vb + 32 * k + 16])
                       and sum(d[m.o_vb + 32 * k + 16:m.o_vb + 32 * k + 24]) == 255)
            if me["vcount"] and hits * 2 > me["vcount"]:
                for k in ks:
                    self.w8[k] = True

    def vertex(self, k, pal):
        d, o = self.d, self.m.o_vb + 32 * k
        q = struct.unpack_from("<3h", d, o)
        p = tuple(self.bmin[a] + q[a] / 32767.0 * (self.bmax[a] - self.bmin[a]) for a in range(3))
        if self.w8.get(k):
            # Grip 2026-11-03: 8-weight layout (the online characters fk00 / fk01): u8[8] joints +08, u8[8] weights
            # +10 (sum 255), u8[4] normal +18, f16[2] uv +1C, no tangent
            j, w = d[o + 8:o + 16], d[o + 16:o + 24]
            bones = [(self.pals[pal][j[a]], w[a]) for a in range(8) if w[a]]
            u, v = struct.unpack_from("<HH", d, o + 28)
            return dict(p=p, bones=bones or [(self.pals[pal][j[0]], 255)], n=d[o + 24:o + 28], t=b"\xff\xff\xff\xff",
                        uv=(half(u), half(v)))
        j, w = d[o + 8:o + 12], d[o + 12:o + 16]
        bones = [(self.pals[pal][j[a]], w[a]) for a in range(4) if w[a]]
        # Grip 2026-11-03: unweighted vertices (padding after some meshes: same position, normal 7f7f7f, never in a
        # triangle) used to give a triangle with no bones; they take their first joint
        bones = bones or [(self.pals[pal][j[0]], 255)]
        u, v = struct.unpack_from("<HH", d, o + 24)
        return dict(p=p, bones=bones, n=d[o + 16:o + 20], t=d[o + 20:o + 24], uv=(half(u), half(v)),
                    shade=d[o + 23])

    def is_shadow(self, mi):
        f, bits = self.mats[mi][0], self.mats[mi][1]
        return (f & 0xFF) == 0x07 and not any(self.mats[mi][6:15])


# ------------------------------------------------------------------ LP2 reference skeleton (from the player's LP2)
def _lp2_file(*rel):
    for base in (GAME2, STEAM2):
        p = os.path.join(base, *rel)
        if os.path.exists(p):
            return p
    raise FileNotFoundError(os.path.join(*rel))


def _arc_entry(path, name, typ):
    a = mtlib.Arc(path)
    for e in a.entries:
        if e.name.lower() == name.lower() and e.type == typ:
            return e.data
    raise KeyError("%s not in %s" % (name, path))


class Lp2Bones:
    """Bone section of an LP2 MOD."""
    def __init__(self, d):
        nb = struct.unpack_from("<H", d, 6)[0]
        ob = struct.unpack_from("<I", d, 0x24)[0]
        self.info = [struct.unpack_from("<BBBBff3f", d, ob + 24 * i) for i in range(nb)]
        self.loc = [list(struct.unpack_from("<16f", d, ob + 24 * nb + 64 * i)) for i in range(nb)]
        self.inv = [list(struct.unpack_from("<16f", d, ob + 88 * nb + 64 * i)) for i in range(nb)]
        self.remap = d[ob + 152 * nb:ob + 152 * nb + 256]
        self.ids = [b[0] for b in self.info]


_REF = None


def reference_skeleton():
    """LP2's human skeleton by bone ID: {id: dict(parent=id|None, local=16 floats, mirror=id|None, world=16 floats)}.
    From LP2's own whole-body Wayne (hmff, 40 bones) plus 101 from a story body part (bd2600)."""
    global _REF
    if _REF:
        return _REF
    hmff = _arc_entry(_lp2_file("arcLp2Xml", "autoArc", "uHm41.arc"), r"model\hm\hmf8\hmff", T_MODEL2)
    bd = _arc_entry(_lp2_file("arcXmlTmpPC", "CustomParts", "bd2600.arc"), r"model\hm\hm26\bd2600\bd2600", T_MODEL2)
    ref = collections.OrderedDict()
    for src in (Lp2Bones(hmff), Lp2Bones(bd)):
        for i, (bid, par, mir, _z, _f, _l, _x, _y, _zz) in enumerate(src.info):
            if bid in ref:
                continue
            ref[bid] = dict(parent=None if par == 255 else src.ids[par], local=src.loc[i],
                            mirror=None if mir == 255 else src.ids[mir])
    for bid, r in ref.items():   # parents come first in both sources
        r["world"] = r["local"] if r["parent"] is None else mat_mul(r["local"], ref[r["parent"]]["world"])
    _REF = ref
    return ref


def _tri_samples(P, step=1.5):
    """Points on a triangle, about `step` cm apart (surface sampling for the clearance test)."""
    a, b, c = P
    n = max(1, int(max(math.dist(a, b), math.dist(b, c), math.dist(a, c)) / step))
    for i in range(n + 1):
        for j in range(n + 1 - i):
            u, v = i / n, j / n
            yield tuple(a[k] + (b[k] - a[k]) * u + (c[k] - a[k]) * v for k in range(3))


_GUN = None


def stowed_gun_points():
    """Grip 2026-11-03: LP2's machine gun (model/wp/wp30/wp10, the player's own aPowerOn.arc), sampled surface
    points in its own frame (= joint 100's frame when stowed). None if the file isn't there."""
    global _GUN
    if _GUN is None:
        try:
            d = _arc_entry(_lp2_file("arcXmlTmpPC", "aPowerOn.arc"), B.join(["model", "wp", "wp30", "wp10"]), T_MODEL2)
        except (KeyError, FileNotFoundError):
            _GUN = []
            return None
        s = Lp2Skin(d)
        pts = []
        for m in s.meshes:
            base = s.o_vb + m["voff"]
            def pos(i):
                q = struct.unpack_from("<3h", d, base + m["stride"] * i)
                return tuple(s.qmin[a] + q[a] / 32767 * s.S for a in range(3))
            for t in s.tris(m):
                pts += list(_tri_samples([pos(i) for i in t], 2.0))
        _GUN = pts
    return _GUN or None


def hang_rot(code):
    """Grip 2026-11-03: joint 100's rotation rows (3x3) in LP2's bk part <code> (the diagonal carry)."""
    try:
        d = _arc_entry(_lp2_file("arcXmlTmpPC", "CustomParts", "bk%s.arc" % code),
                       B.join(["model", "hm", "hm" + code[:2], "bk" + code, "bk" + code]), T_MODEL2)
    except (KeyError, FileNotFoundError):
        return None
    lb = Lp2Bones(d)
    m = lb.loc[lb.ids.index(100)]
    return [m[0:3], m[4:7], m[8:11]]


def hang_point(skin, drop=(), rot=None):
    """Grip 2026-11-03: where an LP1 human's stowed weapon hangs (joint 100's translation in model space = joint 8's
    bind frame). y = HANG_Y (+ HANG_OFFSET); z: LP2's machine gun, placed with joint 100's rotation (`rot`, LP2's bk
    part), is pushed into the character's own back until half its footprint rests on it (HANG_SINK cm), measured on both meshes'
    surfaces in 2 cm cells over the torso (|x| < 24; fur shells skipped). Chris: "the guns need to be closer".
    Fallback without the gun model: HANG_GAP behind the deepest back point along HANG_AXIS."""
    dy, dz = HANG_OFFSET.get(getattr(skin, "name", ""), (0.0, 0.0))
    y0 = HANG_Y + dy
    body = collections.defaultdict(lambda: 1e9)        # cell -> deepest (most negative) back z
    for mi, me in enumerate(skin.meshes):
        if mi in drop or skin.is_shadow(me["material"]) or me["order"] >= 19:   # not fur shells (hm00 collar)
            continue
        for t in skin.m.triangles(me):
            P = [skin.vertex(k, me["pal"])["p"] for k in t]
            if max(p[2] for p in P) > 0 or min(abs(p[0]) for p in P) > 26:
                continue                                    # back side of the torso only
            for q in _tri_samples(P):
                if abs(q[0]) < 24:
                    cell = (int(math.floor(q[0] / 2)), int(math.floor(q[1] / 2)))
                    body[cell] = min(body[cell], q[2])
    gun = stowed_gun_points() if rot else None
    if gun:
        # the gun in body space at mount (x0, 0, 0), y added per candidate: g * R
        x0 = -5.0
        g3 = [[g[0] * rot[0][k] + g[1] * rot[1][k] + g[2] * rot[2][k] for k in range(3)] for g in gun]
        g3 = [(w[0] + x0, w[1], w[2]) for w in g3 if abs(w[0] + x0) < 24]
        for yc in range(int(y0), int(y0) + 15):
            front = collections.defaultdict(lambda: -1e9)   # cell -> the gun's point nearest the body (largest z)
            for bx, by, bz in g3:
                cell = (int(math.floor(bx / 2)), int(math.floor((by + yc) / 2)))
                front[cell] = max(front[cell], bz)
            # per cell: the mount z at which the gun's body-side surface reaches the back there. The back is curved
            # and the gun straight (and LP2's MG has side parts reaching 10 cm towards the body), so "first touch"
            # leaves most of it 6+ cm off the back. LP2's own MG sinks into the story backpack (median 3.5 cm,
            # measured), so ours rests the same way: half the gun's footprint at or inside the back by HANG_SINK cm.
            need = sorted(body[c] - front[c] for c in front if c in body and body[c] < 1e8)
            if not need:
                break
            z = need[len(need) // 2] + HANG_SINK
            # ... but nothing of it inside the belt (canister, pouches: cells below HANG_BELT_Y): else go up 1 cm
            belt = max((front[c] + z - body[c] for c in front if c in body and c[1] * 2 < HANG_BELT_Y), default=-99)
            if belt <= 0.5 or yc == int(y0) + 14:
                skin.hang_info = dict(y=yc, z=round(z + dz, 1), belt_pen=round(belt, 1))
                return float(yc), z + dz
    deepest = min((z for (cx, cy), z in body.items() if abs(cy * 2 - y0) < 10), default=-12.0)
    return y0, deepest - HANG_GAP + dz


def attach_ref(slot, code, hang=None):
    """Grip 2026-11-02: reference skeleton for one part, with the attach joints of `slot` (ATTACH) exactly as LP2's
    own story part <slot><code> has them (parent, local matrix, mirror); hang = (y, z) moves 100's translation
    (LP1 backs, see HANG_Y). Returns (ref, attach ids)."""
    ref = reference_skeleton()
    ids = ATTACH.get(slot, ())
    if not ids or not code:
        return ref, ()
    code = ATTACH_FROM.get(slot, code)
    d = _arc_entry(_lp2_file("arcXmlTmpPC", "CustomParts", "%s%s.arc" % (slot, code)),
                   B.join(["model", "hm", "hm" + code[:2], slot + code, slot + code]), T_MODEL2)
    lb = Lp2Bones(d)
    out = collections.OrderedDict((k, dict(v)) for k, v in ref.items())
    for bid in ids:
        i = lb.ids.index(bid)
        par, mir = lb.info[i][1], lb.info[i][2]
        out[bid].update(parent=None if par == 255 else lb.ids[par], local=list(lb.loc[i]),
                        mirror=None if mir == 255 else lb.ids[mir])
        if bid == 100 and hang and out[bid]["parent"] == 8:   # 8's bind frame = model space (identity at 0,0,0)
            out[bid]["local"][13], out[bid]["local"][14] = hang
    for bid, r in out.items():   # parents first (hmff order; the attach parents 8 / 15 / 18 / 19 come earlier)
        r["world"] = r["local"] if r["parent"] is None else mat_mul(r["local"], out[r["parent"]]["world"])
    return out, ids


def part_of(lp2_id):
    ref = reference_skeleton()
    if lp2_id in PART_OF:
        return PART_OF[lp2_id]
    chain, b = [], lp2_id
    while b is not None:
        chain.append(b)
        b = ref.get(b, {}).get("parent")
    if 10 in chain or 11 in chain:
        p = "hd"
    elif 100 in chain:
        p = "bk"
    elif 1 in chain:
        p = "lg"
    else:
        p = "bd"
    PART_OF[lp2_id] = p
    return p


def map_bones(skin, allowed):
    """LP1 bone index -> LP2 bone ID. Core IDs by table; extras take the LP2 bone (child of the mapped parent, in
    `allowed`) whose bind position is within MATCH_CM, else their mapped parent's ID."""
    ref = reference_skeleton()
    out, how = {}, {}
    for i, bid in enumerate(skin.ids):      # parents before children in LP1's list
        if bid in CORE:
            out[i] = CORE[bid] if CORE[bid] in allowed else 0
            how[i] = "core"
            continue
        p = skin.par[i]
        pid = out[p] if p != 255 else 0
        best, bd = None, MATCH_CM
        for cid, r in ref.items():
            if r["parent"] != pid or cid not in allowed or cid in CORE.values():
                continue
            dist = math.dist(r["world"][12:15], skin.world[i])
            if dist < bd:
                best, bd = cid, dist
        out[i] = best if best is not None else pid
        how[i] = ("match %.1f cm" % bd) if best is not None else "parent"
    return out, how


# ------------------------------------------------------------------ conversion
def lp2_material(w1, tex_map):
    """LP1 material words -> LP2 (Capcom's own rule, read off hmff vs LP1 hm00)."""
    w = [0] * 40
    w[0], w[1] = w1[0], w1[1]
    if (w1[1] & 0xFF) == 0x84:
        # Grip 2026-11-03: 0x84 = LP1's 8-weight skinning (fk00's meshes, read by Lp1Skin.w8); we write 4-weight
        # vertices (0x14D40019), so the material says 4 weights (0x83) like every other LP1 skin. Bit 0x08000000 of
        # word 0 comes with it on fk00 only and is cleared too.
        w[0], w[1] = w1[0] & ~0x08000000, (w1[1] & ~0xFF) | 0x83
    if (w1[0] & 0xFF) == 0x07 and not any(w1[6:15]):      # shadow caster: LP2's shadow block
        w[0] = w1[0] & ~0x01000000
        w[12] = 0x3F800000
        w[16:28] = [0, 0, 0x41800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000, 0x3F333333,
                    0x42480000, 0x3F800000, 0x3F000000]
        return w
    for s in range(9):
        t = w1[6 + s]
        w[3 + s] = tex_map[t - 1] + 1 if t else 0
    w[12] = 0x3F800000
    w[16:29] = w1[16:29]
    w[32] = w[33] = 0x3D23D70A
    w[35] = 0x3E4CCCCD
    w[37] = 8
    return w


def bounds_box(P, joint):
    mn = tuple(min(p[a] for p in P) for a in range(3))
    mx = tuple(max(p[a] for p in P) for a in range(3))
    c = tuple((a + b) / 2 for a, b in zip(mn, mx))
    r = max(math.dist(p, c) for p in P)
    ext = tuple((b - a) / 2 for a, b in zip(mn, mx))
    out = struct.pack("<I12x", joint) + struct.pack("<4f", *(c + (r,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,)))
    out += struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, c[0], c[1], c[2], 1)
    out += struct.pack("<4f", *(ext + (0.0,)))
    return out


def overlay_meshes(skin):
    """LP1 meshes that are a second layer over another mesh (same vertex count and box, draw order >= 40: hm00's
    hm00-06 layer, which Capcom's own LP2 conversion leaves out)."""
    def key(me):
        P = [skin.vertex(k, me["pal"])["p"] for k in range(me["vstart"], me["vstart"] + me["vcount"])]
        return me["vcount"], tuple(round(min(p[a] for p in P)) for a in range(3)), \
            tuple(round(max(p[a] for p in P)) for a in range(3))
    base = {key(me) for me in skin.meshes if me["order"] == 0}
    out = {i for i, me in enumerate(skin.meshes) if me["order"] >= 40 and key(me) in base}
    # the same layer where it only partly overlaps (hm00's head: order 59, group 45): blended or shadow material
    # at order >= 40. Alpha-tested meshes at high orders (fur shells, hair: order 19..55) are kept.
    for i, me in enumerate(skin.meshes):
        f = skin.mats[me["material"]][0]
        if me["order"] >= 40 and ((f & 0xFF) == 0x83 or skin.is_shadow(me["material"])):
            out.add(i)
    return out


def snow_layer_meshes(skin):
    """SnowFeel 2026-11-28: the blended part of the overlay layer = LP1's snow on Wayne (hm00 meshes 57-63, groups
    45-51, material 19 = hm00-06_BM / NM / MM, LP1 render flags 0x8081C083: blended). LP1 shows it while the snow
    counter uHm00 +0x1AD8 is above 0 (parts bits of groups 45-51, LP1 0x008233B0) with alpha counter / 255 (the
    material's mMaterialTransparency slot, uCharacter::vfunc_19 0x0070A900). The shadow copies of the same layer
    (material 1, meshes 23-27) stay dropped. Our run time: src/lp1/lp1_snowfeel.cpp."""
    return {i for i in overlay_meshes(skin)
            if (skin.mats[skin.meshes[i]["material"]][0] & 0xFF) == 0x83 and not skin.is_shadow(skin.meshes[i]["material"])}


SNOW_LAYER = os.environ.get("LP1CHAR_SNOW", "1") != "0"   # SnowFeel 2026-11-28: 0 = drop Wayne's snow layer (as before)


def convert(lp1_data, tex_prefix, skeleton="pl00", split=True, drop=None, keep_overlay=False, tangents=True,
            code="2600", name="", snow_layer=False):
    """LP1 skinned MOD -> {part name: LP2 MOD bytes} (parts hd/bd/bk/lg when split, else {"full": ...}) and a
    report. tex_prefix + LP1 texture base name = the texture path written into the model. code = the LP2 story part
    code the parts replace (their attach joints follow it; Grip 2026-11-02)."""
    ref = reference_skeleton()
    skin = Lp1Skin(lp1_data, absolute=True)
    allowed = PL00 if skeleton == "pl00" else set(ref)
    bmap, how = map_bones(skin, allowed)
    drop = set(drop or ())
    if not keep_overlay:
        drop |= overlay_meshes(skin) - (snow_layer_meshes(skin) if snow_layer else set())   # SnowFeel 2026-11-28
    rep = dict(bones=[dict(lp1_index=i, lp1_id=skin.ids[i], lp2_id=bmap[i], how=how[i],
                           lp1_pos=[round(x, 2) for x in skin.world[i]]) for i in range(len(skin.ids))],
               dropped_meshes=sorted(drop), parts={})
    # 1. every kept triangle with its LP2-space vertices
    tris = collections.defaultdict(list)          # part -> [(mesh index, (k0, k1, k2))]
    vcache = {}

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            acc = collections.defaultdict(float)
            for b, w in v["bones"]:
                acc[bmap[b]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            vcache[(mi, k)] = v
        return vcache[(mi, k)]

    for mi, me in enumerate(skin.meshes):
        if mi in drop:
            continue
        for t in skin.m.triangles(me):
            acc = collections.defaultdict(float)
            for k in t:
                for bid, w in vert(mi, k)["w"]:
                    acc[bid] += w
            part = part_of(max(acc.items(), key=lambda x: x[1])[0]) if split else "full"
            tris[part].append((mi, t))
    names = PARTS if split else ("full",)
    skin.name = name                                     # Grip 2026-11-03: HANG_OFFSET key
    hang = hang_point(skin, drop, hang_rot(code)) if split else None   # Grip: stowed weapon resting on the back
    rep["hang_100"] = [round(x, 1) for x in hang] if hang else None
    out = {}
    for part in names:
        pref, extra = attach_ref(part, code, hang) if split else (ref, ())   # Grip 2026-11-02: LP2's attach joints
        out[part], prep = build_model(skin, pref, tris.get(part, []), vert, tex_prefix, tangents,
                                      all_bones=(skeleton == "full"), extra=extra)
        rep["parts"][part] = prep
    return out, rep


def build_model(skin, ref, tris, vert, tex_prefix, tangents=True, all_bones=False, extra=(), shade="people"):
    """One LP2 skinned MOD from a list of (LP1 mesh index, triangle). Parts carry the bones they use (+ ancestors),
    like LP2's own parts, plus `extra` (Grip 2026-11-02: the part's attach joints, see ATTACH); a whole model
    (all_bones) carries LP2's whole human skeleton (hmff's 40 + 101), so unit code that looks a joint up by ID
    (fingers, weapon points, twist bones) always finds it."""
    # bones: used IDs + ancestors (+ the root), in the reference order (parents first)
    used = set(ref) if all_bones else {0}
    used |= set(extra)
    for mi, t in tris:
        for k in t:
            used |= {bid for bid, _ in vert(mi, k)["w"]}
    for bid in list(used):
        b = bid
        while b is not None:
            used.add(b)
            b = ref[b]["parent"]
    blist = [bid for bid in ref if bid in used]
    bidx = {bid: i for i, bid in enumerate(blist)}
    # materials / textures actually used, in LP1 order
    mats_used = sorted({skin.meshes[mi]["material"] for mi, _ in tris})
    tex_used = sorted({t - 1 for m in mats_used for t in skin.mats[m][6:15] if t})
    tex_map = {t: i for i, t in enumerate(tex_used)}
    mat_map = {m: i for i, m in enumerate(mats_used)}
    textures = [tex_prefix + skin.m.textures[t].split(B)[-1] for t in tex_used]
    materials = [lp2_material(skin.mats[m], tex_map) for m in mats_used]
    # positions / bounds / quantisation
    allp = [vert(mi, k)["p"] for mi, t in tris for k in t]
    if not allp:         # empty part: one degenerate triangle at the hips, so the model is never empty
        allp = [(0.0, 0.0, 0.0)]
    mn = tuple(min(p[a] for p in allp) for a in range(3))
    mx = tuple(max(p[a] for p in allp) for a in range(3))
    S = max(max(b - a for a, b in zip(mn, mx)), 1.0)
    centre = tuple((a + b) / 2 for a, b in zip(mn, mx))
    radius = max(math.dist(p, centre) for p in allp)

    def q(p):
        return tuple(max(0, min(32767, int(round((p[a] - mn[a]) / S * 32767)))) for a in range(3))

    def qp(p):  # the position the game will see (after quantisation), for the boxes
        return tuple(mn[a] + c / 32767 * S for a, c in enumerate(q(p)))

    world = {bid: ref[bid]["world"] for bid in blist}
    # meshes, grouped: drawn meshes in run A (stride 28), shadow meshes in run B (stride 20)
    by_mesh = collections.OrderedDict()
    for mi, t in tris:
        by_mesh.setdefault(mi, []).append(t)
    runs = {VF_SKIN4: bytearray(), VF_SHADOW4: bytearray()}
    counts = {VF_SKIN4: 0, VF_SHADOW4: 0}
    meshes, boxes, indices = [], [], []
    furthest = collections.defaultdict(float)
    group_pts = collections.defaultdict(list)
    order = sorted(by_mesh, key=lambda mi: skin.is_shadow(skin.meshes[mi]["material"]))
    for mi in order:
        me = skin.meshes[mi]
        shadow = skin.is_shadow(me["material"])
        fmt = VF_SHADOW4 if shadow else VF_SKIN4
        local, verts = {}, []
        for t in by_mesh[mi]:
            for k in t:
                if k not in local:
                    local[k] = len(verts)
                    verts.append(vert(mi, k))
        first = counts[fmt]
        buf = runs[fmt]
        perj = collections.defaultdict(list)
        for v in verts:
            w = list(v["w"]) + [(0, 0.0)] * (4 - len(v["w"]))
            j = [bidx[bid] if wt > 0 else 0 for bid, wt in w]
            qq = q(v["p"])
            nrm = bytes(v["n"][:3])
            for bid, wt in v["w"]:
                if wt >= 0.5 / 255:
                    perj[bidx[bid]].append(qp(v["p"]))
                    furthest[bid] = max(furthest[bid], math.dist(v["p"], world[bid][12:15]))
            group_pts[me["group"]].append(v["p"])
            if shadow:
                ws = [int(round(wt * 255)) for _, wt in w]
                ws[0] += 255 - sum(ws)
                buf += struct.pack("<3hH", *qq, 0) + bytes(j) + bytes(ws) + nrm + b"\xff"
            else:
                tan = bytes(v["t"][:3]) + b"\xff" if tangents and v["t"][:3] != b"\xff\xff\xff" else b"\xc8\xc8\xc8\xff"
                tan = tan[:3] + bytes([lp1_shade.of(v, shade)])      # Paint1 / Paint2
                w0 = int(round(w[0][1] * 32767))
                buf += struct.pack("<3hh", *qq, w0) + nrm + b"\x7f" + tan + bytes(j)
                buf += struct.pack("<HHHH", f16(v["uv"][0]), f16(v["uv"][1]), f16(w[1][1]), f16(w[2][1]))
        counts[fmt] += len(verts)
        istart = len(indices)
        for t in by_mesh[mi]:
            indices += [first + local[k] for k in t]
        mesh_boxes = []
        for ji in sorted(perj):
            W = world[blist[ji]][12:15]
            mesh_boxes.append(bounds_box([tuple(p[a] - W[a] for a in range(3)) for p in perj[ji]], ji))
        boxes += mesh_boxes
        meshes.append(dict(mask=0xFFFF, vcount=len(verts),
                           packed=(me["group"] & 0xFFF) | (mat_map[me["material"]] << 12) | (0xFF << 24),
                           b8=0x21, order=me["order"], stride=20 if shadow else 28, prim=3, vstart=first, voff=fmt,
                           vfmt=fmt, istart=istart, icount=len(indices) - istart, ibase=0, nbox=len(mesh_boxes),
                           batch=len(meshes), imin=first, imax=first + len(verts) - 1, ptr=0))
    if not meshes:   # placeholder (see above): degenerate triangle on bone 0, shadow material, never visible
        materials = [lp2_material([0x80000007, 0x83] + [0] * 38, {})]
        runs[VF_SHADOW4] += struct.pack("<3hH", *q((0.0, 0.0, 0.0)), 0) + bytes(4) + b"\xff\0\0\0" + b"\x7f\x7f\xfe\xff"
        counts[VF_SHADOW4] = 1
        indices = [0, 0, 0]
        boxes = [bounds_box([(0.0, 0.0, 0.0)], 0)]
        meshes.append(dict(mask=0xFFFF, vcount=1, packed=0 | (0xFF << 24), b8=0x21, order=0, stride=20, prim=3,
                           vstart=0, voff=VF_SHADOW4, vfmt=VF_SHADOW4, istart=0, icount=3, ibase=0, nbox=1,
                           batch=0, imin=0, imax=0, ptr=0))
        group_pts[0].append((0.0, 0.0, 0.0))
    run_off = {VF_SKIN4: 0, VF_SHADOW4: len(runs[VF_SKIN4])}
    for m in meshes:
        m["voff"] = run_off[m["voff"]]
    vb = bytes(runs[VF_SKIN4]) + bytes(runs[VF_SHADOW4])
    assert counts[VF_SKIN4] <= 0xFFFF and counts[VF_SHADOW4] <= 0xFFFF
    # groups
    groups = []
    for gid in sorted(group_pts):
        P = group_pts[gid]
        gmn = [min(p[a] for p in P) for a in range(3)]
        gmx = [max(p[a] for p in P) for a in range(3)]
        c = tuple((a + b) / 2 for a, b in zip(gmn, gmx))
        groups.append(struct.pack("<4I", gid, 0, 0, 0) + struct.pack("<4f", *(c + (max(math.dist(p, c) for p in P),))))
    # bone section
    nb = len(blist)
    deq = [S, 0, 0, 0, 0, S, 0, 0, 0, 0, S, 0, mn[0], mn[1], mn[2], 1]
    bone_info, bone_loc, bone_inv = bytearray(), bytearray(), bytearray()
    remap = bytearray(b"\xff" * 256)
    for i, bid in enumerate(blist):
        r = ref[bid]
        par = 255 if r["parent"] is None else bidx[r["parent"]]
        mir = r["mirror"]
        mi = bidx.get(mir, 255) if mir is not None else 255
        off = r["local"][12:15]
        bone_info += struct.pack("<BBBBff3f", bid, par, mi, 0, furthest.get(bid, 0.0), math.sqrt(sum(x * x for x in off)), *off)
        bone_loc += struct.pack("<16f", *r["local"])
        bone_inv += struct.pack("<16f", *mat_mul(deq, mat_inv_affine(r["world"])))
        remap[bid] = i
    bones = bytes(bone_info + bone_loc + bone_inv + remap)
    # layout
    o_bone = 0x80
    o_group = o_bone + len(bones)
    o_tex = o_group + 32 * len(groups)
    o_mesh = o_tex + 64 * len(textures) + 0xA0 * len(materials)
    o_vb = o_mesh + 0x30 * len(meshes) + 4 + 0x90 * len(boxes)
    o_ib = o_vb + len(vb)
    nvert = sum(m["vcount"] for m in meshes)
    out = bytearray(b"MOD\0")
    out += struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, nb, len(meshes), len(materials), nvert, len(indices),
                       len(indices) // 3, len(vb), len(textures), len(groups), o_bone, o_group, o_tex, o_mesh,
                       o_vb, o_ib, 0)
    out += struct.pack("<4f", *(centre + (radius,))) + struct.pack("<4f", *(mn + (0.0,)))
    out += struct.pack("<4f", *(mx + (0.0,))) + struct.pack("<4I", 1000, 3000, 3, 0)
    assert len(out) == 0x80
    out += bones
    for g in groups:
        out += g
    for t in textures:
        b = t.encode("latin1")
        assert len(b) < 64, t
        out += b.ljust(64, b"\0")
    for m in materials:
        out += struct.pack("<40I", *m)
    for m in meshes:
        out += _MESH.pack(*[m[k] for k in MESH_FIELDS])
    out += struct.pack("<I", len(boxes))
    for b in boxes:
        out += b
    out += vb
    out += struct.pack("<%dH" % len(indices), *indices)
    rep = dict(bones=blist, meshes=len(meshes), triangles=len(tris), vertices=nvert, textures=textures,
               materials=len(materials), size=len(out), bbox=[round(x, 1) for x in mn + mx])
    return bytes(out), rep


# ------------------------------------------------------------------ LP2 skinned MOD reader (check / render)
class Lp2Skin:
    def __init__(self, d):
        if d[:4] != b"MOD\0":
            raise ValueError("not a MOD")
        h = struct.unpack_from("<HHHHIIIIIIIIIIIII", d, 4)
        (self.version, self.nbone, self.nmesh, self.nmat, self.nvert, self.nidx, self.ntri, self.vbsize, self.ntex,
         self.ngroup, self.o_bone, self.o_group, self.o_tex, self.o_mesh, self.o_vb, self.o_ib, _r) = h
        self.d = d
        self.bones = Lp2Bones(d) if self.nbone else None
        self.mn = struct.unpack_from("<3f", d, 0x50)
        self.mx = struct.unpack_from("<3f", d, 0x60)
        self.sphere = struct.unpack_from("<4f", d, 0x40)
        self.textures = [d[self.o_tex + 64 * i:self.o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1")
                         for i in range(self.ntex)]
        o = self.o_tex + 64 * self.ntex
        self.mats = [list(struct.unpack_from("<40I", d, o + 0xA0 * i)) for i in range(self.nmat)]
        self.meshes = [dict(zip(MESH_FIELDS, _MESH.unpack_from(d, self.o_mesh + 0x30 * i))) for i in range(self.nmesh)]
        ob = self.o_mesh + 0x30 * self.nmesh
        n = struct.unpack_from("<I", d, ob)[0]
        self.boxes = [d[ob + 4 + 0x90 * i:ob + 4 + 0x90 * (i + 1)] for i in range(n)]
        self.indices = struct.unpack_from("<%dH" % self.nidx, d, self.o_ib)
        self.S = self.bones.inv[0][0] if self.bones else 1.0
        self.qmin = tuple(self.bones.inv[0][12 + a] + self.world(0)[12 + a] for a in range(3)) if self.bones else self.mn

    def world(self, i):
        b = self.bones
        par = b.info[i][1]
        return b.loc[i] if par == 255 else mat_mul(b.loc[i], self.world(par))

    def vertex(self, m, k):
        d, o = self.d, self.o_vb + m["voff"] + m["stride"] * k
        qq = struct.unpack_from("<3h", d, o)
        p = tuple(self.qmin[a] + qq[a] / 32767 * self.S for a in range(3))
        if m["vfmt"] == VF_SKIN4:
            w0 = struct.unpack_from("<h", d, o + 6)[0] / 32767
            w1, w2 = (half(x) for x in struct.unpack_from("<HH", d, o + 24))
            w = [w0, w1, w2, max(0.0, 1 - w0 - w1 - w2)]
            j = d[o + 16:o + 20]
            n = [(x - 127) / 127 for x in d[o + 8:o + 11]]
            uv = tuple(half(x) for x in struct.unpack_from("<HH", d, o + 20))
        elif m["vfmt"] == VF_SHADOW4:
            j, w = d[o + 8:o + 12], [x / 255 for x in d[o + 12:o + 16]]
            n = [(x - 127) / 127 for x in d[o + 16:o + 19]]
            uv = (0.0, 0.0)
        else:
            return None
        return dict(p=p, j=list(j), w=w, n=n, uv=uv)

    def tris(self, m):
        idx = self.indices[m["istart"]:m["istart"] + m["icount"]]
        return [idx[i:i + 3] for i in range(0, len(idx) - 2, 3)]


def check(d):
    """Parse an LP2 skinned MOD and recompute what can be recomputed. Returns a list of problems."""
    m = Lp2Skin(d)
    probs = []
    if m.o_ib + 2 * m.nidx != len(d):
        probs.append("file size %d != index end %d" % (len(d), m.o_ib + 2 * m.nidx))
    if sum(x["nbox"] for x in m.meshes) != len(m.boxes):
        probs.append("box count")
    bi = 0
    for n, me in enumerate(m.meshes):
        if me["vfmt"] not in (VF_SKIN4, VF_SHADOW4):
            bi += me["nbox"]
            continue
        idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
        if idx and (min(idx) < me["imin"] or max(idx) > me["imax"]):
            probs.append("mesh %d indices outside %d..%d" % (n, me["imin"], me["imax"]))
        perj = collections.defaultdict(list)
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            v = m.vertex(me, k)
            if abs(sum(v["w"]) - 1) > 0.01:
                probs.append("mesh %d vertex %d weights sum %.3f" % (n, k, sum(v["w"])))
                break
            for jj, ww in zip(v["j"], v["w"]):
                if ww > 0 and jj >= m.nbone:
                    probs.append("mesh %d vertex %d joint %d >= %d" % (n, k, jj, m.nbone))
                if ww >= 0.5 / 255:
                    perj[jj].append(v["p"])
        for b in m.boxes[bi:bi + me["nbox"]]:
            jn = struct.unpack_from("<I", b, 0)[0]
            W = m.world(jn)[12:15]
            P = perj.get(jn)
            if not P:
                continue
            lo = [min(p[a] for p in P) - W[a] for a in range(3)]
            slo = struct.unpack_from("<3f", b, 32)
            if any(abs(x - y) > 0.05 for x, y in zip(lo, slo)):
                probs.append("mesh %d box j%d min %s calc %s" % (n, jn, [round(x, 2) for x in slo], [round(x, 2) for x in lo]))
        bi += me["nbox"]
    return probs


# ------------------------------------------------------------------ offline render (QA)
class TexAvg:
    """Block-average colour sampler for LP1 TEX (0x70) and LP2 TEX (0x87) DXT1/DXT5."""
    def __init__(self, d):
        self.ok = False
        if d[:4] != b"TEX\0":
            return
        if struct.unpack_from("<H", d, 4)[0] == 0x70:
            self.w, self.h = struct.unpack_from("<HH", d, 0x0C)
            fourcc = d[0x14:0x18]
            cube = (d[6] & 15) == 3
            self.off = struct.unpack_from("<I", d, 0x28 + (0x6C if cube else 0))[0]
            self.bs = 8 if fourcc == b"DXT1" else 16
        else:
            a, b, fmt = struct.unpack_from("<III", d, 8)
            self.w, self.h = (a >> 17) & 0x1FFF, b & 0x1FFF
            self.off = struct.unpack_from("<I", d, 0x14 + (0x6C if (a & 15) == 6 else 0))[0]
            self.bs = 8 if fmt in (19, 25) else 16
        self.d = d
        self.bw, self.bh = max(1, self.w // 4), max(1, self.h // 4)
        self.ok = True

    def at(self, u, v):
        if not self.ok or not (math.isfinite(u) and math.isfinite(v)):
            return (160, 160, 160)
        x = int((u % 1.0) * self.bw) % self.bw
        y = int((v % 1.0) * self.bh) % self.bh
        o = self.off + self.bs * (y * self.bw + x) + (8 if self.bs == 16 else 0)
        if o + 4 > len(self.d):
            return (160, 160, 160)
        c0, c1 = struct.unpack_from("<HH", self.d, o)
        f = lambda c: (((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31)
        a, b = f(c0), f(c1)
        return tuple((a[k] + b[k]) / 2 for k in range(3))


def pose_matrices(model, motion=None, frame=0):
    """Per bone: skinning matrix = invbind x animated world. With no motion, the bind pose."""
    b = model.bones
    n = len(b.ids)
    rot, pos = {}, {}
    if motion is not None:
        for t in motion.tracks:
            if t.usage not in (0, 1) or t.bone == 255:
                continue
            keys = t.keys()
            val = keys[0][1]
            for f, v in keys:
                if f <= frame:
                    val = v
            if t.usage == 0:
                rot[t.bone] = val
            elif t.jtype in (0, 2):
                pos[t.bone] = val
    wm = []
    for i in range(n):
        bid = b.ids[i]
        loc = list(b.loc[i])
        if bid in rot:
            loc = quat_mat(rot[bid], pos.get(bid, loc[12:15]))
        elif bid in pos:
            loc[12:15] = pos[bid]
        par = b.info[i][1]
        wm.append(loc if par == 255 else mat_mul(loc, wm[par]))
    return [mat_mul(b.inv[i], wm[i]) for i in range(n)], wm


def render(models, out, motion=None, frame=0, yaw=0.0, size=(360, 640), texroots=()):
    W, H = size
    zbuf = [1e30] * (W * H)
    img = bytearray([40, 44, 52] * (W * H))
    texc = {}

    def tex(name):
        if name not in texc:
            texc[name] = None
            base = name.split(B)[-1]
            for r in texroots:
                p = os.path.join(r, base + ".tex")
                if os.path.exists(p):
                    texc[name] = TexAvg(open(p, "rb").read())
                    break
        return texc[name]

    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    L = (0.35, 0.6, 0.72)
    allp = []
    prepared = []
    for d in models:
        m = Lp2Skin(d)
        skm, _ = pose_matrices(m, motion, frame)
        for me in m.meshes:
            if me["vfmt"] != VF_SKIN4:
                continue
            mat = m.mats[(me["packed"] >> 12) & 0xFFF]
            bm = tex(m.textures[mat[3] - 1]) if mat[3] else None
            V = {}
            for k in range(me["vstart"], me["vstart"] + me["vcount"]):
                v = m.vertex(me, k)
                qn = tuple((v["p"][a] - m.qmin[a]) / m.S for a in range(3))
                acc = [0.0, 0.0, 0.0]
                for jj, ww in zip(v["j"], v["w"]):
                    if ww <= 0:
                        continue
                    p = xform(qn, skm[jj])
                    for a in range(3):
                        acc[a] += ww * p[a]
                x, y, z = acc
                V[k] = ((x * cy + z * sy, y, -x * sy + z * cy), v["uv"])
                allp.append(V[k][0])
            prepared.append((me, V, m.tris(me), bm))
    if not allp:
        raise ValueError("nothing to draw")
    ymin, ymax = min(p[1] for p in allp), max(p[1] for p in allp)
    xmin, xmax = min(p[0] for p in allp), max(p[0] for p in allp)
    sc = min((H - 20) / max(1.0, ymax - ymin), (W - 20) / max(1.0, xmax - xmin))
    ox, oy = W / 2 - sc * (xmin + xmax) / 2, H / 2 + sc * (ymin + ymax) / 2
    for me, V, tris, bm in prepared:
        for t in tris:
            (a, ua), (b2, ub), (c, uc) = V[t[0]], V[t[1]], V[t[2]]
            e1 = [b2[i] - a[i] for i in range(3)]
            e2 = [c[i] - a[i] for i in range(3)]
            nx, ny, nz = e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
            shade = 0.35 + 0.65 * abs((nx * L[0] + ny * L[1] + nz * L[2]) / ln)
            uv = ((ua[0] + ub[0] + uc[0]) / 3, (ua[1] + ub[1] + uc[1]) / 3)
            col = bm.at(*uv) if bm else (180, 180, 180)
            col = bytes(max(0, min(255, int(c_ * shade))) for c_ in col)
            pts = [(ox + sc * p[0], oy - sc * p[1], p[2]) for p in (a, b2, c)]
            x0, x1 = max(0, int(min(p[0] for p in pts))), min(W - 1, int(max(p[0] for p in pts)) + 1)
            y0, y1 = max(0, int(min(p[1] for p in pts))), min(H - 1, int(max(p[1] for p in pts)) + 1)
            (px0, py0, pz0), (px1, py1, pz1), (px2, py2, pz2) = pts
            den = (py1 - py2) * (px0 - px2) + (px2 - px1) * (py0 - py2)
            if abs(den) < 1e-9:
                continue
            for yy in range(y0, y1 + 1):
                for xx in range(x0, x1 + 1):
                    l0 = ((py1 - py2) * (xx - px2) + (px2 - px1) * (yy - py2)) / den
                    l1 = ((py2 - py0) * (xx - px2) + (px0 - px2) * (yy - py2)) / den
                    l2 = 1 - l0 - l1
                    if l0 < 0 or l1 < 0 or l2 < 0:
                        continue
                    zz = -(l0 * pz0 + l1 * pz1 + l2 * pz2)
                    i = yy * W + xx
                    if zz < zbuf[i]:
                        zbuf[i] = zz
                        img[3 * i:3 * i + 3] = col
    from qa_render import png
    png(out, W, H, img)
    return out


# ------------------------------------------------------------------ build (files under lpc\char)
def lp1_archives_with(name, typ):
    """LP1 archives (source-files\\LP1) holding a resource, header scan only."""
    hits = []
    for f in sorted(os.listdir(SRC1)):
        if not f.endswith(".arc"):
            continue
        d = open(os.path.join(SRC1, f), "rb").read(0x50 * 4096 + 8)
        if d[:4] != b"ARC\0":
            continue
        n = struct.unpack_from("<H", d, 6)[0]
        for i in range(n):
            o = 8 + 0x50 * i
            if o + 0x50 > len(d):
                break
            if d[o:o + 64].split(b"\0")[0].decode("latin1").lower() == name.lower() and \
                    struct.unpack_from("<I", d, o + 64)[0] == typ:
                hits.append(f[:-4])
                break
    return hits


_arcs = {}


def lp1_arc(name):
    if name not in _arcs:
        _arcs[name] = mtlib.Arc(os.path.join(SRC1, name + ".arc"))
    return _arcs[name]


def lp1_resource(arcname, path, typ):
    for e in lp1_arc(arcname).entries:
        if e.name.lower() == path.lower() and e.type == typ:
            return e.data
    for a in lp1_archives_with(path, typ):
        for e in lp1_arc(a).entries:
            if e.name.lower() == path.lower() and e.type == typ:
                return e.data
    raise KeyError(path)


def backup_existing(path, stamp):
    if os.path.exists(path):
        rel = os.path.relpath(path, GAME2)
        dst = os.path.join(BACKUP, stamp, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(path, dst)


def write_new(path, data, stamp):
    """Write only if the content changed; back the old file up first. A changed file is replaced (new inode), so
    game copies with hard links need work\\scratch\\drift\\relink.py afterwards."""
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return False
        backup_existing(path, stamp)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)
    return True


def bake_colour_scale(t2, scale):
    """LP1 textures can carry a colour scale in their header (hm00-04_BM: 0.2196) that LP2's header has no room for.
    Capcom's own LP2 copy (hmf8\\hm00-04_BM) has it baked into the pixels; so do we: both DXT endpoint colours of
    every block are multiplied (DXT1 blocks whose endpoint order flips get their indices remapped)."""
    a, b, fmt = struct.unpack_from("<III", t2, 8)
    if fmt not in (19, 23, 25):
        return t2
    mips, faces = (a >> 4) & 31, (a >> 9) & 0xFF
    w, h = (a >> 17) & 0x1FFF, b & 0x1FFF
    hdr = 0x14 + (0x6C if (a & 15) == 6 else 0)
    offs = struct.unpack_from("<%dI" % (mips * faces), t2, hdr)
    bs = 8 if fmt in (19, 25) else 16
    out = bytearray(t2)

    def sc(c):
        r, g, bl = (c >> 11) & 31, (c >> 5) & 63, c & 31
        return (min(31, int(round(r * scale[0]))) << 11) | (min(63, int(round(g * scale[1]))) << 5) | \
            min(31, int(round(bl * scale[2])))
    for i, o in enumerate(offs):
        m = i % mips
        nb = max(1, (max(1, w >> m) + 3) // 4) * max(1, (max(1, h >> m) + 3) // 4)
        for k in range(nb):
            p = o + bs * k + (8 if bs == 16 else 0)
            c0, c1, idx = struct.unpack_from("<HHI", out, p)
            n0, n1 = sc(c0), sc(c1)
            if bs == 8 and c0 > c1 and n0 <= n1:      # 4-colour block would turn into 3-colour + transparent
                if n0 == n1:
                    idx = 0
                else:
                    n0, n1 = n1, n0
                    idx = sum((((idx >> (2 * t)) & 3) ^ 1) << (2 * t) for t in range(16))
            struct.pack_into("<HHI", out, p, n0, n1, idx)
    return bytes(out)


def empty_chain_files():
    """LP2's own empty rChain / rChainCol (16 bytes each, from the player's story body part) and an empty
    rEffectProvider (CustomParts bk2100's: every array empty). The story parts' providers hang LP2's thermal glow
    lines and lamps on the part's joints; on an LP1 body they float, so LP1 characters get the empty one."""
    p = _lp2_file("arcXmlTmpPC", "CustomParts", "bd2600.arc")
    chn = _arc_entry(p, r"model\hm\hm26\bd2600\bd2600", T_CHAIN2)
    ccl = _arc_entry(p, r"model\hm\hm26\bd2600\bd2600", T_CHAINCOL2)
    epv = _arc_entry(_lp2_file("arcXmlTmpPC", "CustomParts", "bk2100.arc"), r"effect\prov\hm\hm21\bk2100\bk2100", T_EPV2)
    return chn, ccl, epv


def build(names, out_root, dry=False):
    stamp = time.strftime("%Y%m%d-%H%M%S")
    report = dict(time=stamp, chars={})
    lpc_rel = "lpc" + B + "char" + B
    t_tex1, t_mod1 = mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rModel")
    written = []
    for name in names:
        if os.path.exists(STOP):
            print("STOP file: stopping before", name)
            break
        c = CHARS[name]
        t0 = time.time()
        data = lp1_resource(c["arc"], c["model"], t_mod1)
        prefix = lpc_rel + name + B
        code = next((k for k, v in PART_SWAPS.items() if v == name), "2600")   # Grip 2026-11-02: attach joints
        snow = bool(c.get("snow")) and SNOW_LAYER   # SnowFeel 2026-11-28: Wayne's LP1 snow layer kept
        parts, rep = convert(data, prefix, skeleton="pl00", split=True, code=code, name=name, snow_layer=snow)
        whole, rep2 = convert(data, prefix, skeleton="full", split=False, snow_layer=snow)
        files = {}
        for p, d in parts.items():
            files[name + "_" + p + ".mod"] = d
        files[name + "_full.mod"] = whole["full"]
        texs, scales, flat, linear_bm = set(), {}, [], []
        for r in list(rep["parts"].values()) + list(rep2["parts"].values()):
            texs |= set(r["textures"])
        model_dir = c["model"].rsplit(B, 1)[0]
        for t in sorted(texs):
            base = t.split(B)[-1]
            src = lp1_resource(c["arc"], model_dir + B + base, t_tex1)
            files[base + ".tex"], tinfo = lp1_tex.convert(src, base)
            if "_NM" in base.upper() and (src[0x14:0x18] != b"DXT5" or (src[6] >> 4) != 3):
                # not a normal map (hm46's hm61-00/02_NM: DXT1, linear): LP2 reads X from alpha and Y from green,
                # so a DXT1 "normal" gives NaN shading (the head drew as nothing). Flat normal instead.
                files[base + ".tex"] = stage_mod.flat_normal_tex()
                flat.append(base)
                continue
            if "_BM" in base.upper() and tinfo.get("lp2_format") == lp1_tex.FMT_DXT1_LINEAR:
                # LP1 base maps saved as 'linear' (hm46's hm61-00/02_BM, attr 0x02): give them LP2's colour format
                t2 = bytearray(files[base + ".tex"])
                struct.pack_into("<I", t2, 0x10, lp1_tex.FMT_DXT1_COLOUR)
                files[base + ".tex"] = bytes(t2)
                linear_bm.append(base)
            if tinfo.get("scale_lost"):
                scales[base] = tinfo["scale"]
                files[base + ".tex"] = bake_colour_scale(files[base + ".tex"], tinfo["scale"][:3])
        lp1_tex.fix_clear_masks(files)   # Hair1 2026-12-22: LP2 draws no see-through material with a DXT5 mask
        for fn, d in files.items():
            probs = check(d) if fn.endswith(".mod") else []
            if probs:
                print("  CHECK", fn, probs[:5])
            if not dry and write_new(os.path.join(out_root, name, fn), d, stamp):
                written.append(os.path.join(name, fn))
        report["chars"][name] = dict(what=c["what"], source=c["arc"] + ":" + c["model"], bones=rep["bones"],
                                     dropped=rep["dropped_meshes"], parts=rep["parts"], full=rep2["parts"]["full"],
                                     hang_100=rep.get("hang_100"),   # Grip 2026-11-03
                                     textures=sorted(texs), colour_scale_lost=scales, flat_normal=flat, linear_bm=linear_bm, seconds=round(time.time() - t0, 1))
        print("%-6s %s: parts %s, full %d bones %d vertices, %d textures, %.1f s" % (
            name, c["what"], {p: r["triangles"] for p, r in rep["parts"].items()}, len(rep2["parts"]["full"]["bones"]),
            rep2["parts"]["full"]["vertices"], len(texs), time.time() - t0))
    # empty chains + redirect table
    chn, ccl, epv = empty_chain_files()
    def tex_lines(chars):
        out = []
        for ch in sorted(chars):
            d = os.path.join(out_root, ch)
            for fn in sorted(os.listdir(d)) if os.path.isdir(d) else []:
                if fn.endswith(".tex"):
                    p = lpc_rel + ch + B + fn[:-4]
                    out.append("rTexture\t%s\t%s" % (p, p))   # loose file: the hook clears 0x80 and sets 0x01
        return out
    lines = ["# LP1 characters on LP2 humans (Kin, work\\lp1-port\\lp1_char.py; notes\\lp1-characters.md). Generated.",
             "# Load as LPC.ini [LP1Test] ExtraRedirect=...;lpc\\char\\redirect_lp1_chars.txt (LP1 stages only;",
             "# scope = RedirectScene). LP2 1-08's story party parts (hm26 26xx) -> LP1 characters. [LP1Test]",
             "# Characters=1 (src\\lp1\\lp1_chars.cpp) gives each human one code: you 2600 = Wayne, partners 2601 /",
             "# 2602 / 2601. Per part: the model, LP2's empty chain / chain collision, an empty effect provider."]
    for code, ch in PART_SWAPS.items():
        if ch not in report["chars"] and not os.path.exists(os.path.join(out_root, ch, ch + "_bd.mod")):
            continue
        for slot in PARTS:
            lp2 = "model" + B + "hm" + B + "hm" + code[:2] + B + slot + code + B + slot + code
            lines.append("rModel\t%s\t%s%s%s%s_%s" % (lp2, lpc_rel, ch, B, ch, slot))
            lines.append("rChain\t%s\t%sempty" % (lp2, lpc_rel))
            lines.append("rChainCol\t%s\t%sempty" % (lp2, lpc_rel))
            fx = "effect" + B + "prov" + B + "hm" + B + "hm" + code[:2] + B + slot + code + B + slot + code
            lines.append("rEffectProvider\t%s\t%sempty" % (fx, lpc_rel))
    lines += tex_lines(set(PART_SWAPS.values()))
    npc = ["# LP1 NPC whole-model swaps (Kin, lp1_char.py). Generated. OPT-IN, not tested in game yet: add it to",
           "# [LP1Test] ExtraRedirect once LP1's squad (uHm41) is placed in s223 again. LP2's uHm41 draws hmff",
           "# (LP2's own copy of Wayne); this makes it LP1's squad soldier, LP1's own uHm41 model."]
    for lp2, ch in WHOLE_SWAPS.items():
        npc.append("rModel\t%s\t%s%s%s%s_full" % (lp2, lpc_rel, ch, B, ch))
    npc += tex_lines(set(WHOLE_SWAPS.values()))
    table = ("\r\n".join(lines) + "\r\n").encode("latin1")
    table2 = ("\r\n".join(npc) + "\r\n").encode("latin1")
    # Pirate1 2026-12-23: enemy bodies as parts (was Grip's opt-in whole-model table). The part's colour texture must
    # exist or the part is refused; its look comes from the model's own materials (lp1_chars.cpp hkMatSetup).
    en = ["# LP1 enemy humans on LP2's enemy classes (Pirate1 2026-12-23, lp1_char.py ENEMY_PARTS). Generated. Loaded with",
          "# every LP1 stage (lp1_chars.cpp Lp1CharsTables); the part numbers exist only for this."]
    for code, ch in ENEMY_PARTS.items():
        d = os.path.join(out_root, ch)
        bms = sorted(f[:-4] for f in (os.listdir(d) if os.path.isdir(d) else []) if f.endswith(".tex") and "_BM" in f)
        if not bms or not all(os.path.exists(os.path.join(d, "%s_%s.mod" % (ch, s))) for s in PARTS):
            print("enemy body %s: not converted, left out" % ch)
            continue
        for slot in PARTS:
            lp2 = "model" + B + "hm" + B + "hm" + code[:2] + B + slot + code + B + slot + code
            en.append("rModel\t%s\t%s%s%s%s_%s" % (lp2, lpc_rel, ch, B, ch, slot))
            en.append("rTexture\t%s_BM-00_A\t%s%s%s%s" % (lp2, lpc_rel, ch, B, bms[0]))
            en.append("rChain\t%s\t%sempty" % (lp2, lpc_rel))
            en.append("rChainCol\t%s\t%sempty" % (lp2, lpc_rel))
            fx = "effect" + B + "prov" + B + "hm" + B + "hm" + code[:2] + B + slot + code + B + slot + code
            en.append("rEffectProvider\t%s\t%sempty" % (fx, lpc_rel))
    en += tex_lines(set(ENEMY_PARTS.values()))
    table3 = ("\r\n".join(en) + "\r\n").encode("latin1")
    if not dry:
        for fn, d in (("empty.chn", chn), ("empty.ccl", ccl), ("empty.epv", epv), ("redirect_lp1_chars.txt", table),
                      ("redirect_lp1_npcs.txt", table2), ("redirect_lp1_enemies.txt", table3)):
            if write_new(os.path.join(out_root, fn), d, stamp):
                written.append(fn)
        rp = os.path.join(mtlib.WORK, "scratch", "kin", "build_report.json")
        os.makedirs(os.path.dirname(rp), exist_ok=True)
        with open(rp, "w") as f:
            json.dump(report, f, indent=1)
    print("written:", len(written), "files" + (" (" + ", ".join(written[:8]) + (" ..." if len(written) > 8 else "") + ")" if written else ""))
    return report


# ------------------------------------------------------------------ dump / selftest
def dump(d):
    if struct.unpack_from("<H", d, 4)[0] in (0x98, 0x99):
        s = Lp1Skin(d, absolute=True)
        print("LP1 MOD v%x bones %d palettes %s meshes %d mats %d" % (s.m.version, len(s.ids), [len(p) for p in s.pals],
                                                                      len(s.meshes), len(s.mats)))
        bmap, how = map_bones(s, set(reference_skeleton()))
        bmap2, how2 = map_bones(s, PL00)
        for i, bid in enumerate(s.ids):
            print("  %2d id %3d par %3s world (%7.2f %7.2f %7.2f) -> LP2 %3d (%s) / pl00 %3d" % (
                i, bid, s.par[i] if s.par[i] != 255 else "-", *s.world[i], bmap[i], how[i], bmap2[i]))
        for i, me in enumerate(s.meshes):
            print("  mesh %2d grp %3d mat %2d order %2d nw %d pal %d verts %d" % (
                i, me["group"], me["material"], me["order"], me["nw"], me["pal"], me["vcount"]))
        return
    m = Lp2Skin(d)
    print("LP2 MOD v%x bones %d meshes %d mats %d tex %s" % (m.version, m.nbone, m.nmesh, m.nmat, m.textures))
    if m.bones:
        for i, b in enumerate(m.bones.info):
            print("  %2d id %3d par %3s mir %3s off (%.2f %.2f %.2f)" % (i, b[0], b[1] if b[1] != 255 else "-", b[2], *b[6:9]))
    for i, me in enumerate(m.meshes):
        print("  mesh %2d fmt %08x verts %d tris %d grp %d mat %d order %d boxes %d" % (
            i, me["vfmt"], me["vcount"], me["icount"] // 3, me["packed"] & 0xFFF, (me["packed"] >> 12) & 0xFFF,
            me["order"], me["nbox"]))


def selftest():
    bad = 0
    for code in ("2600", "2601", "2602"):
        for slot in PARTS:
            p = _lp2_file("arcXmlTmpPC", "CustomParts", "%s%s.arc" % (slot, code))
            d = _arc_entry(p, "model\\hm\\hm%s\\%s%s\\%s%s" % (code[:2], slot, code, slot, code), T_MODEL2)
            probs = check(d)
            print("%s%s: %s" % (slot, code, "ok" if not probs else probs[:3]))
            bad += bool(probs)
    return bad


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return
    cmd = a[0]
    if cmd == "build":
        out = OUT_DEFAULT
        if "--out" in a:
            out = a[a.index("--out") + 1]
        names = [x for x in a[1:] if not x.startswith("--") and x != out] or list(CHARS)
        # SnowFeel 2026-11-28: the merge train appends --out <copy>\nativePC\lpc-train-data (an lpc root): the
        # characters go into its char\ folder, as they do under game\LP2\nativePC\lpc\char
        if os.path.basename(os.path.normpath(out)).lower() in ("lpc", "lpc-train-data"):
            out = os.path.join(out, "char")
        build(names, out, dry="--dry" in a)
    elif cmd == "convert":
        skel = a[a.index("--skeleton") + 1] if "--skeleton" in a else "pl00"
        parts, rep = convert(open(a[1], "rb").read(), "lpc" + B + "char" + B, skeleton=skel, split="--parts" in a)
        for p, d in parts.items():
            open(a[2] + "_" + p + ".mod", "wb").write(d)
            print(p, rep["parts"][p]["triangles"], "triangles", check(d) or "ok")
    elif cmd == "dump":
        dump(open(a[1], "rb").read())
    elif cmd == "check":
        for f in a[1:]:
            print(f, check(open(f, "rb").read()) or "ok")
    elif cmd == "selftest":
        sys.exit(1 if selftest() else 0)
    elif cmd == "render":
        out = a[a.index("--out") + 1]
        mods = [x for x in a[1:] if x.endswith(".mod") or x.endswith(".rModel")]
        motion, frame, yaw = None, 0, 0.0
        if "--motion" in a:
            sys.path.insert(0, os.path.join(mtlib.WORK, "motion"))
            import lmt
            no = int(a[a.index("--motion") + 1], 0)
            bank = (no >> 8) & 0xF
            arcp = _lp2_file("arcXmlTmpPC", "aPowerOn.arc")
            ld = _arc_entry(arcp, "motion\\hm\\hmf8\\hmf8_%d000\\hmf8_%d000" % (bank, bank), 0x76820D81)
            motion = lmt.LMT(ld).motions[no & 0xFF]
        if "--frame" in a:
            frame = int(a[a.index("--frame") + 1])
        if "--yaw" in a:
            yaw = float(a[a.index("--yaw") + 1])
        roots = sorted({os.path.dirname(os.path.abspath(m)) for m in mods})
        render([open(m, "rb").read() for m in mods], out, motion, frame, yaw, texroots=roots)
        print(out)
    else:
        print(__doc__)


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
