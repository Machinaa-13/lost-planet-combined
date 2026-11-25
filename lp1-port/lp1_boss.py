r"""s111 boss arena looks as LP1 (Hive2, 2026-11-24): LP1's skin for the falling rocks of uAk40's rock rain and their
fragments, and (switched off by default) LP1's skin for the boss / its ice carcass. Python 3 stdlib only.

    python lp1_boss.py [--out <game copy>\nativePC] [--dry]          (default: game\LP2\nativePC)

What LP1 shows (game\LP1r, work\scratch\hive2\lp1b\rocks.jpg): LP1's uAk40 runs the same rock rain as LP2's uAk15
(LP1 uAk15 slot 466 0x007A3370 = LP2 uAk15::vfunc_485 0x00A74450: uOm862e, 50 m up, around (-280, -33600), every 30
frames while it crawls on the ceiling), but LP1's rocks are tan boulders; ours were LP2's grey rock.
LP2's lp1_units.arc carries LP2's own om862e / om4023 / ak15 models: the SAME meshes as LP1's (28 / 68 / 30 meshes,
same vertex counts, same texture names), with LP2's lower-resolution copies of the same textures (same average colour).
The colour difference is the skin: LP1's uOm862e draw (slot 19, 0x008DD320) swaps in its resource slot 6,
model\om\om862e\om8633_BM-00 (a tan rock skin), when userData[3] != 0, and the rain's spawn record (LP1 0x007A3370)
sets userData[3] = 1. LP2's uOm862e loads that texture too (vfunc_41 0x00D560C0, +0x2088) but never draws with it.
s111 has no placed uOm862e (all its rocks are the rain); s104's 11 placed rocks have userData[3] 0 (grey, as ours).
  lpc\boss\redirect_s111.txt        s111 only (lp1_redirect.cpp loads lpc\boss\redirect_<stage>.txt after the stage's
                                    tables): om862e-00_BM -> LP1's om8633_BM-00, NM / MM / om8633_BM -> LP1's
                                    ([LP1Test] BossLp1Rocks=1, default on)
  lpc\boss\redirect_lp1_skin.txt    Model\Ak\ak15\ak15_BM/NM/MM/TM-00 (uAk40 itself and its ice carcass uOm4023)
                                    -> LP1's ([LP1Test] BossLp1Skin, default 0: Akfix owns the boss's sac colour)
Textures through lp1_ak10_model.convert_texture (LP1 TEX -> LP2, colour-format BM, flat NM when LP1's isn't a DXT5
normal map). New files only (lpc\boss\), written through temp file + rename; never Capcom's.
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_ak10_model as A  # noqa: E402

B = chr(92)
T = chr(9)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
STOP = os.path.join(mtlib.WORK, "STOP")
ARC1 = "m10_s110"       # LP1 Mission 1 pack with uAk40 (ak15, om862e, om4023)
T_TEX1 = mtlib.lp1_type_id("rTexture")


def P(*parts):
    return B.join(parts)


ROCK = P("model", "om", "om862e")
AK15 = P("model", "ak", "ak15")
# table -> (what, switch, [(texture path the LP2 model names, LP1 texture to use or None = the same path)])
GROUPS = {
    "redirect_s111.txt": ("s111: uAk40's rock rain (uOm862e userData[3] 1 -> LP1's om8633 skin) and its fragments",
                          "BossLp1Rocks=1",
                          [(P(ROCK, "om862e-00_BM"), P(ROCK, "om8633_BM-00")), (P(ROCK, "om862e-00_NM"), None),
                           (P(ROCK, "om862e-00_MM"), None), (P(ROCK, "om8633_BM-00"), None)]),
    "redirect_lp1_skin.txt": ("uAk40 (model ak15) and its ice carcass uOm4023: LP1's skin", "BossLp1Skin=1 (default 0)",
                              [(P(AK15, "ak15_BM-00"), None), (P(AK15, "ak15_NM-00"), None),
                               (P(AK15, "ak15_MM-00"), None), (P(AK15, "ak15_TM-00"), None)]),
}
LP2_CASE = {P("model", "ak", "ak15") + B: P("Model", "Ak", "ak15") + B}   # LP2's ak15 model names its textures so


def lp1_tex(arc, path):
    for e in mtlib.Arc(os.path.join(SRC1, arc + ".arc")).entries:
        if e.type == T_TEX1 and e.name.lower() == path.lower():
            return e.data
    return None


def write(path, data, dry):
    if dry:
        return False
    if os.path.exists(path) and open(path, "rb").read() == data:
        return False
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    return True


def build(native, dry=False):
    out = os.path.join(native, "lpc", "boss")
    rep = dict(tables={}, textures={})
    for table, (what, switch, paths) in GROUPS.items():
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", table)
            break
        lines = ["# %s (Hive2, work\\lp1-port\\lp1_boss.py). Loaded by src\\lp1_redirect.cpp /" % what,
                 "# src\\lp1\\lp1_boss.cpp ([LP1Test] %s): LP1 stages only. Generated from the player's own LP1 files:" % switch,
                 "# never commit."]
        for p, use in paths:
            src_path = use or p
            src = lp1_tex(ARC1, src_path)
            if src is None:
                rep["textures"][p] = "missing in %s.arc" % ARC1
                continue
            base = src_path.split(B)[-1]
            data, note = A.convert_texture(src, base)
            ours = P("lpc", "boss", base)
            changed = write(os.path.join(native, ours + ".tex"), data, dry)
            lp2 = p
            for k, v in LP2_CASE.items():
                if lp2.lower().startswith(k.lower()):
                    lp2 = v + lp2[len(k):]
            lines.append(T.join(("rTexture", lp2, ours)))
            if lp2 != p:
                lines.append(T.join(("rTexture", p, ours)))
            rep["textures"][p] = dict(lp1=src_path, ours=ours, bytes=len(data), notes=note, changed=changed)
        write(os.path.join(out, table), (chr(10).join(lines) + chr(10)).encode(), dry)
        rep["tables"][table] = len(lines) - 3
    write(os.path.join(out, "boss.json"), json.dumps(rep, indent=1).encode(), dry)
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC"),
                    help="a game copy's nativePC (default game\\LP2\\nativePC)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    print(json.dumps(build(a.out, a.dry), indent=1))


if __name__ == "__main__":
    main()
