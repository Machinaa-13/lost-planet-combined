"""Optic (2026-11-08, Chris: "give LP1 stages LP1's camera - as an option"): [Camera] Lp1CameraStyle=1 gives the
gameplay camera on LP1 stages LP1's own geometry, measured in real LP1 (game\\LP1q, s104, lp1door; numbers below):
on foot standing / running / pitched to the limit / aiming, and in a Vital Suit (uVs05). Style 0 (Combined) stays
LP2's camera. Reads are taken with time paused (a door read of camera and player in two calls would otherwise see a
running character move between them). Notes: notes\\engine\\camera.md "LP1 camera style"."""
import math
import time

NAME = "LP1 camera style: height / distance / pitch / FOV match real LP1"
NEEDS = "lp1 104"
TAGS = ("camera", "lp1")
START = (1849.0, -17447.2, 7402.0)  # s104 start (LP1's too), flat and open

# real LP1 (LP1q, 2026-11-08, work\scratch\optic\lp1cam.py / lp1pitch.py): uHm00 view 1 = 360 360 300 80 185
LP1_FOOT = {"height": 185.0, "back": 385.0, "side": 0.0, "pitch": 0.0, "fov": 50.0}
LP1_DOWN45 = {"height": 457.3, "back": 272.2, "pitch": -45.0}     # LP1 at its pitch limit (sight poked to -50)
LP1_VS05 = {"height": 440.0, "back": 985.0, "fov": 50.0}          # uVs05 view 1 (960 960 300 100 440) in LP1's solver
LP1_AIM_FOV = 25.0                                                 # machine gun zoom step 2x: 50 / 2, camera in place
COMBINED_FOOT = {"height": 165.0, "back": 345.0, "side": -75.0, "fov": 45.0}  # LP2's own (FOV game default)
TOL_CM, TOL_DEG = 2.0, 0.5


def geo(s):
    """camera relative to your character's feet, in the view's frame (paused: one consistent frame)"""
    s.pause()
    try:
        time.sleep(0.1)
        cam = s.call("read", "camera")
        pp = s.call("read", "player")["pos"]
    finally:
        s.resume()
    cp, ct = cam["pos"], cam["target"]
    dx, dz = cp[0] - pp[0], cp[2] - pp[2]
    tx, tz = ct[0] - cp[0], ct[2] - cp[2]
    th = math.hypot(tx, tz)
    return {"height": cp[1] - pp[1], "back": -(dx * tx + dz * tz) / th, "side": (dx * tz - dz * tx) / th,
            "pitch": math.degrees(math.atan2(ct[1] - cp[1], th)), "fov": float(cam["fov"]),
            "yaw": math.degrees(math.atan2(tx, tz))}


def near(g, want, keys=None):
    bad = {}
    for k, v in want.items():
        if keys and k not in keys:
            continue
        tol = TOL_DEG if k in ("pitch", "fov") else TOL_CM
        if abs(g[k] - v) > tol:
            bad[k] = (round(g[k], 2), v)
    return bad


def behind(s):
    for _ in range(2):  # LP1 event op 0x1E path: camera behind you, level (twice: it uses the last body matrix)
        s.call("mission", "tut", "camreset", "1")
        s.sleep(0.4)


def zoom(s):  # LP2's zoom in (Z): normal -> aim -> normal
    s.write("dev.keys2", 1, undo=False)
    s.sleep(0.15)
    s.write("dev.keys2", 0, undo=False)
    s.sleep(1.3)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    s.cleanups.append(lambda: s.write("dev.turnY", 0, undo=False))
    s.write("ini:Camera.FOV", 0)
    s.write("feel.fovVS", 0)
    s.write("feel.firstPerson", 0)

    # Combined (style 0): LP2's camera, untouched
    s.write("feel.lp1CamStyle", 0)
    s.teleport(*START, settle=1.0)
    behind(s)
    g = geo(s)
    s.number("combined_height", g["height"], " cm")
    s.number("combined_back", g["back"], " cm")
    s.check("Combined: LP2's camera (165 up, 345 back, 75 to the side, FOV 45)", not near(g, COMBINED_FOOT),
            off=near(g, COMBINED_FOOT))
    s.check("Combined: LP1 style not applied", s.read("lp1cam.on") == 0)

    # LP1 style on foot, standing
    s.write("feel.lp1CamStyle", 1)
    s.sleep(0.5)
    behind(s)
    g = geo(s)
    for k in ("height", "back", "side", "pitch", "fov"):
        s.number("lp1_stand_" + k, g[k])
    s.check("LP1 style standing = LP1 (185 up, 385 back, centred, level, FOV 50)", not near(g, LP1_FOOT),
            off=near(g, LP1_FOOT))
    s.check("LP1 style applied on foot (lp1cam.on 1)", s.read("lp1cam.on") == 1)

    # running: rigid follow (LP1: 385 / 185 every sample)
    s.write("dev.keys", 1, undo=False)
    s.sleep(1.0)
    worst = {}
    for _ in range(3):
        b = near(geo(s), LP1_FOOT, ("height", "back", "side"))
        worst.update(b)
        s.sleep(0.25)
    s.write("dev.keys", 0, undo=False)
    s.check("LP1 style running: same place behind you (no lag)", not worst, off=worst)

    # aim: LP1 zooms the FOV (2x) and leaves the camera where it is
    g0 = geo(s)
    zoom(s)
    g = geo(s)
    s.number("lp1_aim_fov", g["fov"], " deg")
    want = {"height": 185.0, "back": 385.0, "side": 0.0, "fov": LP1_AIM_FOV}
    s.check("LP1 style aiming: FOV 25, camera in place", not near(g, want, ("back", "side", "fov")),
            off=near(g, want, ("back", "side", "fov")))
    zoom(s)
    g1 = geo(s)
    turn = max(abs((g["yaw"] - g0["yaw"] + 180) % 360 - 180), abs((g1["yaw"] - g0["yaw"] + 180) % 360 - 180))
    s.number("lp1_zoom_turn", turn, " deg")
    s.check("LP1 style: zooming in and out never turns the view", turn < TOL_DEG and abs(g1["pitch"] - g0["pitch"]) < TOL_DEG,
            turn=round(turn, 2), pitch=(round(g0["pitch"], 2), round(g1["pitch"], 2)))

    # FOV setting on top: a FOV you set wins over LP1's 50
    s.write("ini:Camera.FOV", 70)
    s.sleep(0.8)
    f = geo(s)["fov"]
    s.check("LP1 style + FIELD OF VIEW 70 = 70", abs(f - 70.0) < TOL_DEG, fov=f)
    s.write("ini:Camera.FOV", 0)
    s.sleep(0.8)

    # Vital Suit: board a uVs05 (LP1's uVs05 table: 985 back, 440 up, FOV 50)
    r = s.ok("spawn", "uVs05")
    s.cleanups.append(lambda: s.call("warp", "lp1", "104"))  # leaves the VS
    x, _, z = [float(v) for v in r["new"].split(" at ")[1].split()[:3]]
    p = s.pos()
    dx, dz = x - p[0], z - p[2]
    d = math.hypot(dx, dz)
    s.teleport(x - dx / d * 160, p[1], z - dz / d * 160, settle=1.0)
    s.write("dev.keys", 128, undo=False)
    s.sleep(1.2)
    s.write("dev.keys", 0, undo=False)
    s.wait("lp1cam.on", "==", 2, timeout=8)
    s.sleep(7.0)  # LP2's boarding camera move (ChangePos) and FOV drift take ~4.5 s
    g = geo(s)
    s.number("lp1_vs_height", g["height"], " cm")
    s.number("lp1_vs_back", g["back"], " cm")
    s.number("lp1_vs_pitch", g["pitch"], " deg")
    s.check("LP1 style in uVs05 = LP1's VS camera (440 up, 985 back, FOV 50)",
            not near(g, dict(LP1_VS05, pitch=0.0), ("height", "back", "fov")),
            off=near(g, LP1_VS05, ("height", "back", "fov")))
    s.write("feel.lp1CamStyle", 0)
    s.sleep(3.0)
    g = geo(s)
    s.check("Combined in uVs05: LP2's VS camera (1100 back, 430 up, FOV 32)",
            abs(g["back"] - 1100) < TOL_CM and abs(g["height"] - 430) < TOL_CM and abs(g["fov"] - 32) < TOL_DEG,
            back=round(g["back"], 1), height=round(g["height"], 1), fov=g["fov"])

    # pitch (on foot again, fresh stage start: the camera level)
    s.warp("lp1 104")
    s.party(False)
    s.write("feel.lp1CamStyle", 1)
    # pitch: LP1's limit 45 down, rigid orbit of radius 385 about the 185 cm pivot
    s.teleport(*START, settle=1.0)
    behind(s)
    s.write("dev.turnY", 80, undo=False)
    s.sleep(2.0)
    s.write("dev.turnY", 0, undo=False)
    s.sleep(0.3)
    g = geo(s)
    s.number("lp1_down_pitch", g["pitch"], " deg")
    s.number("lp1_down_height", g["height"], " cm")
    s.check("LP1 style looking down: LP1's 45 deg limit and orbit (457 up, 272 back), FOV still 50",
            not near(g, dict(LP1_DOWN45, fov=50.0)), off=near(g, dict(LP1_DOWN45, fov=50.0)))
    s.write("feel.lp1CamStyle", 0)
