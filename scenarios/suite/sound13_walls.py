r"""Sound13 2026-12-09: LP1's shut-out volume zones (Mission 0 s223: 6 zones, CHECK bit 1, SUCCESS 0, volumes 45 / 45 /
45 / 50 / 30 / 30). LP1 (sSeGenerator 0x00697EC0) plays a sound whose line to the listener crosses such a zone at
volume x SHUTOUT VOLUME / 100. Ours: lp1_sound_amb.py wall_seg writes them as the stage's WALL seg
(lpc\<stage>\sound\wall.seg, redirect of Sound\seg\WALL\aArea_1_08_wall), and lp1_cuelog.cpp / lp1_unitsfx.cpp give our
LP1 SE requests LP2's wall callback (0x01852898 -> 0x0082D360 -> 0x0082D270 -> factor 0x00F506E0). The scenario puts
an Akrid behind s223's west wall of the start yard (zone 0: x 16083..16090, z -55514..-50000, volume 45), listens from
the start yard (east) and then from beside the Akrid, and reads the factor LP2 computes for every voice (door watch on
0x00F506E0, st(0) = the volume in %). Needs: python lp1-port/lp1_sound.py s223 (wall.seg) and the Sound13 DLL."""
import json

NAME = "audio: LP1 shut-out zones (s223 wall: an Akrid behind it plays at 45 %, beside it at 100 %)"
NEEDS = None
TAGS = ("audio", "sound", "lp1", "s223", "sound13", "walls")
XFAIL = None

FACTOR = "0x00F506E0"     # LP2 wall seg factor (float return in st(0), 100 = no wall)


def factors(s, seconds=6):
    r = s.call("watch", FACTOR, seconds, "--max=4000")
    out = []
    try:
        with open(r.get("file") or "") as f:
            for line in f:
                v = json.loads(line).get("st0")
                if v is not None:
                    out.append(round(float(v), 2))
    except OSError:
        pass
    return r.get("calls") or 0, out


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.warp("lp1 223")
    s.party(False)   # the squad would shoot the Akrid
    s.cleanups.append(lambda: s.party(True))
    wall = s.read("@g_sPlanet2Sound.SegUnit_Wall", default=None)
    s.check("1-08 has a wall seg unit", bool(wall) and str(wall).startswith("0x") and not str(wall).startswith("0x00000000"),
            unit=wall)

    # an Akrid on the west side of the wall (spawn 'here' = 3 m ahead of you)
    s.teleport(15200, 300, -53000, settle=1.0)
    r = s.call("spawn", "uAk09", "here")
    s.check("uAk09 spawned west of the wall", bool(r.get("ok")), error=r.get("error"))
    if not r.get("ok"):
        return
    s.sleep(2.0)

    # listener in the start yard (east of the wall): its sounds cross zone 0 -> 45
    s.teleport(19497, 30, -49330, settle=2.0)
    n, f = factors(s)
    s.number("east_calls", n)
    s.number("east_at_45", sum(1 for v in f if v == 45))
    s.check("from the start yard the Akrid behind the wall plays at 45 % (zone 0)", 45 in f,
            values=sorted(set(f))[:8], calls=n)

    # listener beside the Akrid (same side): no wall between -> 100
    s.teleport(15300, 120, -53000, settle=2.0)
    alive = [u for u in (s.units("--class", "uAk09") or []) if u.get("pos", [0])[0] < 16000]
    s.check("the Akrid is still alive west of the wall", bool(alive), units=len(alive))
    n, f = factors(s)
    full = sum(1 for v in f if v == 100)
    s.number("west_calls", n)
    s.number("west_at_100", full)
    s.check("beside the Akrid its sounds play at 100 % (no wall between)", bool(f) and full >= 0.9 * len(f),
            values=sorted(set(f))[:8], calls=n)
