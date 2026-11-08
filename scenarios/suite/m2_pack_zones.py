"""Fence 2026-11-07 (Mirror's Mission 2 gap #2): LP1 runs a mission pack's AreaSet zones and places the pack's
ObjSet whatever stage is loaded; our converter gave each zone / record to ONE stage by footprint (ties: the pack's
first stage), so s106's bridge groups 21 / 32 (16 uHm43) never woke (their zones went to s102) and s123's boss
group 20 (uVs30 + uVs31 + uHm43) stayed asleep (its wake zone s6 went to s124). Now (lp1_osf.assign overlap=True)
every stage whose footprint contains a zone / record gets it. Checks:
  s106: standing in s3 / s15 / s5 wakes groups 32 / 21 / 33 with LP1's head counts (12 / 4 / 8 uHm43 records);
  s123 entered directly: group 20 awake on arrival (s123's start lies in zone s6), the uVs30 boss alive;
  s124 -> s123 by LP1's stage jump (zone h1): group 20 awake after the jump.
Needs lpc\\s1xx\\ObjSet_lp1.osf + mission.json from lp1_osf.py / lp1_mission.py after Fence's change."""
NAME = "Mission 2: pack-wide spawn zones (s106 bridge groups, s123 boss group)"
NEEDS = None
TAGS = ("lp1", "mission", "s106", "s123", "fence")
XFAIL = None


def alive(s, g):
    m = s.ok("mission", "status")
    return (m.get("group_units") or {}).get(str(g), {}).get("alive", 0)


def humans(s, g):
    us = s.units("--class", "uHm43", "--kind", "all", "--limit", "0", "--fields", "mEnemySetFlagNo")
    return sum(1 for u in us if (u.get("fields") or {}).get("mEnemySetFlagNo") == g)


def awake(s, g):
    return g in (s.ok("mission", "status").get("groups_awake") or [])


def stand(s, name, x, y, z, g, want):
    was = awake(s, g)
    seq = s.event_seq()
    s.teleport(x, y, z)
    w = s.wait_event("lp1_log", since=seq, timeout=8, text="*group %d woken*" % g)
    s.check("%s wakes group %d%s" % (name, g, " (already awake from the arrival)" if was else ""), was or w.get("ok"))
    s.sleep(1.5)
    n = humans(s, g)
    s.number("s106_group%d_uHm43" % g, n)
    s.check("group %d: %d uHm43 (LP1's records on Normal)" % (g, want), n == want, n=n)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # --- s106: the bridge zones that used to be s102's
    s.warp("lp1 106")
    stand(s, "s106 zone s3", 6105.0, -14055.0, 8329.0, 32, 12)
    stand(s, "s106 zone s15", 6210.0, -14098.0, -13008.0, 21, 4)
    stand(s, "s106 zone s5", 6093.0, -14070.0, 18564.0, 33, 8)
    # --- s123 directly
    seq = s.event_seq()
    s.warp("lp1 123")
    evs = s.events(seq)
    w = [e.get("text") for e in evs if e.get("kind") == "lp1_log" and "group 20 woken" in (e.get("text") or "")]
    s.check("s123 direct entry: group 20 woken on arrival", bool(w), log=w[:1])
    s.sleep(1.5)
    n = alive(s, 20)
    s.number("s123_group20", n)
    s.check("s123: group 20 has live units", n > 0, n=n)
    vs30 = s.units("--class", "uVs30", "--kind", "all", "--limit", "0")
    s.number("s123_uVs30", len(vs30))
    s.check("s123: the uVs30 boss is there", len(vs30) >= 1)
    hm = s.units("--class", "uHm43", "--kind", "all", "--limit", "0")
    s.number("s123_uHm43", len(hm))
    # --- s124 -> s123 by LP1's jump zone h1
    s.warp("lp1 124")
    seq = s.event_seq()
    z = s.ok("mission", "zones")
    zones = z.get("zones") or z.get("hit") or []
    h1 = [q for q in zones if q.get("zone") == "h1" and q.get("jump") == "s123"]
    if not h1:
        s.check("s124 has jump zone h1", False, keys=sorted(z.keys()))
        return
    c = h1[0]["centre"]
    s.teleport(c[0], c[1] + 50.0, c[2])
    w = s.wait_event("lp1_log", since=seq, timeout=30, text="stage s123 loaded*")
    s.check("s124 h1 jumps to s123", w.get("ok"))
    w2 = s.wait_event("lp1_log", since=seq, timeout=10, text="*group 20 woken*")
    s.check("after the jump: group 20 woken", w2.get("ok"))
    s.sleep(2.0)
    n = alive(s, 20)
    s.number("s123_group20_after_jump", n)
    s.check("after the jump: group 20 has live units", n > 0, n=n)
