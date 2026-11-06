"""Data post helpers (from Post's work/scratch/post: hold.py, slope.py, reset.py; notes in its progress.md).
Post N record = *(sGameManager + 0x52A0 + 4N) (uOm7100): +0x30 pos, +0x207C mNow, +0x2084 mDest (80 = captured),
+0x20AC owner group (-1 = nobody). dev.keys 128 = Q held for your character (feel/sprint.cpp, Post 2026-11-05)."""
import time


def rec(s, n=0):
    return s.read("@gm+0x%X:u32" % (0x52A0 + 4 * n))


def state(s, p):
    return {"dest": s.read("@0x%X:i32" % (p + 0x2084)), "owner": s.read("@0x%X:i32" % (p + 0x20AC))}


def post_pos(s, p):
    return s.read("@0x%X:vec3" % (p + 0x30))


def tap(s, hz, seconds, until=None, down=0.04):
    """tap Q at hz for up to seconds; until(): stop early when true. Returns seconds tapped."""
    t0 = time.time()
    while time.time() - t0 < seconds:
        a = time.time()
        s.write("dev.keys", 128, undo=False)
        time.sleep(down)
        s.write("dev.keys", 0, undo=False)
        if until and until():
            break
        rest = 1.0 / hz - (time.time() - a)
        if rest > 0:
            time.sleep(rest)
    return time.time() - t0
