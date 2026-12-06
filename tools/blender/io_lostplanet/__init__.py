"""Lost Planet model tools for Blender: import LP2 (MOD v0xC5) and LP1 (MOD v0x99) models with skeleton, skin
weights, UV sets and materials / textures, edit them, and export back to LP2's MOD v0xC5 and TEX.

Reads only files from the user's own game install (loose files, unpacked folders or .arc archives). Ships no game
data. Part of Lost Planet Combined (work\\tools\\blender\\io_lostplanet); docs: notes\\tools\\blender-addon.md.
"""

bl_info = {
    "name": "Lost Planet models (LP2 / LP1 .mod, .tex, .arc)",
    "author": "Lost Planet Combined",
    "version": (1, 0, 0),
    "blender": (3, 6, 0),
    "location": "File > Import / Export > Lost Planet; 3D View > Sidebar > Lost Planet",
    "description": "Import LP2 / LP1 models, export LP2 models and textures (parts and skins)",
    "category": "Import-Export",
}

if "bpy" in locals():
    import importlib
    from .formats import layouts, mod2, mod1, tex, arc, lmt
    from . import common, bl_import, bl_export, bl_ui, bl_motion
    for m in (layouts, mod2, mod1, tex, arc, lmt, common, bl_import, bl_export, bl_ui, bl_motion):
        importlib.reload(m)

import bpy  # noqa: E402
from . import bl_import, bl_export, bl_ui, bl_motion  # noqa: E402


def register():
    bl_ui.register()
    bl_import.register()
    bl_export.register()
    bl_motion.register()


def unregister():
    bl_motion.unregister()
    bl_export.unregister()
    bl_import.unregister()
    bl_ui.unregister()
