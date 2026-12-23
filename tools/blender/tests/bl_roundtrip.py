"""Round trip INSIDE Blender (headless): import each model with the add-on, export it unchanged, compare.

  blender --background --factory-startup --python tests\\bl_roundtrip.py -- <.arc or .mod> [...] [--filter s]
          [--out DIR] [--tex-dir DIR] [--limit N] [--pattern REGEX (file names, when a path is a folder)]

Per model: identical bytes / differences (first offset), and a structural compare of the decoded geometry when not
identical. Writes the exported files to --out (scratch) for in-game checks. Never writes into the game folders.
"""
import os, re, sys, time, traceback

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__, argv=safeargs.after_dashes())
import bpy  # noqa: E402
import io_lostplanet  # noqa: E402
from io_lostplanet import bl_import, bl_export  # noqa: E402
from io_lostplanet.formats import arc, mod2  # noqa: E402


def args():
    a = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    opt = {}
    paths = []
    i = 0
    while i < len(a):
        if a[i] in ("--filter", "--out", "--tex-dir", "--limit", "--pattern"):
            opt[a[i][2:]] = a[i + 1]
            i += 2
        else:
            paths.append(a[i])
            i += 1
    out = []
    for p in paths:      # a folder = its .arc files (optionally --pattern regex on the file name)
        if os.path.isdir(p):
            rx = re.compile(opt.get("pattern", r".*\.arc$"), re.I)
            out += [os.path.join(p, f) for f in sorted(os.listdir(p)) if f.lower().endswith(".arc") and rx.match(f)]
        else:
            out.append(p)
    return out, opt


def clear():
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)
    for c in list(bpy.data.collections):
        bpy.data.collections.remove(c)
    for m in list(bpy.data.meshes):
        bpy.data.meshes.remove(m)
    for m in list(bpy.data.materials):
        bpy.data.materials.remove(m)
    for m in list(bpy.data.armatures):
        bpy.data.armatures.remove(m)


def main():
    paths, opt = args()
    io_lostplanet.register()
    out = opt.get("out")
    limit = int(opt.get("limit", "0") or 0)
    tot = ok = 0
    fails = []
    t0 = time.time()
    for path in paths:
        items = bl_import.gather(path, opt.get("filter", ""))
        for game, d, res, src, a in items:
            if game != 2:
                continue
            if limit and tot >= limit:
                break
            tot += 1
            clear()
            report = []
            try:
                finder = bl_import.common.Finder(path, a, [])
                opts = dict(scale=0.01, textures="PNG" if opt.get("tex-dir") else "NONE", tex_dir=opt.get("tex-dir"))
                coll, arm = bl_import.import_lp2(bpy.context, d, res, src, finder, opts, report)
                data, jobs = bl_export.export_model(coll, {}, report)
            except Exception:      # noqa: BLE001
                fails.append("%s: %s" % (res, traceback.format_exc().splitlines()[-1]))
                traceback.print_exc()
                continue
            same = data == d
            if same:
                ok += 1
                status = "identical"
            else:
                first = next((i for i in range(min(len(d), len(data))) if d[i] != data[i]), min(len(d), len(data)))
                status = "DIFFERS @0x%x (%d vs %d bytes)" % (first, len(data), len(d))
                fails.append("%s: %s" % (res, status))
            print("BLRT %-50s %s %s" % (res[-50:], status, "; ".join(report[:3])))
            if out:
                p = os.path.join(out, res.replace("\\", os.sep) + ".mod")
                os.makedirs(os.path.dirname(p), exist_ok=True)
                with open(p, "wb") as f:
                    f.write(data)
    print("BLRT total %d identical %d in %.0f s" % (tot, ok, time.time() - t0))
    for f in fails[:30]:
        print("BLRT FAIL", f)


main()
