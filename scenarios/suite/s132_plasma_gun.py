"""LP1's plasma gun and energy gun as pickups (EnemyGuns, 2026-12-24). Until then the converted sets of ten stages placed
LP2's Shield (uWp34 variant 0: it unfolds, never shoots) for LP1's "Plasma-Gun" (uWp06), and six stages the same Shield for
LP1's energy gun (uWp03; their files were older than the energy gun's own conversion). Now: s132's plasma gun is LP2's
uWp32 variant 2 (same weapon: energy class, no rounds, shell row WP06_BULLET), it is still one after you pick it up, it
fires and costs thermal energy; s131's three are energy guns. Fails without the change: s132 / s131 place uWp34, and with
[LP1Test] PlasmaGun=0 the gun is the rifle once it lies on the ground."""
NAME = "LP1's plasma gun (s132) is a plasma gun: on the ground, in your hands, fired; s131 places energy guns"
NEEDS = None
TAGS = ("lp1", "s131", "s132", "weapons", "guns", "plasma")
XFAIL = None
PLASMA = 0x04320002
ROW = 0x01880668      # LP2's Wp3202Param


def placed(s, classes=("uWp32", "uWp34", "uWp03")):
    out = []
    for u in s.units("list", "--raw", "--limit", "4000", "--all"):
        if u["class"] in classes:
            a = int(u["addr"], 16)
            if not s.read("@0x%X:u32" % (a + 0x2194)):   # nobody holds it
                out.append((a, s.read("@0x%X:u32" % (a + 0x1C)), u))
    return out


def run(s):
    s.warp("lp1 131", fresh=True)
    s.ok("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.player()
    g = []
    for _ in range(20):   # the area's sets come in a moment after the warp
        g = placed(s)
        if len(g) >= 3:
            break
        s.sleep(0.5)
    s.check("s131: LP1's three energy guns, no Shield", len([1 for _, t, _ in g if t >> 16 == 0x0403]) == 3 and not [1 for _, t, _ in g if t >> 16 == 0x0434],
            types=[hex(t) for _, t, _ in g])

    s.warp("lp1 132", fresh=True)
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.player()
    s.sleep(1.5)
    g = placed(s)
    p = [(a, u) for a, t, u in g if t == PLASMA]
    s.check("s132: LP1's plasma gun lies there as LP2's plasma gun, no Shield", len(p) == 1 and not [1 for _, t, _ in g if t >> 16 == 0x0434],
            types=[hex(t) for _, t, _ in g])
    if not p:
        return
    a, u = p[0]
    x, y, z = u["pos"]
    offered = []
    for dx, dz in ((45, 45), (60, 0), (0, 60), (-45, 45), (-60, 0), (0, -60)):
        s.teleport(x + dx, y + 10, z + dz, settle=1.5)
        offered.append(s.read("@player+0x1FA8:u32") or 0)
        if offered[-1] == a:
            break
    s.check("the pickup is offered", offered[-1] == a, offered=[hex(o) for o in offered], gun=hex(a))
    s.write("rc.press", 9)
    s.sleep(4.0)
    hand = s.read("@player+0x1688:u32") or 0
    s.check("you hold it, and it is still the plasma gun", hand == a and s.read("@0x%X:u32" % (a + 0x1C)) == PLASMA and
            s.read("@0x%X:u32" % (a + 0x2180)) == ROW, hand=hex(hand), type=hex(s.read("@0x%X:u32" % (a + 0x1C)) or 0))
    if hand != a:
        return
    s.check("the HUD calls it PLASMA GUN (LP2's own notice says Rifle)", s.read("hud.handPlasma") == 1, value=s.read("hud.handPlasma"))
    # LP1: 600 a shot every 30 ticks, no factor of its own on weak spots (LP2 65, 25 and x3)
    row, shot = int(s.read("@0x%X:u32" % (a + 0x2184))), 0x01897340
    num = (s.read("@0x%X:f32" % shot), s.read("@0x%X:f32" % (shot + 0x34)), s.read("@0x%X:u8" % (row + 0x1A)))
    s.check("LP1's damage 60, one shot in 30 ticks, x1 on weak spots", num == (60, 1, 30), got=num)
    cd = "@0x%X:f32" % (a + 0x2104)
    top = 0.0
    e0 = s.read("@player+0x18E4:f32")
    s.write("dev.fire", 1, undo=False)
    s.cleanups.append(lambda: s.write("dev.fire", 0, undo=False))
    g0 = s.gnow()
    while s.gnow() - g0 < 1.0:
        top = max(top, s.read(cd) or 0.0)
        s.sleep(0.02)
    s.write("dev.fire", 0, undo=False)
    s.sleep(0.5)
    e1 = s.read("@player+0x18E4:f32")
    s.number("teng_for_a_1_s_burst", round(e0 - e1, 1))
    s.check("it fires on thermal energy", e0 - e1 > 5, before=e0, after=e1)
    s.check("the pause after a shot is LP1's 30 ticks", 25.5 < top <= 30.5, longest_seen=round(top, 1))
    s.warp("lp2 1 1")
    s.sleep(2.0)
    num = (s.read("@0x%X:f32" % shot), s.read("@0x%X:f32" % (shot + 0x34)), s.read("@0x%X:u8" % (ROW + 0x1A)))
    s.check("LP2's stage: LP2's own plasma gun", num == (65, 3, 25), got=num)
