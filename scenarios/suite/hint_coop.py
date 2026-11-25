"""Hint 2026-11-24 (Chris: co-op hints = "local card, no pause"). The co-op rules on ONE copy with the co-op mode forced
(door lp1.hintCoop 1; in a real session it is on by itself: online or 2+ human players). A real two-instance System Link
test needs LP2's menus pressed in both windows (notes\\lp1-missions.md "Co-op hint cards": how to run it by hand).
Checked here: a world trigger (the tutorial Akrid -> 1/1) shows page 2 as a local card that doesn't pause, doesn't hold
our LP1 scripting and doesn't take the input; the same close; this player's own "seen once" list (LPCStats.ini
[Lp1HintsSeen]) decides, not the shared flags; a player-owned trigger (your data post) goes straight to your card and
leaves the shared hint flags alone; a player-owned flag that comes in from elsewhere (as a host sync would) shows
nothing here."""
NAME = "co-op: LP1 hint pages are local cards: no pause, no hold, input stays, own seen list, owner-only pages"
NEEDS = None
TAGS = ("lp1", "hint", "coop", "s223")
XFAIL = None

import os
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hint_m01   # posts(), capture(), global_bit(), no_demo()

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))


def seen_file(s):
    return os.path.join(ROOT, "game", s.copy, "LPCStats.ini")


def clear_seen(s):
    """drop this copy's [Lp1HintsSeen] (a fresh player profile); the file is backed up and restored at the end"""
    p = seen_file(s)
    if not os.path.exists(p):
        return
    lines = open(p, encoding="utf-16" if open(p, "rb").read(2) == b"\xff\xfe" else "latin-1").read().splitlines()
    out, skip = [], False
    for l in lines:
        if l.strip().startswith("["):
            skip = l.strip().lower() == "[lp1hintsseen]"
        if not skip:
            out.append(l)
    open(p, "w", encoding="latin-1").write("\n".join(out) + "\n")


def seen(s, page):
    p = seen_file(s)
    if not os.path.exists(p):
        return False
    t = open(p, "rb").read().decode("latin-1").replace("\x00", "")
    i = t.lower().find("[lp1hintsseen]")
    if i < 0:
        return False
    sec = t[i:].split("[", 2)
    body = sec[1] if len(sec) > 1 else ""
    return ("\n%d=1" % page) in "\n" + body.replace("\r", "")


def run(s):
    p = seen_file(s)
    if os.path.exists(p):
        shutil.copyfile(p, p + ".hintbak")
        s.cleanups.append(lambda: os.replace(p + ".hintbak", p))
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    if s.call("mission", "status").get("stage") == "s223":
        s.warp("lp1 104")
    s.warp("lp1 223")
    s.check("no demo", hint_m01.no_demo(s))
    s.sleep(1.0)
    s.write("lp1.hintCoop", 1, undo=False)
    s.cleanups.append(lambda: s.call("write", "lp1.hintCoop", -1))
    s.check("co-op mode on", s.read("lp1.hintCoop") == 1, humans=s.read("lp1.humans"))
    clear_seen(s)
    for n in range(9):
        s.ok("mission", "flag", 1, n, 0)
        s.ok("mission", "flag", 2, n, 0)
    # 1. world trigger: the tutorial Akrid -> 1/1 -> page 2, a local card
    seq = s.event_seq()
    s.ok("mission", "flag", 14, 2, 1)
    s.ok("mission", "fire", "s1")
    s.wait_event("lp1_log", since=seq, timeout=5, text="*tutorial Akrid (group 20) up*")
    s.ok("mission", "kill", 20)
    s.check("1/1 (world trigger)", s.wait_event("lp1_log", since=seq, timeout=8, text="*flag kind 1 no 1 set*").get("ok"))
    s.teleport(16842, -27, -55753, settle=0.5)                 # h7 -> 13/5 during the 3 s
    r = s.wait("lp1.hintState", "==", 2, timeout=6)
    s.check("page 2 up as a co-op card", r.get("ok") and s.read("lp1.hint") == 2 and s.read("lp1.hintCoopCard") == 1)
    s.sleep(0.6)
    s.check("no pause", s.read("ui.paused") == 0)
    s.check("input stays with the game (our UI doesn't capture)", s.read("ui.capturing") == 0)
    seq2 = s.event_seq()
    s.teleport(11900, 69, -53750, settle=0.3)                  # the player can still move: h0 -> 13/12 -> quake -> 13/1
    q = s.wait_event("lp1_log", since=seq2, timeout=6, text="*flag kind 13 no 1 set*")
    s.check("no hold: cScr223's 13/1 comes while the card is up", q.get("ok") and s.read("lp1.hintState") == 2)
    s.log("    shot: " + __import__("hint_s223").shot(s, "ours_coop_page2"))
    t0 = time.time()
    s.ok("write", "lp1.hintClose", 1)
    s.check("closes the same way", s.wait("lp1.hintState", "==", 0, timeout=3).get("ok"), took=round(time.time() - t0, 2))
    s.check("page 2 in this player's seen list", seen(s, 2))
    # 2. seen once by the player's own list: the shared flags cleared, 1/1 again -> nothing
    s.ok("mission", "flag", 2, 1, 0)
    s.ok("mission", "flag", 1, 1, 0)
    s.ok("mission", "flag", 1, 1, 1)
    s.sleep(4.0)
    s.check("own list: seen page 2 doesn't come back", s.read("lp1.hintState") == 0 and s.read("lp1.hintQueued") == 0)
    # 3. a player-owned flag from elsewhere (a host sync of another player's VS ride): nothing here
    s.ok("mission", "flag", 1, 5, 1)
    s.sleep(1.5)
    s.check("someone else's 1/5: no page 6 here", s.read("lp1.hintState") == 0)
    # 4. your own data post: page 1 on your card, the shared flag 1/0 untouched
    hint_m01.no_demo(s)   # h0's quake started cScr223's d22x01 (no hold in co-op): pages wait for it
    s.sleep(1.0)
    ps = [i for i, u, g in hint_m01.posts(s) if u != 2 and g < 0]
    if ps:
        s.ok("mission", "flag", 1, 0, 0)
        s.check("capture a post", hint_m01.capture(s, ps[0]))
        p0 = s.read("@gm+0x%X:u32" % (0x52A0 + 4 * ps[0]))
        s.number("post_first_touch_player", s.read("@0x%X:i32" % (p0 + 0x20B4)))
        s.number("local_player_index", s.read("@0x%X:u8" % (s.read("@0x01852078:u32") + 10)))
        r = s.wait("lp1.hintState", "==", 2, timeout=5)
        s.check("your capture: page 1 on your card", r.get("ok") and s.read("lp1.hint") == 1 and s.read("lp1.hintCoopCard") == 1)
        s.check("shared 1/0 left alone (player-owned)", hint_m01.global_bit(s, 1, 0) == 0)
        s.ok("write", "lp1.hintClose", 1)
        s.wait("lp1.hintState", "==", 0, timeout=3)
    # 5. back to solo: the modal card again
    s.write("lp1.hintCoop", 0, undo=False)
    s.ok("write", "lp1.hint", 3)
    r = s.wait("lp1.hintState", "==", 2, timeout=5)
    s.sleep(0.6)
    s.check("solo again: the page pauses and takes the input", r.get("ok") and s.read("ui.paused") == 1 and s.read("ui.capturing") == 1)
    s.ok("write", "lp1.hintClose", 1)
    s.wait("lp1.hintState", "==", 0, timeout=3)
