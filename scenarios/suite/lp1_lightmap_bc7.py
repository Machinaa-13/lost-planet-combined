"""Look7 (2026-12-22): LP1 stages load their baked lightmaps as BC7 (src\\lp1\\lp1_lm7.cpp, [LP1Look] SmoothLightmaps=1,
lpc\\lm7\\*.txt written by stage_mod.py), notes\\engine\\rendering.md "Lightmaps as BC7".
  - the table is loaded and the GPU has BC7 (lm7.on 1, lm7.lines > 0);
  - loading s104 sends its lightmap requests to the twins (lm7.hits rises);
  - every light map has its table line and BC7 file (lm7.failed 0; else a WARNING in LPC.log, Look9 2026-12-23);
  - the picture at a snow view has less colour blotch than with the BC1 bakes: the blotch is the sd of (G - (R + B) / 2)
    after an 8 x 8 mean (one BC1 block is wider than that on the near snow), same view, same paused moment rule;
  - lm7.on 0 and a reload: no twin requested."""
NAME = "LP1 lightmaps load as BC7 (no green / purple blotches)"
NEEDS = None
TAGS = ("lp1", "render", "look")
XFAIL = None
# s104 route view r01 (snow slope at the start), and the dim lower street s4
VIEWS = {"r01": (1192, -17124, 7479, -275, -17424, 8338, 60), "s4": (-5147, -17564, 2756, -5747, -17964, 2156, 50)}


def blotch(s, path):
    import os
    import numpy as np
    from PIL import Image
    for _ in range(200):                          # the PNG is written a moment later: wait for its end (IEND)
        if os.path.exists(path) and os.path.getsize(path) > 12:
            with open(path, "rb") as fh:
                fh.seek(-12, 2)
                if fh.read(12)[4:8] == b"IEND":
                    break
        s.sleep(0.1)
    a = np.asarray(Image.open(path).convert("RGB"), np.float32)
    h, w = a.shape[0] // 8 * 8, a.shape[1] // 8 * 8
    a = a[h // 2:h, :w].reshape(-1, 8, w // 8, 8, 3).mean((1, 3))          # the ground half of the picture
    t = a[..., 1] - (a[..., 0] + a[..., 2]) / 2
    # local: against the 5 x 5 mean, so the stage's own tint (lights, fog) doesn't count
    k = np.pad(t, 2, mode="edge")
    m = sum(k[i:i + t.shape[0], j:j + t.shape[1]] for i in range(5) for j in range(5)) / 25.0
    return float((t - m).std())


def shoot(s):
    out = {}
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    for v, p in VIEWS.items():
        s.ok("freecam", "pose", *p)
        s.sleep(2.5)
        out[v] = blotch(s, s.shot())
    s.call("freecam", "off")
    return out


def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.write("shot.hideHud", 1)
    s.check("BC7 lightmaps on", s.read("lm7.on") == 1 and s.read("lm7.lines") > 0, on=s.read("lm7.on"), lines=s.read("lm7.lines"))
    s.warp("lp1 223"); h0 = s.read("lm7.hits")
    s.warp("lp1 104"); h1 = s.read("lm7.hits")
    s.check("s104 asks for its BC7 lightmaps", h1 - h0 >= 20, hits=h1 - h0)
    s.check("every light map listed and there", s.read("lm7.failed") == 0, failed=s.read("lm7.failed"))   # Look9: black scenery
    on = shoot(s)
    s.write("lm7.on", 0)
    s.warp("lp1 223"); s.warp("lp1 104")
    s.check("off: no twin requested", s.read("lm7.hits") == h1, hits=s.read("lm7.hits") - h1)
    off = shoot(s)
    for v in VIEWS:
        s.number("blotch_%s_bc7" % v, round(on[v], 3)); s.number("blotch_%s_bc1" % v, round(off[v], 3))
    s.check("less colour blotch than the BC1 bakes", all(on[v] < off[v] for v in VIEWS), bc7=on, bc1=off)
