"""SnowCover 2026-11-28: LP1's per-placement base maps on s104 (lp1_basemaps.cpp, data lp1_basemaps.py). LP1 binds a
second base map per ObjSet record: street wrecks (uOm8613 / uOm8602, userData[1] != 1) are snow-covered, the garage
cars (userData[1] = 1) stay clean, oil drums (uOm860e) take om860e_BM-01..05 by userData[1], target marks (uOm7003)
their letter. Checks: the table is loaded and matched, the street saloon at k3 (-1489, -17367, 9015) draws
om8613_BM-00 (snowy), the garage saloon at k0 (-9907, -18335, 1068) keeps om8613_BM-02 (clean), the garage drum at
(-11376, -18335, 474) draws om860e_BM-03 (rust), and the mark at (-7318, -17544, 10262) draws om7003_BM-19 ('T' of
EARTH) instead of dummy_BM. lp1_osf.py sinks that mark with the lowered drift (lp1_deepsnow.object_sink): its foot
~40 cm under its LP1 record (-17543.6), half the coin in the snow as in LP1; the k3 wreck settles onto LP1's
walk surface (+43 cm, as LP1's Havok) and goes down with the drift (-33 cm) (SnowCover2)."""
NAME = "s104 LP1 base maps (snowy wrecks, drums, marks)"
NEEDS = None
TAGS = ("lp1", "s104", "snowcover")
XFAIL = None

CASES = [   # class, position, the base map LP1 draws there
    ("uOm8613", (-1489.1, -17367.5, 9014.6), "om8613_BM-00"),
    ("uOm8602", (-3450.2, -17542.2, 10994.2), "om8602_BM-02"),
    ("uOm8613", (-9907.5, -18335.3, 1067.9), "om8613_BM-02"),
    ("uOm860e", (-11375.9, -18335.3, 473.8), "om860e_BM-03"),
    ("uOm7003", (-7318.2, -17543.6, 10261.6), "om7003_BM-19"),
]


def u32(s, a):
    # many reads in a row: the door pipe is now and then briefly busy ("no door at ..."); retry those
    for i in range(6):
        try:
            return int(s.read("@0x%X:u32" % a, 0)) & 0xFFFFFFFF
        except Exception:
            if i == 5:
                raise
            s.sleep(0.3)


def base_map(s, addr):
    """the rTexture path in the first textured material's base slot (cLP2Material +0x20, rTexture +4 = path)"""
    arr, n = u32(s, addr + 0x124), u32(s, addr + 0x128)
    for i in range(min(n, 16)):
        mat = u32(s, arr + 4 * i)
        t = u32(s, mat + 0x20) if mat else 0
        if t:
            b = b"".join(u32(s, t + 4 + k).to_bytes(4, "little") for k in range(0, 64, 4))
            return b.split(b"\0")[0].decode("latin1")
    return ""


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")
    s.sleep(3.0)
    s.check("placements matched on s104", float(s.read("lp1.basemapUnits", 0)) >= 20,
            units=s.read("lp1.basemapUnits", 0), swaps=s.read("lp1.basemapSwaps", 0))
    us = s.units("list", "--class", "uOm*", "--limit", "0", "--raw")
    for cls, pos, want in CASES:
        best = min((u for u in us if u["class"] == cls), default=None,
                   key=lambda u: sum((a - b) ** 2 for a, b in zip(u["pos"], pos)))
        if not best or sum((a - b) ** 2 for a, b in zip(best["pos"], pos)) > 100 ** 2:
            s.check("%s at %s present" % (cls, pos), False, nearest=best and best["pos"])
            continue
        if cls == "uOm7003":
            s.check("the mark sits in the lowered drift (y < record - 20 cm)", best["pos"][1] < pos[1] - 20, y=best["pos"][1])
        if cls == "uOm8613" and pos[1] > -18000:   # SnowCover2: settled as LP1 (+43), then down with the drift (-33)
            s.check("the street wreck settled as LP1 and sunk with the drift", abs(best["pos"][1] - -17358) < 10,
                    y=best["pos"][1])
        got = base_map(s, int(best["addr"], 16))
        s.check("%s at (%.0f %.0f %.0f) draws %s" % (cls, pos[0], pos[1], pos[2], want), got.lower().endswith(want.lower()),
                got=got)
