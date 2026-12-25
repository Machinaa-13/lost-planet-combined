"""Look9 (2026-12-24): Mission 2 (s102 s105 s106 s121 s124) is lit and exposed by LP1's own rules, like s104
(notes\\lp1-rules\\look.md section 4). For each stage, player alone, HUD off:
  - LP1's exposure rule runs (exposure = 2.976 / 1.25 x mMiddleGray / average) and the fine light maps are in;
  - fixed cameras: the picture's mean level against real LP1's there (LP1r). Views where LP1's picture has a cut-scene, smoke or an
    Akrid in it are not used. A view that is still off is listed in OPEN with its reason;
  - s102 / s105 / s106: the water is drawn by LP1's water shader and mirrors the town: seen from low over the water next to a bridge
    pier / a house, it is neither one flat colour nor black, and costs less than GPU_MS on the graphics card at 1600x900."""
import os, sys
NAME = "Mission 2: LP1's light, exposure and water (s102 s105 s106 s121 s124)"
NEEDS = "lp1 124"
TAGS = ("lp1", "render", "look", "m2look")
XFAIL = None
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I
REL, ABS = 0.12, 6.0        # as lp1_look_match
GPU_MS = 2.0                # several copies share the card in a train
WATER = {"s102": (21800, -16000, 9800, 17860, -17600, 3000, 50), "s105": (1500, -16000, 12000, -3000, -17300, 4000, 50),
         "s106": (9500, -15500, 21000, 5500, -17500, 15000, 50)}
# stage -> mMiddleGray, {view: (player, camera position + target, LP1's mean[, part of the picture's width that counts])}
# s124 s14: LP1's picture has gun turrets left and right (enemy groups, removed here): both means without those columns
STAGES = {
    "s102": (0.5, {
        "start": ((32454, -15609, 13034), (33054, -15209, 13634, 32454, -15609, 13034, 50), 55),
        "s1": ((20387, -16770, 84), (20987, -16742, 684, 20387, -17142, 84, 50), 152),
        "s0": ((23235, -17173, 2415), (23835, -16773, 3015, 23235, -17173, 2415, 50), 163),
        "s17": ((16723, -17010, -1963), (17323, -16645, -1363, 16723, -17045, -1963, 50), 166),
        "s8": ((-1353, -17344, -256), (-753, -17157, 344, -1353, -17557, -256, 50), 156),
        "s10": ((-4977, -17101, -862), (-4377, -16650, -262, -4977, -17050, -862, 50), 158),
        "s3": ((6105, -13970, 8330), (6705, -13556, 8930, 6105, -13956, 8330, 50), 199),
    }),
    "s105": (0.6, {
        "start": ((3459, -15700, 188), (4059, -15300, 788, 3459, -15700, 188, 50), 122),
        "h9": ((-1672, -17211, 180), (-1072, -16844, 780, -1672, -17244, 180, 50), 193),
        "h8": ((-7302, -16850, -4375), (-6702, -16384, -3775, -7302, -16784, -4375, 50), 188),
        "s4": ((-1807, -16806, -7518), (-1207, -16383, -6918, -1807, -16783, -7518, 50), 193),
        "s9": ((6102, -14034, -2248), (6702, -13532, -1648, 6102, -13932, -2248, 50), 178),
    }),
    "s106": (0.5, {
        "start": ((5754, -13907, -12280), (6354, -13507, -11680, 5754, -13907, -12280, 50), 162),
        "s5": ((6344, -14019, 17035), (6693, -13570, 19164, 6093, -13970, 18564, 50), 132),
    }),
    "s121": (0.13, {
        "start": ((-32481, -11330, 66995), (-31881, -10930, 67595, -32481, -11330, 66995, 50), 31),
        "s18": ((-28940, -11394, 73840), (-28340, -10964, 74440, -28940, -11364, 73840, 50), 35),
        "s20": ((-26731, -11394, 74865), (-26131, -11030, 75465, -26731, -11430, 74865, 50), 38),
        "s5": ((-16255, -12283, 78076), (-15655, -11795, 78676, -16255, -12195, 78076, 50), 47),
    }),
    "s124": (0.56, {
        "s16": ((-16089, -12669, 82942), (-15489, -12284, 83542, -16089, -12684, 82942, 50), 184),
        "h7": ((-16616, -12420, 84698), (-16016, -11977, 85298, -16616, -12377, 84698, 50), 183),
        "s3": ((-16002, -11616, 88073), (-15402, -11514, 88673, -16002, -11914, 88073, 50), 179),
        "s15": ((-19682, -11524, 86614), (-19082, -11034, 87214, -19682, -11434, 86614, 50), 183),
        "s14": ((-20302, -11244, 87147), (-19702, -10786, 87747, -20302, -11186, 87147, 50), 205, (0.37, 0.91)),
        "s7": ((-16407, -10780, 93849), (-15807, -10281, 94449, -16407, -10681, 93849, 50), 148),
        "s6": ((-16421, -10780, 93924), (-15821, -10291, 94524, -16421, -10691, 93924, 50), 150),
    }),
}
# Known open (lead 2026-12-24): real differences to LP1 whose cause is not fixed yet, rows in notes\\lp1-mission2-gaps.md. Printed in every
# run and not failing it, but red outside this range (= worse than on 2026-12-24). Cause fixed: take the entry out, the normal limit holds.
OPEN = {
    ("s102", "start"): (48, 72, "M2-LK1: shaded side too light, cause not found (65..70)"),
    ("s102", "s3"): (165, 199, "M2-LK2: LP1 probably on filter frame 60 there, ours stays on 0; ours swings (170..194): on some runs a shadow lies over the snow up to a straight edge, not explained"),
    ("s121", "start"): (21, 37, "M2-LK3: stage 5-9 too dark, cause not found (22)"),
    ("s121", "s18"): (26, 41, "M2-LK3 (28)"),
    ("s121", "s20"): (28, 44, "M2-LK3 (29)"),
    ("s124", "s7"): (130, 170, "M2-LK4: snow too light, perhaps LP1's base-map scale our converter drops (163..168)"),
}


def picture(s, part=(0.0, 1.0)):
    f = s.shot()
    for _ in range(200):        # the file is written a moment later: wait for its end mark
        if os.path.exists(f) and os.path.getsize(f) > 12:
            with open(f, "rb") as fh:
                fh.seek(-12, 2)
                if fh.read(12)[4:8] == b"IEND" or not f.lower().endswith(".png"):
                    break
        s.sleep(0.1)
    s.sleep(0.3)
    px = I.small(f)
    m = I.metrics(px)
    if part != (0.0, 1.0):
        q = [I.luma(p) for i, p in enumerate(px) if I.MASK[i] and part[0] <= (i % I.W + 0.5) / I.W < part[1]]
        m["luma"] = sum(q) / len(q)
    return m


def shot(s, pos, pose, part=(0.0, 1.0)):
    s.ok("freecam", "off"); s.teleport(*pos, settle=2.0); s.ok("freecam", "on"); s.ok("freecam", "pose", *pose); s.sleep(5.0)
    return picture(s, part)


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
        for v, (pos, pose, lp1, *part) in views.items():
            y = shot(s, pos, pose, *part)["luma"]; lim = max(ABS, REL * lp1); known = OPEN.get((st, v))
            s.number("%s_%s" % (st, v), round(y, 1))
            if not known:
                s.check("%s %s: %d levels or less from LP1's %d" % (st, v, round(lim), lp1), abs(y - lp1) <= lim, ours=round(y, 1))
                continue
            lo, hi, why = known
            s.log("    KNOWN OPEN %s %s: ours %.1f, LP1 %d (%+.1f, normal limit %.0f). %s%s" % (st, v, y, lp1, y - lp1, lim, why,
                  "" if abs(y - lp1) > lim else ". Inside the normal limit this time"))
            s.check("%s %s: known open, no worse than on 2026-12-24 (%d..%d)" % (st, v, lo, hi), lo <= y <= hi, ours=round(y, 1), lp1=lp1)
        k = s.ok("interior", "status")
        s.check("%s: LP1's exposure rule" % st, k["lp1_exposure"] and k["lp1_meter"] > 0
                and abs(k["exposure_lum"] * k["lp1_meter"] / (2.976 / 1.25 * grey) - 1) < 0.03, average=k["lp1_meter"], exposure=k["exposure_lum"])
        if st in WATER:
            a = s.read("sea.draws"); s.sleep(1.0); b = s.read("sea.draws")
            s.check("%s: the water is drawn by LP1's shader" % st, b > a, before=a, after=b)
            s.ok("freecam", "pose", *WATER[st]); s.read("sea.gpuMs"); s.sleep(5.0)
            m = picture(s); ms = s.read("sea.gpuMs")
            s.number("%s_water_gpu" % st, round(ms, 2), "ms")
            s.check("%s: the town stands in the water (dark and bright parts)" % st, m["p95"] - m["p5"] > 100, dark=m["p5"], bright=m["p95"])
            s.check("%s: the water costs less than %g ms on the graphics card" % (st, GPU_MS), 0 <= ms < GPU_MS, ms=round(ms, 2))
    s.check("fine light maps loaded, none missing", s.read("lm7.hits") > 0 and s.read("lm7.failed") == 0, hits=s.read("lm7.hits"), missing=s.read("lm7.failed"))
