r"""Roof105 2026-12-06 (parity s104-WC03 / s104-EN08). The s104 roof Akrid's landing (LP2 roof entrance 0x00A03B00
step 7: a uShellA3 knock volume, r 28.6 m) and its follow-up attack volumes (uShellA3, flags 0x20000111, side 0, root
owner the uAk00) knocked the warehouse Sepias (uAk0B) into (3, 0x90) with AK_0B00 request 90, and knocked Sepias died
under the falling uOm8601 roof pieces (MissionDiff 2026-12-06: 2 uAk0B killed, 3 x cue 90; LP1 never in 4 refs).
LP1's pair test (0x009B5490) never lets a side-3 Akrid volume without flag 0x2 touch another Akrid (lp1_hitside.cpp,
[LP1Test] Lp1HitSide=1, door `mission hitside`).
Checks, in the 5 s after the landing: (1) LP1's rule skipped the Akrid contacts; (2) no Sepia knocked into mode 3;
(3) no Sepia killed; (4) no AK_0B00 request 90; (5) the landing volume still reaches the objects (LP1: target 0x10, the
drums / panels / roof pieces); (6) the roof Akrid still lands in the hall (Roof104's wander / net untouched)."""
NAME = "s104: the roof Akrid's landing leaves the Sepias alone (LP1's same-side volume rule)"
NEEDS = "lp1 104"
TAGS = ("lp1", "roof104", "roof105", "s104", "akrid")
XFAIL = None
HALL = (-14952, -12934, -13375, -9793)          # Map104's hold box (inner walls less 3 m)
WINDOW = 5.0


def roof(s):
    for u in s.call("dev", "units").get("units", []):
        if u.get("class") == "uAk00" and u.get("group") == 42 and not u.get("dormant"):
            return u
    return None


def rd_u32(s, addr):
    r = s.call("read", "@0x%X:u32" % addr)
    return r.get("value") if r.get("ok") else None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    on = s.call("mission", "hitside", "on")
    s.check("LP1's same-side rule is installed", on.get("ok") and on.get("on"), reply=on.get("error"))
    skips0 = on.get("skips", 0)
    seq0 = s.event_seq()
    # the tour's route and timing (MissionDiff s104 steps 10-14): s0, s1, then the s10 point, which fires s10 itself
    # (wakes group 42: the roof entrance, LP1 ~7 s to the landing) with the Sepias out in the hall
    s.teleport(-15761, -17239, -3067, settle=6.3)
    s.teleport(-17111, -17144, -5538, settle=4.0)
    s.teleport(-14437, -17140, -9693)
    w = s.wait_event("lp1_log", since=seq0, timeout=10, text="*group 42 woken*")
    s.check("s10 wakes the roof Akrid (group 42)", w.get("ok"))
    land = s.wait_event("lp1_log", since=seq0, timeout=20, text="*roof entrance step 7 -> 8*")
    s.check("the roof Akrid lands (roof entrance step 7)", land.get("ok"))
    if not land.get("ok"):
        return
    seq_land = s.event_seq()
    s.call("mission", "tough", "dmglog", "on"); s.call("mission", "tough", "dmglog", "clear")
    knocked = {}
    t0 = s.gnow()
    while s.gnow() - t0 < WINDOW:
        for u in s.units("--class", "uAk0B", "--raw", "--kind", "all") or []:
            w = rd_u32(s, int(u["addr"], 16) + 0x18) or 0
            if (w >> 8) & 0xFF == 3:
                knocked.setdefault(u["ref"], (round(s.gnow() - t0, 2), (w >> 16) & 0xFF, [round(c) for c in u["pos"]]))
        s.sleep(0.05)
    hs = s.call("mission", "hitside")
    skipped = hs.get("skips", 0) - skips0
    akrid_skips = [x for x in hs.get("last", [])[-max(skipped, 0):] if skipped > 0 and x.get("victim_type", "").startswith("0x03")]
    s.check("LP1's rule skipped the landing's Akrid contacts", skipped > 0 and akrid_skips, skipped=skipped,
            last=[(x["victim_type"], x["flags"]) for x in akrid_skips[-4:]])
    s.check("no Sepia knocked into mode 3 after the landing", not knocked, knocked=knocked)
    # LP1 lets the rest through, so a Sepia may still die here by chance: the squad's (uHm27) guns, a falling uOm8601
    # roof piece (an object's side is 0: LP1 1000 on life 180), uAk00 melee (flag 0x2). Only the Akrid volumes must not.
    dmg = [d for d in s.call("mission", "tough", "dmg").get("calls", []) if d.get("class") in ("uAk0B", "uAk0E")]
    vol = [(d["class"], d.get("att"), d.get("in")) for d in dmg if "uShellA3" in (d.get("att") or "")]
    s.check("no Akrid attack volume damaged a Sepia after the landing", not vol, hits=vol[:6])
    kills = [e for e in s.events(seq_land) if e.get("kind") == "unit_killed" and e.get("class") == "uAk0B"]
    s.log("    info Sepias killed in the window: %s; their damage: %s" % ([[round(c) for c in e.get("pos", [])] for e in kills],
          sorted({(d.get("att"), d.get("in")) for d in dmg})))
    s.call("mission", "tough", "dmglog", "off")
    # (a request 90 can come before the landing, when the route's s0 zone kills its uAk0Es at once: not this check's)
    cues = [e for e in s.events(seq_land) if e.get("kind") == "cue_se" and "AK_0B00" in e.get("path", "") and e.get("request") == 90]
    s.check("no AK_0B00 request 90 after the landing (LP1 never plays it in s104)", not cues, n=len(cues))
    objs = [x for x in hs.get("passed", []) if x.get("victim_type", "").startswith("0x06") and x.get("flags") == "0x20000131"]
    s.check("the landing volume still reaches the objects (LP1 target 0x10)", objs, n=len(objs),
            victims=sorted({x["victim_type"] for x in objs}))
    u = roof(s)
    s.check("the roof Akrid is down in the hall", bool(u) and u["pos"][1] < -16500 and HALL[0] <= u["pos"][0] <= HALL[1]
            and HALL[2] <= u["pos"][2] <= HALL[3], pos=u and u.get("pos"))
