r"""LP1's water drips of s111 as sound emitters (Sound4, 2026-11-26; parity s111-AU03 / s111-AU06).

LP1: the stage effect s11103 (effect\sl_SCR\sl_s111\s11103, 14 drop emitters, LP1 type-1 elements) has particle
collision; a drop hitting the ground raises effect event 1 at the hit point (uEffect collision 0x004EDC40 -> owner
vtable +0x8C), and uPlanetEffectField::vfunc_35 0x00901F90 plays EF\EF_SUITEKI request 0 there ("at a position",
playSeByNameAt) when the effect is s11103 (s501 / s870 do the same with EF_FIREBALL). Retour's 11-26 LP1 tour logs
EF_SUITEKI 0 ~once a second through the whole stage (the lp1door log keeps one positional request per bank + request
per second, so the real rate is higher).

Ours: LP2's effect system draws the converted s11103 (lp1_effects.py) but nothing turns a drop's landing into a
sound. This writes the 14 emitters (LP1's instance positions) to lpc\s111\sound\drips.txt; src\lp1\lp1_objsfx.cpp
drops from each one onto the ground under it (lpc\fx\s111\ground.bin) and plays lpc\voice\sound\EF_SUITEKIP
request 0 there (lp1_se3d.py builds the bank).

    python work\lp1-port\lp1_drips.py [--out <game copy>\nativePC\lpc]        (default: game\LP2\nativePC\lpc)

Writes (new file only) lpc\s111\sound\drips.txt. Stdlib + mtlib, under a second.
"""
import argparse, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_effects as E  # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
B = chr(92)
SETS = {"s111": ("s111", B.join(("effect", "sl_SCR", "sl_s111", "s11103")))}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    a = ap.parse_args()
    if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
        print("work\\STOP: not writing")
        return
    for stage, (arc, name) in SETS.items():
        s = None
        for e in mtlib.Arc(os.path.join(SRC1, arc + ".arc")).entries:
            if e.name.lower() == name.lower() and e.data[:4] == b"ESL\0":
                s = E.Lp1Set(e.name, e.data)
        if s is None:
            print("%s: %s not in %s.arc" % (stage, name, arc))
            continue
        lines = ["# LP1 drop emitters of %s (%s, %d instances): work\\lp1-port\\lp1_drips.py (Sound4). Generated." %
                 (stage, name, len(s.instances)),
                 "# drip <x> <y> <z> <element offset>   (cm; LP1 plays EF_SUITEKI 0 where a drop lands)"]
        for i in s.instances:
            x, y, z = i["pos"]
            lines.append("drip %.1f %.1f %.1f %d" % (x, y, z, i["elem"]))
        d = os.path.join(a.out, stage, "sound")
        os.makedirs(d, exist_ok=True)
        f = os.path.join(d, "drips.txt")
        with open(f + ".tmp", "w", newline="\n") as fh:
            fh.write("\n".join(lines) + "\n")
        os.replace(f + ".tmp", f)
        print("%s: %d drop emitters -> %s" % (stage, len(s.instances), f))


if __name__ == "__main__":
    main()
