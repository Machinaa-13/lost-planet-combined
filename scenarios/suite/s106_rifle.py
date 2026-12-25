"""Your rifle on LP1 stages has LP1's numbers (Guns 2026-12-24; src\\lp1\\lp1_guns.cpp, [LP1Test] GunsLp1).
Real LP1 (LP1b, s106, pinned pirates with 675 life): body 480 a hit = 2 hits (3 of 3; 500 on Normal: 2 as well), any head hit kills (3 of 3, also with
50000 life); Dongo back 480 x 6. LP2's own rifle: 75 a hit, head x10. The rifle first lies in s106 (none in Missions 0 / 1)."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NAME = "Your rifle on LP1 stages: 48 a hit, a pirate takes two in the body or one in the head"
NEEDS = None
TAGS = ("lp1", "s106", "guns", "rifle")
XFAIL = None
RIFLE = 0x04320000


def u16(s, a):
    return s.read("@0x%X:u8" % a) + 256 * s.read("@0x%X:u8" % (a + 1))


def pirates(s):
    """unhurt ones"""
    out = []
    for u in s.units("list", "--class", "uHm43", "--raw", "--limit", "100"):
        a = int(u["addr"], 16)
        if (u.get("life") or 0) > 1 and u["life"] == u["lifeMax"] and s.read("@0x%X:u8" % (a + 0xCD0)) == 3:
            out.append(u)
    return out


def alive(s, addr):
    for u in s.units("list", "--class", "uHm43", "--raw", "--limit", "100"):
        if int(u["addr"], 16) == addr:
            return u.get("life") or 0
    return 0


def joint(s, a, bone):
    """a bone's place in the world (bone 11 = head, 2 = belly)"""
    remap, arr = s.read("@0x%X:u32" % (a + 0x258)), s.read("@0x%X:u32" % (a + 0x254))
    j = int(arr) + s.read("@0x%X:u8" % (int(remap) + bone)) * 0x90 + 0x80
    return [s.read("@0x%X:f32" % (j + 4 * i)) for i in range(3)]


def kill(s, u, bone, me, most=8):
    """shots that hit until he is dead, and the damage of each"""
    a = int(u["addr"], 16)
    at = (me[0], me[1], me[2] + 800)
    s.ok("mission", "tough", "pin", u["addr"], *at, 180)
    s.sleep(1.2)
    drops, was = [], alive(s, a)
    for _ in range(most):
        _aim.aim(s, joint(s, a, bone), tol=0.4)
        _aim.aim(s, joint(s, a, bone), tol=0.3, timeout=2.0)   # he moves
        s.write("dev.fire", 1, undo=False)
        s.sleep(0.15)
        s.write("dev.fire", 0, undo=False)
        s.sleep(1.2)
        now = alive(s, a)
        if now < was:
            drops.append(round(was - now, 1))
            s.sleep(2.5 if now > 0 else 0)   # he fell: up again (LP1 and LP2: half damage while he lies)
        was = now
        if now <= 0:
            break
    s.call("mission", "tough", "pin", "off")
    return drops, was <= 0


def run(s):
    s.cleanups += [lambda: s.call("cheat", "notarget", "off"), lambda: s.call("cheat", "god", "off"),
                   lambda: s.party(True), lambda: s.call("mission", "tough", "auto"), lambda: s.call("mission", "guns", "on"),
                   lambda: s.call("mission", "tough", "pin", "off")]
    s.warp("lp1 106", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.party(False)
    s.ok("mission", "tough", "humans", "1", "bots", "0")
    s.player()
    s.sleep(1.5)
    lie = [u for u in s.units("list", "--class", "uWp32", "--raw", "--limit", "50") if s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x1C)) == RIFLE
           and not s.read("@0x%X:u32" % (int(u["addr"], 16) + 0x2194))]
    s.check("LP1's rifle lies in s106", len(lie) >= 1, n=len(lie))
    if not lie:
        return
    a = int(lie[0]["addr"], 16)
    x, y, z = lie[0]["pos"]
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-45, 45), (-60, 0), (0, -60)):
        s.teleport(x + dx, y + 10, z + dz, settle=1.5)
        if (s.read("@player+0x1FA8:u32") or 0) == a:
            break
    s.write("rc.press", 9)
    s.sleep(4.0)
    s.check("you hold it", (s.read("@player+0x1688:u32") or 0) == a)
    row = int(s.read("@0x%X:u32" % (a + 0x2184)))
    s.check("18 ticks between shots, 6 rounds in the magazine (LP2 25 and 3)", u16(s, row + 0x1A) == 18 and
            u16(s, row + 0x32) == 60, interval=u16(s, row + 0x1A), magazine=u16(s, row + 0x32))
    s.check("LP1's 25 rounds are in it, 6 of them in the magazine (LP2 20 and 3)", (u16(s, a + 0x20FE), u16(s, a + 0x20FC)) == (250, 60),
            rounds=u16(s, a + 0x20FE), magazine=u16(s, a + 0x20FC))
    s.sleep(2.0)
    lf = sorted({round(u["lifeMax"], 1) for u in s.units("list", "--class", "uHm43", "--raw", "--limit", "100") if (u.get("life") or 0) > 1})
    s.check("every pirate has 50 life, the woken ones too (LP1 500; a second factor made them 20.8)", lf == [50], lives=lf)
    me = s.read("player.pos")
    got = {}
    for guns in ("on", "off"):
        s.ok("mission", "guns", guns)
        for part, bone in (("body", 2), ("head", 11)):
            hs = pirates(s)
            if not hs:
                break
            got[guns, part] = kill(s, hs[0], bone, me) + (hs[0].get("life"),)
            s.sleep(1.0)
    s.ok("mission", "guns", "on")
    for k, v in got.items():
        s.number("%s_%s" % ("ours" if k[0] == "on" else "lp2", k[1]), "%d hits %s dead=%s life=%s" % (len(v[0]), v[0], v[1], v[2]))
    b, h = got.get(("on", "body")), got.get(("on", "head"))
    s.check("body: 48 a hit, two hits kill a pirate (50 life; LP1 480 of 500)", bool(b) and b[1] and len(b[0]) == 2 and b[0][0] == 48.0, got=b)
    s.check("head: the first hit kills (LP1)", bool(h) and h[1] and len(h[0]) == 1, got=h)
    s.warp("lp2 1 1")
    s.sleep(3.0)
    s.check("LP2's stage: LP2's rifle row and shot untouched", s.read("@0x018947F0:f32") == 75.0 and s.read("@0x01894820:f32") == 10.0 and
            u16(s, 0x0187DF22) == 25, dmg=s.read("@0x018947F0:f32"), head=s.read("@0x01894820:f32"), interval=u16(s, 0x0187DF22))
