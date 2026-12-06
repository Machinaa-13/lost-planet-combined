r"""Map223b 2026-12-04 (parity s223-WC01): the walkway door's lock panel turns blue when the door opens, as LP1.
LP1's open-state lamp set om831700 group 1 lays a blue type-2 quad over the screen of the lock panel (LP1 level
geometry s223-02, material s223-BM-s). lp1_doorlamps.py finds the screens in the level mesh and writes
lpc\s223\lockscreens.txt + one lockscreen_<set>_<n>.efl per screen; lp1_doorlamps.cpp spawns it at the screen while
the door's open synchro bit is set ([LP1Test] LockScreens=1). LP1 shot: work\scratch\parity\events\s223\
walkway_door_after9_lp1.jpg (blob ~ (6, 43, 225)); ours work\scratch\map223b\shots\w3_cmp.png.
  1. shut: no lock screen; the panel's screen is red / pink (blue pixels on it: few).
  2. mission flag 14/0 (the leader's lock): both screens of the walkway door come on (lp1_log), the front panel's
     screen is mostly deep blue in a straight view (blue >> red, green)."""
NAME = "s223 walkway lock panel screen turns blue when the door opens (LP1 open-state quad on the level panel)"
NEEDS = None
TAGS = ("lp1", "s223", "door", "lockscreen", "map223b")
XFAIL = None

FRONT = (17619, 1636, -50600, 17619, 1633, -50399, 40)   # 2 m straight in front of the walkway door's front panel screen


def blue_share(s, path):
    """share of deep-blue pixels in the middle of the shot (the panel's screen fills it at this pose)"""
    import time
    from PIL import Image
    for _ in range(40):   # the door writes the PNG after its reply
        try:
            im = Image.open(path).convert("RGB")
            break
        except Exception:   # noqa: BLE001
            time.sleep(0.1)
    else:
        return None
    w, h = im.size
    box = im.crop((int(w * 0.45), int(h * 0.44), int(w * 0.55), int(h * 0.56))).resize((64, 48))
    px = list(box.getdata())
    blue = [p for p in px if p[2] > 140 and p[2] > p[0] + 90 and p[2] > p[1] + 60]
    return len(blue) / float(len(px))


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.write("shot.hideParty", 0))
    s.cleanups.append(lambda: s.write("shot.hideHud", 0))
    s.warp("lp1 223", fresh=True)
    s.sleep(2.0)
    s.write("shot.hideHud", 1)
    s.write("shot.hideParty", 1)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", *FRONT)
    s.sleep(1.5)
    shut = blue_share(s, s.shot())
    s.check("1. shut: the panel's screen is not blue (share of deep-blue pixels < 0.15)", shut is not None and shut < 0.15,
            share=shut)
    seq = s.event_seq()
    s.ok("mission", "flag", 14, 0, 1)
    a = s.wait_event("lp1_log", since=seq, timeout=10, text="*lock screen lockscreen_om831700_7 on*")
    b = s.wait_event("lp1_log", since=seq, timeout=10, text="*lock screen lockscreen_om831700_0 on*")
    s.check("2. the walkway door's front screen comes on (lp1_log)", a.get("ok"), text=a.get("event", {}).get("text"))
    s.check("2. its back screen comes on (lp1_log)", b.get("ok"), text=b.get("event", {}).get("text"))
    s.sleep(3.0)
    s.ok("freecam", "pose", *FRONT)
    s.sleep(1.0)
    path = s.shot()
    opened = blue_share(s, path)
    s.number("lockscreen_blue_share", opened if opened is not None else -1)
    s.check("2. open: the front panel's screen is deep blue (share >= 0.6; ours 0.9, LP1 s blob covers ~0.9 of it)",
            opened is not None and opened >= 0.6, share=opened, file=path)
