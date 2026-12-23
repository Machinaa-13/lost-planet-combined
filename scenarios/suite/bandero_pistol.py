"""Bandero 2026-12-10 (lp1\\lp1_bandero.cpp, lp1-port\\lp1_bandero.py; notes\\engine\\weapons.md "Bandero's pistol"):
Bandero's pistol (LP1's wp0b, never a weapon in LP1) as a new weapon: LP2's handgun class uWp0C with the variant byte
0x0B (type id 0x040C000B), so LP2's handgun motions, its own model, rows, shot damage and a suppressed shot SE.
1. given (door give bandero): created as 0x040C000B, in your hand as a uWp0C with variant 0 again (LP2's motion code
   tests the full id for its pistol holds) and Bandero's own parameter rows (+0x2180: its identity), its own model
   (lpc\\wp\\wp0b\\wp0b), magazine 12, carried 36 of max 48, slower fire and reload than the handgun;
2. fired: one shell per shot with its own hit rows (damage x1.25 of the handgun's), the suppressed SE bank, the
   magazine counts down;
3. a kill: a spawned target dies to Bandero's shots; LP2's plain handgun on the same kind of target does less per hit;
4. reload: rc.press 7 refills the magazine from the carried rounds (12 back, carried total unchanged);
5. where it shows up: Construct's library (spawn list "bandero"), the loadout screen's Primary list (selectable with
   LOADOUTS = All); host rule ARSENAL = LP2 only takes it out of both;
6. carry: after a level start (spawnBody from the cPlayer record) it is in your hand again.
Needs the converted data: python lp1-port/lp1_bandero.py."""
NAME = "Bandero's pistol: uWp0C with its own rows, model, damage, suppressed SE, loadout/library entry, carry"
NEEDS = "dev"            # the dev room: a quiet floor and Dongos (uAk09) to spawn
TAGS = ("bandero",)
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

VT_WP0C = 0x01529640
LP2_ROWS = 0x018799E0      # uWp0C's own parameter rows (+0x2180 of every plain handgun)
TARGET = "uAk09"          # a Dongo (life 1980): the dev room's uHm41 is a 999-life dummy that takes no hits


def raw(s, addr, t):
    return s.call("read", "@0x%08X:%s" % (addr, t), unsafe=True).get("value")


def hand(s):
    return s.read("@player+0x1688:u32") or 0


def s16(s, addr):
    """the door reads 8 / 32 bits: a 16-bit field from its aligned 32-bit word"""
    v = raw(s, addr & ~3, "u32")
    if v is None:
        return None
    h = (v >> (16 if addr & 2 else 0)) & 0xFFFF
    return h - 0x10000 if h & 0x8000 else h


def ammo(s, w):
    return s16(s, w + 0x20FC), s16(s, w + 0x20FE)   # mBulletNum (magazine), mBulletMax (carried, magazine included)


def give(s, cls):
    s.ok("give", cls)
    s.sleep(1.5)
    return hand(s)


def target(s):
    """a fresh target 6 m ahead; returns its unit dict (ref, addr, pos, life)"""
    r = s.call("spawn", TARGET)
    s.sleep(2.0)
    ref = r.get("unit")
    for u in s.call("units", "--class", TARGET, "--near", "15", "--raw").get("units", []):
        if (u.get("life") or 0) > 0 and ref and int(u["addr"], 16) == int(ref, 16):
            return u
    us = [u for u in s.call("units", "--class", TARGET, "--near", "15", "--raw").get("units", []) if (u.get("life") or 0) > 0]
    return us[0] if us else None


def shoot_once(s, u):
    """one tap aimed at the target's chest; returns the life it lost"""
    p = list(u["pos"])
    p[1] += 100.0
    _aim.aim(s, p, tol=0.5)
    l0 = s.read("unit:%s.mLife" % u["ref"])
    s.write("dev.fire", 1, undo=False)
    s.sleep(0.12)
    s.write("dev.fire", 0, undo=False)
    s.sleep(0.6)
    l1 = s.read("unit:%s.mLife" % u["ref"])
    return (l0 or 0) - (l1 or 0)


def poll_listed(s):
    """custom.bandero: -2 while the screen's names load (first read), else -1 / 0 / 1"""
    v = -2
    for _ in range(20):
        v = s.read("custom.bandero")
        if v != -2:
            break
        s.sleep(0.25)
    return v


def run(s):
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.check("[LP1Test] Bandero on", s.read("lp1.bandero") == 1, on=s.read("lp1.bandero"))

    # 1. given
    m0, a0 = s.read("lp1.banderoModels"), s.read("lp1.banderoAdopted")
    w = give(s, "bandero")
    vt = raw(s, w, "u32") if w else 0
    var, mdl = (raw(s, w + 0x1C, "u8"), raw(s, w + 0x1E, "u8")) if w else (None, None)
    rows = raw(s, w + 0x2180, "u32") if w else None
    # created as 0x040C000B, then the variant goes back to 0: LP2's hold / walk / reload motions test the full id
    s.check("in your hand: LP2's handgun class uWp0C, variant back to 0 (LP2's pistol holds), Bandero's own rows",
            vt == VT_WP0C and var == 0 and mdl == 0x0C and rows not in (None, 0, LP2_ROWS),
            hand=hex(w), vtable=hex(vt or 0), variant=var, model=mdl, rows=hex(rows or 0))
    if vt != VT_WP0C:
        return
    s.check("its own model (lpc\\wp\\wp0b\\wp0b) set on it", s.read("lp1.banderoModel") == 1 and
            s.read("lp1.banderoModels") > m0 and s.read("lp1.banderoAdopted") > a0,
            model=s.read("lp1.banderoModel"), set_model=s.read("lp1.banderoModels") - m0)
    row = raw(s, w + 0x2184, "u32")
    mag_size, carry_max = s16(s, row + 0x32), s16(s, row + 0x34)
    interval, reload_f = s16(s, row + 0x1A), s16(s, row + 0x36)
    num, carried = ammo(s, w)
    s.number("interval_frames", interval)
    s.number("reload_frames", reload_f)
    s.check("its own rows: magazine 12, max 48, given with 36 (12 + 24)", mag_size == 12 and carry_max == 48 and
            num == 12 and carried == 36, magazine=mag_size, max=carry_max, num=num, carried=carried)

    # 2. fired (into the snow ahead)
    f0, sh0, se0 = s.read("lp1.banderoFires"), s.read("lp1.banderoShells"), s.read("lp1.banderoSe")
    fl0 = s.read("lp1.banderoFlash")
    for _ in range(3):
        s.write("dev.fire", 1, undo=False)
        s.sleep(0.12)
        s.write("dev.fire", 0, undo=False)
        s.sleep(0.45)
    num1, carried1 = ammo(s, w)
    fires, shells, se = s.read("lp1.banderoFires") - f0, s.read("lp1.banderoShells") - sh0, s.read("lp1.banderoSe") - se0
    s.check("3 taps: 3 shots, 3 shells with Bandero's hit rows, the suppressed SE bank played",
            fires == 3 and shells == 3 and se >= 3 and s.read("lp1.banderoBank") == 1,
            fires=fires, shells=shells, se=se, bank=s.read("lp1.banderoBank"))
    s.check("ammo counts down: magazine 12 -> 9, carried 36 -> 33 (LP2's handgun never spends carried rounds)",
            num1 == 9 and carried1 == 33, num=num1, carried=carried1, spent=s.read("lp1.banderoSpent"))
    fl = s.read("lp1.banderoFlash") - fl0
    s.check("no muzzle flash (suppressed: LP2's flash would sit over the slide; [LP1Test] BanderoFlash=0)", fl >= 3,
            skipped=fl)

    # 4. reload
    s.write("rc.press", 7)
    s.sleep(2.5)
    num2, carried2 = ammo(s, w)
    s.check("reload: magazine back to 12, carried stays 33", num2 == 12 and carried2 == 33, num=num2, carried=carried2)

    # 3. damage and a kill
    u = target(s)
    s.check("a %s target stands 6 m ahead" % TARGET, u is not None)
    if not u:
        return
    hits = []
    for _ in range(3):
        d = shoot_once(s, u)
        if d > 0:
            hits.append(round(d, 2))
    s.number("bandero_hit", min(hits) if hits else -1)
    # the kill: a Dongo has 1980; leave it 3 hits' worth and finish it with Bandero's shots
    s.call("write", "unit:%s.mLife" % u["ref"], 40, unsafe=True)
    kill_shots = 0
    while kill_shots < 8 and (s.read("unit:%s.mLife" % u["ref"]) or 0) > 0:
        shoot_once(s, u)
        kill_shots += 1
    left = s.read("unit:%s.mLife" % u["ref"])
    s.number("kill_shots", kill_shots)
    s.check("Bandero's pistol kills the target (life 40: 3 hits of 13.75)", (left or 0) <= 0 and kill_shots == 3,
            shots=kill_shots, life=left)
    hg = give(s, "uWp0C")
    hr = raw(s, hg + 0x2180, "u32") if hg else None
    s.check("LP2's plain handgun is still LP2's (its own rows)", hr == LP2_ROWS, rows=hex(hr or 0))
    u2 = target(s)
    hits2 = []
    if u2:
        for _ in range(3):
            d = shoot_once(s, u2)
            if d > 0:
                hits2.append(round(d, 2))
        s.call("write", "unit:%s.mLife" % u2["ref"], 0, unsafe=True)
    s.number("handgun_hit", min(hits2) if hits2 else -1)
    ok = hits and hits2 and 1.15 < min(hits) / min(hits2) < 1.35
    s.check("per hit: Bandero x1.25 of LP2's handgun (13.75 vs 11 on a Dongo)", ok, bandero=hits, handgun=hits2)

    # 5. where it shows up
    w = give(s, "bandero")
    names = [c["class"] for c in s.call("spawn", "list").get("choices", [])]
    s.check("Construct's library / spawn list offers 'bandero'", "bandero" in names, n=len(names))
    s.ini("Rules.Loadouts", "All")
    s.ini("Rules.Arsenal", "Full")
    s.sleep(1.2)   # the ARSENAL check is cached for 1 s
    listed = poll_listed(s)
    s.check("loadout screen, Primary list: Bandero's pistol listed and selectable (LOADOUTS All, ARSENAL Full)",
            listed == 1, listed=listed)
    s.ini("Rules.Arsenal", "LP2 only")
    s.sleep(1.2)
    locked = poll_listed(s)
    names2 = [c["class"] for c in s.call("spawn", "list").get("choices", [])]
    s.check("ARSENAL LP2 only: listed but locked, and gone from the library", locked == 0 and "bandero" not in names2,
            loadout=locked, library="bandero" in names2, allowed=s.read("lp1.banderoAllowed"))
    s.ini("Rules.Arsenal", "Full")

    # 6. carried to the next spawn (Chris 2026-12-02: picked-up guns carry over): LP2 makes your weapons again from
    # the cPlayer record; lp1_bandero.cpp keeps 0x040C000B in the slot that holds Bandero's pistol
    w = give(s, "bandero")
    s.sleep(1.0)
    c0 = s.read("lp1.banderoCarry")
    s.warp("dev", fresh=True)
    s.sleep(2.0)
    h = hand(s)
    hrows = raw(s, h + 0x2180, "u32") if h else None
    s.check("after a level start (dev room reload) Bandero's pistol is in your hand again",
            h and raw(s, h, "u32") == VT_WP0C and hrows not in (None, 0, LP2_ROWS) and raw(s, h + 0x1C, "u8") == 0,
            hand=hex(h), rows=hex(hrows or 0), carry=s.read("lp1.banderoCarry") - (c0 or 0))
