"""Objects 2026-11-26 (parity s223-OB15, Play's "two data posts at the group-60 post"): LP1 makes an ObjSet group's
objects at the group's wake. LP1's s223 ObjSet has two uOm7100 at (13200, 72, -55138): group 60 (first run, zone s4)
and group 70 (the restart variant, 14/3 on a restart after 13/10). LP1 `units --class uOm7100` in play: 3 posts.
Ours made both at the load (4 posts); lp1_objwake.cpp now keeps objects / pickups of a sleeping group > 0 out of the
load and makes them in the first frame after the wake ([LP1Test] ObjWakeSpawn=1).
  1. fresh s223 (s104 first), demos skipped: 3 uOm7100, the one at (13200, -55138) is group 60, none of group 70;
     the group-50 door uOm8317 (17431, 1488, -50290) exists (made at s4's wake).
  2. the group-60 post captures (10 Hz action taps next to it): made at its wake, it is a working post.
  3. a restart after 13/10 (14/3 -> group 70): the group-70 post appears only now; reported, not judged (LP1's own
     restart count was not measured)."""
import math
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _post as P  # noqa: E402
from _flow import skip_demos  # noqa: E402

NAME = "s223 data posts: group 60 / 70 posts made at their wake, not at the load (LP1: 3 posts)"
NEEDS = None
TAGS = ("s223", "objwake")
XFAIL = None

SPOT = (13200.0, 72.0, -55138.0)


def posts(s):
    out = []
    for u in s.units("--class", "uOm7100", "--fields", "mAreaGroup"):
        out.append((u["fields"].get("mAreaGroup"), [round(v) for v in u["pos"]], u["ref"]))
    return out


def at_spot(ps):
    return [p for p in ps if math.dist((p[1][0], p[1][2]), (SPOT[0], SPOT[2])) < 300]


def run(s):
    s.warp("lp1 104")   # another stage first: s223 then starts fresh (a reload of s223 goes back to its checkpoint)
    s.warp("lp1 223")
    skip_demos(s, 60)
    s.sleep(2.0)
    awake = s.ok("mission", "status").get("groups_awake", [])
    ps = posts(s)
    spot = at_spot(ps)
    s.check("1. 3 data posts (LP1 3)", len(ps) == 3, posts=ps, awake=awake)
    s.check("1. one post at the group-60 spot, group 60", len(spot) == 1 and spot[0][0] == 60, spot=spot)
    s.check("1. no group-70 post before its wake", not [p for p in ps if p[0] == 70] and 70 not in awake, awake=awake)
    doors = [u for u in s.units("--class", "uOm8317") if math.dist((u["pos"][0], u["pos"][2]), (17431, -50290)) < 200]
    s.check("1. group-50 door made at its wake", len(doors) == 1, doors=len(doors))

    # 2. capture the group-60 post
    rec = P.nearest(s, SPOT[0], SPOT[2])
    s.check("2. its post record", bool(rec), rec=rec)
    if rec:
        s.party(False)
        s.teleport(SPOT[0] + 150.0, SPOT[1] + 20.0, SPOT[2], settle=1.0)
        took = P.tap(s, 10, 14, until=lambda: P.state(s, rec)["owner"] not in (-1, None) and P.state(s, rec)["dest"] == 80)
        st = P.state(s, rec)
        s.number("capture_s", took, " s")
        s.check("2. the group-60 post captured", st["owner"] not in (-1, None), state=st, took=round(took, 1))
        s.party(True)

    # 3. restart variant
    s.ok("mission", "flag", 13, 10, 1)
    seq = s.event_seq()
    s.ok("mission", "restart")
    s.wait_event("lp1_stage_loaded", since=seq, timeout=60)
    skip_demos(s, 30)
    s.sleep(3.0)
    awake = s.ok("mission", "status").get("groups_awake", [])
    ps = posts(s)
    lines = [e.get("text") for e in s.events(seq, "lp1_log") if "objwake" in (e.get("text") or "")]
    s.check("3. restart after 13/10: group 70 woke and its post was made then", 70 in awake and any(p[0] == 70 for p in ps),
            awake=awake, posts=ps, log=lines[-4:])
    s.number("restart_posts", len(ps))
