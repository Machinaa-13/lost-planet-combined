"""Fence 2026-11-07 (Mirror's Mission 2 gap #1): s105 ended the mission ~5 s after AreaSet zone s30 woke group 80:
1-08's VS FSM e001 -> Event Sync Flag 0 -> 1-08's area FSM ea002 "Flag Set" Type 3 No 0 -> clearArea 0x0084DBC0(0)
-> LP2's results scene. LP1 leaves a VS standing there. lp1_lp2clear.cpp drops LP2's own area clear on LP1 stages
([LP1Test] LP2ClearGate=1); LP1 clears stay the mission runtime's. Checks: stand in s30 for 20 s, still in s105 /
aArea_1_08, no aCampaignResult; our own clear request (door ui.clear, from our DLL) is NOT dropped is not tested here
(it would end the stage)."""
NAME = "s105: LP2's own area clear doesn't end an LP1 stage (zone s30, group 80)"
NEEDS = None
TAGS = ("lp1", "mission", "s105", "fence")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 105")
    seq = s.event_seq()
    s.teleport(6125.0, -14034.0, -4907.0)
    w = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 80 woken*")
    s.check("zone s30 wakes group 80", w.get("ok"))
    s.sleep(20.0)
    evs = s.events(seq)
    scenes = [e.get("scene") for e in evs if e.get("kind") == "scene"]
    drops = [e.get("text") for e in evs if e.get("kind") == "lp1_log" and "fence: LP2 area request" in (e.get("text") or "")]
    for d in drops[:3]:
        s.log("   " + d)
    st = s.ok("status")
    s.number("lp2_clear_requests_dropped", sum(1 for d in drops if "DROPPED" in d))
    s.check("no scene change (no aCampaignResult)", not scenes, scenes=scenes)
    s.check("still in aArea_1_08", st.get("scene") == "aArea_1_08", scene=st.get("scene"))
    m = s.ok("mission", "status")
    s.check("LP1 stage s105 still loaded", m.get("stage") == "s105", stage=m.get("stage"))
