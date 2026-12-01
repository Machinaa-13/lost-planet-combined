"""Results 2026-11-08 (Chris: "the coins around LP1 ... add them to the after action report", "sure we can do ranks
too"): LP1's target marks (uOm7003, one letter of the mission's word each: Mission 1 = EARTH) are in our stages on the
current difficulty only (Normal: s104 T A R, s111 E H, as in real LP1), can be shot (aim + fire through the door), each
one counts once (lp1.marks, bit n = letter n), the run survives the walk s104 -> s111, and the Action Report at the
clear shows them (ui.marks) with our LP1 rank (ui.lp1rank), saves them (LPCStats.ini [Marks.<player>] m01_L1) and the
best rank of the mission's stages ([BestRank.<player>] lp1_s104 / lp1_s111). NEXT then starts a new run (s102: 0).
Needs [LP1Test] DifficultySets (Match) and LP2 difficulty Normal."""
import configparser
import os
import sys
import time

import os as _os, sys as _sys
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))  # Flow 2026-11-24: the suite's _flow.py
from _flow import skip_demos   # Flow 2026-11-24

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NAME = "LP1 target marks: shoot Mission 1's five, report shows EARTH + our rank, saved"
NEEDS = None
TAGS = ("ui", "report", "lp1", "marks")

WORD = "EARTH"
WANT = {"s104": {2, 3, 4}, "s111": {1, 5}}   # LP1 Normal set (seen in real LP1, game\LP1n, 2026-11-08)
OFFSETS = [(r * dx, h, r * dz) for h, r in ((150, 500), (300, 800), (100, 300)) for dx, dz in
           ((1, 0), (-1, 0), (0, 1), (0, -1), (0.7, 0.7), (-0.7, 0.7), (0.7, -0.7), (-0.7, -0.7))]


def marks(s):
    return [u for u in s.units("--class", "uOm7003", "--limit", "0")]


def shoot_mark(s, u):
    """fly mode holds you in the air (no falls off ledges), aim, fire; next spot if the mark is still there"""
    q = u["pos"]
    tgt = [q[0], q[1] + 40, q[2]]
    s.ok("fly", "on")
    try:
        return _shoot_from(s, u, q, tgt)
    finally:
        s.call("fly", "off")


def _shoot_from(s, u, q, tgt):
    for off in OFFSETS:
        s.teleport(q[0] + off[0], q[1] + off[1], q[2] + off[2], settle=1.2)
        _aim.aim(s, tgt)
        _aim.aim(s, tgt, tol=0.5)
        _aim.shoot(s, 1.2)
        time.sleep(1.8)
        if not any(x["ref"] == u["ref"] for x in marks(s)):
            return True
    return False


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 223")              # another mission first: s104 then starts a fresh run
    s.warp("lp1 104")
    s.check("a fresh run: no letters", s.read("lp1.marks", -1) == 0, marks=s.read("lp1.marks", -1))
    found = 0
    for st in ("s104", "s111"):
        if st != "s104":
            s.warp("lp1 111")
            s.party(False)
        ms = marks(s)
        letters = set()
        for u in ms:
            at = s.read("unit:%s" % u["ref"]).get("at")
            letters.add(s.read("@%s:uCharacter.mUserWork_1" % at, 0))
        s.check("%s: LP1's Normal marks are here (letters %s)" % (st, sorted(WANT[st])), letters == WANT[st],
                letters=sorted(letters), count=len(ms))
        for u in ms:
            before = s.read("lp1.marks", 0)
            ok = shoot_mark(s, u)
            after = s.read("lp1.marks", 0)
            s.check("%s: mark %s shot and counted" % (st, u["ref"]), ok and bin(after).count("1") == bin(before).count("1") + 1,
                    before=hex(before), after=hex(after))
        found = s.read("lp1.marks", 0)
    s.check("all five letters of EARTH in the run", found == 0x3E, marks=hex(found))
    # the clear and the report (back on the ground at the stage start first)
    s.teleport(590, -120, -13832, settle=2.0)
    seq = s.event_seq()
    s.ok("mission", "fire", "s0")
    s.wait_event("lp1_log", since=seq, timeout=5, text="*group 6 woken*")
    s.ok("mission", "kill", "boss")
    # EndFlow 2026-11-30: uAk40's LP1 death act comes first since Hive2 (clear ~22 s after the kill, LP1 23 s)
    t_kill = time.time()
    c = s.wait_event("lp1_clear", since=seq, timeout=50)
    s.check("lp1_clear", c.get("ok"))
    if c.get("ok"):
        s.number("kill_to_clear_s", time.time() - t_kill, " s")
    w = s.wait("ui.report", "==", 1, timeout=30)   # Flow 2026-11-24: at the clear; d11x00 follows NEXT
    s.check("the report came up", w.get("met"))
    s.check("report: target marks 0x3E (EARTH)", s.read("ui.marks", 0) == 0x3E, marks=hex(int(s.read("ui.marks", 0))))
    rk = s.read("ui.lp1rank", -1)
    s.check("report: our LP1 rank", 0 <= rk <= 4, rank="SABCD"[int(rk)] if 0 <= rk <= 4 else rk)
    s.number("lp1_rank", rk)
    s.sleep(2.0)
    s.shot_window = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))),
                                 "game", s.copy, "shots", "marks_report_%s.png" % time.strftime("%H%M%S"))
    os.system('powershell -ExecutionPolicy Bypass -File "%s" -Copy %s -Out "%s" >nul' % (
        os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "scratch", "forge", "winshot.ps1"),
        s.copy, s.shot_window))
    ini = configparser.RawConfigParser(strict=False)
    ini.optionxform = str
    ini.read(os.path.join(os.path.dirname(s.shot_window), "..", "LPCStats.ini"), encoding="utf-8")
    msec = [x for x in ini.sections() if x.startswith("Marks.")]
    rsec = [x for x in ini.sections() if x.startswith("BestRank.")]
    saved = int(ini.get(msec[0], "m01_L1", fallback="0"), 0) if msec else 0
    s.check("saved: LPCStats.ini [Marks.*] m01_L1 has EARTH", saved & 0x3E == 0x3E, saved=hex(saved))
    s.check("saved: best rank for lp1_s104 and lp1_s111", bool(rsec) and ini.has_option(rsec[0], "lp1_s104")
            and ini.has_option(rsec[0], "lp1_s111"), sections=rsec)
    seq = s.event_seq()
    s.ok("write", "ui.reportaction", 1)
    skip_demos(s, 40)   # Flow 2026-11-24: d11x00, then the InterMission screen: START MISSION
    if s.wait("ui.intermission", "==", 2, timeout=20).get("met"):
        s.ok("write", "ui.intermissionstart", 1)
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    s.check("NEXT: s102 loads", ev.get("ok") and ev.get("event", {}).get("stage") == "s102")
    s.sleep(2.0)
    s.check("a new run in Mission 2: no letters", s.read("lp1.marks", -1) == 0, marks=s.read("lp1.marks", -1))
