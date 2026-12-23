r"""Break6 2026-12-23 (parity s223-OB16): LP1's data post lamp. LP1 uOm7100::captureUpdate 0x00877DA0: nobody =
om710001 + om710002 group 1 (a faint ring, glow and beam at the cap, on joint 6), taken = om710002 group 0. LP2 asks its
Dataposts list index 0x18 / 0x19 for them; index 0x18 comes while the stage loads (first load: before our stage start,
LP2's white stars stayed; later loads: twinned, queued and dropped at the unload). lp1_fxtwin.cpp keeps a " hold"
rule's requests and asks again 1 s into the stage; the converter holds the one-shot particles (LP2 holds only while
emitting) and puts them on LP1's joint.
Checks: a fresh s104: kept requests asked and held, LP2's own lamp not made, the nobody sets on the post; capture the
post: the taken set made, the nobody sets ended."""
import time

NAME = "s104 data post: LP1's lamp sets on the post after the load; taken swaps them"
NEEDS = None
TAGS = ("lp1", "fx", "post", "break6")
XFAIL = None

POST = (-12346.3, -18335.3, -76.0)


def rule_counts(st):
    out = []
    for r in st.get("rules", []):
        if r.lower().startswith("act_om7100_ikd_dataposts "):
            try:
                out.append(int(r.split("(")[1].split(" ok")[0]))
            except (IndexError, ValueError):
                out.append(None)
    return out   # om710001 (0x18), om710002 g1 (0x18), om710002 g0 (0x19) in twin.txt order


def run(s):
    s.warp("lp1 104", fresh=True)
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.write("dev.keys", 0, undo=False))
    s.sleep(3.0)
    st = s.ok("fxtwin", "status")
    rc = rule_counts(st)
    s.check("the post rules are installed", len(rc) == 3, rules=rc)
    s.check("kept requests asked again and held after the load", (st.get("kept_held") or 0) >= 1,
            asked=st.get("kept_asked"), held=st.get("kept_held"), before_load=st.get("kept_before_load"))
    s.check("the nobody sets made (om710001 + om710002 g1)", len(rc) == 3 and (rc[0] or 0) >= 1 and (rc[1] or 0) >= 1, rules=rc)
    cen = s.call("fxtwin", "census").get("census", [])
    lp2 = sum(e["n"] - e["twinned"] for e in cen if e["key"].lower().startswith("uom7100|18|") and "dataposts" in e["key"].lower())
    s.check("LP2's own lamp (stars) not made after the load", lp2 == 0, lp2_made=lp2)
    ch0 = st.get("children") or 0
    r0 = st.get("replaced") or 0
    s.teleport(POST[0], POST[1] + 135, POST[2] - 170, settle=1.5)
    t0 = time.time()
    taken = None
    while time.time() - t0 < 16 and taken is None:
        s.write("dev.keys", 128, undo=False); time.sleep(0.05)
        s.write("dev.keys", 0, undo=False); time.sleep(0.05)
        rc2 = rule_counts(s.ok("fxtwin", "status"))
        if len(rc2) == 3 and (rc2[2] or 0) >= 1:
            taken = time.time() - t0
    s.write("dev.keys", 0, undo=False)
    s.sleep(1.0)
    st2 = s.ok("fxtwin", "status")
    s.check("captured: the taken set made (om710002 g0, index 0x19)", taken is not None, after_s=taken and round(taken, 1),
            rules=rule_counts(st2))
    s.check("the nobody sets ended on the capture (replace)", (st2.get("replaced") or 0) >= r0 + 2,
            replaced=(st2.get("replaced") or 0) - r0, children_before=ch0, children=st2.get("children"))
