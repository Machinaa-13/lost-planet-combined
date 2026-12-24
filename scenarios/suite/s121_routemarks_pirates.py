r"""Squad7 2026-12-23 (job "routemarks", NamesI findings.md section 4): LP1's marked route nodes in s121.
LP1's uHm43 of ObjSet start variant 0x30 run think script 0x00C83198 first: IF 0x60000001 0x200000 (a route node with
mark 0x200000 exists) { CMD 0x60000019 0x200000 (path goal := the nearest such node); ACT 0x7800 (run); up to 900
frames until 0x60000000 (path end) } ELSE ACT 0; then ACT 0xB602. LP2 has no case for either (cThink::vfunc_30 /
vfunc_31 default) and our build had no route nodes: they stood where placed. m20_s120 has 7 of them: groups 12-14 (5,
s124's ground, z 85-86 k) and group 51 (#81 / #82, s121 (-21226 -11409 76390), (-21163 -11404 76522)). Only s121 has a
0x200000 node (-21500 -11432 75643, 8-9 m from both), s123 / s124 none: in LP1 the five of groups 12-14 take the ELSE
too, so the visible change is group 51's two (zone 17 wakes it). lp1_routenodes.cpp + lp1_akai.cpp's hkCond / hkCmd.
Real LP1 (LP1p, work\lp1ref\routemarks_s121.py, 2026-12-23): both run; node distance at 2 / 5 / 10 / 20 s: 85 / 6 / 4 /
3 cm and 224 / 112 / 104 / 105 cm (side by side at the node). Ours (builds R8..R12): LP2's path search (0x00FB8EA0)
fails for #82 every time and for #81 in 2 of 5 runs; when it works #81 arrives at ~2.0 s (94 / 87 / 79 cm), else both
stand (~790 / ~935 cm). Cause (Squad7 2026-12-23, job "objblock"): two uOm8639 near the node mark the nav polygons under
them 0x400000 (cObjAdj::updatePush), which soldiers may not enter; LP1 has no such marking. lp1_objblock.cpp drops
those marks on LP1 stages ([LP1Test] Lp1ObjNavBlock=0): both must be within 3 m at 20 s, and neither may stall (under
20 cm/s for 1.5 s) more than 3 m from the node, i.e. run into a crate on the way.
Squad7 2026-12-24: one pirate still stood in about half the runs: both thinks run their scripts at the same moment
(two threads) and lp1_akai.cpp's route-run list took a slot without a lock, so one pirate's run step was not kept;
locked now (20 of 20).
Checks: the node data is loaded for s121, both pirates are up with kind 0x30, and both get the node as path goal
(cmd 0x60000019, route marks log, unit +0x1810). [LP1Test] Lp1RouteMarks=0 = the old standing."""
NAME = "s121: group 51's start-0x30 pirates run to their 0x200000 route node (LP1 0x00C83198)"
NEEDS = None
TAGS = ("lp1", "mission", "s121", "routemarks")
XFAIL = None

import math
import time

NODE = (-21500.0, -11432.0, 75643.0)
START = ((-21226.0, -11409.0, 76390.0), (-21163.0, -11404.0, 76522.0))


def pirates(s):
    """group 51's start-0x30 pirates: uHm43 near the node whose kind byte (unit +0x1C, the ObjSet kind) is 0x30"""
    us = s.call("units", "--class", "uHm43", "--raw", "--limit", "0").get("units", [])
    out = []
    for u in us:
        if not u.get("pos") or math.dist(u["pos"], NODE) > 2500:
            continue
        k = s.call("read", "@%s+0x1C:u32" % u["addr"]).get("value")
        if k is not None and (k & 0xFF) == 0x30:
            out.append(u)
    out.sort(key=lambda u: u["addr"])
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    seq0 = s.event_seq()
    s.warp("lp1 121")
    st = s.ok("mission", "routes")
    s.check("route marks on in s121 (lpc\\route\\route_nodes.bin loaded)", st.get("on"), status=st)
    p0 = s.ok("mission", "routes").get("points", 0)
    seq = s.event_seq()
    s.teleport(-24700.5, -11395.1, 75235.6)   # zone 17: group 51
    t0 = time.time()
    seen = []
    marks = {}
    track = {}   # addr -> [(t, pos)]
    for at in (5.0, 10.0, 20.0):
        while time.time() - t0 < at - 0.5:
            for u in pirates(s):
                track.setdefault(u["addr"], []).append((time.time() - t0, u["pos"]))
            s.sleep(0.5)
        s.sleep(max(0.0, at - (time.time() - t0)))
        ps = pirates(s)
        ds = [round(math.dist(u["pos"], NODE)) for u in ps]
        marks[at] = ds
        s.log("   %4.1f s: distance to the 0x200000 node %s" % (at, ds))
        for i, d in enumerate(ds):
            s.number("pirate%d_node_cm_%ds" % (i, int(at)), d if d is not None else -1, " cm")
        seen.append(ps)
    r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*route marks: unit*", "--limit", "200")
    goals = [e.get("text", "") for e in r.get("events", []) if "node 0x200000" in e.get("text", "")]
    for g in goals[:4]:
        s.log("   " + g)
    st = s.ok("mission", "routes")
    s.number("route_points_set", st.get("points", 0) - p0)
    s.check("zone 17's pirates got the 0x200000 node as goal (cmd 0x60000019)", len(goals) >= 2, goals=len(goals), status=st)
    s.check("both start-0x30 pirates of group 51 are up (kind 0x30 kept by lp1_osf.py)", len(seen[0]) == 2, n=len(seen[0]))
    gx = [s.call("read", "@%s+0x1810:f32" % u["addr"]).get("value") for u in seen[0]]
    s.check("both carry the node as LP2 path goal (unit +0x1810 x = -21500)", len(gx) == 2 and all(
        v is not None and abs(v - NODE[0]) < 1 for v in gx), goal_x=gx)
    near = sum(1 for d in marks[20.0] if d <= 300)
    s.number("pirates_within_3m_at_20s", near)   # LP1: 2
    stalls = []
    for addr, tr in track.items():
        run_from = None
        for (ta, pa), (tb, pb) in zip(tr, tr[1:]):
            slow = math.dist(pa, pb) / max(tb - ta, 0.05) < 20.0 and math.dist(pb, NODE) > 300 and ta > 1.0
            if slow and run_from is None:
                run_from = ta
            elif not slow:
                run_from = None
            if slow and run_from is not None and tb - run_from >= 1.5:
                stalls.append((addr, round(run_from, 1), [round(x) for x in pb]))
                break
    objs = [u for u in s.call("units", "--class", "uOm8639", "--raw", "--limit", "0").get("units", []) if u.get("pos")
            and math.dist(u["pos"], NODE) < 1500]
    closest = min((math.dist(p, o["pos"]) for tr in track.values() for _, p in tr for o in objs), default=-1)
    s.number("closest_to_uOm8639_cm", round(closest))
    if s.read("ini:LP1Test.Lp1ObjNavBlock", 0) in (0, "0", None):
        s.check("both pirates within 3 m of the node at 20 s (LP1: 6 / 105 cm)", near == 2, cm=marks[20.0])
        s.check("no pirate stalls on the way (a crate in its path)", not stalls, stalls=stalls)
