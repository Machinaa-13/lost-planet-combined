"""AmmoHud 2026-11-28 (Chris on s104: "it says I have infinite ammo here on this mission but it seems like I don't").
LP2's weapon panel feed 0x00ED51D0 gives a held MG (model 0x30) or VS gatling (0x41) the "unlimited" slot colour 6 (the
infinity sign in LP2's HUD and ours) in aArea_1_08 / 1_14. Since Pickup the MG's rounds count on LP1 stages, so there
lp1_pickups.cpp turns that compare off for the MG (the gatling keeps it).
1. s104: the HUD's hand slot is not "unlimited" and shows rounds; 3 s of fire makes the shown rounds drop.
2. LP2 chapters: the patch is put back (Capcom's compares restored, so LP2's own 1_08 prologue keeps its sign)."""
NAME = "LP1 MG ammo on the HUD: real rounds, no infinity sign (s104); LP2 keeps its own"
NEEDS = None
TAGS = ("lp1", "pickups", "hud")
XFAIL = None


def hand(s):
    try:
        return s.read("hud.handColor"), s.read("hud.handCount")
    except Exception as e:  # noqa
        return None, str(e)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.sleep(2.0)
    s.check("s104: the HUD patch is on", s.read("lp1.pickupHud") == 1)
    c0, n0 = hand(s)
    s.check("s104: the MG slot is not 'unlimited' (no infinity sign)", c0 is not None and c0 != 6, color=c0, count=n0)
    s.check("s104: the HUD shows rounds", isinstance(n0, (int, float)) and n0 > 0, count=n0)
    s.write("dev.fire", 1)
    s.sleep(3.0)
    s.write("dev.fire", 0)
    s.sleep(1.0)
    c1, n1 = hand(s)
    s.number("hud_rounds_used", (n0 - n1) if isinstance(n0, (int, float)) and isinstance(n1, (int, float)) else -1, "")
    s.check("s104: the shown rounds drop while you fire", isinstance(n1, (int, float)) and n1 < n0, before=n0, after=n1,
            color=c1)

    # 2. leaving LP1: the compare is put back (LP2's own 1_08 prologue then has Capcom's infinity sign again; a warp
    # straight into it stops in its opening event, so any LP2 chapter is used and the code bytes are read)
    s.warp("lp2 1 1")
    s.sleep(2.0)
    s.check("LP2 1-1: the HUD patch is off", s.read("lp1.pickupHud") == 0)
    code = [s.call("read", "@0x%08X:u32" % a, unsafe=True).get("value") or 0 for a in (0x00ED571A, 0x00ED5BB0)]
    s.check("LP2: Capcom's compares are back (CMP AL,0x30)", all((v & 0xFFFF) == 0x303C for v in code),
            code=[hex(v) for v in code])
