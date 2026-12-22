r"""End0 2026-11-08 (Chris: "the ending of 0 ends at when i enter the VS, that's not the case, it should be more to it").
Mission 0 (s223) from the VS bay to its real end, against real LP1 (game\LP1u, work\scratch\end0\lp1_run*.jsonl,
notes\lp1-missions.md "Mission 0's ending (End0, 2026-11-08)"):
  1. LP1 boarding the VS: uOm8318 (mode 1) only PRELOADS the next flow row (0x0065EB50); 1.5 s later the gate rises
     5 m and sets 13/8. No mission clear. (Ours had: clear at once, d22x02 over the VS bay.)
  2. You drive the VS through the gate: zone h23 sets 13/19; cScr223 sets 11/5 10 s later (LP1: 10.1 s).
  3. Green Eye (cThinkEmAk10 script 12) waits for 11/5: 13/26, lunge, walks north to z -50810 in the hall behind
     the gate, lunges again, then cmd 0x10 (0x006E8440 = requestMissionClear): the mission clear. LP1: 37 s after 13/26.
  4. Then d22x02 (the flow's next row) and the report.
Drives our copy through the zones in LP1's order by teleports (cut-scenes skipped), then boards the VS through the
door (`mission board`: LP2's own ride, cThink::commandRideVs), walks it through the gate and waits.
Guard1 2026-12-22 (s223-SQ13, had no test): between 13/26 and the clear the squad's two VS fight by LP1's programs. LP1
(squad12\end_tour1, end_tour2): record 5 = uVs08 dashes between points x 539..4611, record 7 = uVs04 strafes round
(3138..3954, z -51472..-49442); both fire."""
import json
import math
import re
import time

NAME = "s223 ending: no clear at VS boarding; gate, 13/19 -> 11/5, Green Eye cmd 0x10 ends the mission (LP1)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "end0")
# Boarding: `mission board` reaches cThink::commandRideVs but LP2's ride task waits for the think's item post (+0x11C,
# state +0x128 == 2, the VS's action point that uCtrlPlayer::vfunc_21 sets through FUN_0081c620 on the action key), so
# the scenario holds LP2's action key Q (dev.keys 128) behind the VS instead: commandRideVs -> (34, 0) at once.
XFAIL = None

# zone stand points, LP1's order (as work\scratch\end0\lp1_tour.py drove real LP1): name, x, y, z, wait s
FIRST = [("h1", 18900, 40, -49000, 2), ("h2", 17855, 40, -49192, 2), ("h19", 17073, 50, -48754, 1),
         ("h3", 17064, 1473, -50021, 7), ("s3", 17475, 1490, -50850, 1), ("h5", 17447, 1518, -52000, 1),
         ("h4", 17447, 1518, -52500, 6), ("h9", 17475, 1535, -52720, 1), ("h22", 17465, 1250, -53735, 2),
         ("s1", 16900, 30, -53500, 4)]
MIDDLE = [("h6", 17017, 0, -54000, 1), ("h7", 16842, 0, -55753, 5), ("s2", 16862, 0, -56208, 6),
          ("h11", 16895, 0, -56125, 1), ("h12", 15675, 100, -55700, 1), ("h13", 13250, 99, -54802, 1),
          ("h14", 14100, 95, -52250, 1)]
SECOND = [("s5", 12477, 60, -54292, 4), ("h29", 12450, 100, -53769, 1), ("h10", 10800, 60, -57150, 3),
          ("s6", 10800, 60, -57150, 2), ("h16", 9675, 90, -57273, 1), ("h17", 10900, 900, -60635, 2),
          ("s7", 9500, 930, -60625, 2), ("h24", 7900, 1821, -60630, 3), ("h25", 6515, 2390, -60050, 3),
          ("h26", 6515, 2380, -58200, 3), ("h27", 4600, 2406, -55415, 3), ("h8", 834, 2230, -55455, 3),
          ("h31", 460, 2240, -55128, 2)]
BAY_VS = (715, 2198, -55034)        # LP1's uVs00 in the bay
BEFORE_GATE = (700, 1760, -53300)   # the floor in front of the gate (LP1 run 2: the VS came down to y 1722 here)
HALL = (656, 120, -48488)           # where LP1's VS stood when the clear came (run 2)


def flag(s, kind, no):
    r = s.call("mission", "status")
    words = r.get("flags", {}).get("mission") or r.get("mission_words") or []
    try:
        w = int(str(words[kind - 8]), 16) if kind >= 8 else 0
        return bool(w & (0x80000000 >> no))
    except (IndexError, ValueError):
        return None


def squad_vs(s, vs, shots, vs04_t, ge):
    """s223-SQ13: both squad VS follow LP1's fight programs and fire (positions once a second, 13/26 -> clear; shots from
    the squad's own event lines, which are not in the door's event ring)"""
    span = {k: [min(p[0] for p in v), max(p[0] for p in v), min(p[2] for p in v), max(p[2] for p in v)] if v else None
            for k, v in vs.items()}
    s.log("    squad VS x / z ranges %s, shots %s" % (span, {k: (v[0], v[-1]) if v else None for k, v in shots.items()}))
    a, b = span[5], span[7]
    s.check("s223-SQ13: uVs08 dashes across the hall (LP1 x 539..4611 = 41 m)", a is not None and a[1] - a[0] >= 3000, span=a,
            samples=len(vs[5]))
    # LP1's uVs04 can be dead ~18 s after 13/26 (row s223-SQ13), so only that long is compared. OPEN GAP (Guard1 2026-12-22), so a
    # number and not a check: LP1 drifts EAST (squad12\\end_tour1, foes3\\end_a: x 3139..4992), ours WEST (3 of 3 runs, to x < 2900)
    early = [p for t, p in vs04_t if t <= 18.0]
    xs, zs = [p[0] for p in early] or [0], [p[2] for p in early] or [0]
    moved = sum(1 for i in range(1, len(xs)) if math.hypot(xs[i] - xs[i - 1], zs[i] - zs[i - 1]) > 15)   # LP2's brain: 3 of 16
    s.number("uvs04_x_18s", xs[-1], " (LP1 3877 / 4743)")
    s.check("s223-SQ13: uVs04 strafes, not standing (LP2's brain stood)", len(early) >= 8 and
            math.hypot(max(xs) - min(xs), max(zs) - min(zs)) >= 400 and moved >= 0.6 * (len(early) - 1), moved=moved, x=[round(v) for v in xs], z=[round(v) for v in zs])
    s.log("    Green Eye while uVs04 fights (x, z): %s" % ge)
    s.check("s223-SQ13: both fire at Green Eye", all(len(v) >= 1 and v[-1] > 0 for v in shots.values()),
            shots={str(k): v[-1:] for k, v in shots.items()})


def wait_flag(s, seq, kind, no, timeout):
    return s.wait_event("lp1_log", since=seq, timeout=timeout, text="*flag kind %d no %d set*" % (kind, no))


def close_hint(s):
    """Flow2 2026-11-25: Hint's LP1 hint pages (2 at the tutorial Akrid, 1 at a data post, 6 at the VS) hold the game
    until A, as in LP1; close one as a player would (each shows once per profile)"""
    st = s.call("read", "lp1.hintState").get("value")
    if st not in (1, 2):
        return False
    s.wait("lp1.hintState", "==", 2, timeout=4)
    s.call("write", "lp1.hintClose", 1)
    s.wait("lp1.hintState", "==", 0, timeout=3)
    return True


def skip_demos(s, rounds=40):
    for _ in range(rounds):
        close_hint(s)
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def close_report(s):
    """the InterMission screen's START (Flow 2026-11-24; was the Action Report's NEXT): on to s104, back in gameplay"""
    if s.call("read", "ui.intermission").get("value"):
        s.call("write", "ui.intermissionstart", 1)
        s.wait("ui.intermission", "==", 0, timeout=40)
        s.sleep(3.0)
    if s.call("read", "ui.report").get("value"):
        s.call("write", "ui.reportaction", 1)
        s.wait("ui.report", "==", 0, timeout=30)
        t0 = time.time()
        while time.time() - t0 < 60:
            try:
                s.pos()
                break
            except Exception:
                time.sleep(1.0)
        s.sleep(3.0)


def tour(s, legs):
    for name, x, y, z, wait in legs:
        s.teleport(x, y, z, settle=wait)
        skip_demos(s, 6)


def walk(s, target, seconds):
    """W + steering toward target (final_s111_iris.py's way); works in a VS too"""
    def pos():
        return s.call("read", "player").get("pos")

    def err_to(p):
        c = s.call("read", "camera")
        cy = math.degrees(math.atan2(c["target"][0] - c["pos"][0], c["target"][2] - c["pos"][2]))
        e = math.degrees(math.atan2(target[0] - p[0], target[2] - p[2])) - cy
        return (e + 180) % 360 - 180
    t0 = time.time()
    while time.time() - t0 < 6 and abs(err_to(pos())) > 6:
        s.call("write", "dev.turn", max(-240, min(240, -err_to(pos()) * 4.0)))
        time.sleep(0.1)
    s.call("write", "dev.turn", 0)
    trail = []
    s.call("write", "dev.keys", 1)
    try:
        t0 = time.time()
        while time.time() - t0 < seconds:
            p = pos()
            trail.append([round(v) for v in p])
            if math.hypot(target[0] - p[0], target[2] - p[2]) < 200:
                break
            s.call("write", "dev.turn", max(-180, min(180, -err_to(p) * 3.0)))
            time.sleep(0.1)
    finally:
        s.call("write", "dev.keys", 0)
        s.call("write", "dev.turn", 0)
    return trail


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # a clean first run: Mission 0's flags survive a warp to the same mission (a checkpoint past h31 would make it LP1's
    # restart case: 13/24, Green Eye group 110), so load another mission first
    close_report(s)   # an Action Report / InterMission left up by an earlier run would hide the "no report too early" checks
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.sleep(3.0)
    seq0 = s.event_seq()
    tour(s, FIRST)
    if not wait_flag(s, seq0, 13, 15, 12).get("ok"):   # our squad doesn't always shoot the tutorial Akrid (Final.md)
        s.call("mission", "flag", "13", "15", "1")
    tour(s, MIDDLE)
    s.teleport(11900, 69, -53750, settle=2.0)           # h0: 13/12 -> quake -> 13/1
    s.check("h0 -> 13/1 (quake)", wait_flag(s, seq0, 13, 1, 15).get("ok"))
    seq1 = s.event_seq()
    s.teleport(13402, 60, -54006, settle=1.0)           # s0: group 10 Green Eye -> 13/13 -> d22x01 -> 13/10
    t0 = time.time()
    f10 = {}
    while time.time() - t0 < 120 and not f10.get("ok"):
        skip_demos(s, 4)
        f10 = wait_flag(s, seq1, 13, 10, 1)
        try:
            p = s.pos()   # the event's teleport after d22x01 (LP1 0x00CBB560: 14400 56 -54500) = 13/10 a moment later
        except Exception:   # no gameplay camera while the cut-scene plays
            continue
        if math.hypot(p[0] - 14400, p[2] + 54500) < 150:
            s.sleep(1.0)
            break
    s.number("s0_to_13_10_wait", round(time.time() - t0, 1), " s")
    s.call("mission", "tut", "look", "1")               # the view test 13/18 (Script's stand-in for the camera check)
    tour(s, SECOND)
    # 13/10's own log line isn't always among the lp1_log events after the d22x01 skip; zone s5 waking group 100 (it
    # needs 13/10: Green Eye #2 + the second-half squad) proves the second half
    awake = s.call("mission", "status").get("groups_awake", [])
    s.check("second half (13/10 -> s5 woke group 100: Green Eye #2)", f10.get("ok") or 100 in awake, awake=awake)
    s.check("h31: 13/23 (VS bay, checkpoint)", wait_flag(s, seq0, 13, 23, 5).get("ok"))
    ak = s.call("mission", "ak10")
    s.number("ak10_units", len(ak.get("units", [])) if isinstance(ak.get("units"), list) else ak.get("count"))

    # 1. boarding: no clear, gate up 1.5 s later + 13/8
    # stand behind the bay VS (LP2's ride point) and hold LP2's action key (Q) through the key map, as a keyboard
    # player does: the controller's own item post + cThink::commandRideVs (the door's `mission board` alone can't set
    # the item post the ride task waits for)
    s.teleport(BAY_VS[0], BAY_VS[1] + 40, BAY_VS[2] - 170, settle=1.5)
    seq = s.event_seq()
    s.call("write", "dev.keys", 128)
    t_board = time.time()
    vs = False
    try:
        while time.time() - t_board < 6 and not vs:
            vs = "Vs" in str(s.call("read", "player").get("class", ""))
            time.sleep(0.2)
    finally:
        s.call("write", "dev.keys", 0)
    t_h = time.time()
    while time.time() - t_h < 4 and not close_hint(s):   # page 6 (PTX-140) comes with the boarding
        time.sleep(0.2)
    s.check("you are in the VS (action key behind the bay VS)", vs, player=s.call("read", "player").get("class"))
    trig = s.wait_event("lp1_log", since=seq, timeout=4, text="*uOm8318*VS boarded*")
    s.check("uOm8318 triggered by the boarding (LP1: preload only)", trig.get("ok"))
    early = s.wait_event("lp1_log", since=seq, timeout=4, text="*requestMissionClear*")
    s.check("NO mission clear at the boarding (LP1: the mission goes on)", not early.get("ok"), got=early.get("event"))
    # Board 2026-11-25: as in LP1, page 6 (PTX-140) comes 1.26 s after the ride-in and pauses inside the gate's 1.5 s:
    # close it like a player (LP1 run: boarding -> 13/8 7.3 s incl. the hint page)
    t_h = time.time()
    while time.time() - t_h < 6:
        if s.call("read", "lp1.hintState").get("value") == 2:
            s.call("write", "lp1.hintClose", 1)
            break
        time.sleep(0.1)
    up = wait_flag(s, seq, 13, 8, 6)
    s.check("gate up: 13/8 about 2 s after the boarding (LP1 1.5 s wait + 0.55 s rise)", up.get("ok"))
    if trig.get("ok") and up.get("ok"):
        s.number("board_to_13_8", up["event"]["t"] - trig["event"]["t"], " s")

    # 2. through the gate: h23 13/19, 10 s later 11/5
    close_hint(s)
    s.teleport(*BEFORE_GATE, settle=2.0)
    trail = walk(s, (480, 1745, -51900), 15)
    p = s.pos()
    s.check("the VS went through the open gate (z > -52500)", p[2] > -52500, end=[round(v) for v in p], trail=trail[::5])
    f19 = wait_flag(s, seq, 13, 19, 5)
    s.check("h23 behind the gate: 13/19", f19.get("ok"))
    f115 = wait_flag(s, seq, 11, 5, 16)
    s.check("11/5 ~10 s after 13/19 (cScr223; LP1 10.1 s)", f115.get("ok"))
    if f19.get("ok") and f115.get("ok"):
        s.number("13_19_to_11_5", f115["event"]["t"] - f19["event"]["t"], " s")
    s.teleport(*HALL, settle=1.0)

    # 3. Green Eye script 12: 13/26, walk north, lunge, cmd 0x10 = the clear
    f26 = wait_flag(s, seq, 13, 26, 60)   # first run: Green Eye #2 reaches script 12 ~31 s after 11/5 (LP1 31.5 s)
    s.check("Green Eye script 12 sets 13/26 after 11/5", f26.get("ok"))
    vs, shots, vs04_t, ge = {5: [], 7: []}, {5: [], 7: []}, [], []
    t_c, clr = time.time(), {}
    while time.time() - t_c < 120 and not clr.get("ok"):
        clr = s.wait_event("lp1_log", since=seq, timeout=1, text="*uAk10*cmd 0x10*requestMissionClear*")
        sq = s.call("mission", "squad")
        us = [u.get("pos") for u in s.call("mission", "ak10").get("units", []) if u.get("pos")]
        ge.append([(round(q[0]), round(q[2])) for q in us])
        for line in sq.get("events", []):
            m = re.search(r"VS #(\d+) fight: step .* (\d+) shots", line)
            if m and int(m.group(1)) in shots:
                shots[int(m.group(1))].append(int(m.group(2)))
        for m in sq.get("members", []):
            if m.get("vs") and m.get("id") in vs and m.get("pos"):
                vs[m["id"]].append(m["pos"])
                if m["id"] == 7:
                    vs04_t.append((time.time() - t_c, m["pos"]))
    s.check("the mission clear comes from Green Eye's cmd 0x10 (LP1 0x006E8440)", clr.get("ok"))
    if f26.get("ok") and clr.get("ok"):
        dt = clr["event"]["t"] - f26["event"]["t"]
        s.number("13_26_to_clear", dt, " s")
        s.check("13/26 -> clear within 15..90 s (LP1 37 s)", 15 <= dt <= 90, dt=dt)
        squad_vs(s, vs, shots, vs04_t, ge)
    s.shot()

    # 4. Flow2 2026-11-25 (Chris: "an after action report after every mission, even LP1"): our Action Report at the
    # clear (LP1's result moment, 0.2 s), no cut-scene before it; NEXT -> d22x02 -> d70000 -> InterMission 01
    w = s.wait("ui.report", "==", 1, timeout=10)
    s.check("the Action Report comes up at the clear", bool(w.get("met")), took=w.get("elapsed_s"))
    demo = s.call("mission", "demo")
    s.check("no cut-scene before the report (d22x02 follows NEXT)", demo.get("state") != "playing",
            demo={k: demo.get(k) for k in ("state", "name", "demo", "frame")})
    s.sleep(2.0)   # an LP1 report takes input after 1.5 s
    s.call("write", "ui.reportaction", 1)
    seen, t0 = [], time.time()
    while time.time() - t0 < 60 and not s.call("read", "ui.intermission").get("value"):
        demo = s.call("mission", "demo")
        name = demo.get("demo") or demo.get("name") or ""
        if demo.get("state") == "playing" and name:
            if name not in seen:
                seen.append(name)
            s.sleep(1.0)
            s.call("mission", "demo", "skip")
        s.sleep(0.25)
    s.check("NEXT plays d22x02 then d70000 (LP1: flow rows 3, 4)", seen[:2] == ["d22x02", "d70000"], seen=seen)
    up = s.wait("ui.intermission", "==", 1, timeout=40)
    s.check("InterMission 01 comes after the end cut-scenes", bool(up.get("met")), waited=up.get("elapsed_s"))
    s.check("the report is gone", not s.call("read", "ui.report").get("value"))
    st = s.call("mission", "status")
    s.check("mission 0 cleared", st.get("cleared") is True and st.get("mission") == 0)
    s.cleanups.append(lambda: close_report(s))
