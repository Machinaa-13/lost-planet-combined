"""WarpSafe 2026-11-30: a warp sent while LP2 is still changing area waits for the change to finish.

Found by EndFlow (train smoke on LP2f, 16:37:21): report_lp2_next ended while LP2 was still loading aArea_1_07 (its
1-06 chapter end -> NEXT LEVEL); the next scenario's `warp lp1 111` came 1.4 s later. requestArea(1, 8) set
sGameManager mEpisodeNo / mAreaNo to 1 / 8 at once; the still-loading 1-07 then built its cockpit HUD with those numbers
(uIdCockpitGFx radar set-up 0x00ED8510: area 0x0108 -> "rader_map_6_01", which exists only inside aArea_1_08.arc /
aArea_1_14.arc), asked for flash\\cockpit\\radermap\\rader_map_6_01 from file and LP2 died on its fatal "Failed open
file" box. warp.cpp now holds any request while a scene switch is pending or a scene on sPlanetArea's stack is still
loading (warp status "held", `lp2busy`), and runs it once LP2 has been settled for 0.5 s (notes\\warp.md "Warp waits
for LP2's area changes").

Rounds (WARPSAFE_REPEATS, default 2; the 10/10 proof ran 10):
  A  warp lp2 1 6, then `warp lp2 1 7` and, while 1-07 still loads, `warp lp1 111`
  B  (WARPSAFE_B rounds, default 1) the EndFlow order: 1-06 chapter end through LP2's goal vote + Action Report NEXT LEVEL
     (report_lp2_next.chapter_end without its settle), `warp lp1 111` as soon as the scene reads aArea_1_07.
Each round: the copy is alive, the warp ends in s111 (aArea_1_08, mission stage s111), the player is readable.
WARPSAFE_DELAY = seconds between the 1-07 request taking effect and the LP1 warp (default 0.3)."""
import importlib.util
import os
import time

import door  # work\door (lib.py puts it on sys.path)

NAME = "warp during an LP2 area change: held until LP2 is done, then loads (no rader_map_6_01 fatal)"
NEEDS = None
TAGS = ("warp", "report", "lp2")
XFAIL = None

_spec = importlib.util.spec_from_file_location("_report_lp2_next",
                                               os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                            "report_lp2_next.py"))
R = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(R)


GAME = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))), "game")


def fatal_note(s):
    p = os.path.join(GAME, s.copy, "crash", "last-fatal.txt")
    try:
        if time.time() - os.path.getmtime(p) < 120:
            return open(p, encoding="utf-8", errors="replace").read().strip()[:300]
    except OSError:
        pass
    return ""


def log_size(s):
    try:
        return os.path.getsize(os.path.join(GAME, s.copy, "LPC.log"))
    except OSError:
        return 0


def log_since(s, pos):
    try:
        with open(os.path.join(GAME, s.copy, "LPC.log"), "rb") as f:
            f.seek(pos)
            return f.read(64 << 20).decode("utf-8", "replace")
    except OSError:
        return ""


def warp_lp1_111_now(s, tag, t_busy):
    """send `warp lp1 111` at once (no settle of our own) and follow it; checks alive + in s111"""
    try:
        s.call("mission", "demo", "nointro")
        st = s.call("warp", "status")
        s.ok("warp", "lp1", "111")
        sent = time.time()
        w = door.wait_load(timeout=90, instance=s.copy, agent=s.agent)
    except Exception as e:  # noqa: BLE001  (the door gone = the copy died)
        s.check(tag + ": the copy survived the warp", False, error=str(e), fatal=fatal_note(s))
        return False
    alive = True
    s.check(tag + ": the copy survived the warp", alive)
    s.check(tag + ": the warp loaded", w.get("ok"), result=w.get("error") or w.get("warp"), scene=w.get("scene"))
    stage = s.lp1_where()[0]
    s.check(tag + ": in s111 afterwards", stage == "s111" and w.get("scene") == "aArea_1_08", stage=stage,
            scene=w.get("scene"))
    s.number(tag.replace("-", "_") + "_load_s", time.time() - sent, " s")
    s.log("    %s: LP2 was %s when the warp was sent (%.2f s after the change began; warp status then: %s / %s)"
          % (tag, "busy" if st.get("lp2busy") else "settled or unknown (old build)", t_busy, st.get("state"),
             st.get("lp2") or st.get("text")))
    return True


def round_a(s, i):
    tag = "A%d" % i
    s.warp("lp2 1 6")
    s.ok("warp", "lp2", "1", "7")
    t0 = time.time()
    # the 1-07 request is taken on the next frame (warp status 'loading'); 1-06 then exits and 1-07 loads (~1-2 s)
    while time.time() - t0 < 5:
        if s.call("warp", "status").get("state") == "loading":
            break
        time.sleep(0.02)
    time.sleep(float(os.environ.get("WARPSAFE_DELAY", "0.3")))
    return warp_lp1_111_now(s, tag, time.time() - t0)


def round_b(s, i):
    R.save_backup(s)   # LP2 saves at the next chapter's start: the shared save is put back afterwards
    R.chapter_end(s, 6, 7, "aArea_1_07", True, settle=False)
    return warp_lp1_111_now(s, "B%d" % i, 0.0)


def run(s):
    n = int(os.environ.get("WARPSAFE_REPEATS", "2"))
    log0 = log_size(s)
    alive = True
    for i in range(1, n + 1):
        if not round_a(s, i):
            alive = False
            break
    for _ in range(int(os.environ.get("WARPSAFE_B", "1"))):
        if not alive:
            break
        alive = round_b(s, _ + 1)
    if alive:
        held = log_since(s, log0).count("warp: held")
        s.number("held_warps", held)
        s.check("LPC.log: the mid-change warps were held (warp: held ...)", held >= 1, held=held)
