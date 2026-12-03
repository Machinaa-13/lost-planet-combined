"""Fix2 2026-12-02: LP1 stage -> LP2 chapter -> LP1 again. lp1\\mission.cpp now unloads the LP1 stage once an LP2
chapter has loaded (before, Lp1MissionStage() kept the old stage on LP2 chapters until you came back to aArea_1_08:
1-3 pirates named "Snow Pirate", LP1 audio gains and LP1 voice watches running in LP2). Checks:
  s104 (fresh, checkpoint h7, group 41 woken, flag 13/30) -> warp lp2 1 3:
    the stage's onUnload hooks run there (door event lp1_stage_unloaded s104, LPC.log "LP1 stage s104 unloaded"),
    mission status stage "(none)", LP1 audio gain off, LP1 voice gone, the MISSION FAILED screen idle,
    fx status no stage, `state save` records no LP1 stage;
  -> warp lp1 104: a plain load (stage s104, mission 1, no "retry" checkpoint jump), its hooks load again (fx stage s104,
    zones armed: h1 fires at its spot), LP1 gain on;
  -> death -> MISSION FAILED -> Retry (Continue): back at the checkpoint, alive;
  -> warp lp2 1 3 -> MISSION FAILED is not offered on LP2 (the LP2 death is LP2's own respawn), then warp lp1 223:
    s223 loads as a mission start."""
import os
import re
import time

NAME = "LP1 -> LP2 chapter -> LP1: the LP1 stage unloads on the LP2 chapter, comes back clean (warp, continue)"
NEEDS = None
TAGS = ("warp", "lp1", "continue")


def _size(p):
    try:
        return os.path.getsize(p)
    except OSError:
        return 0


def _tail(p, n0):
    try:
        with open(p, "rb") as f:
            f.seek(n0)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def status(s):
    return s.ok("mission", "status")


def wait_stage(s, want, timeout=15.0):
    t0 = time.time()
    st = None
    while time.time() - t0 < timeout:
        st = status(s).get("stage")
        if st == want:
            return st, time.time() - t0
        s.sleep(0.25)
    return st, None


def run(s):
    log = os.path.join(r"D:\Lost Planet Combined\game", s.copy, "LPC.log")
    s.ini("LP1Test.Lp1Continue", 1)
    s.ini("Rules.BattleGauge", 0)
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    # ---- LP1 s104, some state
    s.warp("lp1 104", fresh=True)
    st = status(s)
    s.check("s104 loaded, checkpoint h7", st.get("stage") == "s104" and st["checkpoint"].get("from") == "h7", cp=st.get("checkpoint"))
    s.ok("mission", "fire", "s7")
    s.ok("mission", "flag", 13, 30, 1)
    s.sleep(1.0)
    # ---- LP2 chapter
    n0 = _size(log)
    seq = s.event_seq()
    s.warp("lp2 1 3")
    s.settle()
    ev = s.wait_event("lp1_stage_unloaded", since=seq, timeout=15)
    s.check("LP2 1-3: the LP1 stage's onUnload hooks ran (door event lp1_stage_unloaded)", ev.get("met"),
            ev=ev.get("event"))
    stage, took = wait_stage(s, "(none)")
    s.check("LP2 1-3: mission status has no LP1 stage", stage == "(none)", stage=stage)
    txt = _tail(log, n0)
    s.check("LPC.log: LP1 stage s104 unloaded on the LP2 chapter", "LP1 stage s104 unloaded" in txt)
    gains = re.findall(r"audio: LP1 stage gain (on|off)", txt)
    s.check("LP2 1-3: LP1 audio gain off", gains[-1:] == ["off"], gains=gains)
    s.check("LP2 1-3: LP1 voice dropped the stage", "lp1 voice: stage s104 gone" in txt)
    s.check("LP2 1-3: MISSION FAILED screen idle", s.read("ui.lp1continue", -1) == 0, v=s.read("ui.lp1continue", -1))
    fx = s.call("fx", "status")
    s.check("LP2 1-3: fx has no LP1 stage", not fx.get("stage"), fx_stage=fx.get("stage"))
    sv = s.call("state", "save", "fix2_rt")
    s.check("LP2 1-3: a save-state records no LP1 stage", sv.get("ok") and not sv.get("stage"), save=str(sv)[:300])
    s.call("state", "drop", "fix2_rt")
    # ---- back to LP1 s104 (a plain load, no retry)
    n0 = _size(log)
    s.warp("lp1 104")
    st = status(s)
    s.check("back on s104 (mission 1)", st.get("stage") == "s104" and st.get("mission") == 1, stage=st.get("stage"), mission=st.get("mission"))
    txt = _tail(log, n0)
    s.check("s104 loaded as a load, not a checkpoint retry", "reloaded without a jump" not in txt and "stage s104 loaded" in txt)
    fx = s.call("fx", "status")
    s.check("s104: fx stage s104 again", fx.get("stage") == "s104", fx_stage=fx.get("stage"))
    gains = re.findall(r"audio: LP1 stage gain (on|off)", txt)
    s.check("s104: LP1 audio gain on", gains[-1:] == ["on"], gains=gains)
    seq = s.event_seq()
    s.teleport(588.4, -18357.4 + 50, 7832.9, settle=1.0)
    e = s.wait_event("lp1_log", since=seq, timeout=8, text="*zone h1 fired*")
    s.check("s104: its zones are armed (h1 fires at its spot)", e.get("ok"))
    # ---- Continue: death -> MISSION FAILED -> Retry
    cp = status(s)["checkpoint"]
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    r = s.wait("ui.lp1continue", "==", 2, timeout=20)
    s.check("s104: MISSION FAILED screen after the death", r.get("ok"))
    s.ok("write", "ui.lp1continue", 1)
    r = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.check("Retry: back in play", r.get("ok"))
    s.sleep(1.0)
    p = s.pos()
    d = sum((a - b) ** 2 for a, b in zip(p, cp["pos"])) ** 0.5
    s.check("Retry: at the checkpoint %s" % cp.get("from"), d < 300, pos=p, cp=cp["pos"])
    s.check("Retry: alive", s.read("player.mLife", -1) > 0)
    # ---- LP2 again, then s223 as a mission start
    s.warp("lp2 1 3")
    s.settle()
    stage, _ = wait_stage(s, "(none)")
    s.check("LP2 1-3 (second time): no LP1 stage", stage == "(none)", stage=stage)
    n0 = _size(log)
    s.warp("lp1 223")
    st = status(s)
    txt = _tail(log, n0)
    s.check("s223 after LP2: mission 0 started", st.get("stage") == "s223" and "mission 0 " in txt and "started in s223" in txt,
            stage=st.get("stage"))
