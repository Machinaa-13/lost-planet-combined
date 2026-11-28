"""Lumen6 (2026-11-26): s104 camera weather tiles switch off where real LP1's do (the s104 grey veil, parity s104-VI01 /
VI02 / VI08 / VI09). LP1 stops a weather tile when the segment camera -> tile centre hits the WALK collision (atari,
faces with attribute & 0x63000); ours used the bullet collision (tama), whose snow ground (0x80000100 / 0x80000200)
never passes the mask, so the tile under the camera and the tiles into a slope kept putting haze between the camera
and the ground. lp1_effects.py ray_collision (col.bin) now uses atari.
Indoor 2026-11-28: LP1's list mask 2 is tama after all (rScrList mPara2 2), with LP1's special-face attribute rule
(0x0043AFB0), under which tama's snow faces DO block; col.bin holds that set now and gives the same s8 tiles.
Ground truth (real LP1 in game\\LP1d, live haze counts per tile unit, work\\scratch\\lumen6\\lp1_count.py): at review view
s8 with the game camera looking the free camera's way (yaw -135) LP1 has tiles 1, 6, 7, 8 and one back tile off,
tile 0 / 3 / 4 / 5 on. Checks the same here (fx indoor status core_tiles_on bits), plus the Small haze near fade.
Needs the s104 effect data from lp1_effects.py (col.bin)."""
import math
NAME = "s104 weather tiles off where LP1's are (walk-collision camera ray), Small haze near fade"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "weathertiles")
XFAIL = None

GOTO = (-7231.0, -12654.0, -26768.0)   # review view s8's stand point (lp1ref\views\s104.txt)
YAW = -135.0                           # game camera looking along the s8 free camera's direction


def camyaw(s):
    c = s.ok("read", "camera"); p, t = c["pos"], c["target"]
    return math.degrees(math.atan2(t[0] - p[0], t[2] - p[2]))


def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.teleport(*GOTO, settle=3.0)
    s.cleanups.append(lambda: s.call("write", "dev.turn", "0"))
    for _ in range(10):   # turn the game camera (dev.turn: + = yaw down)
        d = (YAW - camyaw(s) + 180) % 360 - 180
        if abs(d) < 3:
            break
        rate = 60.0 if abs(d) > 20 else 15.0
        s.call("write", "dev.turn", "%g" % (-rate if d > 0 else rate)); s.sleep(abs(d) / rate)
        s.call("write", "dev.turn", "0"); s.sleep(0.6)
    s.number("camera_yaw", round(camyaw(s), 1))
    s.sleep(2.0)
    st = s.ok("fx", "indoor", "status")
    bits = int(st.get("core_tiles_on", 0))
    on = [k for k in range(11) if bits >> k & 1]
    s.number("tiles_on", len(on))
    fx = s.ok("fx", "status")
    if not fx.get("ray_faces"):
        s.check("no col.bin in this copy (run lp1_effects.py --stage s104): tile checks skipped", True)
        return
    s.check("LP1's off tiles are off: 1 (9 m ahead), 6 (5 m below), 7 / 8 (ahead to the sides)",
            not any(bits >> k & 1 for k in (1, 6, 7, 8)), on=on, want="none of 1, 6, 7, 8")
    s.check("LP1's on tiles are on: 0 (3 m ahead), 3 / 4 (sides), 5 (above)",
            all(bits >> k & 1 for k in (0, 3, 4, 5)), on=on, want="0, 3, 4, 5")
    if fx.get("weather_particles") == "Small" and float(fx.get("haze_near", 0)) > 0:
        s.ok("fx", "status"); s.sleep(0.5)
        s.check("Small: haze puffs in front of the lens are faded", s.ok("fx", "status").get("haze_near_faded", 0) > 0)
