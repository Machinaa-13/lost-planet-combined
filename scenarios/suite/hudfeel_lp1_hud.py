r"""HudFeel 2026-12-02: LP1 HUD rules on LP1 stages (notes\lp1-m01-parity.md m01-HU07, m01-HU10).
1. m01-HU10: an LP1 radio line keeps its time under our pause menu (LP1's message window is frozen while paused; the
   voice is paused with LP2's sound) and comes back after it; the line isn't drawn over the menu (lp1_radio_ui.cpp
   Lp1RadioCovered, checked by shot in work\scratch\hudfeel).
2. m01-HU07: s111's uAk40 gets OUR boss bar, not LP1's gauge (Chris 2026-12-06: our old bar back, [UI] Lp1BossBar=0
   default): hud.lp1Boss stays 0 and our bar isn't left out (hud.lp2BossSkipped 0) once the uAk40 is made.
LP1 reference: radio window / CALL shots game\LP1h\shots\hf_call_*.png; boss gauge game\LP1k\shots\boss_uAk40_lp1.png."""
import time

NAME = "LP1 HUD: radio line held under the pause menu; s111 boss gets our own boss bar"
NEEDS = None
TAGS = ("hud", "lp1", "radio")
XFAIL = None


def sub(s):
    st = s.call("mission", "status")
    return (st.get("subtitle") or "") if isinstance(st, dict) else ""


def run(s):
    s.warp("lp1 104")
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.sleep(12.0)   # the stage's own opening lines
    t0 = time.time()
    while sub(s) and time.time() - t0 < 20:
        time.sleep(0.2)
    s.ok("mission", "say", "33", "40")
    t0 = time.time()
    while not sub(s) and time.time() - t0 < 10:
        time.sleep(0.1)
    line = sub(s)
    s.check("radio line 33:40 up", bool(line), line=line[:40])
    s.write("ui.pause", 1, undo=False)
    s.cleanups.append(lambda: s.write("ui.pause", 0, undo=False))
    s.sleep(8.0)
    held = sub(s)
    s.check("the line is still there after 8 s in the pause menu (its time stands still)", held == line, now=held[:40])
    s.write("ui.pause", 0, undo=False)
    t1 = time.time()
    while sub(s) == line and time.time() - t1 < 30:
        time.sleep(0.1)
    after = time.time() - t1
    s.number("line_after_resume_s", after, " s")
    s.check("it runs out after the pause, within its own page time (< 12 s)", 0.5 < after < 12.0, seconds=round(after, 2))
    # boss gauge
    s.warp("lp1 111")
    s.check("no boss gauge at the s111 start", not s.read("hud.lp1Boss", 0), lp1Boss=s.read("hud.lp1Boss", 0))
    s.teleport(874, 1579, -32286, settle=1.0)
    t0 = time.time()
    while time.time() - t0 < 30 and not (s.units("--class", "uAk40") or []):
        time.sleep(0.25)
    s.sleep(3.0)
    s.number("boss_after_s", time.time() - t0, " s")
    s.check("the uAk40 is there", bool(s.units("--class", "uAk40") or []))
    s.check("LP1's gauge stays off (default Lp1BossBar=0)", not s.read("hud.lp1Boss", 0), lp1Boss=s.read("hud.lp1Boss", 0))
    s.check("our own boss bar is not left out", not s.read("hud.lp2BossSkipped", 0),
            skipped=s.read("hud.lp2BossSkipped", 0))
