r"""End9 2026-12-08 (parity s223-EN08 / s223-SQ23): Mission 0's VS fight with the Green Eye's attacks ON.
s223_ending runs under notarget (Foes3: no Green Eye volume / foot shape in ours then), so on main nothing checked that the
Green Eye still hits the squad VS at the end. LP1 (Foes3's hitlogs, LP1n end_a / end_b; End0 run 4): 0.33 s after 13/26
its foot shape (entry 6, 3500) hits the squad uVs04 (6000 -> 2500) and act (3, 3) pushes it ~13 m in 2 s; a second foot
hit ~16-18 s in killed it in 2 of 4 LP1 runs (end_b, Squad12's run; End0 run 4 "one died"), end_a survived at 2500.
Ours (lp1_ak10.cpp VsFootHits, LP1 / 10): life 600 -> 250 and the push.
Same route as s223_ending (its helpers) to the VS bay; boards; notarget OFF from the boarding on (god stays on for you);
through the gate; then 25 s after 13/26: the squad uVs04 (record 7) loses life to a foot shape within 2 s of 13/26 and
goes into (3, 3)."""
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s223_ending as E  # noqa: E402

NAME = "s223 VS fight (attacks on): the Green Eye's foot shape hits the squad uVs04 at 13/26 (LP1 +0.33 s, 6000 -> 2500)"
NEEDS = None
TAGS = ("lp1", "s223", "end9", "vsfight")
XFAIL = None


def vs7(s):
    for m in (s.call("mission", "squad").get("members") or []):
        if m.get("vs") and m.get("id") == 7:
            return m
    return None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    E.close_report(s)
    s.warp("lp1 104")
    s.warp("lp1 223")
    E.skip_demos(s)
    s.sleep(3.0)
    seq0 = s.event_seq()
    E.tour(s, E.FIRST)
    if not E.wait_flag(s, seq0, 13, 15, 12).get("ok"):
        s.call("mission", "flag", "13", "15", "1")
    E.tour(s, E.MIDDLE)
    s.teleport(11900, 69, -53750, settle=2.0)
    E.wait_flag(s, seq0, 13, 1, 15)
    seq1 = s.event_seq()
    s.teleport(13402, 60, -54006, settle=1.0)
    t0 = time.time()
    while time.time() - t0 < 120:
        E.skip_demos(s, 4)
        if E.wait_flag(s, seq1, 13, 10, 1).get("ok"):
            break
        try:
            p = s.pos()
        except Exception:  # noqa
            continue
        if abs(p[0] - 14400) < 150 and abs(p[2] + 54500) < 150:
            s.sleep(1.0)
            break
    s.call("mission", "tut", "look", "1")
    E.tour(s, E.SECOND)
    s.teleport(E.BAY_VS[0], E.BAY_VS[1] + 40, E.BAY_VS[2] - 170, settle=1.5)
    seq = s.event_seq()
    s.call("write", "dev.keys", 128)
    t_b, vs = time.time(), False
    try:
        while time.time() - t_b < 6 and not vs:
            vs = "Vs" in str(s.call("read", "player").get("class", ""))
            time.sleep(0.2)
    finally:
        s.call("write", "dev.keys", 0)
    if not s.check("you are in the VS", vs):
        return
    s.call("cheat", "notarget", "off")   # from here on the Green Eye attacks (LP1 has no notarget in these runs)
    t_h = time.time()
    while time.time() - t_h < 6:
        if s.call("read", "lp1.hintState").get("value") == 2:
            s.call("write", "lp1.hintClose", 1)
            break
        time.sleep(0.1)
    E.wait_flag(s, seq, 13, 8, 6)
    E.close_hint(s)
    s.teleport(*E.BEFORE_GATE, settle=2.0)
    E.walk(s, (480, 1745, -51900), 15)
    E.wait_flag(s, seq, 11, 5, 20)
    # End9 2026-12-10 (train 1210d flake, also once on main): the uVs04 stood 1.5-13 m from LP1's spot at 13/26 depending
    # on whether it had finished its walk when our jump to the hall fired 13/26 (LP1's player walks there). Wait up to
    # 45 s for it to arrive first (stops early if 13/26 comes on its own).
    t_a, arrived, closest = time.time(), None, None

    def near(p):   # metres from LP1's stand; keeps the closest seen before 13/26
        nonlocal closest
        d = ((p[0] - 3184) ** 2 + (p[2] + 51500) ** 2) ** 0.5 / 100.0
        closest = d if closest is None else min(closest, d)
        return d
    while time.time() - t_a < 45:
        p = (vs7(s) or {}).get("pos")
        if p and near(p) <= 4.0:
            arrived = round(time.time() - t_a, 1)
            break
        if E.wait_flag(s, seq, 13, 26, 0.5).get("ok"):
            break
    s.number("vs7_arrive_wait_s", arrived if arrived is not None else -1, " s")
    s.teleport(*E.HALL, settle=1.0)
    m0 = vs7(s)
    life0 = (m0 or {}).get("life")
    # the squad uVs04's way to its LP1 stand (3184, 56, -51500; LP1 end_b at 13/26: 3179, 72, -51217)
    trail, t_w, f26 = [], time.time(), {}
    while time.time() - t_w < 60:
        m = vs7(s) or {}
        if m.get("pos"):
            near(m["pos"])
        trail.append((round(time.time() - t_w, 1), m.get("pos"), m.get("actNo"), m.get("vsLeg"), m.get("vsMoving"),
                      m.get("driving"), m.get("path"), m.get("pathI")))
        f26 = E.wait_flag(s, seq, 13, 26, 0.5)
        if f26.get("ok"):
            break
    at26 = (vs7(s) or {}).get("pos")
    s.number("vs7_at_13_26", str(at26))
    s.log("    uVs04 before 13/26: " + " ".join("%s:%s:%s:L%s" % (r[0], r[1], r[2], r[3]) for r in trail[::6]))
    if at26:
        d = ((at26[0] - 3184) ** 2 + (at26[2] + 51500) ** 2) ** 0.5 / 100.0
        s.number("vs7_from_lp1_stand_m", round(d, 1), " m")
    # End9 2026-12-10: where it stands AT 13/26 depends on how long after our hall jump the flag comes (it then walks
    # on toward the player: 1.5-13 m in train runs, 8.1 m after arriving within 4 m); what EN08 fixed is that it
    # reaches LP1's stand on its straight legs, so the check is the closest approach before 13/26
    s.number("vs7_closest_to_stand_m", round(closest, 1) if closest is not None else -1, " m")
    s.check("the squad uVs04 reaches LP1's stand (3184, -51500; LP1 end_b at 13/26 3179, -51217) within 6 m before 13/26",
            closest is not None and closest <= 6.0, closest_m=round(closest, 1) if closest is not None else None, at26=at26)
    if not s.check("13/26 (Green Eye script 12)", f26.get("ok")):
        return
    t26 = time.time()
    rows, first_hit, first_33, died = [], None, None, None
    while time.time() - t26 < 25:
        m = vs7(s) or {}
        t = round(time.time() - t26, 2)
        life = m.get("life")
        rows.append((t, life, m.get("actNo"), m.get("pos")))
        if first_hit is None and life is not None and life0 is not None and life < life0:
            first_hit = t
        if first_33 is None and m.get("actNo") == "0x0303":
            first_33 = t
        if died is None and life is not None and life <= 0:
            died = t
        s.sleep(0.15)
    s.number("vs7_life_before", life0)
    s.number("vs7_life_end", rows[-1][1] if rows else None)
    s.number("vs7_first_hit_s", first_hit if first_hit is not None else -1, " s")
    s.number("vs7_died_s", died if died is not None else -1, " s")
    s.check("the squad uVs04 loses life to a foot shape within 2 s of 13/26 (LP1 0.33 s, 6000 -> 2500)",
            first_hit is not None and first_hit <= 2.0, first_hit=first_hit, life0=life0,
            lives=sorted(set(r[1] for r in rows if r[1] is not None)))
    s.check("it goes into act (3, 3) (LP1's push)", first_33 is not None, first_33=first_33)
    moved = None
    if rows and rows[0][3] and first_hit is not None:
        after = [r for r in rows if r[0] >= first_hit + 2.0 and r[3]]
        if after:
            a, b = rows[0][3], after[0][3]
            moved = round(((a[0] - b[0]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5 / 100.0, 1)
    s.number("vs7_pushed_m_2s", moved if moved is not None else -1, " m")
    s.log("    samples: " + " ".join("%s:%s:%s" % (r[0], r[1], r[2]) for r in rows[::10]))
    # leave no pausing screen up (Warp2's rule): the clear comes ~37 s after 13/26; its report -> d22x02 / d70000 ->
    # InterMission -> START (s104)
    w = s.wait("ui.report", "==", 1, timeout=60)
    if w.get("met"):
        s.sleep(2.0)
        s.call("write", "ui.reportaction", 1)
        t0 = time.time()
        while time.time() - t0 < 60 and not s.call("read", "ui.intermission").get("value"):
            if s.call("mission", "demo").get("state") == "playing":
                s.call("mission", "demo", "skip")
            s.sleep(0.5)
    E.close_report(s)
