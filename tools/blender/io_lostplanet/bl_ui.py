"""Preferences, the Lost Planet sidebar panel and the modding helpers (rig a new part, LP2 materials, texture
slots)."""
import json, os, struct

import bpy
from bpy.props import EnumProperty, IntProperty, StringProperty

from . import common

SLOT_LABELS = ["Base (BM)", "Normal (NM)", "Mask (MM)", "Lightmap (LM)", "slot 4", "Alpha mask (AM)", "Cube (CM)",
               "slot 7", "slot 8"]


class LP_Prefs(bpy.types.AddonPreferences):
    bl_idname = common.ADDON

    texture_dir: StringProperty(name="Texture folder", subtype="DIR_PATH", default="",
                                description="Where decoded textures go when the .blend isn't saved yet "
                                            "(default: Documents\\LP Blender\\textures)")
    game_dir: StringProperty(name="LP2 nativePC folder", subtype="DIR_PATH", default="",
                             description="Your own LP2 install's nativePC folder (read only): indexed so textures "
                                         "kept in other archives are found")
    search_paths: StringProperty(name="Extra search paths", default="",
                                 description="More folders (unpacked archives) or .arc files to look for textures in, "
                                             "separated by ;")

    def draw(self, context):
        col = self.layout.column()
        col.prop(self, "texture_dir")
        col.prop(self, "search_paths")
        row = col.row()
        row.prop(self, "game_dir")
        row.operator(LP_OT_build_index.bl_idname, text="Build texture index")
        idx = common.load_index()
        col.label(text="Index: %d resources" % len(idx) if idx else "Index: not built")


class LP_OT_build_index(bpy.types.Operator):
    """Index the resource names in every .arc of your LP2 nativePC folder (names only), so textures stored in other
    archives (e.g. a part's colour archives) are found on import"""
    bl_idname = "lostplanet.build_index"
    bl_label = "Build Lost Planet texture index"

    def execute(self, context):
        p = common.prefs()
        root = bpy.path.abspath(p.game_dir) if p else ""
        if not root or not os.path.isdir(root):
            self.report({"ERROR"}, "set the LP2 nativePC folder first")
            return {"CANCELLED"}
        n, k = common.build_index(root)
        self.report({"INFO"}, "indexed %d archives, %d resources" % (n, k))
        return {"FINISHED"}


def model_of(ob):
    if ob is None:
        return None
    name = ob.get("lp_model")
    if name and name in bpy.data.collections:
        return bpy.data.collections[name]
    for c in ob.users_collection:
        if "lp_res_path" in c.keys():
            return c
    return None


class LP_OT_rig_part(bpy.types.Operator):
    """Make the selected meshes parts of the active Lost Planet model: parent them to its armature, add the
    Armature modifier, copy the model's first material if they have none, and (optionally) copy skin weights from
    the model's nearest imported mesh. Select your new meshes, then the model's mesh or armature last (active)"""
    bl_idname = "lostplanet.rig_part"
    bl_label = "Rig to LP skeleton"
    bl_options = {"REGISTER", "UNDO"}

    weights: EnumProperty(name="Weights", default="TRANSFER", items=(
        ("TRANSFER", "Copy from part", "Nearest-face weights from the model's imported meshes"),
        ("KEEP", "Keep mine", "Keep the vertex groups the mesh has")))
    limit: IntProperty(name="Max weights per vertex", default=4, min=1, max=8,
                       description="LP2's human layout takes 4 (1 for rigid VS / props)")

    def execute(self, context):
        act = context.view_layer.objects.active
        coll = model_of(act)
        if act is not None and act.type == "ARMATURE":
            arm = act
            coll = next((c for c in bpy.data.collections if c.get("lp_armature") == act.name), coll)
        else:
            arm = bpy.data.objects.get(coll.get("lp_armature", "")) if coll else None
        if coll is None or arm is None:
            self.report({"ERROR"}, "make an imported LP model's mesh or armature the active object")
            return {"CANCELLED"}
        sources = [o for o in coll.all_objects if o.type == "MESH" and "lp_mesh" in o.keys() and o.vertex_groups]
        done = 0
        for ob in context.selected_objects:
            if ob == act or ob.type != "MESH" or ob in sources:
                continue
            if ob.name not in coll.objects:
                coll.objects.link(ob)
            ob["lp_model"] = coll.name
            mw = ob.matrix_world.copy()
            ob.parent = arm
            ob.matrix_world = mw
            if not any(m.type == "ARMATURE" for m in ob.modifiers):
                md = ob.modifiers.new("Armature", "ARMATURE")
                md.object = arm
            if not ob.data.materials and sources and sources[0].data.materials:
                ob.data.materials.append(sources[0].data.materials[0])
            if self.weights == "TRANSFER" and sources:
                self.transfer(context, ob, sources)
            # bake the object transform into the mesh: LP2 meshes live in model space
            if ob.matrix_world != arm.matrix_world:
                m = arm.matrix_world.inverted() @ ob.matrix_world
                ob.data.transform(m)
                ob.matrix_world = arm.matrix_world.copy()
            self.limit_weights(context, ob)
            done += 1
        self.report({"INFO"}, "rigged %d mesh(es) to %s" % (done, arm.name))
        return {"FINISHED"}

    def transfer(self, context, ob, sources):
        src = min(sources, key=lambda s: (s.matrix_world.translation - ob.matrix_world.translation).length)
        for vg in src.vertex_groups:
            if vg.name not in ob.vertex_groups:
                ob.vertex_groups.new(name=vg.name)
        md = ob.modifiers.new("LP weights", "DATA_TRANSFER")
        md.object = src
        md.use_vert_data = True
        md.data_types_verts = {"VGROUP_WEIGHTS"}
        md.vert_mapping = "POLYINTERP_NEAREST"
        md.layers_vgroup_select_src = "ALL"
        md.layers_vgroup_select_dst = "NAME"
        with context.temp_override(object=ob, active_object=ob):
            bpy.ops.object.modifier_move_to_index(modifier=md.name, index=0)
            bpy.ops.object.modifier_apply(modifier=md.name)

    def limit_weights(self, context, ob):
        if not ob.vertex_groups:
            return
        with context.temp_override(object=ob, active_object=ob):
            bpy.ops.object.vertex_group_limit_total(group_select_mode="ALL", limit=self.limit)
            bpy.ops.object.vertex_group_normalize_all(group_select_mode="ALL", lock_active=False)


class LP_OT_copy_material(bpy.types.Operator):
    """Give the active object's active material slot LP2 material data copied from an imported LP2 material
    (shader words and texture slots); then change its texture slot paths / images"""
    bl_idname = "lostplanet.copy_material"
    bl_label = "Copy LP2 material data"
    bl_options = {"REGISTER", "UNDO"}

    source: StringProperty(name="From material", default="")

    def invoke(self, context, event):
        return context.window_manager.invoke_props_dialog(self)

    def draw(self, context):
        self.layout.prop_search(self, "source", bpy.data, "materials")

    def execute(self, context):
        ob = context.view_layer.objects.active
        src = bpy.data.materials.get(self.source)
        if ob is None or ob.active_material is None or src is None or "lp_words" not in src.keys():
            self.report({"ERROR"}, "pick an imported LP2 material (it has LP2 data)")
            return {"CANCELLED"}
        dst = ob.active_material
        for k in list(src.keys()):
            if k.startswith("lp_"):
                dst[k] = src[k]
        return {"FINISHED"}


class LP_OT_set_texture(bpy.types.Operator):
    """Set an LP2 texture slot of the active material: the resource path the model will reference and (optionally)
    an image to export to it"""
    bl_idname = "lostplanet.set_texture"
    bl_label = "Set LP2 texture slot"
    bl_options = {"REGISTER", "UNDO"}

    slot: IntProperty(name="Slot", default=0, min=0, max=8)
    path: StringProperty(name="Resource path", default="", description="e.g. lpc\\mymod\\bd2600_BM-00 (no extension)")
    image: StringProperty(name="Image", default="")

    def invoke(self, context, event):
        m = context.view_layer.objects.active.active_material
        self.path = m.get("lp_tex%d" % self.slot, "") if m else ""
        return context.window_manager.invoke_props_dialog(self)

    def draw(self, context):
        self.layout.prop(self, "path")
        self.layout.prop_search(self, "image", bpy.data, "images")

    def execute(self, context):
        m = context.view_layer.objects.active.active_material
        if m is None:
            return {"CANCELLED"}
        m["lp_tex%d" % self.slot] = self.path.replace("/", "\\")
        img = bpy.data.images.get(self.image) if self.image else None
        if img is not None:
            m.use_nodes = True
            nt = m.node_tree
            node = nt.nodes.get("lp_slot_%d" % self.slot) or nt.nodes.new("ShaderNodeTexImage")
            node.name = "lp_slot_%d" % self.slot
            node.label = "LP %s" % SLOT_LABELS[self.slot]
            node.image = img
            img["lp_res"] = self.path
            if "lp_format" not in img.keys():
                img["lp_format"] = {0: 19, 1: 31, 2: 25, 3: 32, 5: 25, 6: 32}.get(self.slot, 19)
        return {"FINISHED"}


class LP_PT_panel(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "Lost Planet"
    bl_label = "Lost Planet"

    def draw(self, context):
        lay = self.layout
        ob = context.view_layer.objects.active
        col = lay.column(align=True)
        col.operator("import_scene.lostplanet_mod", text="Import .mod / .arc", icon="IMPORT")
        col.operator("export_scene.lostplanet_mod", text="Export LP2 model", icon="EXPORT")
        coll = model_of(ob)
        if coll is not None:
            box = lay.box()
            box.label(text="Model: %s" % coll.name, icon="OUTLINER_COLLECTION")
            box.label(text=coll.get("lp_res_path", ""))
            box.label(text="from: %s" % os.path.basename(coll.get("lp_source", "").split("|")[0]))
        lay.operator(LP_OT_rig_part.bl_idname, icon="ARMATURE_DATA")
        if ob is None or ob.type != "MESH":
            return
        box = lay.box()
        box.label(text="Mesh: %s" % ob.name, icon="MESH_DATA")
        for k, lab in (("lp_group", "Group (part / break piece)"), ("lp_lod", "LOD mask (255 = all)"),
                       ("lp_order", "Draw order")):
            if k in ob.keys():
                box.prop(ob, '["%s"]' % k, text=lab)
        if "lp_vfmt" in ob.keys():
            from .formats import layouts
            try:
                box.label(text="Vertex layout: %s" % layouts.layout(int(ob["lp_vfmt"], 16)).name)
            except KeyError:
                box.label(text="Vertex layout: %s" % ob["lp_vfmt"])
        m = ob.active_material
        if m is None:
            return
        box = lay.box()
        box.label(text="Material: %s" % m.name, icon="MATERIAL")
        if "lp_words" not in m.keys():
            box.label(text="no LP2 data", icon="ERROR")
            box.operator(LP_OT_copy_material.bl_idname)
            return
        w = struct.unpack("<2I", bytes.fromhex(m["lp_words"][:16]))
        box.label(text="flags %08X  features %08X" % w)
        for k in range(9):
            row = box.row(align=True)
            row.label(text=SLOT_LABELS[k])
            row.prop(m, '["lp_tex%d"]' % k, text="")
            op = row.operator(LP_OT_set_texture.bl_idname, text="", icon="IMAGE_DATA")
            op.slot = k
        box.operator(LP_OT_copy_material.bl_idname, text="Copy LP2 data from another material")


CLASSES = (LP_Prefs, LP_OT_build_index, LP_OT_rig_part, LP_OT_copy_material, LP_OT_set_texture, LP_PT_panel)


def register():
    for c in CLASSES:
        bpy.utils.register_class(c)


def unregister():
    for c in reversed(CLASSES):
        bpy.utils.unregister_class(c)
