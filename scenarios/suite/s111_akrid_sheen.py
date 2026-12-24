r"""Lumen12 2026-12-02 (s111-VI23): our Akrid on LP1 stages lit like LP1's, not near-black silhouettes.
- lp1_akspec.py's table is loaded on the LP1 stage (LPC.log "extra table lpc\akrid\redirect_lp1_akspec.txt"), the
  materials of the living uAk01 spiders carry LP1's words (LP2's: fresnel -0.01 / bias 1.36 / power 50: no specular, no
  reflection), and LPC.log shows the units' ak01 redirected to lpc\akrid\spec\ak01.
- env_mod's lights: LP1's s111 attr-8 sun as a per-pixel 0x2000 sun, mostly specular (uLight +0x24 bit 8, +0x2C about
  -0.9), in LP1's colour (by ratio: lp1_shadowlights dims it near the shadow lights); OBJ_Light soft only (+0x24 bit 2
  without bit 8, so no gloss); no light left in LP2's human rig group 0x12000. (Doors1 2026-12-22: LP1's own values;
  before, the same two lights were written as +0x2C = -1 with colour x 0.25 and +0x2C = 1.)
Data: lp1_akspec.py (train --data), env_mod.py --stage s111 --area aArea_1_08 (manual)."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _akmask  # noqa: E402

NAME = "s111 Akrid with LP1's sheen (LP1 material words + specular sun)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "akspec")
XFAIL = None

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def _f(s, addr):
    v = s.read("@0x%08X:f32" % addr)
    return v if isinstance(v, (int, float)) else None


def run(s):
    bad, mean = _akmask.bad_masks(_akmask.lpc_of(s))     # Hive10 2026-12-23: the light checks below pass without the masks
    s.check("LP1's specular masks are on the %d Akrid models where LP2's are white" % len(_akmask.MASKED), not bad, bad=bad, mean=mean)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), "rb").read().decode("latin1")
    s.check("lp1_akspec's table loaded on the LP1 stage", "redirect_lp1_akspec.txt" in log)
    # spiders: go where they are (r10's bridge), let them load
    s.teleport(-918, 1203, -26805, settle=3.0)
    st = s.call("units", "--class", "uAk01", "--limit", "5", "--raw")
    n01 = len(st.get("units") or [])
    s.number("uAk01", n01)
    s.check("uAk01 spiders are alive", n01 > 0)
    # The words the living spiders draw with: uBaseModel +0x124 = their own cMaterial pointers, +0x128 the count;
    # cMaterial +0x30 specular power, +0x34 fresnel F, +0x38 bias B, +0x3C env power (notes\\engine\\lp1.md "Akrid sheen").
    # Turbo3 2026-12-23: before, this counted LP2's words in the whole process (expected 2: the area archive's own
    # copy). A second visit to s111 on the same game leaves the first area's copy in freed heap (4 hits), so it failed
    # whenever another s111 scenario had run before it: 9 trains.
    words = {}
    for u in st.get("units") or []:
        a = int(u["addr"], 16)
        tab, n = s.read("@0x%08X:u32" % (a + 0x124)) or 0, s.read("@0x%08X:u32" % (a + 0x128)) or 0
        for i in range(min(n, 16) if tab else 0):
            m = s.read("@0x%08X:u32" % (tab + 4 * i)) or 0
            w = tuple(round(_f(s, m + o) or 0.0, 3) for o in (0x34, 0x38, 0x30, 0x3C)) if m else None
            words[w] = words.get(w, 0) + 1
    lp1 = sum(n for w, n in words.items() if w and w[:3] == (0.02, 0.5, 16.0))
    lp2 = sum(n for w, n in words.items() if w and w[:3] == (-0.01, 1.36, 50.0))
    s.number("lp1_ak01_materials", lp1)
    s.number("lp2_ak01_materials", lp2)
    s.check("every living spider draws with LP1's ak01 words (F 0.02, B 0.5, power 16), none with LP2's (-0.01, 1.36, 50)",
            lp1 >= n01 and lp2 == 0, words={str(k): v for k, v in words.items()})
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), "rb").read().decode("latin1")
    s.check("the units' ak01 is redirected to lpc\\akrid\\spec\\ak01 (LPC.log)",
            "-> lpc\\akrid\\spec\\ak01 ok" in log)
    # the light half is env_mod's (a --manual install step): judged only once this copy's s111 env data has it
    rep = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "s111", "env", "env_report.json")
    try:
        env_new = "OBJ_LightSpec" in open(rep, "rb").read().decode("latin1")
    except OSError:
        env_new = False
    s.number("env_mod_spec_sun_data", int(env_new))
    if not env_new:
        return   # (env_mod.py --stage s111 --area aArea_1_08 not installed in this copy yet: light checks skipped)
    us = s.call("lights", "units", "uInfiniteLight").get("units") or []
    spec = diff = rig = 0
    for line in us:
        a = int(line.split()[0], 16)
        g = s.read("@0x%08X:u32" % (a + 0x28))
        b = _f(s, a + 0x2C)
        c = [_f(s, a + 0x40 + 4 * i) for i in range(3)]
        if g == 0x12000:
            rig += 1
        at = s.read("@0x%08X:u32" % (a + 0x24)) or 0
        # colour: LP1's (5.0, 3.96, 3.0), x lp1_shadowlights' dim at run time: by ratio
        if g == 0x2000 and at & 8 and b is not None and b < -0.85 and None not in c and c[2] > 0.05 and \
                c[0] > 0.3 and abs(c[0] / c[2] - 5.0 / 3.0) < 0.1:
            spec += 1
        if g == 0x2000 and at & 0xA == 2:
            diff += 1
    s.number("spec_suns", spec)
    s.check("a mostly specular 0x2000 sun with LP1's attr-8 colour (OBJ_LightSpec)", spec >= 1, lights=len(us))
    s.check("OBJ_Light is soft only (mAttr 2, no gloss)", diff >= 1)
    s.check("no light left in LP2's human rig group 0x12000 (moved to 0x10000)", rig == 0, rig=rig)
