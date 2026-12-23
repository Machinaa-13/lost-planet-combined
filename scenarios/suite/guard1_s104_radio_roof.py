r"""Guard1 2026-12-22: ten s104 rows of notes\lp1-m01-parity.md in one walk (LP1's tour points, 5 real-LP1 tours: sound\run4,
parity\run4_retour2_a..d). They matched LP1 on their fix branches and had no test (or only the 4-minute opt-in cue tour).
- m01-HU12, s104-TI05: LP1's radio queue. You run ahead of the lines: page 58/1 4.71 s after 58, then 65 at 58 + 10.6 s,
  45 at 65 + 4.04 s, 47 one page (4.85 s) after 45; voice 60 0.96 s before the roof breaks.
- m01-AU11: click 4 0.14 s after a line opens, click 1 when it closes and nothing follows.
- s104-AU03: BGM00005 starts at the mound and is off ~2.05 s after zone 5.
- m01-HU03: LP1's radio window (orange bands, steel box) at LP1's place.
- s104-AU06: the roof's OM_8601 12 at 13/1, 12 at +2.3 s and 13 at +2.38 s (LP1: 5 of 5 tours).
- m01-VI16: the rock fall's contact dust is made (LP1 rule), LP1's 12 dust sets are there.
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
import time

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
    def ts():
        cues.pull()
        return [e["t"] for e in cues.ev if e.get("kind") == "change" and e.get("ckind") == "teleport"]
    n = len(ts())
    s.teleport(x, y, z, settle=0)
    for _ in range(20):
        t = ts()
        if len(t) > n:
            return t[-1]
        s.sleep(0.05)
    return time.time()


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
    # Chris's [UI] RadioScale (team/radio: 65 % of LP1's size in the Lost Planet theme) shrinks the window round (640, 676):
    # the size it was drawn at = where its top band is; it must be LP1's own or the scale the game logged
    want = (193, 115, 19)

    def orange(y):
        rgb, _, _ = G.region(im, (600, y, 680, y + 1))
        return all(abs(a - b) <= 30 for a, b in zip(rgb, want))
    tops = [y for y in range(560, 640) if orange(y)]
    z = (676 - tops[0]) / 103.0 if tops else 0
    said = radio_scale(s)
    s.number("radio_window_scale", z)
    s.check("m01-HU03: the window at LP1's size, or at Chris's RadioScale", bool(tops) and min(abs(z - k) for k in said) <= 0.03,
            scale=z, allowed=said, file=p)
    if not tops:
        return

    def at(x0, y0, x1, y1):
        X, Y = (lambda x: int(round(640 + (x - 640) * z))), (lambda y: int(round(676 + (y - 676) * z)))
        return X(x0), Y(y0), max(X(x1), X(x0) + 1), max(Y(y1), Y(y0) + 1)
    top, _, _ = G.region(im, (440 if z > 0.9 else 540, tops[0], 840 if z > 0.9 else 740, tops[0] + 1))
    low, _, _ = G.region(im, (540, 675, 740, 676))
    box, _, _ = G.region(im, at(430, 640, 470, 660))     # left of the text
    s.check("m01-HU03: LP1's orange bands at the top and at y 675 (193, 115, 19)",
            all(abs(a - b) <= 30 for band in (top, low) for a, b in zip(band, want)), top=top, bottom=low, file=p)
    s.check("m01-HU03: the steel text box between them (LP1 dark blue-grey, not orange)", box[2] > box[0] and max(box) < 150,
            box=box)


def radio_scale(s):
    """sizes the window may have: LP1's (1), and [UI] RadioScale when this build logged it"""
    import os
    import re
    log = os.path.join(os.path.dirname(G.WORK), "game", s.copy, "LPC.log")
    ks = re.findall(r"lp1 radio: window at (\d+) %", open(log, encoding="utf-8", errors="replace").read())
    return [1.0] + ([int(ks[-1]) / 100.0] if ks else [])


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104", fresh=True)
    s.sleep(1.0)
    dust0 = s.ok("fxtwin", "status")
    m0 = music_level(s)

    cues = G.Cues(s, "s104")
    t40 = go(s, cues, 588, -17453, 7833)
    cues.wait(1.0)
    window(s)
    cues.wait(4.5)
    t58 = go(s, cues, -7211, -17465, 8850)
    cues.wait(2.2)
    go(s, cues, -2780, -17449, 9804)       # zone s7: group 41, the mound Akrid that starts BGM00005
    cues.wait(1.0)
    t5 = go(s, cues, -5747, -17975, 2156)
    cues.wait(3.0)
    go(s, cues, -7469, -18057, 1564)       # 65 waits for 58's second page
    cues.wait(3.5)
    go(s, cues, -10984, -18305, 536)       # 45 waits for 65
    cues.wait(4.5)
    go(s, cues, -17111, -17144, -5538)     # 47 waits for 45
    cues.wait(9.0)
    t60 = go(s, cues, -14437, -17140, -9693)

    def broke():
        return [e["t"] for e in cues.ev if e.get("kind") == "lp1_flag" and e.get("fkind") == 13 and e.get("no") == 1 and e.get("value") == 1]
    t0 = time.time()
    while time.time() - t0 < 25 and not broke():   # LP1 4.3 s; the entrance runs in game frames, so slower on a busy PC
        cues.wait(0.5)
    cues.wait(3.5)

    def after(key, t):
        v = cues.first(key, t - 0.3)
        return round(v - t, 2) if v is not None else None
    got = {"voice 40": after("voice 40", t40), "voice 58": after("voice 58", t58)}
    s.check("s104: a zone's radio line starts at once (LP1 0.01 s)", all(v is not None and v <= 0.6 for v in got.values()),
            **{k.replace(" ", ""): v for k, v in got.items()})
    v58, p58 = cues.first("voice 58"), cues.first("page 58/1")
    q = [cues.first("voice %d" % n) for n in (58, 65, 45, 47)]
    gaps = [round(b - a, 2) if None not in (a, b) else None for a, b in zip(q, q[1:])]
    s.check("m01-HU12 / s104-TI05: queued lines wait LP1's page times (58 -> 65 10.6, 65 -> 45 4.04, 45 -> 47 4.85 s)",
            all(g is not None and abs(g - w) <= 0.4 for g, w in zip(gaps, (10.6, 4.04, 4.85))), gaps=gaps)
    s.check("m01-HU12: page 58/1 4.71 s after line 58", v58 is not None and p58 is not None and abs(p58 - v58 - 4.71) <= 0.4,
            gap=(p58 - v58) if (v58 and p58) else None)
    v40 = cues.first("voice 40")
    c4 = cues.first("click 4", v40 or 0)
    c1 = cues.first("click 1", v40 or 0)
    s.check("m01-AU11: click 4 0.14 s after the line opens, click 1 when it closes (LP1 4.4 s)",
            None not in (v40, c4, c1) and abs(c4 - v40 - 0.14) <= 0.15 and abs(c1 - v40 - 4.38) <= 1.0,
            open=(c4 - v40) if (v40 and c4) else None, close=(c1 - v40) if (v40 and c1) else None)
    b5 = after("music BGM00005", t5)
    s.check("s104-AU03: BGM00005 starts at the mound (+0.2 s; LP1 at once)", b5 is not None and b5 <= 1.0, at=b5)

    # roof: 13/1
    r = broke()
    s.check("the roof breaks (13/1)", bool(r))
    if r:
        r = r[-1]
        s.number("zone_to_roof_s", r - t60, " s (LP1 4.3)")
        v60 = cues.first("voice 60", t60)
        s.check("s104-TI05: voice 60 0.96 s before the roof breaks (LP1 5 of 5)", v60 is not None and abs(r - v60 - 0.96) <= 0.5,
                before=round(r - v60, 2) if v60 else None)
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
    tz = go(s, cues, -15479, -17869, -1653)
    cues.wait(4.0)
    off = [t for t in cues.times("music_off BGM00005", tz)]
    s.check("s104-AU03: BGM00005 off after zone 5 (LP1 +2.05 s with its fade)", bool(off) and abs(off[0] - tz - 2.05) <= 1.0,
            at=round(off[0] - tz, 2) if off else None)
    m = music_level(s)
    s.check("m01-AU12: the stage music goes past LP2's +6 dB cap", bool(m) and bool(m0) and m["lp1_clamp"] > m0["lp1_clamp"]
            and m["calls"] > m0["calls"], now=m)

    # s1 last (it is past the roof). The weather follows the player: stand there, as in Lumen17's shots
    s.teleport(-12343, -17298, -14986, settle=0)
    s.write("shot.hideHud", 1)
    s.write("shot.hideParty", 1)
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    s.ok("freecam", "pose", *S1)
    s.sleep(3.0)
    cov = []
    for _ in range(3):
        cov.append(flakes(G.picture(s.shot())))
        s.sleep(0.4)
    s.call("freecam", "off")
    s.number("s1_flake_cover", sum(cov) / 3, " % (LP1 2.6-4.4)")
    s.check("s104-VI23: s1's flakes stay on the fix's side (before 0.94, fix 2.13; LP1 2.6-4.4)", sum(cov) / 3 >= 1.5,
            cover=[round(c, 2) for c in cov])

    # the rock fall at the far end: LP1 plays 25-26 MT_HAVOK_ROCK there within 5 s and makes the debris dust
    go(s, cues, -7230, -12654, -26767)
    cues.wait(6.0)
    st = s.ok("fxtwin", "status")
    dust = st.get("dust", 0) - dust0.get("dust", 0)
    s.number("debris_dust", dust, " (LP1 550-800 in a whole tour)")
    # "none" = contacts on ground LP1's own sets have no dust for (om__0030..32 hold ground variants 0..3 only): LP1 makes
    # nothing there either, so it is a number; the 12 sets LP1 has must be there
    twin = os.path.join(os.path.dirname(G.WORK), "game", s.copy, "nativePC", "lpc", "fx", "twin")
    lost = [n for n in ("om__003%d_v%d.efl" % (k, v) for k in range(3) for v in range(4)) if not os.path.exists(os.path.join(twin, n))]
    s.number("debris_no_dust_ground", st.get("dust_none", 0) - dust0.get("dust_none", 0))
    s.check("m01-VI16: the debris makes LP1's dust, LP1's 12 dust sets are there", dust >= 50 and not lost, dust=dust, lost=lost,
            contacts=st.get("dust_contacts", 0) - dust0.get("dust_contacts", 0))
    lp1, lp2 = cues.banks()
    tot = {b: G.bank_total(lp1, b) for b in ("MT_FOOT_BOOTS", "MT_SNOW", "MT_HAVOK_ROCK", "HM_0000")}
    s.log("    LP1 banks: %s   LP2 banks: %s" % (tot, dict(lp2)))
    s.check("m01-AU07 / AU09: LP1's boots, rock and Wayne banks play", all(tot[b] > 0 for b in ("MT_FOOT_BOOTS", "MT_HAVOK_ROCK", "HM_0000")), **tot)
    s.check("m01-AU07 / AU09: none of LP2's player / squad / rifle banks", not lp2, lp2=dict(lp2))
