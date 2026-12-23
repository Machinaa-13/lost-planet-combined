"""Texture code test on the player's own LP2 / LP1 textures (no Blender needed).

  python test_tex.py <.arc with textures> [...] [--png-out DIR]

  1 parse -> write_lp2 gives the same bytes (LP2 v0x87)
  2 numpy decode == pure-Python decode (BC1 / BC3)
  3 decode -> encode (our BC encoder) -> decode: PSNR against the decoded original (quality of edited textures)
  4 PNG write -> read gives the same pixels
"""
import os, sys, math, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "io_lostplanet", "formats"))
import arc, tex


def psnr(a, b):
    n = len(a)
    se = sum((x - y) ** 2 for x, y in zip(a[::7], b[::7]))
    mse = se / max(1, len(a[::7]))
    return 99.0 if mse == 0 else 10 * math.log10(255 * 255 / mse)


def main():
    args = sys.argv[1:]
    out = args[args.index("--png-out") + 1] if "--png-out" in args else None
    paths = [a for i, a in enumerate(args) if not a.startswith("--") and (i == 0 or args[i - 1] != "--png-out")]
    ok = bad = 0
    worst = 99
    for p in paths:
        a = arc.Arc(p)
        for e in a.entries:
            if e.type not in (arc.T_TEX2, arc.T_TEX1):
                continue
            d = e.data
            try:
                t = tex.parse(d)
            except ValueError as ex:
                print("skip", e.name, ex)
                continue
            if t.game == 2:
                if tex.write_lp2(t) != d:
                    print("FAIL write_lp2", e.name)
                    bad += 1
                    continue
            if t.format not in tex.BC1_FORMATS | tex.BC3_FORMATS:
                ok += 1
                continue
            w, h, px = tex.to_rgba(t, normal_to_rgb=False)
            if max(w, h) <= 256:
                np_ = tex.np
                tex.np = None
                px2 = tex.decode_level(t.format, w, h, t.levels[0][0])
                tex.np = np_
                if px2 != px:
                    print("FAIL numpy != python decode", e.name)
                    bad += 1
                    continue
            t2 = tex.from_rgba(w, h, px, t.format, like=t, normal_from_rgb=False)
            _, _, px3 = tex.to_rgba(t2, normal_to_rgb=False)
            q = psnr(px, px3)
            worst = min(worst, q)
            print("%-50s %3dx%-4d fmt %2d mips %d/%d  re-encode PSNR %.1f dB" % (e.name[-50:], w, h, t.format,
                                                                             t.mips, t2.mips, q))
            if out:
                os.makedirs(out, exist_ok=True)
                fn = os.path.join(out, e.name.replace("\\", "_") + ".png")
                W, H, rgb = tex.to_rgba(t)
                tex.write_png(fn, W, H, rgb)
                w2, h2, back = tex.read_png(fn)
                if (w2, h2, back) != (W, H, rgb):
                    print("FAIL png round trip", e.name)
                    bad += 1
                    continue
            ok += 1
    print("textures ok %d, failed %d, worst re-encode PSNR %.1f dB" % (ok, bad, worst))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main())
