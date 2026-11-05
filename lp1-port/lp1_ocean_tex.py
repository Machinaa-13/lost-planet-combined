"""Lumen2 2026-11-04: a base map for LP1's OceanWater plane drawn on LP2's unlit template (no lighting, no
reflection there): LP1's wave normal map (e.g. s104 scr\\stage1\\s104\\waves2, 256 px BGRA8) shaded into colour so the
sea keeps LP1's look from its fresnel reflection: mostly LP1's reflection colour x its HDR multiplier (bright, the
frozen-lake white-blue of real LP1 s104), with the waves' slope darkening toward the water's deep colour.
ocean_base_tex(lp1_tex_bytes, deep, reflection, bright, contrast) -> LP2 TEX (BC1, format 19, mips to 32 px)."""
import struct
import lp1_tex, stage_mod


def ocean_base_tex(waves, deep, reflection, bright=1.0, contrast=0.6, light=(0.55, 0.75, 0.37)):
    out, info = lp1_tex.convert(waves, "ocean_waves")
    if info["lp2_format"] != lp1_tex.FMT_BGRA8:
        raise ValueError("expected an uncompressed normal map, got format %d" % info["lp2_format"])
    d = bytearray(out)
    n = (struct.unpack_from("<I", d, 8)[0] >> 4) & 31
    table = struct.unpack_from("<%dI" % n, d, 0x14)
    w = (struct.unpack_from("<I", d, 8)[0] >> 17) & 0x1FFF
    L = light
    ln = sum(c * c for c in L) ** 0.5
    L = [c / ln for c in L]
    for m in range(n):
        mw = max(1, w >> m)
        o = table[m]
        for k in range(mw * mw):
            p = o + 4 * k
            b, g, r = d[p], d[p + 1], d[p + 2]
            nx, ny, nz = (r / 127.5 - 1.0), (g / 127.5 - 1.0), (b / 127.5 - 1.0)
            ndl = max(0.0, nx * L[0] + nz * L[1] + ny * L[2])      # tangent space: z = up (B channel ~248)
            t = max(0.0, min(1.0, 1.0 - contrast * (1.0 - ndl)))
            col = [max(0.0, min(1.0, (deep[c] + (reflection[c] * bright - deep[c]) * t))) for c in range(3)]
            d[p], d[p + 1], d[p + 2], d[p + 3] = (int(col[2] * 255), int(col[1] * 255), int(col[0] * 255), 255)
    return stage_mod.bgra_to_bc1(bytes(d))
