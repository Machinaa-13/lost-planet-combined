"""Visor2 (2026-11-06, Chris: "a lot of bobbing ... FPS and TPS FOV depending on what you are on"): first person on the
s104 start. (1) Frame-exact (time step, 1/120 s): running and sprinting straight, the eye relative to your character
moves less than the thresholds below; the head joint itself (what Visor's eye followed) is recorded for comparison.
(2) FOV per mode: third person on foot = [Camera] FOV, first person = FOVFirstPerson, in a Vital Suit = FOVVitalSuit;
boarding eases to the VS value with no overshoot (LP2's own 4.5 s FOV drift doesn't show). Personal settings only."""
import math
import time

NAME = "first person: steady eye while running, FOV per mode"
NEEDS = "lp1 104"
TAGS = ("camera", "feel", "firstperson")
START = (1849.5, -17447.2, 7404.7)  # s104 start, flat (move_run.py)
EYE_PP_MAX = 4.0      # cm, eye - position peak-to-peak per axis over 1 s (Visor's head-following eye: 6-14 cm)
EYE_STEP_MAX = 0.5    # cm, largest eye move relative to your character in one 1/120 s frame (Visor's: 0.75-1.5)


def call(s, cmd, *args):
    """s.call with a retry for a missing pipe (seen 2026-11-06 between rapid door calls while time-stepping)"""
    t0 = time.time()
    while True:
        try:
            return s.call(cmd, *args)
        except Exception as e:  # noqa: BLE001
            if "no door" not in str(e) or time.time() - t0 > 3:
                raise
            time.sleep(0.05)


def rd(s, target):
    r = call(s, "read", target)
    if not r.get("ok"):
        raise RuntimeError("read %s: %s" % (target, r.get("error")))
    return r.get("value", r)


def leg(s, keys, frames=120):
    s.teleport(*START, settle=1.0)
    s.write("dev.keys", keys, undo=False)
    s.sleep(1.5)
    s.pause()
    eye, head, rel = [], [], []
    try:
        for _ in range(frames):
            call(s, "time", "step", 1, 0.25)
            eye.append(rd(s, "fp.eyeRel"))
            head.append(rd(s, "fp.headRel"))
            c = call(s, "read", "camera")["pos"]
            p = call(s, "read", "player")["pos"]
            rel.append([c[i] - p[i] for i in range(3)])
    finally:
        s.resume()
        s.write("dev.keys", 0, undo=False)
    s.sleep(0.5)
    pp = lambda rows, k: max(r[k] for r in rows) - min(r[k] for r in rows)  # noqa: E731
    step = max(math.dist(rel[k], rel[k - 1]) for k in range(1, len(rel)))
    return {"eye_pp": [pp(eye, k) for k in range(3)], "head_pp": [pp(head, k) for k in range(3)], "step": step,
            "state": rd(s, "fp.state")}


def fov(s):
    return float(call(s, "read", "camera")["fov"])


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    # defaults for the steady eye, explicit FOVs per mode
    s.write("feel.fpBob", 0.15)
    s.write("feel.fpSteady", 0.18)
    s.write("ini:Camera.FOV", 70)
    s.write("feel.fpFov", 90)
    s.write("feel.fovVS", 80)
    s.write("feel.firstPerson", 1)
    s.wait("fp.weight", ">=", 1, timeout=5)

    for name, keys in (("run", 1), ("sprint", 3)):
        r = leg(s, keys)
        s.number(name + "_eye_side_pp", r["eye_pp"][0], " cm")
        s.number(name + "_eye_up_pp", r["eye_pp"][1], " cm")
        s.number(name + "_head_side_pp", r["head_pp"][0], " cm")
        s.number(name + "_head_up_pp", r["head_pp"][1], " cm")
        s.number(name + "_eye_step_max", r["step"], " cm")
        s.check(name + ": stayed in first person", r["state"] == 1, state=r["state"])
        s.check(name + ": eye steady (peak-to-peak per axis)", max(r["eye_pp"]) < EYE_PP_MAX,
                eye=r["eye_pp"], head=r["head_pp"], want="< %.1f cm" % EYE_PP_MAX)
        s.check(name + ": no eye jump between frames", r["step"] < EYE_STEP_MAX, step=r["step"],
                want="< %.1f cm" % EYE_STEP_MAX)

    # FOV per mode
    s.teleport(*START, settle=1.0)
    s.sleep(0.5)
    f_fp = fov(s)
    s.write("feel.firstPerson", 0)
    s.wait("fp.weight", "<=", 0, timeout=5)
    s.sleep(0.5)
    f_tp = fov(s)
    s.check("third person on foot = FOV", abs(f_tp - 70) < 0.5, fov=f_tp, want=70)
    s.check("first person = FOVFirstPerson", abs(f_fp - 90) < 0.5, fov=f_fp, want=90)
    s.write("feel.firstPerson", 1)
    s.wait("fp.weight", ">=", 1, timeout=5)
    # board a VS spawned ahead (dev.keys 128 = Q held)
    r = s.ok("spawn", "uVs05")
    s.cleanups.append(lambda: s.call("warp", "lp1", "104"))  # leaves the VS
    x, _, z = [float(v) for v in r["new"].split(" at ")[1].split()[:3]]
    p = s.pos()
    dx, dz = x - p[0], z - p[2]
    d = math.hypot(dx, dz)
    s.teleport(x - dx / d * 160, p[1], z - dz / d * 160, settle=1.0)
    seen = []
    s.write("dev.keys", 128, undo=False)
    t_end = time.time() + 1.2
    while time.time() < t_end:
        seen.append(fov(s))
    s.write("dev.keys", 0, undo=False)
    t_end = time.time() + 6.0
    while time.time() < t_end:
        seen.append(fov(s))
        time.sleep(0.02)
    mode = rd(s, "fov.mode")
    f_vs = fov(s)
    # door reads come from the pipe thread and can land inside the camera update (the game's own value for a moment):
    # take the 2nd highest as the peak
    peak = sorted(seen)[-2] if len(seen) > 2 else max(seen)
    s.number("fov_tp", f_tp, " deg")
    s.number("fov_fp", f_fp, " deg")
    s.number("fov_vs", f_vs, " deg")
    s.number("fov_boarding_peak", peak, " deg")
    s.check("in the Vital Suit (fov.mode 2)", mode == 2, mode=mode)
    s.check("Vital Suit = FOVVitalSuit", abs(f_vs - 80) < 0.5, fov=f_vs, want=80)
    s.check("boarding: no overshoot past the VS / first-person values", peak < 90 + 1.0, peak=peak, want="< 91")
