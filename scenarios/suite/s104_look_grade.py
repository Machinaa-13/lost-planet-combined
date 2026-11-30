"""Lumen7 (2026-11-28): s104 outside uses LP1's own level correct (parity s104-VI01 / VI02 / VI08 / VI09: our camera
weather read as an even grey veil, LP1's as bright patches over crisp snow). Cause: the CDF look curve fitted on hazy
frames had a concave top (snow and haze squeezed into 180-200 levels), while LP1's uLevelCorrectFilter (s100env: gain
outWhite / inWhite = 1.2, then x^(1 / gamma), gamma 0.5 / 0.6 / 0.65) is convex there. lp1_look.py now writes the
outside curves as LP1's formula over a fitted pre curve ("lp1grade" in lp1_look_fit.json).
Checks at the s104 start, outside weight forced (interior force 0), full look (FilterGamma / FilterSaturation 1, put
back after): the live tone curves are LP1's shape: steep through the top (from x 0.42 to 0.57 the green curve rises by
more than 0.12; the old CDF curve rose 0.05 between 0.5 and 0.72), highlights at LP1's snow level (Lumen9: clipping like LP1's level correct; mids not clipped),
and red < green < blue in the mids (LP1's per-channel gamma).
Needs the s104 look data from lp1_look.py --stage s104."""
NAME = "s104 look: LP1's own level correct outside (convex top, per-channel gamma)"
NEEDS = "lp1 104"
TAGS = ("lp1", "render", "lookgrade")
XFAIL = None


def curves(s):
    st = s.ok("interior", "status")
    out = {}
    for line in st.get("curves", []):
        t = line.split()
        out[t[0]] = [float(x) for x in t[2:10]]
    return st, out


def run(s):
    st0 = s.ok("interior", "status")
    g0, f0 = st0.get("filter_gamma", 0.75), st0.get("filter_saturation", 0.5)
    s.cleanups.append(lambda: s.call("interior", "reload"))   # Lumen8 2026-11-29: runs last: the restored look live at once
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterGamma", "%g" % g0))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterSaturation", "%g" % f0))
    s.cleanups.append(lambda: s.call("interior", "force", "off"))
    s.call("write", "ini:LP1Look.FilterGamma", "1")
    s.call("write", "ini:LP1Look.FilterSaturation", "1")
    s.ok("interior", "force", "0")
    # Lumen8 2026-11-29: the DLL reads these ini keys every 10 s; a copy carrying Chris's 0.4 / 0.1 (the train's smoke
    # copy) was checked at his look after 2 s. Reload the look and wait until the full look is live.
    s.ok("interior", "reload")
    for _ in range(30):
        s.sleep(0.5)
        st = s.ok("interior", "status")
        if st.get("filter_gamma") == 1 and st.get("filter_saturation") == 1 and st.get("curves"):
            break
    s.sleep(1.0)
    st, c = curves(s)
    s.check("look loaded with an outside curve", bool(st.get("look")) and len(c) == 3, why=st.get("why"))
    if len(c) != 3:
        return
    s.number("filter_gamma", st.get("filter_gamma")); s.number("filter_saturation", st.get("filter_saturation"))
    # the live curve's 8 points sit at lp1_look.txt's x points: 0 .07 .16 .28 .42 .57 .76 1 (lp1grade xs)
    R, G, B = c["R"], c["G"], c["B"]
    s.number("G_at_x042", G[4]); s.number("G_at_x057", G[5]); s.number("G_at_x076", G[6])
    s.check("convex top: green rises > 0.12 from x 0.42 to 0.57 (LP1's x^1.67 after the 1.2 gain)", G[5] - G[4] > 0.12,
            g=G[4:7])
    # Lumen9 2026-11-29: with LP1's adaptation at full strength (s104 refit on adapted identity shots) the lit slopes get
    # less exposure (s12 1.51 -> 1.15), and the refitted pre curve reaches LP1's clip (pre 0.833) at x ~0.55, as LP1's
    # level correct does: our white share stays at or under LP1's on every lit view (s1 9 % vs 30, s4 6 vs 17, s12 10 vs
    # 10). Lumen7's "G(1) < 0.97" cap is gone; the mids must still not clip.
    s.check("highlights at LP1's snow level, mids not clipped: G(0.76) > 0.85, G(0.42) < 0.9",
            G[6] > 0.85 and G[4] < 0.9, g=G[4:8])
    s.check("per-channel gamma: red < green < blue in the mids", R[3] < G[3] < B[3] and R[4] < G[4] < B[4],
            r=R[3:5], g=G[3:5], b=B[3:5])
