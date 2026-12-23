"""Dead3 2026-12-10: the s223 tutorial Dongo (uAk09) wakes without LP2's eye drool. LP2's uAk09 asks for
act_ak09_gak_eye_yodare when it wakes (sPlanetEffect::requestProviderEffect, one per wake); LP1's uAk09 makes no drool
set (LP1u fxtrace from its drop to its hold: ak0910 at set-up, then ak0902 / ak0900 / ak__0b). lp1_fxtwin.py now has a
drop rule for it (twin.txt: act_ak09_gak_eye_yodare uAk09 drop), counted per rule in `fxtwin status` (Dead3).
  1. fresh s223, the squad's way to s1 (_squad3), the wake flag 13/16.
  2. 5 s after the wake: the drop rule caught LP2's drool request; when LP2 didn't ask this time, the door asks the
     same way (fxtwin request uAk09 eye_yodare); either way no act_ak09_gak_eye_yodare effect was made."""
NAME = "s223 tutorial Dongo wakes without LP2's eye drool (LP1 has none)"
NEEDS = None
TAGS = ("s223", "dongo_nodrool")
XFAIL = None

import os
import re
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def rule_hits(s):
    for line in s.call("fxtwin", "status").get("rules", []):
        if line.startswith("act_ak09_gak_eye_yodare uAk09"):
            m = re.search(r"\((\d+) ok", line)
            return int(m.group(1)) if m else 0
    return None


def run(s):
    Q.start(s)
    h0 = rule_hits(s)
    s.check("1. twin.txt has the drop rule for act_ak09_gak_eye_yodare (uAk09)", h0 is not None)
    seq = s.event_seq()
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    wake = fl.when(13, 16)
    for _ in range(20):
        if wake is not None:
            break
        fl.pull(); s.sleep(0.5); wake = fl.when(13, 16)
    s.check("1. s1 woke the tutorial Dongo (13/16)", wake is not None)
    s.sleep(5.0)
    h1 = rule_hits(s)
    made = [e for e in s.events(seq, "effect_spawned") if "yodare" in (e.get("efl") or "").lower()]
    dropped = (h1 or 0) - (h0 or 0)
    s.number("drool_requests_dropped", dropped)
    # Dead4 2026-12-22: LP2 doesn't ask for the drool at every wake (0 in a second run in the same session). When it didn't,
    # the door asks it the way LP2 does (fxtwin request: the Dongo's own provider, manager and info from its last request),
    # so the drop rule is always exercised; the case seen is reported.
    case = "lp2_asked"
    if dropped < 1:
        case = "door_asked"
        r = s.call("fxtwin", "request", "uAk09", "eye_yodare")
        s.check("2. (LP2 didn't ask this time) the door's drool request reached the drop rule", r.get("requested") and
                r.get("dropped_now", 0) >= 1, efl=r.get("efl"), idx=r.get("idx"), dropped_now=r.get("dropped_now"),
                error=r.get("error"))
        s.sleep(2.0)
        h1 = rule_hits(s)
        made = [e for e in s.events(seq, "effect_spawned") if "yodare" in (e.get("efl") or "").lower()]
        dropped = (h1 or 0) - (h0 or 0)
    s.number("drool_case", case)
    s.number("drool_requests_dropped", dropped)
    s.check("2. the drop rule caught the drool request (%s)" % case, dropped >= 1, dropped=dropped)
    s.check("2. no act_ak09_gak_eye_yodare effect made", not made, made=[e.get("efl") for e in made][:3])
