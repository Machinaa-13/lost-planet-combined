r"""Hive4 2026-12-02 (s223-FL09): Mission 0's fail states after the gate, as real LP1 (End0's LP1u runs 1 / 3,
work\scratch\end0\lp1_run3_first_teng_out.jsonl; LP1 uControl 0x006AC470 / 0x006ABD40):
- in the VS with an empty T-ENG you are thrown out (LP2's port 0x008D8F30, VS half);
- on foot after 13/8 with no T-ENG you die at once (lp1_vsonly.cpp; LP1: life 1000 -> 0 17 ms after the eject);
- then MISSION FAILED (LP1 result 2 2.27-2.38 s after the death; lp1_continue).
Boarding as End0's s223_ending: behind the bay VS, LP2's action key through the key map (dev.keys 128); the gate rises
1.5 s after the board (13/8)."""
# Hive4 2026-12-02
NAME = "s223 after the gate: empty T-ENG -> out of the VS -> dead at once -> MISSION FAILED (LP1)"
NEEDS = None
TAGS = ("lp1", "mission", "s223", "vsfail")
XFAIL = None

import time


def close_hint(s):
    st = s.call("read", "lp1.hintState").get("value")
    if st not in (1, 2):
        return False
    s.wait("lp1.hintState", "==", 2, timeout=4)
    s.call("write", "lp1.hintClose", 1)
    s.wait("lp1.hintState", "==", 0, timeout=3)
    return True


def run(s):
    s.cleanups.append(lambda: s.call("write", "dev.keys", 0))
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 223", fresh=True)
    for _ in range(16):
        if s.call("mission", "demo").get("state") == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.ok("cheat", "god", "on"); s.ok("cheat", "notarget", "on"); s.ok("party", "off")
    vs = [u for u in s.units("--kind", "V", "--limit", "0") if "Vs00" in u.get("class", "")]
    vs.sort(key=lambda u: abs(u["pos"][0] - 715) + abs(u["pos"][2] + 55035))
    if not vs:
        s.check("bay VS found", False)
        return
    v = vs[0]["pos"]
    s.teleport(v[0], v[1] + 40, v[2] - 170, settle=1.5)
    seq = s.event_seq()
    s.call("write", "dev.keys", 128)
    inside = False
    for _ in range(25):
        s.sleep(0.3)
        if "Vs" in str(s.call("read", "player").get("class")):
            inside = True
            break
    s.call("write", "dev.keys", 0)
    s.check("boarded the bay VS", inside)
    if not inside:
        return
    gate = None
    t0 = time.time()
    while time.time() - t0 < 30:
        close_hint(s)
        for e in s.events(seq, "lp1_log"):
            if "flag kind 13 no 8 set" in e.get("text", "") and "LP1 sets it when the gate is up" in e.get("text", ""):
                gate = e
        if gate:
            break
        s.sleep(0.3)
    s.check("gate up (13/8) after the board", gate is not None)
    if gate is None:
        return
    s.ok("cheat", "god", "off")
    seq2 = s.event_seq()
    t1 = time.time()
    out = None
    while time.time() - t1 < 8:
        try:
            s.write("player.mEnergy", 0, unsafe=True)
        except Exception:
            pass
        cls = str(s.call("read", "player").get("class"))
        if cls and "Vs" not in cls and cls != "None":
            out = time.time() - t1
            break
        s.sleep(0.1)
    s.number("eject_s", out if out is not None else -1, " s")
    s.check("empty T-ENG in the VS throws you out", out is not None and out < 3.0, out=out)
    t2 = time.time()
    died = None
    while time.time() - t2 < 5:
        if s.events(seq2, "player_died"):
            died = time.time() - t2
            break
        s.sleep(0.05)
    s.check("on foot with no T-ENG after 13/8: dead at once (LP1 17 ms)", died is not None and died < 0.5, died=died)
    s.sleep(0.8)   # the door hands lp1_log lines out every 0.25 s
    vsonly = [e.get("text", "") for e in s.events(seq2, "lp1_log") if "vs-only" in e.get("text", "")]
    s.check("by the VS-only rule (LP1 0x006AC470)", any("life" in t and "-> 0" in t for t in vsonly), lines=vsonly[:2])
    failed = None
    t3 = time.time()
    while time.time() - t3 < 6:
        if s.read("ui.lp1continue") == 2:   # ui_lp1continue.cpp phase "screen" = MISSION FAILED
            failed = time.time() - t3
            break
        s.sleep(0.05)
    seen = failed + (died or 0.0) + 0.8 if failed is not None else None   # t3 starts after the 0.8 s wait above
    s.number("death_to_screen_s", seen if seen is not None else -1, " s")
    s.check("MISSION FAILED screen 2.27-2.38 s after the death (LP1), +- 0.4", seen is not None and 1.9 <= seen <= 2.8, seen=seen)
    s.call("write", "ui.lp1continue", 1)   # Retry, so the next scenario starts from a playing stage
