"""KEEP WEAPONS with a real host and guest (coopdoor, 2026-12-23): the first use of the coop door.

    python work\\xlive\\tools\\coop_keep_weapons.py --host LP2x --guest LP2y --rule On|Off [--json out.json]

Needs the pair up and fresh in s111 (coop_pair.py up --lp1 111). The host's [Rules] KeepWeapons = --rule, the guest's
own LPC.ini says the opposite (the host's rule has to win). Then:
  1. the guest reads the host's rule (teng.fromHost, lp1.loadoutKeep)
  2. the guest takes s111's energy gun (does the host's world still show the pickup?)
  3. the guest dies and respawns in the session (co-op: LP2's respawn, no MISSION FAILED): its mission-start set
  4. the host clears Mission 1 (door "mission clear"): does the guest see the clear / the Action Report?
  5. the host goes on as a player (NEXT LEVEL, closing demo skipped, START MISSION) into s102: does the guest follow?
  6. if not, the guest's own Mission 2 start (its own clear flow): what happens to its session; if it is still in
     s102 then, its set (On: what it carried out of Mission 1; Off: LP1's set)
"finding" checks record what happened without failing. Prints every check and a JSON summary; changes to the copies' LPC.ini are put back at the end.
"""
import argparse
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WT = os.path.normpath(os.path.join(HERE, "..", ".."))          # this worktree
sys.path.insert(0, os.path.join(WT, "scenarios"))
sys.path.insert(0, os.path.join(WT, "scenarios", "suite"))
import lib  # noqa: E402
import roar6_keep_weapons as K  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "coopdoor")
RESULTS = []


def say(s):
    print(f"[{time.strftime('%H:%M:%S')}] {s}", flush=True)


def check(name, ok, **info):
    RESULTS.append({"name": name, "ok": bool(ok), **info})
    say(f"{'ok  ' if ok else 'FAIL'} {name} {json.dumps(info) if info else ''}")
    return ok


def stage(s):
    try:
        m = s.call("mission", "status")
        return m.get("stage"), m.get("cleared")
    except Exception as e:   # noqa: BLE001
        return f"? {e}", None


def skip_flow(s, timeout=150):
    """the Action Report's NEXT LEVEL, closing demos skipped, the InterMission's START MISSION (as a player)"""
    s.wait("ui.report", "==", 1, timeout=20)
    s.sleep(2.0)
    s.ok("write", "ui.reportaction", 1)
    t0 = time.time()
    while time.time() - t0 < timeout and (s.read("ui.intermission") or 0) != 2:
        d = s.call("mission", "demo", "status")
        if d.get("state") == "playing" and d.get("demo"):
            s.sleep(1.0)
            s.call("mission", "demo", "skip")
        s.sleep(0.25)
    s.wait("ui.intermission", "==", 2, timeout=30)
    s.sleep(1.0)
    s.ok("write", "ui.intermissionstart", 1)


def wait_stage(s, want, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st, _ = stage(s)
        if st == want and s.read("lp1.loadoutApplied") == 1:
            return True
        time.sleep(0.5)
    return False


def lp1_set(sl):
    return (sl[0][1] == K.VT_WP30 and (K.by_model(sl, 0x30) or (0, 0, 0))[2] == 300
            and (K.by_model(sl, 0x15) or (0, 0, 0))[2] == 10 and all(v != K.VT_WP03 for _, v, *_r in sl))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--guest", required=True)
    ap.add_argument("--rule", choices=["On", "Off"], required=True)
    ap.add_argument("--json", default="")
    a = ap.parse_args()
    H, G = lib.S(a.host, AGENT, log=say), lib.S(a.guest, AGENT, log=say)
    on = a.rule == "On"
    other = "Off" if on else "On"
    H.ini("Rules.KeepWeapons", a.rule)
    H.ini("Rules.Loadout", "Game")
    G.ini("Rules.KeepWeapons", other)
    G.ini("Rules.Loadout", "Game")
    for s in (H, G):
        s.cleanups.append(lambda s=s: s.call("cheat", "notarget", "off"))
        s.cleanups.append(lambda s=s: s.call("cheat", "god", "off"))
    try:
        run(H, G, on)
    except Exception as e:   # noqa: BLE001
        check("ran to the end", False, error=str(e))
    finally:
        H.finish()
        G.finish()
    out = {"rule": a.rule, "host": a.host, "guest": a.guest, "checks": RESULTS,
           "pass": all(r["ok"] for r in RESULTS if not r.get("finding"))}
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    say(f"{'PASS' if out['pass'] else 'FAIL'}: {sum(r['ok'] for r in RESULTS)}/{len(RESULTS)} checks")
    return 0 if out["pass"] else 1


def guest_respawn(G, tag):
    """the guest dies in a real co-op session: LP2's respawn (LP1's MISSION FAILED is solo only)"""
    n0 = G.read("lp1.loadoutRespawns") or 0
    G.write("cheat.god", 0)
    G.ok("mission", "die")
    t, resp, failed = time.time(), False, False
    while time.time() - t < 60:
        failed |= (G.read("ui.lp1continue") or 0) != 0
        if (G.read("lp1.loadoutRespawns") or 0) > n0 and G.read("lp1.loadoutApplied") == 1:
            resp = True
            break
        time.sleep(0.5)
    G.write("cheat.god", 1)
    check(f"{tag}: guest death: no MISSION FAILED screen (co-op)", not failed)
    check(f"{tag}: guest death: LP2's respawn, the loadout's respawn set applied", resp, seconds=round(time.time() - t, 1))
    G.sleep(1.0)
    return K.slots(G)


def run(H, G, on):
    rule = "On" if on else "Off"
    want = 1 if on else 0
    t0, keep = time.time(), None
    while time.time() - t0 < 3:
        keep = G.read("lp1.loadoutKeep")
        if keep == want:
            break
        time.sleep(0.2)
    check("guest: the rules come from the session host", G.read("teng.fromHost") == 1)
    check(f"guest: KEEP WEAPONS reads the host's {rule} (own LPC.ini says the opposite)", keep == want, read=keep,
          seconds=round(time.time() - t0, 1))
    for s in (H, G):
        s.ok("cheat", "god", "on")
        s.ok("cheat", "notarget", "on")
    host_guns = lambda: len([w for w in H.call("units", "--class", "uWp03", "--raw").get("units", [])  # noqa: E731
                             if abs(w["pos"][0] - K.GUN[0]) < 150 and abs(w["pos"][2] - K.GUN[2]) < 150])
    start_set = K.show(K.slots(G))
    before = host_guns()
    check("guest: takes s111's energy gun", K.take_gun(G) != 0)
    out = K.slots(G)
    H.sleep(1.0)
    check("finding: the host's world after the guest took the gun", True, finding=True, host_guns_before=before,
          host_guns_after=host_guns())

    # Mission 1, in the session: the guest dies and respawns (both rules: the mission's start set, LP1's)
    sl = guest_respawn(G, "Mission 1")
    check("Mission 1: after the respawn the guest has its mission-start set (LP1's s111 set)", K.show(sl) == start_set,
          start=start_set, now=K.show(sl))
    check("Mission 1: still in the session after the respawn (2 members both sides)",
          G.call("coop", "status").get("members") == 2 and H.call("coop", "status").get("members") == 2)
    G.call("give", "uWp03", "hand")   # carry an energy gun out of Mission 1 again (the respawn reset it)
    G.sleep(1.5)
    out = K.slots(G)

    # the host clears Mission 1
    seq = G.event_seq()
    H.ok("mission", "clear")
    H.sleep(4.0)
    gst, gcleared = stage(G)
    check("finding: the guest sees the host's clear", True, finding=True, guest_cleared=gcleared,
          guest_report=G.read("ui.report"),
          guest_clear_events=len(G.call("events", "--since", str(seq), "--kind", "lp1_clear").get("events", [])))
    # NamesE (code reading): area sync phases, "I am there" 0x00FF9C40, "is everyone there" 0x00FF9CD0, clear 0x00FF9C20.
    # Watch them on both copies across the host's Mission 2 start, to see whether that's what holds the host's spawn.
    import threading
    import door as D
    seen = {}

    def watch(s, addr):
        try:
            r = D.call("watch", addr, "170", "args=2", instance=s.copy, agent=AGENT, timeout=200)
        except Exception as e:   # noqa: BLE001
            r = {"error": str(e)}
        seen[f"{s.copy} {addr}"] = {k: r.get(k) for k in ("calls", "per_second", "distinct_arg_tuples", "callers",
                                                          "first_calls", "error") if k in r}
    ws = [threading.Thread(target=watch, args=(s, a), daemon=True) for s in (H, G)
          for a in ("0x00FF9C40", "0x00FF9CD0", "0x00FF9C20")]
    for w in ws:
        w.start()
    skip_flow(H)
    t_next = time.time()
    host_in = wait_stage(H, "s102", 200)
    check("finding: the host's Mission 2 start (s102 loaded, player spawned)", True, finding=True, started=host_in,
          seconds=round(time.time() - t_next, 1))
    for w in ws:
        w.join(60)
    check("finding: area sync calls across the host's Mission 2 start", True, finding=True, watches=seen)
    followed = stage(G)[0] == "s102"
    check("finding: the guest follows the host into Mission 2", True, finding=True, followed=followed,
          guest_stage=stage(G)[0], guest_scene=G.call("warp", "status").get("scene"),
          guest_members=G.call("coop", "status").get("members"), host_members=H.call("coop", "status").get("members"))
    if followed:
        return
    # the guest's own Mission 2 start (no sync: its own flow), to see what happens to its session
    G.ok("mission", "clear")
    skip_flow(G)
    t, scene = time.time(), ""
    while time.time() - t < 200:
        scene = G.call("warp", "status").get("scene") or ""
        if scene == "aError" or (stage(G)[0] == "s102" and G.read("lp1.loadoutApplied", 0) == 1):
            break
        time.sleep(0.5)
    st = G.call("coop", "status")
    check("finding: the guest's own Mission 2 start", True, finding=True, scene=scene, stage=stage(G)[0],
          last_alert=st.get("last_alert"), guest_members=st.get("members"),
          host_members=H.call("coop", "status").get("members"), seconds=round(time.time() - t, 1))
    if scene == "aError" or stage(G)[0] != "s102":
        return
    G.ok("cheat", "god", "on")
    G.ok("cheat", "notarget", "on")
    sl = K.slots(G)
    if on:
        check("On: the guest's energy gun in hand in Mission 2", sl[0][1] == K.VT_WP03, out=K.show(out), now=K.show(sl))
    else:
        check("Off: the guest starts Mission 2 with LP1's set", lp1_set(sl), slots=K.show(sl))

if __name__ == "__main__":
    sys.exit(main())
