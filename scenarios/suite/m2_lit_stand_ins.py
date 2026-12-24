r"""Doors1 2026-12-24: Mission 2's LP1-only street pieces are lit like LP1's units (lp1_doors.py LIT_UNITS; lp1_lit_stand_ins.py is the
same for Missions 0 and 1). s102: 29 pieces (shop signs uOm861b..e, street lamps uOm8620, street signs uOm8621..8629, dead soldiers
uOm8200; LP1 has 8 more that it never draws, LP1_NEVER_DRAWN), s105: 2. More units at once than anywhere else: every one needs its own light point.
1. s102: all 29 are lit units; a dead soldier in the sun is bright, two shop signs in the shade are dark (the flat grey: the reverse)
2. all 29 light points sit where LP1's do (read live in LP1d 2026-12-23; the leaning lamps' points are 6 m up the pole)
3. s105's two pieces stand there and are lit
4. s124's windows are still the flat stand-ins (lit they were further from LP1: all of s124 is too bright)
5. DoorLit=0 and a reload: flat again, and they fail rule 1's pictures.
Pictures: camera on the middle of the object's box, real LP1 at the same pose, filter 1 / 1."""
import importlib.util
import os

NAME = "Mission 2's shop signs, street lamps and dead soldiers are lit like LP1's"
NEEDS = None
TAGS = ("lp1", "s102", "s105", "s124", "look", "objlight", "doorslit", "stage2")
XFAIL = None

# LP1's light points in the world (unit +0x2A0), s102: (class, x, y, z)
POINTS = (("uOm8628", 31735, -15851, 12194), ("uOm861c", 31573, -15532, 12207), ("uOm861d", 31189, -15881, 9877),
          ("uOm861e", 31215, -15226, 9860), ("uOm8623", 29627, -16189, 9623), ("uOm8620", 29085, -15995, 8747),
          ("uOm8200", 28345, -16539, 6876), ("uOm861b", 28336, -15847, 6578), ("uOm8620", 27748, -16384, 6712),
          ("uOm8620", 27548, -16335, 6785), ("uOm8627", 27046, -16757, 6784), ("uOm8620", 23484, -16662, 5892),
          ("uOm8200", 23222, -17201, 3894), ("uOm8620", 25611, -16602, 1304), ("uOm861b", 17459, -16290, -690),
          ("uOm861d", 17460, -16722, -695), ("uOm8620", 15813, -16512, -3304), ("uOm861c", 13926, -16468, -4211),
          ("uOm8628", 10012, -17008, 249), ("uOm8624", 10521, -17071, -2103), ("uOm8629", 10168, -16756, -2084),
          ("uOm8620", 10883, -16215, -4543), ("uOm8200", 9636, -16432, -6104), ("uOm8628", 2352, -16882, 1995),
          ("uOm8620", -244, -16453, 957), ("uOm861e", -4564, -16045, -2960), ("uOm8624", -6928, -16733, -3210),
          ("uOm8620", -8772, -16448, -1685), ("uOm8200", -9096, -16833, -4378))


def _base():
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lp1_lit_stand_ins.py")
    spec = importlib.util.spec_from_file_location("lp1_lit_stand_ins", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def run(s):
    B = _base()
    L = B._light()
    for a in ("god", "notarget"):
        s.call("cheat", a, "on")
        s.cleanups.append(lambda a=a: s.call("cheat", a, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("write", "shot.hideHud", 0))

    def pictures(ds):
        by = {d["n"]: d for d in ds}
        out = []
        for n, view, name, lp1 in ((3, B.soldier_view, "dead soldier in the sun", 169.0), (8, B.view_of, "green cafe sign in the shade", 36.0),
                                   (10, B.view_of, "blue record shop sign in the shade", 21.0)):
            v = view(s, by[n], name, lp1)
            out.append((v, B.luma(s, L, v)))
        return out

    ds = B.load(s, "102", True)
    s.check("LP1's plain picture is on (no filter)", L.plain_look(s))
    s.check("1. s102: 29 lit units, all drawn", len(ds) == 29 and all(d["lit"] and d["drawn"] for d in ds), n=len(ds), lit=sum(bool(d["lit"]) for d in ds))
    for v, y in pictures(ds):
        s.check("1. %s: as bright as LP1's (within %d levels)" % (v[0], B.LIMIT), B.near(v, y), luma=y, lp1=v[4])
    left, worst = list(POINTS), 0.0
    for d in ds:
        q = [(max(abs(a - b) for a, b in zip(d["light_point"], p[1:])), p) for p in left if p[0] == d["cls"]]
        if not q:
            worst = 1e9
            break
        g, p = min(q)
        left.remove(p)
        worst = max(worst, g)
    s.check("2. every piece is lit from LP1's point (within 5 cm)", worst <= 5 and not left, worst_cm=round(worst, 1), pieces=len(ds))

    ds = B.load(s, "105", True)
    s.check("3. s105: LP1's two pieces stand there, lit", sorted(d["cls"] for d in ds) == ["uOm8620", "uOm8622"] and all(d["lit"] and d["drawn"] for d in ds),
            pieces=[d["cls"] for d in ds])
    ds = B.load(s, "124", True)
    s.check("4. s124: 26 windows, flat for now", len(ds) == 26 and all(d["drawn"] and not d["lit"] for d in ds), n=len(ds))

    ds = B.load(s, "102", False)
    p = pictures(ds)
    s.check("5. DoorLit=0: all flat, and the pictures are wrong again", not any(d["lit"] for d in ds) and not any(B.near(v, y) for v, y in p),
            pictures={v[0]: [y, v[4]] for v, y in p})
