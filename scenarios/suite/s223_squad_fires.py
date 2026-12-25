"""Squad3 2026-11-24 (WP-C, parity s223-SQ04 / s223-FL06 / s223-FL16): Wayne's squad fights s223's tutorial Akrid as
in real LP1. Real LP1 (game\\LP1i, work\\scratch\\squad3\\lp1_akrid1.json; same steps): group 20 wakes with 13/16 at s1,
the squad lands from h22's ledge, targets the uAk09, first round 5.8 s after the wake, it dies at 11.6 s (Mirror's run
11.9 s); 13/15 (+ 1/1, 2/1) in the frame of its death, never on the first hits; the leader's 14/1 4 s later (5.2 s with LP1's hint page 2 closed at once).
Before: 13/15 fired 2 s after the wake with nobody shooting (a life-0 read of another group-20 unit), our squad never
fired (LP2's brain held the target and idled), so "Finish it off." (2:4 at h11) could not show.
Ours: LP1's fight commands (lp1_events.cpp) carried out by lp1_squad.cpp (target, aim, fire slot 0, advance, turn).
Guard1 2026-12-22 (rows that had no test, checked on the way, same run):
- s223-FL16: you reach h11 10 s after the wake (LP1's tour), before the Akrid dies: "Finish it off." (2:4) + voice 4.
- s223-AU06: the first door's motor / clunk OM_8317 12 -> 13, played at the door (LP1: 0.83-0.84 s apart, run4 baseline).
- m01-AU07 / AU08 / AU09: LP1's own banks are heard by then (LP1's cue baseline has every one of them by this step) and
  none of LP2's player / squad / rifle banks.
- m01-VI15: the squad's anchor shots and anchor hits make LP1's sets hm__30 / wp0000, human hits hm__04 + em__01."""
NAME = "s223 squad fires: the tutorial Akrid dies under the squad's fire on LP1's timing, 13/15 at its death"
NEEDS = None
TAGS = ("lp1", "s223", "squad")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402
import _guard as G  # noqa: E402

H11 = (16842, -27, -55753)   # LP1's tour point in zone h11


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    s.ok("fxtwin", "census", "reset")
    cues = G.Cues(s, "s223")
    Q.walk(s, Q.TO_S1, fl, every=cues.pull)
    t_wake = fl.wait(13, 16, every=cues.pull)   # Squad7 2026-12-24: the event can come a moment after the walk
    s.check("s1 woke the tutorial Akrid (13/16)", t_wake is not None)
    if t_wake is None:
        return
    first_shot = None
    at_h11 = None
    t_end = time.time() + 30
    while time.time() < t_end:
        fl.pull()
        cues.pull()
        if at_h11 is None and time.time() - fl.t0 - t_wake >= 9.5:
            s.teleport(H11[0], H11[1] + 30, H11[2], settle=0)
            at_h11 = time.time() - fl.t0
        if first_shot is None:
            shots = sum(m.get("shots", 0) for m in Q.squad(s).get("members", []) if not m.get("vs"))
            if shots:
                first_shot = time.time() - fl.t0 - t_wake
        if fl.when(14, 1) is not None:
            break
        s.sleep(0.25)
    fl.pull()
    t_dead = fl.killed("uAk09")
    t_15 = fl.when(13, 15)
    t_141 = fl.when(14, 1)
    sq = Q.squad(s)
    shooters = [m["id"] for m in sq.get("members", []) if not m.get("vs") and m.get("shots", 0) > 0]
    s.number("first_round_after_wake", first_shot if first_shot is not None else -1, " s")
    s.number("dead_after_wake", (t_dead - t_wake) if t_dead else -1, " s")
    s.number("members_that_fired", len(shooters))
    s.check("the squad fires at it (LP1: first round 5.8 s after the wake)", first_shot is not None and 2.0 <= first_shot <= 9.0,
            first=first_shot, want="2..9 s")
    s.check("at least 4 members fired (LP1: 6)", len(shooters) >= 4, members=shooters)
    s.check("the squad kills it (LP1: 9.8-19.0 s after the wake in 7 runs; Squad10 2026-11-29)", t_dead is not None and 8.0 <= t_dead - t_wake <= 20.0,
            dead=(t_dead - t_wake) if t_dead else None, want="8..20 s")
    s.check("13/15 comes with its death, not before (LP1 cThinkEmAk09 reaction in the death frame)",
            t_15 is not None and t_dead is not None and abs(t_15 - t_dead) < 1.0, t15=t_15, dead=t_dead)
    s.check("the leader's 14/1 after 13/15 (LP1 4 s of script + its hint page: 5.2 s with the page closed at once)",
            t_141 is not None and t_15 is not None and 2.5 <= t_141 - t_15 <= 9.0,
            gap=(t_141 - t_15) if (t_141 and t_15) else None)
    # LP1's tour teleport makes Wayne land and turn (his boot steps); the door's doesn't: walk him 1.5 s instead
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.call("write", "dev.keys", 1)
    cues.wait(1.5)
    s.call("write", "dev.keys", 0)
    cues.wait(1.0)
    guard_rows(s, cues, at_h11, t_dead, t_15)


# LP1's s223 SceneBox zones (SUCCESS 0x80: colour, intensity, rate) at five spots
ZONES = [("hangar", (3000, 86, -50250), "404038", 0.8, 0.8), ("stair corridor", (10370, 1000, -60630), "dee3e4", 1.17, 0.8),
         ("hall", (16900, -14, -53500), "4b555f", 0.5, 0.8), ("start yard", (19497, 30, -49331), "686c73", 0.7, 0.9),
         ("capsule hall", (16900, -27, -54500), "383b3f", 0.33, 0.93)]
S3 = (18075, 1990, -50250, 17475, 1590, -50850, 50)      # LP1 shot work\\scratch\\lumen9\\lp1probe\\s223_s3_all.jpg
VOID = (1190, 420, 1275, 600)                            # LP1 there: RGB 0.1 / 1.0 / 1.0

def guard_rows(s, cues, at_h11, t_dead, t_15=None):
    # s223-FL16. LP1: h11 fires before the kill in every run (kill 12.1-19.0 s after the wake, h11 at ~10 s)
    # Squad7 2026-12-24: LP1's zone h11 is CHECK 4 with FLAG1 13/15 CTRL 0 (lpc\s223\mission.json, LP1's rAreaHitLayout):
    # its message only comes while 13/15 (the Akrid's death) is still clear. When the squad kills it before you reach
    # h11 (ours 9.1 s after the wake in 2 of 6 runs, you arrive at 9.5 s; LP1's 7 runs 9.8-19.0 s) LP1 says nothing.
    s.number("h11_before_kill_s", (t_dead - at_h11) if (t_dead and at_h11) else -1, " s")
    lines = [e for e in cues.ev if e.get("kind") == "lp1_radio" and e.get("key") == "2:4"]
    v4 = cues.times("voice 4")
    dead_first = t_15 is not None and at_h11 is not None and t_15 < at_h11 - 0.3
    close = t_15 is not None and at_h11 is not None and abs(t_15 - at_h11) <= 0.3   # the same few frames: either is LP1's
    if dead_first:
        s.check("s223-FL16: the Akrid died before h11 (13/15 set): no 'Finish it off.', no voice 4 (LP1 h11 CHECK 4)",
                not lines and not v4, lines=[e.get("text") for e in lines][:2], voice4=len(v4), h11=at_h11, t15=t_15)
    elif close:
        s.check("s223-FL16: h11 in the Akrid's death frames: 'Finish it off.' and voice 4 both or neither",
                (len(lines) >= 1) == (len(v4) == 1) and len(v4) <= 1, lines=len(lines), voice4=len(v4), h11=at_h11, t15=t_15)
    else:
        s.check("s223-FL16: h11's 'Finish it off.' (2:4) shows, voice 4 with it", len(lines) >= 1 and len(v4) == 1,
                lines=[e.get("text") for e in lines][:2], voice4=len(v4), h11=at_h11, dead=t_dead)
    # s223-AU06
    motor = [e for e in cues.ev if e.get("kind") == "cue_se" and "om_8317" in (e.get("path") or "").lower()]
    m12 = [e["t"] for e in motor if e.get("request") == 12]
    m13 = [e["t"] for e in motor if e.get("request") == 13]
    gap = (m13[0] - m12[0]) if (m12 and m13) else None
    s.check("s223-AU06: the door's motor (12) then clunk (13) 0.84 s later (LP1 0.83-0.84)", gap is not None and abs(gap - 0.84) <= 0.2,
            gap=gap, n12=len(m12), n13=len(m13))
    s.check("s223-AU06: at the door, not flat (positional bank, sub 1)", bool(motor) and all(e.get("sub") == 1 for e in motor),
            paths=sorted({e.get("path") for e in motor}))
    # m01-AU07 / AU08 / AU09
    lp1, lp2 = cues.banks()
    tot = {b: G.bank_total(lp1, b) for b in ("MT_FOOT_HM41", "MT_FOOT_BOOTS", "MT_CONC", "MT_METAL", "WP_0000", "WP_0100",
                                             "WP_COMMON_00", "HM_0000", "HM_4100", "HM_COMMON_00")}
    s.log("    LP1 banks: %s   LP2 banks: %s" % (tot, dict(lp2)))
    s.check("m01-AU07: LP1's step and floor banks play (LP1: all four by h11)",
            all(tot[b] > 0 for b in ("MT_FOOT_HM41", "MT_FOOT_BOOTS", "MT_CONC", "MT_METAL")), **{b: tot[b] for b in list(tot)[:4]})
    s.check("m01-AU08: LP1's weapon banks play (anchor WP_0000, MG shot WP_0100 1, hits WP_COMMON_00 0)",
            tot["WP_0000"] > 0 and lp1[("WP_0100", 1)] > 0 and lp1[("WP_COMMON_00", 0)] > 0,
            WP_0000=tot["WP_0000"], WP_0100_1=lp1[("WP_0100", 1)], WP_COMMON_00_0=lp1[("WP_COMMON_00", 0)])
    s.check("m01-AU09: LP1's human banks play (Wayne HM_0000, squad HM_4100, HM_COMMON_00)",
            all(tot[b] > 0 for b in ("HM_0000", "HM_4100", "HM_COMMON_00")), **{b: tot[b] for b in list(tot)[7:]})
    s.check("m01-AU07..09: none of LP2's player / squad / rifle banks (LP1 has none)", not lp2, lp2=dict(lp2))
    # m01-VI15
    cen = {r["key"].lower(): r for r in s.ok("fxtwin", "census").get("census", [])}

    def made(name, but="\0"):
        rs = [r for k, r in cen.items() if name in k and but not in k]
        return sum(r["n"] for r in rs), sum(r["twinned"] for r in rs)
    shot, hit, hurt = made("act_hm___ikd_anchorshot"), made("grn_wp00_ikd_anchor_chikei", but="uwp00|40|"), made("dmg_hm___ikd_chakudandmg")
    s.number("human_hits", hurt[0])
    s.check("m01-VI15: every anchor shot makes LP1's hm__30", shot[0] > 0 and shot[1] == shot[0], asked=shot[0], lp1=shot[1])
    # request 0x40 of the same set is the rope itself, not a hit: LP2 draws it (Pirate2 2026-12-24, lp1_fxtwin.py)
    s.check("m01-VI15: every anchor hit makes LP1's wp0000", hit[0] > 0 and hit[1] == hit[0], asked=hit[0], lp1=hit[1])
    s.check("m01-VI15: no human hit keeps LP2's set (LP1 hm__04 + em__01)", hurt[1] == hurt[0], asked=hurt[0], lp1=hurt[1])
    # s223-VI12 / s223-VI02
    bad = G.zones(s, ZONES)
    s.check("s223-VI12: effects take LP1's zone colour at 5 spots", not bad, off=bad)
    if not s.check("full LP1 look on for the LP1 shot", G.full_look(s)):
        return
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.write("shot.hideHud", 1)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *S3)
    s.sleep(3.0)
    f = s.shot()
    rgb, _, _ = G.region(G.picture(f), VOID)
    s.check("s223-VI02: the void beside the walkway is black (LP1 0 / 1 / 1; teal before)", max(rgb) <= 6, rgb=rgb, file=f)
