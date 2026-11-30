"""Flow5 2026-11-29 (notes/lp1-rules/stage-scripts.md section 13, LP1's continue re-arm table 0x0065B050).
LP1's Retry restores the checkpoint's enemy-set words (a group woken before the checkpoint stays gone: Flow4's rule),
then 0x0065B050 clears the bits of a few groups again when the continue point is within 5 m of a fixed point:
s111 h2 (420, 1552, -31761) -> group 6, the boss uAk40. In s111 the spawn zone s0 overlaps h2, and walking in from the
iris you can be in s0 before h2: the boss is awake at the checkpoint. Without the table a Retry would never make the
boss again (no boss, no mission clear).
Ours: mission.cpp + lp1_rearm.cpp ([LP1Test] ContinueRearm=1, door mission status groups_rearmed).
  1. s111, god + notarget: stand in s0 only (group 6 wakes), then in h2 only (checkpoint h2 with group 6 awake).
  2. die -> MISSION FAILED -> Retry: back at h2's point; group 6 re-armed (not spent) and woken again by s0; uAk40 there.
  3. off half: s0 -> h2 again (checkpoint h2, 6 awake), ContinueRearm=0, die -> Retry: group 6 spent, not woken."""
NAME = "s111 Retry at h2 with the boss awake: LP1's re-arm table makes group 6 again"
NEEDS = None
TAGS = ("continue", "flow5")
XFAIL = None

S0_ONLY = (1800.0, 1560.0, -33100.0)   # inside AreaSet s0 (wake 6), outside AreaHit h2 and s2
H2_ONLY = (900.0, 1560.0, -31900.0)    # inside h2 (continue point) and s2 (kill 5), outside s0
H2_POINT = (420.0, 1552.0, -31761.0)


def bosses(s):
    """awake uAk40 units (LP2 makes every group's units asleep at the load: +0xD80 bit 21 = dormant; s223_retry_h31)"""
    n = 0
    for u in s.units("--kind", "A", "--limit", "0", "--raw"):
        if u.get("class") != "uAk40" or not u.get("addr") or (u.get("life") is not None and u.get("life") <= 0):
            continue
        d = s.read("@%s+0xD80:u32" % u["addr"]) or 0
        if not (d >> 21) & 1:
            n += 1
    return n


def take_h2(s, tag):
    seq = s.event_seq()
    s.teleport(*S0_ONLY, settle=2.5)
    w = s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    st = s.ok("mission", "status")
    s.check("%s: s0 wakes group 6 before h2" % tag, w.get("ok") or 6 in st["groups_awake"], awake=st["groups_awake"],
            cp=st["checkpoint"].get("from"))
    s.teleport(*H2_ONLY, settle=2.0)
    st = s.ok("mission", "status")
    s.check("%s: checkpoint h2 with group 6 awake" % tag, st["checkpoint"].get("from") == "h2" and 6 in st["groups_awake"],
            cp=st["checkpoint"].get("from"), awake=st["groups_awake"])
    return st


def die_retry(s, tag):
    s.call("cheat", "god", "off")
    s.ok("mission", "die")
    r = s.wait("ui.lp1continue", "==", 2, timeout=15)
    s.check("%s: MISSION FAILED screen" % tag, r.get("ok"))
    seq = s.event_seq()
    s.ok("write", "ui.lp1continue", 1)
    r = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.check("%s: Retry: back in play" % tag, r.get("ok"))
    s.call("cheat", "god", "on")
    return seq


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ini("LP1Test.ContinueRearm", 1)
    s.warp("lp1 111")
    st = s.ok("mission", "status")
    s.check("on s111", st.get("stage") == "s111", stage=st.get("stage"))
    take_h2(s, "1")
    s.check("1. the boss uAk40 is there", bosses(s) >= 1, bosses=bosses(s))

    seq = die_retry(s, "2")
    s.sleep(3.0)
    st = s.ok("mission", "status")
    p = st["checkpoint"].get("pos") or [0, 0, 0]
    d = sum((a - b) ** 2 for a, b in zip(p, H2_POINT)) ** 0.5
    s.number("retry_cp_from_h2_point_cm", d, " cm")
    s.check("2. back at h2's continue point", d < 50, cp=st["checkpoint"].get("from"), pos=p)
    s.check("2. group 6 re-armed by LP1's table (not spent)", 6 in st.get("groups_rearmed", []) and 6 not in st.get("groups_spent", []),
            rearmed=st.get("groups_rearmed"), spent=st.get("groups_spent"))
    re = s.events(seq, "lp1_log")
    s.check("2. the re-arm is logged (LP1 0x0065B050)", any("re-armed (LP1 0x0065B050)" in e.get("text", "") for e in re),
            lines=[e.get("text") for e in re if "re-arm" in e.get("text", "")][:3])
    woke = [e.get("text") for e in re if "group 6 woken" in e.get("text", "") or "group 6 already awake" in e.get("text", "")]
    s.check("2. s0 wakes group 6 again after the Retry (LP1)", bool(woke) and 6 in st["groups_awake"], woke=woke[:2], awake=st["groups_awake"])
    nb = bosses(s)
    s.number("bosses_after_retry", nb)
    s.check("2. the boss uAk40 is there again", nb >= 1, bosses=nb)

    # off half: without the table group 6 stays spent (Flow4's rule alone). h2 is a one-shot zone (continue point: its
    # fired byte stays set) and fired again at the Retry's load before s0 woke 6, so start s111 afresh for a new h2
    s.warp("lp1 111", fresh=True)
    take_h2(s, "3")
    s.ini("LP1Test.ContinueRearm", 0)
    seq = die_retry(s, "3")
    s.sleep(3.0)
    st = s.ok("mission", "status")
    s.check("3. ContinueRearm=0: group 6 spent, not re-armed", 6 in st.get("groups_spent", []) and not st.get("groups_rearmed"),
            rearmed=st.get("groups_rearmed"), spent=st.get("groups_spent"))
    woke = [e.get("text") for e in s.events(seq, "lp1_log") if "group 6 woken" in e.get("text", "")]
    s.check("3. ContinueRearm=0: group 6 not woken", not woke and 6 not in st["groups_awake"], woke=woke[:2], awake=st["groups_awake"])
