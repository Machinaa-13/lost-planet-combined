r"""Foes 2026-12-02 (parity s111-EN04, uAk40 whole-class pilot): s111's uAk40 death act as real LP1 (game\LP1n,
work\scratch\foes\boss_lp1_a.json, killed on the ground after its drop; same spot as Hive2 / Board3):
  - the thrash motion 0x90 plays through: step 1 3.0 s (90 frames), step 2 waits for the motion's end 3.64 s; step 3
    2.32 s; the act reaches (4, 'A') (carcass) 21.9 s after the kill (Hive2's LP1 run: 19.3 s);
  - its sounds: motion 0x90's own (AK_1500 68 / 42 at the kill ...), AK_COMMON_00 0x1C at step 1 -> 2 (LP1 0x0079E730,
    3.00 s after the kill), AK_1500 0x55 + AK_COMMON_00 0x1D at (4, 'A') (LP1 0x007A19E0 step 6, 0x0079E7A0).
Ours before (main a207d34): motion 0x90 stood at frame 2 (LP2's freeze step 0x009C9ED0 zeroes the motion speeds),
step 2 ended by Hive2's 0.3 s landing lend, 13 s to the carcass, none of the three code sounds. Code: lp1_ak40.cpp."""
import time

NAME = "s111: uAk40 death act as LP1 (thrash motion plays, step 2 on the motion's end, LP1's dying / dead sounds)"
TAGS = ("lp1", "s111", "boss", "ak40", "deadlook")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.write("cheat.notarget", 0)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 104")
    s.warp("lp1 111")
    s.teleport(874, 1579, -32286, settle=0.5)
    b, t0 = None, time.time()
    while time.time() - t0 < 10 and not b:
        us = s.units("--class", "uAk40", "--raw")
        b = us[0] if us else None
        s.sleep(0.2)
    s.check("uAk40 there after the wake", b is not None)
    if not b:
        return
    A = int(b["addr"], 16)
    s.sleep(12)   # after the drop: on the ground (LP1's kill was at 22 s, on the ground)
    s.call("who", "events", "on")   # Foes2: effect_spawned events (the death effect check)
    s.cleanups.append(lambda: s.call("who", "events", "off"))
    seq = s.event_seq()
    s.ok("mission", "kill", "boss")
    tk = time.time()
    rows, last, frames = [], None, []
    while time.time() - tk < 32:
        w = s.read("@0x%X:u32" % (A + 0x18)) or 0
        k = ((w >> 8) & 0xFF, (w >> 16) & 0xFF, (w >> 24) & 0xFF)
        if k != last:
            rows.append((round(time.time() - tk, 2),) + k)
            last = k
        if k == (4, 0x40, 1):
            frames.append(s.read("@0x%X:f32" % (A + 0x2B8)) or 0)
        if k[0] == 4 and k[1] == 0x41:
            break
        s.sleep(0.05)
    s.log("    acts: " + ", ".join("%.2f (%d, 0x%02X) %d" % r for r in rows))
    at = {(m, a, st): t for t, m, a, st in rows}
    s2, s3, die = at.get((4, 0x40, 2)), at.get((4, 0x40, 3)), at.get((4, 0x41, 1))
    s.check("motion 0x90 runs in step 1 (LP1: 90 frames)", frames and max(frames) > 40, last_frame=max(frames or [0]))
    if s2 is not None and s3 is not None:
        s.number("step2", s3 - s2, " s (LP1 3.64)")
    s.check("step 2 ends on the motion's end (LP1 3.64 s; not Hive2's 0.3 s lend)",
            s2 is not None and s3 is not None and 2.8 <= s3 - s2 <= 4.5, s2=s2, s3=s3)
    if die is not None:
        s.number("kill_to_carcass_act", die, " s (LP1 21.9 / 19.3)")
    # Foes2: LP1's own spread is 14.2 / 19.3 / 21.9 s (Foes' 3 LP1n runs: the flight home decides); was 16..26
    s.check("(4, 'A') 13..26 s after the kill (LP1 14.2 / 19.3 / 21.9 s)", die is not None and 13 <= die <= 26, die=die)
    s.sleep(1.0)
    ev = s.call("events", "since", str(seq), "--kind", "cue_se", "--limit", "8000").get("events", [])
    akc = [e for e in ev if e.get("path", "").endswith("AK_COMMON_00")]
    ak15 = [e for e in ev if e.get("path", "").endswith("AK_1500")]
    s.check("dying AK_COMMON_00 0x1C (LP1 slot 326) once", sum(1 for e in akc if e.get("request") in (0x1C, 0x23)) == 1,
            reqs=[e.get("request") for e in akc])
    s.check("dead AK_COMMON_00 0x1D (LP1 slot 327) once", sum(1 for e in akc if e.get("request") in (0x1D, 0x24)) == 1)
    s.check("AK_1500 0x55 at (4, 'A') (LP1 step 6)", any(e.get("request") == 0x55 for e in ak15))
    s.check("thrash motion sounds AK_1500 68 / 42 (LP1 at the kill)",
            any(e.get("request") == 68 for e in ak15) and any(e.get("request") == 42 for e in ak15))
    # Foes2 2026-12-03: LP1's death-step-3 effect 0x7000030 (effect sl_AK ak15e1 group 1; data lp1-port/lp1_ak40_fx.py)
    fx = s.call("events", "since", str(seq), "--kind", "effect_spawned", "--limit", "8000").get("events", [])
    e1 = [e for e in fx if "ak15e1" in str(e.get("efl", "")) + str(e.get("path", ""))]
    s.check("LP1's death step 3 effect ak15e1 group 1 once (LP1 0x007A19E0 step 3)", len(e1) == 1, n=len(e1),
            names=sorted({str(e.get("efl") or e.get("path")) for e in fx})[:12])
    # Foes3 2026-12-04: the ice carcass uOm4023 with LP1's ice values (LP1n read: mIceTransparency 0.3, mNormalWrap 2.8;
    # LP2's own 0.7 / 1.0 drew it opaque chalk white). lp1_ak40.cpp CarcassLook.
    c, t1 = None, time.time()
    while time.time() - t1 < 8 and not c:
        cc = s.units("--class", "uOm4023", "--raw", "--kind", "all")
        c = cc[0] if cc else None
        s.sleep(0.2)
    s.check("ice carcass uOm4023 made", c is not None)
    if c:
        ca = int(c["addr"], 16)
        s.sleep(0.5)
        fw = s.read("@0x%X:u32" % (ca + 0x1D88)) or 0
        tr = s.read("@0x%X:f32" % (fw + 0x6C)) if fw else None
        nw = s.read("@0x%X:f32" % (ca + 0x1EE8))
        s.check("carcass ice transparency 0.3 (LP1 mIceTransparency; LP2 0.7)", tr is not None and abs(tr - 0.3) < 0.01, value=tr)
        s.check("carcass normal wrap 2.8 (LP1 mNormalWrap; LP2 1.0)", nw is not None and abs(nw - 2.8) < 0.01, value=nw)
        # Dead1 2026-12-09: the freeze work's colour (+0x70..0x78) 1 / 1 / 1 (LP2's 0.41 / 0.41 / 0.46 = the silver look;
        # same-pose shots: LP1 luma 188, ours 134 grey -> 194 pale white). [LP1Test] Ak40CarcassWhite.
        cc3 = [s.read("@0x%X:f32" % (fw + o)) if fw else None for o in (0x70, 0x74, 0x78)]
        want = s.read("ini:LP1Test.Ak40CarcassWhite")
        try:
            want = float(want) if want not in (None, "") else 1.0
        except (TypeError, ValueError):
            want = 1.0
        s.check("carcass ice colour %.2f (not LP2's grey-blue 0.41 / 0.41 / 0.46)" % want,
                want <= 0 or all(v is not None and abs(v - want) < 0.01 for v in cc3), value=cc3)
    s.cleanups.append(lambda: s.call("mission", "close"))
