r"""LP1 break / collapse sequences for Missions 0 / 1 (Crumble, 2026-11-24; WP-Q, parity rows s223-WC02 / WC04,
s104-WC02 / WC03 / WC04 / WC07). Read by work\\dll\\src\\lp1\\lp1_crumble.cpp.

Our LP1 objects are lp1_doors.py stand-ins: a scenery uScr per object whose model is baked into world space (a scenery
uScr can't take a transform). LP1 breaks them with Havok link pieces (uOm863f glass hatch, uOm8604 NEVEC structures)
or one Havok body (uOm8653 warehouse panel). We play the same motion as a flipbook: every frame of the break is the
object's own model skinned by the joint world matrices LP1 had at that moment, baked into world space; the DLL swaps the
uScr's model by the time since the break.

Where the motion comes from:
  * recorded from the PLAYER'S OWN LP1 (an LP1 copy under lp1safe, the LP1 door's `rec` command):
        python work\lp1ref\crumble_rec.py record [--lp1 LP1x]    (~6 min: s223 to the hatch and on to the Green Eye)
        python work\lp1-port\lp1_crumble.py extract              (-> lp1-port\crumble_data\hatch.npz, nevec.npz)
    every joint's world matrix per frame from the break on. These copy LP1's animation: crumble_data\ is git-ignored
    and never committed (Chris / lead 2026-11-24); the same holds for anything recorded from LP1 at run time. `bake`
    re-applies a recording relative to each object of the class (J_local = J_rec x U_rec^-1, then x the object's own
    matrix), so one recording serves every structure.
      hatch  uOm863f  14/2 at h5 + 5.8 s: 5 glass pieces fly, removed 260 frames (8.67 s) later, the last 20 frames fade
             (LP1 FUN_0087CCA0: alpha x 0.9 per frame).
      nevec  uOm8604  the group-50 structure at (13466, 125, -58061) when the Green Eye appears: 90 of 157 joints move
             from +0.0 to +4.3 s, the unit's draw bit goes off at +4.42 s.
  * without a recording (the shell, which never runs LP1): `simulate` builds an APPROXIMATE break from LP1's own model
    and break code (deterministic ballistic pieces, see the function); bake says APPROXIMATE per door in crumble.txt.
    An exact replay from LP1's files alone isn't feasible: the motion is LP1's Havok run (link-collision bodies,
    contacts, the Green Eye pushing through), which needs a physics engine; there is no LMT motion for it.
  * computed, where LP1 couldn't be recorded: uOm8653 (LP1 vfunc_63 0x008E2B20: one Havok body pushed along the hit
    direction, 200 frames lying, then alpha - 0.02 per frame, removed): a 7 m panel tipping about its bottom edge away
    from the shooter (rigid plate, g = 980 cm/s^2), two directions.

Effects (LP1 ids resolved through LP1's tables 0x00C69820 kind 0 / 0x00C6A1B8 kind 4 / 0x00C6A7B0 kind 5):
  uOm863f  0x040000D7 effect\\sl_SH\\sh0100 (material 2) at the hatch + 0x050001A9 effect\\sl_SCR\\sl_s223\\s22302 (steam)
  uOm8604  0xCA / 0xCB effect\\sl_OM\\om860401 / om860402 (by the player's side, x < / >= the structure's)
  uOm8653  0x124 effect\\sl_OM\\om865300
  uAk00    s104 mound: uAk00::state05 (LP1 0x00734500) vfunc_466 = 0x04000043 effect\\sl_AK\\ak0013 (snow burst, material
           0 = snow) when it comes out of the snow; LP2's port plays its own material effect instead
  uOm8601  0x040000C1 effect\\sl_OM\\om860100 (a piece's contact)
Writes (new files only):
  lpc\\<stage>\\crumble.txt                 seq / fx lines (format below)
  lpc\\<stage>\\crumble\\d<n>_<k>.mod        frames (world space)
  lpc\\crumble\\<name>.efl, lpc\\crumble\\fx.txt (res lines: textures / anims the lists use)

    python lp1_crumble.py extract                       (work\scratch\crumble\lp1\* recordings -> crumble_data\*.npz, local only)
    python lp1_crumble.py bake [stage ...] [--out <lpc>] [--all8604]
    python lp1_crumble.py fx [--out <lpc>]
"""
import argparse, json, math, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
DATA = os.path.join(HERE, "crumble_data")
RAW = os.path.join(mtlib.ROOT, "work", "scratch", "crumble", "lp1")

# ---------------------------------------------------------------- recordings
RECS = {
    # name: (raw file, class, position near, from (s after the first rno change; <0 = before), duration s, fps)
    "hatch": ("hatch\\rec_hatch.bin", "uOm863f", (17441, 1486, -53747), -1.0 / 119, 8.67, 30),
    "nevec": ("nevec2\\rec_nevec2.bin", "uOm8604", (13466, 125, -58061), -0.14, 4.42, 10),
}
SEQ = {   # class -> how its break plays
    "uOm863f": dict(rec="hatch", fx=["sh0100", "s22302"], fade=20 / 30.0),
    "uOm8604": dict(rec="nevec", fx=["om8604side"]),
    "uOm8653": dict(proc="fall", fps=15, fx=["om865300"], lie=200 / 30.0, fade=50 / 30.0),
}
FX = {   # name: (source arc, ESL path, relative to the object, material / group filter)
    "sh0100": ("core.arc", "effect\\sl_SH\\sh0100", True, 2, 1),
    "s22302": ("s223.arc", "effect\\sl_SCR\\sl_s223\\s22302", False, None, None),
    "om860401": ("m00_s220.arc", "effect\\sl_OM\\om860401", True, None, None),
    "om860402": ("m00_s220.arc", "effect\\sl_OM\\om860402", True, None, None),
    "om860403": ("m00_s220.arc", "effect\\sl_OM\\om860403", True, None, None),   # Break1: uOm8604's 0xCC (timer 215 / 95)
    "om865300": ("m10_s100.arc", "effect\\sl_OM\\om865300", True, None, None),
    "om860100": ("m10_s100.arc", "effect\\sl_OM\\om860100", True, None, None),
    "ak0013": ("m10_s100.arc", "effect\\sl_AK\\ak0013", True, 0, None),
}


def extract(log=print):
    sys.path.insert(0, os.path.join(HERE, "..", "lp1ref"))
    import numpy as np
    import crumble_rec as R
    os.makedirs(DATA, exist_ok=True)
    for name, (raw, cls, near, t_from, dur, fps) in RECS.items():
        fr = R.read_rec(os.path.join(RAW, raw))
        addr = None
        for f in fr:
            for u in f.units:
                if u.cls == cls and math.dist(u.pos, near) < 100:
                    addr = u.addr
            if addr:
                break
        series = [(f.t, next(u for u in f.units if u.addr == addr)) for f in fr if any(u.addr == addr for u in f.units)]
        t_break = next(t for t, u in series if u.rno != series[0][1].rno)
        u0 = series[0][1]
        ts = [t_break + t_from + k / fps for k in range(int(round(dur * fps)) + 1)]
        mats, i = [], 0
        for t in ts:
            while i + 1 < len(series) and series[i + 1][0] <= t:
                i += 1
            mats.append([list(j) for j in series[i][1].joints])
        a = np.array(mats, dtype=np.float32)              # frames x joints x 16
        np.savez_compressed(os.path.join(DATA, name + ".npz"), joints=a, fps=np.float32(fps),
                            unit_pos=np.array(u0.pos, np.float32), unit_quat=np.array(u0.quat, np.float32),
                            first=np.array(u0.joints, np.float32))
        log("%s: %s at %s, break at %.2f s, %d frames x %d joints (%.0f fps)" % (name, cls, [round(x) for x in u0.pos],
                                                                                t_break - fr[0].t, a.shape[0], a.shape[1], fps))


# ---------------------------------------------------------------- model frames
def skinned_source(stage, cls):
    """(local LP2 model bytes, per output vertex [(bone, weight)], bind world matrices) of an LP1 object model, in
    convert_model's vertex order"""
    import lp1_doors as D, lp1_char
    packs, recs = D.lp1_records(stage)
    mname = cls[1:].lower()
    e = D.find_entry(packs, D.MODEL_PATH.get(cls) or "model\\om\\%s\\%s" % (D.MODEL_DIR.get(cls, mname), mname), D.T_MODEL1)
    scr = D.stage_scr_dir(stage)
    lm = "lpc\\doors\\%s\\lpc_door_LM" % mname
    data, rep = D.convert_model(e.data, "lpc\\", lm, (scr + "\\lpc_area_CM") if scr else None,
                                (scr + "\\lpc_flat_NM") if scr else None, (scr + "\\lpc_black_MM") if scr else None)
    sk, obj = lp1_char.Lp1Skin(e.data), D.Lp1ObjSkin(e.data)
    vb = []
    for mi, me in enumerate(obj.meshes):   # the same walk as convert_model
        if obj.is_shadow(me["material"]):
            continue
        tris = obj.m.triangles(me)
        if not tris:
            continue
        for k in sorted({k for t in tris for k in t}):
            vb.append(sk.vertex(k, me["pal"])["bones"])
    return data, vb, sk.wmat


def _py_bake_frames(local, vbones, bind, joints_seq, target, log=print, step=1):
    """joints_seq: frames x joints x 16 (LP1 world matrices, recorded unit frame already replaced by the target's);
    returns encoded world-space models"""
    import numpy as np
    import lp1_mod
    mdl = lp1_mod.Lp2Model(local)
    vb = bytearray(mdl.vb)
    n = len(vb) // 28
    if n != len(vbones):
        raise ValueError("vertex count %d != %d" % (n, len(vbones)))
    P = np.zeros((n, 4)); P[:, 3] = 1
    N = np.zeros((n, 2, 3))
    for i in range(n):
        P[i, :3] = struct.unpack_from("<3f", vb, 28 * i)
        for k, off in enumerate((12, 16)):
            N[i, k] = [(b - 127) / 127 for b in vb[28 * i + off:28 * i + off + 3]]
    nb = len(bind)
    W = np.zeros((n, nb))
    for i, bl in enumerate(vbones):
        tot = sum(w for _, w in bl) or 1
        for b, w in bl:
            W[i, b] += w / tot
    inv_bind = np.array([np.linalg.inv(np.array(m, dtype=np.float64).reshape(4, 4)) for m in bind])
    out = []
    for J in joints_seq[::step]:
        J = np.asarray(J, dtype=np.float64).reshape(nb, 4, 4)
        M = inv_bind @ J                                   # bone: bind model space -> world (row vectors)
        Pw = np.einsum("nb,nj,bjk->nk", W, P, M)[:, :3]
        R3 = M[:, :3, :3]
        Nw = np.einsum("nb,nsj,bjk->nsk", W, N, R3)
        Nw /= np.maximum(np.linalg.norm(Nw, axis=2, keepdims=True), 1e-6)
        fvb = bytearray(vb)
        for i in range(n):
            struct.pack_into("<3f", fvb, 28 * i, *Pw[i])
            for k, off in enumerate((12, 16)):
                fvb[28 * i + off:28 * i + off + 3] = bytes(max(0, min(254, int(round(c * 127 + 127)))) for c in Nw[i, k])
        m2 = lp1_mod.Lp2Model(local)
        m2.vb = bytes(fvb)
        allp = [tuple(p) for p in Pw]
        m2.boxes = [lp1_mod.bounds_record(allp[me["vstart"]:me["vstart"] + me["vcount"]]) for me in m2.meshes]
        mn, mx, sph = lp1_mod.model_bounds(allp)
        m2.bmin, m2.bmax, m2.sphere = mn + (0.0,), mx + (0.0,), sph
        m2.groups = [struct.pack("<I", struct.unpack_from("<I", g)[0]) + g[4:16] + struct.pack("<4f", *sph) for g in m2.groups]
        out.append(m2.encode())
    return out


def bake_frames(local, vbones, bind, joints_seq, target, log=print, step=1):
    """= _py_bake_frames, same bytes (FastConv 2026-12-04: the 3-operand einsums ran numpy's naive n x bones x 4 x 4
    loop, 490 of crumble's 691 s; fastbc.skin_* repeat its sum order over each vertex's own bones only, and the
    per-vertex pack / bounds loops are numpy). LPC_PURE_PYTHON=1 runs the old code."""
    if os.environ.get("LPC_PURE_PYTHON") == "1":
        return _py_bake_frames(local, vbones, bind, joints_seq, target, log, step)
    import numpy as np
    import lp1_mod, fastbc
    mdl = lp1_mod.Lp2Model(local)
    vb = bytearray(mdl.vb)
    n = len(vb) // 28
    if n != len(vbones):
        raise ValueError("vertex count %d != %d" % (n, len(vbones)))
    raw = np.frombuffer(bytes(vb[:28 * n]), dtype=np.uint8).reshape(n, 28)
    tail = bytes(vb[28 * n:])
    P = np.zeros((n, 4)); P[:, 3] = 1
    P[:, :3] = raw[:, :12].copy().view("<f4").astype(np.float64)
    N = np.zeros((n, 2, 3))
    N[:, 0] = (raw[:, 12:15].astype(np.int64) - 127) / 127
    N[:, 1] = (raw[:, 16:19].astype(np.int64) - 127) / 127
    nb = len(bind)
    W = np.zeros((n, nb))
    for i, bl in enumerate(vbones):
        tot = sum(w for _, w in bl) or 1
        for b, w in bl:
            W[i, b] += w / tot
    bones, wts = fastbc.sparse_weights(W)
    inv_bind = np.array([np.linalg.inv(np.array(m, dtype=np.float64).reshape(4, 4)) for m in bind])
    out = []
    for J in joints_seq[::step]:
        J = np.asarray(J, dtype=np.float64).reshape(nb, 4, 4)
        M = inv_bind @ J                                   # bone: bind model space -> world (row vectors)
        Pw = fastbc.skin_points(bones, wts, P, M)[:, :3]
        R3 = M[:, :3, :3]
        Nw = fastbc.skin_normals(bones, wts, N, R3)
        Nw /= np.maximum(np.linalg.norm(Nw, axis=2, keepdims=True), 1e-6)
        if not np.isfinite(Pw).all() or (np.abs(Pw) > 3.4028234663852886e38).any():
            raise OverflowError("float too large to pack with format f")
        fa = np.array(raw)
        fa[:, :12] = Pw.astype("<f4").view(np.uint8).reshape(n, 12)
        q = np.clip(np.round(Nw * 127 + 127), 0, 254).astype(np.uint8)
        fa[:, 12:15] = q[:, 0]
        fa[:, 16:19] = q[:, 1]
        m2 = lp1_mod.Lp2Model(local)
        m2.vb = fa.tobytes() + tail
        m2.boxes = [lp1_mod.bounds_record_from(fastbc.model_bounds(Pw[me["vstart"]:me["vstart"] + me["vcount"]]))
                    for me in m2.meshes]
        mn, mx, sph = fastbc.model_bounds(Pw)
        m2.bmin, m2.bmax, m2.sphere = mn + (0.0,), mx + (0.0,), sph
        m2.groups = [struct.pack("<I", struct.unpack_from("<I", g)[0]) + g[4:16] + struct.pack("<4f", *sph) for g in m2.groups]
        out.append(m2.encode())
    return out


# ---------------------------------------------------------------- without a recording (the shell, no LP1 run)
# Chris / lead 2026-11-24: what LP1 records at run time is LP1's animation and stays out of git; the shell can't run LP1.
# Exact replay needs LP1's Havok run (the link collisions' bodies + contacts + the Green Eye pushing through): not
# reproducible offline without a physics engine. This builds an APPROXIMATE break from LP1's own model (bone layout,
# piece centres) and LP1's break code numbers, deterministic (seeded per class):
#   hatch (uOm863f update 0x00880040): pieces 1..5 leave along (piece - (pos.y - 10)) x 1.2 (LP1 push 30; ~3 m/s here), gravity,
#     they land on the floor round the hole (hatch half size 145 x 155 cm) and lie; removed at 8.67 s (260 frames).
#   NEVEC (uOm8604): every piece above 1 m topples outward from the centre and falls to the base, the top ones first;
#     LP1 hides the unit at 4.42 s.
def simulate(rec, bind, local, vbones, g=980.0):
    import numpy as np
    rng = np.random.default_rng(863 if rec == "hatch" else 8604)
    B = [np.array(m, dtype=np.float64).reshape(4, 4) for m in bind]
    nb = len(B)
    # piece centre per bone = mean of its vertices (model space), from the converted local model
    import lp1_mod
    mdl = lp1_mod.Lp2Model(local)
    P = np.array([struct.unpack_from("<3f", mdl.vb, 28 * i) for i in range(len(mdl.vb) // 28)])
    cen = np.array([b[3, :3] for b in B])
    cnt = np.zeros(nb)
    acc = np.zeros((nb, 3))
    for i, bl in enumerate(vbones):
        b = max(bl, key=lambda x: x[1])[0]
        acc[b] += P[i]; cnt[b] += 1
    for b in range(nb):
        if cnt[b]:
            cen[b] = acc[b] / cnt[b]
    if rec == "hatch":
        fps, dur = 30.0, 8.67
        moving = list(range(1, nb))
        v0, spin = {}, {}
        for b in moving:
            d = cen[b] - np.array([0, -10.0, 0])
            d /= max(np.linalg.norm(d), 1e-6)
            v0[b] = d * 1.2 * 250 + np.array([0, 150.0, 0])   # cm/s (LP1 lands them within ~1.5 m of the hole)
            spin[b] = rng.normal(0, 4.0, 3)    # rad/s
        floor = lambda p: 0.0 if (abs(p[0]) > 145 or abs(p[2]) > 155) else -1400.0
        delay = {b: 0.0 for b in moving}
    else:
        fps, dur = 10.0, 4.42
        moving = [b for b in range(1, nb) if cen[b][1] > 100]
        top = max(cen[b][1] for b in moving) if moving else 1.0
        v0, spin, delay = {}, {}, {}
        for b in moving:
            out = np.array([cen[b][0], 0, cen[b][2]])
            out = out / max(np.linalg.norm(out), 1e-6)
            v0[b] = out * rng.uniform(150, 600) + np.array([0, rng.uniform(0, 200), 0])
            spin[b] = rng.normal(0, 1.5, 3)
            delay[b] = 0.6 * (1 - cen[b][1] / top) + rng.uniform(0, 0.2)
        floor = lambda p: 0.0
    frames = []
    n = int(round(dur * fps)) + 1
    for k in range(n):
        t = k / fps
        J = [b.copy() for b in B]
        for b in moving:
            tt = max(0.0, t - delay[b])
            p0 = cen[b]
            # ballistic until the floor; then it lies where it landed
            v = v0[b]
            a = -g
            # time to hit floor: p0.y + v.y tt + a/2 tt^2 = floor
            fl = floor(p0 + v * 0.3)
            disc = v[1] ** 2 - 2 * a * (p0[1] - fl)
            th = (-v[1] - np.sqrt(max(disc, 0))) / a if disc >= 0 else tt
            th = max(th, 0.0)
            te = min(tt, th)
            pos = p0 + v * te + np.array([0, 0.5 * a * te * te, 0])
            ang = spin[b] * te
            th_ = np.linalg.norm(ang)
            R = np.eye(3)
            if th_ > 1e-6:
                kx = ang / th_
                K = np.array([[0, -kx[2], kx[1]], [kx[2], 0, -kx[0]], [-kx[1], kx[0], 0]])
                R = np.eye(3) + np.sin(th_) * K + (1 - np.cos(th_)) * K @ K
            # world = bind_b moved: rotate about the piece centre, then move the centre (row vectors)
            M = np.eye(4)
            M[:3, :3] = R.T
            T1 = np.eye(4); T1[3, :3] = -p0
            T2 = np.eye(4); T2[3, :3] = pos
            J[b] = B[b] @ T1 @ M @ T2
        frames.append(np.stack(J))
    return np.stack(frames), fps


def door_lines(out_root, stage):
    p = os.path.join(out_root, stage, "doors.txt")
    doors = []
    for line in open(p, encoding="latin1"):
        if not line.startswith("door "):
            continue
        d = {"n": int(line.split()[1])}
        for tok in line.split()[2:]:
            if "=" in tok:
                k, v = tok.split("=", 1)
                d[k] = v
        doors.append(d)
    return doors


def door_matrix(d):
    m = [float(x) for x in d["mat"].split(",")]
    p = [float(x) for x in d["pos"].split(",")]
    return [m[0], m[1], m[2], 0, m[4], m[5], m[6], 0, m[8], m[9], m[10], 0, p[0], p[1], p[2], 1]


def fall_series(box, sign, fps, height=700.0):
    """joint 0 world matrices (model space) of a rigid plate tipping about its bottom edge (z = box edge on the fall
    side) until it lies flat: theta'' = 3 g / (2 L) sin(theta), theta(0) = 3 deg, omega(0) = 0.6 rad/s"""
    import numpy as np
    g, L = 980.0, height
    th, om, dt = math.radians(3), 0.6, 1.0 / 240
    out, t, nxt = [], 0.0, 0.0
    z0 = box[5] if sign > 0 else box[2]
    while True:
        if t >= nxt - 1e-9:
            c, s = math.cos(th), math.sin(th)
            # rotate about the x axis through (y=0, z=z0): positive sign tips +y towards +z
            R = np.array([[1, 0, 0, 0], [0, c, s * sign, 0], [0, -s * sign, c, 0], [0, 0, 0, 1]], dtype=np.float64)
            T1 = np.eye(4); T1[3, 2] = -z0
            T2 = np.eye(4); T2[3, 2] = z0
            out.append((T1 @ R @ T2).reshape(16))
            nxt += 1.0 / fps
            if th >= math.pi / 2 - 1e-6:
                break
        om += 1.5 * g / L * math.sin(th) * dt
        th = min(math.pi / 2, th + om * dt)
        t += dt
    return out


def bake(stages, out_root, all8604=False, log=print):
    import numpy as np
    for stage in stages:
        doors = door_lines(out_root, stage)
        lines = ["# LP1 break sequences of %s (work\\lp1-port\\lp1_crumble.py, Crumble). Read by work\\dll\\src\\lp1\\lp1_crumble.cpp." % stage,
                 "# seq <door n> cls= frames=<path %03d> nframes= fps= hold=<s the last frame stays> fade=<s> fx=<name,...> [dir=<+1|-1 local z, two sets>]"]
        sources = {}
        for d in doors:
            cls = d.get("cls")
            spec = SEQ.get(cls)
            if not spec or d.get("breakable") != "1":
                continue
            if cls == "uOm8604" and not all8604 and d.get("grp") != "50" and "breakzone" not in d and d["n"] not in AKFIX_8604.get(stage, ()):
                lines.append("# door %d (%s): no frames baked (only the structures that break in play; --all8604 bakes all)" % (d["n"], cls))
                continue
            if cls not in sources:
                sources[cls] = skinned_source(stage, cls)
            local, vbones, bind = sources[cls]
            U = np.array(door_matrix(d), dtype=np.float64).reshape(4, 4)
            sets = []
            if "rec" in spec:
                recp = os.path.join(DATA, spec["rec"] + ".npz")
                if os.path.exists(recp):
                    z = np.load(recp)
                    J = z["joints"].astype(np.float64).reshape(z["joints"].shape[0], -1, 4, 4)
                    fps = float(z["fps"])
                    Urec = np.linalg.inv(np.array(bind[0], dtype=np.float64).reshape(4, 4)) @ z["first"].astype(np.float64).reshape(-1, 4, 4)[0]
                    how = "LP1 recording %s" % recp
                else:   # no recording from the player's LP1: the approximate fall from LP1's model + break code
                    J, fps = simulate(spec["rec"], bind, local, vbones)
                    Urec = np.eye(4)
                    how = "APPROXIMATE (no %s: python work\\lp1ref\\crumble_rec.py record, then lp1_crumble.py extract)" % recp
                Jt = J @ np.linalg.inv(Urec) @ U
                sets.append(("", Jt.reshape(Jt.shape[0], -1, 16), fps))
                lines.append("# door %d (%s): %s" % (d["n"], cls, how))
                log("%s door %d %s: %s" % (stage, d["n"], cls, how))
            else:
                box = [float(x) for x in d["box"].split(",")]
                fps = spec["fps"]
                for sign, tag in ((1, "p"), (-1, "m")):
                    loc = fall_series(box, sign, fps)
                    Jt = [[(np.array(bm, dtype=np.float64).reshape(4, 4) @ L.reshape(4, 4) @ U).reshape(16) for bm in bind] for L in loc]
                    sets.append((tag, Jt, fps))
            for tag, Jt, fps in sets:
                frames = bake_frames(local, vbones, bind, Jt, U, log)
                rel = B.join(("lpc", stage, "crumble", "d%d%s_" % (d["n"], tag)))
                for k, data in enumerate(frames):
                    write(_lpc(out_root, rel + "%03d.mod" % k), data)
                size = sum(len(x) for x in frames)
                hold = spec.get("lie", 0.0) - (len(frames) - 1) / fps if "lie" in spec else 0.0
                lines.append("seq %d cls=%s frames=%s%%03d nframes=%d fps=%g hold=%.3f fade=%.3f fx=%s%s" % (
                    d["n"], cls, rel, len(frames), fps, max(0.0, hold), spec.get("fade", 0.0), ",".join(spec["fx"]),
                    (" dir=%s" % ("+1" if tag == "p" else "-1")) if tag else ""))
                log("%s door %d %s%s: %d frames at %g fps, %.1f MB" % (stage, d["n"], cls, tag, len(frames), fps, size / 1e6))
        write(os.path.join(out_root, stage, "crumble.txt"), ("\r\n".join(lines) + "\r\n").encode())


# the group-0 structures the Green Eye's attacks break in LP1 (parity s223-WC05, Akfix's trigger side): baked too
# Akfix 2026-11-24: the 3 group-0 NEVEC structures the group-100 Green Eye breaks on its walk (LP1, Parity s223-OB10):
# door 9 (11807, -53286), door 10 (8067, -52246), door 8 (8042, -54051) (lpc\s223\doors.txt numbers)
# Crumble2 2026-11-26: real LP1 (game\LP1o, a tour then 100 s parked, work\scratch\crumble2b\ge_tour1*): its foot shapes
# break all ten group-0 structures in turn: 9 (+19.5 s), 10 + 8 (+30.4), 7, 3, 6 (+38.5 .. 41.3), 13 + 12 (+62.7), 11 + 4 (+93.8)
AKFIX_8604 = {"s223": (3, 4, 6, 7, 8, 9, 10, 11, 12, 13)}


# ---------------------------------------------------------------- effects
def fx(out_root, log=print):
    import lp1_effects as X, lp2_efl as L2
    cv = X.Converter("s104", out_root, log)
    cv.unit_sets = True
    made = []
    for name, (arc, esl, rel, mat, grp) in FX.items():
        cv.arcs = [mtlib.Arc(os.path.join(X.SRC1, arc))]
        d = cv.find(X.T_ESL, esl)
        if d is None:
            log("%s: %s not in %s" % (name, esl, arc)); continue
        s = X.Lp1Set(esl, d)
        els, skipped = [], {}
        for inst in s.instances:
            if mat is not None and not (inst["material"] < 0 or inst["material"] == mat):
                continue
            if grp is not None and not (inst["group"] < 0 or inst["group"] == grp):
                continue
            el = s.elements[inst["elem"]]
            el2, why = cv.element(inst, el, world_pos=not rel)
            if el2 is None:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            blk = bytearray(el2.blocks[0]); L2.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
            els += X.split_big(el2)
        if els:
            cv.write(B.join(("lpc", "crumble", name + ".efl")), L2.build(X.draw_order(els)))
            made.append(name)
        log("fx %-9s %s: %d instances -> %d elements, skipped %s" % (name, esl, len(s.instances), len(els), skipped or "-"))
    cv.write(B.join(("lpc", "crumble", "fx.txt")), ("".join("res %s %s\n" % r for r in cv.resources) +
                                                     "".join("set lpc\\crumble\\%s\n" % m for m in made)).encode())


def _lpc(out_root, rel):
    r"""Break1 2026-12-09: where an in-game path lpc\<x> goes under --out (the output root IS lpc\). Was
    os.path.join(dirname(out_root), rel): with --out <copy>\nativePC\lpc-train-data (the merge train) the models and
    link layouts went into the copy's own nativePC\lpc and only live.txt reached the train's other copies."""
    parts = rel.split(B)
    if parts and parts[0].lower() == "lpc":
        parts = parts[1:]
    return os.path.join(out_root, *parts)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == data:
        return
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


# ---------------------------------------------------------------- live Havok (Crumble round 2, 2026-11-24): LP1's own break data
# LP1's pieces are Capcom link-collision layouts (rHavokLinkCollisionLayout, XFS: per joint a list of primitive shapes:
# mShape / mSetPos / mSize / mRadius / mWeight / damping / friction / restitution / mSetAng), one file per joint
# (tool\Havok\LinkCollision\om8604_NNN, om863f_NNN). LP2's class has the SAME property list (checked against LP2's own
# tool\Havok\LinkCollision\om86d5\om86d5_00), so lp1_xfs's v4 -> v8 conversion (class ids remapped) is all it takes;
# LP2's shape factory (0x0080D260 / locked 0x0080E310) builds the bodies from them.
LINK_CLASSES = ("uOm863f", "uOm8604", "uOm8637")   # Crumble5 2026-11-28: + s223's catwalk bridges
# Break1 2026-12-09: + s104's warehouse panel: ONE layout for the whole panel, tool\Havok\LinkCollision\om8653 (no
# joint number: written as om8653_000; LP1 uOm8653::vfunc_63 0x008E2B20 builds one body from it)
LINK_CLASSES += ("uOm8653",)


def links(out_root, stages=("s223",), log=print):
    import lp1_doors as D, lp1_xfs
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    lp1_id = mtlib.lp1_type_id("rHavokLinkCollisionLayout")
    rep = {}
    for stage in stages:
        packs, recs = D.lp1_records(stage)
        for cls in LINK_CLASSES:
            m = cls[1:].lower()
            got = []
            for p in packs:
                a = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", p + ".arc"))
                for e in a.entries:
                    nm = e.name.lower().split(B)[-1]
                    if e.type == lp1_id and (nm.startswith(m + "_") or nm == m):   # Break1: om8653 has no number
                        d2, _cls = lp1_xfs.convert(e.data)
                        x = xfs8.XFS(d2)
                        j = xfs8.to_json(x)
                        shapes = j["root"]["mpLayoutInfoList"]
                        # Crumble5: three-digit file numbers (the DLL reads <m>_%03d; LP1's bridge layout is om8637_00)
                        num = int(nm.split("_")[-1]) if nm != m else 0
                        rel = B.join(("lpc", "crumble", "link", m, "%s_%03d" % (m, num)))
                        write(_lpc(out_root, rel + ".hlc"), d2)
                        got.append((num, len(shapes), sum(s["p->mWeight"] for s in shapes)))
            got.sort()
            if not got and cls in rep:
                continue   # Break1: each class lives in one stage's packs; keep what an earlier stage found
            rep[cls] = got
            log("%s %s: %d link-collision layouts (joints %s .. %s), %d shapes, mass %.0f -> lpc/crumble/link/%s/" % (
                stage, cls, len(got), got[0][0] if got else "-", got[-1][0] if got else "-", sum(g[1] for g in got),
                sum(g[2] for g in got), m))
    return rep


# ---------------------------------------------------------------- live Havok, step 2 (Crumble2, 2026-11-24): the pieces' model
# LP1 draws the broken object as its own skinned model (one bone per piece; mesh group N = bone ID N = link layout
# file N) with the joints written from the Havok bodies each frame. We convert that model to an LP2 skinned MOD on
# its own skeleton (lp1_demo.convert_model, GreenEye's LP1 -> LP2 converter: ids, parents, local matrices as LP1),
# keeping only the mesh groups LP1 shows after the break (the intact object stays our door stand-in until then):
#   uOm863f update 0x00880040: mask |= 0x3F, &= ~0x21 -> groups 1..4 (0 = the intact pane, 5 hidden)
#   uOm8604 variant 4 0x008A7B90 / variant 0 0x008A6900, state 0: groups 0 / 1 (intact) hidden, every even group
#           and every group > 122 hidden -> the odd groups 3..121 (the even ones <= 122 still get bodies, unseen)
LIVE = {
    # Break4 2026-12-22 (s223-WC02): LP1 draws the pieces' top faces pale cyan-silver (LP1o +5 s: (132..167, 184..218,
    # 197..229)) from a ~70 grey _BM (sShader's XfEnvCube sheen); ours drew the _BM as is: near black (~(35, 45, 45)).
    # A uniform _CM cube (as the demo Akrid's AK_CUBE) changed nothing visible, so the sheen is baked into the live
    # model's _BM (lp1_boss.bake_tm: BM x kd + add x (0.4 + 0.6 x BM grey)). LP1CRUMBLE_GLASS_BAKE=0 = LP1's _BM as is.
    "uOm863f": dict(keep=lambda g: g in (1, 2, 3, 4),
                    bake=None if os.environ.get("LP1CRUMBLE_GLASS_BAKE", "1") == "0" else dict(kd=1.4, kt=0.0, add=(120, 175, 190))),
    "uOm8604": dict(keep=lambda g: g % 2 == 1 and 3 <= g <= 121),
    # Break1 2026-12-09: the other variants leave other groups on (s223's group-0 structures):
    #   variant 1 0x008A7260 / variant 0 0x008A6900: every group (i & 3) != 0, 2..122 (all of them get bodies)
    #   variant 2 0x008A84C0: only the groups i % 8 == 0 below 123 (8, 16 .. 120)
    "uOm8604v1": dict(keep=lambda g: g % 4 != 0 and 2 <= g <= 122, src="uOm8604"),
    "uOm8604v2": dict(keep=lambda g: g % 8 == 0 and 8 <= g <= 120, src="uOm8604"),
    # Crumble5 2026-11-28: uOm8637 vfunc_63 0x008AA1E0: mask &= ~1 and groups 1..20 on (the planks; 0 = the intact bridge)
    "uOm8637": dict(keep=lambda g: 1 <= g <= 20, path="scr\\stage2\\s223\\om8637"),
    # Break1 2026-12-09: s104's warehouse panel (uOm8653::vfunc_63 0x008E2B20: no mask change, the whole panel on
    # one Havok body); the model comes from s104's packs
    "uOm8653": dict(keep=lambda g: True, stage="s104"),
}


class _StageSource:
    """lp1_demo.convert_model's source interface over a stage's LP1 packs (+ core)."""
    def __init__(self, packs):
        self.path = ",".join(packs)
        self.arcs = [mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", p + ".arc")) for p in packs + ["core"]
                     if os.path.exists(os.path.join(mtlib.ROOT, "source-files", "LP1", p + ".arc"))]

    def get(self, path, magic=None, typ=None):
        for a in self.arcs:
            for e in a.entries:
                if e.name.lower() == path.lower() and (magic is None or e.data[:len(magic)] == magic) and \
                        (typ is None or e.type == typ):
                    return e.data
        return None

    def find_texture(self, base):
        t = mtlib.lp1_type_id("rTexture")
        for a in self.arcs:
            for e in a.entries:
                if e.type == t and e.name.split(B)[-1].lower() == base.lower():
                    return e.data
        return None


def live_models(out_root, stage="s223", log=print):
    import lp1_demo, lp1_doors as D
    srcs = {}          # Break1 2026-12-09: each class from its own stage's packs (LIVE[cls]["stage"], default s223)
    rep = {}
    orig = lp1_demo.far_lod_meshes
    for cls, spec in LIVE.items():
        st = spec.get("stage", "s223")
        if st not in srcs:
            srcs[st] = _StageSource(D.lp1_records(st)[0])
        src = srcs[st]
        m = cls[1:].lower()
        sm = spec.get("src", cls)[1:].lower()          # Break1: the per-variant models are LP1's om8604
        path = spec.get("path") or "model\\om\\%s\\%s" % (sm, sm)
        keep = spec["keep"]
        # convert_model drops far-LOD meshes through lp1_demo.far_lod_meshes: the groups LP1 hides after the break
        # are dropped the same way
        lp1_demo.far_lod_meshes = lambda d, skin, keep=keep: orig(d, skin) | {
            mi for mi, me in enumerate(skin.meshes) if not keep(me["group"])}
        try:
            rel = B.join(("lpc", "crumble", "live", m))
            mods, texs, mrep = lp1_demo.convert_model(src, path, _lpc(out_root, rel), rel)
        finally:
            lp1_demo.far_lod_meshes = orig
        if len(mods) != 1:
            raise ValueError("%s: %d model parts (expected 1)" % (cls, len(mods)))
        if spec.get("bake"):   # Break4 2026-12-22: LP1's glass sheen baked into the _BM (see LIVE)
            import lp1_boss
            for fn in list(texs):
                if "_BM" in os.path.basename(fn).upper():
                    texs[fn] = lp1_boss.bake_tm(texs[fn], texs[fn], spec["bake"])
        write(_lpc(out_root, rel + B + m + ".mod"), mods[0])
        for fn, data in texs.items():
            write(fn, data)
        rep[cls] = dict(model=rel + B + m, vertices=mrep["vertices"], bones=len(mrep["bone_ids"]),
                        textures=len(texs), size=len(mods[0]))
        log("%s: %s.mod (%d bones, %d vertices, %d textures, %.1f KB)" % (cls, rel + B + m, len(mrep["bone_ids"]),
                                                                         mrep["vertices"], len(texs), len(mods[0]) / 1e3))
    lines = ["# LP1's break pieces, live in LP2's Havok (work\\lp1-port\\lp1_crumble.py live, Crumble2). Read by",
             "# work\\dll\\src\\lp1\\lp1_crumble_live.cpp. Generated from the player's own LP1 files: never commit.",
             "# live <cls> model=<rModel> link=<rHavokLinkCollisionLayout, %03d = bone ID> first=<id> last=<id>"]
    for cls in LIVE:
        m = LIVE[cls].get("src", cls)[1:].lower()     # Break1: the link layouts are the source class's
        got = rep.get(cls)
        if not got:
            continue
        ids = sorted(int(f.split("_")[-1].split(".")[0]) for f in os.listdir(_lpc(out_root, B.join(("lpc", "crumble", "link", m))))
                     if f.endswith(".hlc")) if os.path.isdir(_lpc(out_root, B.join(("lpc", "crumble", "link", m)))) else []
        if not ids:
            log("%s: no link layouts (run lp1_crumble.py links first)" % cls)
            continue
        lines.append("live %s model=%s link=lpc\\crumble\\link\\%s\\%s_%%03d first=%d last=%d" % (
            cls, got["model"], m, m, ids[0], ids[-1]))
    write(os.path.join(out_root, "crumble", "live.txt"), ("\r\n".join(lines) + "\r\n").encode())
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["extract", "bake", "fx", "all", "links", "live"])
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--all8604", action="store_true")
    a = ap.parse_args()
    if a.cmd == "extract":
        extract()
    if a.cmd in ("bake", "all"):
        bake(a.stages or ["s223", "s104"], a.out, a.all8604)
    if a.cmd in ("fx", "all"):
        fx(a.out)
    if a.cmd in ("links", "live"):
        # Break1 2026-12-09: s104 too (the warehouse panel's layout), whatever stages are named
        links(a.out, sorted(set((a.stages or []) + ["s223", "s104"])))
    if a.cmd == "live":
        live_models(a.out, (a.stages or ["s223"])[0])


if __name__ == "__main__":
    main()
