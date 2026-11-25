r"""Akfix 2026-11-24 (s223-EN13, s223-EN09): the tutorial Akrid's entrance sound and the nests' pace, as in LP1.
- EN13: LP1 uAk09::vfunc_52 (0x00754930) plays EF\EF_AK09_TOJO request 0 at the s223 uAk09's wake (group 20); LP2's
  set-up has no such call. lp1_akfix.cpp plays the converted bank (lp1_audit.py) at the wake.
- EN09: s223 group 30 = 2 uAk0D of type 0: LP1's think runs act 0x102 (one child, up to 4 per act, 0.51 s apart, the
  next burst ~2.5 s later; Parity's LP1 tour: pairs every 0.51 s from 144.26 s); ours made all 23 at the wake.
  Group 41 (batch nests): LP1 12 uAk01 at the wake; ours came 15 s late (LP2's think, with a target).
Fresh s223 (lp1 104 -> lp1 223), god on, notarget OFF (the nests get a target), zones fired by the door.
Checks: "SE EF_AK09_TOJO 0 played" at group 20's wake; group 30 has 2..8 children 1.2 s after the wake and more than
12 by 9 s (a trickle, not a batch); group 41 has its 12 within 2 s of the wake."""
# Akfix 2026-11-24
NAME = "s223 tutorial Akrid entrance SE + nests trickle / burst as LP1"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "akrid", "audio", "akfix")
XFAIL = None

def skip_demos(s, secs=8.0):
    """the fresh s223 load plays d22x00 (it freezes every unit) and may start it a moment after the warp: skip it"""
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5)
            t += 1.5
        else:
            s.sleep(0.5)
            t += 0.5



def alive(s, group):
    g = s.call("mission", "status").get("group_units", {}).get(str(group), {})
    return g.get("alive", 0)


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "off")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.teleport(16900, 0, -53500)
    seq = s.event_seq()
    s.ok("mission", "fire", "s1")
    s.sleep(1.0)
    texts = [e.get("text", "") for e in s.events(seq, "lp1_log")]
    s.check("EF_AK09_TOJO played at group 20's wake", any("SE EF_AK09_TOJO 0 played" in t for t in texts),
            lines=[t for t in texts if "akfix" in t][:2])
    s.teleport(16862, 7, -56208, settle=0.5)
    base = alive(s, 30)   # the two nests (+ anything placed)
    s.ok("mission", "fire", "s2")
    s.sleep(1.2)
    n1 = alive(s, 30) - base
    s.sleep(7.8)
    n9 = alive(s, 30) - base
    s.number("group30_children_1s", n1)
    s.number("group30_children_9s", n9)
    s.check("group 30 trickles (2..8 children after 1.2 s; LP1 ~4)", 2 <= n1 <= 8, n=n1)
    s.check("group 30 keeps coming (> 12 by 9 s; LP1 ~16)", n9 > 12, n=n9)
    s.teleport(9500, 930, -60625, settle=0.3)
    s.call("mission", "fire", "s7")   # the zone may fire by itself as you land
    s.sleep(2.0)
    n41 = alive(s, 41)
    s.number("group41_alive_2s", n41)
    s.check("group 41's 12 at the wake (LP1: at the wake)", n41 >= 12, n=n41)
