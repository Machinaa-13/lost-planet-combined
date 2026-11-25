r"""Sound 2026-11-24: helper for the audio_cues_<stage> scenarios. Runs the same tour as the LP1 baseline (compare.py
--side ours with lp1ref\views\<stage>.txt) in the scenario's copy, then checks the cue list (lp1ref\cues.py: music
starts / stops / calls, radio voices, subtitle pages, radio clicks, SE requests, ambience) against
scenarios\baselines\audio_<stage>.json, which cues.py --baseline wrote from a real LP1 run (game\LP1k, lp1door hooks).
Every cue must appear in the same tour step (or the next / previous one) within the baseline's tolerance."""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))          # the worktree's work folder (work\ or work-<Name>\)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "lp1ref"))


PREVIOUS = {"s223": "lp1 104", "s104": "lp1 223", "s111": "lp1 223"}


def run_stage(s, stage):
    import cues
    base_path = os.path.join(WORK, "scenarios", "baselines", "audio_%s.json" % stage)
    s.check("LP1 baseline there", os.path.exists(base_path), path=base_path)
    if not os.path.exists(base_path):
        return
    with open(base_path) as f:
        base = json.load(f)
    # a fresh stage, as in the baseline run: from another mission's stage (a warp to the stage you are in keeps its
    # mission flags: radio lines already spoken stay quiet, zone music already on)
    s.warp(PREVIOUS.get(stage, "lp1 104"))
    out = os.path.join(ROOT, "work", "scratch", "scenarios", "audio_cues", s.copy, stage)
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, LPC_AGENT=s.agent)
    cmd = [sys.executable, os.path.join(WORK, "lp1ref", "compare.py"), stage,
           os.path.join(WORK, "lp1ref", "views", stage + ".txt"), "--side", "ours", "--copy", s.copy, "--out", out]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=1500, creationflags=0x08000000)
    ok = r.returncode == 0 and os.path.exists(os.path.join(out, "ours.json"))
    s.check("tour ran", ok, tail=(r.stdout + r.stderr)[-300:])
    if not ok:
        return
    with open(os.path.join(out, "ours.json")) as f:
        ev = json.load(f)["events"]
    res = cues.check(base, ev, stage)
    s.number("steps_paired", res["paired"])
    s.check("tour steps paired with LP1's", res["paired"] >= res["steps"] - 2, paired=res["paired"], steps=res["steps"])
    for kind in ("MISSING", "EXTRA", "TIMING"):
        d = [x for x in res["diffs"] if x[0] == kind]
        s.check("no %s cue" % kind.lower(), not d, n=len(d),
                first="; ".join("step %d %s (LP1 %s / ours %s)" % tuple(x[1:]) for x in d[:6]))
