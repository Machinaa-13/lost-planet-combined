"""Co-op step 3 test (CoopSync, 2026-12-23): the host decides the LP1 mission, the guest follows.

    python work-CoopSync\\xlive\\tools\\coop_mission_sync.py --host LP2d --guest LP2h [--json out.json] [--no-restart]

Needs a coop_pair session on s104 (`coop_pair.py up --lp1 104 --guest-follows`). The host restarts the stage first (the
guest follows), so every zone is fresh. Checks, each with the guest far from the host:
  1. at rest: the same flags, awake groups, fired zones; the guest's role is "following" (fast 2)
  2. the host walks into a waking zone: the guest's mission wakes the same group(s) and fires the same zone, the
     same flags (the guest stays at the start)
  3. the guest walks into the next waking zone: the host's zones fire for the guest's character (its puppet on
     the host): both wake it
  4. the guest walks into a message zone: the host fires it once; the guest runs it once (its own message)
  5. the host opens a door: open on the guest too
  6. full state: a flag the guest changed on its own is put back to the host's within 2 s
  7. data posts: one the guest captures is captured on the host too (and the mission flag 5/27 on both), one the
     host captures is captured on the guest
"""
import argparse
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(WT, "scenarios"))
sys.path.insert(0, HERE)
import lib  # noqa: E402
import coop_mission_audit as audit  # noqa: E402
sys.path.insert(0, os.path.join(WT, "scenarios", "suite"))
import hint_m01  # noqa: E402  posts(), capture()

AGENT = os.environ.get("LPC_AGENT", "coopsync")
RES = []


def say(s):
    print(f"[{time.strftime('%H:%M:%S')}] {s}", flush=True)


def check(name, ok, detail=""):
    RES.append({"check": name, "ok": bool(ok), "detail": detail})
    say(f"{'PASS' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")


def zones(s):
    return {z["zone"]: z for z in s.call("mission", "zones").get("zones", [])}


def until(fn, secs, step=0.25):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = fn()
        if v:
            return v, round(time.time() - t0, 2)
        time.sleep(step)
    return fn(), None


def zone_events(s, zone):
    return [e for e in s.call("mission", "status").get("events", []) if f"zone {zone} " in e or f"zone {zone}(" in e]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--guest", required=True)
    ap.add_argument("--json", default="")
    ap.add_argument("--no-restart", action="store_true")
    a = ap.parse_args()
    H, G = lib.S(a.host, AGENT, log=say), lib.S(a.guest, AGENT, log=say)
    audit.say = say
    try:
        if not a.no_restart:
            H.ok("mission", "restart")
            time.sleep(4)
            for s in (H, G):
                until(lambda s=s: s.call("warp", "status").get("state") == "done", 60, 0.5)
            time.sleep(4)
        for s in (H, G):
            s.ok("cheat", "god", "on")
            s.ok("cheat", "notarget", "on")
        cs = G.call("coop", "sync")
        check("guest follows the host's mission (fast 2)", cs.get("fast") == 2, f"fast {cs.get('fast')}, role {cs.get('role')}")
        h, g = audit.compare("1 at rest", H, G)
        check("at rest: same flags / awake / fired", h["flags"] == g["flags"] and h["awake"] == g["awake"] and h["fired"] == g["fired"],
              f"awake {h['awake']} / {g['awake']}, fired {h['fired']} / {g['fired']}")
        hz = zones(H)
        wake = [z for z in hz.values() if z.get("groups") and not z.get("fired") and not z.get("jump") and z.get("centre")]
        wake.sort(key=lambda z: int(z["zone"][1:]))
        msg = [z for z in hz.values() if z.get("success") == "0x1" and not z.get("fired") and z.get("centre")]
        g_start = G.pos()
        # 2. the host walks into a waking zone
        if wake:
            z = wake[0]
            c = z["centre"]
            H.teleport(c[0], c[1] + 50, c[2], settle=0.5)
            d = round(lib.dist(H.pos(), G.pos()) / 100, 1)
            want = set(z["groups"])
            v, t = until(lambda: want <= set(G.call("mission", "status").get("groups_awake") or []), 6)
            check(f"2 host walks into {z['zone']} ({d} m from the guest): the guest wakes group(s) {sorted(want)}", v, f"after {t} s")
            time.sleep(1.0)
            h, g = audit.compare(f"2 after the host's {z['zone']}", H, G)
            check("2 the same flags and fired zones", h["flags"] == g["flags"] and h["fired"] == g["fired"], f"fired {h['fired']} / {g['fired']}")
        # 3. the guest walks into the next waking zone
        if len(wake) > 1:
            z = wake[1]
            c = z["centre"]
            H.teleport(g_start[0], g_start[1] + 50, g_start[2], settle=0.3)   # the host away (at the guest's start)
            G.teleport(c[0], c[1] + 50, c[2], settle=0.5)
            d = round(lib.dist(H.pos(), G.pos()) / 100, 1)
            want = set(z["groups"])
            v, t = until(lambda: want <= set(H.call("mission", "status").get("groups_awake") or []), 6)
            check(f"3 guest walks into {z['zone']} ({d} m from the host): the host's zone fires for the guest", v, f"after {t} s")
            v2, t2 = until(lambda: want <= set(G.call("mission", "status").get("groups_awake") or []), 6)
            check("3 ... and the guest wakes it too (from the host's word)", v2, f"after {t2} s")
        # 4. a message zone, set off by the guest: once on each
        if msg:
            z = sorted(msg, key=lambda z: int(z["zone"][1:]))[0]
            c = z["centre"]
            G.teleport(c[0], c[1] + 50, c[2], settle=0.5)
            v, t = until(lambda: zones(H).get(z["zone"], {}).get("fired"), 6)
            check(f"4 guest walks into message zone {z['zone']}: the host fires it", v, f"after {t} s")
            time.sleep(2.0)
            he, ge = zone_events(H, z["zone"]), zone_events(G, z["zone"])
            check("4 ... once on the host and once on the guest", len(he) == 1 and len(ge) == 1, f"host {he[-2:]}, guest {ge[-2:]}")
        # 5. a door the host opens
        doors = H.call("mission", "doors").get("doors") or []
        shut = [x for x in doors if x.get("blocking") or (x.get("kind") not in ("prop", "static", "flag") and x.get("state") == "closed")]
        if shut:
            n = shut[0]["n"]
            H.ok("mission", "door", str(n), "open")
            v, t = until(lambda: next((x for x in G.call("mission", "doors").get("doors") or [] if x.get("n") == n), {}).get("state") not in (None, "closed"), 6)
            gd = next((x for x in G.call("mission", "doors").get("doors") or [] if x.get("n") == n), {})
            check(f"5 host opens door {n} ({shut[0].get('kind')}): open on the guest", v, f"after {t} s, guest state {gd.get('state')}, blocking {gd.get('blocking')}")
        else:
            check("5 a closed door to open", False, "none found")
        # 6. the guest's own flag change is put back
        G.ok("mission", "flag", "12", "30", "1")
        v, t = until(lambda: H.call("mission", "flags").get("mission") == G.call("mission", "flags").get("mission"), 3)
        check("6 a flag the guest set on its own goes back to the host's", v, f"after {t} s")
        # 7. data posts
        hp = hint_m01.posts(H)
        free = [i for i, _, g in hp if g < 0]
        if len(free) >= 2:
            gi, hi = free[0], free[1]
            hint_m01.capture(G, gi)
            v, t = until(lambda: [g for i, _, g in hint_m01.posts(H) if i == gi][0] >= 0, 25, 0.5)
            check(f"7 guest captures data post {gi + 1}: captured on the host too", v, f"after {t} s")
            v, t = until(lambda: H.call("mission", "flags").get("mission") == G.call("mission", "flags").get("mission"), 3)
            w = int(H.call("mission", "flags")["mission"][5], 16)
            check("7 ... the post's mission flag (5/27) set and the same on both", v and (w >> 4) & 1, f"[5] {w:#x}")
            hint_m01.capture(H, hi)
            v, t = until(lambda: [g for i, _, g in hint_m01.posts(G) if i == hi][0] >= 0, 25, 0.5)
            check(f"7 host captures data post {hi + 1}: captured on the guest too", v, f"after {t} s")
        else:
            check("7 two free data posts", False, f"posts {hp}")
    finally:
        for s in (H, G):
            try:
                s.call("cheat", "notarget", "off")
                s.call("cheat", "god", "off")
            except Exception:   # noqa: BLE001
                pass
    n = sum(1 for r in RES if r["ok"])
    say(f"RESULT {n}/{len(RES)} passed")
    if a.json:
        with open(a.json, "w") as f:
            json.dump({"checks": RES, "audit": audit.OUT}, f, indent=1)
    return 0 if n == len(RES) else 1


if __name__ == "__main__":
    sys.exit(main())
