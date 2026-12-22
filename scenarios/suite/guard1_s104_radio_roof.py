r"""Guard1 2026-12-22: ten s104 rows of notes\lp1-m01-parity.md in one walk (LP1's tour points, 5 real-LP1 tours: sound\run4,
parity\run4_retour2_a..d). They matched LP1 on their fix branches and had no test (or only the 4-minute opt-in cue tour).
- s104-AU03, m01-AU11, s104-TI05: radio voices 40 / 58 / 65 / 45 / 47 / 60 at their zones, page 58/1 4.71 s after 58,
  click 4 0.14 s after a line opens and click 1 when it closes, voice 60 3.37 s into the roof zone.
- m01-HU03, m01-HU12: LP1's radio window (orange bands, steel box, name plate) at LP1's place.
- s104-AU06: the roof's OM_8601 12 at 13/1, 12 at +2.3 s and 13 at +2.38 s (LP1: 5 of 5 tours).
- m01-VI16: the roof pieces' contact dust is made (LP1 rule), no contact without its set.
- m01-AU07 / AU09: LP1's step, floor and human banks play, none of LP2's player / squad / rifle banks.
- m01-AU12: the stage music gets LP1's level past LP2's cap (gain 6 + 1.9 dB, matrix over 2.0). The recorded loudness
  itself needs an audible copy (Sound4: -3.07 dB, LP1 -3.12).
- s104-VI21: the entrance's snow s10415 is kept alive 15 s after the roof breaks.
- s104-VI23: core00's flakes at s1 (LP1 2.6-4.4 % of the picture, 2.13 with the fix, 0.94 before): the check is halfway
  between before and fix, the number says how far LP1 still is."""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _flow as F  # noqa: E402
import _guard as G  # noqa: E402

NAME = "s104 guard: radio lines and window, roof sounds, dust and snow, sound banks, music level as LP1"
NEEDS = None
TAGS = ("lp1", "s104", "guard1")
XFAIL = None

S1 = (-11743, -16820, -14386, -12343, -17220, -14986, 50)   # LP1's s1 view (lp1ref\views\s104.txt)
HUD = [(0, 0, 0.30, 0.20), (0.74, 0, 1, 0.32), (0, 0.80, 0.32, 1), (0.70, 0.80, 1, 1), (0.42, 0.40, 0.58, 0.62)]


def go(s, cues, x, y, z):
    """teleport to an LP1 tour point -> the door's time of it"""
    s.teleport(x, y, z, settle=0)
    cues.pull()
    ts = [e["t"] for e in cues.ev if e.get("kind") == "change" and e.get("ckind") == "teleport"]
    return ts[-1] if ts else (cues.ev[-1]["t"] if cues.ev else 0.0)


def flakes(im):
    """Lumen17's flake measure: share of the picture brighter than its 15 px median by more than 18 (HUD boxes out)"""
    from PIL import ImageFilter
    g = im.convert("L")
    a, b = g.load(), g.filter(ImageFilter.MedianFilter(15)).load()
    w, h = g.size
    n = hit = 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            if any(x0 * w <= x < x1 * w and y0 * h <= y < y1 * h for x0, y0, x1, y1 in HUD):
                continue
            n += 1
            hit += a[x, y] - b[x, y] > 18
    return 100.0 * hit / n


def music_level(s):
    import audio_volume as V
    a = V.stats_addr(s.copy)
    if a is None:
        return None
    f = [s.read("@0x%X:u32" % (a + 4 * k)) for k in range(33)]
    return {"calls": f[28], "lp1_clamp": f[30], "left": V.f32(f[31]), "right": V.f32(f[32])}


def window(s):
    p = F.shotui(s, "guard1_%s_radio" % s.copy)
    if not s.check("shot with the radio window", bool(p)):
        return
    im = G.picture(p)
    top, _, _ = G.region(im, (440, 573, 840, 574))
    low, _, _ = G.region(im, (440, 675, 840, 676))
    box, _, _ = G.region(im, (430, 640, 470, 660))     # left of the text
    want = (193, 115, 19)
    s.check("m01-HU03 / HU12: LP1's orange bands at y 573 and 675 (193, 115, 19)",
            all(abs(a - b) <= 30 for band in (top, low) for a, b in zip(band, want)), top=top, bottom=low, file=p)
    s.check("m01-HU03: the steel text box between them (LP1 dark blue-grey, not orange)", box[2] > box[0] and max(box) < 150,
            box=box)


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104", fresh=True)
    s.sleep(1.0)
    dust0 = s.ok("fxtwin", "status")
    m0 = music_level(s)

    # flakes at s1, before anything breaks
    s.write("shot.hideHud", 1)
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    s.ok("freecam", "pose", *S1)
    s.sleep(2.0)
    cov = []
    for _ in range(3):
        cov.append(flakes(G.picture(s.shot())))
        s.sleep(0.4)
    s.call("freecam", "off")
    s.write("shot.hideHud", 0)
    s.number("s1_flake_cover", sum(cov) / 3, " % (LP1 2.6-4.4)")
    s.check("s104-VI23: s1's flakes stay on the fix's side (before 0.94, fix 2.13; LP1 2.6-4.4)", sum(cov) / 3 >= 1.5,
            cover=[round(c, 2) for c in cov])

    cues = G.Cues(s, "s104")
    t40 = go(s, cues, 588, -17453, 7833)
    cues.wait(1.0)
    window(s)
    cues.wait(4.5)
    t58 = go(s, cues, -7211, -17465, 8850)
    cues.wait(4.4)
    t5 = go(s, cues, -5747, -17975, 2156)
    cues.wait(6.5)
    t65 = go(s, cues, -7469, -18057, 1564)
    cues.wait(4.3)
    t45 = go(s, cues, -10984, -18305, 536)
    cues.wait(5.5)
    t47 = go(s, cues, -17111, -17144, -5538)
    cues.wait(4.3)
    t60 = go(s, cues, -14437, -17140, -9693)
    cues.wait(8.0)

    def after(key, t):
        v = cues.first(key, t - 0.3)
        return round(v - t, 2) if v is not None else None
    got = {"voice 40": after("voice 40", t40), "voice 58": after("voice 58", t58), "voice 65": after("voice 65", t65),
           "voice 45": after("voice 45", t45), "voice 47": after("voice 47", t47)}
    s.check("s104-AU03: each zone's radio line starts at once (LP1 0.01 s)", all(v is not None and v <= 0.6 for v in got.values()),
            **{k.replace(" ", ""): v for k, v in got.items()})
    v58, p58 = cues.first("voice 58"), cues.first("page 58/1")
    s.check("s104-TI05: page 58/1 4.71 s after line 58", v58 is not None and p58 is not None and abs(p58 - v58 - 4.71) <= 0.4,
            gap=(p58 - v58) if (v58 and p58) else None)
    v60 = after("voice 60", t60)
    s.check("s104-TI05: voice 60 3.4 s into the roof zone (LP1 3.36-3.38)", v60 is not None and abs(v60 - 3.37) <= 0.6, at=v60)
    v40 = cues.first("voice 40")
    c4 = cues.first("click 4", v40 or 0)
    c1 = cues.first("click 1", v40 or 0)
    s.check("m01-AU11: click 4 0.14 s after the line opens, click 1 when it closes (LP1 4.4 s)",
            None not in (v40, c4, c1) and abs(c4 - v40 - 0.14) <= 0.15 and abs(c1 - v40 - 4.38) <= 1.0,
            open=(c4 - v40) if (v40 and c4) else None, close=(c1 - v40) if (v40 and c1) else None)
    s.check("s104: BGM00005 starts at the mound", cues.first("music BGM00005", t5 - 0.5) is not None)

    # roof: 13/1
    r = [e["t"] for e in cues.ev if e.get("kind") == "lp1_flag" and e.get("fkind") == 13 and e.get("no") == 1 and e.get("value") == 1]
    s.check("the roof breaks (13/1)", bool(r))
    if r:
        r = r[-1]
        om = [(round(e["t"] - r, 2), e.get("request"), e.get("sub")) for e in cues.ev if e.get("kind") == "cue_se"
              and "om_8601" in (e.get("path") or "").lower()]
        s.check("s104-AU06: OM_8601 12 as the roof breaks", any(q == 12 and abs(t) <= 0.3 for t, q, _ in om), heard=om)
        s.check("s104-AU06: 12 again at +2.3 s, 13 at +2.38 s (the pieces land)",
                any(q == 12 and abs(t - 2.3) <= 0.3 for t, q, _ in om) and any(q == 13 and abs(t - 2.38) <= 0.3 for t, q, _ in om),
                heard=om)
        s.check("s104-AU06: at the pieces, not flat (positional)", bool(om) and all(b == 1 for _, _, b in om), heard=om)
        cues.wait(max(0.0, 15.0 - (cues.ev[-1]["t"] - r)))
        fx = s.ok("fx", "status")   # the entrance's one-shot sets end after 12 s: what is left is the kept one
        kept = cues.log("s10415 spawned (kept, as LP1)")
        s.check("s104-VI21: the entrance's snow s10415 is kept and alive 15 s later", bool(kept) and fx.get("event_units_noshift", 0) >= 1,
                kept=len(kept), alive=fx.get("event_units_noshift"))
    st = s.ok("fxtwin", "status")
    dust = st.get("dust", 0) - dust0.get("dust", 0)
    s.number("debris_dust", dust, " (LP1 550-800 in a whole tour)")
    s.check("m01-VI16: the debris makes LP1's dust, none is missed", dust > 0 and st.get("dust_none", 0) == dust0.get("dust_none", 0),
            dust=dust, contacts=st.get("dust_contacts", 0) - dust0.get("dust_contacts", 0), none=st.get("dust_none"))
    lp1, lp2 = cues.banks()
    tot = {b: G.bank_total(lp1, b) for b in ("MT_FOOT_BOOTS", "MT_SNOW", "MT_HAVOK_ROCK", "HM_0000")}
    s.log("    LP1 banks: %s   LP2 banks: %s" % (tot, dict(lp2)))
    s.check("m01-AU07 / AU09: LP1's boots, floor and Wayne banks play", all(tot[b] > 0 for b in ("MT_FOOT_BOOTS", "HM_0000")), **tot)
    s.check("m01-AU07 / AU09: none of LP2's player / squad / rifle banks", not lp2, lp2=dict(lp2))
    m = music_level(s)
    s.check("m01-AU12: the stage music goes past LP2's +6 dB cap", bool(m) and bool(m0) and m["lp1_clamp"] > m0["lp1_clamp"]
            and m["calls"] > m0["calls"], now=m)
