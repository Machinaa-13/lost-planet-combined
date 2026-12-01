r"""Tracer 2026-11-29: "who started this" for sounds / effects and the stale-pointer sweep (src\dev\tracer.cpp,
notes\door.md "Who started this (Tracer)").

1. s104, you walk: door `who MT_FOOT_BOOTS:*` names our lp1_unitsfx.cpp (PlayAt, called from hkFootSe on LP2's foot
   contact) as the starter of an LP1 footstep, and the event sound_started carries that `by`.
2. LP2's own sounds on an LP2 area (aArea_1_01: the area BGM stream, object / unit SEs) are named as started by LP2
   code (an exe frame), not by our DLL. (LP1 stages drop most LP2 unit banks since Sound6 / Sound10.)
3. Effects: the foot snow puffs are named as started by lp1_fx.cpp, LP2's effects by exe frames.
4. Sweep: with the free quarantine on, a unit pointer planted in our DLL's .data (door `quarantine sweep plant`) is
   reported by the sweep the tracer runs after the next stage change (dinput8.dll .data g_tracerPlanted -> freed
   uVs05), and the LiveUnit planted next to it reports itself as safe (get() is null).
5. watch --if / --stack: a recording of LP2's motion SE 0x00834760 keeps only the calls whose arg0 is an HM_ bank.
Needs a test copy ([Dev] Door=1 + NoActivate=1: the tracer is hooked there); our PDB is copied next to the DLL by
install_build.ps1 or, failing that, by the tracer itself from the build folder named in the DLL."""
NAME = "who started it: LP1 footstep -> lp1_unitsfx, LP2 sound -> LP2 code, effects; the stale sweep flags a planted pointer"
NEEDS = None
TAGS = ("tracer",)
XFAIL = None


def walk(s, secs):
    s.call("write", "dev.keys", 1)
    s.sleep(secs)
    s.call("write", "dev.keys", 0)


def run(s):
    st = s.call("who", "stats")
    if not st.get("ok") or not st.get("on"):
        s.check("the tracer is on in this copy (door who stats)", False, answer=st)
        return
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.call("who", "events", "on")
    s.cleanups.append(lambda: s.call("who", "events", "off"))

    # 1 + 2: walk on s104
    s.warp("lp1 104")
    s.sleep(2.0)
    seq = s.event_seq()
    walk(s, 4.0)
    s.sleep(0.5)
    foot = s.call("who", "MT_FOOT_BOOTS:*").get("matches", [])
    by_foot = [m.get("by", "") for m in foot]
    s.log("    MT_FOOT_BOOTS starts: %d; by %s" % (len(foot), sorted(set(by_foot))[:3]))
    if foot:
        s.log("    chain: " + " <- ".join(foot[0].get("chain", [])[:6]))
    s.number("lp1_footsteps_seen", len(foot))
    s.check("an LP1 footstep (MT_FOOT_BOOTS) was started while walking", len(foot) > 0)
    s.check("who names lp1_unitsfx.cpp as the starter of the LP1 footstep",
            bool(foot) and all("lp1_unitsfx.cpp" in b for b in by_foot), by=sorted(set(by_foot)))
    ev = s.wait_event("sound_started", since=seq, timeout=5, by="*lp1_unitsfx*")
    s.check("event sound_started carries by = lp1_unitsfx", bool(ev.get("ok")), event=ev.get("event"))

    # 2: LP2's own sounds on an LP2 area (LP1 stages drop most LP2 unit banks: Sound6 / Sound10)
    seq0 = int((s.call("who", "last", 1).get("matches") or [{}])[0].get("seq", 0) or 0)
    s.warp("lp2 1 1")
    s.sleep(3.0)
    walk(s, 2.0)
    s.sleep(0.5)
    lp2 = [m for m in s.call("who", "last", 100).get("matches", [])
           if int(m.get("seq", 0) or 0) > seq0 and not m.get("path", "").lower().startswith("lpc")]
    lp2_by = sorted(set(m.get("by", "") for m in lp2))
    s.log("    LP2 sound starts on aArea_1_01: %d (%s); by %s" % (
        len(lp2), sorted(set(m["path"].split(chr(92))[-1] for m in lp2))[:4], lp2_by[:3]))
    s.number("lp2_sounds_seen", len(lp2))
    s.check("LP2's own sounds (SE or the area stream) were started on the LP2 area", len(lp2) > 0)
    s.check("who names LP2 code (an exe frame) as the starter of LP2's sounds, not our DLL",
            bool(lp2) and all(b.startswith("0x") and "dinput8" not in b for b in lp2_by), by=lp2_by[:6])
    s.warp("lp1 104")
    s.sleep(2.0)

    # a voice playing now -> its starter (`who <voice address>` path through `who voices`)
    voices = s.call("who", "voices").get("voices", [])
    bound = [v for v in voices if isinstance(v.get("started"), dict)]
    s.number("voices_playing", len(voices))
    s.number("voices_with_starter", len(bound))

    # 3: effects
    fx = s.call("who", "last", 40, "fx").get("matches", [])
    fx_by = sorted(set(m.get("by", "") for m in fx))
    s.log("    effect starts: %d; by %s" % (len(fx), fx_by[:4]))
    s.number("effects_seen", len(fx))
    s.check("effects were recorded with a starter", bool(fx) and all(m.get("by") for m in fx))
    s.check("the foot snow effects are named as started by lp1_fx.cpp",
            any("lp1_fx.cpp" in m.get("by", "") for m in fx), by=fx_by[:6])

    # 5: watch --if / --stack
    s.call("write", "dev.keys", 1)
    w = s.call("watch", "0x00834760", 3, "--if", "arg0~hm_", "--stack", 3)
    s.call("write", "dev.keys", 0)
    calls = int(w.get("calls", 0) or 0)
    matched = int(w.get("matched", 0) or 0)
    first = (w.get("first_calls") or [{}])[0]
    s.log("    watch 0x00834760 --if arg0~hm_: %d calls, %d matched, stack %s" % (calls, matched, first.get("stack")))
    s.check("watch --if / --stack answers (matched <= calls, a stack on the recorded calls)",
            bool(w.get("ok")) and w.get("if") == "arg0~hm_" and matched <= calls and (matched == 0 or bool(first.get("stack"))),
            answer={k: w.get(k) for k in ("ok", "error", "calls", "matched", "if")})

    # 4: the stale-pointer sweep (on s104: its VS)
    if (s.lp1_where()[0] or "") != "s104":
        s.warp("lp1 104")
        s.sleep(2.0)
    q = s.call("quarantine", "on")
    if not (q.get("ok") and q.get("hooked")):
        s.check("the free quarantine is available (test copy)", False, answer=q)
        return
    s.cleanups.append(lambda: s.call("quarantine", "off"))
    s.cleanups.append(lambda: s.call("quarantine", "sweep", "unplant"))
    s.sleep(1.0)   # the quarantine learns which blocks are units from its own scan of the move lines (every 0.25 s)
    vs = s.units("--class", "uVs05")
    target = vs[0]["ref"] if vs else (s.units("--kind", "O", "--limit", 1) or [{}])[0].get("ref")
    p = s.call("quarantine", "sweep", "plant", target)
    s.log("    planted %s (%s) in %s" % (p.get("planted"), p.get("class"), p.get("holder")))
    s.check("planted a unit pointer of this stage", bool(p.get("ok")), answer=p)
    n0 = int(s.call("quarantine", "sweep", "recent").get("count", 0) or 0)
    s.warp("lp1 223")
    # the tracer sweeps on its own after each burst of frees (0.3 s quiet); the VS can go a few seconds after the load
    for _ in range(24):
        sweeps = [w for w in s.call("quarantine", "sweep", "recent").get("sweeps", []) or []
                  if int(w.get("id", 0) or 0) > n0 and str(w.get("why", "")).startswith("stage change")]
        holders = [h for w in sweeps for h in (w.get("holders") or [])]
        mine = [h for h in holders if h.get("holder") == p.get("holder")]   # the raw pointer's own address
        live = [h for h in holders if h.get("liveunit") and h.get("value") == p.get("planted")]
        if mine:
            break
        s.sleep(0.5)
    seen = set()
    for h in holders:
        if h.get("where") not in seen and len(seen) < 16:
            seen.add(h.get("where"))
            s.log("      " + h.get("text", ""))
    s.number("sweeps_after_warp", len(sweeps))
    s.number("sweep_hits", float(sum(float(w.get("hits", 0) or 0) for w in sweeps)))
    s.number("sweep_ms_max", float(max([float(w.get("ms", 0) or 0) for w in sweeps] or [0])), "ms")
    s.number("sweep_held_blocks_max", float(max([float(w.get("held", 0) or 0) for w in sweeps] or [0])))
    s.check("the tracer swept after the stage change", bool(sweeps), sweeps=[(w.get("id"), w.get("held"), w.get("hits")) for w in sweeps])
    sw = sweeps[-1] if sweeps else {}
    s.check("the sweep names the planted raw pointer (dinput8.dll .data g_tracerPlanted -> the freed unit)",
            bool(mine) and mine[0].get("class") == p.get("class") and not mine[0].get("liveunit"),
            hit=mine[0].get("text") if mine else None)
    s.check("the sweep names the holder by symbol (our PDB: g_tracerPlanted)", bool(mine) and "g_tracerPlanted" in mine[0].get("where", ""),
            where=mine[0].get("where") if mine else None)
    s.check("the LiveUnit next to it is reported as safe and get() is null",
            bool(live) and live[0].get("liveunit") and (sw.get("planted") or {}).get("liveunit_get") is None,
            hit=live[0].get("text") if live else None, planted=sw.get("planted"))

    st = s.call("who", "stats")
    for k in ("sounds", "effects"):
        s.number("%s_us_per_call" % k, float((st.get(k) or {}).get("us_per_call", 0) or 0), "us")
        s.number("%s_recorded" % k, float((st.get(k) or {}).get("recorded", 0) or 0))
