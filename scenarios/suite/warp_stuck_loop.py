r"""Warp2 2026-12-03 (Turbo2's bench, LP2l 16:35:49): `warp lp1 223` from s111 went to "warp: loading s223" and never
finished while the game ran on at 119 fps; every later warp was "held: LP2 is still changing area (a scene switch is
pending)" and dropped after 120 s (trains 20261202-154834, 20261203-123409: the same chain, each time right after
s111_clear_skip).

Cause: s111's clear -> Action Report NEXT -> d11x00 -> LP1's InterMission 02 screen, which holds LP2's pause
(ui_ingame.cpp, 0x00F29700 = STA_PAUSE_NOW). The scenario's clean-up `write ui.intermission 0` answered "applied" but
closed only the door's TEST screen, so the pause stayed. sPlanetArea::vfunc_06 0x0083C610 skips sArea's update (where
the requested switch in sArea +0x3828 runs) while STA_PAUSE_NOW is set: the next warp's switch waited for ever.

The loop (WARP2_ROUNDS rounds, default 3), every warp must FINISH (door warp status done + you in the stage) in time:
  a. s111 -> s223 plain warps (x2)
  b. s111 clear -> report NEXT -> d11x00 skipped -> InterMission 02 up -> `ui.intermission 0` (the bench's clean-up)
     -> warp lp1 223  (odd rounds: the warp straight under the InterMission screen, no clean-up)
  c. s111 under LP2's own pause (door `dev time pause`) -> warp lp1 223 (the watchdog ends the pause after 2 s)
  d. s111 with our pause menu open (door ui.pause 1) -> warp lp1 223 (ui_ingame lets go of the pause for the switch)
After each: LP2 not paused, LP1's flow idle, no Action Report up, `warp status` stuck 0. Before the fix the first b. never finished (and
nothing after it did). Opt-in (tags warp, warploop, warpstuck); ~3 min a round."""
import os
import time

NAME = "warps always finish: s111 -> s223 plain, after the clear's InterMission screen (closed / still up), under LP2's pause"
NEEDS = None
TAGS = ("warp", "warploop", "warpstuck")
OPT_IN = True
XFAIL = None

LIMIT = 60.0   # a warp that hasn't finished by then is stuck (an LP1 stage load is < 10 s, 20 s on a busy PC)


def skip_demos(s, secs=10):
    t0 = time.time()
    while time.time() - t0 < secs:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif time.time() - t0 > 3:
            return
        s.sleep(0.5)


class Loop:
    def __init__(self, s):
        self.s, self.n, self.bad, self.times, self.stuck = s, 0, [], [], False

    def warp(self, where, what, paused_ok=False):
        s = self.s
        self.n += 1
        t0 = time.time()
        err = None
        try:
            s.warp(where, timeout=LIMIT, fresh=True)
        except Exception as e:   # ScenarioError: timeout / warp failed
            err = str(e)[:200]
        dt = round(time.time() - t0, 2)
        st = s.call("warp", "status")
        info = "state %s, pending %.1f s, paused %s, stuck %s, lp2 '%s', text '%s'" % (
            st.get("state"), float(st.get("pending_s", 0) or 0), st.get("paused"), st.get("stuck"), st.get("lp2"),
            str(st.get("text"))[:120])
        flow = s.read("lp1.flowbusy", -1)
        s.log("    %2d %-58s %s in %5.1f s; %s; flow busy %s" % (self.n, what, "FINISHED" if not err else "NEVER FINISHED",
                                                              dt, info, flow))
        if err:
            self.bad.append((self.n, what, err, info))
            self.stuck = True
            return False
        self.times.append(dt)
        if (st.get("paused") and not paused_ok) or flow == 1:
            self.bad.append((self.n, what, "arrived paused / flow still busy", info))
        s.sleep(0.5)   # the old stage's cleared state: the Action Report must not come back over the new stage
        rep = s.read("ui.report", 0)
        if rep:
            s.log("       the Action Report is up after the warp")
            self.bad.append((self.n, what, "Action Report up after the warp", info))
        skip_demos(s)
        return True

    def to_intermission(self):
        """s111: clear -> Action Report -> NEXT -> d11x00 (skipped) -> InterMission 02 up. False if it didn't come up."""
        s = self.s
        if not self.warp("lp1 111", "warp lp1 111 (for the clear)"):
            return False
        s.call("cheat", "god", "on")
        s.ok("mission", "clear")
        if not s.wait("ui.report", "==", 1, timeout=15).get("met"):
            s.log("       the Action Report didn't come up")
            return False
        s.sleep(2.0)   # an LP1 report takes input after 1.5 s
        s.ok("write", "ui.reportaction", 1)   # NEXT -> d11x00
        t0 = time.time()
        while time.time() - t0 < 40:
            d = s.call("mission", "demo", "status")
            if d.get("state") == "playing":
                s.sleep(1.0)
                s.call("mission", "demo", "skip")
                break
            s.sleep(0.3)
        w = s.wait("ui.intermission", "==", 2, timeout=20)
        if not w.get("met"):
            s.log("       InterMission 02 didn't come up (ui.intermission %s)" % s.read("ui.intermission", "?"))
            return False
        s.sleep(1.0)
        st = s.call("warp", "status")
        s.log("       InterMission 02 up, LP2 paused %s" % st.get("paused"))
        return True


def run(s):
    rounds = int(os.environ.get("WARP2_ROUNDS", "3"))
    # WARP2_LEGS: which legs and in which order (default "a,b,c,d"; "b_up" = b with the screen still up, "b_closed" = b
    # closed by the door; plain "b" alternates by round). A stuck build only runs its first stuck leg, so pick one.
    order = [x.strip() for x in os.environ.get("WARP2_LEGS", "a,b,c,d").split(",") if x.strip()]
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("write", "ui.intermission", 0))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    L = Loop(s)
    legs = {"plain": [0, 0], "im_closed": [0, 0], "im_up": [0, 0], "paused": [0, 0], "menu": [0, 0]}   # [finished, tried]

    def leg(name, ok):
        legs[name][1] += 1
        legs[name][0] += 1 if ok else 0
        return ok

    for r in range(rounds):
        for lg in order:
            if L.stuck:
                break
            if lg == "a":   # a. plain s111 -> s223
                for _ in range(2):
                    if L.stuck or not L.warp("lp1 111", "warp lp1 111"):
                        break
                    leg("plain", L.warp("lp1 223", "s111 -> s223 (plain)"))
            elif lg.startswith("b") and L.to_intermission():   # b. the bench's path
                if lg == "b_closed" or (lg == "b" and r % 2 == 0):
                    c = s.call("write", "ui.intermission", 0)
                    s.sleep(0.5)
                    s.log("       ui.intermission 0 -> %s; screen now %s, LP2 paused %s" % (
                        "applied" if c.get("ok") else c.get("error"), s.read("ui.intermission", "?"),
                        s.call("warp", "status").get("paused")))
                    leg("im_closed", L.warp("lp1 223", "s111 InterMission closed by the door -> s223"))
                else:
                    leg("im_up", L.warp("lp1 223", "s111 InterMission still up -> s223"))
            elif lg == "c" and L.warp("lp1 111", "warp lp1 111 (for the pause)"):   # c. under LP2's own pause
                p = s.call("dev", "time", "pause")
                s.sleep(1.0)
                s.log("       dev time pause -> %s; LP2 paused %s" % ("ok" if p.get("ok") else p.get("error"),
                                                                   s.call("warp", "status").get("paused")))
                leg("paused", L.warp("lp1 223", "s111 under LP2's pause -> s223"))
            elif lg == "d" and L.warp("lp1 111", "warp lp1 111 (for the pause menu)"):   # d. our pause menu open
                s.write("ui.pause", 1)
                s.sleep(1.0)
                s.log("       ui.pause 1; LP2 paused %s" % s.call("warp", "status").get("paused"))
                leg("menu", L.warp("lp1 223", "s111 with our pause menu open -> s223", paused_ok=True))   # the menu is still up there
                s.write("ui.pause", 0)

    tried = sum(v[1] for v in legs.values())
    done = sum(v[0] for v in legs.values())
    for k, (a, b) in legs.items():
        s.number("finished_" + k, a, "of %d" % b)
    s.number("warps_finished", done, "of %d s111 -> s223" % tried)
    st = s.call("warp", "status")
    s.number("watchdog_stuck_total", st.get("stuck_total", -1), "")     # loud STUCK checks (30 s) since the copy started
    s.number("watchdog_pause_rescues", st.get("pause_rescues", -1), "")  # pending switches freed from a pause (leg c)
    if L.times:
        s.number("warp_s_max", max(L.times), "s")
        s.number("warp_s_median", sorted(L.times)[len(L.times) // 2], "s")
    if any(x.startswith("b") for x in order):
        s.check("the bench's path ran (InterMission 02 after s111's clear, then a warp)", legs["im_closed"][1] + legs["im_up"][1] >= 1,
                legs=legs)
    s.check("every s111 -> s223 warp finished in %.0f s, none arrived paused / with LP1's flow still busy" % LIMIT,
            not L.bad and done == tried, bad=L.bad[:4], legs=legs)
