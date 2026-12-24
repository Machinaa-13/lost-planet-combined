"""Co-op step 3 audit (CoopSync, 2026-12-23): what of an LP1 mission comes across between host and guest by itself.

    python work\\xlive\\tools\\coop_mission_audit.py --host LP2x --guest LP2y [--json out.json]

Needs a coop_pair session on an LP1 stage (e.g. `coop_pair.py up --lp1 104 --guest-follows`). Measures, does not fix:
  1. at rest: mission flags, awake groups, enemies (class/group counts) on both
  2. the host fires a zone that wakes a group: does the guest's mission see it (flags, groups), do its enemies appear?
  3. the guest fires another one: the same the other way
  4. the host kills a woken group: does it die on the guest too?
  5. the host opens a door (mission door): does it open on the guest?
Each step prints host vs guest. Result: which parts run per copy (need the host's word) and which LP2 already shares.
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
OUT = {"steps": []}


def say(s):
    print(f"[{time.strftime('%H:%M:%S')}] {s}", flush=True)


def snap(s):
    st = s.call("mission", "status")
    fl = s.call("mission", "flags")
    zs = s.call("mission", "zones").get("zones", [])
    try:
        us = s.call("dev", "units").get("units") or []
    except Exception:   # noqa: BLE001
        us = []
    enemies, puppets, players = {}, {}, []
    for u in us:
        c = (u.get("class") or "")
        if u.get("line") == 13 or u.get("you"):   # the player characters line (devroom kLinePlChar)
            players.append({"class": c, "you": bool(u.get("you")), "puppet": u.get("puppet"), "state": u.get("state")})
            continue
        if u.get("state") not in (1, 2):   # not alive / not moving
            continue
        k = f"{c}/g{u.get('group')}"
        enemies[k] = enemies.get(k, 0) + 1
        if u.get("puppet"):
            puppets[k] = puppets.get(k, 0) + 1
    return {"stage": st.get("stage"), "mission": st.get("mission"), "awake": st.get("groups_awake"),
            "deleted": st.get("groups_deleted"), "cp": (st.get("checkpoint") or {}).get("from"),
            "global": fl.get("global"), "flags": fl.get("mission"), "other": fl.get("other"),
            "fired": sorted(z["zone"] for z in zs if z.get("fired")), "enemies": enemies, "puppets": puppets, "players": players,
            "bosses": [(b.get("class"), b.get("alive"), b.get("down")) for b in st.get("bosses") or []]}


def compare(tag, H, G):
    h, g = snap(H), snap(G)
    diff = {k: {"host": h[k], "guest": g[k]} for k in h if h[k] != g[k]}
    OUT["steps"].append({"step": tag, "host": h, "guest": g, "differs": sorted(diff)})
    say(f"--- {tag}: {'same on both' if not diff else 'differs: ' + ', '.join(sorted(diff))}")
    for k, v in diff.items():
        say(f"    {k}: host {json.dumps(v['host'])[:300]}")
        say(f"    {k}: guest {json.dumps(v['guest'])[:300]}")
    return h, g


def waking_zones(s):
    return [z for z in s.call("mission", "zones").get("zones", []) if z.get("groups") and not z.get("fired")
            and not z.get("jump") and not z.get("gated")]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--guest", required=True)
    ap.add_argument("--json", default="")
    a = ap.parse_args()
    H, G = lib.S(a.host, AGENT, log=say), lib.S(a.guest, AGENT, log=say)
    try:
        for s in (H, G):
            s.ok("cheat", "god", "on")
            s.ok("cheat", "notarget", "on")
        compare("1 at rest", H, G)
        zs = waking_zones(H)
        say(f"zones that wake groups (not fired yet): {[(z['zone'], z['groups']) for z in zs]}")
        if zs:
            z = zs[0]
            c = z.get("centre") or []
            if len(c) == 3:   # the host walks there (far from the guest, who stays at the start)
                H.teleport(c[0], c[1] + 50, c[2], settle=1.0)
                OUT["host_guest_distance_m"] = round(lib.dist(H.pos(), G.pos()) / 100, 1)
                say(f"host at {z['zone']}, {OUT['host_guest_distance_m']} m from the guest")
            H.ok("mission", "fire", z["zone"])
            H.sleep(6.0)
            compare(f"2 the host fired {z['zone']} (groups {z['groups']})", H, G)
        if len(zs) > 1:
            z = zs[1]
            G.ok("mission", "fire", z["zone"])
            G.sleep(6.0)
            compare(f"3 the guest fired {z['zone']} (groups {z['groups']})", H, G)
        if zs:
            grp = zs[0]["groups"][0]
            r = H.call("mission", "kill", str(grp))
            H.sleep(5.0)
            compare(f"4 the host killed group {grp} ({r.get('ok')}, {r.get('error') or ''})", H, G)
        doors = H.call("mission", "doors").get("doors") or []
        shut = [x for x in doors if x.get("blocking")]
        if shut:
            n = shut[0].get("n")
            r = H.call("mission", "door", str(n), "open")
            H.sleep(4.0)
            hd = {x.get("n"): (x.get("state"), x.get("blocking")) for x in H.call("mission", "doors").get("doors") or []}
            gd = {x.get("n"): (x.get("state"), x.get("blocking")) for x in G.call("mission", "doors").get("doors") or []}
            OUT["steps"].append({"step": f"5 the host opened door {n}", "host": hd.get(n), "guest": gd.get(n), "answer": r})
            say(f"--- 5 the host opened door {n} ({r.get('ok')}): host (state, blocking)={hd.get(n)}, guest={gd.get(n)}")
    finally:
        for s in (H, G):
            try:
                s.call("cheat", "notarget", "off")
                s.call("cheat", "god", "off")
            except Exception:   # noqa: BLE001
                pass
    if a.json:
        with open(a.json, "w") as f:
            json.dump(OUT, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
