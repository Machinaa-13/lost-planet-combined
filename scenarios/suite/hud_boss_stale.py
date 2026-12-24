"""Stale boss gauge (HudScale2 2026-12-24, NamesB6's find: after a warp from the s111 boss to LP2 1-3 an empty
"TARGET 0%" bar stayed on screen; LP2 leaves its gauge flag on, the value was last set long ago). ui_hud.cpp DrawBoss
leaves out a 0 % bar whose value is older than 2.5 s (door hud.staleGauges counts them, hud.bossBars = bars drawn).
  A. warp: s111, the boss awake (its bar shows), warp to LP2 1-3: no boss bar there
  B. the normal way: s111, the boss killed, mission clear, report, InterMission, START -> s102: no boss bar there; the
     number of stale gauges left out says whether the fault happens without a warp too
Pictures: work\\scratch\\hudscale\\boss\\*.png (HUDB_OUT = another folder)."""
import os
import shutil
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import shotui, skip_demos

NAME = "HUD: no empty boss bar left over after a boss stage (warp and the normal mission change)"
NEEDS = None
TAGS = ("hud", "hudscale", "lp1", "s111")
XFAIL = None
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))


def run(s):
    out = os.environ.get("HUDB_OUT", os.path.join(ROOT, "work", "scratch", "hudscale", "boss"))
    os.makedirs(out, exist_ok=True)
    s.ini("UI.HudAlways", "1")
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))

    def shot(tag):
        f = shotui(s, "hudboss_" + tag)
        if f:
            shutil.copyfile(f, os.path.join(out, tag + ".png"))

    def wake():
        seq = s.event_seq()
        s.ok("mission", "fire", "s0")
        s.wait_event("lp1_log", since=seq, timeout=8, text="*group 6 woken*")

    # A. warp away from a live boss
    s.warp("lp1 104")
    s.warp("lp1 111")
    wake()
    s.sleep(8.0)
    bars = s.read("hud.bossBars", 0)
    shot("a_s111_boss")
    s.check("s111: the boss bar shows", (bars or 0) >= 1, bars=bars)
    s.warp("lp2 1 3", timeout=120)
    s.sleep(8.0)
    b2, st2 = s.read("hud.bossBars", 0), s.read("hud.staleGauges", 0)
    shot("a_lp2_1_3")
    s.number("warp_stale_gauges", st2 or 0)
    s.check("after the warp to LP2 1-3: no boss bar", (b2 or 0) == 0, bars=b2, stale=st2)

    # B. the normal way: kill, clear, report, InterMission, START -> s102
    s.warp("lp1 104")
    s.warp("lp1 111")
    seq = s.event_seq()
    wake()
    s.sleep(3.0)
    s.ok("mission", "kill", "boss")
    c = s.wait_event("lp1_clear", since=seq, timeout=45)
    s.check("Mission 1 cleared", c.get("ok"))
    s.sleep(1.0)
    db = s.read("hud.bossBars", 0)
    s.wait("ui.report", "==", 1, timeout=10)
    s.ok("write", "ui.reportaction", 1)
    skip_demos(s, 40)
    s.wait("ui.intermission", "==", 2, timeout=20)
    s.ok("write", "ui.intermissiontyped", 1)
    s.sleep(0.5)
    seq = s.event_seq()
    s.ok("write", "ui.intermissionstart", 1)
    ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
    s.check("START loads s102", ev.get("ok"), stage=ev.get("event", {}).get("stage"))
    s.wait("ui.intermission", "==", 0, timeout=15)
    s.sleep(8.0)
    b3, st3 = s.read("hud.bossBars", 0), s.read("hud.staleGauges", 0)
    shot("b_s102")
    s.number("normal_stale_gauges", st3 or 0)
    s.check("after the normal mission change to s102: no boss bar", (b3 or 0) == 0, bars=b3, stale=st3, bars_at_clear=db)
