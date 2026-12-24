"""Lumen3 (2026-11-07): LP1's look on LP1 stages (src\\lp1\\lp1_interior.cpp + lpc\\<stage>\\env\\lp1_look.txt,
notes\\lp1-look.md "LP1's look everywhere"). For every stage in work\\lp1-port\\lp1_look_fit.json: warp, LP1Filter on,
the fit's matched free-camera views (HUD and partners off), screenshot, masked metrics (LP1's HUD areas left out).
  Full LP1 ([LP1Look] FilterGamma=1, FilterSaturation=1):
  - per view: at least 85 % of the views within 12 % (min 6 levels) of the fit's offline prediction (the pipeline
    works; snow effects vary between moments);
  - per stage and zone (inside / outside), over the views kept in the fit: mean luma within 8 % of real LP1 and each
    channel mean within 8 levels;
  - per view against real LP1: reported only (content differs in places: effects, local lighting, LP1's culling).
  Chris's setting (the fit's "shape": FilterGamma / FilterSaturation, look A = 0.75 / 0.5; env LP1_LOOK_STAGES=s104
  limits the run to those stages):
  - per view: the same share against the half-filter prediction; per zone: mean luma within 5 % of the full filter's
    (brightness kept).
  Turbo3 2026-12-24: the fits of 2026-11-07 (s102, s105, s106, s121, s123, s124) predict the picture at a FIXED exposure and
  without our weather around the player (11-24). Since 11-29 these stages also run LP1's auto exposure at half strength
  (lp1_look.py ADAPT_STRENGTH_DEFAULT), which darkens bright views and brightens dark ones: 24 of s102's 33 views "missed" a
  prediction that never described them. Under its own conditions (door `interior adapt off`, `fx off`) s102's town
  start is within 5 levels of it (48 / 47, 46 / 44, 64 / 64). The predictions are checked that way, with the same limits;
  the zone means against LP1 use the picture the player sees.
And [LP1Look] LP1Filter=0 gives back the exposure and curves of the 2026-11-06 look (status: look_active 0)."""
import json, os, sys
NAME = "LP1 look matches real LP1 (matched views, s223 / s104 / s111 ...)"
NEEDS = None
TAGS = ("lp1", "render", "look", "slow")
# Turbo2 2026-12-03 (lead): 1,942 s in train 20261202-154834 (and 1,924 s again as its retry): nightly full runs only,
# never in a train smoke (merge/train.py nightly_filter); run it yourself with run.py --only lp1_look_match
NIGHTLY_ONLY = True
XFAIL = None

PORT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))   # this tree's
sys.path.insert(0, PORT)   # (it read the main checkout's fit, so a branch's own values were never tested; Doors1 2026-12-23)
FIT = os.path.join(PORT, "lp1_look_fit.json")
# per view, game vs the fit's offline prediction: LP1's snow / blizzard effects differ from one moment to the next
# (s104 a01 / a06 swing 15-25 % between runs), so the per-view check is a share, the zone means are the strict part
PV_REL, PV_ABS, PV_SHARE = 0.12, 6.0, 0.85


def shoot(s, I, ref):
    out = {}
    at = None
    # Doors1 2026-12-23: our player stands where LP1's stood in the reference picture ("player"): both games switch scenery
    # effects by the distance to the game camera and keep the weather around it (notes\\lp1-look.md, last section)
    for v, r in sorted(ref.items(), key=lambda x: (str(x[1].get("player")), x[0])):
        if r.get("player") and r["player"] != at:
            at = r["player"]
            s.ok("freecam", "off"); s.teleport(*at, settle=5.0); s.ok("freecam", "on")
        s.ok("freecam", "pose", *[round(x) for x in r["pose"][:6]], r["pose"][6] if len(r["pose"]) > 6 else 50)
        s.sleep(2.5)
        f = s.shot()
        for _ in range(200):   # the shot is written a moment later (file names are per second: views >= 2.5 s apart)
            # Lumen10 2026-12-02: wait for the whole PNG (IEND at the end), not just a non-empty file: a half-written
            # 5120 x 1440 shot made lp1_lookimg fail with "unpack requires a buffer of 8 bytes"
            if os.path.exists(f) and os.path.getsize(f) > 12:
                with open(f, "rb") as fh:
                    fh.seek(-12, 2)
                    if fh.read(12)[4:8] == b"IEND" or not f.lower().endswith(".png"):
                        break
            s.sleep(0.1)
        s.sleep(0.3)
        out[v] = I.metrics(I.small(f))
    return out


def run(s):
    import lp1_lookimg as I
    fits = json.load(open(FIT))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.write("shot.hideHud", 1)
    s.ini("LP1Look.LP1Filter", 1)
    s.cleanups.append(lambda: s.call("freecam", "off"))
    only = [x for x in os.environ.get("LP1_LOOK_STAGES", "").replace(",", " ").split() if x]   # e.g. "s104"
    for st, fit in sorted(fits.items()):
        ref = fit.get("ref") or {}
        if not ref or (only and st not in only):
            continue
        s.warp("lp1 %s" % st[1:])
        s.ini("LP1Look.FilterGamma", 1); s.ini("LP1Look.FilterSaturation", 1)
        s.ok("interior", "force", "off"); s.ok("interior", "reload"); s.sleep(1.0)
        stt = s.ok("interior")
        if not s.check("%s: LP1 look loaded and active" % st, stt.get("look_active") and stt.get("stage") == st,
                       why=stt.get("why"), look=stt.get("look")):
            continue
        s.call("cheat", "god", "on"); s.call("cheat", "notarget", "on")   # the player walks through the stage now
        s.cleanups.append(lambda: (s.call("cheat", "god", "off"), s.call("cheat", "notarget", "off")))
        s.ok("freecam", "on")
        full = shoot(s, I, ref)
        fixed = "fixed exposure" in fit.get("note", "") and bool(stt.get("adapt"))
        seen = full
        if fixed:   # the prediction's own exposure, for the predictions and the half filter below
            s.ok("interior", "adapt", "off"); s.cleanups.append(lambda: s.call("interior", "adapt", "ini"))
            s.ok("fx", "off"); s.cleanups.append(lambda: s.call("fx", "on")); s.sleep(2.0)
            full = shoot(s, I, ref)
        zone = {}
        bad = []
        for v, r in sorted(ref.items()):
            m = full[v]
            if abs(m["luma"] - r["pred_luma"]) > max(PV_ABS, PV_REL * r["pred_luma"]):
                bad.append("%s %.0f/%.0f" % (v, m["luma"], r["pred_luma"]))
            m = seen[v]
            s.number("%s_%s_vs_lp1_pct" % (st, v), round(100.0 * (m["luma"] - r["luma"]) / max(1.0, r["luma"]), 1), " %")
            if v in fit.get("views", []):
                z = zone.setdefault(r["zone"], [[], [], []])
                z[0].append(m["luma"]); z[1].append(r["luma"]); z[2].append([a - b for a, b in zip(m["rgb"], r["rgb"])])
        s.check("%s full: >= %d %% of views at the fit prediction (+-%d %% / %d levels)" % (st, PV_SHARE * 100, PV_REL * 100, PV_ABS),
                len(bad) <= (1 - PV_SHARE) * len(ref), off=bad, views=len(ref))
        for zn, (g, l, d) in zone.items():
            gm, lm = sum(g) / len(g), sum(l) / len(l)
            dc = [sum(x[i] for x in d) / len(d) for i in range(3)]
            s.number("%s_%s_luma" % (st, zn), round(gm, 1)); s.number("%s_%s_lp1_luma" % (st, zn), round(lm, 1))
            s.check("%s %s full: mean luma within 8 %% of LP1 (%.1f vs %.1f)" % (st, zn, gm, lm), abs(gm - lm) <= 0.08 * lm,
                    game=round(gm, 1), lp1=round(lm, 1), views=len(g))
            s.check("%s %s full: channel means within 8 levels of LP1" % (st, zn), all(abs(x) <= 8 for x in dc),
                    drgb=[round(x, 1) for x in dc])
        # Chris's setting: the fit's "shape" (FilterGamma, FilterSaturation; look A 0.75 / 0.5 since 2026-11-07, older
        # fits 0.5 / 0.5), same brightness
        g, sat = fit.get("shape") or (0.5, 0.5)
        s.ini("LP1Look.FilterGamma", g); s.ini("LP1Look.FilterSaturation", sat); s.ok("interior", "reload"); s.sleep(1.0)
        half = shoot(s, I, ref)
        zh = {}
        bad = []
        for v, r in sorted(ref.items()):
            if r.get("half_luma") is None:
                continue
            m = half[v]
            if abs(m["luma"] - r["half_luma"]) > max(PV_ABS, PV_REL * r["half_luma"]):
                bad.append("%s %.0f/%.0f" % (v, m["luma"], r["half_luma"]))
            if v in fit.get("views", []):
                z = zh.setdefault(r["zone"], [[], []])
                z[0].append(m["luma"]); z[1].append(full[v]["luma"])
        s.check("%s half: >= %d %% of views at the prediction" % (st, PV_SHARE * 100), len(bad) <= (1 - PV_SHARE) * len(ref),
                off=bad, views=len(ref))
        for zn, (h, f) in zh.items():
            hm, fm = sum(h) / len(h), sum(f) / len(f)
            s.check("%s %s half: brightness kept (%.1f vs full %.1f)" % (st, zn, hm, fm), abs(hm - fm) <= 0.05 * fm,
                    half=round(hm, 1), full=round(fm, 1))
        if fixed:
            s.ok("interior", "adapt", "ini"); s.ok("fx", "on")
    # the switch
    s.ini("LP1Look.LP1Filter", 0); s.ok("interior", "reload"); s.sleep(1.0)
    off = s.ok("interior")
    s.check("LP1Filter=0: look off, exposure back", not off.get("look_active") and not off.get("exposure_fixed"),
            look_active=off.get("look_active"), exposure_fixed=off.get("exposure_fixed"))
    s.ini("LP1Look.LP1Filter", 1); s.ok("interior", "reload")
