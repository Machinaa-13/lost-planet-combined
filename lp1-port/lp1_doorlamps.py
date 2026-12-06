r"""LP1 door lamps (Hive2, 2026-11-24): the warning lamps LP1's s223 doors light while they move, as LP2 effect lists.
Python 3 stdlib only.

    python lp1_doorlamps.py [--out <game copy>\nativePC\lpc]          (default: game\LP2\nativePC\lpc)

LP1 (LostPlanetDX10.exe): uOm8317::update 0x0087CF70 (LP2's uOm8317::vfunc_53 0x00D0CE60 is the same code, minus
LP1's SE and effect calls) spawns, while a door moves, effects through FUN_0067C1C0(id, 0, 0, door, joint 0xFF,
synchro bit, 0, 0x12): 0x5000161 / 0x5000162 = effect\sl_OM\om831700 group 0 / 1 (synchro bits 2 / 1),
0x5000163 / 0x5000164 = effect\sl_OM\om831701 group 0 / 1 (bits 8 / 4) (group = id - 0x5000161 / - 0x5000163 in
FUN_0067C1C0's switch). A synchro effect lives while its bit is set in the door's mSynchroFlag (set every frame of the
motion; LP2 still sets the same bits at uCharacter +0x1120, it only lost the spawn calls). Each set has two lamps
(the elements sit left / right of the door at about x +-185, y 80..160, z +-110..+260 in the door's frame): sprites
(type 0), 3D quads (type 2, here sprites: lp1_effects.py's approximation) and type 15 (not converted, logged).
Instances of group -1 belong to both groups.

Writes (new files only, lp1_effects.py's Converter: textures / anims under lpc\fx\effect\...):
  lpc\fx\unit\lamp_om831700_g0.efl, _g1, lamp_om831701_g0.efl, _g1   elements relative to the emitter
  lpc\fx\unit\lamps_fx.txt     res lines (textures / anims; src\lp1\lp1_doorlamps.cpp loads them first, flag 1)
  lpc\fx\unit\lamps_report.json
  lpc\fx\unit\lockscreen_<set>_<n>.efl   the open-state blue screen of one lock panel (Map223b, see build_screens)
  lpc\<stage>\lockscreens.txt             where each lock panel's screen is (for lp1_doorlamps.cpp)

Lock screens (Map223b 2026-12-04, parity s223-WC01): LP1's open-state set (om831700 / om831701 group 1) lays an
alpha-blended blue type-2 quad (plane 4 = upright, facing the door's z) over the screen of the lock panel next to the
door. The panel is LP1 level geometry (s223-02, material s223-BM-s), not part of the door. LP1 draws it with blend
SRC_ALPHA / SRC_COLOR (out = src * a + dst * src: the red screen is multiplied by the blue, hence LP1's deep blue even at
alpha 0x24..0x64); as an additive camera-facing sprite (the lamp lists' approximation) it vanished into the lit red
screen. Here: the screens are found in the level mesh (the display's UV rect of s223-BM-s: a flat 37 x 24.7 cm
rectangle recessed 2 cm into the panel's frame), each one is paired with the door record + LP1 element that lands on
it (LP1's offsets, rotated by the record's yaw, land within 1.6 cm of the display's centre, 0.3 cm in front of to
1.2 cm behind its plane), and written as their own list: one LP2 oriented quad (draw kind 2, orient 0x642: flat in the
emitter's XZ plane; the element's own rotation +0x170 x = 90 deg stands it up, facing the emitter's z) at LP1's
position moved onto the display plane + SCREEN_LIFT (the frame's lip clips the quad's ends as in LP1); the DLL spawns
it with the display's yaw (spawn euler y, as the footprints).
Found in game (LP2s 2026-12-04, red test quads): an upright kind-2 quad spans scaleX / scaleY either side of the
emitter (LP1's half sizes); the element quaternion (common +0x40) is not what turns a kind-2 quad, the +0x170
rotation is; LP1's depth offset byte (element +0x74 = -1 -> draw +0x0C) pushed the quad behind the display (only the
part below the camera's line showed), so it is 0 here.
Blend: LP2 has no SRC_COLOR destination factor (lp2_efl.BLEND_MODES). Tried in game: 13 (DEST_COLOR / INV_SRC_ALPHA)
darkened nothing (a black quad left the screen as it was), 3 (SRC_COLOR / INV_SRC_ALPHA) only added (purple), 5 / 6
(reverse subtract) could not take the lit screen down; 1 (SRC_ALPHA / INV_SRC_ALPHA) works. LP1's shape is in the
cell's COLOUR (cell 19: a crisp rounded rect on black; its alpha is a soft square), so each list gets its own mask
texture lpc\fx\unit\lockscreen_mask_<seq>.tex (white, alpha = the cell's colour) and draws it in blend 1 with
LP1's colour squared per channel (LP1's dst * src over the red screen takes the red / green out: (29, 70, 254) ->
(3, 19, 253); LP1's own frame of the walkway panel measures (6, 43, 225)) at alpha SCREEN_ALPHA (LP1's multiply lets
the screen's pattern show through a little). Those quads leave the lamp
lists.
LP1FX_LOCKSCREENS=0: off (the quads stay in the lamp lists as sprites, as before).
"""
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_effects as X  # noqa: E402
import lp2_efl as L  # noqa: E402
import lp1_geo, lp1_mod, lp1_osf, lp1_tex, lp1_texdec, qa_inventory  # noqa: E402

B = chr(92)
SETS = [("om831700", 0), ("om831700", 1), ("om831701", 0), ("om831701", 1)]
ARC = "m00_s220"      # LP1 Mission 0's pack (s223's doors)
HOLD = os.environ.get("LP1FX_LAMP_HOLD", "1") != "0"   # Map223 2026-12-02: steady lamps, one effect per door state
# Map223b 2026-12-04: the lamps' type-15 point lights (2 per set: 60 cm in front of / behind the panel, group 2, mStart /
# mEnd 50..77 / 106..140 cm, brightness 2.8) light nothing in LP1: uPointLight::vfunc_13 0x005B4060 tests the lit OBJECT's
# position (not per pixel) and group 2 is the scenery's (env_mod.py: its diffuse is in the lightmaps), whose model centres
# are metres away; the door's own centre is 1.9 m off. Converted (group 0x7FFFFFFF, per pixel) they washed the panel and
# the wall pink (shut) / cyan (open) and blew the lock screen out white (LP1's shot: a plain red screen, walls unlit).
LIGHTS = os.environ.get("LP1FX_LAMP_LIGHTS", "0") != "0"
SCREENS = os.environ.get("LP1FX_LOCKSCREENS", "1") != "0"   # Map223b 2026-12-04: lock panel screens, see the docstring
SCREEN_STAGES = ["s223"]              # the stages with uOm8317 doors that light a panel (LP1 modes 0 / 4)
SCREEN_TEX = "s223-BM-s"              # the lock panel's texture; its display is this UV rect (256 x 256 px: 54..185 x 36..125)
SCREEN_UV = (54 / 256.0, 185 / 256.0, 36 / 256.0, 125 / 256.0)   # triangle centroids: the bevel below starts at v 0.48
SCREEN_LIFT = 1.5                     # cm in front of the display plane (its frame lip is 2 cm out; at 0.5 cm the quad z-fought it)
SCREEN_ALPHA = 0.9                    # how much of the screen the quad hides (LP1's dst * src keeps some of its pattern)
SCREEN_MATCH = 15.0                   # cm: an LP1 quad belongs to a screen when its world position is this close
MODE_SET = {0: "om831700", 4: "om831701"}   # LP1 uOm8317::update 0x0087CF70: mode 0 lights om831700, mode 4 om831701
OPEN_BIT = {"om831700": 1, "om831701": 4}   # synchro bit of group 1 (the open state) per set


def build(lpc, log=print):
    cv = X.Converter("s223", lpc, log)
    cv.arcs.insert(0, mtlib.Arc(os.path.join(X.SRC1, ARC + ".arc")))
    cv.unit_sets = True
    rep = dict(sets={})
    screen_quads = set()
    if SCREENS:
        for stage in SCREEN_STAGES:
            rep.setdefault("screens", {})[stage] = build_screens(cv, lpc, stage, screen_quads, log)
    for name, group in SETS:
        if os.path.exists(X.os.path.join(mtlib.WORK, "STOP")):
            log("work\\STOP: stopping")
            break
        path = B.join(("effect", "sl_OM", name))
        d = cv.find(X.T_ESL, path)
        key = "lamp_%s_g%d" % (name, group)
        if d is None:
            rep["sets"][key] = "missing"
            continue
        s = X.Lp1Set(path, d)
        els, why = [], {}
        for n, inst in enumerate(s.instances):
            if inst["group"] not in (group, -1):
                continue
            if (name, n) in screen_quads:    # drawn on the panel by its lockscreen list (build_screens)
                why["lock screen quad (lockscreen list)"] = why.get("lock screen quad (lockscreen list)", 0) + 1
                continue
            if not LIGHTS and s.elements[inst["elem"]].type == 15:
                k = "type-15 light (lights nothing in LP1: LP1FX_LAMP_LIGHTS)"
                why[k] = why.get(k, 0) + 1
                continue
            try:
                el2, w = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            except Exception as ex:      # noqa: BLE001 - one odd element must not stop the set
                el2, w = None, "error: %s" % ex
            if el2:
                blk = bytearray(el2.blocks[0])
                L.setf(blk, 0, "I", 0xFFFFFFFF)   # as lp1_demo_fx.py: the element runs for any group of the list
                if HOLD:
                    # Map223 2026-12-02 (MissionDiff: ~420 lamp sets per tour, LP1 3): LP1 makes a synchro effect once and
                    # it lives while the door's bit is set; ours ended every ~0.33 s (finite emit cycles) and was spawned
                    # again. Emit forever (cycles / pause 0) with Cine9's steady-lamp envelope (hold 0xFFFF ticks, hold
                    # flag off): one effect per door state; lp1_doorlamps.cpp still kills it when the bit clears.
                    L.setf(blk, 0xAC, "HH", 0, 0)
                    L.setf(blk, 0xB4, "HH", 0, 0)
                el2.blocks[0] = bytes(blk)
                if HOLD and el2.blocks[2] and len(el2.blocks[2]) >= 0x10 and el2.kinds[2] in (1, 2):
                    env2 = bytearray(el2.blocks[2])
                    L.setf(env2, 0x004, "HH", 0xFFFF, 0)
                    env2[0xE] &= 0xFE
                    el2.blocks[2] = bytes(env2)
                els.append(el2)
            else:
                why[w] = why.get(w, 0) + 1
        if els:
            cv.write(X.PREFIX + "unit" + B + key + ".efl", L.build(X.draw_order(els)))
        rep["sets"][key] = dict(kept=len(els), skipped=why)
        log("%s: %d element(s) kept, skipped %s" % (key, len(els), why))
    res = []
    for r in cv.resources:
        if r not in res:
            res.append(r)
    cv.write(X.PREFIX + "unit" + B + "lamps_fx.txt", ("".join("res %s %s\n" % r for r in res)).encode("latin1"))
    cv.write(X.PREFIX + "unit" + B + "lamps_report.json", json.dumps(rep, indent=1).encode("utf-8"))
    return rep


# ------------------------------------------------------------------ lock panel screens (Map223b 2026-12-04)
def _sub(a, b):
    return [a[i] - b[i] for i in range(3)]


def _cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def _norm(v):
    n = math.sqrt(sum(x * x for x in v)) or 1.0
    return [x / n for x in v]


def find_screens(stage):
    """the lock panels' screens in the LP1 stage's level models: centre, unit normal, size (cm), triangles"""
    arc = mtlib.Arc(os.path.join(X.SRC1, stage + ".arc"))
    t_model = mtlib.lp1_type_id("rModel")
    u0, u1, v0, v1 = SCREEN_UV
    out = []
    for e in arc.entries:
        if e.type != t_model or not e.name.lower().startswith(B.join(("scr", "stage2", stage, "")).lower()):
            continue
        m = lp1_geo.Lp1Model(e.data, absolute=True)
        mats = lp1_mod.lp1_materials(m)
        for mi, me in enumerate(m.meshes):
            if me["stride"] != 32:
                continue
            slot = mats[me["material"]]["slots"][0]
            if not (0 < slot <= len(m.textures)) or not m.textures[slot - 1].lower().endswith(SCREEN_TEX.lower()):
                continue
            clusters = []
            for t in m.triangles(me, absolute=True):
                vs = [m.vertex(i) for i in t]
                uc, vc = sum(v[1][0] for v in vs) / 3, sum(v[1][1] for v in vs) / 3
                if not (u0 < uc < u1 and v0 < vc < v1):
                    continue
                c = [sum(v[0][k] for v in vs) / 3 for k in range(3)]
                for cl in clusters:
                    if math.dist(cl["seed"], c) < 60.0:
                        cl["tris"].append([v[0] for v in vs])
                        break
                else:
                    clusters.append(dict(seed=c, tris=[[v[0] for v in vs]]))
            for cl in clusters:
                pts = [p for tri in cl["tris"] for p in tri]
                lo = [min(p[k] for p in pts) for k in range(3)]
                hi = [max(p[k] for p in pts) for k in range(3)]
                nrm = [0.0, 0.0, 0.0]
                for a, b, c in cl["tris"]:
                    cr = _cross(_sub(b, a), _sub(c, a))
                    nrm = [nrm[k] + cr[k] for k in range(3)]
                out.append(dict(model=e.name, mesh=mi, tris=len(cl["tris"]), centre=[(lo[k] + hi[k]) / 2 for k in range(3)],
                                normal=_norm(nrm), size=[hi[k] - lo[k] for k in range(3)]))
    return out


def door_records(stage):
    """LP1's uOm8317 records of the stage's pack: (record index, mode, pos, yaw degrees)"""
    out = []
    seen = set()
    for p in qa_inventory.pack_names(stage):
        for e in mtlib.Arc(os.path.join(X.SRC1, p + ".arc")).entries:
            if e.type != mtlib.lp1_type_id("rObjSet") or e.name in seen:
                continue
            seen.add(e.name)
            for r in lp1_osf.read_lp1_osf(e.data)["Om"]:
                if lp1_osf.name_of(r["cls"]) == "uOm8317":
                    out.append(dict(rec=r["index"], mode=r["userData"][0], pos=r["pos"], yaw=r["angle"][1]))
    return out


def mask_texture(cv, lp1el, seq):
    """lpc\\fx\\unit\\lockscreen_mask_<seq>.tex: the efa cell of LP1's quad as an alpha mask (white, alpha = the cell's
    brightest channel), one mip; registered as a resource of lamps_fx.txt. Returns its path or None."""
    efa = cv.efa(lp1el.efa) if lp1el.efa else None
    src = cv.find(X.T_TEX, lp1el.textures[0]) if lp1el.textures else None
    if not efa or src is None or seq >= len(efa.seqs) or not efa.seqs[seq]:
        return None
    x, y, w, h = efa.rects[efa.seqs[seq][0][0]]
    tw, th = struct.unpack_from("<HH", src, 12)
    fc = src[20:24].decode("latin1")
    px = lp1_texdec.decode(fc, tw, th, src[struct.unpack_from("<I", src, 0x28)[0]:])
    rgba = bytearray()
    for yy in range(y, y + h):
        for xx in range(x, x + w):
            i = (yy * tw + xx) * 4
            rgba += bytes((255, 255, 255, max(px[i], px[i + 1], px[i + 2])))
    data = lp1_texdec.encode_dxt5(w, h, bytes(rgba))
    lp1 = bytearray(0x2C)                     # an LP1 v0x70 texture header around it, then lp1_tex's usual conversion
    lp1[0:4] = b"TEX\0"
    struct.pack_into("<HBBBB", lp1, 4, 0x70, src[6], src[7], 1, 1)
    struct.pack_into("<HHI", lp1, 12, w, h, 1)
    lp1[20:24] = b"DXT5"
    struct.pack_into("<4f", lp1, 24, 1.0, 1.0, 1.0, 1.0)
    struct.pack_into("<I", lp1, 0x28, 0x2C)
    path = X.PREFIX + "unit" + B + "lockscreen_mask_%d" % seq
    out, _ = lp1_tex.convert(bytes(lp1) + data, path)
    out = out[:7] + bytes([0]) + out[8:]      # size shift 0, as the converter's effect textures
    cv.write(path + ".tex", out)
    if ("rTexture", path) not in cv.resources:
        cv.resources.append(("rTexture", path))
    return path


def screen_elements(cv, el2, lp1el):
    """an LP1 plane-4 type-2 quad -> one upright LP2 oriented quad centred on the emitter (see the docstring)"""
    b, o = lp1el.b, lp1el.o
    c = bytearray(el2.blocks[0])
    L.setf(c, 0x000, "I", 0xFFFFFFFF)            # any group of the list
    L.setf(c, 0x030, "3f", 0.0, 0.0, 0.0)        # centred on the emitter
    L.setf(c, 0x040, "4f", 0.0, 0.0, 0.0, 1.0)   # unrotated emitter: the spawn's yaw turns it
    L.setf(c, 0x0AC, "HH", 0, 0)                 # emit forever (HOLD: one effect per door state)
    L.setf(c, 0x0B4, "HH", 0, 0)
    env = el2.blocks[2]
    if env and len(env) >= 0x10 and el2.kinds[2] in (1, 2):
        e = bytearray(env)
        L.setf(e, 0x004, "HH", 0xFFFF, 0)
        e[0xE] &= 0xFE
        env = bytes(e)
    d0 = bytearray(el2.blocks[1])
    efa = cv.efa(lp1el.efa) if lp1el.efa else None
    seq = d0[0x52]
    if efa and seq < len(efa.seqs) and efa.seqs[seq]:
        x, y, cw, ch = efa.rects[efa.seqs[seq][0][0]]
        if ch >= 0x8000:   # a flipped cell (lp8100 seq 16: (0, 1024, 128, -256)): the same cell unflipped (seq 14; symmetric)
            want = (x, y - (0x10000 - ch), cw, 0x10000 - ch)
            for k, sq in enumerate(efa.seqs):
                if sq and efa.rects[sq[0][0]] == want:
                    d0[0x52] = k
                    break
    col = X.rgba(list(lp1el.f(0xA0, "4B")))
    w, h = X.pair(b, o + 0x120), X.pair(b, o + 0x128)
    rgb = sum(((col >> sh & 0xFF) ** 2 // 255) << sh for sh in (0, 8, 16))   # LP1's multiply: the screen's red goes
    mask = mask_texture(cv, lp1el, d0[0x52])
    out = []
    for blend, alpha in ((1, int(round(SCREEN_ALPHA * 255))),):
        d = bytearray(0x1F0)
        d[:0x170] = d0[:0x170]
        d[0x12] = (d[0x12] & 0xF0) | blend
        L.setf(d, 0x004, "I", struct.unpack_from("<I", d, 0x04)[0] & ~0x2004)   # no near fade, LP1's tone map
        L.setf(d, 0x020, "ff", 1.0, 0.0)          # size 1: the quad is scaleX x scaleY
        L.setf(d, 0x028, "ff", 0.0, 0.0)
        L.setf(d, 0x038, "I", 0)                  # no soft-particle fade against the screen behind it
        L.setf(d, 0x00C, "i", 0)                  # no depth offset (LP1's -1 put it behind the display)
        L.setf(d, 0x048, "I", rgb | alpha << 24)
        L.setf(d, 0x04C, "I", rgb | alpha << 24)
        L.setf(d, 0x170, "6f", math.pi / 2, 0, 0, 0, 0, 0)   # upright: the flat quad turned 90 deg about x (faces z)
        L.setf(d, 0x188, "6f", 0, 0, 0, 0, 0, 0)
        L.setf(d, 0x1A0, "I", 0x642)              # flat in the emitter's XZ plane (X.quad_lp2)
        L.setf(d, 0x1A4, "f", 1.0)
        L.setf(d, 0x1C0, "ff", *w)                # LP1 half width -> scaleX (along the emitter's X = the screen's width)
        L.setf(d, 0x1C8, "ff", *h)                # LP1 half height -> scaleY
        L.setf(d, 0x1D0, "ff", *X.pair(b, o + 0x130))
        L.setf(d, 0x1D8, "ff", *X.pair(b, o + 0x138))
        L.setf(d, 0x1E0, "4f", 1.0, 1.0, 1.0, 1.0)
        if mask:
            L.setf(d, 0x070, "s64", mask)          # the whole mask texture, no anim
            L.setf(d, 0x130, "s64", "")
            L.setf(d, 0x050, "H", 0)
            L.setf(d, 0x052, "BB", 0, 0)
            L.setf(d, 0x054, "HH", 0, 0)
        out.append(L.Element([el2.kinds[0], 2, el2.kinds[2], el2.kinds[3]], [bytes(c), bytes(d), env, el2.blocks[3]]))
    return out


def build_screens(cv, lpc, stage, taken, log=print):
    """lpc\\<stage>\\lockscreens.txt + one lockscreen list per screen; adds (set, instance) of the quads it draws to taken"""
    screens = find_screens(stage)
    doors = door_records(stage)
    sets = {}
    for name in sorted(set(MODE_SET.values())):
        d = cv.find(X.T_ESL, B.join(("effect", "sl_OM", name)))
        if d is not None:
            sets[name] = X.Lp1Set(B.join(("effect", "sl_OM", name)), d)
    lines = ["# LP1 lock panel screens of %s (work\\lp1-port\\lp1_doorlamps.py, Map223b). Generated; do not edit." % stage,
             "# screen <LP1 door record x y z> <door synchro bit> <screen centre x y z> <yaw radians> <list>"]
    rep = []
    for sc in screens:
        best = None
        plane = sum(sc["centre"][k] * sc["normal"][k] for k in range(3))
        for dr in doors:
            name = MODE_SET.get(dr["mode"])
            if name not in sets:
                continue
            ry = math.radians(dr["yaw"])
            for n, inst in enumerate(sets[name].instances):
                el = sets[name].elements[inst["elem"]]
                if inst["group"] != 1 or el.type != 2 or el.b[el.o + 0x14C] != 4:
                    continue
                off = X.rot_y(inst["pos"], ry)
                wp = [dr["pos"][k] + off[k] for k in range(3)]
                dist = math.dist(wp, sc["centre"])
                if dist < SCREEN_MATCH and (best is None or dist < best[0]):
                    best = (dist, dr, name, n, inst, el, wp)
        r = dict(centre=[round(v, 1) for v in sc["centre"]], normal=[round(v, 3) for v in sc["normal"]],
                 size=[round(v, 1) for v in sc["size"]], model=sc["model"], mesh=sc["mesh"])
        rep.append(r)
        if best is None:
            r["door"] = "none (no LP1 open-state quad lands here)"
            log("%s screen at %s: no LP1 open-state quad lands on it (left as it is)" % (stage, r["centre"]))
            continue
        dist, dr, name, n, inst, el, wp = best
        el2, why = cv.element(inst, el, world_pos=False)
        if not el2:
            r["door"] = "LP1 quad %s[%d] not converted: %s" % (name, n, why)
            continue
        nrm = sc["normal"]
        yaw = math.atan2(nrm[0], nrm[2])          # the quad faces z: turned to the screen's normal (spawn euler y)
        depth = sum(wp[k] * nrm[k] for k in range(3)) - plane    # LP1's quad: in front of (+) / behind (-) the display
        pos = [wp[k] + nrm[k] * (SCREEN_LIFT - depth) for k in range(3)]   # LP1's spot, moved onto the display + LIFT
        key = "lockscreen_%s_%d" % (name, n)
        cv.write(X.PREFIX + "unit" + B + key + ".efl", L.build(X.draw_order(screen_elements(cv, el2, el))))
        taken.add((name, n))
        lines.append("screen %.1f %.1f %.1f %d %.2f %.2f %.2f %.5f lpc\\fx\\unit\\%s" % (
            dr["pos"][0], dr["pos"][1], dr["pos"][2], OPEN_BIT[name], pos[0], pos[1], pos[2], yaw, key))
        r.update(door="Om[%d] mode %d" % (dr["rec"], dr["mode"]), lp1_quad="%s[%d]" % (name, n), lp1_offset_cm=round(dist, 1),
                 list=key, colour="%08X" % el.f(0xA0, "I"),
                 lp1_depth_cm=round(depth, 2), placed=[round(v, 2) for v in pos])
        log("%s screen at %s (normal %s): door Om[%d] mode %d, LP1 quad %s[%d] lands %.1f cm from its centre, %.1f cm "
            "off its plane -> %s" % (stage, r["centre"], r["normal"], dr["rec"], dr["mode"], name, n, dist, depth, key))
    cv.write(stage + B + "lockscreens.txt", ("\n".join(lines) + "\n").encode("latin1"))
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=X.GAME_LPC, help="a game copy's nativePC\\lpc (default game\\LP2\\nativePC\\lpc)")
    a = ap.parse_args()
    build(a.out)


if __name__ == "__main__":
    main()
