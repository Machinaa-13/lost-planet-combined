"""Four LP2 parts on one skeleton + an LP2 motion, rendered headless with Workbench (no game data written).

  blender --background --factory-startup --python tests\\bl_parts_preview.py -- <CustomParts folder> <code e.g. 2600>
          <motion .arc> <motion list filter> <slot> <frame> <out.png> [--tex-dir DIR]
"""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__, argv=safeargs.after_dashes())
import bpy  # noqa: E402
import io_lostplanet  # noqa: E402
from io_lostplanet import bl_import  # noqa: E402

a = sys.argv[sys.argv.index("--") + 1:]
parts_dir, code, motion_arc, mfilter, slot, frame, out = a[:7]
texdir = a[a.index("--tex-dir") + 1] if "--tex-dir" in a else None
io_lostplanet.register()
for o in list(bpy.data.objects):
    bpy.data.objects.remove(o)
paths = [os.path.join(parts_dir, "%s%s.arc" % (p, code)) for p in ("hd", "bd", "lg", "bk")]
done, report = bl_import.run_import(bpy.context, paths, dict(scale=0.01, textures="PNG" if texdir else "NONE",
                                                             tex_dir=texdir, filter="%s" % code, share_armature=True))
print("PREVIEW imported", done, report[:4])
arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
print("PREVIEW armature bones", len(arm.data.bones), "armatures", sum(1 for o in bpy.data.objects if o.type == "ARMATURE"))
bpy.context.view_layer.objects.active = arm
r = bpy.ops.import_anim.lostplanet_lmt(filepath=motion_arc, entry=mfilter, slots=slot)
print("PREVIEW motion", r)
sc = bpy.context.scene
sc.frame_set(int(frame))
cam_data = bpy.data.cameras.new("cam")
cam = bpy.data.objects.new("cam", cam_data)
sc.collection.objects.link(cam)
cam.location = (1.4, -3.4, 0.1)
cam.rotation_euler = (1.57, 0, 0.40)
cam_data.lens = 40
sc.camera = cam
sc.render.engine = "BLENDER_WORKBENCH"
sc.display.shading.color_type = "TEXTURE" if texdir else "MATERIAL"
sc.display.shading.light = "STUDIO"
sc.render.resolution_x, sc.render.resolution_y = 640, 800
sc.render.filepath = out
bpy.ops.render.render(write_still=True)
print("PREVIEW wrote", out)
