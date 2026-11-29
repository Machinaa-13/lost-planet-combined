"""Doors 2026-11-25 (parity s223-OB11, s223-FL18): s223's four mode-1 uOm8317 doors and the start checkpoint h30 at
every kind of load, against real LP1 (Parity's run2_god lp1.json snaps, game\\LP1j; Doors' LP1 copy game\\LP1v).
LP1: a mode-1 door's set-up (uOm8317 slot 52, LP1 0x0087B6A0 = LP2 0x00D0CBC0) puts it 5 m above its record
(y 2875 / 2357 / 2871 / 2863, rno 0x00000001); 13/23 (h31, [5] 0x100) shuts all four at once (record y, rno 0x00020001).
h30 (SUCCESS 0x200, the start checkpoint) fires where you start.
Ours had the doors shut from the load whenever LP2's own flag word still held 13/23 from an earlier s223 run (the doors'
first update saw it before our mirror cleared it): lp1_doors.cpp holds uOm8317 updates after an area exit until the
mirror has synced ([LP1Test] DoorHold=1).
  1. warp lp1 223: the 4 doors up (LP1's y), h30 fired within 3 s.
  2. 13/23: the 4 doors down at once (record y, state 2).
  3. warp lp1 223 again (the same stage reloads, back to checkpoint h30 without 13/23): doors up again, h30 again.
  4. s104 -> s223 (Parity's tour path, the one that showed them shut): doors up, h30 fired.
  5. 13/23 then a checkpoint restart that carries it (a checkpoint taken after 13/23): the doors stay shut (LP1 too)."""
NAME = "s223 doors at the start: mode-1 uOm8317 5 m up at every load (also reloads), 13/23 shuts them, h30 fires"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "doors", "doors_start")
XFAIL = None

# LP1 (x, z) -> (y up at the start, y shut after 13/23), Parity run2_god lp1.json snaps start / s8
DOORS = {(6365, -55432): (2875, 2375), (8125, -60641): (2357, 1857), (6512, -60479): (2871, 2371), (1085, -55435): (2863, 2363)}


def doors(s):
    out = {}
    for u in s.units("--kind", "O", "--class", "uOm8317", "--limit", "0", "--fields", "rno"):
        for (x, z), ys in DOORS.items():
            if abs(u["pos"][0] - x) < 50 and abs(u["pos"][2] - z) < 50:
                out[(x, z)] = (u["pos"][1], (u.get("fields") or {}).get("rno"))
    return out


def check_doors(s, label, up):
    d = doors(s)
    bad = []
    for k, (yu, ys) in DOORS.items():
        want = yu if up else ys
        y, rno = d.get(k, (None, None))
        if y is None or abs(y - want) > 30:
            bad.append("%d,%d y %s want %d (rno %s)" % (k[0], k[1], None if y is None else round(y), want, rno))
    s.check("%s: the 4 mode-1 doors %s (LP1's y)" % (label, "5 m up" if up else "shut"), not bad and len(d) == 4,
            found=len(d), bad=bad)


def h30_fired(s, seq, label, within=3.0):
    t0 = None
    for e in s.events(seq):
        if e.get("kind") == "lp1_stage_loaded" and e.get("stage") == "s223":
            t0 = e.get("t")
    hit = [e for e in s.events(seq, "lp1_log") if e.get("text", "").startswith("zone h30 fired")]
    dt = (hit[0]["t"] - t0) if hit and t0 is not None else None
    s.check("%s: h30 (start checkpoint) fired at the load" % label, bool(hit) and dt is not None and dt < within,
            after_load_s=None if dt is None else round(dt, 2), want="< %.1f s (LP1 fires it where you start)" % within)


def skip_demos(s):
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    seq = s.event_seq()
    # Flow4 2026-11-26: a mission start even when an earlier scenario left s223's checkpoint past 13/23 (h31): a plain
    # warp would go back to that checkpoint (doors shut, no h30), which is LP1's retry rule (step 5), not a fresh load
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    s.sleep(2.0)
    check_doors(s, "1. load", True)
    h30_fired(s, seq, "1. load")

    s.ok("mission", "flag", "13", "23", "1")
    s.sleep(1.0)
    check_doors(s, "2. 13/23", False)

    seq = s.event_seq()
    s.warp("lp1 223", fresh=False)   # Runner 2026-11-28: LP1's Retry on purpose (lib.warp's default is a mission start)
    skip_demos(s)
    s.sleep(2.0)
    check_doors(s, "3. s223 reloaded after 13/23", True)
    h30_fired(s, seq, "3. reload")

    s.warp("lp1 104")
    s.sleep(2.0)
    seq = s.event_seq()
    s.warp("lp1 223")
    skip_demos(s)
    s.sleep(2.0)
    check_doors(s, "4. s104 -> s223", True)
    h30_fired(s, seq, "4. s104 -> s223")

    # 5. a checkpoint that carries 13/23: LP1 restores the flags, the doors' first update sees [5] 0x100 and shuts them
    s.ok("mission", "flag", "13", "23", "1")
    s.sleep(1.0)
    s.ok("mission", "fire", "h30")   # takes a checkpoint now (flags saved with 13/23)
    s.sleep(0.5)
    s.warp("lp1 223", fresh=False)   # reload -> back to that checkpoint, flags restored (LP1's Retry on purpose)
    skip_demos(s)
    s.sleep(2.0)
    check_doors(s, "5. reload to a checkpoint saved after 13/23", False)
    s.ok("mission", "flag", "13", "23", "0")
