r"""Foes 2026-12-02 (parity s104-EN08): s104's Sepias (uAk0B) run LP1's AI script (lp1_ak0b.cpp, data
lp1-port\lp1_ak0b_ai.py). Real LP1 (game\LP1n, work\scratch\foes\sepia_lp1_a.json: by the group-5 nests, 60 s, god on):
idle (0, 0), bites (1, 0..2), back-offs (2, 8), never LP2's bites (1, 3..5). Ours before: LP2's AI system, (0, 2) and
(2, 9) most of the time, (1, 3..5) 40x, no (2, 8). Here 30 s at the same spot, AI partners off (LP1 is solo)."""
import collections
import time

NAME = "s104: Sepias run LP1's AI script (back-offs, LP1's bites, no LP2-only acts)"
NEEDS = None
TAGS = ("lp1", "s104", "akrid", "sepia")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 111")
    s.warp("lp1 104")
    s.teleport(-5746.6, -17934.7, 2156.0, settle=0)   # zone s4: wakes group 5
    s.sleep(2)
    s.teleport(-9800.0, -18275.0, 400.0, settle=0)
    entries, last, t0 = collections.Counter(), {}, time.time()
    while time.time() - t0 < 30:
        for u in s.units("--class", "uAk0B", "--raw", "--kind", "all") or []:
            w = (s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x18)) or 0) >> 8
            k = (w & 0xFF, (w >> 8) & 0xFF)
            if last.get(u["addr"]) != k:
                entries[k] += 1
                last[u["addr"]] = k
        s.sleep(0.25)
    s.log("    act entries: " + ", ".join("(%d, 0x%X) %d" % (k[0], k[1], v) for k, v in entries.most_common(12)))
    lp2only = sum(v for (m, a), v in entries.items() if m == 1 and a in (3, 4, 5))
    s.number("lp2_only_bites", lp2only)
    s.check("no LP2-only bites (1, 3..5) (LP1: never)", lp2only == 0, n=lp2only)
    s.check("LP1's back-off (2, 8) seen", entries[(2, 8)] >= 1, n=entries[(2, 8)])
    s.check("(2, 9) not the main act any more (LP1 11 of 260)", entries[(2, 9)] * 4 < sum(entries.values()),
            n=entries[(2, 9)], total=sum(entries.values()))
