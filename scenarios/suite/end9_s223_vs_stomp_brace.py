r"""End9 2026-12-08 (parity s223-EN08): the group-100 Green Eye's landing stomp braces the squad VSs as in LP1.
LP1 refs (work\scratch\missiondiff\lp1ref\s223, 4 of 4): ~3 s after the landing act (1, 4) its 0-damage stomp volume
(uShellEffectA3, data 0x00CA4188, radius 300 m) hits the squad uVs04 and uVs08 on the upper bay, ~140 m away, and both
go into act (3, 0x0D) for 3.0 s (LP1 0x007C0160), then idle; the troops brace in the same frame. Ours (main 01a87ca):
the troops braced (LP2 (3, 0x13)), the VSs never entered mode 3 (MissionDiff: "uVs04 act mode3 MISSING").
LP2's twin of LP1's step is VS act (3, 0x13) (uVitalSuit::vfunc_636 0x00B1DDE0). Here: wake group 100 (13/10 + zone s5,
as s223_ge_moves) with you on the LP1 tour's spot 70 m from the VSs (so LP1's 200 m set-up rule lets them act), then
both squad VSs show act 0x1303 within 8 s of the landing and leave it 2.5..4 s later (LP1 3.0 s)."""
import time

NAME = "s223: the Green Eye's landing stomp braces the squad VSs (LP1 (3, 0x0D) = LP2 (3, 0x13), 3 s)"
NEEDS = None
TAGS = ("lp1", "s223", "end9", "squad", "squad7f")
XFAIL = None


def skip_demos(s, secs=8.0):
    t = 0.0
    while t < secs:
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
            s.sleep(1.5); t += 1.5
        else:
            s.sleep(0.5); t += 0.5


def vs_members(s):
    sq = s.call("mission", "squad") or {}
    return sq, [m for m in (sq.get("members") or []) if m.get("vs")]


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    s.ok("cheat", "god", "on")
    s.ok("party", "off")
    # LP1's tour stood here when the landing came (lp1ref s223 20261204-142344: step [6515, 2400, -58200] at 13/25)
    s.ok("teleport", 6515, 2430, -58200)
    s.sleep(3.0)
    sq, vs = vs_members(s)
    if not vs:
        s.check("squad VS records loaded (lp1_squad)", False, squad=str(sq)[:300])
        return
    s.number("vs_members", len(vs))
    held = [m.get("id") for m in vs if m.get("vsHeld")]
    s.check("squad VSs set up (not held by the 200 m rule) with you 70 m away", not held, held=held,
            pos=[m.get("pos") for m in vs])
    b0 = sq.get("stompBracesVs")
    if b0 is None:
        s.check("build reports stompBracesVs (team/end9)", False)
        return
    s.ok("mission", "flag", "13", "10", "1")
    s.call("mission", "fire", "s5")
    t0 = time.time()
    seen = {}      # record id -> [first 0x1303 time, last 0x1303 time]
    braced_at = None
    while time.time() - t0 < 30:
        if s.call("mission", "demo").get("state") == "playing":   # a cut-scene after the wake: skip as a player
            s.call("mission", "demo", "skip")
        sq, vs = vs_members(s)
        now = time.time() - t0
        if braced_at is None and (sq.get("stompBracesVs") or 0) > b0:
            braced_at = now
        for m in vs:
            if m.get("actNo") == "0x1303":
                r = seen.setdefault(m.get("id"), [now, now])
                r[1] = now
        if braced_at is not None and now - braced_at > 6.0:
            break
        s.sleep(0.2)
    sq, vs = vs_members(s)
    n = (sq.get("stompBracesVs") or 0) - b0
    s.number("vs_braces", n)
    s.number("troop_braces", sq.get("stompBraces"))
    s.check("the landing stomp braced both squad VSs (LP1: uVs04 + uVs08, 4 of 4 refs)", n >= 2 and len(seen) >= 2,
            braces=n, seen=seen)
    for rid, (a, b) in sorted(seen.items()):
        span = round(b - a + 0.2, 2)
        s.number("vs%d_brace_s" % rid, span, " s")
        s.check("VS #%d left (3, 0x13) after LP1's 3.0 s (2.5..4)" % rid, 2.5 <= span <= 4.0, span=span)
    ev = [e for e in (sq.get("events") or []) if "brace" in e]
    s.log("    squad events: " + " | ".join(ev[-8:]))
    s.check("both VSs alive after the brace (0-damage stomp)", all((m.get("life") or 0) > 0 for m in vs),
            life=[m.get("life") for m in vs])
