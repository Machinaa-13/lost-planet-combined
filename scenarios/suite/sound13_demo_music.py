r"""Sound13 2026-12-09 (parity m01-CS17, cut-scene sound timing). LP1 stops the stage track outright as a puppet demo's
soundtrack is requested (s223 d22x01: BGM00006 'fade frames 0 stop 1' 0.05 s before the d22x01 request, 3 of 3 LP1
refs in work\scratch\missiondiff\lp1ref\s223). Ours faded the stage music over 0.3 s before the demo's preload, so the
music was gone ~0.8 s before the soundtrack (Parity7 tour: fade at +145.88 s, soundtrack at +146.67 s). Now
lp1_demo.cpp StartScheduler stops it right before the soundtrack request. Checks: the stage music plays, d22x01 starts,
the stop ('music: stop') comes <= 0.25 s before the soundtrack's request and the stage stream ends within 0.4 s of it."""

NAME = "audio: a cut-scene's soundtrack replaces the stage music without a gap (LP1: stop at the soundtrack request)"
NEEDS = None
TAGS = ("audio", "sound", "lp1", "s223", "sound13", "demo")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223")
    seq0 = s.event_seq()
    s.sleep(6.0)   # the stage track (music zone 0 at the start yard)
    seq = s.event_seq()
    r = s.call("mission", "demo", "play", "d22x01")
    s.cleanups.append(lambda: s.call("mission", "demo", "skip"))
    s.check("d22x01 starts", bool(r.get("ok")), error=r.get("error"))
    if not r.get("ok"):
        return
    t_stop = t_req = t_end = None
    for _ in range(40):
        s.sleep(0.25)
        for e in s.events(seq) or []:
            k, txt, path = e.get("kind"), str(e.get("text") or ""), str(e.get("path") or "")
            if k == "lp1_audio" and txt.startswith("music: stop") and t_stop is None:
                t_stop = e.get("t")
            if k == "cue_stream" and "lpc\\demo\\d22x01" in path and t_req is None:
                t_req = e.get("t")
            if k == "cue_stream_end" and path == "lpc\\s223\\sound\\bgm" and t_end is None:
                t_end = e.get("t")
        if t_req is not None and t_end is not None:
            break
    playing = any(e.get("kind") == "cue_stream" and str(e.get("path")) == "lpc\\s223\\sound\\bgm"
                  for e in (s.events(seq0) or []))
    s.check("the stage music was playing before the cut-scene", playing or t_end is not None)
    s.check("the soundtrack d22x01 plays", t_req is not None)
    if t_req is None:
        return
    s.number("stop_before_soundtrack_s", round(t_req - t_stop, 3) if t_stop is not None else -1)
    s.number("music_end_vs_soundtrack_s", round(t_end - t_req, 3) if t_end is not None else -1)
    s.check("the stage music stops right before the soundtrack (<= 0.25 s, LP1 0.05 s)",
            t_stop is not None and 0 <= t_req - t_stop <= 0.25, stop=t_stop, soundtrack=t_req)
    s.check("the stage stream ends within 0.4 s of the soundtrack's request (no silent gap)",
            t_end is not None and abs(t_end - t_req) <= 0.4, end=t_end, soundtrack=t_req)
    s.call("mission", "demo", "skip")
