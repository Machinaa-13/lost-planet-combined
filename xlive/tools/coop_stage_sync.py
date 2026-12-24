"""Co-op step 1 (CoopSync, 2026-12-23): the host's stage changes take the guest along.

    python work\\xlive\\tools\\coop_stage_sync.py --host LP2x --guest LP2y [--json out.json]

Needs a coop_pair session started in s223 with the guest following the host's tables:
    coop_pair.py up --host LP2x --guest LP2y --name <claimant> --lp1 223 --guest-follows
Then, all by the host (door), the guest only watched:
  1. the guest got the host's stage in the lobby (its tables = the host's s223)
  2. mission to mission: the host clears Mission 0 and goes on (NEXT LEVEL, closing demos skipped, START MISSION):
     both load s104, the spawn wait is short, both are in Mission 1
  3. inside a mission: the host fires s104's jump zone h0: both load s111 (the guest arrives at the jump's point)
  4. the guest tries a warp of its own: refused with a message, still in the session
  5. mission to mission again: Mission 1 cleared, on to Mission 2: both in s102
Step 2 (mission end): each host clear opens the guest's own Action Report; the host's next mission closes it.
Every stage: both copies on the same stage and mission, 2 members on both sides, the host's area-start wait.
"""
import argparse
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(WT, "scenarios"))
import lib  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "coopsync")
RESULTS = []


def say(s):
    print(f"[{time.strftime('%H:%M:%S')}] {s}", flush=True)


def check(name, ok, **info):
    RESULTS.append({"name": name, "ok": bool(ok), **info})
    say(f"{'ok  ' if ok else 'FAIL'} {name} {json.dumps(info) if info else ''}")
    return ok


def mstat(s):
    try:
        m = s.call("mission", "status")
        return m.get("stage"), m.get("mission")
    except Exception as e:   # noqa: BLE001
        return f"? {e}", None


def sync(s):
    try:
        return s.call("coop", "sync")
    except Exception as e:   # noqa: BLE001
        return {"error": str(e)}


def skip_demo(s, timeout=20):
    t0 = time.time()
    while time.time() - t0 < timeout:
        d = s.call("mission", "demo", "status")
        if d.get("state") != "playing":
            return
        s.call("mission", "demo", "skip")
        s.sleep(1.0)


def clear(s):
    """the mission's clear (flag 15/31), once the stage has settled: right after the start (0.9 s) LP1's opening resets
    the mission flags and the clear is lost (seen 2026-12-23). Tries twice."""
    t0 = time.time()
    while time.time() - t0 < 60 and s.read("lp1.loadoutApplied", 0) != 1:
        time.sleep(0.5)
    s.sleep(5.0)
    skip_demo(s)   # a playing LP1 demo holds the report back (Mission 0 opens with d22x00, 289 s)
    for _ in range(2):
        s.ok("mission", "clear")
        t1 = time.time()
        while time.time() - t1 < 20:
            if (s.read("ui.report") or 0) == 1:
                return True
            time.sleep(0.25)
    return False


def skip_flow(s, guest=None, timeout=150):
    """the mission's clear, the Action Report's NEXT LEVEL, closing demos skipped, the InterMission's START MISSION.
    With a guest (step 2): the host's clear reaches it: its own Action Report opens (its mission cleared as solo)."""
    if not check("the host's clear opens its Action Report", clear(s)):
        raise RuntimeError("no Action Report on the host")
    if guest is not None:
        t0, up = time.time(), False
        while time.time() - t0 < 20 and not up:
            up = (guest.read("ui.report") or 0) == 1
            if not up:   # the guest's own LP1 demo holds its report back (Mission 0 starts with d22x00): skip it as a player may
                d = guest.call("mission", "demo", "status")
                if d.get("state") == "playing":
                    guest.call("mission", "demo", "skip")
            time.sleep(0.25)
        gs = sync(guest)
        check("step 2: the host's clear reaches the guest: its Action Report opens", up, seconds=round(time.time() - t0, 1),
              clears=gs.get("clears"), text=gs.get("text"))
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


def both_on(H, G, stage, mission, tag, t0, timeout=120):
    """both copies on `stage`, their players spawned (loadout applied); the host's area-start wait"""
    got = {}
    while time.time() - t0 < timeout:
        for s in (H, G):
            st, mi = mstat(s)
            if st == stage and s.read("lp1.loadoutApplied", 0) == 1 and s.copy not in got:
                got[s.copy] = round(time.time() - t0, 1)
        if len(got) == 2:
            break
        time.sleep(0.5)
    hs, gs = sync(H), sync(G)
    check(f"{tag}: both on {stage} (mission {mission}), players in", len(got) == 2, seconds=got,
          host=mstat(H), guest=mstat(G))
    check(f"{tag}: same mission on both", mstat(H)[1] == mstat(G)[1] == mission, host=mstat(H)[1], guest=mstat(G)[1])
    check(f"{tag}: still 2 members on both sides", H.call("coop", "status").get("members") == 2 and
          G.call("coop", "status").get("members") == 2)
    check(f"{tag}: the host's spawn waited for the guest, not for LP2's 2-minute limit",
          (hs.get("last_wait_s") or 0) < 40 and not hs.get("wait_timeouts"), host_wait=hs.get("last_wait_s"),
          host_missing=hs.get("last_wait_missing"), timeouts=hs.get("wait_timeouts"), guest_wait=gs.get("last_wait_s"))
    check(f"{tag}: the guest followed the host's order", gs.get("applied_seq") == gs.get("host_seq"),
          applied=gs.get("applied_seq"), host_seq=gs.get("host_seq"), followed=gs.get("followed"), text=gs.get("text"))
    return len(got) == 2


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--guest", required=True)
    ap.add_argument("--json", default="")
    ap.add_argument("--lp2", action="store_true", help="LP2's own campaign co-op (coop_pair up without --lp1): nothing of ours acts")
    ap.add_argument("--drop", action="store_true", help="after the run: the guest hangs (suspended) during the host's next "
                    "load: the host shows who it waits for and goes on after the life signs stop (ends the session)")
    ap.add_argument("--drop-only", action="store_true", help="only the drop case, on the stage both are on now")
    a = ap.parse_args()
    H, G = lib.S(a.host, AGENT, log=say), lib.S(a.guest, AGENT, log=say)
    for s in (H, G):
        s.cleanups.append(lambda s=s: s.call("cheat", "notarget", "off"))
        s.cleanups.append(lambda s=s: s.call("cheat", "god", "off"))
    try:
        if not a.drop_only:
            (run_lp2 if a.lp2 else run)(H, G)
        if a.drop or a.drop_only:
            run_drop(H, G, a.guest)
    except Exception as e:   # noqa: BLE001
        check("ran to the end", False, error=str(e))
    finally:
        H.finish()
        G.finish()
    out = {"host": a.host, "guest": a.guest, "checks": RESULTS, "pass": all(r["ok"] for r in RESULTS)}
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    say(f"{'PASS' if out['pass'] else 'FAIL'}: {sum(r['ok'] for r in RESULTS)}/{len(RESULTS)} checks")
    return 0 if out["pass"] else 1


def run_lp2(H, G):
    """LP2's own campaign co-op stays as it is: no LP1 order, the guest follows nothing of ours, LP2 put both in its area"""
    hs, gs = sync(H), sync(G)
    hc, gc = H.call("coop", "status"), G.call("coop", "status")
    check("LP2 co-op: roles host and guest", hs.get("role") == "host" and gs.get("role") == "guest", host=hs.get("role"), guest=gs.get("role"))
    check("LP2 co-op: both in the same LP2 area, 2 members", hc.get("in_mission") and hc.get("area") == gc.get("area") and
          hc.get("members") == 2 == gc.get("members"), host=hc.get("area"), guest=gc.get("area"))
    none = (None, "", "(none)")
    check("LP2 co-op: no LP1 stage on either side", mstat(H)[0] in none and mstat(G)[0] in none, host=mstat(H), guest=mstat(G))
    # tables_set may be 1: in the lobby a host publishes the LP1 tables its copy has set ([LP1Test] Redirect), what its
    # Start would load on 1-08; they only act on 1-08, so an LP2 chapter loads the same (2026-12-23, LP2d's ini had s223)
    check("LP2 co-op: the host's order names no LP1 stage; the guest followed nothing",
          not gs.get("host_table") and not gs.get("followed") and not gs.get("refused") and gs.get("fast") != 2,
          host_table=gs.get("host_table"), followed=gs.get("followed"), tables_set=gs.get("tables_set"))
    check("LP2 co-op: no time-out of LP2's area-start wait", not hs.get("wait_timeouts"), waits=hs.get("waits"),
          last=hs.get("last_wait_s"))


def game_pid(copy):
    import subprocess
    exe = os.path.normpath(os.path.join(WT, "..", "game", copy, "LP2DX11.exe")).lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-Process LP2DX11 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        pid, _, path = line.partition("|")
        if path.strip().lower() == exe:
            return int(pid)
    return 0


def suspend(pid, on):
    import ctypes
    h = ctypes.windll.kernel32.OpenProcess(0x0800, False, pid)   # PROCESS_SUSPEND_RESUME
    if not h:
        return False
    r = (ctypes.windll.ntdll.NtSuspendProcess if on else ctypes.windll.ntdll.NtResumeProcess)(h)
    ctypes.windll.kernel32.CloseHandle(h)
    return r == 0


def run_drop(H, G, guest):
    """the guest hangs while the host loads: "Waiting for <name>" on the host, the wait ends ~20 s after the last life
    sign (not LP2's 2 minutes); the guest, back, gets our message and is out of the session"""
    pid = game_pid(guest)
    if not check("drop: found the guest's game", pid > 0, pid=pid):
        return
    st = mstat(H)[0]
    waits0 = sync(H).get("waits", 0)
    if not check("drop: the guest hangs (suspended)", suspend(pid, True)):
        return
    t0 = time.time()
    try:
        H.call("mission", "restart")   # back to the checkpoint: an order + a load + LP2's area-start wait
        notes, ended = set(), None
        while time.time() - t0 < 90:
            hs = sync(H)
            if (hs.get("text") or "").startswith("waiting for"):
                notes.add(hs["text"])
            if hs.get("silent_cuts") or (hs.get("waits", 0) > waits0 and not hs.get("waiting")):
                ended = round(time.time() - t0, 1)   # LP2's own member time-out (20 s) or our silent cut, whichever first
                break
            time.sleep(0.5)
        hs = sync(H)
        check("drop: the host showed who it waited for", bool(notes), texts=sorted(notes))
        check("drop: the host went on after the life signs stopped (not LP2's 2 minutes)",
              ended is not None and ended < 60, seconds=ended,
              silent_cuts=hs.get("silent_cuts"), last_wait=hs.get("last_wait_s"), missing=hs.get("last_wait_missing"))
        H.sleep(3.0)
        check("drop: the host plays on (its stage loaded, player in)", mstat(H)[0] == st and H.read("lp1.loadoutApplied", 0) == 1,
              host=mstat(H))
    finally:
        suspend(pid, False)
    t1 = time.time()
    left = False
    while time.time() - t1 < 60 and not left:
        gs = sync(G)
        left = gs.get("role") != "guest" or gs.get("text") == "left the host's game"
        time.sleep(1.0)
    gs = sync(G)
    check("drop: the guest, back, is out of the host's game with our message", left, role=gs.get("role"), text=gs.get("text"),
          scene=G.call("warp", "status").get("scene"))


def run(H, G):
    hs, gs = sync(H), sync(G)
    check("roles: host and guest", hs.get("role") == "host" and gs.get("role") == "guest", host=hs.get("role"),
          guest=gs.get("role"))
    check("the guest has the host's stage from the lobby (s223)", mstat(G)[0] == "s223" == mstat(H)[0],
          guest_tables_set=gs.get("tables_set"), guest=mstat(G), host=mstat(H))
    for s in (H, G):
        s.ok("cheat", "god", "on")
        s.ok("cheat", "notarget", "on")

    # 2. mission to mission: Mission 0 -> Mission 1 (s104)
    skip_flow(H, G)
    both_on(H, G, "s104", 1, "Mission 0 -> 1", time.time())
    check("step 2: the guest's Action Report closed with the host's next mission", (G.read("ui.report") or 0) == 0)
    for s in (H, G):
        s.ok("cheat", "god", "on")
        s.ok("cheat", "notarget", "on")

    # 3. inside a mission: s104's jump zone h0 -> s111
    H.sleep(2.0)
    H.ok("mission", "fire", "h0")
    if both_on(H, G, "s111", 1, "s104 -> s111 (jump)", time.time()):
        hp, gp = H.pos(), G.pos()
        d = sum((hp[i] - gp[i]) ** 2 for i in (0, 2)) ** 0.5 if hp and gp else -1
        check("s104 -> s111: the guest starts near the host (the jump's point)", 0 <= d < 1500, distance_cm=round(d))
    for s in (H, G):
        s.ok("cheat", "god", "on")
        s.ok("cheat", "notarget", "on")

    # 4. the guest can't change stage on its own
    r = G.call("warp", "lp1", "104")
    G.sleep(3.0)
    check("a guest's own warp is refused with a message", not r.get("ok") and "host" in (r.get("error") or ""),
          answer=r.get("error"))
    check("after the refusal: the guest is still in s111 and the session", mstat(G)[0] == "s111" and
          G.call("coop", "status").get("members") == 2 and G.call("warp", "status").get("scene") != "aError")

    # 5. mission to mission: Mission 1 -> Mission 2 (s102)
    skip_flow(H, G)
    both_on(H, G, "s102", 2, "Mission 1 -> 2", time.time(), timeout=150)
    check("step 2: the guest's Action Report closed with the host's next mission", (G.read("ui.report") or 0) == 0)
    G.sleep(12.0)   # ui_report's LP1 clear check: a still-"cleared" status after the warp must not bring it back
    check("step 2: and stays closed in Mission 2", (G.read("ui.report") or 0) == 0)


if __name__ == "__main__":
    sys.exit(main())
