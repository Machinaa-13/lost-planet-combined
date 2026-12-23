"""Pack the add-on for Blender (Edit > Preferences > Add-ons > Install from disk):

    python make_zip.py [out folder]      -> <out>\\io_lostplanet-<version>.zip   (default: work\\scratch\\blender)

The zip holds only our Python code (no game data, no caches)."""
import os, re, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
PKG = os.path.join(HERE, "io_lostplanet")


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.dirname(HERE)), "scratch", "blender")
    ver = re.search(r'"version": \((\d+), (\d+), (\d+)\)', open(os.path.join(PKG, "__init__.py")).read()).groups()
    os.makedirs(out, exist_ok=True)
    path = os.path.join(out, "io_lostplanet-%s.zip" % ".".join(ver))
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for dp, dn, fn in os.walk(PKG):
            dn[:] = [d for d in dn if d != "__pycache__"]
            for f in sorted(fn):
                if f.endswith(".py"):
                    full = os.path.join(dp, f)
                    z.write(full, os.path.relpath(full, HERE))
    print(path)


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
