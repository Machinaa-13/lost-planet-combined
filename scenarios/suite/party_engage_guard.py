r"""Cine9 2026-12-22 (unit-list sweep after m01-CS18). party.cpp scales the partners' view / detect distance by writing
through uCharacterBase +0x17F0 of every unit on move line 13; it now asks for the class size first (unitclass.h UnitHas).
This checks the guard doesn't shut the real partners out: coop.engage 1 -> 2 doubles both distances of every partner."""
NAME = "partner engage range still reaches the partners (class-size guard)"
NEEDS = None
TAGS = ("party", "frozenguard")
XFAIL = None
OFF = (0x170, 0x178)


def u32(s, a):
    return s.read("@0x%X:u32" % a) or 0


def values(s):
    out = {}
    u = u32(s, u32(s, 0x018D0CD0) + 0x20 + 13 * 0x18 + 0xC)
    for _ in range(16):
        if not u:
            break
        cp = u32(s, u + 0x17F0)
        if cp:
            out[u] = [s.read("@0x%X:i32" % (cp + o)) for o in OFF]
        u = u32(s, u + 0xC)
    return out


def run(s):
    s.warp("lp1 223")
    s.sleep(2)
    old = s.read("coop.engage")
    s.cleanups.append(lambda: s.write("coop.engage", old))
    s.write("coop.engage", 1.0)
    s.sleep(1.0)
    a = values(s)
    s.write("coop.engage", 2.0)
    s.sleep(1.0)
    b = values(s)
    moved = [u for u in a if u in b and all(x > 0 and abs(y - 2 * x) <= 2 for x, y in zip(a[u], b[u]))]
    s.number("partners_scaled", len(moved))
    s.check("coop.engage 2 doubles view and detect of the partners (3)", len(moved) >= 3, one=list(a.values()), two=list(b.values()))
