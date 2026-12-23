r"""Map111 2026-12-02 (s111 map 1:1, batch 1): two things a player saw everywhere in the hive that real LP1 doesn't have.
1. Hard black unit shadows on the hive floor (Trilids, spiders, the boss over the chamber): LP1 s111 shows no cast
   shadows (LP1r route tour); ours had LP2's light-space shadow (aArea_1_08's uInGameLightSpaceShadow) darken LP1's
   lightmapped floor to black. lp1_stageshadow.cpp clears its move + draw bits on [LP1Look] NoStageShadow stages (s111).
2. The iris uOm8300 membranes: LP1 lights them (petals near white, warm orange between); our flat-lightmapped stand-ins
   were a dull orange smudge. lp1_doors.py GLOW_MODELS bakes LP1's look into om8300_BM (mean luma ~73 -> ~165).
3. The eggs uOm860f: solid orange-gold in LP1. Hive8 2026-12-22: LP2's own egg effect (an orange halo and a dark card that
   always faces you) is LP1's om861002 now (lp1_fxtwin.py), over LP1's _BM / _MM and LP1's material words (lp1_boss.py;
   before: a bake made for LP2's effect and a quarter of LP1's sun).
Data: python lp1-port/lp1_doors.py s111 (after env_mod, the usual order); python lp1-port/lp1_boss.py;
python lp1-port/lp1_fxtwin.py."""
import os
import struct
import sys

NAME = "s111: no cast shadows on the hive floor (LP1), iris membranes and eggs lit as LP1"
NEEDS = "lp1 111"
TAGS = ("lp1", "map111", "hivelook")
XFAIL = None

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(WORK)


def bm_luma(path, fmt=23, gain=1.0):
    """-> (mean luma x gain, share of texels at or above white)."""
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_texdec
    d = open(path, "rb").read()
    a, b, c, f = struct.unpack_from("<IIII", d, 4)
    w, h = (b >> 17) & 0x1FFF, c & 0x1FFF
    px = lp1_texdec.decode(fmt, w, h, d[struct.unpack_from("<I", d, 0x14)[0]:])
    n = len(px) // 28
    q = [(px[i] * 0.3 + px[i + 1] * 0.59 + px[i + 2] * 0.11) * gain for i in range(0, n * 28, 28)]
    return sum(q) / n, sum(1 for x in q if x > 254.9) / n


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.sleep(2.0)
    flags = None
    for _ in range(30):
        u = s.ok("units", "--kind", "all", "--class", "uInGameLightSpaceShadow", "--fields", "mFlags").get("units", [])
        flags = [x.get("fields", {}).get("mFlags") for x in u]
        if flags and all(f is not None and not (int(f) & 0xC00) for f in flags):
            break
        s.sleep(0.5)
    s.check("the stage's light-space shadow is off on s111 (LP1: no cast shadows in the hive)",
            bool(flags) and all(f is not None and not (int(f) & 0xC00) for f in flags), flags=flags)
    ini = s.read("ini:LP1Look.NoStageShadow")
    s.number("NoStageShadow", ini if ini is not None else "(default s111)")
    lpc = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc")
    doors = open(os.path.join(lpc, "s111", "doors.txt"), encoding="utf-8", errors="replace").read()
    s.check("both s111 irises are doors (Om[0] closed membrane, Om[1] the entrance flipbook)",
            doors.count("cls=uOm8300") == 2 and "anim=" in doors)
    # Hive10 2026-12-22: the light level sits in the material now (the bake alone stopped at white = pale windows)
    sys.path.insert(0, os.path.join(WORK, "lp1-port"))
    import lp1_mod
    gain = [struct.unpack("<f", struct.pack("<I", w[20]))[0] for n in ("door1_om8300", "door2_om8300", "door2_om8300_a000")
            for w in lp1_mod.Lp2Model(open(os.path.join(lpc, "s111", "doors", n + ".mod"), "rb").read()).materials]
    lum, white = bm_luma(os.path.join(lpc, "model", "om", "om8300", "om8300_BM.tex"), gain=min(gain))
    s.number("iris mean luma x light scale", round(lum), "(LP1's raw base map 73; before 165)")
    s.number("iris share above white", round(white, 3), "(LP1's windows in 4 views 0.17-0.40; before 0.014)")
    s.check("the irises carry LP1's lit look: petals burn white, spokes stay orange", lum > 165 and white > 0.17,
            luma=round(lum), white=round(white, 3), light=[round(x, 2) for x in gain], want="> 165, > 0.17")
    red = open(os.path.join(lpc, "boss", "redirect_s111.txt"), encoding="utf-8", errors="replace").read()
    s.check("s111's stage table sends the eggs' _BM / _MM and model to LP1's",
            "om860f_BM-00\tlpc\\boss\\om860f_BM-00" in red and "om860f_MM-00" in red and
            "rModel\tmodel\\om\\om860f\\om860f\tlpc\\boss\\om860f" in red)
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), encoding="utf-8", errors="replace").read()
    s.check("the stage table's lines go first (they override the akrid table's self-line)", "lines first)" in log)
    eggs = s.call("units", "--kind", "all", "--class", "uOm860f", "--raw", "--limit", "0").get("units") or []
    bad = 0
    for u in eggs:
        a = int(u["addr"], 16)
        m = s.read("@0x%08X:u32" % s.read("@0x%08X:u32" % (a + 0x124)))
        got = [s.read("@0x%08X:f32" % (m + o)) for o in (0x34, 0x38, 0x60, 0x64, 0x68)]
        bad += any(not isinstance(v, (int, float)) or abs(v - w) > 0.01 for v, w in zip(got, (0.02, 0.2, 0.6, 0.42, 0.0)))
    s.number("eggs", len(eggs))
    s.check("every egg has LP1's fresnel, bias and glow colour", bool(eggs) and not bad, bad=bad)
    twin = open(os.path.join(lpc, "fx", "twin", "twin.txt"), encoding="utf-8", errors="replace").read()
    s.check("LP2's egg light is LP1's om861002", "act_om8612_and_egglight uOm860f on om861002" in twin and
            os.path.exists(os.path.join(lpc, "fx", "twin", "om861002.efl")))
