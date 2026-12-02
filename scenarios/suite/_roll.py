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


def wait_until(fn, timeout, every=0.04):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if fn():
            return time.time() - t0
        time.sleep(every)
    return None


def turn(s, deg, rate=180.0):
    """turn the camera (and so the run line) by about deg degrees with the door's fake mouse"""
    s.write("dev.turn", rate if deg > 0 else -rate, undo=False)
    s.sleep(abs(deg) / rate)
    s.write("dev.turn", 0, undo=False)
    s.sleep(0.2)


def find_line(s, home, need_m=9.0, secs=3.0):
    """a straight, flat run from home along the camera: every leg runs it (run up, roll 5.2 m, run on). Train
    20261128-151222: on LP2 1-1 the smoke copy spawned elsewhere (x -237 instead of 862) facing a wall ~4 m away, so the
    runs stopped dead there (no speed -> LP2's standing swap, rolls into the wall). Turns 45 deg until a line is clear."""
    best = (0.0, 0)
    for k in range(8):
        go_home(s, home)
        p0 = s.pos()
        keys(s, 1)
        step, last, t0 = 0.0, p0, time.time()
        while time.time() - t0 < secs:  # also no step / ledge on the way (a run into one climbs: no roll, no swap)
            time.sleep(0.25)
            p = s.pos()
            step = max(step, abs(p[1] - last[1]) / 100.0)
            last = p
        keys(s, 0)
        d = ((p[0] - p0[0]) ** 2 + (p[2] - p0[2]) ** 2) ** 0.5 / 100.0
        dy = max(abs(p[1] - p0[1]) / 100.0, step * 5.0)  # a 0.4 m step in 0.25 s counts as 2 m
        if d > best[0] and dy < 2.0:
            best = (d, k)
        if d >= need_m and dy < 2.0:
            break
        s.log("    (run line %d: %.1f m in %.1f s, %.1f m height change: turning 45 deg)" % (k, d, secs, dy))
        go_home(s, home, settle=0.3)
        turn(s, 45)
    s.number("run_line_m", best[0], " m")
    s.check("a clear run line from the home spot (>= %.0f m in %.1f s)" % (need_m, secs), d >= need_m and dy < 2.0,
            metres=d, height=dy, turns=k)
    go_home(s, home)


def setup(s):
    """party off, a second gun (rifle in hand, the start gun stowed in slot 7); returns the home spot"""
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # no enemy may hit you mid-roll: LP2b 2026-11-28 16:45, a hit reaction (3, 0x1E) cut a roll at 0.46 s in LP2 1-1
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: keys(s, 0))
    s.ok("claim", "feel")
    s.cleanups.append(lambda: s.call("release", "feel"))
    if not slot(s, 7):
        s.ok("give", "rifle")
        s.sleep(1.0)
    s.check("a second gun stowed (slot 7) for the swap", slot(s, 7) != 0, slot7=hex(slot(s, 7)))
    # Fix2 2026-11-30: the T-ENG legs swap the equipment slot 1 (grenade) with LP2's T-ENG Supplier (slot 5). Test copies
    # take Chris's [Rules] TEngSupplier=Off (ini_sync, Pipeline 2026-11-29): no supplier, so LP2's equipment switch has
    # nothing to switch to (cThink::startWeaponSwap refuses an empty slot; teng_supplier.cpp) and the leg "fails" although
    # the game is right. Turn the host rule On for this run (undone at the end; given into slot 5 mid-game).
    s.ini("Rules.TEngSupplier", "On")
    t0 = time.time()
    while time.time() - t0 < 6.0 and s.read("teng.supplierSlot", -9) < 0:
        s.sleep(0.25)
    s.check("a T-ENG Supplier carried for the T-ENG swap ([Rules] TEngSupplier On)",
            s.read("teng.supplierSlot", -9) >= 0, slot=s.read("teng.supplierSlot", -9))
    return s.pos()


def leg_roll_swap(s, home, what=GUN, double=False, tag=""):
    """run, roll, press the swap 0.35 s into the roll (double: roll again at 0.75 s, swap at 0.95 s)"""
    go_home(s, home)
    c0 = counters(s)
    hand0, eq0 = slot(s, 0), slot(s, 1)
    run_up(s)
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


def run_up(s, min_speed=2.5, timeout=1.5):
    """hold W until you really run (m/s over 0.1 s); train 20261128-151222: 0.5 s from a standstill after the teleport
    was sometimes too slow on LP2 1-1, so the swap was LP2's full-body standing one (you stop, no roll possible)"""
    keys(s, 1)
    t0 = time.time()
    p0, t_prev = s.pos(), time.time()
    v = 0.0
    while time.time() - t0 < timeout:
        time.sleep(0.1)
        p, t = s.pos(), time.time()
        v = ((p[0] - p0[0]) ** 2 + (p[2] - p0[2]) ** 2) ** 0.5 / 100.0 / max(t - t_prev, 1e-3)
        p0, t_prev = p, t
        if v >= min_speed and t - t0 >= 0.4:
            break
    return v


def leg_roll_during_swap(s, home, tag=""):
    """swap on the run, roll 0.06 s later (before the put-away point): the swap starts over after the roll"""
    for attempt in range(3):
        go_home(s, home)
        c0 = counters(s)
        hand0 = slot(s, 0)
        v = run_up(s)
        press(s, GUN)
        upper = wait_until(lambda: l4(s) == 0x99C or act(s)[0] == 2, 0.3) is not None and act(s)[0] == 0
        if upper:
            break
        s.log("    (attempt %d: the swap was LP2's full-body one at %.1f m/s: again)" % (attempt + 1, v))
        s.sleep(1.5)
    s.number(tag + "run_speed_at_swap", v, " m/s")
    s.check("%sswap on the run is on the upper body (precondition)" % tag, upper, speed=v)
    press(s, ROLL)
    t_in = wait_until(lambda: rolling(s), 0.6)
    mid = slot(s, 0) != hand0 if t_in is not None else None
    wait_until(lambda: not rolling(s), 3.0)
    t_start = wait_until(lambda: counters(s)["swapsAfterRoll"] > c0["swapsAfterRoll"], 1.0)
    s.sleep(1.0)
    keys(s, 0)
    d = delta(c0, counters(s))
    s.check("%sroll during a fresh swap: the roll runs" % tag, t_in is not None)
    if mid:  # the door's press came after the put-away point: the gun was in hand already, only the draw is cut
        s.check("%sroll after the put-away point: gun already in hand, nothing held" % tag, d["swapsBuffered"] == 0,
                buffered=d["swapsBuffered"])
    else:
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
