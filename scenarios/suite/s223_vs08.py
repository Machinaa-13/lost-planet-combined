"""Squad3 2026-11-24 (WP-E, parity s223-SQ02 / s223-VI10): LP1's tan uVs08 (record 5) drawn with LP1's vs08 model.
Known failure: lp1_vs08.py converts vs08 onto LP2's vs00 skeleton and lp1_squadlook.cpp sets it on the one uVs00 that
stands in for it ([LP1Test] Lp1Vs08Model=1): mpModel reads back lpc\\vs\\vs08\\vs08_full, but the VS still draws LP2's
vs00 (Props2 2026-11-08; not found by Squad3 either). The check: the swap is on by default and the model is set.
Note (Squad3): the tan VS in Eye's cp3 shot of real LP1 stands where YOUR uVs00 stands (715 2198 -55034), so LP1's own
vs00 is tan too; the squad's uVs08 had already left the bay (s223_squad_vs_route.py)."""
NAME = "s223 uVs08 look: LP1's vs08 model on the squad's VS"
NEEDS = None
TAGS = ("lp1", "s223", "squad")
XFAIL = "the per-unit model swap doesn't change what LP2 draws for a VS (Lp1Vs08Model stays 0): open"

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    on = None
    try:
        import configparser
        c = configparser.ConfigParser(strict=False)
        c.read(os.path.join(r"D:\Lost Planet Combined\game", s.copy, "LPC.ini"), encoding="utf-8-sig")
        on = c.get("LP1Test", "Lp1Vs08Model", fallback="0")
    except Exception:  # noqa
        pass
    s.check("Lp1Vs08Model on by default", str(on) not in ("0", "None", ""), value=on)
    lines = [e for e in s.events(0, "lp1_log") if "squadlook: LP1's uVs08" in e.get("text", "")]
    s.check("the vs08 model was set on record 5's unit", any("model set" in e.get("text", "") for e in lines),
            lines=[e.get("text") for e in lines[-2:]])
