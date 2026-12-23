r"""Parity6 2026-12-06 (parity s111-WC02 / m01-VI13): LP1's own effects of s111's boss rock rain and egg bursts.
LP1 (ask.py lp1): uOm862e set-up 0x008DE050 makes 0x0067C1C0(0x500010D = om863300) at a rock / piece whose user word
(vfunc +0x14C(2); LP2 mUserWork_2 +0xB90) has 0x4000000; ours' rain rocks are 0x8E00000k, their pieces 0x0600000k
(probe work\scratch\parity6\probe1.log). LP2 makes nothing there. The egg uOm860f's break 0x008C3B20 makes
0x0067DFB0(0xC6 = om861001) on the egg, where LP2 asks for dmg_om8611_and_eggburst.
MissionDiff s111 (main b34ee1e, work\scratch\missiondiff\s223+s104+s111\20261206-163431): LP1 om863300 10-13 per
tour, om861001 1-4; ours never. Fix: lp1_fxtwin.cpp Lp1FxTwinRockSetup (called from lp1_boss.cpp's set-up hook) + the
eggburst twin rule (lp1-port\lp1_fxtwin.py).
Guard1 2026-12-22 (rows that had no test, same wake): s111-AU06 LP1's OM_8633 12 at the rain rocks' breaks (LP1: 4-6 in the
~12 s after the wake, 5 tours), s111-VI08 LP1's effect colour per zone (SceneBox values)."""
import os
import time

from lib import ROOT

import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _guard as G  # noqa: E402

# LP1's s111 SceneBox zones (SUCCESS 0x80: colour, intensity, rate) at three spots
ZONES = [("entry", (1100, 380, -19300), "4f5154", 0.6, 0.7), ("boss chamber", (874, 1579, -32286), "313b46", 1.0, 0.7),
         ("nest hall", (-2390, 1250, -26580), "595b5e", 1.0, 0.7)]

NAME = "s111: LP1's rock-rain set-up effect om863300 per rain rock / piece, LP1's egg burst om861001"
NEEDS = None
TAGS = ("lp1", "s111", "boss", "fx")
XFAIL = None


def run(s):
    # the sets come from the converter (gate: --data "python lp1-port/lp1_fxtwin.py"); without them the DLL makes nothing
    twin = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "fx", "twin")
    have = {f: os.path.exists(os.path.join(twin, f)) for f in ("om863300.efl", "om861001.efl")}
    rules = open(os.path.join(twin, "twin.txt"), encoding="utf-8", errors="replace").read() if os.path.exists(os.path.join(twin, "twin.txt")) else ""
    s.check("lp1_fxtwin.py's output installed (om863300 / om861001 sets, the eggburst rule)",
            all(have.values()) and "dmg_om8611_and_eggburst" in rules, files=have, twin=twin)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.write("cheat.notarget", 0)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 111")
    st0 = s.call("fxtwin", "status")
    s.call("fxtwin", "census", "reset")
    bad = G.zones(s, ZONES)
    s.check("s111-VI08: effects take LP1's zone colour at 3 spots", not bad, off=bad)
    cues = G.Cues(s, "s111")
    s.teleport(874, 1579, -32286, settle=1.0)   # Hive2's s0 platform spot: wakes the boss, its crawl rains rocks
    rocks = {}
    t0 = time.time()
    while time.time() - t0 < 20:
        for u in s.units("--class", "uOm862e", "--raw") or []:
            if u["addr"] in rocks:
                continue
            w = s.read("@0x%X:u32" % (int(u["addr"], 16) + 0xB90), 0)
            rocks[u["addr"]] = w
        cues.pull()
        s.sleep(0.25)
    breaks = [e["t"] for e in cues.ev if e.get("kind") == "cue_se" and "om_8633" in (e.get("path") or "").lower()
              and e.get("request") == 12]
    s.number("om8633_12", len(breaks), " (LP1 4-6 per tour)")
    s.check("s111-AU06: the rain rocks break with LP1's OM_8633 12 (LP1 4-6 in 5 tours)", len(breaks) >= 4, n=len(breaks),
            at=[round(t - breaks[0], 1) for t in breaks][:12])
    st = s.call("fxtwin", "status")
    flagged = sum(1 for w in rocks.values() if isinstance(w, int) and w & 0x4000000)
    setups = st.get("rock_setups", 0) - st0.get("rock_setups", 0)
    made = st.get("rock_fx", 0) - st0.get("rock_fx", 0)
    s.number("rain_rocks_and_pieces", flagged, " (user word & 0x4000000)")
    s.number("om863300_made", made, " (LP1 10-13 per tour)")
    s.check("the rain came (rocks / pieces with 0x4000000)", flagged >= 3, n=flagged, rocks=len(rocks))
    s.check("one set-up call per flagged rock / piece", setups >= flagged > 0, setups=setups, flagged=flagged)
    s.check("om863300 made for each (LP1's 0x500010D at the set-up)", made >= flagged > 0, made=made, none=st.get("dust_none"))
    c = s.call("fxtwin", "census")
    egg = [r for r in (c.get("census") or []) if "eggburst" in r.get("key", "")]
    if egg:
        n, tw = egg[0].get("n", 0), egg[0].get("twinned", 0)
        s.check("egg bursts get LP1's om861001 instead of LP2's eggburst", tw == n and n > 0, n=n, twinned=tw)
    else:
        s.log("    (no egg burst in this run)")
