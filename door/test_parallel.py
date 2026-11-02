#!/usr/bin/env python3
"""Track C7 test: three agents change different areas of one game copy at the same time through the door, one makes a
deliberately bad change (NaN FOV, --unsafe), the door rolls only that one back. Needs a copy in gameplay.
With --module (split build only): a fourth agent, delta, swaps lpc_game.dll while the others work (a good swap, then
the stability wait, then the deliberately faulting lpc_game_bad.dll), and the door must roll only the bad swap back.

    python work\\door\\test_parallel.py [instance] [--module]   (default LP2c)
Prints a JSON summary; exit 0 when every check passed.
"""
import json
import sys
import threading
import time

import door

args = [a for a in sys.argv[1:] if not a.startswith("--")]
inst = args[0] if args else "LP2c"
with_module = "--module" in sys.argv
out = {"instance": inst, "checks": {}}


def c(agent, cmd, *args, **kw):
    return door.call(cmd, *args, instance=inst, agent=agent, **kw)


def ok(name, cond, detail=None):
    out["checks"][name] = {"pass": bool(cond), "detail": detail}


before = {k: c("test", "read", k).get("value") for k in ("cfg.fov", "feel.sensFoot", "feel.yScale")}
out["before"] = before
claims = [("alpha", "camera"), ("beta", "feel"), ("gamma", "player")] + ([("delta", "module")] if with_module else [])
ok("claims", all(c(a, "claim", area, 120)["ok"] for a, area in claims))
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


def agent_delta():  # module: a good swap while the others write, then (after the stability wait) a bad one
    good = c("delta", "reload-module")
    early = c("delta", "reload-module")  # inside the stability wait: must be refused
    time.sleep(11)
    gd = door.call("status", instance=inst)["game_dir"]
    bad = c("delta", "reload-module", gd + "\\lpc_game_bad.dll")
    results["delta"] = {"good": good, "early": early, "bad": bad}


t0 = time.time()
agents = [agent_alpha, agent_beta, agent_gamma] + ([agent_delta] if with_module else [])
threads = [threading.Thread(target=f) for f in agents]
for t in threads: t.start()
for t in threads: t.join()
out["parallel_seconds"] = round(time.time() - t0, 3)
delta = results.pop("delta", None)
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

if with_module:
    out["delta"] = delta
    ok("good module swap applied", delta["good"].get("status") == "applied", delta["good"])
    ok("second swap refused in the stability wait", not delta["early"].get("ok") and "stability" in delta["early"].get("error", ""), delta["early"])
    ok("bad module swap applied", delta["bad"].get("status") == "applied", delta["bad"])
    time.sleep(3)
    log = {ch["id"]: ch for ch in c("test", "log", 40)["changes"]}
    ok("bad module swap rolled back", log.get(delta["bad"].get("id"), {}).get("status") == "rolled-back", log.get(delta["bad"].get("id")))
    ok("good module swap kept", log.get(delta["good"].get("id"), {}).get("status") == "applied", log.get(delta["good"].get("id")))
    m = c("test", "module")
    out["module_after"] = m
    ok("good module running again", m.get("active") and "BAD" not in m.get("info", ""), m)
    ok("other agents' changes kept through the swaps", all(log[i]["status"] == "applied" for i in ids if i in log),
       {i: log[i]["status"] for i in ids if i in log})
    ok("game alive and in gameplay", c("test", "read", "player").get("available"))

for a in ("alpha", "beta", "gamma", "delta"):  # undo everything each agent did, newest first
    while a != "delta" and c(a, "undo-last").get("ok"):
        pass
    c(a, "release", "all")
after = {k: c("test", "read", k).get("value") for k in before}
out["after"] = after
ok("undo restored every value", all(abs((after[k] or 0) - (before[k] or 0)) < 1e-4 for k in before), after)
out["pass"] = all(v["pass"] for v in out["checks"].values())
print(json.dumps(out, indent=1))
sys.exit(0 if out["pass"] else 1)
