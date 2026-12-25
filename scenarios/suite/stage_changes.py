r"""Mods1 2026-12-24 (dll\\src\\lp1\\mission.cpp JumpKeepPlace, ArrivalNet): LP1's real stage changes, on foot through the
exit zones, no warp in between. LP1's jumps with SUCCESS AREA JUMP SET 0 leave you where you are; we used the stored
position, 0 0 0 in 29 of them: s121 -> s124 dropped you into the void and Retry brought you back there. Checks after
every change: floor under your feet, the checkpoint is where you stand, the view as before (keep) ; Retry after
s121 -> s124; the same change in a Vital Suit (you arrive at the same place, on foot); the net: a checkpoint at 0 0 0 or over nothing brings you to a real one;
the table: no jump of any LP1 stage can end at 0 0 0."""
NAME = "LP1 stage changes: you arrive on the floor, in every stage of Missions 1 and 2"
NEEDS = None
TAGS = ("lp1", "mission", "stagejump", "mods1")
XFAIL = None

import glob
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _mods1 as M  # noqa: E402

# stage, a spot in its exit zone, the next stage, stays where you are
CHAIN = (("104", (-278, -10560, -28458), "111", False),
         ("102", (5171, -17150, -765), "105", True), ("105", (5284, -14250, -10912), "106", True),
         ("106", (6120, -13760, 27385), "121", False), ("121", (-17546, -11890, 77802), "124", True),
         ("124", (-16391, -10866, 93427), "123", False))


def view(s):
    for _ in range(40):   # boarding a suit changes the camera: it is away for a moment
        a, t = s.read("camera.pos", default=0), s.read("camera.target", default=0)
        if a and t:
            break
        s.sleep(0.1)
    else:
        raise RuntimeError("no camera for 4 s (lp1.hintState %s: 2 = a tutorial page holds the game)" % s.read("lp1.hintState", default="?"))
    return math.degrees(math.atan2(t[0] - a[0], t[2] - a[2]))


def close_page(s):
    """LP1's page about the first Vital Suit of a session holds the game until you close it; no camera, no player till then"""
    up = s.wait("lp1.hintState", "==", 2, timeout=5)
    s.check("LP1's page about your first Vital Suit is up", up.get("ok"))
    s.ok("write", "lp1.hintClose", 1)
    s.check("closed: the game goes on", s.wait("lp1.hintState", "==", 0, timeout=5).get("ok"))


def off(a, b):
    return abs((a - b + 180) % 360 - 180)


def stands(s, what):   # the ray meets what shots meet: up to 46 cm above the ground you walk on
    s.sleep(3)
    m = s.ok("mission", "status")
    p = s.pos()
    s.check(what + ": floor under your feet", m["floor"] != -1 and -60 < m["floor"] < 80, floor=m["floor"], pos=p)
    if s.mates:
        a = mates(s)
        s.sleep(1)
        b = mates(s)
        d = [round(math.dist(q, p) / 100, 1) for q in b.values()]
        s.check(what + ": all %d partners there, alive, within 15 m" % s.mates, len(b) == s.mates and max(d) < 15, metres=d, at=list(b.values()))
        s.check("none of them falls", all(k in b and abs(b[k][1] - q[1]) < 150 for k, q in a.items()) and all(abs(q[1] - p[1]) < 400 for q in b.values()), before=list(a.values()))
    return m, p


def mates(s):
    return {u["ref"]: u["pos"] for u in s.units("--class", "uHm*", "--kind", "all", "--limit", "0")
            if u.get("line") == 13 and not u.get("you") and (u.get("life") or 0) > 0}


def change(s, stage, at, to, keep, turn=0):
    if turn:   # look somewhere else than the stage's own start does
        s.write("dev.turn", turn, undo=False)
        s.sleep(1)
        s.write("dev.turn", 0, undo=False)
        s.sleep(0.5)
    v0 = view(s)
    q = s.event_seq()
    s.teleport(*at, settle=0)
    p0 = s.pos()
    a = s.wait_event("lp1_log", since=q, timeout=60, text="stage s%s loaded*" % to)
    s.check("s%s -> s%s by its exit zone" % (stage, to), a.get("ok"))
    if not a.get("ok"):
        raise RuntimeError("no stage change")
    m, p = stands(s, "s%s -> s%s" % (stage, to))
    v = view(s) if keep else 0
    if keep:
        s.check("you stand where you were", math.dist(p, p0) < 300, before=p0, after=p)
        s.check("you look where you looked", off(v, v0) < 12, before=round(v0), after=round(v))
    s.check("the net had nothing to do", m["net_saves"] == s.net0, saves=m["net_saves"])
    return m, p


def retry(s, what):
    s.call("cheat", "god", "off")
    s.ok("mission", "die")
    s.wait("ui.lp1continue", "==", 2, timeout=30)
    s.ok("write", "ui.lp1continue", 1)
    r = s.wait("ui.lp1continue", "==", 0, timeout=60)
    s.call("cheat", "god", "on")
    s.check(what + ": Retry", r.get("ok"))
    return stands(s, what + ", after Retry")


def table(s):
    n, bad = 0, []
    for f in sorted(glob.glob(os.path.join(os.path.dirname(os.path.dirname(HERE)), "..", "game", s.copy, "nativePC", "lpc", "s*", "mission.json"))):
        with open(f, encoding="utf8") as h:
            d = json.load(h)
        if not any(d.get("start") or []):
            bad.append(d["stage"] + " start")
        for z in d["hit"]:
            j = z.get("jump")
            if j:
                n += 1
                if "set" not in j or (j["set"] and not any(j["pos"])):
                    bad.append("%s h%d -> %s" % (d["stage"], z["index"], j["stage"]))
    s.check("no stage change of any LP1 stage can end at 0 0 0", n > 40 and not bad, changes=n, bad=bad)


def run(s):
    table(s)
    was = s.read("lp1.partners")
    s.cleanups.append(lambda: s.warp("dev"))
    s.cleanups.append(lambda: s.write("lp1.partners", was, undo=False))
    for on in (0, 1):   # alone, then with the 3 AI partners ([Rules] Lp1Partners=On)
        s.write("lp1.partners", on, undo=False)
        s.warp("dev")
        s.log("--- %s" % ("with AI partners" if on else "alone"))
        s.mates = 3 if on else 0
        chain(s)
    # partners that stand next to you keep their places
    s.warp("lp1 121")
    M.setup(s, god=True)
    s.party(True)
    x, y, z = CHAIN[4][1]
    s.teleport(-19000, -11330, z, settle=2)
    s.sleep(6)
    before = mates(s)
    s.log("    partners before: %s" % before)
    change(s, "121 with partners following", (x, y, z), "124", True)


def chain(s):
    M.setup(s, god=True)
    s.party(bool(s.mates))
    s.net0 = 0
    cur = None
    for stage, at, to, keep in CHAIN:
        if stage != cur:
            s.warp("lp1 " + stage)
            M.setup(s, god=True)
            s.party(bool(s.mates))
            s.net0 = s.ok("mission", "status")["net_saves"]
        m, p = change(s, stage, at, to, keep, turn=70 if keep else 0)
        if stage == "121":
            _, p1 = retry(s, "s124 right after the change")
            s.check("Retry is where you came in", math.dist(p1, p) < 400, first=p, retry=p1)
            for bad in ((0, 0, 0), (0, -9000, 0)):
                s.ok("mission", "badcp", *[str(v) for v in bad])
                m, p2 = retry(s, "a checkpoint saved at %d %d %d" % bad)
                s.check("the net moved you", m["net_saves"] > s.net0, saves=m["net_saves"], pos=p2)
                s.net0 = m["net_saves"]
        cur = to
    # the same change in a Vital Suit
    s.warp("lp1 121")
    M.setup(s, god=True)
    x, y, z = CHAIN[4][1]
    s.teleport(-19500, -11300, 77802, settle=2)
    if s.mates:
        return
    s.ok("mission", "flag", 1, 4, 0)   # "first suit" (kept for the session): the same start whatever ran before
    s.ok("mission", "flag", 2, 4, 0)
    M.ride(s, "uVs16")   # s121's own suit
    close_page(s)
    change(s, "121 in a suit", (x, y + 20, z), "124", True)
    me = [u["class"] for u in s.units("--raw") if u.get("you")]
    s.check("one you (on foot: LP2 frees the suit with its area, vs.md)", len(me) == 1, you=me)
