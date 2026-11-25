"""Hint 2026-11-24 (parity m01-HU01): LP1's hint screens from their real triggers in Missions 0 / 1.
LP1 (uOm7100::captureUpdate 0x00878011): the local player captures a data post in single player -> global 1/0 -> page 1
"Data Post Functionality" at once, except in mission 0 for a post with userData[3] 2 (s223's post at 10960 72 -55150;
both read in game\\LP1g and ours). Mission 1: s104's first capture shows page 1 when it wasn't seen (2/0); s111's VS is
a uVs04 (GTF-11): boarding it sets 1/2 -> page 3 (the door can't board, so the flag the ride code sets)."""
NAME = "m01: data post capture -> page 1 (s223 userData[3] 2 post: none; s104), seen once; s111 GTF-11 page 3"
NEEDS = None
TAGS = ("lp1", "hint", "s223", "s104", "s111")
XFAIL = None

import math
import os
import time


def shot(s, name):
    try:
        import sys
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "work", "scratch", "hint"))
        import uishot
        return uishot.shot(s.copy, name)[1]
    except Exception as e:  # noqa: BLE001
        return "no shot: %s" % e


def posts(s):
    """[(index, userData[3], group)] of LP2's registered data posts (sGameManager +0x52A0)"""
    out = []
    n = s.read("@gm+0x52E0:i32")
    for i in range(min(n, 16)):
        p = s.read("@gm+0x%X:u32" % (0x52A0 + 4 * i))
        out.append((i, s.read("@0x%X:u32" % (p + 0xB94)), s.read("@0x%X:i32" % (p + 0x20AC))))
    return out


def capture(s, i):
    s.write("ui.posttest", i, undo=False)
    t0 = time.time()
    while time.time() - t0 < 20:
        if [g for j, _, g in posts(s) if j == i][0] >= 0:
            return True
        time.sleep(0.3)
    return False


def global_bit(s, kind, no):
    w = s.call("mission", "flags").get("global", ["0x0"] * 8)[kind]
    return (int(w, 16) >> (31 - no)) & 1


def no_demo(s, timeout=40):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = s.call("mission", "demo", "status").get("state")
        if st in (None, "idle", "off"):
            return True
        if st == "playing":
            s.call("mission", "demo", "skip")
        time.sleep(0.5)
    return False


def page_up_close(s, page, name):
    r = s.wait("lp1.hintState", "==", 2, timeout=6)
    s.check("page %d up" % page, r.get("ok") and s.read("lp1.hint") == page, page=s.read("lp1.hint"))
    s.sleep(0.6)
    s.check("page %d: LP2's pause on" % page, s.read("ui.paused") == 1)
    s.log("    shot: " + shot(s, name))
    s.ok("write", "lp1.hintClose", 1)
    s.check("page %d closed" % page, s.wait("lp1.hintState", "==", 0, timeout=3).get("ok"))


def board(s, cls):
    """spawn <cls> 1.6 m ahead and get in (dev.keys 128 = Q held, as fp_steady.py / lp1_camera_style.py do)"""
    r = s.ok("spawn", cls)
    x, _, z = [float(v) for v in r["new"].split(" at ")[1].split()[:3]]
    p = s.pos()
    dx, dz = x - p[0], z - p[2]
    d = math.hypot(dx, dz) or 1.0
    s.teleport(x - dx / d * 160, p[1], z - dz / d * 160, settle=1.0)
    s.write("dev.keys", 128, undo=False)
    s.sleep(1.2)
    s.write("dev.keys", 0, undo=False)


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # --- s223: the userData[3] 2 post shows nothing, another post shows page 1
    if s.call("mission", "status").get("stage") == "s223":   # s223 -> s223 is a checkpoint retry: a fresh run first
        s.warp("lp1 104")
    s.warp("lp1 223")
    s.check("no demo", no_demo(s))
    s.sleep(1.0)
    for n in range(9):
        s.ok("mission", "flag", 1, n, 0)
        s.ok("mission", "flag", 2, n, 0)
    ps = posts(s)
    s.log("    s223 posts (index, userData[3], group): %s" % ps)
    two = [i for i, u, g in ps if u == 2 and g < 0]
    zero = [i for i, u, g in ps if u != 2 and g < 0]
    if two:
        seq = s.event_seq()
        s.check("s223: capture the userData[3] 2 post", capture(s, two[0]))
        s.sleep(1.0)
        s.check("s223 userData[3] 2 post: no 1/0 (LP1 0x00877DA0)", global_bit(s, 1, 0) == 0 and s.read("lp1.hintState") == 0)
        e = s.wait_event("lp1_log", since=seq, timeout=2, text="*in mission 0: no LP1 hint*")
        s.check("logged why", e.get("ok"))
    if zero:
        s.check("s223: capture a userData[3] 0 post", capture(s, zero[0]))
        s.check("1/0 set by the capture", global_bit(s, 1, 0) == 1)
        page_up_close(s, 1, "ours_s223_post_page1")
        s.check("2/0 set (seen)", global_bit(s, 2, 0) == 1)
    # --- s104: a new mission; 2/0 is kept (global), so its first capture shows nothing; with 2/0 clear it shows page 1
    s.warp("lp1 104")
    s.sleep(1.5)
    s.check("mission start: global 2/0 kept", global_bit(s, 2, 0) == 1)
    ps = posts(s)
    s.log("    s104 posts: %s" % ps)
    free = [i for i, u, g in ps if g < 0]
    if len(free) >= 2:
        s.check("s104: capture post %d (page 1 seen already)" % free[0], capture(s, free[0]))
        s.sleep(1.5)
        s.check("seen once: no page", s.read("lp1.hintState") == 0 and s.read("lp1.hint") == -1)
        s.ok("mission", "flag", 2, 0, 0)
        s.ok("mission", "flag", 1, 0, 0)
        s.check("s104: capture post %d (page 1 not seen)" % free[1], capture(s, free[1]))
        page_up_close(s, 1, "ours_s104_post_page1")
    # --- s104: boarding a uVs05 shows nothing (LP1's ride switch has no case 5)
    seq = s.event_seq()
    board(s, "uVs05")
    e = s.wait_event("lp1_log", since=seq, timeout=6, text="*got into uVs05: LP1 has no hint page*")
    s.check("s104 uVs05 ride: no hint page", e.get("ok") and s.read("lp1.hintState") == 0)
    # --- s111: GTF-11 (uVs04): getting in sets 1/2 -> page 3
    s.warp("lp1 111")
    s.sleep(1.5)
    s.ok("mission", "flag", 1, 2, 0)
    s.ok("mission", "flag", 2, 2, 0)
    seq = s.event_seq()
    board(s, "uVs04")
    e = s.wait_event("lp1_log", since=seq, timeout=6, text="*VS ride 0x006ACFD0 (you got into uVs04: hint 1/2)*")
    s.check("s111: riding the uVs04 sets 1/2 (LP1 0x006ACFD0)", e.get("ok"))
    page_up_close(s, 3, "ours_s111_page3")
    s.check("2/2 set (seen)", global_bit(s, 2, 2) == 1)
    s.warp("lp1 111")   # out of the VS
