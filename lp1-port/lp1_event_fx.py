"""LP1 real-time event op 0x18 ("effect n") table -> lpc\\lp1_event_fx.json for the DLL (Stage2, 2026-11-07).

python lp1_event_fx.py [--out <game>\\nativePC\\lpc] [--dry]

Reads LP1's program (source-files\\LP1\\LostPlanetDX10.exe, read-only); writes ONE new generated file (not in git).
The DLL (work\\dll\\src\\lp1\\lp1_stage2.cpp, Lp1EventEffect) reads it.

LP1 uRealEventCtrl::opEffect 0x006A8F30 (op 0x18, one dword n):
  entry = 0x00CBA100 + n * 0x30: f32[3] from (+0), f32[3] to (+0x10), u32 type (+0x20)
  hit = sCollision ray from -> to (FUN_00661930: returns the material, writes the hit point; no hit = 0xFFFFFFFF)
  FUN_0067ECE0(id, material, hit point, direction, 0, 0, 0, 0, 0x12): the shot-hit effect; id by type from a local
    table: type 0 -> 0x040000CD (hit, material bit 0x100 clear) / 0x040000CF (bit set), type 3 -> 0x040000E0 /
    0x040000DF; every other type -> 0x040000CD / 0x040000CF
  playSeByNameAt("WP_COMMON\\WP_COMMON_00\\WP_COMMON_00", request, ctrl, hit point, 0, 1): request 26 for type 3,
    0 for the others
Mission 2 uses it in kind 1 events 1..4 (s124 h7..h10: bursts of fire around the player), 6 (s105 h8: a line of fire
from (61, -16025, -7922) walking towards (-6546, -15840, -10029)), 10 (s105 h9) and 7 / 9 (no Mission 2 zone).
"""
import argparse, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
TABLE, STRIDE, COUNT = 0x00CBA100, 0x30, 0x4D     # 77 entries: the highest index any event script uses is 0x4C
SE_BANK = "WP_COMMON_00"
SE_REQ = {3: 26}                                  # others 0
EFFECT_ID = {0: (0x040000CD, 0x040000CF), 3: (0x040000E0, 0x040000DF)}


def table(pe):
    out = []
    for i in range(COUNT):
        b = pe.raw(TABLE + STRIDE * i, STRIDE)
        a = struct.unpack_from("<3f", b, 0)
        z = struct.unpack_from("<3f", b, 0x10)
        t = struct.unpack_from("<I", b, 0x20)[0]
        ids = EFFECT_ID.get(t, EFFECT_ID[0])
        out.append(dict(n=i, start=[round(v, 1) for v in a], end=[round(v, 1) for v in z], type=t,
                        se=dict(bank=SE_BANK, request=SE_REQ.get(t, 0)),
                        lp1_effect=["0x%08X" % ids[0], "0x%08X" % ids[1]]))
    return out


# ---------------------------------------------------------------- Flake4 2026-11-08: the hit effect itself
# LP1 FUN_0067ECE0(id, material, hit, dir, 0, 0, 0, 0, 0x12): ids 0x040000CD / CF (type 3: E0 / DF) are effect kind 4
# (path table 0x00C6A1B8, FUN_00679640): CD effect\sl_SH\sh0000, CF sh0001, E0 sh0700, DF sh0702; switch case 0x23 / 0x31
# -> groupNo 1 (51 when cd3000+0xCC24 bit 1, not in a solo campaign), materialNo = sPlanetEffect::materialVariant(
# material, 0) (0x0067B2E0). LP1 builds the effect from the instances whose groupNo / materialNo are -1 or equal
# (0x004D7EB0). The material is the Havok material of the hit triangle (FUN_00661760: hkpWorld ray, rHkMaterial dword per
# triangle; bit 0x100 of it picks CF / DF). The ray is static (table entry from -> to), so it is cast here, offline,
# against each stage's bullet collision (tama), and the converted effect is spawned there at run time.
HIT_ESL = {0x040000CD: "sh0000", 0x040000CF: "sh0001", 0x040000E0: "sh0700", 0x040000DF: "sh0702"}
HIT_GROUP = 1
BS = chr(92)


def material_variant(m):
    if m in (0, 1, 8): return 0
    if m in (2, 4, 5, 0xF, 0x11, 0x12, 0x1F): return 2
    if m in (3, 0xB, 0xC) or 0x14 <= m <= 0x19 or m in (0x1B, 0x1C, 0x1D, 0x1E, 0x20, 0x22, 0x23): return 3
    if m in (6, 7): return 8
    if m in (9, 0xFF): return 5
    if m == 10: return 0xC
    if m in (0x13, 0xFD): return 7
    if m in (0x1A, 0x21): return 6
    return {0x24: 10, 0x25: 0xB, 0x26: 9, 0x27: 4}.get(m, 1)


def stage_hits(stage, entries):
    """[(n, (x, y, z), havok material dword or None)] for the entries whose ray hits this stage's tama collision"""
    import lp1_geo
    a = mtlib.Arc(os.path.join(mtlib.ROOT, "source-files", "LP1", stage + ".arc"))
    tama = [e for e in a.entries if e.type == mtlib.lp1_type_id("rCollision") and "tama" in e.name.lower()]
    hkm = [e.data for e in a.entries if e.type == mtlib.lp1_type_id("rHkMaterial")]
    if not tama:
        return []
    c = lp1_geo.Lp1Collision(tama[0].data)
    mats = [struct.unpack_from("<I", hkm[0], 4 * i)[0] for i in range(len(hkm[0]) // 4)] if hkm else []
    # Havok triangle index of each tama face: as lp1_effects.snow_ground (faces without 0x80000100, re-synchronised on
    # deep-snow runs, material 1)
    hk, k, j = {}, 0, 0
    for fi, f in enumerate(c.faces):
        if f[3] == 0x80000100:
            continue
        while f[3] == 0x80000200 and j + k < len(mats) and mats[j + k] & 0xFF != 1 and k < 8:
            k += 1
        hk[fi] = mats[j + k] if j + k < len(mats) else None
        j += 1
    V = c.verts
    tris = [(fi, V[f[0]], V[f[1]], V[f[2]]) for fi, f in enumerate(c.faces) if c.parts[c.face_part[fi]]["part_id"] == -1]
    out = []
    # FastConv 2026-12-04: the box test below as one numpy test per entry (the same comparisons; the triangles that
    # pass are tested in the same order by the same code). LPC_PURE_PYTHON=1 = the loop over every triangle.
    box = None
    if tris and os.environ.get("LPC_PURE_PYTHON") != "1":
        try:
            import numpy as np
            P = np.array([t[1:] for t in tris], dtype=np.float64)
            if np.isfinite(P).all():
                box = (np, P.min(axis=1), P.max(axis=1))
        except ImportError:
            pass
    for e in entries:
        A, Bp = e["start"], e["end"]
        d = [Bp[i] - A[i] for i in range(3)]
        lo = [min(A[i], Bp[i]) for i in range(3)]; hi = [max(A[i], Bp[i]) for i in range(3)]
        best = None
        cand = tris
        if box is not None:
            np, mn, mx = box
            keep = ~((mx[:, 0] < lo[0]) | (mn[:, 0] > hi[0]) | (mx[:, 2] < lo[2]) | (mn[:, 2] > hi[2]) |
                     (mx[:, 1] < lo[1]) | (mn[:, 1] > hi[1]))
            cand = [tris[k] for k in np.nonzero(keep)[0].tolist()]
        for fi, p0, p1, p2 in cand:
            if max(p0[0], p1[0], p2[0]) < lo[0] or min(p0[0], p1[0], p2[0]) > hi[0] or \
               max(p0[2], p1[2], p2[2]) < lo[2] or min(p0[2], p1[2], p2[2]) > hi[2] or \
               max(p0[1], p1[1], p2[1]) < lo[1] or min(p0[1], p1[1], p2[1]) > hi[1]:
                continue
            e1 = [p1[i] - p0[i] for i in range(3)]; e2 = [p2[i] - p0[i] for i in range(3)]
            pv = [d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]]
            det = sum(e1[i] * pv[i] for i in range(3))
            if abs(det) < 1e-9:
                continue
            sv = [A[i] - p0[i] for i in range(3)]
            u = sum(sv[i] * pv[i] for i in range(3)) / det
            if u < 0 or u > 1:
                continue
            q = [sv[1] * e1[2] - sv[2] * e1[1], sv[2] * e1[0] - sv[0] * e1[2], sv[0] * e1[1] - sv[1] * e1[0]]
            v = sum(d[i] * q[i] for i in range(3)) / det
            if v < 0 or u + v > 1:
                continue
            t = sum(e2[i] * q[i] for i in range(3)) / det
            if 0 <= t <= 1 and (best is None or t < best[0]):
                best = (t, fi)
        if best:
            t, fi = best
            out.append((e["n"], [round(A[i] + d[i] * t, 1) for i in range(3)], hk.get(fi)))
    return out


def convert_hits(j, lpc, stages):
    """per stage: the hit point and the converted LP1 effect of every table entry whose ray hits there"""
    import lp1_effects as X, lp2_efl as L2
    cv = X.Converter("s104", lpc, print)
    cv.arcs = [mtlib.Arc(os.path.join(X.SRC1, "core.arc"))]
    cv.unit_sets = True
    made = {}
    for st in stages:
        for n, pos, mat in stage_hits(st, j["effects"]):
            e = j["effects"][n]
            ids = [int(x, 16) for x in e["lp1_effect"]]
            m = (mat if mat is not None else 0)
            eid = ids[1] if m & 0x100 else ids[0]
            var = material_variant(m & 0xFF)
            name = "ev_%s_v%d" % (HIT_ESL[eid], var)
            if name not in made:
                esl = BS.join(("effect", "sl_SH", HIT_ESL[eid]))
                d = cv.find(X.T_ESL, esl)
                if d is None:   # sh0700 / sh0702 live in the mission packs (m10_s100.arc, m20_s100.arc, ...), not core.arc
                    for pk in sorted(f for f in os.listdir(X.SRC1) if f.startswith("m") and f.endswith(".arc")):
                        cv.arcs.append(mtlib.Arc(os.path.join(X.SRC1, pk)))
                        d = cv.find(X.T_ESL, esl)
                        if d is not None:
                            break
                s = X.Lp1Set(esl, d)
                els, skipped = [], {}
                for inst in s.instances:
                    if not (inst["group"] < 0 or inst["group"] == HIT_GROUP) or not (inst["material"] < 0 or inst["material"] == var):
                        continue
                    el2, why = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
                    if el2 is None:
                        skipped[why] = skipped.get(why, 0) + 1; continue
                    blk = bytearray(el2.blocks[0]); L2.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                    els += X.split_big(el2)
                if els:
                    cv.write(BS.join(("lpc", "fx", "unit", name + ".efl")), L2.build(X.draw_order(els)))
                made[name] = (len(els), skipped)
                print("hit effect %s (%s, materialNo %d): %d elements, skipped %s" % (name, esl, var, len(els), skipped))
            e.setdefault("hits", {})[st] = dict(pos=pos, material=m, efl=BS.join(("lpc", "fx", "unit", name)) if made[name][0] else "")
    cv.write(BS.join(("lpc", "fx", "unit", "ev_fx.txt")), "".join("res %s %s\n" % r for r in cv.resources).encode())
    j["hit_effects"] = {k: dict(elements=v[0], skipped=v[1]) for k, v in made.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--no-hits", action="store_true", help="Flake4: skip the offline ray cast + hit effect conversion")
    ap.add_argument("--stages", default="", help="Flake4: stages to cast the rays in (default: every sNNN.arc)")
    a = ap.parse_args()
    pe = mtlib.PE(mtlib.LP1_EXE)
    j = {"generated_by": "work\\lp1-port\\lp1_event_fx.py (Stage2, 2026-11-07)",
         "source": "LostPlanetDX10.exe 0x00CBA100 (uRealEventCtrl::opEffect 0x006A8F30)",
         "note": "LP1 event op 0x18 'effect n': a ray from start to end, LP1's shot-hit effect at the hit and SE "
                 "WP_COMMON_00 there. Coordinates are LP1 world = ours.",
         "effects": table(pe)}
    print("%d effect entries; types %s" % (len(j["effects"]), sorted({e["type"] for e in j["effects"]})))
    if not a.no_hits:   # Flake4 2026-11-08
        convert_hits(j, a.out, a.stages.split(",") if a.stages else sorted(
            f[:-4] for f in os.listdir(os.path.join(mtlib.ROOT, "source-files", "LP1")) if len(f) == 8 and f[0] == "s" and f.endswith(".arc") and f[1:4].isdigit()))
    if a.dry:
        return
    p = os.path.join(a.out, "lp1_event_fx.json")
    os.makedirs(a.out, exist_ok=True)
    with open(p + ".tmp", "wb") as f:
        f.write(json.dumps(j, indent=0).encode("utf-8"))
    os.replace(p + ".tmp", p)
    print("wrote", p)


if __name__ == "__main__":
    main()
