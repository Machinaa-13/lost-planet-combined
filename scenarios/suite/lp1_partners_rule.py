"""Flow 2026-11-24 (Chris: "AI partners on LP1 stages: make it an option", default off): the host rule
[Rules] Lp1Partners (lp1\\lp1_flow.cpp, Modifiers row LP1 AI PARTNERS).
- Off (default): an LP1 stage's area set-up builds no AI partners (lp1.partnersmade 0) and the party is you alone
  (door `party`: one PL_CHAR, uHm22); s223's scripted squad (uHm41 NPCs) is still there; a death respawns you.
- On: three AI partners again on the next stage load.
- LP2 chapters keep their partners with the rule off."""

NAME = "LP1 AI partners host rule: off = Wayne alone (squad stays), on = partners, LP2 keeps them"
NEEDS = None
TAGS = ("lp1", "flow", "partners")


def party(s):
    return s.call("read", "party").get("party", [])


def run(s):
    s.ini("Rules.Lp1Partners", "Off")
    # Mission 0: Wayne + the scripted squad, no AI partners
    s.warp("lp1 223")
    s.sleep(2.0)
    made = s.read("lp1.partnersmade", -2)
    p = party(s)
    s.check("s223 rule off: no AI partners built", made == 0, made=made)
    s.check("s223 rule off: the party is you alone", len(p) == 1 and p[0].get("you"), party=[u.get("class") for u in p])
    squad = s.call("units", "--class", "uHm41", "--limit", "40").get("count", 0)
    s.check("s223 rule off: the scripted squad is there (uHm41)", squad > 0, uHm41=squad)
    # Mission 1: s104 alone, and a death respawns you without partners
    s.warp("lp1 104")
    s.sleep(1.0)
    made = s.read("lp1.partnersmade", -2)
    p = party(s)
    s.check("s104 rule off: no AI partners", made == 0 and len(p) == 1, made=made, party=len(p))
    seq = s.event_seq()
    s.ok("mission", "die")
    d = s.wait_event("player_died", since=seq, timeout=15)
    s.check("death without partners", d.get("ok"))
    # Continue 2026-11-25: an LP1 death shows LP1's MISSION FAILED screen (ui.lp1continue 2); Retry = back at the checkpoint
    c = s.wait("ui.lp1continue", "==", 2, timeout=15)
    if c.get("ok"):
        s.sleep(1.6)
        s.ok("write", "ui.lp1continue", 1)
        r = s.wait("ui.lp1continue", "==", 0, timeout=45)
    else:
        r = s.wait_event("player_respawned", since=seq, timeout=60)
    s.check("you respawn (no partners, no game over)", r.get("ok"), took=r.get("elapsed_s"))
    if r.get("ok"):
        s.sleep(2.0)
        life = s.read("player.mLife", -1)
        s.check("alive after the respawn", life > 0, life=life)
    # rule on: partners come back at the next stage load
    s.ini("Rules.Lp1Partners", "On")
    s.warp("lp1 104")
    s.sleep(2.0)
    made = s.read("lp1.partnersmade", -2)
    p = party(s)
    s.number("partners_on", made)
    s.check("s104 rule on: three AI partners", made == 3 and len(p) == 4, made=made, party=[u.get("class") for u in p])
    # LP2 chapter with the rule off: LP2's partners stay (from an LP1 stage without partners: they come back)
    s.ini("Rules.Lp1Partners", "Off")
    s.warp("lp1 104")
    s.sleep(1.0)
    s.check("s104 rule off again: no AI partners", s.read("lp1.partnersmade", -2) == 0 and len(party(s)) == 1,
            made=s.read("lp1.partnersmade", -2))
    s.warp("lp2 1 1")
    s.sleep(2.0)
    made = s.read("lp1.partnersmade", -2)
    p = party(s)
    s.check("LP2 1-1 rule off: LP2 keeps its three partners", made == 3 and len(p) == 4, made=made, party=len(p))
