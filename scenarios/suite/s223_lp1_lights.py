r"""Lumen10 2026-12-02 (s223-VI06): LP1's s223 lights that only reach characters / objects.
- The hangar uSpotLight (LP1 s223obj: group 0x2000, cone 62.6, spread 10, 100..4289) exists as an LP2 uSpotLight
  (env_mod SPOT_LIGHT_STAGES; LP2 has no Light scheduler with one, it is made from the uPointLight template).
- LP1's shadow lights dim the character lights (LP1 0x0044D590): in the corridor capsule (16530..17233, z ~ -54580,
  x0.9, 228..338 cm) the 0x2000 lights scale to ~0.1; in the open hall (16900 -44 -53500) to 1
  (lp1_shadowlights.cpp, door `lights shadows`).
- The corridor's type-14 lamp quads (cone 98 degrees, unseen from the corridor in LP1) are not drawn: the stair view v07
  has no big white glow (centre pixels >= 240: 0.10 % before, 0.01 % after).
Data: env_mod.py --stage s223 (manual), lp1_effects.py --stage s223.
Guard1 2026-12-22 (rows that had no test, same visit): s223-VI12 LP1's effect colour per zone (SceneBox values), s223-VI02
the void is black (LP1's s3 shot: RGB 0 / 1 / 1 in the void beside the walkway), s223-VI15 the stairwell s7 is as bright as
LP1's (Lumen20's LP1 shot, no HUD boxes)."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _guard as G  # noqa: E402

NAME = "s223 LP1 character lights: hangar spot light, shadow lights dim, corridor lamp quads off"
NEEDS = "lp1 223"
TAGS = ("lp1", "s223", "look", "lp1lights")
XFAIL = None

# LP1's s223 SceneBox zones (SUCCESS 0x80: colour, intensity, rate) at five spots
ZONES = [("hangar", (3000, 86, -50250), "404038", 0.8, 0.8), ("stair corridor", (10370, 1000, -60630), "dee3e4", 1.17, 0.8),
         ("hall", (16900, -14, -53500), "4b555f", 0.5, 0.8), ("start yard", (19497, 30, -49331), "686c73", 0.7, 0.9),
         ("capsule hall", (16900, -27, -54500), "383b3f", 0.33, 0.93)]
S3 = (18075, 1990, -50250, 17475, 1590, -50850, 50)      # LP1 shot work\\scratch\\lumen9\\lp1probe\\s223_s3_all.jpg
VOID = (1190, 420, 1275, 600)                            # LP1 there: RGB 0.1 / 1.0 / 1.0
S7 = (10100, 1430, -60025, 9500, 1030, -60625, 50)        # LP1 shot work\\scratch\\lumen20\\lp1_A\\s7_on.jpg
S7_BOX = (330, 230, 900, 600)                            # clear of LP1's HUD
S7_LP1 = 47.5                                            # LP1's mean luma there (two captures: 47.7, 47.4)


def guard_rows(s):
    bad = G.zones(s, ZONES)
    s.check("s223-VI12: effects take LP1's zone colour at 5 spots", not bad, off=bad)
    if not s.check("full LP1 look on for the LP1 shots", G.full_look(s)):
        return
    s.write("shot.hideHud", 1)
    s.ok("freecam", "pose", *S3)
    s.sleep(3.0)
    f = s.shot()
    rgb, y, _ = G.region(G.picture(f), VOID)
    s.check("s223-VI02: the void beside the walkway is black (LP1 0 / 1 / 1; teal before)", max(rgb) <= 6, rgb=rgb, file=f)
    s.teleport(9500, 1199, -60625, settle=2.0)      # the colour filter follows the player's area: stand there as in LP1's shot
    s.ok("freecam", "pose", *S7)
    s.sleep(3.0)
    f = s.shot()
    rgb, y, sd = G.region(G.picture(f), S7_BOX)
    s.number("s7_luma", y)
    s.check("s223-VI15: the stairwell within 10 %% of LP1's brightness (%.1f)" % S7_LP1, abs(y - S7_LP1) <= 0.10 * S7_LP1,
            luma=y, lp1=S7_LP1, file=f)


def _scale(s):
    st = s.call("lights", "shadows").get("status", "")
    try:
        return float(st.rsplit("scale(0x2000)", 1)[1].strip()), st
    except Exception:
        return None, st


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    us = s.call("lights", "units", "uSpotLight").get("units", [])
    _, st0 = _scale(s)
    env_data = bool(us) or " 0 shadow lights" not in st0
    s.number("env_data_installed", 1 if env_data else 0)
    if not env_data:   # env_mod's s223 run is a manual install step (merge trains don't run it): lamp check only
        s.check("env_mod s223 data not installed here (no uSpotLight, no shadowlights.txt): spot / shadow checks skipped", True,
                status=st0)
    else:
        s.check("one uSpotLight (LP1's hangar light)", len(us) == 1, units=us)
        if us and env_data:
            a = us[0].split()[0]
            cone = s.call("read", "@%s:uSpotLight.mCone" % a).get("value")
            grp = s.call("read", "@%s:uSpotLight.mGroup" % a).get("value")
            s.check("spot light has LP1's cone 62.6 and group 0x2000", cone is not None and abs(cone - 62.58) < 0.1 and grp == 0x2000,
                    cone=cone, group=grp)
    if env_data:
        s.teleport(16880, 0, -54580, settle=2.0)
        s.sleep(0.5)
        k_in, st_in = _scale(s)
        s.number("shadow_scale_capsule", k_in if k_in is not None else -1)
        s.check("in the corridor capsule the character lights are dimmed (scale <= 0.3; LP1 1 - 0.9)", k_in is not None and k_in <= 0.3, status=st_in)
        s.teleport(16900, -44, -53500, settle=2.0)
        s.sleep(0.5)
        k_out, st_out = _scale(s)
        s.check("in the open hall no shadow (scale >= 0.95)", k_out is not None and k_out >= 0.95, status=st_out)
    s.teleport(11400, 900, -60630, settle=2.0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", 11400, 1000, -60630, 6500, 2700, -60630, 50)
    s.sleep(1.5)
    path = s.shot()
    s.sleep(1.0)
    try:
        from PIL import Image
        im = Image.open(path).convert("L")
        w, h = im.size
        px = sorted(im.crop((w // 4, 0, 3 * w // 4, h)).getdata())
        p999 = px[int(0.999 * (len(px) - 1))]
        bright = sum(1 for p in px if p >= 240) / float(len(px))
    except Exception as e:
        s.check("shot readable", False, error=str(e), file=path)
        return
    s.number("v07_bright_share", bright)
    s.check("no white lamp box over the stairs (< 0.04 % of the centre at >= 240; was 0.10 %)", bright < 0.0004,
            share=round(bright, 4), p999=p999, file=path)
    guard_rows(s)
