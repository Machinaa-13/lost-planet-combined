r"""Loop 2026-11-29 (Chris: "sometimes there is audio looping": M0 while grappling, a gun-like sound; M1 a barrel).
LP2 loops an SE voice whenever its wave has smpl loop points; LP1 the same, and LP1 stops every looping SE it starts.
Ours had (a) every positional object bank of lp1_se3d.py (OM_860EP barrels, OM_8601P roof pieces, OM_8633P rocks,
OM_8317P doors, EF_SUITEKIP drips, EF_WATERP ...) built with a whole-wave loop on every request (lp1_hivesound's
"kind 1 = looping" rule): one knock = a knock for ever; (b) WP_0000 14 (the wire's reel, a real LP1 loop) played after
every grapple pull and never stopped. lp1_soundloop.cpp watches every SE voice of our LP1 banks
(lpc\<stage>\sound\unit, lpc\voice) against its wave's length; this scenario runs it in watch-only mode
(soundloop.guard 0: an overrun is the bug itself, not hidden by the guard) through a wire pull, each object bank's
one-shots, MG bursts, a stage change and a fight, and fails if any of our requests played 0.5 s past its wave's end.
Needs the fixed data: python lp1-port/lp1_se3d.py (zone_loops=False)."""
NAME = "no SE of our LP1 banks plays past its wave's end (wire reel, object banks, MG, stage change, fight)"
NEEDS = None
TAGS = ("lp1", "sound", "s223", "s104", "soundloop")
XFAIL = None

# lp1_se3d.py's positional banks as lp1_objsfx.cpp / lp1_doorsfx.cpp play them (one-shots in LP1: no loop points)
ONE_SHOTS = [("OM_860EP", 12), ("OM_8601P", 12), ("OM_8601P", 13), ("OM_8633P", 12), ("EF_SUITEKIP", 0),
             ("OM_8317P", 12), ("OM_8317P", 13), ("OM_860FP", 12), ("EF_WATERP", 22)]


def overruns(s, seq):
    out = []
    for e in s.events(seq) or []:
        if e.get("kind") == "sound_overrun":
            out.append("%s #%s %.1f s (wave %.2f s%s)" % (e.get("path"), e.get("request"), e.get("seconds") or 0,
                                                           e.get("expected") or 0, ", looping" if e.get("looping") else ""))
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    if s.read("soundloop.guard", default=-1) == -1:
        s.check("build has lp1_soundloop.cpp (door soundloop.*)", False)
        return
    s.write("soundloop.guard", 0)   # watch only (undone at the end)
    s.cleanups.append(lambda: s.call("write", "soundloop.guard", "1"))
    s.call("write", "soundloop.reset", "1")
    seq0 = s.event_seq()
    seen = []

    # 1. s223: the leader's wire pull at zone h2 (LP1 ACT 0x2500: WP_0000 13 at the pull, 14 = the reel loop at arrival)
    s.warp("lp1 104")
    s.warp("lp1 223")
    s.sleep(1.0)
    s.teleport(17855, 60, -49192)
    held = [v for _, v in s.sample(lambda: s.read("soundloop.held", default=0), 6.0, every=0.1)]
    s.number("wire_reel_held_max", max(held) if held else 0)
    s.check("the leader's pull held the reel loop WP_0000 14 (played with the leader as owner)", bool(held) and max(held) >= 1)
    s.sleep(3.0)
    s.check("the reel loop is let go once the leader is off the wire", s.read("soundloop.held", default=-1) == 0)
    a = overruns(s, seq0)
    seen += a
    s.check("s223 wire pull: no overrun", not a, overruns=a)

    # 2. every one-shot of the positional object banks, 2 m from you
    seq = s.event_seq()
    played = 0
    for bank, req in ONE_SHOTS:
        r = s.call("mission", "audio", "cue", "se3d", bank, req, "2")
        played += 1 if r.get("ok") else 0
        s.sleep(0.4)
    s.number("object_one_shots", played)
    s.sleep(6.0)   # the longest of them is 2.6 s (OM_860EP 12); + the 0.5 s margin, + slack
    a = overruns(s, seq)
    seen += a
    s.check("object banks (barrel, roof, rocks, doors, drips, water): every one-shot ends", not a, overruns=a)

    # 3. MG bursts (LP1 WP_0100 1 + WP_COMMON_00 0 per shot / hit)
    seq = s.event_seq()
    s.call("give", "mg")
    s.sleep(0.5)
    for _ in range(3):
        s.call("write", "dev.fire", "1")
        s.sleep(1.5)
        s.call("write", "dev.fire", "0")
        s.sleep(0.7)
    s.sleep(3.0)
    a = overruns(s, seq)
    seen += a
    s.check("MG bursts: no overrun", not a, overruns=a)

    # 4. a stage change while one of our sounds plays, then s104's opening fight (partners on)
    seq = s.event_seq()
    s.call("mission", "audio", "cue", "se3d", "OM_860EP", 12, "2")
    s.warp("lp1 104")
    s.call("cheat", "notarget", "off")
    s.sleep(12.0)
    a = overruns(s, seq)
    seen += a
    s.check("stage change + s104 fight: no overrun", not a, overruns=a)

    n = s.read("soundloop.overruns", default=-1)
    s.number("overruns", n)
    s.number("worst_past_end_s", round(s.read("soundloop.worst", default=0), 2), " s")
    s.number("active_at_end", s.read("soundloop.active", default=-1))
    lp2 = [e for e in (s.events(seq0) or []) if e.get("kind") == "sound_long_lp2"]
    s.number("lp2_voices_over_20s", len(lp2))   # LP2's own banks: logged, not judged here
    s.check("no SE of our LP1 banks played past its wave's end (soundloop.overruns 0)", n == 0, overruns=n,
            which=seen)
