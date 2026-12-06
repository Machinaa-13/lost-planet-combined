"""Fx3 (2026-12-02): LP1's own unit / weapon effect sets at LP2's effect requests on LP1 stages (lp1_fxtwin.cpp).
At the s104 start you hold LP1's machine gun: one burst must make LP1's muzzle set wp0100 (group 0: yours) per shot on
the muzzle joint and NO LP2 shot list (sht_wp01_and_Masgun / _PC / machinegun_muzl); the bullets' hits make LP1's
sh0001 group 0 (a unit) or sh0003 group 1 by the surface (the scene, Fx4: uShell00::vfunc_94) where LP2 asked for
grn_sh0000_and_masgun. notes\\engine\\effects.md "LP1 unit / weapon ... (Fx3)".
Needs: python lp1-port/lp1_fxtwin.py (lpc\\fx\\twin)."""
import time

NAME = "LP1 unit / weapon effect sets instead of LP2's (s104 MG burst)"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "fx3")
XFAIL = None


def rule(st, lp2, lp1=None):   # Fx4: the made count of every rule for that LP2 list (or for one LP1 set)
    n, seen = 0, False
    for r in st.get("rules", []):
        if r.startswith(lp2 + " ") and (lp1 is None or (" -> %s (" % lp1) in r):
            seen = True
            try:
                n += int(r.split("(")[1].split(" ok")[0])
            except (IndexError, ValueError):
                pass
    return n if seen else None


def run(s):
    st = s.ok("fxtwin", "status")
    s.check("fxtwin on with its rules (lpc\\fx\\twin\\twin.txt)", st.get("enabled") == 1 and len(st.get("rules", [])) > 10,
            rules=len(st.get("rules", [])), want="python lp1-port/lp1_fxtwin.py")
    if st.get("stage") != "s104":
        s.warp("lp1 104")
        st = s.ok("fxtwin", "status")
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("write", "dev.fire", 0))
    s.ok("fxtwin", "census", "reset")
    w0, h0 = rule(st, "sht_wp01_and_masgun") or 0, rule(st, "grn_sh0000_and_masgun") or 0
    s.ok("write", "dev.fire", 1)
    time.sleep(1.5)
    s.call("write", "dev.fire", 0)
    s.sleep(1.0)
    st = s.ok("fxtwin", "status")
    cen = s.ok("fxtwin", "census").get("census", [])
    w1, h1 = rule(st, "sht_wp01_and_masgun") or 0, rule(st, "grn_sh0000_and_masgun") or 0
    shots = sum(e["n"] for e in cen if "sht_wp01_and_masgun" in e["key"].lower())
    lp2made = sum(e["n"] - e["twinned"] for e in cen if "sht_wp01_and_" in e["key"].lower())
    hits = sum(e["n"] for e in cen if "grn_sh0000_and_masgun" in e["key"].lower())
    s.number("shots", shots); s.number("wp0100_made", w1 - w0); s.number("hit_requests", hits); s.number("hit_sets_made", h1 - h0)
    s.number("scene_hits", st.get("scene_hits") or 0)
    s.number("sh0003_made", rule(st, "grn_sh0000_and_masgun", "sh0003") or 0)
    s.check("a burst fired (LP2 asked for its shot effect)", shots >= 3, shots=shots)
    s.check("every shot made LP1's wp0100 (LP1 uWp01::vfunc_348: one set per shot)", w1 - w0 >= shots and shots > 0,
            made=w1 - w0, shots=shots)
    s.check("no LP2 shot list made on the LP1 stage", lp2made == 0, lp2=lp2made)
    if hits:
        s.check("every hit made LP1's sh0001 (unit) or sh0003 (scene)", h1 - h0 >= hits, made=h1 - h0, hits=hits)
    s.check("no LP1 set failed to spawn", "failed" not in " ".join(r for r in st.get("rules", []) if " 0 failed" not in r),
            rules=st.get("rules"))
