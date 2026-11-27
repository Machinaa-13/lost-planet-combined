"""Squad3 2026-11-24 (WP-E, parity s223-SQ02 / s223-VI10): LP1's tan uVs08 (record 5) drawn with LP1's vs08 model.
VsModel 2026-11-25: fixed. lp1_vs08.py writes LP1's VS models in LP2 vs00's own rigid layout (the old 4-weight human
layout drew nothing on a VS), and lp1_squadlook.cpp hands the model out in uVs00's set-up (Lp1Vs08Model=3, the
default). The check: the swap is on (default 3), the record-5 unit was set up with LP1's model, and its model pointer
still is LP1's. VsLook 2026-11-26: LP1's class uVs08 draws the model FILE vs00 (LP1 uVs08::vfunc_32 -> 0x00801210 loads
model\vs\vs00\vs00; class uVs00 loads vs08), so the squad's VS now wears lpc\vs\vs00\vs00_full. Bay VS: s223_vs_models.py."""
NAME = "s223 uVs08 look: LP1 class uVs08's model (file vs00) on the squad's VS"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "vsmodel")
XFAIL = None

import os
import re
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    # VsLook 2026-11-26: an LP1 stage first, so the door's lp1_log feed is running before s223's units are set up (its
    # first poll only takes a baseline: on a fresh start the set-up lines of the first LP1 load were never events)
    s.warp("lp1 104")
    seq = s.event_seq()
    Q.start(s)
    on = None
    try:
        import configparser
        c = configparser.ConfigParser(strict=False)
        c.read(os.path.join(r"D:\Lost Planet Combined\game", s.copy, "LPC.ini"), encoding="utf-8-sig")
        on = c.get("LP1Test", "Lp1Vs08Model", fallback="3")
    except Exception:  # noqa
        pass
    s.check("Lp1Vs08Model on (default 3)", str(on) == "3", value=on)
    lines = [e.get("text", "") for e in s.events(seq, "lp1_log") if "squadlook: LP1's uVs08 set up" in e.get("text", "")]
    s.check("record 5's unit was set up with LP1 class uVs08's model (file vs00)",
            any("with LP1's model" in t and "vs00_full" in t for t in lines), lines=lines[-2:])
    m = re.search(r"unit ([0-9A-F]+), mpModel ([0-9A-F]+) \(LP1 model ([0-9A-F]+)", lines[-1] if lines else "")
    if m:
        now = s.read("@0x%X:u32" % (int(m.group(1), 16) + 0xE0), default=0)
        s.check("its model is still that LP1 model", now == int(m.group(3), 16), now=hex(now or 0), want="0x" + m.group(3))
