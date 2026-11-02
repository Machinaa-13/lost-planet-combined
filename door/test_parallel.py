#!/usr/bin/env python3
"""Track C7 test: three agents change different areas of one game copy at the same time through the door, one makes a
deliberately bad change (NaN FOV, --unsafe), the door rolls only that one back. Needs a copy in gameplay.

    python work\\door\\test_parallel.py [instance]   (default LP2c)
Prints a JSON summary; exit 0 when every check passed.
"""
import json
import sys
import threading
import time

import door

inst = sys.argv[1] if len(sys.argv) > 1 else "LP2c"
out = {"instance": inst, "checks": {}}


def c(agent, cmd, *args, **kw):
    return door.call(cmd, *args, instance=inst, agent=agent, **kw)


def ok(name, cond, detail=None):
    out["checks"][name] = {"pass": bool(cond), "detail": detail}


before = {k: c("test", "read", k).get("value") for k in ("cfg.fov", "feel.sensFoot", "feel.yScale")}
out["before"] = before
ok("claims", all(c(a, "claim", area, 120)["ok"] for a, area in (("alpha", "camera"), ("beta", "feel"), ("gamma", "player"))))
ok("claim refused for another agent", not c("beta", "write", "cfg.fov", 70)["ok"])
ok("--area can't dodge a claim", not c("gamma", "write", "feel.yScale", 1.2, area="main")["ok"])

results = {}


def agent_alpha():  # camera: three FOV steps
    results["alpha"] = [c("alpha", "write", "cfg.fov", v) for v in (70, 75, 72)]


def agent_beta():  # feel: sensitivity, live and saved
    results["beta"] = [c("beta", "write", "feel.sensFoot", 0.07), c("beta", "write", "ini:Mouse.AimSensitivity", 0.03)]


def agent_gamma():  # player: a 2 m teleport sideways and back
    p = c("gamma", "read", "player.pos")["value"]
    results["gamma"] = [c("gamma", "teleport", p[0] + 200, p[1], p[2]), c("gamma", "teleport", p[0], p[1], p[2])]


t0 = time.time()
threads = [threading.Thread(target=f) for f in (agent_alpha, agent_beta, agent_gamma)]
for t in threads: t.start()
for t in threads: t.join()
out["parallel_seconds"] = round(time.time() - t0, 3)
ids = [r["id"] for rs in results.values() for r in rs if r.get("ok")]
ok("all parallel changes applied", len(ids) == 7, results)
ok("one at a time (distinct ids)", len(set(ids)) == len(ids), ids)

time.sleep(6)  # past the 5 s error watch of the good changes
bad = c("alpha", "write", "cfg.fov", "nan", unsafe=True)
time.sleep(1.5)
log = {ch["id"]: ch for ch in c("test", "log", 30)["changes"]}
ok("bad change rolled back", log.get(bad.get("id"), {}).get("status") == "rolled-back", log.get(bad.get("id")))
ok("good changes kept", all(log[i]["status"] == "applied" for i in ids), {i: log[i]["status"] for i in ids})
ok("fov back to the good value", abs(c("test", "read", "cfg.fov")["value"] - 72) < 1e-3)
ok("sensitivity live", abs(c("test", "read", "feel.sensFoot")["value"] - 0.07) < 1e-4)

for a in ("alpha", "beta", "gamma"):  # undo everything each agent did, newest first
    while c(a, "undo-last").get("ok"):
        pass
    c(a, "release", "all")
after = {k: c("test", "read", k).get("value") for k in before}
out["after"] = after
ok("undo restored every value", all(abs((after[k] or 0) - (before[k] or 0)) < 1e-4 for k in before), after)
out["pass"] = all(v["pass"] for v in out["checks"].values())
print(json.dumps(out, indent=1))
sys.exit(0 if out["pass"] else 1)
