"""Match (2026-11-07): LP1's AreaSet delete zones (CTRL 1 / 2) remove a group silently (LP1 requestGroupDelete
0x0065B800: the units' delete request, no deaths). Ours: mission.cpp Despawn takes back LP2's death mark and sets LP2's
own uCharacterBase mIsDeleteUnitReq, so each unit fades out / is removed inside its own update.
The first version (slot-12 kill from our safe point) crashed Stage2's LP2w in s105 (EIP 0 in cAISvBlackBoard::vfunc_06:
the unit was freed before sPlanetAI's blackboard dropped it). Rounds: s105 zone s7 wakes group 16 (uAk0D v1 nests ->
uAk01), s23 deletes it (CTRL 2, re-armed); s111 kill zone s2 deletes group 5 (60 uAk01)."""
NAME = "LP1 delete zones: silent, no deaths, no crash (s105 x4, s111 kill zone, s102 s7+s26+s27 in one frame)"
TAGS = ("lp1", "mission", "s102", "s105", "s111")
XFAIL = None
import time


def akrid(s, near=60, group=None):
    r = s.units("--class", "uAk01", "--kind", "all", "--near", str(near), "--limit", "0")
    us = r if isinstance(r, list) else r.get("units", [])
    if group is None:
        return us
    out = []
    for u in us:   # ObjSet group (uCharacter mEnemySetFlagNo +0x1160): other groups' uAk01 stand near too
        g = s.call("read", "unit:%s.mEnemySetFlagNo" % u["ref"]).get("value")
        if g == group:
            out.append(u)
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    # s105 group 16, four wake / delete rounds
    s.warp("lp1 105")
    s.teleport(-8000, -16900, -3000, settle=1.0)
    for r in range(4):
        s.call("mission", "fire", "s7")
        time.sleep(7.0)                    # the v1 nests drop their batch; partners engage
        before = akrid(s, group=16)
        s.call("mission", "fire", "s23")
        s.wait_frames(20)
        mid = {u["ref"]: u for u in akrid(s)}
        dead = [u["ref"] for u in before if u["ref"] in mid and (mid[u["ref"]].get("life") or 0) <= 0]
        time.sleep(3.0)                    # LP2's delete request: removed when culled, else a 1 s fade
        left = [u for u in akrid(s) if u["ref"] in {b["ref"] for b in before}]
        s.number("s105_round%d_before" % r, len(before))
        s.check("s105 round %d: group 16 had uAk01" % r, len(before) > 0, n=len(before))
        s.check("s105 round %d: none died (life kept while leaving)" % r, not dead, dead=len(dead))
        s.check("s105 round %d: gone 3 s after the delete" % r, len(left) <= 1, left=len(left))
    s.check("game still answers after the s105 rounds", bool(s.call("status").get("ok")))
    # s111 kill zone s2 (group 5)
    s.warp("lp1 111")
    s.teleport(1100, 380, -19300, settle=2.0)
    s.wait_frames(240)
    before = akrid(s, 200, group=5)
    s.number("s111_before", len(before))
    s.call("mission", "fire", "s2")
    s.wait_frames(20)
    mid = {u["ref"]: u for u in akrid(s, 200)}
    dead = [u["ref"] for u in before if u["ref"] in mid and (mid[u["ref"]].get("life") or 0) <= 0]
    time.sleep(3.0)
    left = [u for u in akrid(s, 200) if u["ref"] in {b["ref"] for b in before}]
    s.check("s111 kill zone: none died", not dead, dead=len(dead))
    s.check("s111 kill zone: group 5 gone after 3 s", len(left) <= 2, left=len(left), before=len(before))
    s.wait_frames(120)
    s.check("game still answers after the s111 kill zone", bool(s.call("status").get("ok")))
    # s102, Chris's sequence (2026-11-07 19:37-19:38, the crash in game\LP2 with the half-committed fix): walk the
    # zones in his order (s0, s1, s17, s12, s18, s21 + s24 = group 16 / 3 deleted and re-armed), then step onto the
    # spot where s7 (wake 11 + 16), s26 (delete 2 / 4 / 6) and s27 (delete 8, re-arm) all fire in the same frame.
    s.warp("lp1 102")
    for p in ((23235, -17073, 2415), (20387, -16670, 84), (16723, -16910, -1963), (10530, -16933, -2871),
              (11196, -16818, -3253), (9458, -17115, -1138)):
        s.teleport(*p, settle=5.0)
    seq = s.event_seq()
    s.teleport(3706, -17070, 548, settle=1.0)
    g = s.wait_event("lp1_log", since=seq, timeout=10, text="*s26*leave silently*")
    s.check("s102: s26 fired with s7 / s27 and its units leave silently", g.get("ok"))
    time.sleep(8.0)
    s.check("s102: game still answers 8 s after s7 + s26 + s27", bool(s.call("status").get("ok")))

