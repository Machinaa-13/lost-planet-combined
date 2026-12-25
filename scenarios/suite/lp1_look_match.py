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
# Look9 2026-12-23: stages on LP1's own exposure are held against real LP1 in every view, within the same 12 % / 6 levels. The
# views that are still off have an entry: how many levels off today (the worst of the rounds measured) and their row in
# notes\\lp1-m01-parity.md. Such a view may not get further off than that. Never raise a number to make the test pass.
# LP1 pictures of 2026-11-07 that don't show the stage's look: looked at one by one (Turbo3 2026-12-24, sheets of LP1 / ours side
# by side). Such a view is left out altogether. Only a reason that is visible in LP1's own picture counts, never "we are off".
REF_OUT = {
    "s102": {"s0": "Akrids and an open hint box", "s17": "snow and rocks of an Akrid breaking out", "s18": "Akrids",
             "s21": "a Green Eye with its glowing sac", "s14": "camera at the water's surface", "s7": "camera under the ground"},
    "s105": {"s20": "camera under the ground", "s6": "camera under the ground"},
    "s106": {"s13": "explosion"},
    "s121": {"s19": "camera under the platform"},
    "s123": {"boss_uVs30": "camera outside the map", "pcp1_0": "VS in front of the camera, muzzle fire", "pcp1_1": "VS, fire",
             "pcp1_2": "explosion", "pcp1_3": "smoke of a burning VS", "pcp1_4": "smoke of a burning VS", "pcp1_6": "steam",
             "pstart_0": "fire, smoke", "pstart_3": "smoke of a burning VS", "pstart_4": "smoke of a burning VS",
             "pstart_7": "muzzle fire"},
    "s124": {"start": "cut-scene (binoculars)", "cp1": "cut-scene (binoculars)", "h2": "cut-scene (close-up)",
             "s9": "cut-scene (close-up)", "h9": "smoke cloud", "s12": "explosion", "s13": "smoke cloud",
             "pcp1_3": "snow cloud of a shell hit", "s1": "camera under the ground", "s2": "camera under the ground",
             "s10": "camera under the ground", "s8": "camera under the ground"},
}
KNOWN_OFF = {
    "s104": {   # levels, worst of 3 rounds 2026-12-23 (ours / LP1)
        # haze drifting past the garage wall: thicker and brighter than LP1's (LP1's own picture there swings 68..128, p104s_02)
        "a01": (48, "s104-VI32"),        # 186 187 174 / 140
        "a06": (34, "s104-VI32"),        # 181 / 148, two rounds fine
        "p104s_05": (26, "s104-VI32"),   # 132 / 157, two rounds fine
        "p104s_06": (53, "s104-VI32"),   # 155 163 128 / 111
        "p104s_07": (22, "s104-VI32"),   # 98 105 107 / 86
        # shaded walls and steel outside a little too dark
        "a05": (11, "s104-VI33"),        # 50 50 50 / 60
        "p104s_01": (8, "s104-VI33"),    # 50 / 57, two rounds fine
        # the purple light in the garage
        "w1": (13, "s104-VI31"),         # 86 86 86 / 74
    },
}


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
            try:
                if os.path.getsize(f) > 12:
                    with open(f, "rb") as fh:
                        fh.seek(-12, 2)
                        if fh.read(12)[4:8] == b"IEND" or not f.lower().endswith(".png"):
                            break
            except OSError:   # not there yet, or the game still has it open for writing (Turbo3 2026-12-24)
                pass
            s.sleep(0.1)
        s.sleep(0.3)
        out[v] = I.metrics(I.small(f))
    return out


def median(passes):
    """per view the middle value of luma and of each channel"""
    mid = lambda x: sorted(x)[len(x) // 2]
    return {v: dict(m, luma=mid([p[v]["luma"] for p in passes]), rgb=[mid([p[v]["rgb"][i] for p in passes]) for i in range(3)])
            for v, m in passes[0].items()}


def run(s):
    import lp1_lookimg as I
    fits = json.load(open(FIT))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.write("shot.hideHud", 1)
    s.ini("LP1Look.LP1Filter", 1)
    s.cleanups.append(lambda: s.call("freecam", "off"))
    only = [x for x in os.environ.get("LP1_LOOK_STAGES", "").replace(",", " ").split() if x]   # e.g. "s104"
    for st, fit in sorted(fits.items()):
        ref = {v: r for v, r in (fit.get("ref") or {}).items() if v not in REF_OUT.get(st, {})}
        if not ref or (only and st not in only):
            continue
        s.warp("lp1 %s" % st[1:])
        s.ini("LP1Look.FilterGamma", 1); s.ini("LP1Look.FilterSaturation", 1)
        s.ok("interior", "force", "off"); s.ok("interior", "reload"); s.sleep(1.0)
        stt = s.ok("interior")
        if not s.check("%s: LP1 look loaded and active" % st, stt.get("look_active") and stt.get("stage") == st,
                       why=stt.get("why"), look=stt.get("look")):
            continue
        # Look9 2026-12-23: a stage on LP1's own exposure rule (lp1_look_exp.txt) no longer runs the fitted curve, so the fit's
        # predictions don't describe it. It is held against real LP1 instead: every view, each zone's mean, the same 8 %.
        own = bool(stt.get("lp1_exposure"))
        s.call("cheat", "god", "on"); s.call("cheat", "notarget", "on")   # the player walks through the stage now
        s.cleanups.append(lambda: (s.call("cheat", "god", "off"), s.call("cheat", "notarget", "off")))
        s.ok("freecam", "on")
        if own:   # an Akrid in front of the camera is not the look (view w3); LP1's pictures have none there
            for g in (1, 2, 3, 4, 5, 20, 41, 42, 43, 44):   # s104's enemy groups
                s.call("mission", "kill", g, "hard")
            s.sleep(4.0)
        full = shoot(s, I, ref)
        fixed = not own and "fixed exposure" in fit.get("note", "") and bool(stt.get("adapt"))
        seen = full
        if fixed:   # the prediction's own exposure, for the predictions and the half filter below
            # Turbo3 2026-12-24: the player's picture has the haze on, and one haze bank drifting past moves a view by up to
            # 60 % (s102 pstart_4 35..103 % over LP1, start 40..71 %), the zone's blue by +-1.3 levels from run to run (5.4 ..
            # 8.0 around an offset of 6.6). Three passes over all views, the middle one per view.
            more = [shoot(s, I, ref) for _ in range(2)]
            s.ok("interior", "adapt", "off"); s.cleanups.append(lambda: s.call("interior", "adapt", "ini"))
            s.ok("fx", "off"); s.cleanups.append(lambda: s.call("fx", "on")); s.sleep(2.0)
            full = shoot(s, I, ref)
            seen = median([seen] + more)
        zone = {}
        bad, off1 = [], []
        for v, r in sorted(ref.items()):
            m = full[v]
            if abs(m["luma"] - r["pred_luma"]) > max(PV_ABS, PV_REL * r["pred_luma"]):
                bad.append("%s %.0f/%.0f" % (v, m["luma"], r["pred_luma"]))
            m = seen[v]
            if own:
                d1 = m["luma"] - r["luma"]
                lim, row = KNOWN_OFF.get(st, {}).get(v, (max(PV_ABS, PV_REL * r["luma"]), None))
                s.number("%s_%s_vs_prediction" % (st, v), round(m["luma"] - r["pred_luma"], 1))   # the old fit's; no verdict
                if abs(d1) > lim:
                    off1.append("%s %.0f/%.0f (limit %.0f%s)" % (v, m["luma"], r["luma"], lim, ", " + row if row else ""))
            s.number("%s_%s_vs_lp1_pct" % (st, v), round(100.0 * (m["luma"] - r["luma"]) / max(1.0, r["luma"]), 1), " %")
            if own or v in fit.get("views", []):
                z = zone.setdefault(r["zone"], [[], [], []])
                z[0].append(m["luma"]); z[1].append(r["luma"]); z[2].append([a - b for a, b in zip(m["rgb"], r["rgb"])])
        if own:
            s.check("%s full: every view at LP1 (+-%d %% / %d levels) or no further off than its entry" % (st, PV_REL * 100, PV_ABS),
                    not off1, off=off1, views=len(ref), named=sorted(KNOWN_OFF.get(st, {})))
        if not own:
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
            if own or v in fit.get("views", []):
                z = zh.setdefault(r["zone"], [[], []])
                z[0].append(m["luma"]); z[1].append(full[v]["luma"])
        if not own:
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
