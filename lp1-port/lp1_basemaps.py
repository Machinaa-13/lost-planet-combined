"""LP1's per-placement base maps: snow-covered wrecks and coloured barrels (SnowCover, 2026-11-28).

    python lp1_basemaps.py --out <game>\\nativePC\\lpc [--stage s104,s102] [--dry]

Writes (all new files under <out>):
  basemap\\basemaps.txt                     one line per placement whose LP1 look is a second base map:
                                           "<stage> <class> <x> <y> <z> <old texture> <new texture> [<old> <new> ...]"
  basemap\\model\\om\\<cls>\\<tex>.tex      the textures named as <new> (LP2's own copies of LP1's maps, copied out of the
                                           LP2 archive that ships them: autoArc\\uOm86xx.arc, uOmfef2.arc)
src\\lp1\\lp1_basemaps.cpp reads the table on LP1 stages and points each matching unit's material slot that holds
<old> at <new>. --out is required (nothing is written without it); --dry prints the table only.

What LP1 does (LostPlanetDX10, notes\\engine\\rendering.md "LP1 per-placement base maps"): some object classes override
the base-map sampler in their per-material draw callback (vfunc_19) with a texture picked by the ObjSet record:
  uOm8613 (saloon wreck) / uOm8602 (SUV)   uOm86XX::vfunc_19 0x0089BA40: userData[1] 1 = the clean map, anything else
                                           = the snow-covered one (unit +0x18D0 / +0x18D4, resource slots 0x11 / 0x12).
                                           uOm8613: snowy BM-00, clean BM-02 (the model's own); uOm8602: snowy BM-02,
                                           clean BM-00 (the model's own). s104: the garage cars are 1, the street 0.
  uOm860e (oil drum)                       uOm860e::vfunc_19 0x008B4380: userData[1] 1..5 = om860e_BM-01..05 (0 = the
                                           model's BM-00).
LP2 has the same classes and loads the extra maps (uOm8602 +0x2160 / +0x2164) but never draws them, so every wreck is
clean and every drum blue-grey.
  uOm7003 (target mark)                    uOm7003::vfunc_19 0x008C3F50: the letter of the mission's word (rule_mark).
                                           LP2 draws dummy_BM (a white disc) for all of them.
Not here (open): uOm862e (om8633_BM-00 when userData[3] != 0; none in Missions 0-1).
"""
import argparse, glob, hashlib, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_osf, qa_inventory

B = chr(92)
LP2_NATIVE = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")   # read only: the player's LP2 data
OUT_DIR = "basemap"
LP2_TEX = mtlib.type_id("rTexture")


def m(cls, name):
    return "model" + B + "om" + B + cls + B + name


# class -> rule(stage, userData) -> [(old texture, new texture), ...] or None; plus the LP2 archives that hold the new
# textures
def rule_car(snowy, clean_own):
    """LP1 uOm86XX::vfunc_19: userData[1] == 1 -> clean (index 1), else (0 or >= 2) -> index 0 = snowy."""
    def f(stage, ud):
        return None if ud[1] == 1 else [(clean_own, snowy)]
    return f


def rule_drum(stage, ud):
    return [(m("om860e", "om860e_BM-00"), m("om860e", "om860e_BM-%02d" % ud[1]))] if 1 <= ud[1] <= 5 else None


_words = None


def rule_mark(stage, ud):
    """LP1 uOm7003::vfunc_19 0x008C3F50: letter = the mission's word (LP1 table 0x00B581F0, lp1_marks.words()) at
    userData[1] - 1; base map om7003_BM-<letter - 'A'> and normal map om7003_NM-<same> instead of dummy_BM / dummy_NM
    (LP1 binds both: samplers 0x00D47C20 / 0x00D47EF8). (When LP1's stage word >> 30 == 2 it uses userData[1] itself;
    not in the campaign.)"""
    global _words
    import env_mod, lp1_marks
    if _words is None:
        _words = lp1_marks.words()
    w = _words[env_mod.stage_mission(stage)]
    if not 1 <= ud[1] <= len(w):
        return None
    n = ord(w[ud[1] - 1]) - ord("A")
    return [(m("om7003", "dummy_BM"), m("om7003", "om7003_BM-%02d" % n)),
            (m("om7003", "dummy_NM"), m("om7003", "om7003_NM-%02d" % n))]


RULES = {
    "uOm8613": (rule_car(m("om8613", "om8613_BM-00"), m("om8613", "om8613_BM-02")), ["autoArc" + B + "uOm8613.arc"]),
    "uOm8602": (rule_car(m("om8602", "om8602_BM-02"), m("om8602", "om8602_BM-00")), ["autoArc" + B + "uOm8602.arc"]),
    "uOm860e": (rule_drum, ["autoArc" + B + "uOmfef2.arc", "autoArc" + B + "uOm860e.arc"]),
    "uOm7003": (rule_mark, ["autoArc" + B + "uOm7003.arc"]),
}


def lp2_texture(name, arcs):
    for a in arcs:
        p = os.path.join(LP2_NATIVE, "arcLp2Xml", a)
        if not os.path.exists(p):
            continue
        for e in mtlib.Arc(p).entries:
            if e.type == LP2_TEX and e.name.lower() == name.lower():
                return e.data
    return None


def stages_all():
    return sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(lp1_osf.SRC1, "s[0-9]*.arc")))


def records(stage):
    """LP1 ObjSet Om records of the stage's mission pack (boss packs repeat it; deduplicated by content)."""
    out, seen = [], set()
    for p in qa_inventory.pack_names(stage):
        for e in mtlib.Arc(os.path.join(lp1_osf.SRC1, p + ".arc")).entries:
            if e.type == mtlib.lp1_type_id("rObjSet"):
                h = hashlib.md5(e.data).hexdigest()
                if h in seen:
                    continue
                seen.add(h)
                out += lp1_osf.read_lp1_osf(e.data)["Om"]
    return out


def build(stages):
    lines, need = [], {}
    for st in stages:
        try:
            recs = records(st)
        except Exception as ex:   # a stage without a pack / ObjSet
            print("%s: skipped (%s)" % (st, ex))
            continue
        n = 0
        for r in recs:
            cls = lp1_osf.name_of(r["cls"])
            if cls not in RULES or lp1_osf.is_template(r):
                continue
            rule, arcs = RULES[cls]
            hit = rule(st, r["userData"])
            if not hit:
                continue
            pairs = []
            for old, new in hit:
                need[new] = arcs
                pairs.append("%s lpc%s%s%s%s" % (old, B, OUT_DIR, B, new))
            x, y, z = r["pos"]
            lines.append("%s %s %.1f %.1f %.1f %s" % (st, cls, x, y, z, " ".join(pairs)))
            n += 1
        if n:
            print("%s: %d placements" % (st, n))
    return lines, need


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", help="the nativePC\\lpc folder to write into (required unless --dry)")
    ap.add_argument("--stage", help="comma list (default: every LP1 stage)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    if not a.out and not a.dry:
        ap.error("--out is required")
    stages = a.stage.split(",") if a.stage else stages_all()
    lines, need = build(stages)
    if a.dry:
        print("\n".join(lines))
        return
    root = os.path.join(a.out, OUT_DIR)
    os.makedirs(root, exist_ok=True)
    for new, arcs in sorted(need.items()):
        d = lp2_texture(new, arcs)
        if d is None:
            sys.exit("%s not found in LP2's %s" % (new, ", ".join(arcs)))
        p = os.path.join(root, new + ".tex")
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p + ".tmp", "wb") as f:
            f.write(d)
        os.replace(p + ".tmp", p)
    with open(os.path.join(root, "basemaps.txt.tmp"), "w", newline="\r\n") as f:
        f.write("# lp1_basemaps.py: <stage> <class> <x> <y> <z> <old texture> <new texture>\n")
        f.write("\n".join(lines) + "\n")
    os.replace(os.path.join(root, "basemaps.txt.tmp"), os.path.join(root, "basemaps.txt"))
    print("wrote %d placements, %d textures into %s" % (len(lines), len(need), root))


if __name__ == "__main__":
    main()
