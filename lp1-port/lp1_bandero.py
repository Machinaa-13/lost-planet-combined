r"""Bandero's pistol: LP1's demo-only wp0b as an LP2 weapon model for uWp0C variant 0x0B (Bandero, 2026-12-10).

    python work\lp1-port\lp1_bandero.py [--out <game copy>\nativePC\lpc] [--dry] [--sheet x.png]

Reads the player's own files only (read-only): LP1's model\wp\wp0b\wp0b + its six textures from the LP1 install's
demo archives (game\LP1ref\nativePC\ZZPack2\d40x01.arc, else d60x01 / d60x02 / d61x01 / d72000, else any
source-files\LP1 archive that has it), LP2's handgun model model\wp\Wp0c\Wp0c and its SE bank Sound\se\WP\WP_0C\WP_0C
(arcXmlTmpPC\aPowerOn.arc). Writes NEW generated files (never in git, never over a Capcom file) under <out>:
  wp\wp0b\wp0b.mod              LP1's wp0b on LP2 wp0c's 5-joint skeleton (so wp0c's motion bank Wp0c_0000 and the
                                muzzle / hand joints work unchanged)
  wp\wp0b\wp0b-0?_{BM,NM,MM}.tex  LP1's textures as LP2 TEX (lp1_tex)
  voice\sound\WP_0B_SUPP.spc/.srq  LP2's handgun SE bank with the shot waves made into a suppressed shot (low-pass,
                                shorter tail, quieter); same request numbers, package lpc\voice\sound\WP_0B_SUPP
  wp\wp0b\bandero.json          what was made (counts, fit, bank requests)
The DLL side is work\dll\src\lp1\lp1_bandero.cpp (loads lpc\wp\wp0b\wp0b with getResource and sets it on the weapon).

How LP1's wp0b becomes LP2's (measured, work\scratch\bandero\align.py):
- Same body family: LP1's wp09 frame is LP2's wp0c frame (identical 4.878 cm width); wp09 / wp0b share one 5-bone
  skeleton. LP1's model space = LP2 wp0c's + (0, 7.25, 3.35) cm: wp0c's vertices land on wp09's within 0.08 cm mean
  at that shift (scale 1.00). So every LP1 vertex moves by (0, -7.25, -3.35).
- Joints: LP1 bone 2 carries the slide (groups 3 / 8) -> LP2 joint 4 (wp0c's slide, animated by Wp0c_0000); LP1 bones
  0 / 1 / 3 / 4 (frame, suppressor, hammer, magazine) -> LP2 joint 0 (wp0c's frame: LP2's handgun moves only its
  slide). Group 100 is a static duplicate of the hammer group 2 (LP1 toggles them in cut-scenes): left out.
- Materials 1:1 by index (both models: 0 textured part A, 1 shadow caster, 2 textured part B): wp0c's own LP2
  materials, mesh records and vertex layouts, with LP1's textures (indices 1..3 = wp0b-01, 4..6 = wp0b-00, as LP1).
"""
import argparse
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools", "blender", "io_lostplanet", "formats"))
import mtlib  # noqa: E402
import mod1  # noqa: E402  (the Blender add-on's pure-Python readers / writer; no bpy)
import mod2  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
LP1REF = os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC")
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
LP2NAT = [os.path.join(mtlib.ROOT, "game", "LP2", "nativePC"), r"D:\Steam\steamapps\common\Lost Planet 2\nativePC"]
STOP = os.path.join(mtlib.WORK, "STOP")
LP1_MODEL = B.join(("model", "wp", "wp0b", "wp0b"))
LP2_MODEL = B.join(("model", "wp", "Wp0c", "Wp0c"))
LP2_BANK = B.join(("Sound", "se", "WP", "WP_0C", "WP_0C"))
DEMOS = ["d40x01", "d60x01", "d60x02", "d61x01", "d72000"]
OUT_DIR = B.join(("wp", "wp0b"))
RES_MODEL = B.join(("lpc", "wp", "wp0b", "wp0b"))
BANK_NAME = "WP_0B_SUPP"
SHIFT = (0.0, -7.25, -3.35)            # LP1 wp0b model space -> LP2 wp0c model space (cm)
SLIDE_BONE_LP1, SLIDE_JOINT_LP2 = 2, 4
DROP_GROUPS = {100}
TEMPLATE_PRIM = {0: 1, 1: 3, 2: 5}      # material -> wp0c mesh whose record / layout / run it takes
MUZZLE_JOINTS = (1, 2)  # wp0c's barrel front and mMuzzleJntNo (the shot): both to the suppressor's tip
MUZZLE_BACK = 0.0       # cm behind the tip
SHOT_REQUESTS = (1, 0x15, 0x16)         # uWp0C::vfunc_356: 1 = your own shot, 0x15 + 0x16 = someone else's


def log(*a):
    print(*a)


# ------------------------------------------------------------------ inputs
def lp1_archives():
    out = []
    for d in DEMOS:
        for sub in ("ZZPack2", "ZZPack1"):
            p = os.path.join(LP1REF, sub, d + ".arc")
            if os.path.exists(p):
                out.append(p)
    if os.path.isdir(SRC1):
        out += [os.path.join(SRC1, f) for f in sorted(os.listdir(SRC1)) if f.lower().endswith(".arc")]
    return out


def lp1_sources():
    """-> (archive path, {name.lower(): data} for the model and its textures)."""
    t_mod, t_tex = mtlib.lp1_type_id("rModel"), mtlib.lp1_type_id("rTexture")
    pre = (B.join(("model", "wp", "wp0b")) + B).lower()
    for p in lp1_archives():
        a = mtlib.Arc(p)
        got = {}
        for e in a.entries:
            n = e.name.lower()
            if e.type == t_mod and n == LP1_MODEL.lower():
                got["model"] = e.data
            elif e.type == t_tex and n.startswith(pre):
                got[e.name[len(pre):]] = e.data
        if "model" in got and len(got) >= 7:
            return p, got
    raise SystemExit("LP1's model\\wp\\wp0b\\wp0b is in none of: %s (it ships in LP1's cut-scene archives "
                     "nativePC\\ZZPack2\\d40x01.arc ...)" % ", ".join(lp1_archives()[:6]))


def lp2_entry(name, check):
    for base in LP2NAT:
        p = os.path.join(base, "arcXmlTmpPC", "aPowerOn.arc")
        if not os.path.exists(p):
            continue
        hits = [e.data for e in mtlib.Arc(p).entries if e.name.lower() == name.lower() and check(e.data)]
        if hits:
            return hits[0]
    raise SystemExit("LP2's %s not found in arcXmlTmpPC\\aPowerOn.arc" % name)


# ------------------------------------------------------------------ model
def build_model(lp1_data, lp2_data):
    m1 = mod1.Lp1Model(lp1_data)
    tpl = mod2.Model(lp2_data)
    tprims = tpl.primitives()
    if len(tpl.bones) != 5 or len(m1.bones) != 5 or len(tpl.materials) != 3 or len(m1.materials) != 3:
        raise SystemExit("unexpected models: LP2 wp0c %d bones %d materials, LP1 wp0b %d bones %d materials"
                         % (len(tpl.bones), len(tpl.materials), len(m1.bones), len(m1.materials)))
    joint_of = {i: (SLIDE_JOINT_LP2 if i == SLIDE_BONE_LP1 else 0) for i in range(len(m1.bones))}
    prims, stats = [], dict(meshes=0, verts=0, tris=0, dropped=0)
    for lp in m1.primitives():
        if lp.group in DROP_GROUPS:
            stats["dropped"] += 1
            continue
        t = tprims[TEMPLATE_PRIM[lp.material]]
        lay = t.layout
        v0 = t.verts[0]
        p = mod2.Prim()
        p.rec = dict(t.rec)
        slide = all(j == SLIDE_BONE_LP1 for v in lp.verts for j, w in v["skin"] if w > 0.5)
        group = 1 if slide else 0                 # wp0c: group 1 = the slide, 0 = the rest
        p.rec["packed"] = (t.rec["packed"] & 0xFF000000) | (lp.material << 12) | group
        p.layout, p.run, p.boxes, p.unchanged, p.raw = lay, t.run, [], False, None
        for v in lp.verts:
            j = max(v["skin"], key=lambda s: s[1])[0]
            q = dict(pos=tuple(v["pos"][a] + SHIFT[a] for a in range(3)), nrm=v["nrm"], nrm_w=v0.get("nrm_w", 127),
                     skin=[(joint_of.get(j, 0), 1.0)])
            if "tan" in v0:
                q["tan"] = v.get("tan", (1.0, 0.0, 0.0))
                q["tan_w"] = v0.get("tan_w", 255)
            if "uv" in v0:
                q["uv"] = {0: v["uv"][0]}
            p.verts.append(q)
        p.tris = list(lp.tris)
        prims.append(p)
        stats["meshes"] += 1
        stats["verts"] += len(p.verts)
        stats["tris"] += len(p.tris)
    # keep wp0c's mesh order by run (vertex buffers per layout), LP1's order inside a run
    prims.sort(key=lambda p: p.run)
    # the muzzle: uWp0C's mMuzzleJntNo is joint 2 (vfunc_52 +0x2102 = 2; uWeapon::getMuzzlePos 0x00C7B470 gives its world
    # position to the shot) and joint 1 is wp0c's barrel front; both go to the suppressor's tip (no vertex is skinned to
    # either: LP1 bones -> 0 and the slide's 4). The flash effect does not follow them (sheets 2026-12-22): its spawn
    # is moved in lp1_bandero.cpp (hkFlash, uWp0C::vfunc_357).
    tip = [v["pos"] for p in prims for v in p.verts if v["pos"][2] > 33.0]
    if tip:
        ax = [sum(q[a] for q in tip) / len(tip) for a in range(2)]
        zmax = max(q[2] for q in tip)
        new = [ax[0], ax[1], zmax - MUZZLE_BACK]
        for j in MUZZLE_JOINTS:
            b2 = tpl.bones[j]
            delta = [new[a] - b2.local[12 + a] for a in range(3)]
            b2.local[12:15] = new
            b2.offset = tuple(new)
            b2.length = math.sqrt(sum(x * x for x in new))
            if b2.inv is not None:
                for a in range(3):
                    b2.inv[12 + a] -= delta[a]
        stats["muzzle"] = [round(x, 2) for x in new]
    tpl.textures = [B.join(("lpc", OUT_DIR, n)) for n in
                    ("wp0b-01_BM", "wp0b-01_NM", "wp0b-01_MM", "wp0b-00_BM", "wp0b-00_NM", "wp0b-00_MM")]
    tpl.tex_raw = []
    data = mod2.build(tpl, prims, qmode="refit")
    check = mod2.Model(data)
    bad = 0
    for cp in check.primitives():
        n = len(cp.verts)
        bad += sum(1 for tri in cp.tris for a in tri if not 0 <= a < n)
    if bad:
        raise SystemExit("built model has %d bad indices" % bad)
    stats.update(bytes=len(data), bmin=[round(x, 2) for x in check.bmin[:3]], bmax=[round(x, 2) for x in check.bmax[:3]],
                 textures=check.textures)
    return data, stats


def textures(got):
    """LP1 TEX -> LP2 TEX with the same rules as lp1_demo.py / lp1_char.py (Kin): DXT1 'normal maps' become a flat
    normal map, 'linear' base maps get LP2's colour format, a header colour scale is baked into the pixels."""
    import lp1_tex
    import lp1_char
    import stage_mod
    out = {}
    for n, d in got.items():
        if n == "model":
            continue
        tex, info = lp1_tex.convert(d, n)
        up = n.upper()
        if "_NM" in up and (d[0x14:0x18] != b"DXT5" or (d[6] >> 4) != 3):
            tex = stage_mod.flat_normal_tex()
            info = dict(info, flat_normal=True)
        elif "_BM" in up and info.get("lp2_format") == lp1_tex.FMT_DXT1_LINEAR:
            t2 = bytearray(tex)
            struct.pack_into("<I", t2, 0x10, lp1_tex.FMT_DXT1_COLOUR)
            tex = bytes(t2)
        if info.get("scale_lost"):
            tex = lp1_char.bake_colour_scale(tex, info["scale"][:3])
        out[n] = (tex, info)
    return out


# ------------------------------------------------------------------ the suppressed shot (LP2's own handgun waves)
def suppress(pcm, rate):
    """A suppressed pistol from LP2's handgun shot: one-pole low-pass ~1.4 kHz on the report, the first 2 ms of
    the mechanical transient kept bright (the slide), the tail cut at 0.35 s with a fade, -9 dB."""
    n = len(pcm)
    a = math.exp(-2.0 * math.pi * 1400.0 / rate)
    a2 = math.exp(-2.0 * math.pi * 3500.0 / rate)
    keep = int(0.35 * rate)
    fade = int(0.08 * rate)
    bright = int(0.002 * rate)
    out = []
    y = y2 = 0.0
    g = 10 ** (-9.0 / 20.0)
    for i in range(min(n, keep)):
        x = float(pcm[i])
        y = (1 - a) * x + a * y
        y2 = (1 - a2) * y + a2 * y2       # second pole: steeper roll-off
        s = (0.35 * x + 0.65 * y2) if i < bright else y2
        if i > keep - fade:
            s *= (keep - i) / float(fade)
        out.append(max(-32768, min(32767, int(round(s * g * 1.8)))))
    return out


def build_bank(spc, srq):
    import lp1_sound_fmt as F
    p = F.Spac(spc)
    q = F.Sreq(srq)
    # which waves the shot requests play: request -> (program, split) -> wave
    sp = {}
    for s in p.splits:
        pid, sno = struct.unpack_from("<II", s, 0)
        sp[(pid, sno)] = struct.unpack_from("<I", s, 0x28)[0]
    shot_waves, reqs = set(), []
    for r in q.requests:
        no = struct.unpack_from("<H", r, 0)[0]
        pg, sn = struct.unpack_from("<HH", r, 0x1E)
        reqs.append((no, pg, sn))
        if no in SHOT_REQUESTS and (pg, sn) in sp:        # one program for the whole bank: the split picks the wave
            shot_waves.add(sp[(pg, sn)])
    done = []
    for wi in sorted(shot_waves):
        if wi >= len(p.waves) or p.waves[wi][0] is None:
            continue
        hdr, data = p.waves[wi]
        fo, so = hdr.find(b"fmt "), hdr.find(b"smpl")
        tag, ch, rate = struct.unpack_from("<HHI", hdr, fo + 8)
        spb = struct.unpack_from("<H", hdr, fo + 8 + 18)[0]
        if tag != 2 or ch != 1:
            raise SystemExit("LP2 WP_0C wave %d: format %d, %d channels (expected MS-ADPCM mono)" % (wi, tag, ch))
        pcm = F.msadpcm_decode(data, spb)
        new = suppress(pcm, rate)
        nn = (len(new) + 127) // 128 * 128
        new = new + [0] * (nn - len(new))
        enc = F.msadpcm_encode(new)
        smpl = hdr[so + 8:so + 8 + struct.unpack_from("<I", hdr, so + 4)[0]] if so >= 0 else None
        fmt = hdr[fo + 8:fo + 8 + struct.unpack_from("<I", hdr, fo + 4)[0]]   # LP2's own 'fmt ' (same block layout)
        if fmt[:4] != F.msadpcm_fmt(rate)[:4] or len(fmt) != len(F.msadpcm_fmt(rate)):
            raise SystemExit("LP2 WP_0C wave %d: unexpected fmt chunk" % wi)
        p.waves[wi] = [F.riff_header(fmt, len(enc), None, smpl), enc]
        done.append(dict(wave=wi, rate=rate, samples_in=len(pcm), samples_out=nn))
    # package 0 (WP_0C) becomes ours; the others stay (WP_0C's requests also play LP2's WP_10 bank: index 1 must stay,
    # a request whose package index is past the list faults the SREQ load: LP2y 2026-12-10 15:27)
    q.packages = [B.join(("lpc", "voice", "sound", BANK_NAME))] + q.packages[1:]
    pd, qd = p.save(), q.save()
    return pd, qd, dict(requests=[r[0] for r in reqs], shot_waves=done)


# ------------------------------------------------------------------ output
def write(out, rel, data):
    path = os.path.join(out, *rel.split(B))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:   # a new file (never written through a hard link into game\LP2)
        f.write(data)
    os.replace(path + ".tmp", path)


def main():
    ap = argparse.ArgumentParser(description="Bandero's pistol (LP1 wp0b) as an LP2 weapon model + suppressed SE")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    if os.path.normcase(out).startswith(os.path.normcase(os.path.join(mtlib.ROOT, "game", "LP2") + os.sep)) and \
            os.path.normcase(out) != os.path.normcase(GAME_LPC):
        pass
    man = {"generated_by": "work\\lp1-port\\lp1_bandero.py (Bandero)", "shift": SHIFT}
    src, got = lp1_sources()
    man["lp1_source"] = os.path.basename(src)
    data, st = build_model(got["model"], lp2_entry(LP2_MODEL, lambda d: d[:4] == b"MOD\0"))
    man["model"] = st
    log("model: %d meshes, %d vertices, %d triangles (%d dropped), %d bytes, bounds %s .. %s" % (
        st["meshes"], st["verts"], st["tris"], st["dropped"], st["bytes"], st["bmin"], st["bmax"]))
    log("muzzle joints 1 + 2 at %s (the suppressor's tip)" % st.get("muzzle"))
    if os.path.exists(STOP):
        print("work\\STOP: stopping before the textures")
        return
    tx = textures(got)
    man["textures"] = {n: i for n, (t, i) in tx.items()}
    if os.path.exists(STOP):
        print("work\\STOP: stopping before the sound bank")
        return
    spc = lp2_entry(LP2_BANK, lambda d: d[:4] == b"SPAC")
    srq = lp2_entry(LP2_BANK, lambda d: d[:4] == b"SREQ")
    pd, qd, bi = build_bank(spc, srq)
    man["bank"] = bi
    log("bank %s: %d requests, shot waves %s" % (BANK_NAME, len(bi["requests"]), [w["wave"] for w in bi["shot_waves"]]))
    if a.dry:
        print(json.dumps(man, indent=1, default=str)[:2000])
        return
    write(out, B.join((OUT_DIR, "wp0b")) + ".mod", data)
    for n, (t, i) in tx.items():
        write(out, B.join((OUT_DIR, n)) + ".tex", t)
    write(out, B.join(("voice", "sound", BANK_NAME)) + ".spc", pd)
    write(out, B.join(("voice", "sound", BANK_NAME)) + ".srq", qd)
    write(out, B.join((OUT_DIR, "bandero.json")), json.dumps(man, indent=1, default=str).encode())
    print("done: %s (%d textures)" % (out, len(tx)))


if __name__ == "__main__":
    main()
