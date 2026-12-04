"""Shared helpers: coordinates, bone names, matrices, add-on preferences, resource search."""
import json, os, re, struct

import bpy
from mathutils import Matrix, Vector

from .formats import arc

ADDON = __package__

# LP2 (y up, cm, character faces +z, its right side at -x) -> Blender (z up, metres by default, faces -y)
C3 = Matrix(((1, 0, 0), (0, 0, -1), (0, 1, 0)))
C3T = C3.transposed()


def to_bl(p, s):
    return (p[0] * s, -p[2] * s, p[1] * s)


def from_bl(b, s):
    return (b[0] / s, b[2] / s, -b[1] / s)


def nrm_to_bl(n):
    return (n[0], -n[2], n[1])


def nrm_from_bl(b):
    return (b[0], b[2], -b[1])


def mat_to_bl(m, s):
    """LP2 row-major row-vector 4x4 (list of 16) -> Blender Matrix in Blender space."""
    R = Matrix(((m[0], m[4], m[8]), (m[1], m[5], m[9]), (m[2], m[6], m[10])))
    t = Vector((m[12], m[13], m[14]))
    R2 = C3 @ R @ C3T
    t2 = (C3 @ t) * s
    out = R2.to_4x4()
    out.translation = t2
    return out


def mat_from_bl(M, s):
    R2 = M.to_3x3()
    R = C3T @ R2 @ C3
    t = (C3T @ M.translation) / s
    return [R[0][0], R[1][0], R[2][0], 0.0, R[0][1], R[1][1], R[2][1], 0.0, R[0][2], R[1][2], R[2][2], 0.0,
            t[0], t[1], t[2], 1.0]


# ------------------------------------------------------------------ bone names (LP2 human skeleton IDs)
HUMAN = {0: "Centre", 1: "Hips", 2: "R_Thigh", 3: "R_Calf", 4: "R_Foot", 5: "L_Thigh", 6: "L_Calf", 7: "L_Foot",
         8: "UpperBody", 9: "Chest", 10: "Neck", 11: "Head", 12: "R_Clavicle", 13: "R_UpperArm", 14: "R_Forearm",
         15: "R_Hand", 16: "L_Clavicle", 17: "L_UpperArm", 18: "L_Forearm", 19: "L_Hand", 20: "R_WeaponPoint",
         21: "L_WeaponPoint", 24: "R_Wrist", 25: "L_Wrist", 26: "R_Finger1", 27: "R_Finger2", 28: "R_Finger3",
         29: "L_Finger1", 30: "L_Finger2", 31: "L_Finger3", 40: "HipExtra0", 41: "HipExtra1", 42: "HipExtra2",
         44: "R_ChestExtra", 45: "L_ChestExtra", 46: "R_UpperArmTwist", 47: "L_UpperArmTwist", 100: "BackWeapon",
         101: "L_ForearmGadget"}
LP1_HUMAN = {0: "Hips", 1: "R_Thigh", 2: "R_Calf", 3: "R_Foot", 4: "L_Thigh", 5: "L_Calf", 6: "L_Foot",
             7: "UpperBody", 8: "Chest", 9: "Neck", 10: "Head", 11: "R_Clavicle", 12: "R_UpperArm", 13: "R_Forearm",
             14: "R_Hand", 15: "L_Clavicle", 16: "L_UpperArm", 17: "L_Forearm", 18: "L_Hand", 19: "R_WeaponPoint",
             20: "L_WeaponPoint"}
_ID_RE = re.compile(r"^j(\d{1,3})(?:_|$)")


def bone_name(bid, human=False, lp1=False):
    tab = LP1_HUMAN if lp1 else HUMAN
    if human and bid in tab:
        return "j%03d_%s" % (bid, tab[bid])
    return "j%03d" % bid


def bone_id(bone):
    """LP2 bone ID of a Blender bone / edit bone: custom property lp_id, else the jNNN name prefix."""
    try:
        if "lp_id" in bone.keys():
            return int(bone["lp_id"])
    except (AttributeError, TypeError):
        pass
    m = _ID_RE.match(bone.name)
    if m:
        return int(m.group(1))
    return None


def id_from_name(name):
    m = _ID_RE.match(name)
    return int(m.group(1)) if m else None


# ------------------------------------------------------------------ preferences / resource search
def prefs():
    try:
        return bpy.context.preferences.addons[ADDON].preferences
    except (KeyError, AttributeError):
        return None


def index_path():
    return os.path.join(bpy.utils.user_resource("CONFIG"), "io_lostplanet_index.json")


_INDEX = None


def load_index():
    global _INDEX
    if _INDEX is None:
        try:
            with open(index_path(), "r", encoding="utf-8") as f:
                _INDEX = json.load(f)
        except (OSError, ValueError):
            _INDEX = {}
    return _INDEX


def build_index(root, report=None):
    """Scan every .arc under root (headers only) -> {lower resource path + '.' + ext: [arc paths]}. Saved in Blender's
    config folder; names only, no game data."""
    global _INDEX
    idx = {}
    n = 0
    for dp, dn, fn in os.walk(root):
        if os.sep + "lpc" + os.sep in dp + os.sep:
            continue
        for f in fn:
            if not f.lower().endswith(".arc"):
                continue
            p = os.path.join(dp, f)
            try:
                with open(p, "rb") as fh:
                    h = fh.read(8)
                    if h[:4] != b"ARC\0":
                        continue
                    cnt = struct.unpack_from("<H", h, 6)[0]
                    tab = fh.read(0x50 * cnt)
            except OSError:
                continue
            n += 1
            for i in range(cnt):
                o = 0x50 * i
                name = tab[o:o + 64].split(b"\0")[0].decode("latin1").lower()
                typ = struct.unpack_from("<I", tab, o + 64)[0]
                ext = arc.EXT2.get(typ) or arc.EXT1.get(typ)
                if ext in ("tex", "mod"):
                    idx.setdefault(name + "." + ext, []).append(p)
    _INDEX = idx
    os.makedirs(os.path.dirname(index_path()), exist_ok=True)
    with open(index_path(), "w", encoding="utf-8") as f:
        json.dump(idx, f)
    return n, len(idx)


class Finder:
    """Find a texture referenced by a model: the model's own .arc, sibling .arcs with the same stem (LP2 keeps a
    custom part's colour textures in <part><colour>.arc next to <part>.arc), an unpacked folder, the user's extra
    folders, then the index built from the game folder (preferences)."""

    def __init__(self, src_path, arc_obj=None, extra=()):
        self.src = src_path
        self.arcs = []
        self.dirs = []
        if arc_obj is not None:
            self.arcs.append(arc_obj)
        d = os.path.dirname(src_path)
        if src_path.lower().endswith(".arc"):
            stem = os.path.splitext(os.path.basename(src_path))[0].lower()
            try:
                sib = sorted(f for f in os.listdir(d) if f.lower().endswith(".arc") and f.lower().startswith(stem)
                             and f.lower() != os.path.basename(src_path).lower())
            except OSError:
                sib = []
            self._lazy = [os.path.join(d, f) for f in sib[:64]]
        else:
            self._lazy = []
            # loose file from an unpacked archive: walk up to find the folder the resource paths start from
            self.dirs.append(d)
            p = d
            for _ in range(8):
                p2 = os.path.dirname(p)
                if p2 == p:
                    break
                self.dirs.append(p2)
                p = p2
        for e in extra:
            if e and os.path.isdir(e):
                self.dirs.append(e)
            elif e and e.lower().endswith(".arc") and os.path.isfile(e):
                self._lazy.append(e)
        self._opened = {}

    def _arc(self, p):
        if p not in self._opened:
            try:
                self._opened[p] = arc.Arc(p)
            except (OSError, ValueError):
                self._opened[p] = None
        return self._opened[p]

    def find(self, res, typ=arc.T_TEX2, ext="tex"):
        rel = res.replace("/", "\\")
        for a in self.arcs:
            e = a.find(rel, typ)
            if e:
                return e.data, "%s|%s" % (a.path, e.name)
        for p in self._lazy:
            a = self._arc(p)
            e = a.find(rel, typ) if a else None
            if e:
                return e.data, "%s|%s" % (p, e.name)
        for d in self.dirs:
            f = os.path.join(d, rel + "." + ext)
            if os.path.isfile(f):
                return open(f, "rb").read(), f
        for p in load_index().get(rel.lower() + "." + ext, [])[:4]:
            a = self._arc(p)
            e = a.find(rel, typ) if a else None
            if e:
                return e.data, "%s|%s" % (p, e.name)
        return None, None


def safe_name(s, n=60):
    s = re.sub(r"[^A-Za-z0-9_.\-]+", "_", s)
    return s[-n:]
