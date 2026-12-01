"""Fix2 2026-11-30: the perfect-reload damage bonus (feel\\reloadcancel.cpp hkDamage over the damage core
uCharacterBase::vfunc_151 0x009D4210) on an LP2 chapter (1-3: its pirate class uHmA0 is loaded there, 1-1 has none). The core returns a float in ST0 (uAkC0::vfunc_151: FLDZ;
RET 0x10; uCharacterBase::vfunc_71 0x009D70A0 uses it); the detour was void and now returns the original's value.
Checks: a perfect active reload (door rc.press 7, then rc.press 8 inside the perfect zone) -> your hits on a pirate
log "feel: perfect-reload bonus: a + b damage" with b = 15 % of a, the pirate loses life, and plain hits (no bonus)
still take life. LP2 1-3, a spawned uHmA0 6 m ahead (god / notarget on, party off)."""
import os
import re
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NAME = "perfect-reload bonus: +15 % damage through the damage-core hook, plain hits unchanged (LP2 1-3)"
NEEDS = "lp2 1 3"
TAGS = ("reload", "damage", "feel")
XFAIL = None


def _size(path):
    try:
        return os.path.getsize(path)
    except OSError:
        return 0


def _tail(path, n0):
    try:
        with open(path, "rb") as f:
            f.seek(n0)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def life(s, ref):
    for u in s.units("--kind", "H", "--limit", "0"):
        if u["ref"] == ref:
            return u.get("life") or 0.0, u["pos"]
    return None, None


def fire_at(s, ref, seconds):
    l0, p = life(s, ref)
    if p is None:
        return None, None
    _aim.aim(s, (p[0], p[1] + 140, p[2]), tol=1.0, timeout=4.0)
    _aim.shoot(s, seconds)
    s.sleep(0.4)
    l1, _ = life(s, ref)
    return l0, l1


def perfect_reload(s, ref):
    """spend a few rounds, reload, press again inside the perfect zone (0.475..0.525); True on PERFECT"""
    for attempt in range(5):
        fire_at(s, ref, 0.3)
        s.write("rc.press", 7, undo=False)
        t0 = time.time()
        while time.time() - t0 < 1.5 and not s.read("rc.state", 0):
            time.sleep(0.02)
        if not s.read("rc.state", 0):
            s.log("    (attempt %d: no reload started)" % (attempt + 1))
            continue
        pressed = False
        t0 = time.time()
        while time.time() - t0 < 4.0 and s.read("rc.state", 0):
            p = s.read("rc.progress", -1.0)
            if p >= 0.485:
                s.write("rc.press", 8, undo=False)
                pressed = True
                break
            time.sleep(0.01)
        s.sleep(0.3)
        res = s.read("rc.arResult", 0)
        s.log("    (attempt %d: pressed %s, result %d)" % (attempt + 1, pressed, res))
        if res == 1:
            return True
        while s.read("rc.state", 0):
            time.sleep(0.1)
    return False


def run(s):
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.write("feel.diagnostics", 1)
    s.check("[Rules] ActiveReload on (the damage hook is installed with it)", s.read("feel.activeReload", 0) == 1)
    log = os.path.join(r"D:\Lost Planet Combined\game", s.copy, "LPC.log")
    r = s.ok("spawn", "uHmA0")
    s.sleep(1.5)
    hs = [u for u in s.units("--class", "uHmA0", "--near", "15", "--limit", "0") if (u.get("life") or 0) > 0]
    hs.sort(key=lambda u: u.get("dist", 1e9))
    ref = hs[0]["ref"] if hs else None
    s.check("a pirate spawned ahead", ref is not None, spawn=r)
    if not ref:
        return
    for f in ("mLifeMax", "mLife"):   # it must live through every burst
        s.call("write", "unit:%s.%s" % (ref, f), 100000, unsafe=True)
    s.log("    pirate %s life %s" % (ref, life(s, ref)[0]))
    # plain hits first: no bonus line, life goes down
    n0 = _size(log)
    l0, l1 = fire_at(s, ref, 1.0)
    plain = _tail(log, n0)
    s.check("plain hits take life", l0 is not None and l1 is not None and l1 < l0, before=l0, after=l1)
    s.check("plain hits: no bonus line", "perfect-reload bonus" not in plain)
    ok = perfect_reload(s, ref)
    s.check("a PERFECT active reload (rc.arResult 1)", ok)
    if not ok:
        return
    n0 = _size(log)
    l0, l1 = fire_at(s, ref, 1.5)
    txt = _tail(log, n0)
    rows = [(float(a), float(b)) for a, b in re.findall(r"perfect-reload bonus: ([\d.]+) \+ ([\d.]+) damage", txt)]
    s.log("    bonus lines %s, life %s -> %s" % (rows[:6], l0, l1))
    s.check("bonus hits take life", l0 is not None and l1 is not None and l1 < l0, before=l0, after=l1)
    s.check("bonus lines logged (the code after the original call ran)", len(rows) >= 1, lines=len(rows))
    good = [a > 0 and abs(b / a - 0.15) < 0.02 for a, b in rows]
    s.check("bonus = 15 % of the game's damage", rows and all(good), rows=rows[:6])
    s.number("bonus_lines", len(rows))
