r"""Dead5 2026-12-22 (Eyes1's s104 parking garage sheet p05; s111 walkers): LP1's Sepia (uAk0B) shows big glowing orange
petals; ours had dull brown ones. Same pose (both play motions 0x30 / 0x31 / 0x32 with the shell open, same LP1 / LP2
motion data, same light map): the gap was the glow scale. LP1's uAk0B::uAk0B 0x00762AB0 fills its glow table at
construction (slots 1 / 3 x3, slot 2 x6; uAkrid::vfunc_216 0x007BB950), LP2 never drives the Sepia's glow, so ours
stayed at 1 x the material's file colour. lp1_akglow.cpp SepiaScale ([LP1Test] SepiaGlowLp1=1).
  1. fresh s104, the route to the garage (Eyes1's stops 0..5): live Sepia come out.
  2. every live Sepia: petal materials (slot 1 / 3) glow = 3 x file colour ((0.6, 0.3, 0) -> (1.8, 0.9, 0),
     (0.7, 0.574, 0) -> (2.1, 1.72, 0)), red dots (slot 2) 6 x (1, 0, 0), shell (slot 0) 1 x."""
NAME = "s104 Sepia petals glow as LP1 (LP1's uAk0B glow table: petals x3, dots x6)"
NEEDS = None
TAGS = ("s104", "sepia_glow")
XFAIL = None

STOPS = [(1849, -17440, 7402), (-2780, -17449, 9804), (-7211, -17465, 8850), (-5747, -17975, 2156),
         (-7504, -18082, 1696), (-10984, -18305, 536)]
FILE = {1: (0.7, 0.574, 0.0), 3: (0.6, 0.3, 0.0), 2: (1.0, 0.0, 0.0), 0: (1.0, 1.0, 1.0)}   # LP2 ak0b file colour per slot
SCALE = {1: 3.0, 3: 3.0, 2: 6.0, 0: 1.0}


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104", fresh=True)
    s.call("cheat", "notarget", "off")
    for p in STOPS:
        s.teleport(*p, settle=3)
    seps = []
    for _ in range(40):
        seps = [u for u in s.units("--kind", "all", "--raw", "--limit", "0", "--near", "45")
                if u["class"] == "uAk0B" and (u.get("life") or 0) > 0]
        if len(seps) >= 2:
            break
        s.sleep(0.5)
    s.number("live_sepia", len(seps))
    s.check("1. live Sepia in the garage", len(seps) >= 1)
    if not seps:
        return
    s.sleep(1.0)
    bad, good, seen = [], 0, set()
    for u in seps[:4]:
        a = int(u["addr"], 16)
        arr, n = s.read("@0x%X+0x124:u32" % a) or 0, s.read("@0x%X+0x128:u32" % a) or 0
        for i in range(min(n, 16)):
            m = s.read("@0x%X:u32" % (arr + 4 * i)) or 0
            if not m:
                continue
            slot = ((s.read("@0x%X+0x10:u32" % m) or 0) >> 15) & 0xFF
            if slot not in FILE:
                continue
            got = [round(s.read("@0x%X+0x%X:f32" % (m, o)) or 0.0, 3) for o in (0x60, 0x64, 0x68)]
            want = [round(SCALE[slot] * c, 3) for c in FILE[slot]]
            seen.add(slot)
            if all(abs(g - w) < 0.02 for g, w in zip(got, want)):
                good += 1
            else:
                bad.append((u["ref"], i, slot, got, want))
    s.number("materials_ok", good)
    s.check("2. petal / dot / shell glow = LP1's table x file colour on every live Sepia", not bad and good > 0 and
            {1, 2, 3} <= seen, wrong=bad[:6], slots=sorted(seen))
