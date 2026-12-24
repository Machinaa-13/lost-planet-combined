"""Look9 (2026-12-23), parity s104-VI28: s104 is exposed by LP1's own rule: the average of the picture with every pixel
limited to 0.35..1 first (src\\lp1\\lp1_meter.cpp), then unit x 0.6 / average, then LP1's measured curve. notes\\lp1-rules\\look.md 4.
  - our average is within 12 % of the one real LP1 used at the same cameras (from its natural and pinned pictures, LP1r
    2026-12-22, through LP1's measured curve);
  - the exposure is unit x grey / average, indoors as outside;
  - LP1Exposure=0 puts the fitted look back (live), and s223, which has no "lp1meter" line, never runs it."""
NAME = "s104: LP1's exposure rule (its own picture average) drives the brightness"
NEEDS = None
TAGS = ("lp1", "render", "look", "lp1exposure")
XFAIL = None
# name: player, free camera (position, target, fov), LP1's average there
VIEWS = {"r04": ((-2780, -17474, 9804), (-2096, -17154, 9951, -3758, -17454, 9594, 60), 0.669),
         "r12": ((-5747, -17950, 2156), (-5085, -17630, 2384, -6693, -17930, 1831, 60), 0.394),
         "r35": ((-9466, -14637, -21215), (-9738, -14317, -20570, -9077, -14617, -22136, 60), 0.728),
         "vs05_180": ((1849, -17440, 7402), (-79, -17125, 7712, -79, -17320, 8612, 50), 0.497)}
GARAGE = ((-9812, -18305, 879), (-9140, -17985, 1075, -10772, -18285, 598, 60))      # indoors: route view r15


def average(s, pos, pose):
    s.teleport(*pos, settle=2.0)
    s.ok("freecam", "on"); s.ok("freecam", "pose", *pose); s.sleep(4.0)
    v = []
    for _ in range(12):
        k = s.ok("interior", "status"); v.append(k["lp1_meter"]); s.sleep(0.3)
    off = max(abs(a - b) for a, b in zip(k["camera"], pose))
    return sorted(v)[6], k, off


def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))     # LP1's pictures show the player alone
    s.warp("lp1 104")
    for c in ("god", "notarget"):                                # without them the player dies and the free camera stops
        s.call("cheat", c, "on"); s.cleanups.append(lambda c=c: s.call("cheat", c, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.ini("LP1Look.LP1Exposure", 1); s.ok("interior", "reload"); s.sleep(3.0)
    for n, (pos, pose, lp1) in VIEWS.items():
        a, k, off = average(s, pos, pose)
        s.number("%s_average" % n, round(a, 3))
        s.check("%s: camera in place" % n, off < 5, off=round(off, 1))
        s.check("%s: average within 12 %% of LP1's %.3f" % (n, lp1), abs(a / lp1 - 1) <= 0.12, ours=round(a, 3))
    a, k, off = average(s, *GARAGE)
    s.check("garage: LP1's rule indoors too (exposure = 2.976 / 1.25 x 0.6 / average)",
            k["inside_share"] > 0.9 and abs(k["exposure_lum"] * k["lp1_meter"] / (2.976 / 1.25 * 0.6) - 1) < 0.02,
            average=round(a, 3), exposure=round(k["exposure_lum"], 3), inside=k["inside_share"])
    s.check("people: LP1's lights only (LP2's human rig at 0)", k["charlight"].split()[0] == "0.000000", value=k["charlight"])
    s.ini("LP1Look.LP1Exposure", 0); s.ok("interior", "reload"); s.sleep(3.0)
    k = s.ok("interior", "status")
    s.check("LP1Exposure=0 puts the fitted look back", not k["lp1_exposure"] and k["lp1_meter"] < 0)
    s.ini("LP1Look.LP1Exposure", 1); s.ok("freecam", "off")
    s.warp("lp1 223"); s.sleep(2.0)
    k = s.ok("interior", "status")
    s.check("s223: the rule doesn't run", not k["lp1_exposure"] and k["lp1_meter"] < 0)
