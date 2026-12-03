r"""Map104 2026-12-02: after its landing the s104 roof Akrid (uAk00 variant 5, group 42) stays in the warehouse, as in all
6 LP1 references (x -14034..-12982, z -12905..-11532 while you go on to the canyon). Ours followed you out and could
fall out of the map (13/2 early). lp1_audit.cpp holds it in the hall ([LP1Test] RoofAkridStay)."""
import time
NAME = "s104: the roof Akrid stays in the warehouse after you leave"
NEEDS = "lp1 104"
TAGS = ("lp1", "map104", "akrid")
XFAIL = None
X0, X1, Z0, Z1 = -14952, -12934, -13375, -9793


def roof(s):
    for u in s.call("dev", "units").get("units", []):
        if u.get("class") == "uAk00" and u.get("group") == 42 and not u.get("dormant"):
            return u
    return None


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    for p in ((-15761, -17239, -3067), (-17111, -17144, -5538), (-14437, -17140, -9693)):
        s.teleport(*p, settle=3.0)
    s.sleep(14.0)                                   # the entrance and the landing (LP1 ~7 s)
    u = roof(s)
    s.check("the roof Akrid is down in the hall", bool(u) and u["pos"][1] < -16500, u=u and u.get("pos"))
    s.teleport(-12343, -17298, -14986, settle=2.0)  # s1: out of the south door
    s.teleport(-11316, -17137, -17252)              # s11 (ours' Akrid used to follow here)
    out = []
    for i in range(10):
        s.sleep(3.0)
        u = roof(s)
        if not u:
            break
        x, y, z = u["pos"]
        out.append((round(x), round(y), round(z)))
    s.number("positions", str(out))
    s.check("still alive / present after 30 s", bool(u), n=len(out))
    s.check("never outside the hall box", all(X0 - 5 <= x <= X1 + 5 and Z0 - 5 <= z <= Z1 + 5 for x, _, z in out), out=out)
    s.check("never fell", all(y > -17600 for _, y, _ in out), out=out)
