r"""Break4 2026-12-22 (parity s104-WC02 / s104-WC04 / s104-EN04): the s104 roof Akrid's entrance, LP1's effects.
* LP1 uAk00::state10 (0x00734C90) step 7 (the landing) spawns vfunc_467 = 0x4000042 `ak0018` at the unit with the ground
  material (every instance is material -1): the snow / dust puffs + dark grit of the landing. Ours: lp1_fxtwin.py WHOLE
  converts it, lp1_audit.cpp spawns it at its step 8 (`audit: roof Akrid landing ak0018 spawned`), [LP1Test] RoofLandFx.
  Before: never made (Parity7: LP1 1 per tour, ours 0).
* `ak0020` (uAk00 drool) has 3 type-6 strands on lp2000's ribbon cells; drawn as sprites they were a purple spiky disc
  over the roof burst (work\scratch\break1\b4\roof_before.jpg). lp1_fxtwin.py leaves them out: the converted set has 4
  elements (was 7).
Checks: the burst comes, ak0018 is spawned once at the landing (near the floor under the roof hole), ak0020.efl has 4
elements."""
import os
import struct
import time
NAME = "s104 roof Akrid: LP1's landing burst ak0018 at the landing, no lp2000 drool discs (ak0020)"
NEEDS = "lp1 104"
TAGS = ("lp1", "crumble", "effects", "break4")
XFAIL = None


def logs(s, seq, text):
    r = s.call("events", "since", seq, "--kind", "lp1_log", "--match", "text=*%s*" % text, "--limit", "4000")
    return [e.get("text", "") for e in r.get("events", []) if text in e.get("text", "")]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    efl = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "game", s.copy, "nativePC", "lpc", "fx",
                       "twin", "ak0020.efl")
    n = struct.unpack_from("<I", open(efl, "rb").read(), 12)[0] if os.path.exists(efl) else -1
    s.check("ak0020.efl without the lp2000 strands (4 elements, was 7)", n == 4, elements=n)
    seq = s.event_seq()
    s.teleport(-14437, -17140, -9693, settle=0.5)   # zone s10 wakes the roof Akrid
    t0, burst = time.time(), None
    while time.time() - t0 < 14 and burst is None:
        if s.ok("mission", "crumble").get("roof_piece") != "-":
            burst = round(time.time() - t0, 2)
        s.sleep(0.1)
    s.check("the roof burst came (13/1)", burst is not None, at=burst)
    land = []
    t1 = time.time()
    while time.time() - t1 < 15 and not land:
        land = logs(s, seq, "roof Akrid landing ak0018")
        s.sleep(0.25)
    s.check("ak0018 spawned at the landing", bool(land) and "spawned" in land[0] and "NOT" not in land[0],
            line=land[0] if land else None, after=round(time.time() - t1, 1))
    s.sleep(3.0)
    land = logs(s, seq, "roof Akrid landing ak0018")
    s.check("only once (LP1: 1 per entrance)", len(land) == 1, count=len(land))
    if land:
        try:
            x, y, z = (float(v) for v in land[0].rsplit(" at ", 1)[1].split()[:3])
        except (ValueError, IndexError):
            x = y = z = None
        s.check("at the warehouse floor under the roof hole (y ~ -17160)", y is not None and -17400 < y < -16900,
                pos=(x, y, z))
