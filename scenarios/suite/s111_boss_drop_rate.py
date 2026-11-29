r"""Board3 2026-11-28 (parity s111-EN03): how often s111's uAk40 drops from the ceiling onto you, as real LP1 (game\LP1u,
work\scratch\board3\lp1_boss_a.json / lp1_boss_b_nt.json; Hive2's work\scratch\hive2\lp1b\boss_poll.json):
  - from Hive2's s0 platform spot (874, 1579, -32286), not shooting: act (2, 0x40) step 2 (the crawl) 1.38 s after the
    wake, the drop (step 3) 3.64 / 3.80 / 3.6 s into the crawl (also with LP1's notarget on), then uAk15's ground AI for
    the rest of 90 s: ONE drop, it never goes back up to the ceiling in that time.
Ours: lp1_boss.cpp's drop assist lends +0xEB8 bit 0 after BossDropEvery 3.6 s of crawling (LP2's own bit comes ~15-17 s
in: measured with the assist off). Its log counted every frame the bit was lent ("28,900 drop attacks" in one session):
it now counts drops that start (step 2 -> 3)."""
import time

NAME = "s111: uAk40 drops once, ~3.6 s into its ceiling crawl, then fights on the ground (LP1's rate)"
NEEDS = None
TAGS = ("lp1", "s111", "boss")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.write("cheat.notarget", 0)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 111")
    seq = s.event_seq()
    s.teleport(874, 1579, -32286, settle=1.0)
    b, t0 = None, time.time()
    while time.time() - t0 < 10 and not b:
        us = s.units("--class", "uAk40", "--raw")
        b = us[0] if us else None
        s.sleep(0.2)
    s.check("uAk40 there after the wake", b is not None)
    if not b:
        return
    A = int(b["addr"], 16)
    rows, last, t0 = [], None, time.time()
    while time.time() - t0 < 40:
        w = s.read("@0x%X:u32" % (A + 0x18)) or 0
        k = ((w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)
        if k != last:
            rows.append((round(time.time() - t0, 2),) + k)
            last = k
        s.sleep(0.05)
    crawl, drops, spans = None, [], []
    for t, mode, act, step in rows:
        ceil = mode == 2 and act == 0x40
        if ceil and step == 2 and crawl is None:
            crawl = t
        elif crawl is not None and not (ceil and step == 2):
            spans.append(round(t - crawl, 2))
            if ceil and step in (3, 4):
                drops.append(t)
            crawl = None
    s.log("    acts: " + ", ".join("%.2f (%d, 0x%02X) %d" % r for r in rows[:16]))
    s.number("drops_40s", len(drops))
    if spans:
        s.number("crawl_before_drop", spans[0], " s (LP1 3.64 / 3.80 / 3.6)")
    s.check("one drop in 40 s (LP1: one, then the ground fight)", len(drops) == 1, drops=drops, spans=spans)
    s.check("the drop 3.0..4.4 s into the crawl (LP1 3.6-3.8 s)", bool(spans) and 3.0 <= spans[0] <= 4.4, spans=spans)
    ev = s.call("events", "since", str(seq), "--match", "text=*drop attack on you*", "--limit", "4000").get("events", [])
    s.check("the drop log counts drops, not lent frames (one count step in 40 s)", len(ev) == 1,
            lines=[e.get("text", "")[-40:] for e in ev[:5]], n=len(ev))
