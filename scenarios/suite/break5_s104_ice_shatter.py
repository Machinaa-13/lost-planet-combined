r"""Break5 2026-12-22 (parity m01-VI19): pieces of a shattered frozen Akrid. LP1: white, slightly blue ice chunks
(model particles of efm_AK\efm2000) from the carcass, lying on the ground, gone after ~4-5 s. Ours were LP2's
brown rock chunks (act_ak00_gak_b_ice_crush2 and the uAk0B / uAk09 ice_death lists).
* lp1_fxtwin.py: LP1's sets at LP2's requests (uAk00 ak00f0 / f1 / f2, uAk0B ak0bf0, uAk09 ak09f0), "free" = a world set
  at the carcass (deleted 0.2-0.3 s later), "up=" above its origin (at the origin the slow pieces started in the snow),
  "rest" = LP1's bouncing pieces get LP2's ground-collision motion block (kind 2 + the 0x100 block's sub-block: without
  it LP2 read past our 0x50 blocks and the pieces were never drawn).
Checks: ak00f0_g0 has rest blocks; kill s104 group 41; the twin fires for b_ice_crush2; the set is above the carcass;
LP2's own list not made.
Break6 2026-12-23: LP1's instances on body joints go to <set>_j<id>.efl, made at that joint of the carcass ("joints="),
the joint -1 ones at the carcass origin (no up= any more: LP1's kind 8 gets the unit, its position); rest pieces keep
their life but fade only in the last 6 ticks (LP1: solid at 4 s, gone at 5 s). Checks now: rest pieces in the set's
files (base + joints), rest fade <= 6 ticks, every joint set made at its joint (none at the fallback)."""

import glob

import os
import struct
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp2_efl as L  # noqa: E402


def twin_file(s, name):
    return os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "game", s.copy, "nativePC", "lpc", "fx",
                        "twin", name + ".efl")


def rule_hits(st, lp2, lp1=None):   # made count of the rules for that LP2 list (or one LP1 set)
    n, seen = 0, False
    for r in st.get("rules", []):
        if r.lower().startswith(lp2.lower() + " ") and (lp1 is None or (" -> %s (" % lp1) in r):
            seen = True
            try:
                n += int(r.split("(")[1].split(" ok")[0])
            except (IndexError, ValueError):
                pass
    return n if seen else None


def kill_s104_group41(s, notarget=True):   # the uAk00 at the tour's stop 3 (s104); LP2 asks its ice crush ~19 s after the kill
    if s.ok("fxtwin", "status").get("stage") != "s104":
        s.warp("lp1 104", fresh=True)
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    if notarget:
        s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    # the eyes1 tour's stops 0..3: spawn zone s7 (group 41) is on the way, s4 at the end
    for p in ((1849, -17440, 7402), (-2780, -17449, 9804), (-7211, -17465, 8850), (-5747, -17975, 2156)):
        s.teleport(*p, settle=2.5)
    ak = [u for u in s.units("--class", "uAk00", "--kind", "all", "--near", 45, "--limit", 0) if u.get("life")]
    s.uak00 = min(ak, key=lambda u: u.get("dist") or 0)["ref"] if ak else None   # the one about to be killed
    return s.ok("mission", "kill", 41).get("ok")

NAME = "Shattered frozen Akrid: LP1's ice pieces at LP2's ice crush (s104 uAk00)"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "break5", "shatter")
XFAIL = None


def run(s):
    for name in ("ak00f0_g0", "ak0bf0_g0", "ak09f0_g0"):
        files = [f for f in [twin_file(s, name)] + sorted(glob.glob(twin_file(s, name + "_j*"))) if os.path.exists(f)]
        els = [e for f in files for e in L.parse(open(f, "rb").read())[1]]
        rests = [e for e in els if len(e.blocks) > 3 and e.blocks[3] and len(e.blocks[3]) == 0x100 and e.kinds[3] == 2]
        s.check("%s written with ground-resting pieces" % name, len(rests) > 0, files=len(files), elements=len(els),
                rest=len(rests))
        fades = [struct.unpack_from("<H", e.blocks[2], 8)[0] for e in rests if e.blocks[2] and e.kinds[2] == 1]
        s.check("%s rest pieces solid to the end (fade-out <= 6 ticks)" % name, fades and max(fades) <= 6, fades=sorted(set(fades)))
    st = s.ok("fxtwin", "status")
    h0 = rule_hits(st, "act_ak00_gak_b_ice_crush2", "ak00f0") or 0
    # no notarget: with it LP2 never shatters the carcass (4 runs, 50 s each)
    s.check("group 41 killed", kill_s104_group41(s, notarget=False))
    # LP2 shatters the carcass only while it is drawn (shatcap.py, 19-31 s after the kill): keep looking at it
    ref = s.uak00
    s.check("the uAk00 found before the kill", ref is not None)
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))
    last = []

    def aim():
        p = ref and s.call("read", "unit:%s.mPos" % ref).get("value")
        if isinstance(p, dict):
            p = [p.get("x"), p.get("y"), p.get("z")]
        if p and None not in p:
            last[:] = [p]
            s.call("freecam", "pose", round(p[0] + 300), round(p[1] + 225), round(p[2] + 300), round(p[0]), round(p[1] + 90), round(p[2]), 50)
        return p
    t0, hit = time.time(), None
    while time.time() - t0 < 50 and hit is None:
        m = [x for x in s.ok("who", "efl", "ak00f0").get("matches", []) if x.get("ago_s", 99) < 3]
        if m:
            hit = m[0]
        aim()
        s.sleep(0.25)
    s.check("LP1's ak00f0 made at LP2's b_ice_crush2", hit is not None, after=round(time.time() - t0, 1))
    if hit:
        y = s.call("read", "@%s+0x34:f32" % hit["addr"]).get("value")
        car = last[0] if last else None   # where the carcass was last seen (gone by the shatter)
        s.number("set_y", y or 0)
        s.check("the set is at the carcass (origin or a body joint)", car is not None and y is not None and -30 < y - car[1] < 300,
                set_y=y, carcass=car)
    st = s.ok("fxtwin", "status")
    s.number("ak00f0_made", (rule_hits(st, "act_ak00_gak_b_ice_crush2", "ak00f0") or 0) - h0)
    jr = [r for r in st.get("rules", []) if r.lower().startswith("act_ak00_gak_b_ice_crush2 ") and " -> ak00f0 (" in r]
    jt = jr[0].split("joints ")[1] if jr and "joints " in jr[0] else ""
    at = int(jt.split(": ")[1].split(" at")[0]) if ": " in jt else 0
    miss = int(jt.split("joint, ")[1].split(" not")[0]) if "joint, " in jt else -1
    s.check("ak00f0's joint sets made at the carcass's joints", at > 0 and miss == 0, joints=jt)
    cen = s.call("fxtwin", "census").get("census", [])
    lp2 = sum(e["n"] - e["twinned"] for e in cen if "act_ak00_gak_b_ice_crush2" in e["key"].lower() and "_pc" not in e["key"].lower())
    s.check("LP2's brown rock list not made", lp2 == 0, lp2_made=lp2)
