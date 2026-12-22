r"""Sound14 2026-12-22 (parity m01-AU10): LP1's Akrid sounds that come from class code, not motions, in s104:
  - the big Akrid bursts out of its snow mound: AK_0000 0x9B (LP1: once per tour, 19 of 19 recordings; ours before: 0 of 9)
  - uAk00 dies: AK_COMMON_00 0x1A, then 0x1B (LP1 0x0072DBA0 / 0x00730D30), + 0x18 / 0x19 per arm it still has
  - uAk0B dies: 0x18 / 0x19 on the ground, 0x1F / 0x20 in the air (LP1 0x00763CD0 / 0x00763D40)
  - a nest (uAk0D / uAk0E) breaks: its own bank 6 + AK_COMMON_00 5 + 11 (LP1 0x0076D360 / 0x0076E330)
  - no motion sound pair fired at once for a nest first seen in the middle of a motion (AK_0D00 4 + 5 on one frame)
Judged by the sound requests the engine takes (door events cue_se: bank, request, place); nobody listens. Code:
lp1_aksound.cpp ([LP1Test] AkridCodeSe), lp1_unitsfx.cpp ([LP1Test] AkridFirstSight)."""
NAME = "audio: s104 Akrid burst / death / nest sounds as LP1 (class-code requests)"
NEEDS = None
TAGS = ("audio", "sound", "lp1", "s104", "akrid", "sound14")
XFAIL = None


def go(s, x, y, z):
    """teleport; just after a warp you may not be there yet: try for 20 s"""
    for _ in range(40):
        if s.call("teleport", x, y, z).get("ok"):
            return
        s.sleep(0.5)
    s.ok("teleport", x, y, z)


def cues(s, seq):
    ev = s.call("events", "since", str(seq), "--kind", "cue_se", "--limit", "8000").get("events", [])
    return [(e.get("path", "").split("\\")[-1], e.get("request"), e.get("pos"), e.get("t")) for e in ev]


def reqs(c, bank):
    return [r for b, r, _, _ in c if b == bank]


def count(s, group, cls):
    return sum(1 for u in s.call("dev", "units").get("units", [])
               if u.get("class") == cls and u.get("group") == group and not u.get("dormant"))


def kill(s, group, wait=9.0):
    seq = s.event_seq()
    s.ok("mission", "kill", str(group))
    s.sleep(wait)
    return cues(s, seq)


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "off")   # the big Akrid leaves its mound only for a target
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104", fresh=True)
    seq = s.event_seq()
    go(s, -6168, -17900, 2125)
    if not count(s, 41, "uAk00"):
        s.ok("mission", "fire", "s7")   # group 41: the mound uAk00, two uAk0E nests
    s.sleep(9.0)
    c = cues(s, seq)
    n = reqs(c, "AK_0000").count(0x9B)
    s.check("the mound Akrid's burst plays AK_0000 0x9B once (LP1 1 per tour)", n == 1, n=n, ak00=reqs(c, "AK_0000")[:20])
    same = [(a, b) for a in c for b in c if a[0] == b[0] == "AK_0D00" and a[1] == 4 and b[1] == 5 and abs((a[3] or 0) - (b[3] or 9)) < 0.02]
    s.check("no AK_0D00 4 + 5 at once (a motion's old events)", not same, pairs=same[:2])

    # cue_se comes at most once a second per bank + request, so these are "it plays", not counts
    n = {k: count(s, 41, k) for k in ("uAk00", "uAk0B", "uAk0E")}
    s.number("group41", str(n))
    c = kill(s, 41, 16.0)               # the big one's 0x1B comes when its body goes, ~10 s later
    r = reqs(c, "AK_COMMON_00")
    s.check("uAk00 dies: 0x1A, then 0x1B", n["uAk00"] >= 1 and 0x1A in r and 0x1B in r[r.index(0x1A):], n=n, reqs=r[:20])
    s.check("nests break: AK_0E00 6 + AK_COMMON_00 5 + 11", n["uAk0E"] >= 1 and 6 in reqs(c, "AK_0E00") and 5 in r and 11 in r,
            own=reqs(c, "AK_0E00")[:12], common=r[:20])

    go(s, -12555, -18200, 0)            # group 5's nests (zone s3)
    if not count(s, 5, "uAk0E"):
        s.call("mission", "fire", "s3")
    s.sleep(6.0)
    n = {k: count(s, 5, k) for k in ("uAk0B", "uAk0E")}
    s.number("group5", str(n))
    c = kill(s, 5)
    r = reqs(c, "AK_COMMON_00")
    s.check("uAk0B dies: 0x18 (air 0x1F), then 0x19 (air 0x20)", n["uAk0B"] >= 1 and any(q in r for q in (0x18, 0x1F)) and any(q in r for q in (0x19, 0x20)),
            n=n, reqs=r[:20])
