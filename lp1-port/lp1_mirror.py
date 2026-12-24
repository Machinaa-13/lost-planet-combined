#!/usr/bin/env python3
r"""LP1 mirror floors as room-captured environment cubes (Gloss, 2026-11-24; parity s223-VI03, WP-N).

LP1 draws s223's two glossy floors (the start room and the raised room next to it; s221 / s222 / s224 have the same
kind) with two uMirror units (scheduler tool\mission00\s223scr00): planar render-to-texture cameras whose 512 targets
(scr\stage2\s223\mirror512c_AM, mirror512s224a_AM, 40-byte RT stubs in the floor materials' _AM slot) the floor's
XfMaterialStandard samples in screen space (XfSamplerScreenMap), HDR-decoded (rgb / a), distorted by the normal map,
then  colour += (mirror + specular) * mask.rgb * AO * (1 - saturate((1 - N.V)^5 * F.x + F.y))  with F =
gXfFresnelFactor = LP1 material +0x40 / +0x44.

LP2's DX11 scenery shader (lightmap template, ps 73f2bde00811ac61 in a RenderDoc capture of s223) has no screen-space
mirror sampler, but its cube reflection has the same shape:  colour += cube(reflect(V, N)) / cube.a * fEnvMapPower *
mask.g * (1 - saturate((1 - N.V)^5 * fFresnelFactor + fFresnelBias)) * (lightmap.g when fLegacyShadowMask = 1) *
(1 - dynamic shadow * fEnvMapMask).  The LP2 material words +0x40 / +0x44 / +0x4C are fFresnelFactor / fFresnelBias /
fEnvMapPower (template 0 / 0 / 0.8, read back from the capture's CBMaterial).  So the closest data-only match is:
the floor materials keep LP1's own fresnel words, and their _CM slot gets a cube captured in our game at the mirror
(this tool), so the floor reflects the room (doorway, walls) with LP1's angle dependence.  What a cube can't do:
parallax (one centre per mirror), moving things (characters, effects), and LP1's exact planar geometry.

    python lp1_mirror.py capture <copy> [--stage s223]       shoot the 6 faces of every mirror of the stage in a running
                                                             copy (door: free camera, fov 90, HUD / party / player hidden)
                                                             -> shared-inputs\mirror_faces\<stage>\<rt name>\px.png ...
    python lp1_mirror.py build [--stage s223] [--out <game>\nativePC\lpc] [--size 256] [--blur 0.6] [--gamma 1.8]
                                                             faces -> lpc\scr\stage2\<stage>\lpc_<rt name>_CM.tex
                                                             (BC3 cube, LP2 TEX v0x87 type 6, the stage's SH block)
stage_mod.py then puts the cube in the _CM slot of every material whose LP1 _AM is that mirror target
(stage_mod.MIRROR_FLOORS).  Needs numpy + Pillow (build / capture only; stage_mod stays stdlib).
"""
import argparse
import json
import os
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
# Pipeline2 2026-12-02: the captured faces are a non-git input: shared-inputs\mirror_faces (every checkout sees it; the
# merge train / install run `build` from clean checkouts). The old scratch folder only when shared-inputs has none.
FACES_ROOT = os.path.join(getattr(mtlib, "SHARED_INPUTS", os.path.join(mtlib.ROOT, "shared-inputs")), "mirror_faces")
if not os.path.isdir(FACES_ROOT) and os.path.isdir(os.path.join(mtlib.WORK, "scratch", "mirror_faces")):
    FACES_ROOT = os.path.join(mtlib.WORK, "scratch", "mirror_faces")
# Map223 2026-12-02 (s223-VI03, review r04..r06): LP1's raised-room floor reflects the yellow stripes / red logo faintly;
# our cube's colours came out much more saturated. Saturation of the cube's colours per stage (1 = as shot).
SATURATION = {"s223": 0.35}


def faces_root(stage):
    return FACES_ROOT

# LP1's uMirror units (s223scr00: mPos, mRectSize, mFar 5000, mBlur (0.002, 0.0025), RT 512) and where we capture.
# The cube centre is the mirror's own centre 15 cm above its plane (the floor points a player looks at; a cube has no
# parallax, so the room's walls and doorway come out at the right place only near this point).
MIRRORS = {
    "s223": {
        "mirror512c_AM": dict(lp1_pos=(19142.3, 1.1, -48917.5), rect=(2300, 2250), centre=(19142.3, 16.0, -48917.5),
                              floor_y=0.0, what="start room floor (s223-04 Metal-04 / Metal-15)"),
        "mirror512s224a_AM": dict(lp1_pos=(16882.3, 73.1, -49194.5), rect=(1700, 2000),
                                  centre=(16882.3, 86.0, -49194.5), floor_y=70.4,
                                  what="raised room floor (s223-00 material 48, s223_BM-11)"),
    },
    # Cine9 2026-12-02 (m01-CS12, d22x00 cuts 7 / 9 / 31 / 64: LP1's corridor reflects its ceiling lights): the
    # corridor is the demo's own set scr\stage2\s222\s222 (lp1_demo_scenery.py), its four mirrors are d22x00's uMirror
    # records (mFar 5000, mBlur 0.002). Captured in our game during d22x00 (paused at f1598, s222 on screen, `interior
    # raw on` so the cube holds the ungraded picture): capture <copy> --stage s222 --keep-time.
    # Doors1 2026-12-24: hot = the ceiling lamps' own light (Light222's lightmap x its scale 10: 8.2 over the lamps' area, peak 13.1, x base map 0.95;
    # the capture stops at white; 2.5 is FITTED on the streaks of LP1's picture 4057 = f4067: 2.0 none, 2.5 747 bright pixels, 3.0 2560, LP1 619): LP1's floor mirrors them as sharp white streaks. size / blur: LP1's mirror is a
    # 512 target over one screen with mBlur 0.002 (1 of its pixels), a cube face covers 90 degrees.
    "s222": {
        "mirror512_AM": dict(lp1_pos=(19142.3, -1000.0, -33097.5), rect=(2300, 20000), centre=(19142.3, -985.0, -33097.5),
                             floor_y=-1000.0, what="corridor floor (wall_A / wall_B / wall_Gate)", size=1024, blur=0.5, hot=2.5),
        "mirror512b_AM": dict(lp1_pos=(19176.3, -480.0, -22069.5), rect=(2350, 2300), centre=(19142.3, -600.0, -22069.5),
                              floor_y=None, what="slanted corridor walls, far end (wall_Gate)", size=512, blur=0.6, hot=2.5),
        "mirror512d_AM": dict(lp1_pos=(19176.3, -506.0, -44076.5), rect=(2350, 2300), centre=(19142.3, -600.0, -44076.5),
                              floor_y=None, what="slanted corridor walls, gate end (wall_Do)", size=512, blur=0.6, hot=2.5),
        "mirror512c_AM": dict(lp1_pos=(19142.3, 1.1, -34849.5), rect=(2300, 30500), centre=(19142.3, 16.0, -34849.5),
                              floor_y=1.1, what="upper floors (ko-roomA / wall_Do / wall_Gate)", size=512, blur=0.6, hot=2.5),
    },
}

FACES = ("px", "nx", "py", "ny", "pz", "nz")   # D3D cube face order


# ------------------------------------------------------------------ capture (door)
def door(copy, *a):
    r = subprocess.run([sys.executable, os.path.join(mtlib.WORK, "door", "door.py"), "--instance", copy,
                        "--agent", os.environ.get("LPC_AGENT", "gloss")] + [str(x) for x in a],
                       capture_output=True, text=True, creationflags=0x08000000)
    try:
        return json.loads(r.stdout)
    except ValueError:
        return {"raw": (r.stdout + r.stderr)[-400:]}


def capture(copy, stage, keep_time=False):
    """Our game, not LP1: the floor isn't a mirror there yet (no recursion) and the light is ours. Camera looking
    along each world axis at fov 90 (vertical; 3D is Hor+), the centre square of the 16:9 shot. Faces are stored as
    shot (no flips); build() turns them into D3D's cube layout (measured seams: looking +z, -x is on the right)."""
    from PIL import Image
    out = {}
    door(copy, "write", "shot.hideHud", 1)
    door(copy, "write", "shot.hideParty", 1)
    door(copy, "hideclass", "cCustomParts::uCustomModel", "on")
    if not keep_time:   # Cine9 2026-12-02: --keep-time keeps a paused cut-scene paused (its set stays on screen)
        door(copy, "time", "resume")
    door(copy, "freecam", "on")
    try:
        for rt, m in MIRRORS[stage].items():
            d = os.path.join(faces_root(stage), stage, rt)
            os.makedirs(d, exist_ok=True)
            c = m["centre"]
            dirs = {"px": (1, 0, 0), "nx": (-1, 0, 0), "pz": (0, 0, 1), "nz": (0, 0, -1),
                    "py": (0, 1, -0.001), "ny": (0, -1, -0.001)}
            for f, v in dirs.items():
                door(copy, "freecam", "pose", *c, *[c[i] + 1000 * v[i] for i in range(3)], 90)
                time.sleep(1.5)
                a = door(copy, "shot")
                time.sleep(0.8)
                if not a.get("file"):
                    raise RuntimeError("shot failed: %s" % a)
                im = Image.open(a["file"]).convert("RGB")
                w, h = im.size
                im.crop(((w - h) // 2, 0, (w - h) // 2 + h, h)).save(os.path.join(d, f + ".png"))
            out[rt] = d
    finally:
        door(copy, "freecam", "off")
        door(copy, "hideclass", "cCustomParts::uCustomModel", "off")
        door(copy, "write", "shot.hideParty", 0)
    return out


# ------------------------------------------------------------------ build (cube TEX)
def _c565(r, g, b):
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def _bc1(px):
    """4-colour BC1 colour block (as BC3's colour half): endpoints = darkest / brightest texel by luma."""
    lum = [r * 3 + g * 6 + b for r, g, b in px]
    hi, lo = px[lum.index(max(lum))], px[lum.index(min(lum))]
    c0, c1 = _c565(*hi), _c565(*lo)
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    if c0 < c1:
        c0, c1 = c1, c0

    def unpack(c):
        return ((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)
    p0, p1 = unpack(c0), unpack(c1)
    pal = [p0, p1, tuple((2 * x + y) // 3 for x, y in zip(p0, p1)), tuple((x + 2 * y) // 3 for x, y in zip(p0, p1))]
    bits = 0
    for i, (r, g, b) in enumerate(px):
        k = min(range(4), key=lambda j: (pal[j][0] - r) ** 2 + (pal[j][1] - g) ** 2 + (pal[j][2] - b) ** 2)
        bits |= k << (2 * i)
    return struct.pack("<HHI", c0, c1, bits)


def _bc3_face(rgb):
    """rgb: HxWx3 uint8 -> BC3 blocks (alpha 255: decode rgb / a = rgb)."""
    h, w = rgb.shape[:2]
    out = bytearray()
    alpha = b"\xff\xff" + bytes(6)
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            blk = rgb[by:by + 4, bx:bx + 4].reshape(-1, 3)
            out += alpha + _bc1([tuple(int(v) for v in p) for p in blk])
    return bytes(out)


def _bc3_face_hdr(rgb):
    """rgb: HxWx3 float, may be above 1 -> BC3 blocks, colour / m with alpha 1 / m (m = the pixel's brightest channel, at
    least 1): the scenery shader divides by alpha, so the pixel comes back at its full light."""
    import numpy as np
    m = np.maximum(1.0, rgb.max(2))
    q = np.clip(np.rint(rgb / m[..., None] * 255.0), 0, 255).astype(np.uint8)
    al = np.clip(np.rint(255.0 / m), 1, 255).astype(int)
    h, w = m.shape
    out = bytearray()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            a = al[by:by + 4, bx:bx + 4].reshape(-1)
            hi, lo = int(a.max()), int(a.min())
            if hi == lo:
                out += bytes((hi, hi)) + bytes(6)
            else:       # hi > lo: 8 steps, index 0 = hi, 1 = lo, 2..7 between
                pal = np.array([hi, lo] + [((7 - k) * hi + k * lo) / 7.0 for k in range(1, 7)])
                bits = 0
                for i, k in enumerate(np.abs(a[:, None] - pal[None]).argmin(1)):
                    bits |= int(k) << (3 * i)
                out += bytes((hi, lo)) + bits.to_bytes(6, "little")
            out += _bc1([tuple(int(v) for v in p) for p in q[by:by + 4, bx:bx + 4].reshape(-1, 3)])
    return bytes(out)


def oriented_faces(d):
    """Shots -> D3D cube faces. Side faces: the shot has the next face clockwise on its right (+z shot: -x on the
    right), D3D wants +x's right edge to be -z: mirror them. Up face (shot aimed 0.001 toward -z): its top edge
    touches +z, D3D's +y face has -z at the top: flip vertically. Down face likewise."""
    import numpy as np
    from PIL import Image
    f = {n: np.asarray(Image.open(os.path.join(d, n + ".png")).convert("RGB")) for n in FACES}
    return {"px": f["px"][:, ::-1], "nx": f["nx"][:, ::-1], "pz": f["pz"][:, ::-1], "nz": f["nz"][:, ::-1],
            "py": f["py"][::-1, :], "ny": f["ny"][::-1, :]}


def _blur(a, sigma):
    """Gaussian blur of one float channel, edges repeated."""
    import numpy as np
    if sigma <= 0:
        return a
    n = max(1, int(3 * sigma + 0.5))
    k = np.exp(-0.5 * (np.arange(-n, n + 1) / sigma) ** 2)
    k /= k.sum()
    for ax in (0, 1):
        p = np.pad(a, [(n, n) if x == ax else (0, 0) for x in (0, 1)], mode="edge")
        a = np.apply_along_axis(lambda v: np.convolve(v, k, "valid"), ax, p)
    return a


def build_cube(d, sh_from, size=256, blur=0.6, gamma=1.8, down_rgb=None, sat=1.0, hot=None):
    """Face shots (display colours) -> LP2 cube TEX. Colours go back to linear with gamma (the shader adds the cube
    to albedo x light before the tone map) and are stored as they are (alpha 1: rgb / a = rgb); the strength is
    the material's fEnvMapPower (stage_mod.MIRROR_GAIN). hot (Doors1 2026-12-24): what the capture shows as white (all channels
    from 243 up, full from 253: the lamps have a bright rim) is a lamp with this much light; kept above 1 in the cube (_bc3_face_hdr). blur = Gaussian sigma in output texels (LP1's mBlur 0.002-0.0025 of its 512
    target, plus its normal-map distortion). The down face (never seen by a floor) is the mean of the side faces'
    lower halves. SH block (+0x14, 0x6C bytes) from sh_from (the stage's lpc_area_CM: the scenery ambient)."""
    import numpy as np
    from PIL import Image, ImageFilter
    faces = oriented_faces(d)
    out = []
    for n in FACES:
        if hot:     # the light is blurred, not the picture of it
            f = faces[n].astype(np.float64)
            k = np.clip((f.min(2) - 243.0) / 10.0, 0.0, 1.0)[..., None]
            f = (f / 255.0) ** gamma * (1.0 + k * (hot - 1.0))
            chans = [Image.fromarray(np.ascontiguousarray(f[..., c]).astype(np.float32), "F").resize((size, size), Image.BILINEAR)
                     for c in range(3)]
            a = np.stack([_blur(np.asarray(c).astype(np.float64), blur) for c in chans], 2)
        else:
            im = Image.fromarray(np.ascontiguousarray(faces[n])).resize((size, size), Image.LANCZOS)
            if blur > 0:
                im = im.filter(ImageFilter.GaussianBlur(blur))
            a = (np.asarray(im).astype(np.float64) / 255.0) ** gamma
        if sat != 1.0:   # Map223: towards the pixel's luminance (linear), keeping its brightness
            y = (a[..., :3] @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
            a[..., :3] = y + (a[..., :3] - y) * sat
        out.append(a)
    sides = [out[FACES.index(n)][size // 2:] for n in ("px", "nx", "pz", "nz")]
    out[FACES.index("ny")][:] = np.mean([s.mean(axis=(0, 1)) for s in sides], axis=0) if down_rgb is None else down_rgb
    peak = max(float(a.max()) for a in out) or 1.0      # reported only: values are stored as they are (<= 1)
    blocks = []
    for a in out:
        if hot:
            blocks.append(_bc3_face_hdr(a))
            continue
        q = np.clip(np.rint(a * 255.0), 0, 255).astype(np.uint8)
        blocks.append(_bc3_face(q))
    hdr = b"TEX\0" + struct.pack("<I", 0x87) + struct.pack("<I", 6 | (1 << 4) | (6 << 9) | (size << 17))
    hdr += struct.pack("<I", size | (1 << 13)) + struct.pack("<I", 32)
    sh = sh_from[0x14:0x14 + 0x6C] if sh_from else b"\0" * 0x6C
    start = len(hdr) + len(sh) + 4 * 6
    table = b"".join(struct.pack("<I", start + len(blocks[0]) * i) for i in range(6))
    return hdr + sh + table + b"".join(blocks), peak


def cube_path(stage, rt):
    return "lpc\\scr\\stage2\\%s\\lpc_%s_CM" % (stage, rt)


def build(stage, out, size=None, blur=None, gamma=1.8, sh_from_path=None, sat=None):
    """out: an lpc folder, or the merge train's data folder beside it (then the files go there, inputs come from the lpc
    folder). size / blur: None = the mirror's own (MIRRORS), else 256 / 0.6."""
    sat = SATURATION.get(stage, 1.0) if sat is None else sat
    root = os.path.dirname(out)
    sh_src = sh_from_path or os.path.join(root, "lpc", "scr", "stage2", stage, "lpc_area_CM.tex")
    if not os.path.exists(sh_src) and stage == "s222":   # Cine9 2026-12-02: the demo set borrows s223's ambient
        sh_src = os.path.join(root, "lpc", "scr", "stage2", "s223", "lpc_area_CM.tex")
    sh_from = open(sh_src, "rb").read() if os.path.exists(sh_src) else None
    rep = {}
    for rt in MIRRORS[stage]:
        d = os.path.join(faces_root(stage), stage, rt)
        if not all(os.path.exists(os.path.join(d, n + ".png")) for n in FACES):
            raise RuntimeError("faces missing in %s (run: lp1_mirror.py capture <copy> --stage %s)" % (d, stage))
        mr = MIRRORS[stage][rt]
        sz, bl = size or mr.get("size", 256), mr.get("blur", 0.6) if blur is None else blur
        data, peak = build_cube(d, sh_from, sz, bl, gamma, sat=sat, hot=mr.get("hot"))
        dst = os.path.join(out, cube_path(stage, rt)[4:] + ".tex")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        tmp = dst + ".tmp"
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, dst)      # never writes through a hard link into another copy
        rep[rt] = dict(file=cube_path(stage, rt) + ".tex", bytes=len(data), linear_peak=round(peak, 4), size=sz,
                       blur=bl, gamma=gamma, saturation=sat)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["capture", "build"])
    ap.add_argument("copy", nargs="?")
    ap.add_argument("--stage", default="s223")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--size", type=int, default=None, help="build: cube size (default: the mirror's own in MIRRORS, or 256)")
    ap.add_argument("--blur", type=float, default=None, help="build: default the mirror's own, or 0.6")
    ap.add_argument("--gamma", type=float, default=1.8)
    ap.add_argument("--keep-time", action="store_true", help="capture: don't resume the game (a paused cut-scene set)")
    ap.add_argument("--sat", type=float, default=None, help="build: colour saturation (default SATURATION[stage] or 1)")
    ap.add_argument("--sh-from", help="build: the cube whose SH block to use (default: the stage's lpc_area_CM; s222 has none: s223's)")
    a = ap.parse_args()
    if a.cmd == "capture":
        if not a.copy or a.copy == "LP2":
            sys.exit("capture needs a test copy (LP2b..LP2z), never Chris's game\\LP2")
        print(json.dumps(capture(a.copy, a.stage, a.keep_time), indent=1))
    else:
        print(json.dumps(build(a.stage, a.out, a.size, a.blur, a.gamma, a.sh_from, a.sat), indent=1))


if __name__ == "__main__":
    main()
