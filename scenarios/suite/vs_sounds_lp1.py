r"""Sound9 2026-11-29 (parity m01-AU13 VS side, m01-AU07): a VS's own sounds on LP1 stages are LP1's.
LP1 plays a VS's motion SEs from its class bank (slot 0: uVs00 / uVs08 VS_0000, uVs04 / uVs05 VS_0400; playMotionSe
0x0068DDF0 by motion number and frame), and has no VS voice bank. The s223 bay uVs00's entry runs vs00_mot 0x74 / 0x75
(VS_0000 6 / 44, 7 / 66 / 90 / 44: lp1_unitsfx.py's vmse rows). Ours before: LP2's VS banks
(sound\se\VS\VS_0000 / VS_0400 / VS_0500, LP2's motion numbers) and LP2's VS computer voice (VS_VO_MALE_A01 /
VS_VO_FEMALE_A01). Now: lp1_unitsfx.cpp VsMotionSe / VsDrop ([LP1Test] UnitSfx), data lp1_unitsfx.py."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s223_vs_board as B   # noqa: E402  (board(), skip_demos(), BAY_VS)

NAME = "VS sounds on LP1 stages: LP1's VS bank by LP1's motion events, no LP2 VS bank / VS voice"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "vs", "vssound")
XFAIL = None


def sounds(s, seq):
    lp1, lp2 = [], []
    for e in s.events(seq) or []:
        p = (e.get("path") or "").lower()
        if e.get("kind") == "cue_se" and "\\sound\\unit\\vs_" in p:
            lp1.append((p.split("\\")[-1], e.get("request")))
        # LP2's VS class banks and VS voice (LP2's VS_COMMON stays: LP1 has a VS_COMMON of its own, slot 3, class code)
        if e.get("kind") == "cue_sev" and (p.startswith("sound\\se\\vs\\") or p.startswith("sound\\se\\vs_voice")):
            lp2.append(p)
    return lp1, lp2


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))

    # 1. s223's bay uVs00: the entry (LP1 vs00_mot 0x74 / 0x75), then a short walk
    s.warp("lp1 104")
    s.warp("lp1 223")
    B.skip_demos(s)
    s.sleep(2.0)
    seq = s.event_seq()
    rows = B.board(s, (B.BAY_VS[0], B.BAY_VS[1] + 40, B.BAY_VS[2] - 170), 5.0)
    s.check("s223: in the bay VS", any("Vs" in str(r[1]) for r in rows))
    s.call("write", "dev.keys", 1)
    s.sleep(2.5)
    s.call("write", "dev.keys", 0)
    s.sleep(1.0)
    lp1, lp2 = sounds(s, seq)
    got = sorted({r for b, r in lp1 if b == "vs_0000"})
    s.number("s223_vs0000_requests", len(lp1))
    s.check("s223: LP1's VS_0000 plays (motion SEs of the entry / walk)", len(lp1) > 0, requests=got)
    # LP1 (Board2, game\LP1u): the parked VS plays 0x74 through the entry, then 0x75 for its 0x0105 settle
    entry = {6, 44, 7, 66, 90}
    s.check("s223: the entry's LP1 SEs (vs00_mot 0x74: 6 / 44, 0x75: 7 / 66 / 90 / 44)",
            entry <= set(got), have=sorted(entry & set(got)), want=sorted(entry))
    s.check("s223: no LP2 VS bank or VS voice", not lp2, lp2=sorted(set(lp2)))

    # 2. s104's uVs05: entry, walk, get-off (VS_0400; LP2 had VS_0500 + VS_VO_MALE_A01)
    s.warp("lp1 104")
    B.skip_demos(s)
    s.sleep(2.0)
    us = s.call("units", "list", "--kind", "V", "--class", "uVs05").get("units", [])
    s.check("s104 has its uVs05", bool(us))
    if not us:
        return
    v = us[0]["pos"]
    q = s.call("read", "unit:%s.mQuat" % us[0]["ref"]).get("value") or [0, 0, 0, 1]
    yaw = 2 * math.atan2(q[1], q[3])
    seq = s.event_seq()
    B.board(s, (v[0] - 170 * math.sin(yaw), v[1] + 40, v[2] - 170 * math.cos(yaw)), 5.0)
    s.call("write", "dev.keys", 1)
    s.sleep(2.0)
    s.call("write", "dev.keys", 0)
    s.sleep(0.5)
    s.sleep(1.0)
    s.call("write", "dev.keys", 128)    # the action key: get off (as vs_exit_lp1.py)
    s.sleep(0.3)
    s.call("write", "dev.keys", 0)
    s.sleep(2.5)
    lp1, lp2 = sounds(s, seq)
    s.number("s104_vs0400_requests", len(lp1))
    s.check("s104: LP1's VS_0400 plays for uVs05 (LP1's uVs05 loads VS\\VS04\\VS_0400)", any(b == "vs_0400" for b, _ in lp1),
            requests=sorted({r for _, r in lp1}))
    s.check("s104: no LP2 VS bank (VS_0500) or VS voice (VS_VO_MALE_A01)", not lp2, lp2=sorted(set(lp2)))
