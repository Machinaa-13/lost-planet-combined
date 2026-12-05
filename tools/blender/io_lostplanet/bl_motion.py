"""LP2 motion (LMT v0x38, rMotionList) import onto an imported LP2 armature, for previewing parts on the skeleton.
Local rotation / translation tracks by bone ID; root motion, scale and IK goal tracks are left out (preview only)."""
import math, os

import bpy
from bpy.props import FloatProperty, StringProperty
from bpy_extras.io_utils import ImportHelper
from mathutils import Matrix

from . import common
from .common import mat_to_bl
from .formats import arc, lmt

T_LMT = arc.T_LMT2


def quat_mat(q, t):
    """LP2 joint local matrix (row-major, row vectors) from a quaternion (x, y, z, w) and a translation."""
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    return [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
            2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
            2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
            t[0], t[1], t[2], 1]


def _sample(keys, f, quat):
    """keys: [(start frame, value)], linear between keys (quaternions: nlerp on the short way)."""
    if f <= keys[0][0] or len(keys) == 1:
        return keys[0][1]
    for (f0, a), (f1, b) in zip(keys, keys[1:]):
        if f0 <= f <= f1:
            u = (f - f0) / max(1e-6, f1 - f0)
            if quat and sum(x * y for x, y in zip(a, b)) < 0:
                b = tuple(-x for x in b)
            return tuple(x + (y - x) * u for x, y in zip(a, b))
    return keys[-1][1]


def parse_slots(text, n):
    out = []
    for part in (text or "0").split(","):
        part = part.strip()
        if not part:
            continue
        if "-" in part:
            a, b = part.split("-", 1)
            out += list(range(int(a, 0), int(b, 0) + 1))
        else:
            out.append(int(part, 0))
    return [k for k in out if 0 <= k < n]


def apply_motion(arm_ob, mot, name, s, step=1):
    arm = arm_ob.data
    bones = {}
    for b in arm.bones:
        bid = common.bone_id(b)
        if bid is not None:
            bones[bid] = b
    rot, pos = {}, {}
    # IK chains (a track with joint type != 0, e.g. 0x29 leg goals): LP2 solves the chain's next two joints at run
    # time, and their stored tracks are goals, not local transforms. Preview leaves those chains at their bind pose.
    ik = set()
    for t in mot.tracks:
        if t.jtype not in (0,):
            ik |= {t.bone, t.bone + 1, t.bone + 2}
    for t in mot.tracks:
        if t.bone not in bones or t.jtype not in (0,) or t.bone in ik:
            continue
        if t.usage == 0:
            rot[t.bone] = t.keys()
        elif t.usage == 1:
            pos[t.bone] = t.keys()
    act = bpy.data.actions.new(name)
    arm_ob.animation_data_create()
    arm_ob.animation_data.action = act
    last = max(1, mot.frames - 1)
    for bid in sorted(set(rot) | set(pos)):
        b = bones[bid]
        pb = arm_ob.pose.bones[b.name]
        pb.rotation_mode = "QUATERNION"
        rest_rel = (b.parent.matrix_local.inverted() @ b.matrix_local) if b.parent else b.matrix_local.copy()
        loc_lp = list(b["lp_local"]) if "lp_local" in b.keys() else None
        rest_q = None
        if loc_lp is None:
            continue
        frames = sorted({0, last} | {k[0] for k in rot.get(bid, [])} | {k[0] for k in pos.get(bid, [])})
        frames = sorted(set(frames) | set(range(0, last + 1, max(1, step * 4))))
        for f in frames:
            if bid in rot:
                q = _sample(rot[bid], f, True)
                M = quat_mat(q, (0, 0, 0))
            else:
                M = list(loc_lp)
            t = _sample(pos[bid], f, False) if bid in pos else loc_lp[12:15]
            M[12], M[13], M[14] = t[0], t[1], t[2]
            rel = mat_to_bl(M, s)
            pb.matrix_basis = rest_rel.inverted() @ rel
            pb.keyframe_insert("rotation_quaternion", frame=f + 1)
            pb.keyframe_insert("location", frame=f + 1)
    return act


class LP_OT_import_lmt(bpy.types.Operator, ImportHelper):
    """Import LP2 motions (.lmt, or the motion lists in an .arc) onto the active LP2 armature as actions"""
    bl_idname = "import_anim.lostplanet_lmt"
    bl_label = "Import LP2 motion (preview)"
    bl_options = {"REGISTER", "UNDO"}

    filename_ext = ".lmt"
    filter_glob: StringProperty(default="*.lmt;*.arc", options={"HIDDEN"})
    entry: StringProperty(name="Motion list in .arc", default="",
                          description="Part of the motion list's path inside the .arc (e.g. hmf8_1000); empty = first")
    slots: StringProperty(name="Motions", default="0", description="Slot numbers, e.g. 0-4,20")

    def execute(self, context):
        arm_ob = context.view_layer.objects.active
        if arm_ob is None or arm_ob.type != "ARMATURE":
            self.report({"ERROR"}, "make an imported LP2 armature the active object")
            return {"CANCELLED"}
        path = self.filepath
        if path.lower().endswith(".arc"):
            a = arc.Arc(path)
            es = [e for e in a.of_type(T_LMT) if self.entry.lower() in e.name.lower()]
            if not es:
                self.report({"ERROR"}, "no motion list matching %r" % self.entry)
                return {"CANCELLED"}
            d, label = es[0].data, es[0].name.split("\\")[-1]
        else:
            d, label = open(path, "rb").read(), os.path.splitext(os.path.basename(path))[0]
        try:
            L = lmt.LMT(d)
        except ValueError as ex:
            self.report({"ERROR"}, str(ex))
            return {"CANCELLED"}
        s = float(arm_ob.get("lp_scale", 0.01))
        made = []
        for k in parse_slots(self.slots, len(L.motions)):
            mot = L.motions[k]
            if mot is None:
                continue
            act = apply_motion(arm_ob, mot, "%s_%03d" % (label, k), s)
            made.append(act.name)
        if not made:
            self.report({"WARNING"}, "no motions in those slots")
            return {"CANCELLED"}
        context.scene.frame_start = 1
        context.scene.frame_end = int(max(a.frame_range[1] for a in (bpy.data.actions[n] for n in made)))
        self.report({"INFO"}, "%d motion(s): %s" % (len(made), ", ".join(made[:6])))
        return {"FINISHED"}


def menu_import(self, context):
    self.layout.operator(LP_OT_import_lmt.bl_idname, text="Lost Planet 2 motion (.lmt / .arc)")


def register():
    bpy.utils.register_class(LP_OT_import_lmt)
    bpy.types.TOPBAR_MT_file_import.append(menu_import)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(menu_import)
    bpy.utils.unregister_class(LP_OT_import_lmt)
