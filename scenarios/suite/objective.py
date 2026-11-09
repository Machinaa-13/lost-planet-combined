"""Brief 2026-11-07 (Chris: "Tab when in game for the scoreboard should also tell you the objective, and also in the
menu in the game as well"). The current objective in the hold-Tab scoreboard and the Start menu's OBJECTIVES page
(notes/ingame-menu.md "Current objective"):
  LP2 1-1, 1-3: LP2's own objective (local PDA +0x1BE4 -> MsgGJ 0x684 + n), read at the start; a change (LP2's own
                when it comes in the wait, else the door test write = what LP2's radio window writes) -> previous
                struck through + UPDATED pulse.
  BRIEFING (Brief 2026-11-08): LP1's intermission rundown above the objectives (pause) and a short form on Tab
                (ui.briefing = the mission shown: s104 / s111 -> 1, s223 -> 0 (no intermission), LP2 -> 0).
  Gameplay (Brief 2026-11-08): nothing of the objectives draws (LP2's own "goal" banner hidden too); a data post your
                side takes glows on the compass and fades into the friendly blue (+ "DATA POST SECURED", [UI]
                ObjectiveNotice): UI shots 0.1 / 0.5 / 1.0 / 1.5 / 2.5 s after the capture, LP2 1-1 and LP1 s104.
  LP1 s223, s104, s111: our steps on LP1's flags / zones (lpc\\lp1_objectives.json), advanced by LP1's own flag
                (s223 14/2 = the leader's step), zone (s104 h3) and the boss zone (s111 s0).
Screenshots WITH our UI (LPC.shotui) of Tab and the pause menu at the start and after the change, into
game\\<copy>\\shots\\objective\\. Needs [UI] NewPause=1, NewMenus=1, [LP1Test] Mission=1."""
import os
import shutil
import time

NAME = "objective: Tab scoreboard + pause menu show the current objective (LP2 1-1 / 1-3, LP1 s223 / s104 / s111)"
NEEDS = None
TAGS = ("ui", "objective")

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def shot_ui(s, name):
    """LPC.shotui (Vista): a screenshot taken after our UI drew (the door's shot is taken before it)"""
    gdir = os.path.join(ROOT, "game", s.copy)
    req = os.path.join(gdir, "LPC.shotui")
    done = req + ".done"
    if os.path.exists(done):
        os.remove(done)
    open(req, "w").close()
    t = time.time()
    while time.time() - t < 15 and not os.path.exists(done):
        time.sleep(0.1)
    if not os.path.exists(done):
        s.log("    shot %s: LPC.shotui not answered" % name)
        return None
    time.sleep(0.1)
    fn = open(done, encoding="utf-8", errors="replace").read().strip()
    os.remove(done)
    p = fn if os.path.isabs(fn) else os.path.join(gdir, "shots", fn)
    last = -1
    for _ in range(80):
        if os.path.exists(p):
            sz = os.path.getsize(p)
            if sz == last and sz > 0:
                break
            last = sz
        time.sleep(0.25)
    out = os.path.join(gdir, "shots", "objective")
    os.makedirs(out, exist_ok=True)
    dst = os.path.join(out, name + ".png")
    shutil.copyfile(p, dst)
    s.log("    shot %s" % dst)
    return dst


def views(s, tag):
    """Tab held, then the pause menu on OBJECTIVES: one UI shot each"""
    s.ok("write", "ui.tabmap", 1)
    s.sleep(0.8)
    shot_ui(s, tag + "_tab")
    s.ok("write", "ui.tabmap", 0)
    s.sleep(0.3)
    s.ok("write", "ui.pause", 1)
    s.sleep(0.3)
    s.ok("write", "ui.tab", 1)
    s.sleep(0.9)
    shot_ui(s, tag + "_pause")
    s.ok("write", "ui.action", 1)   # resume
    s.sleep(0.6)


def since(s):
    return s.read("ui.objectiveSince", -1)


def lp2(s, ep, ch):
    tag = "lp2_%d_%d" % (ep, ch)
    s.warp("lp2 %d %d" % (ep, ch))
    s.party(False)
    t0 = time.time()
    no = -1
    while time.time() - t0 < 25:   # LP2 sets it when the area's first radio call ends
        no = s.read("ui.objective", -1)
        if no >= 0:
            break
        time.sleep(0.5)
    s.number(tag + "_first_no", no)
    s.number(tag + "_first_after_s", time.time() - t0, " s")
    s.check(tag + ": LP2's own objective number at the start", no >= 0, no=no)
    s.check(tag + ": no BRIEFING (LP2 has no chapter briefing text)", s.read("ui.briefing", -1) == 0)
    views(s, tag + "_start")
    # a change: LP2's own (radio call after data post captures) if one comes, else the test write its radio window makes
    t0, own, restore = time.time(), None, None
    for post in range(3):   # capture the area's data posts through their own handler (ui.posttest): LP2's radio
        if own is not None:  # calls that follow may move the objective on by themselves
            break
        try:
            s.ok("write", "ui.posttest", post)
        except Exception as e:  # noqa: BLE001
            s.log("    posttest %d: %s" % (post, e))
            continue
        t1 = time.time()
        while time.time() - t1 < 14:
            n = s.read("ui.objective", -1)
            if n != no and n >= 0:
                own = n
                break
            time.sleep(0.5)
    if own is None:
        nxt = (no + 1) if no >= 0 else 0
        s.ok("write", "ui.objective", nxt)
        s.sleep(0.6)
        own = s.read("ui.objective", -1)
        s.check(tag + ": test change taken (PDA +0x1BE4)", own == nxt, now=own, want=nxt)
        restore = no
    else:
        s.log("    LP2 changed the objective by itself: %d -> %d" % (no, own))
        s.check(tag + ": LP2 moved its own objective on", True, before=no, after=own)
    s.sleep(0.4)
    sc = since(s)
    s.check(tag + ": UPDATED pulse running", 0 <= sc < 8, since=sc)
    views(s, tag + "_changed")
    if restore is not None:   # LP2's own number back (the test write is what its radio window does)
        s.ok("write", "ui.objective", restore)


def lp1(s, stage, step):
    tag = "lp1_s%d" % stage
    s.warp("lp1 %d" % stage)
    s.party(False)
    s.sleep(1.0)
    r0 = s.read("ui.objective", -1)
    s.check(tag + ": a current step at the start", r0 >= 0, row=r0)
    want = {223: 0, 104: 1, 111: 1}.get(stage)   # Brief 2026-11-08: LP1's intermission rundown (none for the prologue)
    b = s.read("ui.briefing", -1)
    s.check(tag + ": BRIEFING shows LP1's intermission rundown of mission %s" % want, b == want, briefing=b, want=want)
    views(s, tag + "_start")
    step()
    t0 = time.time()
    r1 = r0
    while time.time() - t0 < 4:
        r1 = s.read("ui.objective", -1)
        if r1 != r0:
            break
        time.sleep(0.25)
    s.check(tag + ": the step advanced", r1 != r0, before=r0, after=r1)
    sc = since(s)
    s.check(tag + ": UPDATED pulse running", 0 <= sc < 8, since=sc)
    views(s, tag + "_changed")


def gameplay_shots(s, tag):
    """Brief 2026-11-08 (Chris: objectives must not draw in gameplay): a plain gameplay UI shot, nothing open"""
    s.check(tag + ": no Tab / pause menu open", s.read("ui.tabmap", 0) == 0 and s.read("ui.pause", 0) == 0)
    shot_ui(s, tag + "_gameplay")


def glow_sequence(s, tag, post):
    """Brief 2026-11-08: capture data post `post` through its own handler (ui.posttest) and shoot the compass glow"""
    log = os.path.join(ROOT, "game", s.copy, "LPC.log")
    n0 = os.path.getsize(log)
    s.ok("write", "ui.posttest", post)
    t0 = time.time()
    got = False
    while time.time() - t0 < 6 and not got:
        with open(log, "rb") as f:
            f.seek(n0)
            got = b"taken by your side: compass glow" in f.read()
        if not got:
            time.sleep(0.05)
    s.check(tag + ": the compass saw the capture (glow started)", got)
    tc = time.time()
    for want in (0.1, 0.5, 1.0, 1.5, 2.5):
        while time.time() - tc < want:
            time.sleep(0.02)
        shot_ui(s, "%s_glow_%03d" % (tag, int(want * 100)))


def run(s):
    # Brief 2026-11-08: gameplay shows nothing of the objectives; a data post capture glows on the compass
    s.warp("lp2 1 1")
    s.party(False)
    t0 = time.time()
    while time.time() - t0 < 25 and s.read("ui.objective", -1) < 0:   # LP2 sets the first objective (its banner time)
        time.sleep(0.5)
    s.sleep(0.5)
    gameplay_shots(s, "lp2_1_1")
    glow_sequence(s, "lp2_1_1", 0)
    s.warp("lp1 104")
    s.party(False)
    s.sleep(1.0)
    gameplay_shots(s, "lp1_s104")
    glow_sequence(s, "lp1_s104", 0)
    lp2(s, 1, 1)
    lp2(s, 1, 3)
    lp1(s, 223, lambda: s.ok("mission", "flag", "14", "2", "1"))   # the leader's step (LP1 sets it after h5 / h4)
    lp1(s, 104, lambda: s.ok("mission", "fire", "h3"))             # "cut the Akrid off at the source" zone
    lp1(s, 111, lambda: s.ok("mission", "fire", "s0"))             # the boss's spawn zone
    log = os.path.join(ROOT, "game", s.copy, "LPC.log")
    tail = open(log, encoding="utf-8", errors="replace").read()[-200000:]
    s.check("LPC.log has objective lines", "objective: " in tail)
