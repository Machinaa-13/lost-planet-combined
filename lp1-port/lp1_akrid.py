"""LP1's own Akrid looks for classes LP2 draws with its redesigned / stand-in models (Kin2, 2026-11-07).
Python 3 stdlib only. Reads the player's own LP1 files (source-files\\LP1, read only) and LP2's own Akrid archives
(game\\LP2\\nativePC\\arcLp2Xml\\autoArc, read only). Writes only new files under <out>\\lpc\\akrid\\ (default
game\\LP2\\nativePC\\lpc\\akrid), never Capcom's files.

  python lp1_akrid.py build [--out <game>\\nativePC] [--dry] [--only ak0d|ak0b]
  python lp1_akrid.py render <ak0d|ak0b> --out x.png [--motion N --frame F --yaw Y]   offline check (lp1_char.render)

Why (Mirror's measurement, notes\\lp1-missions.md "Akrid sizes, LP1 vs ours: measured"):
  * uAk0D / uAk0E (generators / nests): LP2 draws them with its egg sac `model\\ak\\ak65\\ak65` (5 m tall); LP1 with
    the flat red nest `model\\ak\\ak0d\\ak0d` (1.2 m high, 5.5 m wide).
  * uAk0B: Mirror saw LP2's `ak0b` as a redesign (orange three-lobed body). Measured here: same skeleton (16 bones,
    ids / parents / bind positions identical), same texture layout (LP2's at 1024x512, LP1's 512x256), LP2's motions
    = LP1's within 0.2 deg except slots 1, 2, 6, 124, 127, 128. The orange lobes are the inside of the shell in the
    open stance (motion 0x35, LP1's wait act too). Converted anyway, switched off by default (see below).

What is built (redirect tables that src\\lp1\\lp1_akrid.cpp appends to every LP1 table set: LP1 stages only):
  lpc\\akrid\\redirect_lp1_akrid.txt       uAk0D / uAk0E -> ak0d ([LP1Test] Lp1AkridModels=1, default on)
  lpc\\akrid\\redirect_lp1_akrid_ak0b.txt  uAk0B -> LP1's ak0b ([LP1Test] Lp1AkridAk0B=1, default OFF: LP2's ak0b
                                          is the same creature, same skeleton and texture layout at twice the
                                          resolution; Mirror's "orange three-lobed" pair was the open-shell stance,
                                          motion 0x35, which LP1's uAk0B plays too (its wait act 0x00763C50))
  ak0d.mod  LP1 ak0d on its own 7-bone skeleton (lp1_ak10_model.build_model_runs, Ak10's writer). Mesh groups are
            renumbered to LP2's nest convention: LP1 groups 0..2 (the live nest) -> 0, LP1 3 / 4 (the dead crater)
            -> 1. LP2's uAk0D / uAk0E set-up hides group 1 (+0x158 &= ~2) and its death shows 1 / hides 0
            (0x00A46620); LP1 hides 3 / 4 at set-up (0x0076DA10 / 0x0076FEE0: +0x12C &= ~0x18) and shows them
            instead of 0..2 at death (0x0076E330: &= ~7, |= 0x18). So LP2's own code shows LP1's two states.
  ak0d.lmt  LP2's nest code plays 6 motions (ak65: 0 90 f, 1 89 f, 2 7 f, 3 20 f, 4 45 f, 5 100 f); LP1's ak0d has 2
            (0 idle 90 f, 1 birth pulse 90 f; LP1 plays 0 at set-up and 1 per child, 0x00770A50 / 0x0076DE20).
            Slots: 0 = LP1 0, 1 = LP1 1 (uAk0E's child pulse, LP2 0x00A49520), 2 / 3 = LP1 1 retimed to 7 / 20
            frames and 4 = LP1 0 retimed to 45 (uAk0D act 1, LP2 0x00A45310: 2, 3 x n, 4, waits for each end),
            5 = LP1 0 (LP2's idle at set-up, 0x00A44230 / 0x00A48510).
  ak0d.hit / .oba  LP1's collision\\ak\\ak0D (2 capsules, 1 push sphere 140) through Ak10's HIT / OBJA v0x20060531 ->
            v0x20080625 rule. (LP2's ak65 has the same 2 capsules + a 160 sphere for the tall sac; push 190.)
  ak0b.mod  LP1 ak0b on its own skeleton (= LP2's), LP1's 7 mesh groups and 8 materials.
  ak0b.lmt  LP2's ak0b list with LP1's own motions in the slots LP2 redid (1, 2, 6, 124, 127, 128; every other
            slot LP1 and LP2 agree within 0.2 deg / 0.6 cm: measured, `rep["ak0b"]["slots"]`). LP1's SE event ids
            (event group 1) are dropped as LP2 does in its own copies; the flag bits stay.
  textures  LP1's (lp1_tex through lp1_ak10_model.convert_texture), under lpc\\akrid\\.
uAk0B keeps LP2's hit shapes (same skeleton). Resumable / idempotent: rewrites only files that changed (backup of the
old one under work\\scratch\\kin2\\backup), writes through a temp file + rename (a hard-linked copy is never written
through).
"""
import argparse, collections, json, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_char, lp1_ak10_model as A, lp1_ak10  # noqa: E402
sys.path.insert(0, os.path.join(mtlib.WORK, "motion"))
import lmt  # noqa: E402

B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
AUTOARC = os.path.join(GAME2, "arcLp2Xml", "autoArc")
BACKUP = os.path.join(mtlib.WORK, "scratch", "kin2", "backup")
STOP = os.path.join(mtlib.WORK, "STOP")
ARC1 = "m10_s100"          # LP1 Mission 1 pack: has both ak0d and ak0b (m00_s220 / m20_s100 have ak0d too)
PREFIX = "lpc" + B + "akrid" + B
T_MOD1, T_TEX1, T_LMT1 = mtlib.lp1_type_id("rModel"), mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rMotionList")
T_HIT1, T_OBA1 = mtlib.lp1_type_id("rHit"), mtlib.lp1_type_id("rObjAdj")
T_LMT2 = mtlib.type_id("rMotionList")

MODELS = {
    "ak0d": dict(lp1_model=B.join(("model", "ak", "ak0d", "ak0d")), lp1_motion=B.join(("motion", "ak", "ak0d", "ak0d")),
                 lp1_coll=B.join(("collision", "ak", "ak0D", "ak0D")),
                 lp2_model=B.join(("model", "ak", "ak65", "ak65")), lp2_motion=B.join(("motion", "ak", "ak65", "ak65")),
                 lp2_coll=B.join(("collision", "ak", "ak65", "ak65")), lp2_arc="uAk0D.arc",
                 groups={0: 0, 1: 0, 2: 0, 3: 1, 4: 1}, classes="uAk0D, uAk0E",
                 table="redirect_lp1_akrid.txt", switch="Lp1AkridModels=1"),
    "ak0b": dict(lp1_model=B.join(("model", "ak", "ak0B", "ak0B")), lp1_motion=B.join(("motion", "ak", "ak0B", "ak0B")),
                 lp2_model=B.join(("model", "ak", "ak0B", "ak0B")), lp2_motion=B.join(("motion", "ak", "ak0B", "ak0B")),
                 lp2_arc="uAk0B.arc", lp1_slots=(1, 2, 6, 124, 127, 128), classes="uAk0B",
                 table="redirect_lp1_akrid_ak0b.txt", switch="Lp1AkridAk0B=1, default 0"),
}
# ak0d: LP2 slot -> (LP1 motion, frames or None = as LP1)
AK0D_SLOTS = {0: (0, None), 1: (1, None), 2: (1, 7), 3: (1, 20), 4: (0, 45), 5: (0, None)}


def lp1_res(path, typ, arc=ARC1):
    for e in mtlib.Arc(os.path.join(SRC1, arc + ".arc")).entries:
        if e.name.lower() == path.lower() and e.type == typ:
            return e.data
    raise KeyError("%s (type %08X) not in %s.arc" % (path, typ, arc))


def lp2_res(arc, path, typ):
    for e in mtlib.Arc(os.path.join(AUTOARC, arc)).entries:
        if e.name.lower() == path.lower() and e.type == typ:
            return e.data
    raise KeyError("%s (type %08X) not in %s" % (path, typ, arc))


# ------------------------------------------------------------------ model
def convert_model(lp1_mod, tex_prefix, group_map=None):
    """LP1 skinned MOD v0x99 -> LP2 MOD v0xC5 on its own skeleton (Ak10's convert_ak10_model + a mesh group map)."""
    skin = lp1_char.Lp1Skin(lp1_mod)
    if group_map:
        for me in skin.meshes:
            me["group"] = group_map.get(me["group"], me["group"])
    ref = A.own_skeleton(skin)
    vcache = {}

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            acc = collections.defaultdict(float)
            for bi, w in v["bones"]:
                acc[skin.ids[bi]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            vcache[(mi, k)] = v
        return vcache[(mi, k)]

    vbase = [struct.unpack_from("<I", lp1_mod, skin.m.o_mesh + 0x34 * mi + 0x14)[0] // 32
             + struct.unpack_from("<I", lp1_mod, skin.m.o_mesh + 0x34 * mi + 0x24)[0] for mi in range(len(skin.meshes))]
    tris = [(mi, tuple(k + vbase[mi] for k in t)) for mi, me in enumerate(skin.meshes) for t in skin.m.triangles(me)]
    data, rep = A.build_model_runs(skin, ref, tris, vert, tex_prefix, tangents=True, all_bones=True)
    rep["mesh_groups"] = sorted({me["group"] for me in skin.meshes})
    return data, rep


# ------------------------------------------------------------------ motions
def strip_se_events(m):
    """LP2 keeps LP1's event flag bits but drops the SE id table of event group 1 (its own ak0b copies): clear the
    bits whose id slot holds an SE id, zero the ids, merge equal neighbouring runs."""
    ev = list(m.events)
    ids, runs = ev[1]
    se = [k for k in range(32) if struct.unpack_from("<H", ids, 2 * k)[0]]
    mask = 0
    for k in se:
        mask |= 1 << k
    out = []
    for v, n in runs:
        v &= ~mask & 0xFFFFFFFF
        if out and out[-1][0] == v:
            out[-1] = (v, out[-1][1] + n)
        else:
            out.append((v, n))
    ev[1] = (bytes(64), out)
    m.events = ev
    return m


def retime(m1, frames):
    """An LP1 motion (lp1_ak10_model.Lp1Motion) resampled to `frames` frames (nearest LP1 frame), as an LP2 motion
    with one key per frame (vec3 comp 3, quat comp 6). Events: one run, no flags."""
    n = lmt.Motion()
    n.frames, n.loop, n.end_trans, n.end_rot = frames, 0, m1.end_trans, m1.end_rot
    empty = (bytes(64), [(0, frames)])
    n.events = [empty, empty, empty, empty]
    n.src_events = [None] * 4
    n.src_tracks = None
    src = [min(m1.frames - 1, int(round(f * (m1.frames - 1) / max(1, frames - 1)))) for f in range(frames)]
    tracks = []
    for t in m1.tracks:
        vals = [A.eval_lp1(t, s, m1.frames) for s in src]
        if t.usage in (0, 3):
            buf = b"".join(A.q6_lp2(q, 0 if f == frames - 1 else 1) for f, q in enumerate(vals))
            tracks.append(A._track2(t, buf, 6, vals[0]))
        else:
            buf = b"".join(struct.pack("<3fI", *v, 0 if f == frames - 1 else 1) for f, v in enumerate(vals))
            tracks.append(A._track2(t, buf, 3, tuple(vals[0]) + (1.0,)))
    n.tracks = tracks
    return n


def ak0d_motions(lp1_lmt):
    l1 = A.read_lmt28(lp1_lmt)
    conv = lmt.LMT(A.lmt28_to_38(lp1_lmt))
    out = lmt.LMT()
    rep = {}
    for slot in range(max(AK0D_SLOTS) + 1):
        src, frames = AK0D_SLOTS[slot]
        if frames is None:
            out.motions.append(strip_se_events(conv.motions[src]))
        else:
            out.motions.append(retime(l1[src], frames))
        rep[slot] = "LP1 %d%s" % (src, "" if frames is None else " retimed to %d frames" % frames)
    return out.save(), rep


def ak0b_motions(lp1_lmt, lp2_lmt, slots):
    conv = lmt.LMT(A.lmt28_to_38(lp1_lmt))
    base = lmt.LMT(lp2_lmt)
    rep = {}
    for s in slots:
        if s < len(conv.motions) and conv.motions[s] is not None and s < len(base.motions):
            base.motions[s] = strip_se_events(conv.motions[s])
            rep[s] = "LP1 (%d frames; LP2's was %s)" % (conv.motions[s].frames, "redone")
    return base.save(), rep


# ------------------------------------------------------------------ files
def write_new(path, data, stamp, out_root, dry):
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return "same"
        if not dry:
            dst = os.path.join(BACKUP, stamp, os.path.relpath(path, out_root))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(path, "rb") as f, open(dst, "wb") as g:
                g.write(f.read())
    if dry:
        return "would write %d" % len(data)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)    # a new file: never writes through a hard link
    return "written %d" % len(data)


def build(native, dry=False, only=None):
    stamp = time.strftime("%Y%m%d-%H%M%S")
    out_dir = os.path.join(native, "lpc", "akrid")
    files, rep = {}, dict(time=stamp)
    for key, spec in MODELS.items():
        if only and key not in only:
            continue
        if os.path.exists(STOP):
            print("work\\STOP: stopping before %s" % key)
            break
        r = rep[key] = {}
        mod, mrep = convert_model(lp1_res(spec["lp1_model"], T_MOD1), PREFIX, spec.get("groups"))
        r["check"] = lp1_char.check(mod) or "ok"
        r.update({k: mrep[k] for k in ("meshes", "triangles", "vertices", "textures", "materials", "size", "bbox",
                                       "mesh_groups")})
        r["bones"] = len(mrep["bones"])
        files[key + ".mod"] = mod
        model_dir = spec["lp1_model"].rsplit(B, 1)[0]
        r["texture_notes"] = {}
        tex_all = set()
        for t in mrep["textures"]:
            base = t.split(B)[-1]
            files[base + ".tex"], r["texture_notes"][base] = A.convert_texture(lp1_res(model_dir + B + base, T_TEX1), base)
            tex_all.add(t)
        l1 = lp1_res(spec["lp1_motion"], T_LMT1)
        if key == "ak0d":
            files[key + ".lmt"], r["slots"] = ak0d_motions(l1)
            hit = lp1_res(spec["lp1_coll"], T_HIT1)
            oba = lp1_res(spec["lp1_coll"], T_OBA1)
            files[key + ".hit"] = lp1_ak10.convert_hit(hit)
            files[key + ".oba"] = lp1_ak10.convert_obja(oba)
        else:
            files[key + ".lmt"], r["slots"] = ak0b_motions(l1, lp2_res(spec["lp2_arc"], spec["lp2_motion"], T_LMT2),
                                                           spec["lp1_slots"])
        T = chr(9)
        lines = ["# %s: LP1's %s for LP2's %s" % (spec["classes"], spec["lp1_model"], spec["lp2_model"]),
                 T.join(("rModel", spec["lp2_model"], PREFIX + key)),
                 T.join(("rMotionList", spec["lp2_motion"], PREFIX + key))]
        if key == "ak0d":
            lines.append(T.join(("rHit", spec["lp2_coll"], PREFIX + key)))
            lines.append(T.join(("rObjAdj", spec["lp2_coll"], PREFIX + key)))
        lines += [T.join(("rTexture", t, t)) for t in sorted(tex_all)]
        head = ["# LP1's own Akrid looks (Kin2, work\\lp1-port\\lp1_akrid.py). Appended to every LP1 table set by",
                "# src\\lp1\\lp1_akrid.cpp ([LP1Test] %s): LP1 stages only. Generated from the player's own LP1" % spec["switch"],
                "# files: never commit."]
        files[spec["table"]] = (chr(10).join(head + lines) + chr(10)).encode()
    A.lp1_tex.fix_clear_masks(files)     # Hair1 2026-12-22: LP2 draws no see-through material with a DXT5 mask
    res = {}
    for fn, d in files.items():
        res[fn] = write_new(os.path.join(out_dir, fn), d, stamp, native, dry)
    rep["files"] = res
    if not dry and not only:
        write_new(os.path.join(out_dir, "akrid.json"), json.dumps(rep, indent=1).encode(), stamp, native, dry)
    print(json.dumps(rep, indent=1)[:4000])
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=("build", "render"))
    ap.add_argument("model", nargs="?")
    ap.add_argument("--out", default=GAME2, help="the game's nativePC folder (files go to <out>\\lpc\\akrid)")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--only", action="append")
    ap.add_argument("--png")
    ap.add_argument("--motion", type=lambda s: int(s, 0))
    ap.add_argument("--frame", type=int, default=0)
    ap.add_argument("--yaw", type=float, default=0.0)
    a = ap.parse_args()
    if a.cmd == "build":
        if os.path.exists(STOP):
            print("work\\STOP present: not starting")
            return
        build(a.out, a.dry, a.only)
    else:
        d = os.path.join(a.out, "lpc", "akrid")
        motion = None
        if a.motion is not None:
            motion = lmt.LMT(open(os.path.join(d, a.model + ".lmt"), "rb").read()).motions[a.motion]
        lp1_char.render([open(os.path.join(d, a.model + ".mod"), "rb").read()], a.png, motion, a.frame, a.yaw,
                        size=(640, 360), texroots=[d])
        print(a.png)


if __name__ == "__main__":
    main()
