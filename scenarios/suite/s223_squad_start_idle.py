r"""Squad12 2026-12-02: s223 at the start: members 1 and 2 stand at the lock door in LP1's act (2, 0x10) random idle.
Real LP1 (game\LP1x, new game, t ~60 s, before h3): members 1 / 2 (17336 / 17400, 1488, -50169 / -50190) in act 0x1002
facing the door (yaw -180), the gun held low (hm04 idles 0x310..0x314, looping while the act holds); member 3 in act 0 at
(17212, 1488, -50100) facing -80, gun at the shoulder; the leader in (2, 0) at his grapple foot. Their script
(0x00C72338) says CMD B 0x10 every frame until 14/0.
Ours before: SquadHandSignals=1 skipped 0x10 (LP2's alert stance); with 2 the gesture paused the brains of the two
before LP2 had set their units up (act 0xFFFF): they were never drawn. Now 2 is the default and a gesture waits for an
awake body (lp1_events.cpp / lp1_squad.cpp)."""
NAME = "s223 squad: the two men at the lock door stand in LP1's (2, 0x10) idle at the start"
NEEDS = None
TAGS = ("lp1", "s223", "squad12", "handsignals")
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    s.sleep(6.0)
    got = {}
    for m in Q.squad(s).get("members", []):
        if m.get("group") != 50 or m.get("vs") or not m.get("unit"):
            continue
        mot = (s.read("@0x%s+0x2A4:u32" % m["unit"]) or 0) & 0xFFFF
        got[m.get("member")] = dict(awake=m.get("awake"), act=m.get("actNo"), mot="%04X" % mot,
                                    pos=[round(v) for v in (m.get("pos") or [])], yaw=m.get("yaw"))
    for i in (1, 2):
        g = got.get(i) or {}
        s.check("member %d set up and drawn (awake; was act 0xFFFF)" % i, bool(g.get("awake")), member=g)
        s.check("member %d in act (2, 0x10) (LP1 0x1002)" % i, str(g.get("act", "")).upper().endswith("1002"), member=g)
        s.check("member %d plays an LP1 idle 0x310..0x314 (bank 0xE)" % i, g.get("mot", "") in ("0E10", "0E11", "0E12", "0E13", "0E14"),
                member=g)
        s.check("member %d at its LP1 spot by the door (within 1 m)" % i,
                bool(g.get("pos")) and abs(g["pos"][1] - 1488) < 60 and -50260 < g["pos"][2] < -50100, member=g)
    s.check("member 3 stands in act 0 (LP1: gun at the shoulder)", str((got.get(3) or {}).get("act", "")).upper().endswith("0000"),
            member=got.get(3))
