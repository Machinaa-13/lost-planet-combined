r"""Board3 2026-11-28 (parity m01-PF24): getting out of a VS on LP1 stages, as real LP1 (game\LP1u, s104 uVs05 / s223
bay uVs00, real time + frame-stepped: work\scratch\board3\lp1_exit_*.json):
  - s223: LP1 never lets you out of the bay uVs00 (FUN_009A4320: stage 0x223 and your VS of type 0 / 0x50 -> no).
  - s104 uVs05 (E held): the VS kneels (VS act 0x0205, its motion 0x72 then 0x73), 0.57 s later the pilot is put at the
    VS's get-off joint with its facing and jumps off (human act 0x1002: hm00 0x10 from frame 6 -> 0x17 in the air from
    0.61 s -> 0x18 landing at 1.09 s), act 0 again at 1.59 s; motion SEs HM_0000 5 + 142 at the jump, 1 + 144 at the
    landing (LP1's event table 0x00C6B8C8).
Ours before: you could jump out of the bay VS; s104's uVs05 hung for good in VS (0x22, 5) / pilot (0x22, 4) (LP2's co-op
ride-off wait, cThinkPlayer::vfunc_63); LP2's jump 4 / 5 / 0x0C with LP2's pilot voice EP1_PL_VO_A and HM_2600_LEG_A.
Now: lp1_vspilot.cpp ([LP1Test] VsExitLp1) + lp1_vsboard.py data (lpc\motion\lp1_vsride_hm.lmt, lp1_vsride_se.txt)."""
import math
import time

NAME = "VS get-off on LP1 stages: none from s223's bay VS; s104 uVs05 jumps off with LP1's motions, timing and SEs"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "vs", "vspilot", "board")
XFAIL = None
BAY_VS = (715, 2198, -55034)
BANK_E = 0xD


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def rv(s, addr, t="u32"):
    # the exit is sampled in a tight loop: a door pipe busy for a moment ("no door") is retried, not an error
    for k in range(10):
        try:
            return s.read("@0x%X:%s" % (addr, t))
        except Exception as e:
            if "no door" not in str(e) or k == 9:
                raise
            time.sleep(0.05)


def act(s, a):
    return (rv(s, a + 0xB78) or 0) & 0xFFFF


def yaw_of(s, a):
    q = [rv(s, a + 0x40 + 4 * i, "f32") or 0.0 for i in range(4)]
    return 2 * math.atan2(q[1], q[3])


def board(s, vs_class, pick):
    vs = [u for u in s.units("--class", vs_class, "--raw") if pick(u)]
    if not vs:
        return None, None
    vb = int(vs[0]["addr"], 16)
    V, y = vs[0]["pos"], yaw_of(s, vb)
    for _ in range(4):
        s.teleport(V[0] - math.sin(y) * 170, V[1] + 40, V[2] - math.cos(y) * 170, settle=2.0)
        s.write("dev.keys", 128)
        s.sleep(0.4)
        s.write("dev.keys", 0)
        t0 = time.time()
        while time.time() - t0 < 5:
            s.call("write", "lp1.hintClose", 1)
            if s.call("read", "player").get("class") == vs_class and act(s, vb) == 0:
                hm = [u for u in s.units("--class", "uHm22", "--raw") if u.get("line") == 15]
                return vb, (int(hm[0]["addr"], 16) if hm else None)
            s.sleep(0.2)
    return vb, None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    if not (s.read("ini:LP1Test.VsExitLp1") in (None, 1, "1")):
        s.check("[LP1Test] VsExitLp1 is on", False)
        return

    # 1. s223: the bay VS can't be left
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.sleep(2.0)
    vb, hb = board(s, "uVs00", lambda u: abs(u["pos"][2] - BAY_VS[2]) < 100)
    s.check("s223: in the bay VS", hb is not None)
    if hb:
        s.sleep(1.5)
        seq = s.event_seq()
        s.write("dev.keys", 128)
        s.sleep(0.4)
        s.write("dev.keys", 0)
        s.sleep(2.0)
        s.check("s223: still in the bay VS after the get-off key (LP1: no get-off here)",
                s.call("read", "player").get("class") == "uVs00" and act(s, hb) == 5, player=s.call("read", "player").get("class"),
                human_act=hex(act(s, hb)))
        r = s.wait_event("lp1_log", since=seq, timeout=2, text="*get-off refused as in LP1*")
        s.check("s223: refusal logged", r.get("ok"))
    # boarding the bay VS set LP1's once-only hint flags 1/5 and 2/5 (PTX-140): give them back, so a later scenario that
    # boards it (s223_vs_board's "hint 1/5 after boarding") sees a first boarding again
    s.call("mission", "flag", 1, 5, 0)
    s.call("mission", "flag", 2, 5, 0)

    # 2. s104 uVs05: LP1's get-off
    s.warp("lp1 104")
    skip_demos(s)
    s.sleep(2.0)
    vb, hb = board(s, "uVs05", lambda u: True)
    s.check("s104: in uVs05", hb is not None)
    if not hb:
        return
    s.sleep(1.5)
    seq = s.event_seq()
    rows = []
    s.write("dev.keys", 128)
    t0 = time.time()
    released = False
    while time.time() - t0 < 3.5:
        t = time.time() - t0
        if not released and t > 0.3:
            s.write("dev.keys", 0)
            released = True
        a = act(s, hb)
        m = (rv(s, hb + 0x2A4) or 0) & 0xFFFF
        if not rows or rows[-1][1:] != (a, m):
            rows.append((round(t, 2), a, m))
        if a == 0 and len(rows) > 2:
            break
        time.sleep(0.01)
    s.write("dev.keys", 0)
    s.log("    exit: " + ", ".join("%.2f %04X %03X" % r for r in rows))
    def first(cond):
        x = [r[0] for r in rows if cond(r)]
        return x[0] if x else None
    t_out = first(lambda r: r[1] == 0x322)
    t_air = first(lambda r: r[2] == (BANK_E << 8 | 0x17))
    t_land = first(lambda r: r[2] in (BANK_E << 8 | 0x18, BANK_E << 8 | 0x15))
    t_done = first(lambda r: r[1] == 0 and r[0] > 0.3)
    s.check("s104: not stuck: the pilot gets out (LP2's co-op ride-off wait answered)", t_out is not None and t_done is not None,
            rows=rows[:8])
    s.check("s104: LP1's get-off motions (bank 0xD 0x10 -> 0x17 -> 0x18 / 0x15)",
            any(r[2] == (BANK_E << 8 | 0x10) for r in rows) and t_air is not None and t_land is not None,
            motions=sorted({hex(r[2]) for r in rows}))
    if t_out is not None and t_done is not None:
        s.number("exit_out", t_out, " s (LP1 0.58)")
        s.number("exit_done", t_done, " s (LP1 1.59)")
        s.check("s104: out 0.45..0.75 s after the key, act 0 1.35..1.85 s (LP1 0.58 / 1.59)",
                0.45 <= t_out <= 0.75 and 1.35 <= t_done <= 1.85, out=t_out, done=t_done)
    if t_land is not None and t_air is not None:
        s.check("s104: in the air 0.35..0.65 s (LP1 0.48)", 0.35 <= t_land - t_air <= 0.65, air=round(t_land - t_air, 2))
    s.sleep(0.5)
    ev = s.events(seq)
    se = [(e.get("path", "").lower(), e.get("request")) for e in ev if e.get("kind") == "cue_se"]
    sev = [e.get("path", "").lower() for e in ev if e.get("kind") == "cue_sev"]
    hm = [r for p, r in se if p.endswith("\\hm_0000")]
    s.check("s104: LP1's get-off SEs HM_0000 5 + 142 (jump), 1 + 144 (landing) or 3 + 145",
            {5, 142} <= set(hm) and ({1, 144} <= set(hm) or {3, 145} <= set(hm)), hm=hm)
    s.check("s104: no LP2 pilot voice / LP2 leg bank at the get-off", not any("pl_vo" in p or "hm_2600_leg" in p for p in sev),
            sev=sorted(set(sev)))
