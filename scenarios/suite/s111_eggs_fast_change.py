r"""Hive10 2026-12-22 (s111-VI04): the eggs keep LP1's own glow however the stage is reached. On about half of the loads
LP2's effect list has no readable name when the eggs ask for their standing effect (census key "?"), so no twin rule
matched and all 44 eggs had LP2's egg light again (orange halo, a dark card facing you); on others they ask before
lp1_fxtwin switches on. The rule now carries the egg's own request index (idx=0x42) and matches by class + index, and
early requests are kept until the first frame. [LP1Test] FxTwinEarly=0 = before.
Data: python lp1-port/lp1_fxtwin.py (twin.txt)."""
NAME = "s111: every egg has LP1's glow, not LP2's, after quick stage changes"
NEEDS = "lp1 223"
TAGS = ("lp1", "s111", "hivelook", "fxtwin", "eggs")
XFAIL = None


def names(s):
    """-> {effect file: count} of the live effects (unit +0xF0 -> resource, path at +8)."""
    out = {}
    for u in s.ok("units", "--kind", "all", "--class", "uPlanetEffectVFR", "--raw", "--limit", "0").get("units") or []:
        r = s.read("@0x%08X:u32" % (int(u["addr"], 16) + 0xF0))
        t = b""
        for k in range(16 if r else 0):
            v = s.read("@0x%08X:u32" % (r + 8 + 4 * k))
            if v is None:
                break
            t += int(v).to_bytes(4, "little")
            if b"\0" in t:
                break
        t = t.split(b"\0")[0].decode("ascii", "replace")
        out[t] = out.get(t, 0) + 1
    return out


def run(s):
    for turn, way in enumerate(("lp1 223", "lp1 223", "lp1 104", "lp1 104", None), 1):   # None: the same stage again
        if way:
            s.warp(way)
        s.warp("lp1 111")
        s.sleep(2)
        eggs = len(s.ok("units", "--kind", "all", "--class", "uOm860f", "--raw", "--limit", "0").get("units") or [])
        n = names(s)
        lp2 = sum(v for k, v in n.items() if "egglight" in k)
        lp1 = sum(v for k, v in n.items() if "om861002" in k)
        s.number("change %d: eggs / LP1 glows / LP2 lights" % turn, "%d / %d / %d" % (eggs, lp1, lp2))
        s.check("change %d: no egg has LP2's light" % turn, eggs > 0 and lp2 == 0, eggs=eggs, lp2=lp2)
        s.check("change %d: every egg has LP1's glow" % turn, eggs > 0 and lp1 == eggs, eggs=eggs, lp1=lp1)
