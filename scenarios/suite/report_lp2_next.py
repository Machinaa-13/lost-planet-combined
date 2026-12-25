"""Results 2026-11-06 (Chris: after 1-1 our Action Report's NEXT LEVEL showed LP2's old AREA RESULTS screen instead of
moving on). LP2's result screens never took our synthetic presses (they read sPlanetFlash's menu command bits, not
sPlanetPad +0x7B8); ui_report.cpp now ends them through their own state (notes/ingame-menu.md "Action Report: LP2's
results flow driven"). This plays two real area ends through LP2's goal vote (gm +0x2D4 = the next area number, what a
player reaching the goal writes):
  1-01 -> area result only            -> NEXT LEVEL -> aArea_1_02
  1-06 -> area result + chapter result -> NEXT LEVEL -> aArea_1_07 (continue, not LP2's save-and-quit to aCampaign)
and checks that LP2's own result screens never show (ui.lp2screens), that LP2's rank was read (ui.rank) and how long
NEXT LEVEL takes. The shared save (Documents\\CAPCOM\\LOST PLANET 2) is backed up first and put back afterwards
(LP2 saves at the next chapter's start); refuses to run while Chris's game\\LP2 runs."""
import os
import shutil
import subprocess
import time

NAME = "LP2 chapter end: Action Report NEXT LEVEL moves on, LP2's results screens never show, rank read"
NEEDS = None
TAGS = ("ui", "report", "lp2")

# XliveSetup 2026-12-24: the copy's own save folder (LPCNet.ini SaveRoot, gamecopy\\saveguard.py), never Documents
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def save_dir(s):
    return os.path.join(ROOT, "game", s.copy, "lpc-docs", "CAPCOM", "LOST PLANET 2")


def chris_running():
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-Process LP2DX11 -ErrorAction SilentlyContinue | ForEach-Object { $_.Path }"],
                         capture_output=True, text=True).stdout
    return any(l.strip().lower().endswith("\\game\\lp2\\lp2dx11.exe") for l in out.splitlines())


def save_backup(s):
    if chris_running():
        raise RuntimeError("Chris's game\\LP2 is running: not touching the shared save")
    bak = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "scratch",
                       "results", "save-" + time.strftime("%Y%m%d-%H%M%S"))
    shutil.copytree(save_dir(s), bak)

    def restore():
        if chris_running():
            s.log("    save NOT restored (Chris's game runs now); backup in %s" % bak)
            return
        changed = []
        for root, _, files in os.walk(bak):
            for f in files:
                src = os.path.join(root, f)
                dst = os.path.join(save_dir(s), os.path.relpath(src, bak))
                if not os.path.exists(dst) or open(src, "rb").read() != open(dst, "rb").read():
                    shutil.copy2(src, dst)
                    changed.append(os.path.relpath(src, bak))
        s.log("    save restored from %s (%s)" % (bak, ", ".join(changed) if changed else "unchanged"))
    s.cleanups.append(restore)


def retry(fn, *a):
    """door reads can miss while a level loads (pipe busy): retry for up to 5 s"""
    t0 = time.time()
    while True:
        try:
            return fn(*a)
        except Exception:  # noqa: BLE001
            if time.time() - t0 > 5:
                raise
            time.sleep(0.2)


def scene(s):
    return retry(lambda: s.call("read", "scene").get("scene", ""))


def rd(s, target, default):
    return retry(s.read, target, default)


def chapter_end(s, area, next_area, want_scene, chapter, settle=True):
    """end `area` through LP2's goal vote, press NEXT LEVEL as soon as the report is up, follow to `want_scene`.
    settle (WarpSafe 2026-11-30): then wait until LP2 has finished loading it (the scene name changes as soon as the
    switch runs, the area loads for 1-2 s more); a warp sent into that load died on rader_map_6_01 (EndFlow)."""
    tag = "1-%02d" % area
    s.warp("lp2 1 %d" % area)
    s.sleep(3.0)
    s.write("@gm+0x2D4:u8", next_area, unsafe=True, undo=False)  # player 1 at the goal -> next area
    t0 = time.time()
    lp2_seen, run, scenes, rank, crank, up_at, picked = 0, 0, [], -1, -1, None, None
    while time.time() - t0 < 60:
        sc = scene(s)
        if not scenes or scenes[-1] != sc:
            scenes.append(sc)
        lp2 = rd(s, "ui.lp2screens", 0)
        run = run + 1 if lp2 == 1 else 0
        lp2_seen = max(lp2_seen, run)
        if rd(s, "ui.report", 0) == 1 and up_at is None:
            up_at = time.time()
        r = rd(s, "ui.rank", -1)
        if r >= 0:
            rank = r
        c = rd(s, "ui.chapterrank", -1)
        if c >= 0:
            crank = c
        if up_at is not None and picked is None and time.time() - up_at > 0.5:
            retry(s.ok, "write", "ui.reportaction", 1)
            picked = time.time()
        if picked and sc.startswith("aArea_") and sc != "aArea_1_%02d" % area:
            break
        time.sleep(0.1)
    s.check(tag + ": the report came up", up_at is not None, scenes=" > ".join(scenes))
    s.check(tag + ": LP2's own result screens never showed", lp2_seen < 2, longest_run_samples=lp2_seen)
    s.check(tag + ": LP2's rank was read", 0 <= rank <= 4, rank=rank)
    if chapter:
        s.check(tag + ": chapter end: LP2's chapter rank was read", 0 <= crank <= 4, chapter_rank=crank)
    else:
        s.check(tag + ": not a chapter end: no chapter rank", crank == -1, chapter_rank=crank)
    s.check(tag + ": NEXT LEVEL reached " + want_scene, scenes and scenes[-1] == want_scene, scenes=" > ".join(scenes))
    s.check(tag + ": never LP2's campaign menu", "aCampaign" not in scenes, scenes=" > ".join(scenes))
    if picked:
        s.number(tag.replace("-", "_") + "_next_s", time.time() - picked, " s")
        s.check(tag + ": moved on in < 12 s", time.time() - picked < 12, took=time.time() - picked)
    s.number(tag.replace("-", "_") + "_rank", rank)
    if settle and picked:
        w = s.settle()
        s.check(tag + ": " + want_scene + " finished loading (LP2 settled)", w.get("ok"), waited=w.get("elapsed_s"),
                error=w.get("error"), lp2=w.get("lp2"))


def run(s):
    save_backup(s)
    chapter_end(s, 1, 2, "aArea_1_02", False)
    chapter_end(s, 6, 7, "aArea_1_07", True)
    log = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))),
                       "game", s.copy, "LPC.log")
    tail = open(log, encoding="utf-8", errors="replace").read()[-60000:]
    s.check("no give-back / stuck lines in LPC.log", "didn't move on" not in tail and "is stuck" not in tail)
    s.check("chapter result answered 'continue'", "chapter result answered: continue" in tail)
