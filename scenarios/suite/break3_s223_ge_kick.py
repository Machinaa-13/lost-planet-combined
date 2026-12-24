r"""Break3 2026-12-10 (parity s223-WC04): the Green Eye's "kick" on the group-50 NEVEC pieces, as LP1.
LP1's uAk10::setup (FUN_0067F7A0) makes two keyframed Havok spheres (r 9.5 m for joint 0, r 5 m for joint 0x33) before
the unit's joints are posed, so they start at the world origin; uAk10::vfunc_21 hard-keyframes them to the joints every
update, and Havok's velocity cap (199 m/s measured) makes them fly the ~594 m to the Green Eye in ~3 s. They arrive
through the broken pair: the kick. Real LP1 (game\LP1o, work\scratch\break1\lp1\kick13 / kick15, kicks.py, samples
0.1 s apart in +-0.25 s windows after the break): > 30 m/s none until +2.74 s, 97..103 at +3.0, 52..69 at +3.5, max
129..186 m/s; mostly towards -z. Skipping the keyframe call (kick14) removes it (0 at every window).
Ours: lp1_ak10_body.cpp (Lp1Ak10BodyMake / Key / Drop), [LP1Test] Ak10Spheres=1.
  1. fresh s223, god + notarget, teleport into h0 (tour point 27): 13/12, 13/1 + group 10's lunge break doors 5 / 14.
  2. the spheres are made (door `mission ak10`: spheres.made) and end at the Green Eye.
  3. piece speeds: none > 30 m/s before +2.3 s; >= 40 samples > 30 m/s in +2.5..3.5 s; max < 250 m/s; mean vz < 0."""
import math
import re
import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _crumble as C  # noqa: E402
NAME = "Green Eye's kick: LP1's keyframed Havok spheres fly in and throw the group-50 NEVEC pieces at +2.8 s"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "crumble", "break3")
XFAIL = None
GAME_CLOCK = True   # Turbo3 2026-12-23: exact 60 fps steps, see the samples below


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.warp("lp1 223", fresh=True)
    for _ in range(40):   # the fresh start's d22x06 / d22x00
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    s.check("the live pieces are loaded (lp1_crumble.py live)", C.live_ready(s, "uOm8604"))
    s.teleport(11900, 69, -53750)
    seq = s.event_seq()
    brk = {}
    prev = {}
    samples = []   # (t after the break, speed cm/s, vz cm/s)
    track = {}     # (door, piece) -> [(t, velocity)] (Break4: the early check's two-sample rule)
    raw = {}       # the same with the host's frame numbers (for the report)
    paused = False
    s.cleanups.append(lambda: s.call("time", "resume"))
    end = time.time() + 60.0
    while time.time() < end:
        for h in (C.crumble(s).get("live") or {}).get("hosts", []):
            if h.get("n") not in (5, 14) or not h.get("pieces"):
                continue
            brk[h["n"]] = float(h["t"])
            cur = {p[0]: p[1:4] for p in h["pieces"]}
            # Break4 2026-12-22: time the samples by the host's own clock (h["t"], seconds since the break, from the
            # same frame as the piece positions), not the wall clock when the door answered: under PC load a late
            # answer made the pieces "fly" 300..415 m/s at +0.6 / +1.45 s (over Havok's 200 cap: train 12-22 LP2t)
            # Turbo3 2026-12-23: the door reads while the game runs: some reads came in the middle of a frame's update
            # (pieces half moved: 30..160 m/s before the kick, 473 of them in one run), and h["t"] is the clock of the
            # last mission frame, so one slow frame doubled a speed (449 m/s; two trains). Now fixed steps of 1/60 s
            # (GAME_CLOCK), and from the break on the game stands still for each read: 5 frames, read, 5 frames, ...
            th = float(h["t"])
            fr = h["frames"]
            if h["n"] in prev:
                tp, fp, pp = prev[h["n"]]
                if fr - fp < 5:   # 0.083 s
                    continue
                for k, v in cur.items():
                    if k in pp:
                        dt = (fr - fp) / 60.0
                        vel = [(v[i] - pp[k][i]) / dt for i in range(3)]
                        samples.append((tp, math.dist(v, pp[k]) / dt, vel[2]))
                        track.setdefault((h["n"], k), []).append((tp, vel))
                        raw.setdefault((h["n"], k), []).append((tp, (fp, fr), vel))
            prev[h["n"]] = (th, fr, cur)
        if not brk:
            time.sleep(0.02)
            continue
        if max(brk.values()) > 5.0:
            break
        s.time("pause") if not paused else s.step(5)
        paused = True
        s.wait("time.stepLeft", "==", 0, timeout=10, every=0.01)
    s.resume()
    ak = s.call("mission", "ak10")
    sp = ak.get("spheres") or {}
    s.check("1. doors 5 / 14 broke live (group 10's lunge)", set(brk) == {5, 14}, doors=sorted(brk))
    s.check("2. LP1's two Havok spheres made", sp.get("made", 0) >= 1 and sp.get("live"), spheres=sp)
    ge = [u for u in ak.get("units", []) if u.get("record") == 3]
    p0 = sp.get("pos0")
    if ge and p0:
        g = ge[0]["pos"]
        d = math.dist((p0[0], p0[2]), (g[0], g[2]))
        s.number("sphere0_from_ge_cm", d, " cm")
        s.check("2. the big sphere sits on the Green Eye after its fly-in (< 3 m across)", d < 300, sphere=p0, ge=g)
    # Break4 2026-12-22: "early" = a piece over 30 m/s before +2.3 s that keeps going: the next sample of the same piece
    # is still over 15 m/s in the same direction. LP1 never has one (game\LP1o kick13 / kick15, both structures,
    # sampled >= 0.08 s as here: max 17.4 m/s, at the break's own push +0.02 s; work\scratch\break1\b4_early.py),
    # and neither has our push (16..18 m/s, LP2g kickprobe). The single-sample spikes this check tripped on in trains
    # (30..48 m/s at +0.2 / +1.4 s, every piece of a structure along +-z at once, over Havok's 200 m/s cap in one run)
    # come back the next sample: a door read of the joints between the structure's transform updates, not motion.
    def keeps_going(door_piece, t):
        seq = track.get(door_piece, [])
        for i, (ti, vi) in enumerate(seq[:-1]):
            if ti == t:
                vn = seq[i + 1][1]
                return math.hypot(*vn) > 1500 and sum(a * b for a, b in zip(vi, vn)) > 0
        return False
    early = [(t, math.hypot(*v), v[2]) for dp, seq in track.items() for t, v in seq
             if t < 2.3 and math.hypot(*v) > 3000 and keeps_going(dp, t)]
    spikes = sum(1 for x in samples if x[0] < 2.3 and x[1] > 3000) - len(early)
    s.number("early_spikes_ignored", spikes)
    kick = [x for x in samples if 2.5 <= x[0] < 3.5 and x[1] > 3000]
    first = min((x[0] for x in samples if x[1] > 3000), default=-1)
    # Break4: the cap check uses the same rule (one train run read 429 m/s from such a single-sample spike)
    top, at = max(((math.hypot(*v), (dp, round(t, 2))) for dp, seq in track.items() for t, v in seq if keeps_going(dp, t)),
                  default=(0, None))
    s.number("first_kick_s", first, " s")
    s.number("kick_samples", len(kick))
    s.number("max_speed_ms", top / 100.0, " m/s")
    s.check("3. no piece over 30 m/s before +2.3 s (LP1: none before +2.74)", not early, early=len(early),
            first=early[:3])
    s.check("3. the kick: >= 40 samples over 30 m/s in +2.5..3.5 s (LP1: 97..103 at +3.0 alone)", len(kick) >= 40, kick=len(kick),
            first=round(first, 2))
    s.check("3. kick speeds stay under 250 m/s (LP1 max 186; Havok's cap 200)", top < 25000, max_cms=round(top), at=at,
            around=[(round(t, 3), fr, round(math.hypot(*v))) for t, fr, v in raw.get(at and at[0], []) if abs(t - at[1]) < 0.3])
    vz = sum(x[2] for x in kick) / len(kick) if kick else 0
    s.check("3. kicked mostly towards -z (LP1: -z and away from x 14446)", vz < 0, mean_vz=round(vz))
    # Break4 2026-12-22: LP1 keeps drawing the pieces through d22x01's fade-out / load: they stop 4.29 s after the
    # break (LP1o), ~0.9 s after 13/13. Ours hid them at the request (+3.39 s), 0.5 s into the kick.
    hid = None
    for _ in range(30):
        r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*pieces hidden + frozen at*", "--limit", "50")
        ts = [float(re.search(r"frozen at ([0-9.]+) s", e.get("text", "")).group(1)) for e in r.get("events", [])
              if re.search(r"frozen at ([0-9.]+) s", e.get("text", ""))]
        if ts:
            hid = min(ts)
            break
        s.sleep(0.5)
    s.number("pieces_hidden_s", hid if hid is not None else -1, " s")
    s.check("4. the pieces fly until d22x01's scene starts (LP1 4.29 s, our demo load varies; > 3.6 s, was 3.39)", hid is not None and hid > 3.6, hidden_at=hid)
