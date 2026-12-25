r"""Mods1 2026-12-24: a Vital Suit's turning sound ([Feel] VsTurnSound, dll\src\feel\vsturnse.cpp), with the mouse and with
a pad's stick, in an LP2 suit (1-3, uVs21, LP2's bank) and an LP1 suit (s104, uVs05: LP1's own loop, unitsfx).
LP2 starts it at look stick 12000 (control +0xB9); the mouse is 700 a count and frame, so on its own it starts at 18 counts
in one frame, however fast that is at your frame rate. With the setting on it follows the turning speed.
Test inputs: dev.mouseHw (counts a frame, where DirectInput leaves them), dev.rstick (the pad's right stick)."""
NAME = "Vital Suits: the turning sound with the mouse as with a pad, one start and one end"
NEEDS = "lp2 1 3"
TAGS = ("vs", "sound", "input", "mods1", "vsturn")
XFAIL = None

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mods1 as M  # noqa: E402

TURN = 30.0         # deg/s asked of the mouse: plainly turning, under 18 counts a frame at any usual frame rate


def turn(s, ctrl, on, field, value, seconds=2.0, pulse=0):
    """(share of the time the sound runs, its starts, its ends, SE voices of suit banks that began)"""
    s.write("feel.vsTurnSound", on, undo=False)
    time.sleep(0.8)
    n0, e0, seq = s.read("feel.vsTurnStarts"), s.read("feel.vsTurnEnds"), s.event_seq()
    t0, n, k = time.time(), 0, 0
    s.write(field, value, undo=False)
    while time.time() - t0 < seconds:
        if pulse:
            s.write(field, value if int((time.time() - t0) / pulse) % 2 == 0 else 0, undo=False)
        k += M.raw(s, ctrl + 0xB9, "u32") & 0xFF
        n += 1
        time.sleep(0.01)
    s.write(field, 0, undo=False)
    time.sleep(0.6)
    ev = {"%s %s" % (e["kind"], e["path"].split("\\")[-1]) for e in s.events(seq) or [] if str(e.get("kind", "")).startswith("cue_se") and "vs" in e.get("path", "").lower()}
    return round(k / n, 2), s.read("feel.vsTurnStarts") - n0, s.read("feel.vsTurnEnds") - e0, sorted(ev)


def suit(s, name, cls):
    M.ride(s, cls)
    ctrl = M.raw(s, M.raw(s, 0x01852078, "u32") + 0x480, "u32")
    fps = s.call("status").get("game_updates_per_s") or 60
    counts = max(1, min(17, round(TURN / 0.05 / fps)))   # VSSensitivity's default: 0.05 degrees a count
    s.number("%s_mouse_counts_a_frame" % cls, counts)
    got = {"mouse, off": turn(s, ctrl, 0, "dev.mouseHw", counts), "mouse, on": turn(s, ctrl, 1, "dev.mouseHw", counts),
           "mouse 5 times a second, on": turn(s, ctrl, 1, "dev.mouseHw", 2 * counts, 3, 0.1),
           "nothing, on": turn(s, ctrl, 1, "dev.mouseHw", 0), "pad, off": turn(s, ctrl, 0, "dev.rstick", 20000),
           "pad, on": turn(s, ctrl, 1, "dev.rstick", 20000), "pad tilted a little, on": turn(s, ctrl, 1, "dev.rstick", 9000)}
    s.check("%s: silent with the mouse when off, one start and one end when on, also when the mouse stops for moments" % name,
            got["mouse, off"][:3] == (0, 0, 0) and all(got[k][0] > 0.8 and got[k][1:3] == (1, 1) for k in ("mouse, on", "mouse 5 times a second, on")),
            share_starts_ends_banks=got)
    s.check("%s: a pad sounds the same with the setting on and off, nothing at rest" % name,
            all(got[k][0] > 0.8 and got[k][1:3] == (1, 1) for k in ("pad, off", "pad, on")) and
            got["nothing, on"][:3] == (0, 0, 0) and got["pad tilted a little, on"][:3] == (0, 0, 0))
    return got


def run(s):
    was = s.read("feel.vsTurnSound")
    s.cleanups.append(lambda: s.write("feel.vsTurnSound", was, undo=False))
    s.cleanups.append(lambda: [s.write(f, 0, undo=False) for f in ("dev.mouseHw", "dev.rstick")])
    M.setup(s, god=True)
    suit(s, "LP2 1-3, uVs21", "uVs21")
    s.warp("lp1 104")
    M.setup(s, god=True)
    n = lambda: [s.read("feel." + k) for k in ("vsTurnStarts", "vsTurnLp1", "vsTurnLp1End")]
    n0 = n()
    suit(s, "LP1 s104, uVs05", "uVs05")
    d = [b - a for a, b in zip(n0, n())]
    s.check("on the LP1 stage every start plays LP1's own loop, every end stops it", d[0] == d[1] == d[2] >= 4, starts_loops_stops=d)
