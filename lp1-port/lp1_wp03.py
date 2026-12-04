r"""LP1's Energy Gun (uWp03) for LP2's own uWp03 on LP1 stages: textures, effects, sounds (Wp03, 2026-12-02).

    python work\lp1-port\lp1_wp03.py [--out <game copy>\nativePC\lpc] [--dry]

Reads LP1's files only (source-files\LP1\m10_s100.arc + core.arc; read-only) and writes NEW generated files (never
in git, never over a Capcom file) under <out>:
  wp03\<texture>.tex            LP1's wp03 textures (256 x 256 BM-00 / NM-00, the rest as LP1 has them) as LP2 TEX
  wp03\redirect_wp03.txt        rTexture redirects model\wp\wp03\<name> -> lpc\wp03\<name> (src\lp1\lp1_wp03.cpp
                                appends the table to every LP1 table set through lp1_redirect.cpp)
  fx\wp03\<set>_g<group>.efl    LP1's effect sets of the gun and its shell as LP2 effect lists, wp03_fx.txt (res lines)
  voice\sound\WP_0300P.*        LP1's banks WP\WP_0300 (the gun) and SH\SH_0403 (the shell) as positional LP2 banks
  voice\sound\SH_0403P.*        (lp1_se3d.py's / lp1_hivesound.py's builder)
  wp03\water.txt                LP1's OceanWater plane per stage (the shell's water-hit SE; env_mod.lp1_ocean)
The DLL side is work\dll\src\lp1\lp1_wp03.cpp.

What LP1 does (own reads of LostPlanetDX10; notes\engine\weapons.md "LP1's Energy Gun (Wp03)"):
- Model: LP2's autoArc\uWp03.arc already has Capcom's conversion of LP1's wp03 (6 bones, 15 meshes, 6 materials, 4255
  vertices vs LP1's 4278) but with every texture at half LP1's size (BM-00 / NM-00 128 px vs LP1's 256). LP2's model
  stays; its textures come from LP1.
- Effects by id (0x00679640: kind = id >> 24): 0x2000040 / 0x2000041 = sl_WP\wp0300 groups 0 / 1 (charge start / full,
  0x0067BE40: group = id - 0x2000040, +50 for a holder that isn't you offline), 0x2000042 = wp0301 group 0 (shot,
  level 1), 0x2000043 = wp0302 group 0 (shot, level 2), all on the muzzle joint (weapon +0x1924 = 1). The shell
  (uShellEffect04, 0x0090B9F0): 0xB00001A = sl_SH\sh0400 (level 1), 0xB00001B = sh0401 (level 2) on the shell; hits
  (vfunc_42 / 43): 0x300001B / 0x40000E1 = sh0402 (level 1), 0x300001C / 0x40000E2 = sh0403 (level 2), group 0.
  wp0340 (0x500019A, uWp03::vfunc_381) is shown only online (the weapon update 0x00848530's online branch): not made.
- Sounds (class SE slot 0): gun WP_0300: 10 charge (loops; stopped by vfunc_353 0x0084ECF0), 11 + 12 charged (12
  loops), 0 shot level 1, 1 shot level 2; shell SH_0403: 0 hit level 1, 1 hit level 2.
"""
import argparse
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
ARC = "m10_s100"                     # LP1's Mission 1 pack (s104 / s111): the gun's model, textures and effect sets
STOP = os.path.join(mtlib.WORK, "STOP")
TEX_PREFIX = B.join(("model", "wp", "wp03")) + B

# (LP1 set, group or -1 = every instance, our name, what it is)
SETS = [
    ("effect\\sl_WP\\wp0300", 0, "charge", "0x2000040 charge start (vfunc_338)"),
    ("effect\\sl_WP\\wp0300", 1, "charged", "0x2000041 charge full (vfunc_339)"),
    ("effect\\sl_WP\\wp0301", 0, "shot1", "0x2000042 shot level 1 (vfunc_347)"),
    ("effect\\sl_WP\\wp0302", 0, "shot2", "0x2000043 shot level 2 (vfunc_347)"),
    ("effect\\sl_SH\\sh0400", -1, "tama1", "0xB00001A shell level 1"),
    ("effect\\sl_SH\\sh0401", -1, "tama2", "0xB00001B shell level 2"),
    ("effect\\sl_SH\\sh0402", 0, "hit1", "0x300001B / 0x40000E1 hit level 1"),
    ("effect\\sl_SH\\sh0403", 0, "hit2", "0x300001C / 0x40000E2 hit level 2"),
]
BANKS = [("core", "WP\\WP_0300\\WP_0300", "WP_0300P"), ("core", "SH\\SH_0403\\SH_0403", "SH_0403P")]


def textures(out, dry, log):
    import lp1_tex
    arc = mtlib.Arc(os.path.join(SRC1, ARC + ".arc"))
    t_tex = mtlib.lp1_type_id("rTexture")
    lines = ["# LP1 wp03 textures for LP2's uWp03 model (work\\lp1-port\\lp1_wp03.py, Wp03 2026-12-02). Generated from LP1's files."]
    files = {}
    for e in arc.entries:
        n = e.name
        if e.type != t_tex or not n.lower().startswith(TEX_PREFIX.lower()):
            continue
        base = n[len(TEX_PREFIX):]
        tex, info = lp1_tex.convert(e.data, base)
        rel = B.join(("wp03", base))
        files[rel + ".tex"] = tex
        lines.append("rTexture\t%s\tlpc\\%s" % (n, rel))
        log("texture %s: %s" % (base, info))
    if not files:
        raise SystemExit("no LP1 wp03 textures in %s.arc" % ARC)
    if dry:
        return len(files)
    for rel, data in files.items():
        write(out, rel, data)
    write(out, B.join(("wp03", "redirect_wp03.txt")), ("\r\n".join(lines) + "\r\n").encode())
    return len(files)


def effects(out, dry, log):
    import lp1_effects as X
    import lp2_efl as L2
    cv = X.Converter(ARC, out, log)
    cv.unit_sets = True        # no blanket near fade: these play at the player's hands
    cv.element_joints = True   # element common +0x3C = the instance's joint (0: the unit the DLL parents it to)
    cv.demo_sets = True        # LP1's speed curves / pass order (and, with Cine9's lp1_effects, its build-mode-2
                               # trails = the lightning arcs): the 1:1 options the cut-scene sets use
    rep = {}
    files = {}
    for path, group, name, what in SETS:
        d = cv.find(X.T_ESL, path)
        if d is None:
            raise SystemExit("%s not in %s.arc / core.arc" % (path, ARC))
        s = X.Lp1Set(path, d)
        els, skipped = [], {}
        for inst in s.instances:
            if not (inst["group"] < 0 or group < 0 or inst["group"] == group):
                continue
            inst = dict(inst)
            inst["joint"] = inst["joint"] if inst["joint"] >= 0 else 0
            lel = s.elements[inst["elem"]]
            if lel.type == 1 and lel.b[lel.o + 0xB1] == 0 and lel.f(0x78, "I") & 1:
                # wp0302's ribbon (render flag 1, one point, 7 segments, lp8000's lightning cells): as LP2's trail it
                # stretched the whole lp8000 atlas (fire balls, bolts, the red / blue streaks) along the ribbon: a
                # rainbow band arching over the player (LP2b 2026-12-02). Drawn the GreenEye2 way instead: a sprite
                # of its own cell sequence, head width as the size (the lightning flash at the muzzle, as LP1b's frame).
                import copy
                bb = bytearray(lel.b)
                bb[lel.o + 0xB1] = 2
                lel = copy.copy(lel)
                lel.b = bytes(bb)
                old = getattr(cv, "trail_mode2_sprites", False)
                cv.trail_mode2_sprites = True
                try:
                    el2, why = cv.element(inst, lel, world_pos=False)
                finally:
                    cv.trail_mode2_sprites = old
                rep.setdefault("ribbon_as_sprite", []).append(name)
            else:
                el2, why = cv.element(inst, lel, world_pos=False)
            if el2 is None:
                skipped[why] = skipped.get(why, 0) + 1
                continue
            blk = bytearray(el2.blocks[0])
            L2.setf(blk, 0, "I", 0xFFFFFFFF)
            L2.setf(blk, 0x03C, "i", inst["joint"] & 0xFF)
            el2.blocks[0] = bytes(blk)
            els += X.split_big(el2)
        rel = B.join(("fx", "wp03", name + ".efl"))
        if els:
            files[rel] = L2.build(X.draw_order(els))
        rep[name] = dict(source=path, group=group, what=what, elements=len(els), skipped=skipped)
        log("%s (%s group %s): %d elements, skipped %s" % (name, path, group, len(els), skipped))
    lines = ["# LP1 energy gun effects (work\\lp1-port\\lp1_wp03.py, Wp03 2026-12-02). Generated from LP1's files.",
             "# set <name> <efl> (the DLL spawns them at LP1's moments; see lp1_wp03.cpp)"]
    for _, _, name, _ in SETS:
        rel = B.join(("fx", "wp03", name + ".efl"))
        lines.append("set %s %s" % (name, ("lpc" + B + rel[:-4]) if rel in files else "-"))
    lines += ["res %s %s" % r for r in cv.resources]
    if dry:
        print("\n".join(lines))
        return rep
    for rel, data in files.items():
        cv.write(B.join(("lpc", rel)), data)
    cv.write(B.join(("lpc", "fx", "wp03", "wp03_fx.txt")), ("\r\n".join(lines) + "\r\n").encode())
    cv.write(B.join(("lpc", "fx", "wp03", "wp03_fx.json")), json.dumps(rep, indent=1).encode())
    return rep


def sounds(out, dry, log):
    import lp1_se3d as S3
    import lp1_hivesound as HS
    vout = os.path.join(out, "voice", "sound")
    arcs, man = {}, {}
    for arcname, path, name in BANKS:
        if arcname not in arcs:
            arcs[arcname] = mtlib.Arc(os.path.join(SRC1, arcname + ".arc"))
        spc, srq = S3.find(arcs[arcname], path)
        if spc is None or srq is None:
            raise SystemExit("%s not in %s.arc" % (path, arcname))
        if dry:
            log("bank %s: %s (%d / %d bytes)" % (name, path, len(spc), len(srq)))
            continue
        old = HS.lp1_bank
        HS.lp1_bank = lambda _arc, _name, s=spc, q=srq: (s, q)
        try:
            m = {}
            p = HS.build_bank("voice", arcs[arcname], name, vout, m, zone_loops=False)   # LP1's own loop points only
        finally:
            HS.lp1_bank = old
        man[name] = dict(m.get("se_banks", {}).get(name, {}), lp1=path, arc=arcname, package=p)
        log("bank %s: %s -> %s" % (name, path, p))
    if not dry:
        write(out, B.join(("voice", "sound", "manifest_wp03.json")), json.dumps(man, indent=1).encode())
    return man


def water(out, dry, log):
    """LP1's water for the shell's EF_WATER 0x1C (uShellEffect04 vfunc_42 / 43 -> pointInWater 0x00657E20 -> the
    stage's OceanWater): per stage the OceanWater rectangle and height (env_mod.lp1_ocean, Lumen's reader) ->
    wp03\\water.txt "water <stage> x0 z0 x1 z1 y"."""
    import env_mod, qa_inventory
    lines = ["# LP1 OceanWater planes per stage (work\\lp1-port\\lp1_wp03.py, Wp03 2026-12-02): water <stage> x0 z0 x1 z1 y"]
    for st, _ in qa_inventory.stage_list():
        o = env_mod.lp1_ocean(st)
        if o:
            lines.append("water %s %.0f %.0f %.0f %.0f %.1f" % (st, o["x0"], o["z0"], o["x1"], o["z1"], o["y"]))
    log("water planes: %d stages" % (len(lines) - 1))
    if not dry:
        write(out, B.join(("wp03", "water.txt")), ("\r\n".join(lines) + "\r\n").encode())
    return lines


def write(out, rel, data):
    path = os.path.join(out, *rel.split(B))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:   # a new file (never written through a hard link into game\LP2)
        f.write(data)
    os.replace(path + ".tmp", path)


def main():
    ap = argparse.ArgumentParser(description="LP1 energy gun textures / effects / sounds for LP2's uWp03")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    for step in (textures, effects, sounds, water):
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", step.__name__)
            return
        step(a.out, a.dry, print)
    print("done: %s" % a.out)


if __name__ == "__main__":
    main()
