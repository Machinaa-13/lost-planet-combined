"""Roll 2026-11-28 helpers (Chris's two feel bugs, notes\\mouse-camera-feel.md "Swap during a roll, roll out of crouch"):
1. a gun / T-ENG swap pressed during a roll (or a double roll) waits and starts right after it ([Feel] SwapAfterRoll);
   the old path played the upper-body swap over the roll (the contortion, counted by feel.swapRollFrames);
2. crouched (our crouch toggle on C), the crouch key rolls only after moving [Controls] CrouchRollDelay (0.18 s) first;
   a quick W + C stands you up.
All input through the door (dev.keys W, rc.press roll / swaps, dev.crouch), on a straight line from a home spot."""
import time

ROLL, GUN, TENG = 4, 1, 2


def u32(s, target):
    v = s.read(target, 0)
    return int(v or 0) if not isinstance(v, str) else 0


def act(s):
    a = u32(s, "@player+0xB78:u32")
    return a & 0xFF, (a >> 8) & 0xFF


def rolling(s):
    m, st = act(s)
    return m == 0 and st in (0x0D, 0x51)


def l4(s):
    return u32(s, "@player+0x6A4:u32") & 0xFFFF


def slot(s, i):
    return u32(s, "@player+0x%X:u32" % (0x1688 + 4 * i))


def crouched(s):
    return (u32(s, "@player+0xCC0:u32") & 0x200) != 0


COUNTERS = ("swapsBuffered", "swapsAfterRoll", "swapsDropped", "swapRollFrames", "rollsChained", "crouchStands",
            "crouchRolls")


def counters(s):
    return {k: s.read("feel." + k, 0) for k in COUNTERS}


def delta(a, b):
    return {k: b[k] - a[k] for k in a}


def press(s, what):
    s.write("rc.press", what, undo=False)


def keys(s, k):
    s.write("dev.keys", k, undo=False)


def go_home(s, home, settle=0.8):
    keys(s, 0)
    s.sleep(0.3)
    s.teleport(*home, settle=settle)


def wait_until(fn, timeout, every=0.02):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if fn():
            return time.time() - t0
        time.sleep(every)
    return None


def setup(s):
    """party off, a second gun (rifle in hand, the start gun stowed in slot 7); returns the home spot"""
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: keys(s, 0))
    s.ok("claim", "feel")
    s.cleanups.append(lambda: s.call("release", "feel"))
    if not slot(s, 7):
        s.ok("give", "rifle")
        s.sleep(1.0)
    s.check("a second gun stowed (slot 7) for the swap", slot(s, 7) != 0, slot7=hex(slot(s, 7)))
    return s.pos()


def leg_roll_swap(s, home, what=GUN, double=False, tag=""):
    """run, roll, press the swap 0.35 s into the roll (double: roll again at 0.75 s, swap at 0.95 s)"""
    go_home(s, home)
    c0 = counters(s)
    hand0, eq0 = slot(s, 0), slot(s, 1)
    keys(s, 1)
    s.sleep(0.5)
    press(s, ROLL)
    t_in = wait_until(lambda: rolling(s), 0.6)
    s.check("%sroll started" % tag, t_in is not None)
    if t_in is None:
        return
    t0 = time.time()
    if double:
        s.sleep(max(0.0, 0.75 - (time.time() - t0)))
        press(s, ROLL)
        s.sleep(max(0.0, 0.95 - (time.time() - t0)))
    else:
        s.sleep(0.35)
    press(s, what)
    s.sleep(0.1)
    held = counters(s)["swapsBuffered"] - c0["swapsBuffered"]
    in_roll = rolling(s)
    swapped_in_roll = (slot(s, 0) != hand0) if what == GUN else (slot(s, 1) != eq0)
    t_end = wait_until(lambda: not rolling(s), 3.5)
    t_end = None if t_end is None else time.time() - t0
    t_start = wait_until(lambda: counters(s)["swapsAfterRoll"] > c0["swapsAfterRoll"], 1.0)
    upper = wait_until(lambda: l4(s) in (0x99C, 0x1F8, 0x1F9), 0.4) is not None
    mode = act(s)[0]
    s.sleep(1.0)
    c1 = counters(s)
    d = delta(c0, c1)
    swapped = (slot(s, 0) != hand0) if what == GUN else (slot(s, 1) != eq0)
    keys(s, 0)
    name = "gun" if what == GUN else "T-ENG"
    s.check("%s%s swap pressed during the roll is held (not started in the roll)" % (tag, name),
            held >= 1 and in_roll and not swapped_in_roll, held=held, still_rolling=in_roll, swapped_in_roll=swapped_in_roll)
    if double:
        s.check("%sdouble roll chained" % tag, d["rollsChained"] >= 1, chained=d["rollsChained"])
    s.check("%sheld %s swap starts right after the roll" % (tag, name), t_start is not None and t_start < 0.5,
            roll_end_s=t_end, start_after_end_s=t_start)
    s.check("%s%s swap done (equipment changed)" % (tag, name), swapped)
    s.check("%sstill running: upper-body swap, no full-body stop" % tag, upper and mode == 0, upper=upper, mode=mode)
    s.check("%sno swap motion over the roll" % tag, d["swapRollFrames"] == 0, frames=d["swapRollFrames"])
    s.check("%snothing dropped" % tag, d["swapsDropped"] == 0, dropped=d["swapsDropped"])


def leg_roll_during_swap(s, home, tag=""):
    """swap on the run, roll 0.06 s later (before the put-away point): the swap starts over after the roll"""
    go_home(s, home)
    c0 = counters(s)
    hand0 = slot(s, 0)
    keys(s, 1)
    s.sleep(0.5)
    press(s, GUN)
    s.sleep(0.06)
    press(s, ROLL)
    t_in = wait_until(lambda: rolling(s), 0.6)
    mid = slot(s, 0) != hand0 if t_in is not None else None
    wait_until(lambda: not rolling(s), 3.0)
    t_start = wait_until(lambda: counters(s)["swapsAfterRoll"] > c0["swapsAfterRoll"], 1.0)
    s.sleep(1.0)
    keys(s, 0)
    d = delta(c0, counters(s))
    s.check("%sroll during a fresh swap: the roll runs" % tag, t_in is not None)
    s.check("%sthe swap starts over after the roll" % tag, t_start is not None and d["swapsBuffered"] >= 1,
            start_after_end_s=t_start, buffered=d["swapsBuffered"], swapped_at_roll_start=mid)
    s.check("%sswap done" % tag, slot(s, 0) != hand0)
    s.check("%sno swap motion over the roll" % tag, d["swapRollFrames"] == 0, frames=d["swapRollFrames"])


def leg_old_path(s, home, tag=""):
    """[Feel] SwapAfterRoll=0: the old path, the swap motion over the roll (the detector must see it)"""
    s.write("feel.swapAfterRoll", 0)
    go_home(s, home)
    c0 = counters(s)
    keys(s, 1)
    s.sleep(0.5)
    press(s, ROLL)
    wait_until(lambda: rolling(s), 0.6)
    s.sleep(0.35)
    press(s, GUN)
    wait_until(lambda: not rolling(s), 3.0)
    s.sleep(0.8)
    keys(s, 0)
    d = delta(c0, counters(s))
    s.write("feel.swapAfterRoll", 1)
    s.check("%sSwapAfterRoll=0 (old): swap motion over the roll is seen" % tag, d["swapRollFrames"] > 0,
            frames=d["swapRollFrames"])


def crouch_on(s, home):
    go_home(s, home)
    if not crouched(s):
        s.write("dev.crouch", 1, undo=False)
    return wait_until(lambda: crouched(s), 1.0) is not None


def watch_roll(s, seconds):
    return wait_until(lambda: rolling(s), seconds) is not None


def leg_crouch(s, home, tag=""):
    # standing still: the key crouches
    ok = crouch_on(s, home)
    s.check("%scrouch key standing still: crouched" % tag, ok)
    # crouched, W and C right away: stand up, no roll
    c0 = counters(s)
    keys(s, 1)
    s.write("dev.crouch", 1, undo=False)
    rolled = watch_roll(s, 1.0)
    held = s.read("feel.crouchMoveHeld", -1)
    stood = not crouched(s)
    d = delta(c0, counters(s))
    s.number(tag + "quick_w_c_held_s", held, " s")
    s.check("%scrouched + W and C at once: stands up, no roll" % tag, not rolled and stood and d["crouchStands"] == 1,
            rolled=rolled, stood=stood, moved_s=held, stands=d["crouchStands"])
    # crouched, moving a moment first: rolls
    keys(s, 0)
    ok = crouch_on(s, home)
    c0 = counters(s)
    keys(s, 1)
    s.sleep(0.4)
    s.write("dev.crouch", 1, undo=False)
    rolled = watch_roll(s, 0.6)
    held = s.read("feel.crouchMoveHeld", -1)
    d = delta(c0, counters(s))
    s.sleep(1.4)
    keys(s, 0)
    s.number(tag + "moving_first_held_s", held, " s")
    s.check("%scrouched + moving 0.4 s, then C: rolls" % tag, ok and rolled and d["crouchRolls"] == 1, crouched_first=ok,
            rolled=rolled, moved_s=held, rolls=d["crouchRolls"])
    # standing and running: C rolls at once (unchanged)
    go_home(s, home)
    if crouched(s):
        s.write("dev.crouch", 1, undo=False)
        s.sleep(0.5)
    keys(s, 1)
    s.sleep(0.4)
    s.write("dev.crouch", 1, undo=False)
    rolled = watch_roll(s, 0.6)
    s.sleep(1.4)
    keys(s, 0)
    s.check("%sstanding + running, C: rolls at once (unchanged)" % tag, rolled)
    # CrouchRollDelay=0: the old behaviour (crouched + W and C at once rolls)
    s.write("feel.crouchRollDelay", 0)
    ok = crouch_on(s, home)
    keys(s, 1)
    s.write("dev.crouch", 1, undo=False)
    rolled = watch_roll(s, 0.8)
    s.sleep(1.4)
    keys(s, 0)
    s.write("feel.crouchRollDelay", 0.18)
    s.check("%sCrouchRollDelay=0 (old): crouched + W and C at once rolls" % tag, ok and rolled, rolled=rolled)
    go_home(s, home)
    if crouched(s):
        s.write("dev.crouch", 1, undo=False)
