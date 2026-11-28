r"""Board2 2026-11-26 (parity m01-PF20 pilot, m01-PF22 parked pose). Real LP1 (game\LP1u, frame-stepped,
work\scratch\board2\lp1_fr.json / lp1_far.json / lp1_s104far.json):
  - s223 bay uVs00: human + VS act 0x0E02 for 55 frames: the human plays LP1 motion 0x872 (hmE0 slot 0x72) standing at
    the VS's origin (the climb up the front into the open cockpit), the VS 0x74 at the same frame; then the human is
    gone (act 5, line 14) and the VS plays 0x0105.
  - s104 uVs05: the same with 0x80D / 0x80E (by side) for 47 frames.
  - parked: LP1's bay VS shows vs00_mot 0x74 frame 0 (gun arms forward, body leaning forward).
Ours before: LP2's 0x472 played from where you stood with the human parented to the VS (drawn at twice the VS's
coordinates: never seen), and LP2's vs00 0x74 parked pose (arms at the sides). Now: lp1_vspilot.cpp + lp1_vsboard.py
data ([LP1Test] VsPilotLp1 / VsParkPoseLp1)."""
import time

NAME = "s223 / s104 VS entry: LP1's pilot climbs in visibly (LP1 motion at the VS), LP1's parked VS pose"
NEEDS = None
TAGS = ("lp1", "s223", "s104", "vs", "vspilot")
XFAIL = None
BAY_VS = (715, 2198, -55034)
BANK_E = 0xD   # lp1_vspilot.cpp kBank


def skip_demos(s):
    for _ in range(60):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            return
        s.sleep(0.5)


def rv(s, addr, t="u32"):
    return s.read("@0x%X:%s" % (addr, t))


def layer0(s, u):
    return (rv(s, u + 0x2A4) or 0) & 0xFFFF, rv(s, u + 0x2B8, "f32") or 0.0


def joint0_world(s, u):
    """world translation of the model's joint 0 (uModel joints +0x254, 0x90 each, matrix translation at +0x80)"""
    J, n = rv(s, u + 0x254), rv(s, u + 0x250) or 0
    for i in range(n):
        if ((rv(s, J + 0x90 * i + 4) or 0) >> 24) & 0xFF == 0:
            return [rv(s, J + 0x90 * i + 0x80 + 4 * k, "f32") for k in range(3)]
    return None


def board(s, vs_class, pick, label, want_idx, frames_lp1):
    vs = [u for u in s.units("--class", vs_class, "--raw") if pick(u)]
    s.check("%s: the VS is there" % label, bool(vs))
    if not vs:
        return
    vs = vs[0]
    vb = int(vs["addr"], 16)
    me = [u for u in s.units("--class", "uHm22", "--raw") if u.get("you")][0]
    hb = int(me["addr"], 16)
    V = vs["pos"]
    s.call("write", "lp1.hintClose", 1)
    s.teleport(V[0], V[1] + 40, V[2] - 170, settle=2.0)
    s.write("dev.keys", 128)
    t0 = time.time()
    while time.time() - t0 < 3:
        if (rv(s, hb + 0xB78) or 0) & 0xFF00:
            break
        time.sleep(0.02)
    s.pause()
    s.write("dev.keys", 0)
    rows = []
    try:
        for i in range(80):
            act = (rv(s, hb + 0xB78) or 0) & 0xFFFF
            mot, fr = layer0(s, hb)
            w = joint0_world(s, hb) if act == 0x122 else None
            rows.append((i, act, mot, fr, w, rv(s, hb + 0x24) or 0))
            if act == 5:
                break
            # Board3 2026-11-28: 12 updates (6 motion frames) a step, 2 near the end: a 6-frame grid saw 48.5 of the
            # climb's last frame 54 (55 frames) or 54.5 already hidden, depending on where the pause fell
            s.step(12 if fr < frames_lp1 - 8 else 2)
    finally:
        s.resume()
    ride = [r for r in rows if r[1] == 0x122]
    s.check("%s: ride-in seen" % label, bool(ride), rows=rows[:3])
    if not ride:
        return
    mots = sorted({r[2] for r in ride})
    s.check("%s: the pilot plays LP1's climb (bank 0x%X slot 0x%X)" % (label, BANK_E, want_idx[0]),
            any((m >> 8) == BANK_E and (m & 0xFF) in want_idx for m in mots), motions=[hex(m) for m in mots])
    near = [r for r in ride if r[4] and abs(r[4][0] - V[0]) < 300 and abs(r[4][2] - V[2]) < 300 and abs(r[4][1] - V[1]) < 400]
    s.check("%s: the pilot is drawn at the VS during the climb (hips within 3 m)" % label, len(near) >= len(ride) - 1,
            hips=[[round(x) for x in r[4]] if r[4] else None for r in ride[::4]])
    s.check("%s: the pilot rides the VS as its child (LP2's link kept)" % label, all(r[5] == vb for r in ride), parent=hex(ride[0][5]))
    last = max(r[3] for r in ride)
    s.number("%s_climb_frames" % label, round(last, 1), " motion frames seen (LP1 %d)" % frames_lp1)
    s.check("%s: the climb runs to its end (LP1 %d frames: last frame %d) before the pilot is hidden" % (label, frames_lp1, frames_lp1 - 1),
            last >= frames_lp1 - 1.5, last=last)
    gone = [r for r in rows if r[1] == 5]
    s.check("%s: then hidden in the VS (act 5), as LP1 at the switch" % label, bool(gone))


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "lp1.hintClose", 1))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    if not (s.read("ini:LP1Test.VsPilotLp1") in (None, 1, "1")):
        s.check("[LP1Test] VsPilotLp1 is on", False)
        return

    # 1. s223: the parked bay VS shows LP1's parked motion; the climb into it
    s.warp("lp1 104")
    s.warp("lp1 223")
    skip_demos(s)
    s.sleep(2.0)
    bay = [u for u in s.units("--class", "uVs00", "--raw") if abs(u["pos"][2] - BAY_VS[2]) < 100]
    s.check("s223 bay VS there", bool(bay))
    if bay:
        mot, fr = layer0(s, int(bay[0]["addr"], 16))
        s.check("s223 parked bay VS: LP1's vs00_mot 0x74 (bank 0x%X), frame 0 (LP1: arms forward)" % BANK_E,
                mot == (BANK_E << 8 | 0x74) and fr < 1.0, motion=hex(mot), frame=fr)
    board(s, "uVs00", lambda u: abs(u["pos"][2] - BAY_VS[2]) < 100, "s223", (0x72, 0x74), 55)

    # 2. s104: uVs05
    s.warp("lp1 104")
    skip_demos(s)
    s.sleep(2.0)
    board(s, "uVs05", lambda u: True, "s104", (0x0D, 0x0E, 0x13), 47)
