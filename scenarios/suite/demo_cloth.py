r"""Cine9 2026-12-02 (parity m01-CS15): LP1 cut-scene cloth (src\lp1\lp1_cloth.cpp, data lp1_cloth.py -> cloth.txt).
LP1's demos hang chains of joints (Wayne's hood fur hmc0, the coat / dreadlock strands of hm80 / hm01 / hm02, hm84)
with uCloth; LP2 has no uCloth class, so ours stayed in the bind pose (dreadlocks sticking out at d70000 f2308).
Checks at d70000 f2300 (cut 3, the base room): the four cloth actors are found on the demo's units, the moving ones have
all chains built and step / apply without NaN rebuilds; the chain joints are turned off their animated pose (mean turn,
door `cloth` deflect_deg); the frame rate stays within 15 % of cloth off.
Data: lp1_cloth.py (cloth.txt per demo)."""
import time

NAME = "d70000: LP1 cloth chains hang the strands (hmc0 / hm80 / hm01 / hm02)"
NEEDS = "lp1 223"
TAGS = ("cine9", "demo")
XFAIL = None


def run(s):
    s.warp("lp1 223")
    s.write("shot.hideParty", 1)
    s.cleanups.append(lambda: (s.call("cloth", "on"), s.call("time", "resume"), s.call("time", "scale", 1),
                               s.call("mission", "demo", "skip")))
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("mission", "demo", "play", "d70000")
    s.call("time", "scale", 6)
    t0, fr = time.time(), 0
    while time.time() - t0 < 240:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 2150:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 2300:
            break
        s.sleep(0.05)
    st = s.call("cloth")
    acts = st.get("actors", [])
    s.number("frame", fr)
    s.check("cloth installed and hooked", bool(st.get("hooked")) and bool(st.get("on")), st=str(st)[:300])
    s.check("four cloth actors found on the demo's units", len(acts) == 4 and all(a.get("live") for a in acts),
            actors=[(a.get("model"), a.get("live")) for a in acts])
    movers = [a for a in acts if a.get("move")]
    s.check("moving actors: all chains built, stepping, no NaN rebuilds",
            bool(movers) and all(a["chains_built"] == a["chains"] and a["steps"] > 0 and a["nan_resets"] == 0 for a in movers),
            movers=[(a["model"], a["chains_built"], a["chains"], a["steps"], a["nan_resets"]) for a in movers])
    fps_on = s.call("status").get("render_fps", 0)
    s.call("cloth", "off")
    s.sleep(2.0)
    fps_off = s.call("status").get("render_fps", 0)
    s.number("fps_on", fps_on)
    s.number("fps_off", fps_off)
    s.check("frame rate within 15 % of cloth off", fps_on >= 0.85 * fps_off, on=fps_on, off=fps_off)
    s.call("cloth", "on")
    s.sleep(1.5)
    st = s.call("cloth")
    defl = [(a["model"], round(a.get("deflect_deg", 0), 1)) for a in st.get("actors", []) if a.get("move")]
    s.number("deflect_max", max([d for _, d in defl] or [0]))
    s.check("the strands hang off their animated pose (mean turn of a moving actor's chain joints > 3 degrees)",
            any(d > 3.0 for _, d in defl), deflect=defl)
