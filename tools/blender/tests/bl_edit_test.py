"""Edit tests INSIDE Blender (headless). Each step checks the exported model with the add-on's own decoder.

  blender --background --factory-startup --python tests\\bl_edit_test.py -- <part .arc> <model name> <out dir>
          [--lpc <nativePC of a TEST copy>] [--mod-name blender] [--lp1 <LP1 .arc> <LP1 model>]

  1 recolour: tint the base texture (slot 0) -> export (edited texture + model referencing it)
  2 reshape: scale one visible mesh by 1.15 around its centre -> export -> positions scaled, quantisation refit
  3 new part: a new mesh (UV sphere) rigged with the add-on's Rig operator (weights copied from the part) -> export
  4 LP1 (optional): import an LP1 character bound to the LP2 armature -> export as an LP2 part
--lpc writes test 1 as an LPC redirect (lpc\\<mod>\\..., lpc\\redirect_<mod>.txt) into that folder.
"""
import os, sys, traceback, math

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__, argv=safeargs.after_dashes())
import bpy  # noqa: E402
import io_lostplanet  # noqa: E402
from io_lostplanet import bl_import, bl_export, bl_ui, common  # noqa: E402
from io_lostplanet.formats import mod2, tex, layouts  # noqa: E402

try:
    import numpy as np
except ImportError:
    np = None

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, ok, detail))
    print("EDIT %-40s %s %s" % (name, "PASS" if ok else "FAIL", detail))


def decode_ok(data):
    m = mod2.Model(data)
    P = m.primitives()
    bad = 0
    for p in P:
        for t in p.tris:
            if min(t) < 0 or max(t) >= len(p.verts):
                bad += 1
        for v in p.verts:
            if "skin" in v:
                if abs(sum(w for _, w in v["skin"]) - 1) > 0.02 or any(j >= max(1, len(m.bones)) for j, w in v["skin"] if w > 0):
                    bad += 1
    return m, P, bad


def import_part(arc_path, name, texdir):
    items = [x for x in bl_import.gather(arc_path, "") if x[2].replace("\\", "/").endswith(name)]
    game, d, res, src, a = items[0]
    report = []
    finder = common.Finder(arc_path, a, [])
    coll, arm = bl_import.import_lp2(bpy.context, d, res, src, finder, dict(scale=0.01, textures="PNG", tex_dir=texdir),
                                     report)
    return coll, arm, d, report


def main():
    a = sys.argv[sys.argv.index("--") + 1:]
    arc_path, name, out = a[0], a[1], a[2]
    lpc = a[a.index("--lpc") + 1] if "--lpc" in a else None
    modname = a[a.index("--mod-name") + 1] if "--mod-name" in a else "blender"
    lp1 = (a[a.index("--lp1") + 1], a[a.index("--lp1") + 2]) if "--lp1" in a else None
    os.makedirs(out, exist_ok=True)
    io_lostplanet.register()
    texdir = os.path.join(out, "textures")
    coll, arm, orig, rep = import_part(arc_path, name, texdir)
    print("import report:", rep[:5])
    objs = bl_export.model_objects(coll)
    # ---- 1 recolour
    try:
        mat = next(m for m in bpy.data.materials if m.get("lp_model") == coll.name and m.node_tree
                   and m.node_tree.nodes.get("lp_slot_0") and m.node_tree.nodes["lp_slot_0"].image)
        img = mat.node_tree.nodes["lp_slot_0"].image
        w, h = img.size
        px = np.empty(w * h * 4, np.float32)
        img.pixels.foreach_get(px)
        px = px.reshape(-1, 4)
        grey = px[:, :3].mean(1)
        px[:, 0] = np.clip(grey * 1.6 + 0.15, 0, 1)      # strong orange-red tint, easy to see in game
        px[:, 1] = np.clip(grey * 0.55, 0, 1)
        px[:, 2] = np.clip(grey * 0.2, 0, 1)
        img.pixels.foreach_set(px.ravel())
        report = []
        data, jobs = bl_export.export_model(coll, {}, report)
        texs = bl_export.export_textures(jobs, False, report)
        check("recolour: model unchanged", data == orig, "%d bytes" % len(data))
        check("recolour: one edited texture", len(texs) == 1, ", ".join(texs))
        for pth, td in texs.items():
            t = tex.parse(td)
            check("recolour: texture decodes", t.width == w and t.height == h, "%dx%d fmt %d mips %d" % (t.width, t.height, t.format, t.mips))
        written = bl_export.write_redirect(lpc or os.path.join(out, "nativePC"), modname, coll, data, texs, report)
        tab = open(written[-1], encoding="latin1").read()
        check("recolour: redirect table replaces the texture by name", "rTexture	" + list(texs)[0] + "	lpc" in tab, tab.splitlines()[-1])
        print("written:", written)
    except Exception:
        traceback.print_exc()
        check("recolour", False, traceback.format_exc().splitlines()[-1])
    # ---- 2 reshape
    try:
        ob = next(o for o in objs if "Bridge" not in layouts.layout(int(o["lp_vfmt"], 16)).name)
        me = ob.data
        c = sum((v.co for v in me.vertices), me.vertices[0].co * 0) / len(me.vertices)
        for v in me.vertices:
            v.co = c + (v.co - c) * 1.15
        report = []
        data, jobs = bl_export.export_model(coll, {}, report)
        m, P, bad = decode_ok(data)
        d2, _ = bl_export.export_model(coll, dict(rebuild_shadows=True), report)
        m2, P2, bad2 = decode_ok(d2)
        check("reshape: shadow casters rebuilt", bad2 == 0 and len(P2) < len(P), "%d -> %d meshes; %s" % (len(P), len(P2), report[-1:]))
        check("reshape: decodes, weights / indices valid", bad == 0, "%d problems; %s" % (bad, report[:2]))
        mo = mod2.Model(orig)
        check("reshape: bounds grew or stayed", all(m.bmax[i] >= mo.bmax[i] - 2 * mo.quant()[1] / 32767 and m.bmin[i] <= mo.bmin[i] + 2 * mo.quant()[1] / 32767
                                                     for i in range(3)),
              "min %s max %s (was %s %s) quant %s was %s" % (m.bmin[:3], m.bmax[:3], mo.bmin[:3], mo.bmax[:3],
                                                              m.quant(), mo.quant()))
        with open(os.path.join(out, "reshaped.mod"), "wb") as f:
            f.write(data)
        bpy.ops.ed.undo_push()
        for v in me.vertices:     # back
            v.co = c + (v.co - c) / 1.15
    except Exception:
        traceback.print_exc()
        check("reshape", False, traceback.format_exc().splitlines()[-1])
    # ---- 3 new part
    try:
        bpy.ops.mesh.primitive_uv_sphere_add(radius=0.09, location=(0.0, -0.2, 0.36))   # on the chest (hips = origin)
        sph = bpy.context.active_object
        sph.name = "new_pouch"
        bpy.ops.object.select_all(action="DESELECT")
        sph.select_set(True)
        objs[0].select_set(True)
        bpy.context.view_layer.objects.active = objs[0]
        r = bpy.ops.lostplanet.rig_part(weights="TRANSFER", limit=4)
        check("new part: rig operator", r == {"FINISHED"} and len(sph.vertex_groups) > 0, "%d groups" % len(sph.vertex_groups))
        report = []
        data, jobs = bl_export.export_model(coll, {}, report)
        m, P, bad = decode_ok(data)
        check("new part: exported with the part", len(P) == len(mod2.Model(orig).meshes) + 1 and bad == 0,
              "%d meshes, %d problems, %s" % (len(P), bad, report[:2]))
        newp = P[-1]
        check("new part: layout from material", newp.layout.name in ("IASkinTB4wt", "IASkinTOB4wt"), newp.layout.name)
        with open(os.path.join(out, "with_new_part.mod"), "wb") as f:
            f.write(data)
    except Exception:
        traceback.print_exc()
        check("new part", False, traceback.format_exc().splitlines()[-1])
    # ---- 4 LP1 onto LP2
    if lp1:
        try:
            bpy.context.view_layer.objects.active = arm
            arm.select_set(True)
            opts = dict(scale=0.01, textures="NONE", bind_lp2=True, use_active_armature=True, filter=lp1[1])
            done, report = bl_import.run_import(bpy.context, [lp1[0]], opts)
            c1 = bpy.data.collections[done[0]]
            c1["lp_res_path"] = "lpc\\blender\\lp1_part"
            data, jobs = bl_export.export_model(c1, {}, report)
            m, P, bad = decode_ok(data)
            check("LP1 -> LP2 part", bad == 0 and len(m.bones) > 5, "%d meshes %d bones %d problems %s" % (len(P), len(m.bones), bad, report[:3]))
            with open(os.path.join(out, "lp1_as_lp2.mod"), "wb") as f:
                f.write(data)
        except Exception:
            traceback.print_exc()
            check("LP1 -> LP2 part", False, traceback.format_exc().splitlines()[-1])
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, "edit_test.blend"))
    print("EDIT summary: %d / %d passed" % (sum(1 for r in RESULTS if r[1]), len(RESULTS)))


main()
