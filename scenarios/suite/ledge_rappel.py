r"""Ledge (2026-11-24): LP1's ledge rappel at s223's h22 shaft, ours vs real LP1 (game\LP1h vs game\LP2e, measured
side by side with work\scratch\ledge\probe_lp1.py / probe_ours.py; notes\engine\units-and-characters.md "Ledge rappel").

LP1 (and LP2, same code): walk off an edge -> 15-frame window -> drop deeper than 8 m and a wall within 5 m (4 rays)
-> act (0, 0x45) fire the anchor while falling, 0x46 flight, 0x47 hang, 0x42 idle; S reels out (0x44), W reels up
(0x43). LP1's anchor sticks where the WIRE meets the rim (x ~17385, y ~1490 at h22), so you hang under the edge and
swing +-0.8 m (x 17313..17471); LP2's anchor flew over the rim to the ledge point on the deck (x ~17270) and you swung
+-2.7 m under the deck: fixed by src\lp1\lp1_ledge.cpp ([LP1Test] LedgeRim).
Also s223's glass hatch uOm863f over the shaft: LP1 stands on it (y 1496) until 14/2 shatters it; ours had no collision
(lp1_doors.py: own walk slot 3, off when it breaks).
LP1 numbers (LP1h): 0x45 0.3 s after the walk-off, 0x46 +0.4 s, 0x47 +0.07 s; reel out ~590 cm/s; anchor (17385 1490)."""
import os
import sys
import time

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
import walk as W  # noqa: E402

NAME = "ledge rappel: s223 h22 (hatch holds until 14/2; auto anchor at the rim; LP1 swing; reel out / up)"
NEEDS = None
TAGS = ("lp1", "mission", "player", "collision", "ledge")
XFAIL = None


def unhint(s):
    """LP1's hint pages (Hint, lp1_hints) pause the game: close one like a player (door lp1.hintClose)"""
    if s.read("lp1.hintState", 0) == 2:
        s.call("write", "lp1.hintClose", 1)
        s.sleep(0.3)


def act(s):
    unhint(s)
    r = s.read("player.mRno", 0)
    return (int(r) >> 16) & 0xFF


def face(s, side, yaw):
    for _ in range(60):
        st = side.state()
        e = W.wrap(yaw - st["yaw"]) if st else 0
        if abs(e) < 3:
            break
        side.steer(e)
        s.sleep(0.05)
    side.steer(0.0)


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.ini("Rules.Movement", "Hybrid")   # the default: LP1 feel on LP1 stages (lp1_move.cpp off only with LP2)
    s.warp("lp1 223")
    s.call("mission", "demo", "skip"); s.sleep(1.0); s.call("mission", "demo", "skip")
    side = W.Ours(s.copy, s.agent)
    s.cleanups.append(side.release)
    s.cleanups.append(lambda: s.call("mission", "flag", "14", "2", "0"))

    for _ in range(6):   # still on a wire from an earlier run: off it (a teleport alone doesn't take you off it)
        if act(s) not in (0x25, 0x26, 0x27, 0x28, 0x41, 0x42, 0x43, 0x44, 0x47):
            break
        side.press("grapple")
        s.sleep(1.5)
        s.teleport(17460, 1520, -53000, settle=1.0)
    # 1. the glass hatch holds you before 14/2 (LP1: walked across at y 1496)
    s.ok("mission", "flag", "14", "2", "0")
    s.ok("mission", "break", "2", "reset")
    s.sleep(0.5)
    side.teleport([17460, 1490, -53400])
    face(s, side, 180)
    side.forward(True)
    s.sleep(2.6)
    side.forward(False)
    p = s.pos()
    s.number("hatch_y", round(p[1]))
    s.check("you walk across the closed hatch (LP1 y 1496)", p[2] < -53700 and p[1] > 1480, pos=[round(v) for v in p], act="0x%02X" % act(s))

    # 2. it shatters on 14/2 and its collision goes
    seq = s.event_seq()
    s.ok("mission", "flag", "14", "2", "1")
    s.sleep(1.0)
    b = [o for o in s.ok("mission", "break").get("objects", []) if o.get("cls") == "uOm863f"]
    # Crumble2 2026-11-24: the hatch breaks as LP1 (lp1_crumble): either live Havok pieces (the stand-in is hidden at
    # once, a live host draws the pieces) or the recorded flipbook (the stand-in stays drawn with the frames until
    # LP1's removal at 8.67 s); both count as broken
    cr = s.call("mission", "crumble")
    n = b[0].get("n") if b else None
    seq = any(p.get("n") == n for p in cr.get("playing", [])) or         any(h.get("n") == n and not h.get("finished") for h in (cr.get("live") or {}).get("hosts", []))
    s.check("hatch broken on 14/2", b and b[0].get("broken") and (not b[0].get("drawn") or seq),
            got=b and (b[0].get("broken"), b[0].get("drawn"), "LP1 break playing" if seq else "-"))

    # 3. walk off the edge: auto anchor, hang at the rim
    side.teleport([17460, 1490, -53560])
    face(s, side, 180)
    acts, xs, t0 = [], [], time.time()
    side.forward(True)
    while time.time() - t0 < 4.0:
        if time.time() - t0 > 0.6 and side.keys:
            side.forward(False)
        a = act(s)
        if not acts or acts[-1][1] != a:
            acts.append((round(time.time() - t0, 2), a))
        if time.time() - t0 > 1.5:
            xs.append(s.pos()[0])
        s.sleep(0.03)
    seen = [a for _, a in acts]
    s.number("acts", ["%.2f:0x%02X" % x for x in acts])
    s.check("LP1's sequence 0x45 -> 0x46 -> 0x47 -> 0x42", all(a in seen for a in (0x45, 0x46, 0x47)) and seen[-1] in (0x42, 0x47),
            acts=["0x%02X" % a for a in seen])
    t45 = next((t for t, a in acts if a == 0x45), None)
    t47 = next((t for t, a in acts if a == 0x47), None)
    if t45 is not None and t47 is not None:
        s.number("t45_to_t47_s", round(t47 - t45, 2), " s")
        s.check("anchor to hang in about LP1's time (0.47 s; 0.3..0.8)", 0.3 <= t47 - t45 <= 0.8, s=round(t47 - t45, 2))
    st = s.ok("mission", "ledge").get("status", "")
    s.number("ledge_status", st)
    s.check("the wire caught the rim (lp1_ledge.cpp)", "wire caught the rim" in st, status=st)
    if xs:
        s.number("swing_x", [round(min(xs)), round(max(xs))])
        s.check("you hang and swing under the rim like LP1 (x 17313..17471; LP2 alone went to 16990)",
                min(xs) > 17250 and max(xs) < 17560, x=[round(min(xs)), round(max(xs))])

    # 4. S reels out (LP1 ~590 cm/s) and stops at LP1's 1200 cm wire, above the floor (LP1 feet y 117; floor 72)
    unhint(s)
    y0 = s.pos()[1]
    side.w("dev.keys", 64); s.sleep(1.5)
    y1 = s.pos()[1]
    s.number("reel_out_cm_per_s", round((y0 - y1) / 1.5))
    s.check("S lowers you on the wire (LP1 ~590 cm/s)", 450 <= (y0 - y1) / 1.5 <= 750, cm_per_s=round((y0 - y1) / 1.5))
    s.sleep(3.0); unhint(s)
    side.w("dev.keys", 0)
    yb, ab = s.pos()[1], act(s)
    s.number("bottom_y", round(yb))
    s.check("you stop hanging above the floor, still on the wire (LP1: y 117, act 0x44/0x42; lp1_move.cpp 1200 cm)",
            100 < yb < 200 and ab in (0x42, 0x44), y=round(yb), act="0x%02X" % ab)
    # 5. W reels up, and under this rim you can't climb out (LP1: the rope bends over the rim, 54 cm > 50)
    side.w("dev.keys", 1)
    seen, t0, top = set(), time.time(), 0
    while time.time() - t0 < 7.0:
        seen.add(act(s)); top = max(top, s.pos()[1]); s.sleep(0.05)
    side.w("dev.keys", 0)
    s.number("top_y", round(top))
    s.check("W reels you up to the top (LP1 y 1297)", 1200 < top < 1350, top=round(top))
    s.check("no climb out of h22's shaft (LP1 stays on the wire; LP2 climbed, 0x49)", 0x49 not in seen,
            acts=sorted("0x%02X" % a for a in seen))
    side.press("grapple")   # let go
    s.sleep(1.0)
