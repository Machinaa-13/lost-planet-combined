"""Flow4 2026-11-26 (parity s223-TI03 / s223-FL20 / s223-OB03; Auditor rows 13/13, h15 / h29, BGM00007 ~12 s early):
s223's split-up chain on LP1's timing. LP1's think runs the uAk10 script only while its act isn't busy
(cThinkEnemy::vfunc_06 0x006FDA30, unit +0xBEC bit 0x100), and the script's register timers count 30 fps frames.
Real LP1 (game\\LP1r, work\\scratch\\flow4\\lp1_ak10_wake_stay.json; Retour's tour run3_retour_a): into h0 -> 13/12,
13/1 + group 10 +1.0 s, the uAk10 placed and lunging at once (act 0x1801, busy 1.34 s), idle, 13/13 1.98 s after the
lunge = 4.40 s after 13/12 (tour: 4.41 s). Ours ran the script through the lunge: 13/13 2.1 s after 13/12.
The rest of the chain follows 13/13 (d22x01 -> 13/10 -> h15 / h29 / group 100 / BGM00007), as in LP1.
  1. fresh s223, god + notarget, teleport into h0 at the tour's point 27 (11900 69 -53750).
  2. 13/1 1.0 s after 13/12 (LP1 1.0), 13/13 3.9-4.9 s after 13/12 (LP1 4.40), after the lunge's end (act (0, 0)).
  3. d22x01 skipped -> 13/10 wakes group 100: its acts on LP1's clock (LP1r, lp1_ak10_g100.json, from the wake):
     rear up (1, 4) 0.07 s, its end 3.91 -> 150-frame wait (5.0 s) -> walk (2, 0xE) 8.94 -> charge (1, 1) 12.8, end 15.45
     -> 30-frame wait -> back away (2, 0x10) 16.47 -> turn (2, 0xB) 18.89. Ours before: walk 7.0, charge 10.9, no back
     away (the script ran through the charge)."""
NAME = "s223 split-up chain: Green Eye's script waits for its lunge, 13/13 4.4 s after 13/12 (LP1)"
NEEDS = None
TAGS = ("s223", "ak10_timing")
XFAIL = None
SPEED_OK = True   # Turbo 2026-11-29: times with event t (game seconds under run.py --speed) and s.sleep

import re


def all_events(s, since, kind=None):
    """every event since `since` (the door answers in pages: follow "next")"""
    out = []
    for _ in range(100):
        a = ["since", str(since)] + (["--kind", kind] if kind else [])
        r = s.call("events", *a)
        ev = r.get("events", [])
        out += ev
        nxt = int(r.get("next", since))
        if not ev or nxt == since:
            break
        since = nxt
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 223", fresh=True)
    for _ in range(40):   # the fresh start's d22x06 / d22x00
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    seq = s.event_seq()
    s.teleport(11900, 69, -53750)
    e12 = s.wait_event("lp1_flag", since=seq, timeout=6, fkind=13, no=12, value=1)
    s.check("1. h0: 13/12 at the teleport", e12.get("ok"))
    e13 = s.wait_event("lp1_flag", since=seq, timeout=12, fkind=13, no=13, value=1)
    s.check("2. 13/13 set", e13.get("ok"))
    s.sleep(0.5)
    ev = all_events(s, seq)
    t = {}
    for e in ev:
        if e.get("kind") == "lp1_flag" and e.get("fkind") == 13 and e.get("value") == 1 and e.get("no") in (12, 1, 13):
            t.setdefault(e["no"], e["t"])
    if 12 not in t or 13 not in t or 1 not in t:
        s.check("flags 13/12, 13/1, 13/13 all seen", False, seen=sorted(t))
        return
    d1, d13 = t[1] - t[12], t[13] - t[12]
    s.number("13_12_to_13_1_s", d1, " s")
    s.number("13_12_to_13_13_s", d13, " s")
    s.check("2. 13/1 + group 10 1.0 s after 13/12 (LP1 1.0)", 0.7 <= d1 <= 1.4, took=round(d1, 2))
    s.check("2. 13/13 3.9-4.9 s after 13/12 (LP1 4.40; ours was 2.1)", 3.9 <= d13 <= 4.9, took=round(d13, 2))
    # the order in our ak10 log: lunge act, its end (act (0, 0) after it), then 13/13
    lines = [(e["t"], e.get("text", "")) for e in ev if e.get("kind") == "lp1_log" and "ak10 #" in e.get("text", "") or
             (e.get("kind") == "lp1_log" and "13/13" in e.get("text", ""))]
    lunge = [tt for tt, x in lines if re.search(r"ak10 #\d+ \(variant 0\): act \(1, 0x18\)", x)]
    idle = [tt for tt, x in lines if re.search(r"ak10 #\d+ \(variant 0\): act \(0, 0x00\)", x) and lunge and tt > lunge[0]]
    s.check("2. 13/13 comes after the lunge has ended (LP1: script held while the act is busy)",
            bool(lunge) and bool(idle) and t[13] >= idle[0], lunge=lunge[:1], idle=idle[:1], t13=t[13])
    if idle:
        s.number("lunge_end_to_13_13_s", t[13] - idle[0], " s")

    # 3. group 100 after d22x01
    seq2 = s.event_seq()
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
            break
        s.sleep(0.25)
    w = s.wait_event("lp1_flag", since=seq2, timeout=60, fkind=13, no=10, value=1)
    s.check("3. 13/10 after d22x01 (group 100 wakes)", w.get("ok"))
    if not w.get("ok"):
        return
    s.sleep(24.0)
    t0 = w["event"]["t"]
    acts = []
    for e in all_events(s, seq2, "lp1_log"):
        x = e.get("text", "")
        m = re.search(r"ak10 #\d+ \(variant 1\): act \((\d+), 0x([0-9A-F]{2})\)", x)
        if m and e["t"] >= t0 - 0.5:
            acts.append((round(e["t"] - t0, 2), int(m.group(1)), int(m.group(2), 16)))
    s.number("g100_acts", " ".join("%s:(%d,%X)" % a for a in acts[:12]))

    def first(mode, act, after=-1.0):
        for tt, mo, ac in acts:
            if mo == mode and ac == act and tt > after:
                return tt
        return None
    walk, charge = first(2, 0xE), first(1, 0x1)
    back = first(2, 0x10, charge if charge is not None else 99)
    turn = first(2, 0xB, back if back is not None else 99)
    s.check("3. group 100 walks 8.4-9.9 s after its wake (LP1 8.94: rear up, then 150 frames = 5 s)", walk is not None and 8.4 <= walk <= 9.9, walk=walk)
    s.check("3. its first charge 12.0-13.8 s after the wake (LP1 12.8)", charge is not None and 12.0 <= charge <= 13.8, charge=charge)
    s.check("3. after the charge it backs away (LP1 16.47, 1 s after the charge ends), then turns (LP1 18.89)",
            back is not None and turn is not None and back - charge >= 2.0, back=back, turn=turn)
