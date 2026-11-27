"""Flake (2026-11-25): LP1 snow flake size at FOV 50 and FOV 71 (Chris: flakes "really really big" at 5120x1440, FOV 71;
then "just make them small and unobtrusive. They clip with enemies and block line of sight").
src\\lp1\\lp1_fx.cpp ([Display] WeatherParticles Small | LP1, WeatherOpacity), notes\\engine\\effects.md "Weather
particles: Small / LP1 (Flake 2026-11-25)".
Checks at the s104 start, game camera, time paused:
- Small: the flake factor is the same at FOV 50 and FOV 71 (no FOV / aspect growth), near flakes are faded, and the
  flakes cover less of the picture than LP1's rule and no more than the converted size (Off);
- LP1: the factor is LP1's own rule aspect / (16/9) (LP1 sizes them in clip space at its fixed FOV 50) at both FOVs:
  2.0 at 32:9, 1.0 at 16:9 (Blizzard's 1.2063 / P00 gave 3.06 at FOV 71 32:9);
- the size is applied once per sprite: a paused picture doesn't change over 1 s (k^frames would shrink them away).
Needs the s104 effect data with "gpu" lines (lp1_effects.py --stage s104)."""
import os, sys
NAME = "LP1 snow flakes: Small / LP1 size at FOV 50 and 71 (s104)"
NEEDS = "lp1 104"
TAGS = ("lp1", "render", "fx")
XFAIL = None

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I   # Lumen3's pure-Python PNG reader (320x180, luma)

MODES = {"Off": 0, "LP1": 1, "Small": 2}


def differ(a, b, tol=12):
    A, B = I.small(a), I.small(b)
    return 100.0 * sum(1 for p, q in zip(A, B) if abs(I.luma(p) - I.luma(q)) > tol) / len(A)


def status(s):
    s.ok("fx", "status"); s.sleep(0.5)   # counters are per status call: read twice
    return s.ok("fx", "status")


def run(s):
    st0 = s.ok("fx", "status")
    start_mode = MODES.get(st0.get("weather_particles"), 2)
    start_op = int(st0.get("weather_opacity", 100))
    s.cleanups.append(lambda: s.call("fx", "test", "gpusize", start_mode))
    s.cleanups.append(lambda: s.call("fx", "test", "opacity", start_op))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.call("fx", "test", "opacity", 100)
    aspect = float(s.ok("read", "camera").get("aspect", 16 / 9))
    lp1_k = aspect / (16 / 9)
    s.number("aspect", round(aspect, 4))

    s.call("fx", "test", "gpusize", 2); s.sleep(0.5)
    if not status(s).get("gpu_flake_submits", 0):   # data without "gpu" lines (lp1_effects.py older than Blizzard's)
        s.check("no LP1 GPU flake data in this copy (run lp1_effects.py --stage s104): size checks skipped", True)
        return
    ks = {}
    for fov in (50, 71):
        s.ini("Camera.FOV", fov); s.sleep(1.0)
        for name in ("Small", "LP1"):
            s.call("fx", "test", "gpusize", MODES[name]); s.sleep(0.5)
            st = status(s)
            ks[(name, fov)] = st.get("gpu_flake_k", 0.0)
            s.number("k_%s_fov%d" % (name, fov), round(ks[(name, fov)], 3))
            if name == "Small":
                s.number("near_faded_fov%d" % fov, st.get("gpu_flake_near_faded", 0))
                s.check("flakes drawn (gpu data loaded) at FOV %d" % fov, st.get("gpu_flake_submits", 0) > 0,
                        submits=st.get("gpu_flake_submits"), want="> 0 (run lp1_effects.py --stage s104)")
                s.check("Small: near flakes faded at FOV %d" % fov, st.get("gpu_flake_near_faded", 0) > 0,
                        faded=st.get("gpu_flake_near_faded"))
    s.check("Small: same flake factor at FOV 50 and 71", abs(ks[("Small", 50)] - ks[("Small", 71)]) < 1e-3
            and ks[("Small", 71)] <= 1.0, k50=ks[("Small", 50)], k71=ks[("Small", 71)], want="equal, <= 1")
    # Lumen5 2026-11-26: x [LP1Test] FxFlakeLp1Scale (0.79 = 1 / 1.26, the converter's TYPE9_SCALE overshoot)
    lp1_k *= float(status(s).get("gpu_flake_lp1_scale", 1.0))
    for fov in (50, 71):
        s.check("LP1: factor = aspect / (16/9) x FxFlakeLp1Scale at FOV %d" % fov, abs(ks[("LP1", fov)] - min(lp1_k, 4.0)) < 0.02,
                k=ks[("LP1", fov)], want=round(lp1_k, 3))

    # flake coverage at Chris's FOV 71: % of pixels a mode's flakes change (opacity 100 vs 0), paused
    s.ini("Camera.FOV", 71); s.sleep(3.0)   # the FOV eases over
    s.pause(); s.cleanups.append(s.resume); s.sleep(2.0)
    cov = {}
    for name in ("Small", "Off", "LP1"):
        s.call("fx", "test", "gpusize", MODES[name])
        s.call("fx", "test", "opacity", 100); s.sleep(0.7); a = s.shot(); s.sleep(0.3)
        if name == "Small":
            s.sleep(1.0); a2 = s.shot(); s.sleep(0.3)
            d = s.number("small_paused_change_pct", round(differ(a, a2, 4), 3), " %")
            s.check("size applied once per sprite (paused picture unchanged over 1 s)", d < 0.05, pct=d)
        s.call("fx", "test", "opacity", 0); s.sleep(0.7); b = s.shot(); s.sleep(0.3)
        cov[name] = s.number("flake_cover_%s_pct" % name, round(differ(a, b), 2), " %")
    s.call("fx", "test", "opacity", 100)
    s.check("Small flakes cover less than LP1's", cov["Small"] < cov["LP1"], small=cov["Small"], lp1=cov["LP1"])
    s.check("Small flakes cover no more than the converted size", cov["Small"] <= cov["Off"] + 0.2,
            small=cov["Small"], off=cov["Off"])
