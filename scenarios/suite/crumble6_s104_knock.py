r"""Crumble6 2026-11-29 (s104-WC03 over-breaking): LP1 gives an object no damage from a knock-only attack volume (attack
data damage 0: the roof Akrid's landing, r 28.6 m, and every Akrid attack volume, LP1 target 0x10); it only knocks it
(LP1 hitlog, game\LP1o: uOm8653 / 860e / 8601 / 8613 0 from each; the panels rno 0x00010301). lp1_break gave every
uShellA3 BreakExplosion: the landing alone took 300 off both uOm8653 panels in every tour. Now a knock-only volume is
ignored ([LP1Test] BreakKnockVolumes=0); real blasts (grenades, rockets, a drum's 0x23 / target 0x4) still count."""
import time
NAME = "s104: the roof Akrid's landing knocks the warehouse panels without damaging them (LP1)"
NEEDS = "lp1 104"
TAGS = ("lp1", "objects", "crumble6", "breakables")
XFAIL = None


def panels(s):
    return [o for o in s.ok("mission", "break").get("objects", []) if o.get("cls") == "uOm8653" and o.get("breakable")]


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    p0 = panels(s)
    s.check("both uOm8653 panels stand at LP1's life 500", len(p0) == 2 and all(o.get("life") == 500 for o in p0),
            life=[o.get("life") for o in p0])
    k0 = s.ok("mission", "break").get("knock_volumes_ignored", 0)
    s.teleport(-14437, -17140, -9693, settle=0.5)   # into the warehouse: zone s10 wakes group 42 (the roof Akrid)
    t0 = time.time()
    while time.time() - t0 < 16:
        if s.ok("mission", "crumble").get("roof_piece") == "done":
            break
        s.sleep(0.25)
    s.sleep(2.0)
    c = s.ok("mission", "crumble")
    s.check("the roof Akrid landed (the uOm8601 under it broke)", c.get("roof_piece") == "done", roof=c.get("roof_piece"))
    b = s.ok("mission", "break")
    k = b.get("knock_volumes_ignored", 0) - k0
    s.number("knock-only volumes ignored", k)
    s.check("knock-only volumes (the landing's among them) were seen and ignored (LP1: knock, 0 damage)", k > 0, ignored=k)
    p1 = panels(s)
    s.check("both panels still at life 500 and unbroken (ours: 200 / 500 after the landing before)",
            len(p1) == 2 and all(o.get("life") == 500 and o.get("present", True) for o in p1),
            life=[o.get("life") for o in p1], present=[o.get("present") for o in p1])
