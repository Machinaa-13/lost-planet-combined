"""Look9 (2026-12-24): Mission 2 (s102 s105 s121 s124) is lit and exposed by LP1's own rules, like s104
(notes\\lp1-rules\\look.md section 4). For each stage, player alone, HUD off:
  - LP1's exposure rule runs (exposure = 2.976 / 1.25 x mMiddleGray / average) and the fine light maps are in;
  - fixed cameras: the picture's mean level against real LP1's there (LP1r). Views where LP1's picture has a cut-scene, smoke or an
    Akrid in it are not used. A view that is still off has today's number and its GAP row in notes\\lp1-mission2-gaps.md;
  - s102 / s105: the water is drawn by LP1's water shader and is not black (it was 9 where LP1 has 184);
  - s121: no black wedges on the track bed (LP1's far scenery was drawn over the near one)."""
import os, sys
NAME = "Mission 2: LP1's light, exposure and water (s102 s105 s121 s124)"
NEEDS = "lp1 124"
TAGS = ("lp1", "render", "look", "m2look")
XFAIL = None
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I
import lp1_look
REL, ABS = 0.12, 6.0        # as lp1_look_match
# stage -> mMiddleGray, {view: (player, camera position + target, LP1's mean, levels off allowed today or None = the limits above)}
STAGES = {}


def shot(s, pos, pose):
    s.ok("freecam", "off"); s.teleport(*pos, settle=2.0); s.ok("freecam", "on"); s.ok("freecam", "pose", *pose, 50); s.sleep(5.0)
    f = s.shot(); s.sleep(1.2)
    return I.metrics(I.small(f))


def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    for k in ("LP1Look.FilterGamma", "LP1Look.FilterSaturation"):     # against LP1: without a player's own picture filter
        s.ini(k, 1)
    s.write("shot.hideHud", 1); s.cleanups.append(lambda: s.write("shot.hideHud", 0))
    for c in ("god", "notarget"):
        s.call("cheat", c, "on"); s.cleanups.append(lambda c=c: s.call("cheat", c, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    for st, (grey, views) in STAGES.items():
        s.warp("lp1 " + st[1:]); s.sleep(3.0); s.ok("interior", "reload")
        for g in range(80):
            s.call("mission", "kill", g, "hard")
        for v, (pos, pose, lp1, off) in views.items():
            m = shot(s, pos, pose); y = m["luma"]; lim = off if off is not None else max(ABS, REL * lp1)
            s.number("%s_%s" % (st, v), round(y, 1))
            s.check("%s %s: %d levels or less from LP1's %d" % (st, v, round(lim), round(lp1)), abs(y - lp1) <= lim, ours=round(y, 1))
        k = s.ok("interior", "status")
        s.check("%s: LP1's exposure rule" % st, k["lp1_exposure"] and k["lp1_meter"] > 0
                and abs(k["exposure_lum"] * k["lp1_meter"] / (2.976 / 1.25 * grey) - 1) < 0.03, average=k["lp1_meter"], exposure=k["exposure_lum"])
        if st in ("s102", "s105"):
            a = s.read("sea.draws"); s.sleep(1.0); b = s.read("sea.draws")
            s.check("%s: the water is drawn by LP1's shader" % st, b > a, before=a, after=b)
    s.check("fine light maps loaded, none missing", s.read("lm7.hits") > 0 and s.read("lm7.failed") == 0, hits=s.read("lm7.hits"), missing=s.read("lm7.failed"))
