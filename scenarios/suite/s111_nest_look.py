r"""s111 hive nests uAk0D / uAk0E: LP1's glow rule on LP1's own base map (parity s111-OB04).
LP1 0x0076D720: f = life / (max life x 1.5), the glow map's scale = (10 (1 - f), 10 (1 - f) f, the same) x the file colour
(0.8, 0.24, 0). A whole nest (2.67, 0.53, 0), a hurt one redder and brighter. lp1_akglow.cpp NestScale, [LP1Test]
NestGlowLp1 (Hive8 2026-12-22; before: 1 x the file colour and a 6 x brighter baked base map).
Data: python lp1-port/lp1_boss.py."""
import os

NAME = "s111 hive nests: LP1's glow by life, LP1's base map"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "nestlook")
XFAIL = None

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FILE = (0.8, 0.24, 0.0)


def lp1_glow(life, most):
    f = min(max(life / (most * 1.5), 0.0), 1.0)
    a = (1.0 - f) * 10.0
    return (a * FILE[0], a * f * FILE[1], a * f * FILE[2])


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.call("teleport", "3000", "130", "-19500")      # the bridge: a nest gets its glow when it is first drawn
    s.call("freecam", "on")
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.call("freecam", "pose", "3000", "300", "-19500", "-1000", "0", "-23000", "60")
    s.sleep(4.0)
    q = ("--kind", "all", "--raw", "--limit", "0")
    us = [u for c in ("uAk0D", "uAk0E") for u in s.call("units", "--class", c, *q).get("units") or []]
    us = [u for u in us if (u.get("life") or 0) > 0]
    us = [u for u in us if u["class"] == "uAk0D" and abs(u["pos"][2] + 20000) < 2500]    # the two at the bridge
    s.number("nests", len(us))
    s.check("the hive's nests are there", len(us) > 0)

    def off_by():
        worst, seen = 0.0, 0
        life = {u["addr"]: u.get("life") for u in s.call("units", "--class", "uAk0D", *q).get("units") or []}
        for u in us:
            a = int(u["addr"], 16)
            u["life"] = life.get(u["addr"]) or u["life"]   # now, not at the start: your squad may be shooting it (Hive10)
            want = lp1_glow(u["life"], s.read("@0x%08X:f32" % (a + 0x18D4)) or 1.0)
            mats, n = s.read("@0x%08X:u32" % (a + 0x124)), s.read("@0x%08X:u32" % (a + 0x128))
            for i in range(min(n or 0, 8)):
                m = s.read("@0x%08X:u32" % (mats + 4 * i))
                g = [s.read("@0x%08X:f32" % (m + o)) for o in (0x60, 0x64, 0x68)]
                if all(isinstance(v, (int, float)) for v in g):
                    seen += 1
                    worst = max(worst, max(abs(v - r) for v, r in zip(g, want)))
        return worst, seen
    worst, seen = 0.0, 0
    for _ in range(6):      # LP2's own value pulses over a few seconds
        w, n = off_by()
        worst, seen = max(worst, w), seen + n
        s.sleep(0.5)
    s.number("nest_glow_off_by", round(worst, 3))
    s.check("every nest glows by LP1's life rule, no LP2 orange pulse", seen > 0 and worst < 0.05)
    # hurt one to a third of its life: the glow follows (LP2 redraws the material only when it is dirty)
    a = int(us[0]["addr"], 16)
    most = s.read("@0x%08X:f32" % (a + 0x18D4)) or 1.0
    m = s.read("@0x%08X:u32" % s.read("@0x%08X:u32" % (a + 0x124)))
    r0 = s.read("@0x%08X:f32" % (m + 0x60))
    s.call("write", "unit:%s.mLife" % us[0]["ref"], str(round(most / 3.0, 1)), unsafe=True)
    s.sleep(1.5)
    now = [u for u in s.call("units", "--class", "uAk0D", *q).get("units") or [] if int(u["addr"], 16) == a]
    life = (now[0].get("life") or 0) if now else 0
    r1 = s.read("@0x%08X:f32" % (m + 0x60))
    s.number("hurt_nest", dict(life=[us[0]["life"], life], red=[r0, r1], lp1_red=round(lp1_glow(life, most)[0], 2)))
    s.check("a hurt nest glows redder, as LP1's", 0 < life < us[0]["life"] and r1 > r0 + 0.5 and
            abs(r1 - lp1_glow(life, most)[0]) < 0.05)
    red = open(os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "boss", "redirect_s111.txt"),
               encoding="utf-8", errors="replace").read()
    s.check("the nests draw LP1's own base map, not a bake", "ak0d_BM" not in red)
