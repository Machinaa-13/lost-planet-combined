"""Expo (2026-11-07): Settings > DISPLAY picture rows per game (src\\exposure.cpp, notes\\engine\\rendering.md "Exposure,
brightness, gamma settings (Expo)"): [Display] ExposureLP1 / ExposureLP2 (EV, scene exposure before the tone map, like a
camera), BrightnessLP1 / BrightnessLP2 (output black level after the tone map, white kept), Gamma (both games).
Fixed free-camera views, HUD and partners off, game time paused while the settings change (the hooks work on the draw,
so a paused frame shows each change; the scene itself stays identical between shots):
  LP2 1-1 jungle, LP1 s104 street (outside) and warehouse (inside), LP1 s111 hive, an LP1 cut-scene (our d22x01 demo
  on its stage s223) and an LP2 cut-scene (aArea_2_18's event).
Per view: EV -1 < 0 < +1 in mean luma (+1 at least 1.3x, -1 at most 0.75x of EV 0); the other game's EXPOSURE key
changes nothing (within 2 %); EV back to 0 gives the EV 0 picture again. LP2 1-1 and s104 outside also: BRIGHTNESS 1.5
lifts the darkest 5 % and keeps the clipped share (+-1 point), 0.5 deepens the shadows; GAMMA 1.5 brighter mids (LP2 1-1);
the settings row path (door keys.page / keys.sel / keys.step = the menu's left / right) changes the live picture.
Numbers (luma per EV, clipped %) go to the report."""
import os, sys, time
NAME = "Exposure / brightness / gamma settings per game (LP2 1-1, s104 out + in, s111, LP1 + LP2 cut-scenes)"
NEEDS = None
TAGS = ("render", "look", "settings", "slow")
XFAIL = None

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "work", "lp1-port"))

# eye xyz, look-at xyz, fov
LP2_11 = (208, -5186, 36846, 574, -5160, 36569, 50)
S104_OUT = (-3000, -17000, 4000, -8000, -17500, 0, 50)        # a02 street (lp1_look_fit.json)
S104_IN = (-13800, -16700, -11300, -12500, -17000, -12800, 50)  # a08 warehouse
S111 = (-1200, 2900, -26200, -1200, 2600, -30700, 50)         # b04 hive
SETTLE = 2.6    # exposure.cpp re-reads LPC.ini every 2 s


def shot(s, I):
    f = s.shot()
    for _ in range(50):
        if os.path.exists(f) and os.path.getsize(f) > 0:
            break
        time.sleep(0.1)
    time.sleep(0.3)
    return I.metrics(I.small(f)), f


def set_ini(s, key, v):
    s.ini("Display." + key, v)
    time.sleep(SETTLE)


def ev_checks(s, I, name, game, other, extra=False):
    """paused view: EV -1 / 0 / +1 on this game's key, the other game's key, back to 0 (+ brightness / gamma)"""
    key, okey = "Exposure" + game, "Exposure" + other
    L = {}
    for ev in ("0", "-1", "1"):
        set_ini(s, key, ev)
        L[ev], f = shot(s, I)
        s.number("%s_ev%s_luma" % (name, ev), L[ev]["luma"])
        s.number("%s_ev%s_clip" % (name, ev), L[ev]["clip"], " %")
    set_ini(s, key, "0")
    set_ini(s, okey, "1")
    cross, _ = shot(s, I)
    set_ini(s, okey, "0")
    back, _ = shot(s, I)
    z, lo, hi = L["0"]["luma"], L["-1"]["luma"], L["1"]["luma"]
    s.check("%s: EV -1 < 0 < +1 (%.1f / %.1f / %.1f)" % (name, lo, z, hi), lo < z < hi, lo=lo, zero=z, hi=hi)
    s.check("%s: +1 EV at least 1.3x, -1 EV at most 0.75x" % name, hi >= 1.3 * z and lo <= 0.75 * z,
            up=round(hi / max(z, 0.1), 2), down=round(lo / max(z, 0.1), 2))
    s.check("%s: %s's key changes nothing here" % (name, other), abs(cross["luma"] - z) <= max(1.0, 0.02 * z),
            other=cross["luma"], zero=z)
    s.check("%s: EV back to 0 = the EV 0 picture" % name, abs(back["luma"] - z) <= max(1.0, 0.02 * z), back=back["luma"], zero=z)
    if not extra:
        return
    bkey = "Brightness" + game
    set_ini(s, bkey, "1.5")
    up, _ = shot(s, I)
    set_ini(s, bkey, "0.5")
    dn, _ = shot(s, I)
    set_ini(s, bkey, "1.0")
    s.number("%s_bright1.5_p5" % name, up["p5"]); s.number("%s_bright0.5_black" % name, dn["black"], " %")
    s.check("%s: BRIGHTNESS 1.5 lifts the shadows (p5 %d -> %d), clipping kept (%.1f -> %.1f %%)" % (
        name, L["0"]["p5"], up["p5"], L["0"]["clip"], up["clip"]),
        up["p5"] >= L["0"]["p5"] + 8 and abs(up["clip"] - L["0"]["clip"]) <= 1.0)
    s.check("%s: BRIGHTNESS 0.5 deepens them (p5 %d -> %d, black %.1f -> %.1f %%)" % (
        name, L["0"]["p5"], dn["p5"], L["0"]["black"], dn["black"]),
        dn["luma"] < z and (dn["p5"] < L["0"]["p5"] or dn["black"] > L["0"]["black"] + 1))


def view(s, pose):
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *pose)
    time.sleep(3.0)          # LP2's eye adaptation settles on the view
    s.pause()


def run(s):
    import lp1_lookimg as I
    s.write("shot.hideHud", 1)
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("time", "resume"))
    for k in ("ExposureLP1", "ExposureLP2"):
        s.ini("Display." + k, "0")
    s.ini("Display.BrightnessLP1", "1.0"); s.ini("Display.BrightnessLP2", "1.0"); s.ini("Display.Gamma", "1.0")

    # ---- LP2 1-1
    s.warp("lp2 1 1"); s.party(False)
    view(s, LP2_11)
    ev_checks(s, I, "lp2_1_1", "LP2", "LP1", extra=True)
    base, _ = shot(s, I)
    set_ini(s, "Gamma", "1.5")
    g, _ = shot(s, I)
    set_ini(s, "Gamma", "1.0")
    s.check("lp2_1_1: GAMMA 1.5 brighter mids (p50 %d -> %d)" % (base["p50"], g["p50"]), g["p50"] > base["p50"] + 5)
    # the menu's own path: DISPLAY page, EXPOSURE (LP2) row, right x5 = +0.5 EV, live
    s.write("keys.page", 6)
    rows = 0
    for r in range(30):   # find the row by stepping: keys.sel refuses headers; EXPOSURE (LP2) is the second-last row
        if s.call("write", "keys.sel", r).get("ok"):
            rows = r
    s.ok("write", "keys.sel", rows - 1)
    for _ in range(5):
        s.ok("write", "keys.step", 1)
    time.sleep(0.5)
    ui, _ = shot(s, I)
    val = s.read("ini:Display.ExposureLP2")
    for _ in range(5):
        s.ok("write", "keys.step", -1)
    s.check("lp2_1_1: the settings row (right x5) writes ExposureLP2 0.5 and brightens live (%.1f -> %.1f)" % (
        base["luma"], ui["luma"]), str(val) in ("0.5", "0.5000") and ui["luma"] > 1.15 * base["luma"], ini=val)
    s.resume()

    # ---- LP2 cut-scene (aArea_2_18 is cut-scene only: the warp never sees a player, so it is cancelled once it plays)
    s.ok("warp", "lp2", "2", "18")
    t0 = time.time()
    while time.time() - t0 < 40 and s.call("status").get("scene") != "aEvent":
        time.sleep(0.3)
    time.sleep(4.0)
    s.ok("warp", "cancel")
    s.pause()
    ev_checks(s, I, "lp2_cutscene", "LP2", "LP1")
    s.resume()

    # ---- LP1 s104: outside, warehouse; then a demo on s223
    s.warp("lp1 104"); s.party(False)
    view(s, S104_OUT)
    ev_checks(s, I, "s104_out", "LP1", "LP2", extra=True)
    s.resume()
    view(s, S104_IN)
    ev_checks(s, I, "s104_in", "LP1", "LP2")
    s.resume()
    s.call("freecam", "off")
    # Look9 2026-12-23: on its own stage s223, not s104: its grade is fitted there, and s104's scenery has LP1's own light now
    s.warp("lp1 223")
    s.ok("mission", "demo", "play", "d22x01")
    for _ in range(300):   # f368 = the lit road; its first seconds are a dark smoke sheet no exposure touches
        if (s.call("mission", "demo", "status").get("frame") or 0) >= 368:
            break
        time.sleep(0.1)
    st = s.call("mission", "demo")
    if s.check("LP1 demo d22x01 playing", st.get("state") == "playing" or st.get("demo") == "d22x01", state=st.get("state")):
        s.pause()
        ev_checks(s, I, "lp1_cutscene", "LP1", "LP2")
        s.resume()
        s.call("mission", "demo", "skip")
        time.sleep(2.0)

    # ---- LP1 s111
    s.warp("lp1 111"); s.party(False)
    view(s, S111)
    ev_checks(s, I, "s111", "LP1", "LP2")
    s.resume()
