r"""Foes2 2026-12-03 (parity s104-EN05 / m01-EN03): s104's Dongos (uAk09) and Sepias (uAk0B) run LP1's AI scripts
(lp1_akai.cpp, data lp1-port\lp1_akrid_ai.py). LP2's own Dongo script plays acts 0x96 / 0x97 / 0x98 (look up / down,
no target) where LP1 idles (0, 0x90); LP1's never asks them. LP2's Sepia script asks LP1's walk end with LP2's moment
condition: with LP1's raw number the Sepias stood in (2, 0) step 3 for good. Here: the tour route to group 2's Dongos,
40 s standing there (god on, AI partners off: LP1 is solo); first 25 s by the group-5 nests for the Sepias (the route
to the Dongos deletes group 5)."""
import collections
import time

NAME = "s104: Dongos and Sepias run LP1's AI scripts (no LP2-only Dongo acts, Sepia walks end)"
NEEDS = None
TAGS = ("lp1", "s104", "akrid", "akai")
XFAIL = None

ROUTE = [(-5747, -17975, 2156), (-7469, -18057, 1564), (-10984, -18305, 536), (-14575, -17959, -1086),
         (-15761, -17239, -3067), (-17111, -17144, -5538), (-14437, -17140, -9693)]


def trace(s, classes, secs):
    entries, last, stuck, since = collections.Counter(), {}, 0, {}
    t0 = time.time()
    while time.time() - t0 < secs:
        for cls in classes:
            for u in s.units("--class", cls, "--raw", "--kind", "all") or []:
                w = s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x18)) or 0
                k = (cls, (w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)
                if last.get(u["addr"]) != k[:3]:
                    entries[k[:3]] += 1
                    last[u["addr"]] = k[:3]
                    since[u["addr"]] = time.time()
                elif k[1:] == (2, 0, 3) and time.time() - since[u["addr"]] > 15:
                    stuck += 1
                    since[u["addr"]] = time.time() + 1e9
        s.sleep(0.2)
    return entries, stuck


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.teleport(-5746.6, -17934.7, 2156.0, settle=0)
    s.sleep(2)
    s.teleport(-9800.0, -18275.0, 400.0, settle=0)
    e, stuck = trace(s, ("uAk0B",), 25)
    s.log("    uAk0B act entries: " + ", ".join("(%d, 0x%X) %d" % (k[1], k[2], v) for k, v in e.most_common(12)))
    s.number("sepia_stuck_walks", stuck)
    s.check("no Sepia stands in its walk's last step (2, 0) step 3 for 15 s", stuck == 0, n=stuck)
    s.check("Sepias back off (2, 8) (LP1)", e[("uAk0B", 2, 8)] >= 1, n=e[("uAk0B", 2, 8)])
    for p in ROUTE:
        s.teleport(*p, settle=0)
        s.sleep(2)
    s.teleport(-12400, -17150, -14800, settle=0)
    e, _ = trace(s, ("uAk09",), 40)
    s.log("    uAk09 act entries: " + ", ".join("(%d, 0x%X) %d" % (k[1], k[2], v) for k, v in e.most_common(16)))
    lp2only = sum(v for k, v in e.items() if k[1] == 0 and k[2] in (0x96, 0x97, 0x98))
    s.number("dongo_lp2_only_acts", lp2only)
    s.check("Dongos acted (LP1's idle (0, 0x90) seen)", e[("uAk09", 0, 0x90)] >= 1, n=e[("uAk09", 0, 0x90)])
    s.check("no LP2-only Dongo acts (0, 0x96 / 0x97 / 0x98) (LP1: never)", lp2only == 0, n=lp2only)
