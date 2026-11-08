"""Lumen3 (2026-11-06): LP1's filter only inside interiors (src\\lp1\\lp1_interior.cpp, notes\\lp1-look.md "Interiors").
s104 with the free camera: outside (street a02) the interior filter weight is 0 and the colour-correct tone curves are the
scheduler's; inside the warehouse (garage a08) it is 1; walking through the warehouse's big door (time paused, one game
update per step) the weight changes smoothly (no step > 0.15, 0.5-1.0 s from one end to the other) both ways.
Switches (Lumen3 2026-11-07): [LP1Look] InteriorFilter=0 switches the inside part off in either mode (with LP1Filter=1,
the default, the outside LP1 curves then apply inside too: look still active); LP1Filter=0 switches the LP1 look off
(inside-only 11-06 filter left, still steered by InteriorFilter). "applied" = the inside share now in the curves."""
NAME = "LP1 filter inside interiors only (s104 warehouse doorway)"
NEEDS = "lp1 104"
TAGS = ("lp1", "render", "look")
XFAIL = None

OUT = (-3000, -17000, 4000, -8000, -17500, 0)              # a02 street, outside
IN = (-13800, -16700, -11300, -12500, -17000, -12800)       # a08 garage, inside
# the warehouse's big door: lp1_interior grid, path from (-13800, -11300) at 100 degrees (+z): inside up to ~24 m,
# outside after; the camera walks it at eye height, looking along the path
DOOR_IN = (-14140, -16930, -9330)
DOOR_OUT = (-14660, -16930, -6370)


def status(s):
    return s.ok("interior")


def pose(s, eye, look):
    s.ok("freecam", "pose", *[round(v) for v in eye], *[round(v) for v in look])


def walk(s, a, b, steps, per_step):
    """camera from a to b in `steps` poses, `per_step` game updates (1/30 s each) after each: applied weights"""
    d = [b[i] - a[i] for i in range(3)]
    look = [b[i] + d[i] for i in range(3)]
    out = []
    for k in range(steps + 1):
        p = [a[i] + d[i] * k / steps for i in range(3)]
        pose(s, p, look)
        s.step(per_step, 1.0)
        out.append(status(s)["applied"])
    return out


def smooth_check(s, name, ws, start, end):
    jumps = [abs(ws[i + 1] - ws[i]) for i in range(len(ws) - 1)]
    s.number(name + "_max_step", round(max(jumps), 3))
    s.check(name + ": starts at %g, ends at %g" % (start, end), abs(ws[0] - start) < 0.02 and abs(ws[-1] - end) < 0.02,
            first=ws[0], last=ws[-1])
    s.check(name + ": smooth (no step > 0.15 per 1/30 s)", max(jumps) <= 0.15, max_step=max(jumps), weights=[round(w, 2) for w in ws])
    mono = all(ws[i + 1] >= ws[i] - 1e-4 for i in range(len(ws) - 1)) if end > start else \
        all(ws[i + 1] <= ws[i] + 1e-4 for i in range(len(ws) - 1))
    s.check(name + ": one direction (no flicker)", mono)


def run(s):
    st = status(s)
    if not s.check("interior data loaded for s104", st.get("loaded") and st.get("stage") == "s104", why=st.get("why")):
        return
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.ok("interior", "force", "off")
    s.ok("freecam", "on"); s.cleanups.append(lambda: s.call("freecam", "off"))

    pose(s, OUT[:3], OUT[3:]); s.sleep(1.5)
    o = status(s)
    s.check("outside (street): weight 0", o["target"] == 0 and o["applied"] == 0, target=o["target"], applied=o["applied"])
    pose(s, IN[:3], IN[3:]); s.sleep(1.5)
    i = status(s)
    s.check("inside (warehouse): weight 1 x strength", i["target"] == 1 and abs(i["applied"] - i["strength"]) < 1e-3,
            target=i["target"], applied=i["applied"], strength=i["strength"])

    # doorway, both ways: the camera crosses it 1 m per game update, then holds; the weight is read every update
    s.pause(); s.cleanups.append(lambda: s.call("time", "resume"))
    pose(s, DOOR_IN, DOOR_OUT); s.step(45, 1.0)
    ws = walk(s, DOOR_IN, DOOR_OUT, 30, 1)
    for _ in range(40):
        s.step(1, 1.0); ws.append(status(s)["applied"])
    first0 = next((k for k, w in enumerate(ws) if w < 0.98), None)
    last1 = next((k for k, w in enumerate(ws) if w <= 0.02), None)
    if first0 is not None and last1 is not None:
        s.number("out_blend_s", round((last1 - first0 + 1) / 30.0, 2), " s")
        s.check("walking out: blend takes 0.5-1.0 s", 0.5 <= (last1 - first0 + 1) / 30.0 <= 1.05, frames=last1 - first0 + 1)
    smooth_check(s, "walking out", ws, ws[0], 0.0)
    ws2 = walk(s, DOOR_OUT, DOOR_IN, 30, 1)
    for _ in range(40):
        s.step(1, 1.0); ws2.append(status(s)["applied"])
    smooth_check(s, "walking in", ws2, 0.0, ws2[-1])
    s.check("walking in: back to full", abs(ws2[-1] - i["strength"]) < 1e-3, last=ws2[-1])
    s.resume()

    # switch: [LP1Look] InteriorFilter=0 (reload re-reads the ini at once)
    s.ini("LP1Look.InteriorFilter", 0); s.ok("interior", "reload")
    s.cleanups.append(lambda: s.call("interior", "reload"))
    s.sleep(1.5)
    off = status(s)
    s.check("InteriorFilter=0: weight 0 inside", off["enabled"] == 0 and off["applied"] == 0, applied=off["applied"])
    if off.get("look") and off.get("lp1filter"):
        s.check("InteriorFilter=0 with LP1Filter=1: LP1's outside look still on", off.get("look_active") is True,
                look_active=off.get("look_active"))
    s.ini("LP1Look.InteriorFilter", 1); s.ok("interior", "reload")
    s.sleep(1.5)
    on = status(s)
    s.check("InteriorFilter=1: back inside", on["applied"] > 0.99 * on["strength"], applied=on["applied"])
    # Lumen3 2026-11-07: LP1Filter=0 = no LP1 look at all; the 11-06 inside-only filter stays (InteriorFilter=1)
    s.ini("LP1Look.LP1Filter", 0); s.ok("interior", "reload")
    s.sleep(1.5)
    nl1 = status(s)
    s.check("LP1Filter=0: look off, exposure back", not nl1.get("look_active") and not nl1.get("exposure_fixed"),
            look_active=nl1.get("look_active"), exposure_fixed=nl1.get("exposure_fixed"))
    s.check("LP1Filter=0: the inside-only filter still applies inside", nl1["applied"] > 0.99 * nl1["strength"],
            applied=nl1["applied"])
    s.ini("LP1Look.LP1Filter", 1); s.ok("interior", "reload")
