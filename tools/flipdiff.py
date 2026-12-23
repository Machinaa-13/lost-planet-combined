#!/usr/bin/env python3
"""NVIDIA FLIP perceptual difference for LP1-vs-ours picture pairs (Rig, 2026-11-24).

FLIP (NVlabs, BSD-3, `pip install flip-evaluator`, in tools\\venv-compare) gives a per-pixel error map of what a viewer
would notice flipping between two pictures (colour, edges, at a given viewing distance) and its mean (0 = same,
1 = all different). Unlike review.py's D map it does NOT ignore grading: a brighter / bluer / blurrier picture scores.
So D says "shape or layout differs", FLIP says "looks different", and both together separate grading from geometry.

    python work\\tools\\flipdiff.py pair <lp1.png> <ours.png> [--out map.png] [--size 1280x360]
    python work\\tools\\flipdiff.py batch <jobs.json>          [[lp1, ours, out_png_or_null], ...] -> JSON list on stdout
    python work\\tools\\flipdiff.py sheet out.png "LP1=<pattern>" "ours=<pattern>" -- <frames...>
        drop-in for Cine2's work\\scratch\\cine2\\sheet2.py (same arguments): its two columns plus a FLIP column
        (magma map, mean error per row in the cell). Patterns use {:04d}-style formatting with the frame number.

Numbers: mean (0..1), p95, pct_over_05 (% of pixels with error > 0.5: clearly visible). Pictures are compared at
--size (default: the LP1 picture's size, at most 1280 wide) and 67 pixels per degree (FLIP's default: a monitor at
arm's length). Runs under tools\\venv-compare automatically (python -I).
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
VENV_PY = os.path.join(ROOT, "tools", "venv-compare", "Scripts", "python.exe")


def _venv():
    try:
        import flip_evaluator  # noqa: F401
    except ImportError:
        r = subprocess.run([VENV_PY, "-I", os.path.abspath(__file__)] + sys.argv[1:])
        sys.exit(r.returncode)


def flip_files(ref, test, out_png=None, size=None, max_w=1280):
    import numpy as np
    import flip_evaluator as flip
    from PIL import Image
    a = Image.open(ref).convert("RGB")
    b = Image.open(test).convert("RGB")
    if size is None:
        w, h = a.size
        if w > max_w:
            w, h = max_w, round(h * max_w / w)
        size = (w, h)
    a = a.resize(size, Image.LANCZOS) if a.size != size else a
    b = b.resize(size, Image.LANCZOS) if b.size != size else b
    A = np.asarray(a, dtype=np.float32) / 255.0
    B = np.asarray(b, dtype=np.float32) / 255.0
    emap, mean, _ = flip.evaluate(A, B, "LDR", applyMagma=False)
    emap = np.asarray(emap, dtype=np.float32)
    if emap.ndim == 3:
        emap = emap[..., 0]
    res = {"lp1": ref, "ours": test, "size": list(size), "mean": round(float(mean), 4),
           "p95": round(float(np.percentile(emap, 95)), 4), "pct_over_05": round(100 * float((emap > 0.5).mean()), 2)}
    if out_png:
        Image.fromarray(magma(emap)).save(out_png)
        res["map"] = out_png
    return res, emap


def magma(e):
    import numpy as np
    from matplotlib import cm
    return (cm.magma(np.clip(e, 0, 1))[..., :3] * 255).astype(np.uint8)


def sheet(out, cols, frames, TW=480, TH=270):
    from PIL import Image, ImageDraw
    import numpy as np
    img = Image.new("RGB", (TW * (len(cols) + 1), TH * len(frames)))
    d = ImageDraw.Draw(img)
    rows = []
    for r, f in enumerate(frames):
        paths = []
        for c, (lab, pat) in enumerate(cols):
            p = pat.format(f)
            paths.append(p)
            try:
                img.paste(Image.open(p).convert("RGB").resize((TW, TH)), (c * TW, r * TH))
            except OSError:
                pass
            d.text((c * TW + 6, r * TH + 4), "%s f%d" % (lab, f), fill=(255, 255, 0))
        x = len(cols) * TW
        if len(paths) >= 2 and all(os.path.exists(p) for p in paths[:2]):
            res, emap = flip_files(paths[0], paths[1], size=(TW * 2, TH * 2))
            img.paste(Image.fromarray(magma(emap)).resize((TW, TH)), (x, r * TH))
            d.text((x + 6, r * TH + 4), "FLIP f%d mean %.3f  >0.5: %.1f%%" % (f, res["mean"], res["pct_over_05"]),
                   fill=(255, 255, 255))
            rows.append({"frame": f, **{k: res[k] for k in ("mean", "p95", "pct_over_05")}})
        else:
            d.text((x + 6, r * TH + 4), "FLIP f%d: a picture is missing" % f, fill=(255, 80, 80))
    img.save(out)
    return rows


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__); return 2
    _venv()
    cmd = argv[0]
    if cmd == "pair":
        out = argv[argv.index("--out") + 1] if "--out" in argv else None
        size = tuple(int(x) for x in argv[argv.index("--size") + 1].split("x")) if "--size" in argv else None
        res, _ = flip_files(argv[1], argv[2], out, size)
        print(json.dumps(res, indent=1)); return 0
    if cmd == "batch":
        out = []
        for job in json.load(open(argv[1])):
            try:
                out.append(flip_files(job[0], job[1], job[2] if len(job) > 2 else None)[0])
            except Exception as e:
                out.append({"lp1": job[0], "ours": job[1], "error": str(e)})
        print(json.dumps(out)); return 0
    if cmd == "sheet":
        k = argv.index("--")
        cols = [a.split("=", 1) for a in argv[2:k]]
        rows = sheet(argv[1], cols, [int(x) for x in argv[k + 1:]])
        print(argv[1])
        print(json.dumps(rows)); return 0
    print(__doc__); return 2


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
