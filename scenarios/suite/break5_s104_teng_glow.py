r"""Break5 2026-12-22 (parity m01-VI18): the T-ENG pickup's wide red-orange glow, LP1's om700005 element 0 (endless
sprite, colour (148, 58, 20) BGR, scale 0.8, lp8500).
* The set is made on the pickup (lp1_fxtwin.cpp "on", Lp1FxSpawnOn joint 0). LP2 multiplies a parented set by the
  parent's scale when the element's attach word (common +0x70) has scaleMode 0 (bits 24-27, LP2 0x005B4EA0 /
  0x005B62A0); the pickup's mScale is (0.065, 0.033, 0.065), so the glow came out 15-30 x too small, hidden in the lump.
  lp1_fxtwin.py writes scaleMode 2 (the parent's scale taken out) for uOm7000's sets, as LP2's own pickup glow does
  (act_om7000_ikd_Ewaiting: mode 1).
* LP2 asks Ewaiting ~3 times per pickup and the glow never ends: the rule's "replace" keeps one per pickup (door fxtwin
  status: replaced).
Checks: om700005_g0..3 all scaleMode 2; kill s104 group 41; a pickup comes; the Ewaiting twin fires; live glows
(hits - replaced) <= pickups."""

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


def kill_s104_group41(s):   # the uAk00 at the tour's stop 3 (s104); LP2 asks its ice crush ~19 s after the kill
    if s.ok("fxtwin", "status").get("stage") != "s104":
        s.warp("lp1 104", fresh=True)
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    # the eyes1 tour's stops 0..3: spawn zone s7 (group 41) is on the way, s4 at the end
    for p in ((1849, -17440, 7402), (-2780, -17449, 9804), (-7211, -17465, 8850), (-5747, -17975, 2156)):
        s.teleport(*p, settle=2.5)
    ak = [u for u in s.units("--class", "uAk00", "--kind", "all", "--near", 45, "--limit", 0) if u.get("life")]
    s.uak00 = min(ak, key=lambda u: u.get("dist") or 0)["ref"] if ak else None   # the one about to be killed
    return s.ok("mission", "kill", 41).get("ok")

NAME = "T-ENG pickup glow: LP1's om700005 at LP1's size (no parent scale), one per pickup"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "break5", "teng")
XFAIL = None


def run(s):
    for g in range(4):
        f = twin_file(s, "om700005_g%d" % g)
        modes = []
        if os.path.exists(f):
            modes = sorted({(struct.unpack_from("<I", e.blocks[0], 0x70)[0] >> 24) & 0xF for e in L.parse(open(f, "rb").read())[1]})
        s.check("om700005_g%d: attach scaleMode 2 in every element" % g, modes == [2], modes=modes)
    st = s.ok("fxtwin", "status")
    rule = [r for r in st.get("rules", []) if r.lower().startswith("act_om7000_ikd_ewaiting")]
    s.check("Ewaiting rule loaded", bool(rule), rules=rule)
    h0, r0, c0 = rule_hits(st, "act_om7000_ikd_ewaiting") or 0, st.get("replaced") or 0, st.get("children") or 0
    s.check("group 41 killed", kill_s104_group41(s))
    t0, pick = time.time(), []
    while time.time() - t0 < 35 and not pick:
        pick = [u for u in s.units("--class", "uOm7000")]
        s.sleep(0.5)
    s.check("a T-ENG pickup comes", bool(pick), after=round(time.time() - t0, 1))
    s.sleep(3.0)
    st = s.ok("fxtwin", "status")
    hits, rep = (rule_hits(st, "act_om7000_ikd_ewaiting") or 0) - h0, (st.get("replaced") or 0) - r0
    n = len(s.units("--class", "uOm7000"))
    s.number("ewaiting_twins", hits); s.number("replaced", rep); s.number("pickups", n)
    s.check("LP1's glow made for the pickup", hits >= 1, hits=hits)
    # a request makes om700005's 4 groups (g0..g3) = 4 attached sets; LP2 asks ~3 times per pickup (replace)
    live = (st.get("children") or 0) - c0
    s.number("live_sets_added", live)
    s.check("one glow per pickup (attached sets added <= 4 x pickups)", live <= 4 * max(n, 1), live=live, made=hits,
            replaced=rep, pickups=n)
