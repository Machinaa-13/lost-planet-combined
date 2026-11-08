r"""Stage2 2026-11-07 (Mirror's Mission 2 gap #9): LP1's timed radio list for Mission 2 (cMissionBase::play 0x009CE6C0
case 2) and the zone-message deferral (sAreaHit::deferMessage 0x00655D80: message 99 -> radio requests 2 and 4).
s105 h10 shows "We're screwed!" (99) through the list, then 100 ("Pirates. Their hideout must be nearby."); LP1 sets
mission [8] bits 2, 3, 4, 5 = 0x3C000000 (Mirror's LP1 run). Needs lpc\s105\mission.json from the new lp1_mission.py
(radio list + "also" deferral pairs) and a DLL with the Stage2 mission.cpp lines."""
NAME = "s105: Mission 2 radio list (h10: 99 then 100, [8] = 0x3C000000)"
NEEDS = None
TAGS = ("lp1", "mission", "s105", "radio", "stage2")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104")   # another mission first: mission flags and kind-1 one-shot events start fresh
    s.warp("lp1 105")
    seq = s.event_seq()
    s.ok("mission", "fire", "h10")
    a = s.wait_event("lp1_log", since=seq, timeout=10, text="*radio list: radio 33:99*")
    s.check("radio list shows message 99", a.get("ok"))
    b = s.wait_event("lp1_log", since=seq, timeout=10, text="*radio list: radio 33:100*")
    s.check("then message 100", b.get("ok"))
    m = s.ok("mission", "status")
    bits = m.get("radio_bits")
    s.check("mission [8] = 0x3C000000 (requests 2, 4 + done 3, 5, as LP1)", str(bits).upper() == "0X3C000000", bits=bits)
