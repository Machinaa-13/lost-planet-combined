r"""Crash 2026-11-28: stage changes never corrupt memory (notes\engine\units-and-characters.md "Stage teardown: no
stale writes (Crash)"). Today's crashes at LP1 stage changes (uOm860e::dtor, releaseResource 0x00480000, cHitTree
node FUN_004b19d0 with 180.0 / 120.0, the sPlanetUnit thread, uModel draw of a fresh s223 VS weapon) were one bug:
lp1_vsmove.cpp wrote your old VS's turn speed / capsule back into the VS AFTER the stage change had freed it.

The loop: s104 <-> s223 <-> s111 warps, boarding the stage's VS before most of them (the crash path), a death in a VS
-> Retry, a door-spawned VS + first person -> same-stage reload (LP2p's path), and Mission 0's end -> report ->
InterMission 01 -> s104. With the door's free quarantine on (src\dev\quarantine.cpp: freed units held back, filled
with a pattern, any later write into one is a stale write), every step checks: 0 stale writes, the game still
answers, no new crash report. LiveUnit 2026-11-30: and the tracer's stale-pointer sweeps (automatic after each stage
change, with `quarantine sweep auto all`, plus one `quarantine sweep all` per step) find no raw pointer to a freed unit
in our DLLs (a LiveUnit / LiveRef holder is safe; words into a unit's middle are listed). ~30 stage loads, ~12 min.
Opt-in (tags crash, warploop)."""
import os
import time

NAME = "stage changes: s104 / s223 / s111 warps (in and out of VSs), death in a VS -> Retry, Mission 0 end -> s104: no stale writes, no crash"
NEEDS = None
TAGS = ("crash", "warploop")
OPT_IN = True
XFAIL = None
BAY_VS = (715, 2198, -55034)   # s223 bay uVs00 (s223_vs_pilot.py)


def crash_files(s):
    d = os.path.join(s.call("status").get("game_dir", ""), "crash")
    try:
        return set(f for f in os.listdir(d) if f.endswith(".txt"))
    except OSError:
        return set()


def skip(s, secs=14):
    t0 = time.time()
    while time.time() - t0 < secs:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif time.time() - t0 > 4:
            return
        s.sleep(0.5)


def board(s, cls, pick=lambda u: True):
    vs = [u for u in s.units("--class", cls, "--raw") if pick(u)]
    if not vs:
        return False
    V = vs[0]["pos"]
    s.call("write", "lp1.hintClose", 1)
    s.teleport(V[0], V[1] + 40, V[2] - 170, settle=1.5)
    s.call("write", "dev.keys", 128)
    s.sleep(0.4)
    s.call("write", "dev.keys", 0)
    t0 = time.time()
    while time.time() - t0 < 6:
        me = [u for u in s.units("--class", cls, "--raw") if u.get("you")]
        if me:
            s.sleep(1.0)
            return True
        s.sleep(0.3)
    return False


class Loop:
    def __init__(self, s):
        self.s, self.n, self.boarded, self.bad, self.seen = s, 0, 0, [], 0
        self.never, self.stuck, self.rescues = 0, 0, 0   # Warp2: warps that never finished; watchdog stuck checks / pause rescues in this run
        st = s.call("warp", "status")
        self.stuck0, self.rescues0 = int(st.get("stuck_total", 0) or 0), int(st.get("pause_rescues", 0) or 0)
        self.crash0 = crash_files(s)
        # LiveUnit 2026-11-30: the tracer's stale-pointer sweeps (automatic after each stage change, plus one
        # `quarantine sweep all` per step): raw holders = pointers in our DLLs' data into a freed unit that are not a
        # LiveUnit. Old builds (no "raw" field) are not judged.
        self.sweep_id, self.sweeps, self.raw, self.lu, self.inner, self.holders, self.inners = 0, 0, 0, 0, 0, {}, {}
        r = s.call("quarantine", "sweep", "recent")
        for sw in r.get("sweeps", []) or []:
            self.sweep_id = max(self.sweep_id, int(sw.get("id", 0) or 0))

    def sweep_check(self, what):
        s = self.s
        got = []
        r = s.call("quarantine", "sweep", "recent")
        for sw in r.get("sweeps", []) or []:
            if int(sw.get("id", 0) or 0) > self.sweep_id:
                got.append(sw)
        a = s.call("quarantine", "sweep", "all")
        if a.get("ok") and a.get("quarantine_on"):
            got.append(a)
        for sw in got:
            self.sweep_id = max(self.sweep_id, int(sw.get("id", 0) or 0))
            if "raw" not in sw:
                continue
            self.sweeps += 1
            for h in sw.get("holders", []) or []:
                if h.get("heap"):
                    continue
                if h.get("liveunit"):
                    self.lu += 1
                    continue
                off = int(h.get("offset", 0) or 0)
                if off:   # a word into a unit's middle (`sweep all`): an embedded object's pointer, or data that
                    self.inner += 1   # only looks like one (doubles, text, FILETIMEs): listed, not judged
                    key = h.get("where", "?").split(" (")[0]
                    if key not in self.inners:
                        self.inners[key] = "%s +0x%X" % (h.get("class", "?"), off)
                        s.log("       inner word: %s -> freed %s" % (key, self.inners[key]))
                    continue
                self.raw += 1
                key = h.get("where", "?").split(" (")[0]
                if key not in self.holders:
                    self.holders[key] = "%s +0x%X (%s, %s)" % (h.get("class", "?"), int(h.get("offset", 0) or 0), what, sw.get("why", ""))
                    s.log("       stale holder: %s -> freed %s" % (key, self.holders[key]))

    def step(self, what):
        s = self.s
        self.n += 1
        alive = s.call("ping").get("ok", False)
        # Crash4 2026-12-03: the door answers from its own thread even when the game thread is stuck (the LP1 warp
        # hangs: LP2's loop waiting in GetMessageW): the game is alive only if its frames go on
        if alive:
            f0 = s.read("time.frames", None)
            t0 = time.time()
            while time.time() - t0 < 8:
                s.sleep(0.5)
                f1 = s.read("time.frames", None)
                if f0 is None or f1 is None or f1 > f0:
                    break
            else:
                alive = False
                s.log("       no frame for 8 s after '%s' (frames stuck at %s; loop.phantoms %s)" % (what, f0, s.read("loop.phantoms", "?")))
        q = s.call("quarantine")
        new = sorted(crash_files(s) - self.crash0)
        hits = int(q.get("hits", 0) or 0) if q.get("ok") else 0
        lines = q.get("hit_lines", []) or []
        fresh_hits = lines[self.seen:]   # only the stale writes this stage change added
        self.seen = len(lines)
        s.log("    %2d %-46s alive %s, stale writes %d (total %d), held %d, new crash %s" % (self.n, what, alive, len(fresh_hits), hits, int(q.get("held_total", 0) or 0), new))
        for h in fresh_hits:
            s.log("       " + h)
        if alive:
            self.sweep_check(what)
        if not alive or new or fresh_hits:
            self.bad.append((self.n, what, alive, len(fresh_hits), new, fresh_hits[:3]))
            self.crash0 |= set(new)
        return alive and not new

    def warp(self, where, fresh=True):
        # Warp2 2026-12-03: a warp that never finishes (LP2's scene switch pending for ever: the InterMission screen's
        # pause over `warp lp1 223`, Turbo2's bench) is a failed step with the reason, not a scenario ERROR
        what = "warp " + where + (" (fresh)" if fresh else " (retry)")
        if not self.finish_warp(where, what, fresh):
            return False
        skip(self.s)
        return self.step(what)

    def finish_warp(self, where, what, fresh=True, timeout=90):
        s = self.s
        t0 = time.time()
        try:
            s.warp(where, fresh=fresh, timeout=timeout)
            err = None
        except Exception as e:
            err = str(e)[:160]
        st = s.call("warp", "status")
        self.stuck = max(self.stuck, int(st.get("stuck_total", st.get("stuck", 0)) or 0) - self.stuck0)
        self.rescues = int(st.get("pause_rescues", 0) or 0) - self.rescues0
        if err is None:
            return True
        self.n += 1
        info = "state %s, LP2 switch pending %.1f s, paused %s, watchdog stuck %s, '%s'" % (
            st.get("state"), float(st.get("pending_s", 0) or 0), st.get("paused"), st.get("stuck"), str(st.get("text"))[:100])
        s.log("    %2d %-46s NEVER FINISHED after %.0f s: %s (%s)" % (self.n, what, time.time() - t0, err, info))
        self.bad.append((self.n, what, "warp never finished", err, info))
        self.never += 1
        return False


def run(s):
    q = s.call("quarantine", "on")
    hooked = bool(q.get("ok") and q.get("hooked") and q.get("on"))
    s.number("quarantine_on", 1 if hooked else 0, "")   # off (old build / no [Dev] NoActivate): crashes only
    if not hooked:
        s.log("    quarantine not available (%s): checking crashes and the door only" % q.get("error", "not hooked"))
    s.cleanups.append(lambda: s.call("quarantine", "off"))
    if hooked and s.call("quarantine", "sweep", "auto", "all").get("ok"):   # LiveUnit: inner words too
        s.cleanups.append(lambda: s.call("quarantine", "sweep", "auto", "plain"))
    # Crash4 2026-12-03: the heap guard (src\dev\heapguard.cpp) checks every unit's joint array / cEfcMotSync for
    # overwritten vtables (the 0x80808080 crashes of 12-02 / 12-03) while the loop runs
    hg = s.call("heapguard", "on")
    hg_on = bool(hg.get("ok") and hg.get("on"))
    hg0 = int(hg.get("hits", 0) or 0) if hg_on else 0
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    L = Loop(s)
    ok = True
    # 1. warps between the Mission 0 / 1 stages, in and out of their VSs (8 rounds = 24 loads)
    for r in range(8):
        if not ok:
            break
        ok = L.warp("lp1 104")
        if ok and r % 4 != 3:
            L.boarded += board(s, "uVs05")
            s.call("write", "dev.keys", 1)   # walk the VS a little
            s.sleep(1.0)
            s.call("write", "dev.keys", 0)
        ok = ok and L.warp("lp1 223")
        if ok and r % 2 == 0:
            L.boarded += board(s, "uVs00", lambda u: abs(u["pos"][2] - BAY_VS[2]) < 100)
        ok = ok and L.warp("lp1 111")
        if ok and r % 2 == 1:
            L.boarded += board(s, "uVs04")
    # 1b. Fix2 2026-12-02: LP1 -> LP2 chapter -> LP1. An LP2 chapter now unloads the LP1 stage (lp1\mission.cpp: the
    # stages' onUnload hooks run on the LP2 chapter, after its load): out of a boarded VS into LP2 1-3, then back
    for back in ("lp1 223", "lp1 111"):
        if not ok:
            break
        ok = L.warp("lp1 104")
        if ok:
            L.boarded += board(s, "uVs05")
        if ok:
            seq = s.event_seq()
            s.warp("lp2 1 3", timeout=120)
            s.settle()
            ev = s.wait_event("lp1_stage_unloaded", since=seq, timeout=15)
            s.check("LP2 1-3 unloaded the LP1 stage (%s leg)" % back, ev.get("met"), ev=ev.get("event"))
            s.sleep(2.0)
            ok = L.step("warp lp2 1 3 (LP1 stage unloaded there)")
        ok = ok and L.warp(back)
    # 1c. Crash4 2026-12-03: the SE hooks run on LP2's move workers. lp1_soundloop's request table was changed from
    # several workers at once while the game thread searched / cleared it: the s111 hang of 2026-12-02 (a worker spinning
    # in std::map, the game thread in sMain::parallelFor). 4 threads hammer it for 3 s on an LP1 stage: the game keeps
    # answering and its frames keep coming (old builds: no soundloop.stress field, step skipped).
    if ok and s.call("read", "soundloop.stressCalls").get("ok"):
        f0 = s.read("time.frames", 0) or 0
        w = s.call("write", "soundloop.stress", 3)
        t0 = time.time()
        while time.time() - t0 < 15 and s.read("soundloop.stress", 0) == 1:
            s.sleep(0.5)
        calls = s.read("soundloop.stressCalls", 0) or 0
        f1 = s.read("time.frames", 0) or 0
        s.number("soundloop_stress_calls", calls, "")
        s.check("SE-hook worker race: 4 threads x 3 s of requests while the game thread searches (no hang, frames go on)",
                bool(w.get("ok")) and calls > 10000 and s.read("soundloop.stress", 1) == 0 and (not f0 or f1 > f0),
                calls=calls, frames=[f0, f1])
        ok = L.step("SE-hook race stress (soundloop.stress 3)")
    # 2. a death in the VS -> MISSION FAILED -> Retry (the same stage reloads with you out of it)
    if ok:
        s.ini("LP1Test.Lp1Continue", 1)
        ok = L.warp("lp1 104")
        if ok and board(s, "uVs05"):
            L.boarded += 1
            s.call("cheat", "god", "off")
            s.call("mission", "die")
            w = s.wait("ui.lp1continue", "==", 2, timeout=20)
            if w.get("ok"):
                s.call("write", "ui.lp1continue", 1)
                s.wait("ui.lp1continue", "==", 0, timeout=45)
            s.call("cheat", "god", "on")
            s.sleep(2.0)
            ok = L.step("death in the VS -> Retry")
    # 3. LP2p's path: a door-spawned VS, first person, boarded, then the same stage reloaded
    if ok:
        p = None
        for _ in range(21):   # LiveUnit 2026-11-30: a frame stall on a busy PC (trains) hides the player for a moment
            pl = s.call("read", "player")
            if pl.get("available") and pl.get("pos"):
                p = pl["pos"]
                break
            s.sleep(0.25)
        if p is None:
            p = s.pos()
        s.write("feel.firstPerson", 1)
        s.call("spawn", "uVs05", p[0] - 400, p[1], p[2] + 100)
        s.sleep(1.0)
        L.boarded += board(s, "uVs05", lambda u: abs(u["pos"][0] - (p[0] - 400)) < 300)
        s.write("feel.firstPerson", 0)
        ok = L.warp("lp1 104", fresh=False)
        ok = ok and L.warp("lp1 104")
    # 4. Mission 0's end: clear -> Action Report -> NEXT -> d22x02 / d70000 -> InterMission 01 -> START -> s104
    if ok:
        ok = L.warp("lp1 223")
        if ok:
            L.boarded += board(s, "uVs00", lambda u: abs(u["pos"][2] - BAY_VS[2]) < 100)
            s.call("mission", "clear")
            if s.wait("ui.report", "==", 1, timeout=15).get("met"):
                s.sleep(2.0)
                s.call("write", "ui.reportaction", 1)
                t0 = time.time()
                while time.time() - t0 < 60 and s.read("ui.intermission", 0) != 1:
                    d = s.call("mission", "demo", "status")
                    if d.get("state") == "playing":
                        s.call("mission", "demo", "skip")
                    s.sleep(0.5)
                s.call("write", "ui.intermissiontyped", 1)
                s.sleep(1.0)
                seq = s.event_seq()
                s.call("write", "ui.intermissionstart", 1)
                ev = s.wait_event("lp1_stage_loaded", since=seq, timeout=40)
                s.check("Mission 0 end -> InterMission 01 -> s104", ev.get("ok") and ev.get("event", {}).get("stage") == "s104",
                        event=ev.get("event"))
                s.sleep(4.0)
                ok = L.step("Mission 0 end -> InterMission -> s104")
            else:
                s.check("Mission 0 end: the Action Report came up", False)
    # 4b. Warp2 2026-12-03 (Turbo2's bench, LP2l): s111's clear -> report NEXT -> d11x00 -> InterMission 02, closed by
    # `ui.intermission 0` (s111_clear_skip's clean-up) and then `warp lp1 223`: the warp sat "loading" for ever under
    # the screen's pause. Now the door closes the real screen, a warp ends LP1's flow, our pause is never held over a
    # pending switch and the warp watchdog ends any other pause after 2 s.
    if ok:
        ok = L.warp("lp1 111")
        if ok:
            s.call("mission", "clear")
            if s.wait("ui.report", "==", 1, timeout=15).get("met"):
                s.sleep(2.0)
                s.call("write", "ui.reportaction", 1)
                t0 = time.time()
                while time.time() - t0 < 60 and s.read("ui.intermission", 0) != 2:
                    d = s.call("mission", "demo", "status")
                    if d.get("state") == "playing":
                        s.call("mission", "demo", "skip")
                    s.sleep(0.5)
                up = s.read("ui.intermission", 0)
                s.check("s111 end -> InterMission 02 up", up == 2, ui_intermission=up)
                s.call("write", "ui.intermission", 0)
                s.sleep(0.5)
                s.check("door ui.intermission 0 closes the real InterMission screen (and its pause)",
                        s.read("ui.intermission", 0) == 0 and not s.call("warp", "status").get("paused"),
                        ui_intermission=s.read("ui.intermission", 0), paused=s.call("warp", "status").get("paused"))
                ok = L.warp("lp1 223")
                s.check("no Action Report over s223 after the s111 clear's screen was closed", not s.read("ui.report", 0))
            else:
                s.check("s111 end: the Action Report came up", False)
    # 5. one more stage change after it all (a stale write shows at the NEXT teardown too)
    if ok:
        ok = L.warp("lp1 111")
    s.number("stage_changes", L.n, "")
    s.number("stale_sweeps", L.sweeps, "")
    s.number("stale_holders_raw", L.raw, "")
    s.number("stale_holders_liveunit", L.lu, "")
    s.number("stale_inner_words", L.inner, "")   # `sweep all` words into a freed unit's middle (listed, not judged)
    if L.sweeps:
        s.check("0 raw pointers to a freed unit in our DLLs after every stage change (tracer sweeps, LiveUnit = safe)",
                L.raw == 0, holders=["%s -> %s" % kv for kv in sorted(L.holders.items())])   # Squad7 2026-12-24: all, not 20
    if hg_on:   # old builds: no heapguard command, not judged
        hg = s.call("heapguard")
        hits = int(hg.get("hits", 0) or 0) - hg0
        s.number("heapguard_scans", int(hg.get("scans", 0) or 0), "")
        s.number("heapguard_hits", hits, "")
        s.check("heap guard: no joint array / cEfcMotSync overwritten during the loop", hits == 0,
                lines=(hg.get("lines") or [])[:4])
    s.number("loop_phantoms", s.read("loop.phantoms", -1), "")   # Crash4: stalls LP2's own loop would have had
    s.number("vs_boarded", L.boarded, "")
    s.number("warps_never_finished", L.never, "")   # Warp2
    s.number("warp_watchdog_stuck", L.stuck, "")
    s.number("warp_pause_rescues", L.rescues, "")   # a pause (not ours) the watchdog ended under a pending switch
    s.check("every warp finished (no scene switch pending for ever; warp watchdog never found one stuck)",
            L.never == 0 and L.stuck == 0, never=L.never, stuck=L.stuck)
    s.check("the VSs were boarded (the crash path ran)", L.boarded >= 8, boarded=L.boarded)
    s.check("about 30 stage changes ran", L.n >= 28, steps=L.n)
    s.check("no stale write into a freed unit, no crash, the game answers after every stage change", not L.bad and ok,
            bad=L.bad[:4])
