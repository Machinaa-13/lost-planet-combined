r"""Fx5 2026-12-06 (s104-EN04: uAk00 foot plants ak0001). Real LP1 (LP1x, lp1safe, read-only Frida
work\tools\frida\lp1_foottrace.py on uCharacter::footContacts / footPlant; work\scratch\fx5\lp1_mound*\): the mound
uAk00 woken by s7 with you hopping beside it (as m01_uak00_melee) for 70 s plants its feet N times (LP1 numbers in the
check below: 43 / 61 / 54 plants, 52 / 71 / 59 landings). Ours: the same moves, ak0001 counted by fxtwin (every create),
under LP1's foot rule (lp1_fxtwin.cpp hk236: a landing / lift counts once it held 0.1 s, LP1's ray, lift puff on
material 0). Before Fx5: 178..271 per run (every LP2 landing, ~60 % of them a one-frame flicker).
Ends with god / notarget off, party on."""
# Fx5 2026-12-06
NAME = "s104 mound uAk00 foot plants ak0001 per 70 s beside it = LP1's range"
NEEDS = None
TAGS = ("lp1", "mission", "s104", "fx5")
XFAIL = None

LP1_RUNS = (43, 61, 54)   # real LP1, 3 runs (work\scratchx5\lp1_mound1..3, footPlant calls on uAk00's feet)
LP1_RANGE = (int(min(LP1_RUNS) * 0.75), int(max(LP1_RUNS) * 1.25 + 0.999))   # LP1's spread +-25 % (the Akrid's own AI)
SECONDS = 70


def feet(s):
    for line in s.call("fxtwin").get("feet", []):
        if line.startswith("foot uAk00 "):
            try:
                return int(line.split("(")[1].split(" ok")[0])
            except (IndexError, ValueError):
                return None
    return None


def run(s):
    s.cleanups.append(lambda: s.call("party", "on"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.warp("lp1 104", fresh=True)   # a mission start: group 41 asleep, s7 not yet fired
    s.ok("party", "off")
    s.ok("cheat", "god", "on")
    s.ok("cheat", "notarget", "off")
    s.call("fxtwin", "feetlog", "on")
    s.cleanups.append(lambda: s.call("fxtwin", "feetlog", "off"))
    s.call("fxtwin", "feetlog", "reset")
    st0 = s.call("fxtwin")
    n0 = feet(s) or 0
    s.ok("teleport", -2780, -17449, 9804)   # zone s7 (the tour's step) wakes group 41 (the mound uAk00)
    s.sleep(4.0)
    s.ok("teleport", -6168, -17900, 2125)
    path, last, ref = 0.0, None, None
    for i in range(SECONDS // 6):
        s.ok("teleport", -6168 + (1200 if i % 2 == 0 else 0), -17900, 2125)
        for _ in range(12):   # the mound uAk00's path (LP1's walked 8,873 cm in its 70 s)
            s.sleep(0.5)
            us = [u for u in s.call("units", "--class", "uAk00", "--limit", "0").get("units", [])
                  if ref is None or u.get("ref") == ref]
            if ref is None and us:
                u = min(us, key=lambda u: (u["pos"][0] + 6168) ** 2 + (u["pos"][2] - 2125) ** 2)
                ref = u["ref"] if (u["pos"][0] + 6168) ** 2 + (u["pos"][2] - 2125) ** 2 < 3000 ** 2 else None
                us = [u] if ref else []
            if us:
                p = us[0]["pos"]
                if last:
                    path += sum((a - b) ** 2 for a, b in zip(p, last)) ** 0.5
                last = p
    n = (feet(s) or 0) - n0
    log = s.call("fxtwin", "feetlog").get("feetlog", {})
    s.number("ak0001", n)
    s.number("path_cm", round(path))
    s.number("raw_landings", sum(v for k, v in log.items() if k.startswith("T uAk00 ") and k.endswith(" land")))
    st = s.call("fxtwin")
    for k in ("foot_lands", "foot_lifts", "foot_ray_miss", "foot_lift_not0"):
        s.number(k, int(st.get(k, 0) - st0.get(k, 0)))
    s.check("ak0001 within LP1's range %d..%d" % LP1_RANGE, LP1_RANGE[0] <= n <= LP1_RANGE[1], n=n,
            log={k: v for k, v in log.items() if k.startswith(("T uAk00", "D uAk00"))})
