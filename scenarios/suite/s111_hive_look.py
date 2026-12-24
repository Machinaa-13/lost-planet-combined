r"""Hive3 2026-11-26 (s111-VI rows, Retour #2): the hive's scenery lit as LP1 lights it.
Real LP1 (door pokes, LP1r): s111's three point lights light units only, never the scenery; LP1 draws s111_s's near
LOD set up close (the boss chamber at LP1's x3.0 / x3.5 lightmap scale, deep nest holes); LP2 drew its far set.
stage_mod for s111: no point-light bake, per-material LP1 lightmaps, s111_s near set only; lp1_look's s111 fit refitted
(notes\lp1-look.md "s111 hive look (Hive3)").
Checks, LP1Filter on with the full LP1 look (FilterGamma = FilterSaturation = 1), HUD and partners off:
  - the copy's s111_s.mod holds no far-LOD (0x0E) mesh;
  - at 5 of the fit's matched views (boss chamber cp2 / s0 / boss_uAk40, b07 chamber ceiling, b05 sac): mean luma within
    max(8, 15 %) of the fit's offline prediction for at least 4, and within max(10, 20 %) of real LP1 for at least 4;
  - the chamber reads brown / olive like LP1's, not pink: green - blue >= 6 levels at cp2, s0 and boss_uAk40
    (LP1 19 / 21 / 16; main before the fix -5..+9).
Lumen8 2026-11-29: s111's look adapts its exposure per view as LP1 does (lp1_look.txt "adapt"): the fit's prediction
(made at the fixed exposure) is checked with the adaptation off (door "interior adapt off"), real LP1 and the colours with
it on; and the dark view (b07) gets more exposure than the bright chamber (cp2), as LP1's measured adapted luminance."""
# Hive3 2026-11-26
import json, os, struct, sys
NAME = "s111 hive scenery lit as LP1 (no point-light bake, LP1 material lightmaps, near LOD, refitted look)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "hivelook")
XFAIL = None

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
# the tree this scenario came from (a worktree / the train's staged tree), else the main checkout
PORT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
if not os.path.exists(os.path.join(PORT, "lp1_look_fit.json")):
    PORT = os.path.join(ROOT, "work", "lp1-port")
sys.path.insert(0, PORT)
FIT = os.path.join(PORT, "lp1_look_fit.json")
VIEWS = ("cp2", "s0", "boss_uAk40", "b07", "b05")


def far_lod_meshes(copy):
    p = os.path.join(ROOT, "game", copy, "nativePC", "lpc", "scr", "stage1", "s111", "s111_s.mod")
    import lp1_mod
    m = lp1_mod.Lp2Model(open(p, "rb").read())
    return sum(1 for me in m.meshes if (me["packed"] >> 24) == 0x0E)


def run(s):
    import lp1_lookimg as I
    fit = json.load(open(FIT))["s111"]
    ref = fit.get("ref") or {}
    try:
        n = far_lod_meshes(s.copy)
        s.check("s111_s: no far-LOD (0x0E) meshes in the converted model", n == 0, far_meshes=n)
    except (OSError, struct.error) as e:
        s.check("s111_s.mod readable in the copy", False, error=str(e))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.write("shot.hideHud", 1)
    st0 = s.ok("interior")   # Lumen8 2026-11-29: the copy's own look goes back explicitly (smoke copies carry Chris's 0.4 / 0.1)
    g0, f0, l0 = st0.get("filter_gamma", 0.75), st0.get("filter_saturation", 0.5), st0.get("lp1filter", 1)
    s.cleanups.append(lambda: s.call("interior", "reload"))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.LP1Filter", "%g" % l0))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterSaturation", "%g" % f0))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterGamma", "%g" % g0))
    s.ini("LP1Look.LP1Filter", 1)
    s.ini("LP1Look.FilterGamma", 1)
    s.ini("LP1Look.FilterSaturation", 1)
    s.ok("interior", "force", "off")
    s.ok("interior", "reload")
    for _ in range(30):   # Lumen8 2026-11-29: until the full look is live (the DLL re-reads these keys every 10 s)
        s.sleep(0.5)
        if s.ok("interior").get("filter_gamma") == 1 and s.ok("interior").get("filter_saturation") == 1:
            break
    s.sleep(1.0)
    st = s.ok("interior")
    s.check("s111 LP1 look loaded and active", st.get("look_active") and st.get("stage") == "s111", why=st.get("why"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.ok("freecam", "on")
    got, fixed, lum = {}, {}, {}
    s.cleanups.append(lambda: s.call("interior", "adapt", "ini"))
    for v in VIEWS:
        r = ref.get(v)
        if not r:
            s.check("fit has a ref for %s" % v, False)
            continue
        if r.get("player"):   # Doors1 2026-12-23: our player where LP1's stood in the reference picture (as lp1_look_match)
            s.ok("freecam", "off"); s.teleport(*r["player"], settle=5.0); s.ok("freecam", "on")
        s.ok("freecam", "pose", *r["pose"])
        for adapt in ("off", "on"):   # Lumen8 2026-11-29: fixed exposure (the fit's input) / LP1's per-view exposure
            s.ok("interior", "adapt", adapt)   # a door override: the ini re-read (every 10 s) keeps it
            s.check("interior adapt %s took" % adapt, bool(s.ok("interior").get("adapt")) == (adapt == "on"))
            s.sleep(2.5)   # shot file names are per second: views >= 2.5 s apart; adaptation settles (tau 0.5 s)
            f = s.shot()
            for _ in range(40):   # the shot is written a moment later
                if os.path.exists(f) and os.path.getsize(f) > 0:
                    break
                s.sleep(0.1)
            s.sleep(0.3)
            m = I.metrics(I.small(f))
            (fixed if adapt == "off" else got)[v] = m
            if adapt == "on":
                lum[v] = s.ok("interior").get("exposure_lum")
        s.number("%s_luma" % v, m["luma"])
        s.number("%s_lp1_luma" % v, r["luma"])
    # Lumen20 2026-12-08: a paired fit (fitpair.py: identity curves + LP1's adapt line, inside_fit method "paired") and
    # its preds (predchk.py: stage-start identity shots, adaptation on) are made WITH the per-view exposure: check them
    # against the shots with it on. The older CDF fits were made at the fixed exposure (Lumen8).
    paired = (fit.get("inside_fit") or {}).get("method") == "paired"
    if paired:
        fixed = got
    pred_ok = [v for v in fixed if abs(fixed[v]["luma"] - ref[v]["pred_luma"]) <= max(8.0, 0.15 * ref[v]["pred_luma"])]
    lp1_ok = [v for v in got if abs(got[v]["luma"] - ref[v]["luma"]) <= max(10.0, 0.20 * ref[v]["luma"])]
    s.check(">= 4 of 5 views at the fit's prediction (+-15 %% / 8), %s" % ("per-view exposure (paired fit)" if paired
            else "fixed exposure"), len(pred_ok) >= 4,
            off=[v for v in fixed if v not in pred_ok], luma={v: fixed[v]["luma"] for v in fixed},
            pred={v: ref[v]["pred_luma"] for v in got})
    s.check(">= 4 of 5 views within 20 % / 10 of real LP1 (per-view exposure on)", len(lp1_ok) >= 4,
            off=[v for v in got if v not in lp1_ok], luma={v: got[v]["luma"] for v in got}, lp1={v: ref[v]["luma"] for v in got})
    if lum.get("b07") and lum.get("cp2"):   # Lumen8 2026-11-29: LP1 La b07 0.211 < cp2 0.248 (more exposure in the dark)
        s.number("exposure_b07", lum["b07"]); s.number("exposure_cp2", lum["cp2"])
        s.check("per-view exposure: the dark ceiling view (b07) gets more than the chamber (cp2), as in LP1",
                lum["b07"] > lum["cp2"] * 1.02, b07=lum["b07"], cp2=lum["cp2"])
    for v in ("cp2", "s0", "boss_uAk40"):
        if v in got:
            r, g, b = got[v]["rgb"]
            s.number("%s_green_minus_blue" % v, round(g - b, 1))
            s.check("%s: chamber brown / olive, not pink (G - B >= 6; LP1 %.0f)" % (v, ref[v]["rgb"][1] - ref[v]["rgb"][2]),
                    g - b >= 6, rgb=[round(x) for x in (r, g, b)])
