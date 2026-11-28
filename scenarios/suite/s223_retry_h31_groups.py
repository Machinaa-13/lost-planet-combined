"""Flow4 2026-11-26 (parity m01-FL21, the open half: a group woken BEFORE a mid-stage checkpoint). Real LP1 (game\\LP1r,
work\\scratch\\flow4\\lp1_h31_retry.json): fresh s223, zones s3 (group 90) and s7 (group 41), then h31 (checkpoint,
13/23); die, Retry: LP1 clears every unit and makes only the stage's base set (group 0) plus group 110 (woken at the
continue point); groups 50 / 60 / 90 / 41 stay gone: cInfoGame::loadContinue restores their enemy-set bits, so their
spawn zones never wake them again (0x00402008 / 0x20 unchanged after the Retry).
Ours ([LP1Test] ContinueSpentGroups=1): the groups awake at the checkpoint are 'spent' after the continue: their zones
don't wake them, nothing of them is awake or drawn.
  1. fresh s223, god + notarget: s3, s7, h31 (checkpoint h31) -> groups 90 and 41 awake.
  2. die -> MISSION FAILED -> Retry: back at h31's continue point, 13/23 kept.
  3. groups 50 / 60 / 90 / 41 spent (door mission status groups_spent), none of them awake; no awake unit of theirs.
  4. standing in s3 and s7 again wakes nothing (LP1: their bits are still set)."""
NAME = "s223 Retry at h31: groups woken before the checkpoint stay gone (LP1's restored enemy-set bits)"
NEEDS = None
TAGS = ("s223", "continue_h31")
XFAIL = None

SPENT = (50, 60, 90, 41)


def awake_units(s, groups):
    """units of these ObjSet groups that are there for the player: characters not dormant (+0xD80 bit 21, asleep),
    any object / weapon (objwake makes a sleeping group's objects only at its wake). Group = unit +0xCD1 (compare.py)."""
    n = {}
    for u in s.units("--kind", "HVAOW", "--limit", "0", "--raw"):
        if u.get("you") or not u.get("addr"):
            continue
        g = s.read("@%s+0xCD1:u8" % u["addr"])
        if g not in groups:
            continue
        if u["k"] in "HVA":
            d = s.read("@%s+0xD80:u32" % u["addr"]) or 0
            if (d >> 21) & 1:
                continue
        elif u["k"] == "W" and not any(abs(c) > 1 for c in (u.get("pos") or [0, 0, 0])):
            continue   # in a sleeping member's weapon slot (LP2 makes them with him at the load; at 0,0,0, not drawn)
        key = "%d:%s" % (g, u["class"])
        n[key] = n.get(key, 0) + 1
    return n


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 223", fresh=True)
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    for p in ((17475.0, 1517.6, -50850.0), (9500.0, 1199.4, -60625.0), (460.0, 2224.0, -55127.9)):
        s.teleport(*p, settle=3.0)
    st = s.ok("mission", "status")
    s.check("1. checkpoint h31, groups 90 and 41 awake", st["checkpoint"].get("from") == "h31" and 90 in st["groups_awake"] and 41 in st["groups_awake"],
            cp=st["checkpoint"].get("from"), awake=st["groups_awake"])
    n0 = awake_units(s, SPENT)
    s.check("1. their units are there before the death (LP1: 50 / 60 / 90 / 41 = 20 / 1 / 12 / 12)", sum(n0.values()) > 0, units=n0)
    s.call("cheat", "god", "off")
    s.ok("mission", "die")
    r = s.wait("ui.lp1continue", "==", 2, timeout=15)
    s.check("2. MISSION FAILED screen", r.get("ok"))
    s.ok("write", "ui.lp1continue", 1)
    r = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.check("2. Retry: back in play", r.get("ok"))
    s.call("cheat", "god", "on")
    s.sleep(3.0)
    st = s.ok("mission", "status")
    w = int(s.ok("mission", "flags")["mission"][5], 16)   # KIND 13 = mission [5]
    s.check("2. at h31 with 13/23 kept", st["checkpoint"].get("from", "").find("h31") >= 0 and (w & 0x100), cp=st["checkpoint"].get("from"), word=hex(w))
    spent = st.get("groups_spent", [])
    s.check("3. groups 50 / 60 / 90 / 41 spent (awake at the checkpoint)", all(g in spent for g in SPENT), spent=spent)
    s.check("3. none of them awake", not any(g in st["groups_awake"] for g in SPENT), awake=st["groups_awake"])
    n = awake_units(s, SPENT)
    s.check("3. no awake unit of those groups (LP1: none made)", not n, awake_units=n)
    seq = s.event_seq()
    for p in ((17475.0, 1517.6, -50850.0), (9500.0, 1199.4, -60625.0)):
        s.teleport(*p, settle=3.0)
    st = s.ok("mission", "status")
    woke = [e.get("text") for e in s.events(seq, "lp1_log") if "woken" in e.get("text", "") and any(" group %d " % g in e.get("text", "") for g in SPENT)]
    s.check("4. s3 / s7 again wake nothing (LP1: bits still set)", not woke and not any(g in st["groups_awake"] for g in SPENT), woke=woke[:3],
            awake=st["groups_awake"])
