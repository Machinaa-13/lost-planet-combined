"""Look9 (2026-12-24): LP1's exposure meter (s104) and LP1's star / bloom glare (d22x00) in one session.
Both watch ID3D11DeviceContext::Draw. Each had its own MinHook on it; the second one failed, so whichever stage came second
lost its light rule or its glare (train 32). Now both are layers of one hook (src\\d3d11hooks.h D3dDraw), meter first.
  - s104 measures LP1's average; then d22x00's stars draw; then s104 measures the same average again;
  - LPC.log: one Draw chain with both layers, in the order meter -> glare -> D3D11."""
import os as _os, time
NAME = "LP1's exposure meter and LP1's glare work in one session (shared Draw hook)"
NEEDS = None
TAGS = ("lp1", "render", "lp1exposure", "room3")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "..", ".."))
PLAYER, CAMERA = (1849, -17440, 7402), (-79, -17125, 7712, -79, -17320, 8612, 50)   # s104_lp1_exposure's vs05_180


def average(s):
    s.warp("lp1 104")
    s.ok("cheat", "god", "on"); s.ok("cheat", "notarget", "on")
    s.teleport(*PLAYER, settle=2.0)
    s.ok("freecam", "on"); s.ok("freecam", "pose", *CAMERA); s.sleep(5.0)
    v = []
    for _ in range(12):
        v.append(s.ok("interior", "status")["lp1_meter"]); s.sleep(0.3)
    s.ok("freecam", "off")
    return sorted(v)[6]


def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    for c in ("god", "notarget"):
        s.cleanups.append(lambda c=c: s.call("cheat", c, "off"))
    s.cleanups.append(lambda: (s.call("freecam", "off"), s.call("mission", "demo", "skip")))
    s.ini("LP1Look.LP1Exposure", 1); s.ok("interior", "reload"); s.sleep(3.0)
    a = average(s)
    s.check("s104: LP1's average is measured", a > 0, average=round(a, 3))
    s.warp("lp1 223")
    for _ in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    n0 = s.call("demopost").get("gl_star_draws", 0)
    s.ok("mission", "demo", "play", "d22x00")
    t0 = time.time()
    while time.time() - t0 < 60 and (s.call("mission", "demo", "status").get("frame", 0) or 0) < 60:
        s.sleep(0.2)
    d = s.call("demopost")
    s.check("d22x00: the stars draw", d.get("gl_active") == 1 and d.get("gl_star_draws", 0) > n0, draws=d.get("gl_star_draws", 0) - n0)
    s.call("mission", "demo", "skip"); s.sleep(2.0)
    b = average(s)
    s.check("s104 again: the same average (5 %)", b > 0 and abs(b / a - 1) <= 0.05, first=round(a, 3), again=round(b, 3))
    s.check("s104 again: no glare left on", s.call("demopost").get("gl_active") == 0)
    log = open(_os.path.join(ROOT, "game", s.copy, "LPC.log"), encoding="utf8", errors="replace").read().splitlines()
    chain = [l.split("hooks: ", 1)[1] for l in log if "d3d11 hooks: Draw:" in l]
    s.check("one Draw hook, meter first", chain and chain[-1] == "Draw: lp1 meter -> lp1 glare -> D3D11", chain=chain[-1] if chain else "none")
