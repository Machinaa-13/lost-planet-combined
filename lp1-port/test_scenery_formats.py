"""Room1 2026-12-23: lp1_scenery_formats.py run as install.py runs it (no --out), on a made-up game folder in temp (never
the real one): a wrong texture is fixed as a new file (a hard link to it keeps the old bytes), a second run and --check
write nothing. python lp1-port\\test_scenery_formats.py (no arguments, ~1 s)."""
import os
import struct
import sys
import tempfile

import lp1_mod
import lp1_scenery_formats as F
import safeargs


def tex(fmt, block):
    return b"TEX\0" + struct.pack("<IIIII", 0x87, 2 | 1 << 4 | 1 << 9 | 32 << 17, 32 | 1 << 13, fmt, 0x18) + block * 64


def main():
    bc1, bc3 = struct.pack("<HHI", 0x8410, 0x0000, 0x1B1B1B1B), bytes(8) + struct.pack("<HHI", 0x8410, 0x0000, 0x1B1B1B1B)
    bad = []

    def ok(name, cond):
        print("%-5s %s" % ("ok" if cond else "FAIL", name))
        bad.append(not cond)
    with tempfile.TemporaryDirectory() as t:
        d = os.path.join(t, "lpc", "scr", "stage9", "s999")
        os.makedirs(d)
        names = {"t_BM": tex(25, bc1), "t_NM": tex(25, bc1), "t_MM": tex(23, bc3), "good_LM": tex(19, bc1)}
        for n, b in names.items():
            open(os.path.join(d, n + ".tex"), "wb").write(b)
        p = "lpc\\scr\\stage9\\s999\\"
        open(os.path.join(d, "m.mod"), "wb").write(lp1_mod.make_plane_model(
            0, 0, 100, 100, 0, p + "t_BM", p + "t_NM", p + "t_MM", p + "good_LM", p + "none_CM", div=1))
        link = os.path.join(t, "link.tex")
        os.link(os.path.join(d, "t_BM.tex"), link)
        F.GAME_LPC = os.path.join(t, "lpc")

        def state():
            return {f: (os.stat(os.path.join(d, f)).st_mtime_ns, os.stat(os.path.join(d, f)).st_ino, open(os.path.join(d, f), "rb").read())
                    for f in sorted(os.listdir(d))}
        s0 = state()
        ok("--check finds the wrong textures (exit 1) and writes nothing", F.main(["--check"]) == 1 and state() == s0)
        ok("no --out: fixes the game's own files, exit 0", F.main([]) == 0)
        s1 = state()
        ok("formats 19 / 31 / 25 now, no other file touched",
           [F.fmt(s1[n + ".tex"][2]) for n in ("t_BM", "t_NM", "t_MM")] == [19, 31, 25]
           and s1["good_LM.tex"] == s0["good_LM.tex"] and s1["m.mod"] == s0["m.mod"] and len(s1) == len(s0))
        ok("a hard link keeps the old bytes", open(link, "rb").read() == names["t_BM"])
        ok("nothing wrong: a run without --out writes nothing, exit 0", F.main([]) == 0 and state() == s1)
        ok("--check: exit 0", F.main(["--check"]) == 0 and state() == s1)
    return 1 if any(bad) else 0


if __name__ == "__main__":
    safeargs.check(__doc__)
    sys.exit(main())
