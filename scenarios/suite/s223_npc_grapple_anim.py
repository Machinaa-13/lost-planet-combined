r"""Board 2026-11-25 (Chris, 11-24: "their grapple animation isn't complete all the way").
Wayne's squad leader's grapple up to the s223 walkway, against real LP1 (Squad2's lp1_leader.out, game\LP1i; act =
step << 8 | mode): 0x1100 aim 0.6 s (wire out at the end), 0x2500 fire + pull 1.0 s, 0x2600 hang at the rim 0.6 s,
0x2800 climb over the rail (up ~3.1 m over the hang point, down onto the walkway in 1.2 s, then 0.6 s landing), then he
walks on. Ours before: the run motion through LP2's bare reel, then a placement on the ledge (no fire / hang / climb).
Now (lp1_sqgrapple.cpp, [LP1Test] SquadGrappleAnim=2): stand + aim 0.6 s, LP2's (0, 0x25) / (0, 0x26) / (0, 0x28) acts,
the climb on LP1's arc. Known gap: LP2's reel is faster (0.5 s, mSpd = dir x 60 per frame in uHuman::vfunc_373)."""
import time

NAME = "s223 squad grapple: LP1's full motion (aim, fire + pull, hang, climb over the rail) for the leader"
NEEDS = None
TAGS = ("lp1", "s223", "squad", "board", "squad7f")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 104")   # a fresh Mission 0 (its flags survive a warp onto the same stage)
    s.warp("lp1 223")
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    seq0 = s.event_seq()
    s.teleport(17855, 60, -49192)   # zone h2: the leader's run to the walkway (LP1 cmd 1 33)
    rows, t0 = [], time.time()
    # Squad7 2026-12-22: until the climb (0x2800) is over, at most 25 s (was a fixed 14 s: on a loaded PC the climb was
    # still running when the window closed)
    while time.time() - t0 < 25:
        acts_now = [a for _, a, _ in rows]
        if 0x2800 in acts_now and acts_now[-1] != 0x2800 and time.time() - t0 > 8:
            break
        gt = s.call("read", "time.gameTime").get("value") or 0
        for u in s.call("units", "list", "--kind", "H", "--class", "uHm04", "--fields", "mActNo", "--limit", "4").get("units", []):
            if 15500 < u["pos"][0] < 17600 and -50300 < u["pos"][2] < -48200:
                rows.append((gt / 29.97, u["fields"].get("mActNo"), u["pos"]))
                break
        time.sleep(0.04)
    seq = []
    for t, a, p in rows:
        if not seq or seq[-1][0] != a:
            seq.append([a, t, t, p[1], p[1]])
        seq[-1][2] = t
        seq[-1][4] = max(seq[-1][4], p[1])
    acts = [x[0] for x in seq]
    s.number("acts", " ".join("%04X" % (a or 0) for a in acts))

    def first(a):
        return next((x for x in seq if x[0] == a), None)
    pull, hang, climb = first(0x2500), first(0x2600), first(0x2800)
    order = pull and hang and climb and seq.index(pull) < seq.index(hang) < seq.index(climb)
    s.check("fire + pull (0x2500) -> hang (0x2600) -> climb over (0x2800), as LP1", bool(order), acts=["%04X" % (a or 0) for a in acts])
    if not order:
        return
    i = seq.index(pull)
    # Squad7 2026-12-22: LP1's "aim" is its turn act 0x1100 (uHuman::vfunc_345 0x00830F20: turn motion 0xC / 0xD, 17
    # frames), and 0x2500 starts when it ends: LP1p 60 Hz (work\scratch\squad7\lp1_startturn.json) 0x1100 0.025 ->
    # 0x2500 0.744 s = 0.72 s; Squad2's LP1i trace 0.6 s. Ours: the turn act (0x2002, lp1_leadermot.cpp) + 0.15 s
    # (lp1_sqgrapple.cpp kAimAfterTurn), or 0.6 s standing (act 0) when no turn motion plays. So the check is the time
    # from the first of those acts to 0x2500, LP1 0.6-0.72 s, either way
    j = i
    while j > 0 and seq[j - 1][0] in (0, 0x2002):
        j -= 1
    aim = round(pull[1] - seq[j][1], 2) if j < i else None
    turned = any(x[0] == 0x2002 for x in seq[j:i])
    # the game's own game-time stamps when the log has them (the door polls above can stall on a loaded PC): the turn
    # act's length ("squad turn act: #0 done after X s game time") + the wire's start after it ("squad grapple: member
    # #0 act 2500 ... (+Y s)", counted from the anchor's start)
    import re
    turn_s, wire_s = None, None
    for e in s.events(seq0, "lp1_log"):
        t = str(e.get("text") or e.get("msg") or "")
        m = re.search(r"squad turn act: #0 done after ([\d.]+) s game time", t)
        if m and wire_s is None:
            turn_s = float(m.group(1))
        m = re.search(r"squad grapple: member #0 act 2500 status \S+ at .*\(\+([\d.]+) s\)", t)
        if m and wire_s is None:
            wire_s = float(m.group(1))
    if wire_s is not None:
        aim = round((turn_s or 0.0) + wire_s, 2)
        turned = turn_s is not None
    s.number("aim_s", aim, " s (LP1 0x1100 0.6-0.72)")
    s.check("he turns / aims before the shot (LP1 0x1100: 0.6-0.72 s to 0x2500)", aim is not None and 0.45 <= aim <= 0.95,
            aim=aim, turn_act=turned, acts=["%04X" % (x[0] or 0) for x in seq[j:i + 1]])
    hang_s = climb[1] - hang[1]
    s.number("hang_s", round(hang_s, 2), " s (LP1 0.6)")
    s.check("hangs at the rim ~0.6 s (LP1 0x2600 0.6 s)", 0.4 <= hang_s <= 0.85, hang_s=hang_s)
    nxt = seq[seq.index(climb) + 1] if seq.index(climb) + 1 < len(seq) else None
    climb_s = (nxt[1] if nxt else climb[2]) - climb[1]
    s.number("climb_s", round(climb_s, 2), " s (LP1 1.8)")
    s.check("climbs over in ~1.8 s (LP1 0x2800 1.8 s)", 1.5 <= climb_s <= 2.2, climb_s=climb_s)
    peak = climb[4] - hang[3]
    s.number("climb_peak", round(peak), " cm over the hang point (LP1 307)")
    s.check("the climb arcs ~3 m over the rim (LP1 +307 cm)", 200 <= peak <= 420, peak=peak)
    end = rows[-1][2]
    s.check("on the walkway afterwards (y ~941 / 1226 further on)", end[1] > 900, end=[round(v) for v in end])
    ev = s.wait_event("lp1_log", since=seq0, timeout=0.5, text="*member #0 grapple failed*")
    s.check("no failed grapple / fallback teleport", not ev.get("ok"))
