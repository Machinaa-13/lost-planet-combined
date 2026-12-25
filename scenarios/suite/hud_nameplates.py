"""Nameplates 2026-11-28 (Chris, s104 with LP1 AI partners on: only ONE partner had LP2's name tag "3: Death Summer").
Cause: LP2's name tag code (0x008B27F0, per player per frame) shows, in area 1-08, only players whose index has your
parity (the chapter's two teams 1+3 / 2+4). LP1 stages run in the borrowed area 1-08, so only index 2 got one.
- New HUD on ([UI] NewHud=1): LP2's tags are skipped (hud.lp2TagsSkipped grows, lp2TagsShown doesn't) and ours draw
  over every partner ([UI] PartnerNames=Always: hud.plates = partners in view), LP1 stage and LP2 chapter; behind a
  wall they dim (hud.platesBehind; LP2's sight ray, checked with hud.rayTest through the floor).
- New HUD off: on LP1 stages the 1-08 team rule is off (hud.teamRuleOff 1: every partner gets LP2's own tag); in LP2
  chapters it is LP2's again (0).
NewHud is a start-up switch: the scenario checks whichever the copy runs with. Shots with our UI (LPC.shotui) go to
work\\scratch\\nameplates\\<tag>.png (16:9 or 32:9: whatever resolution the copy runs at)."""
import math
import os
import shutil
import time

NAME = "partner nameplates: every partner gets one (ours with the new HUD, LP2's without), dim behind walls"
NEEDS = None
TAGS = ("hud", "nameplates")

OUT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "work", "scratch", "nameplates"))


def shotui(s, tag):
    game = os.path.normpath(os.path.join(OUT, "..", "..", "..", "game", s.copy))
    req, done = os.path.join(game, "LPC.shotui"), os.path.join(game, "LPC.shotui.done")
    if os.path.exists(done):
        os.remove(done)
    open(req, "w").close()
    t0 = time.time()
    while not os.path.exists(done) and time.time() - t0 < 10:
        time.sleep(0.1)
    if not os.path.exists(done):
        return None
    name = open(done, encoding="utf-8", errors="replace").read().strip()
    time.sleep(1.0)
    os.makedirs(OUT, exist_ok=True)
    dst = os.path.join(OUT, tag + ".png")
    try:
        shutil.copy2(os.path.join(game, "shots", name), dst)
    except OSError:
        return None
    return dst


def partners(s):
    return [u for u in s.call("read", "party").get("party", []) if not u.get("you")]


def look_at_party(s, back=650.0, up=180.0):
    """free camera a few metres from the partners' middle, toward the gameplay camera, looking at them"""
    ps = partners(s)
    if not ps:
        return 0
    cx = sum(u["pos"][0] for u in ps) / len(ps)
    cy = sum(u["pos"][1] for u in ps) / len(ps)
    cz = sum(u["pos"][2] for u in ps) / len(ps)
    cam = s.call("read", "camera").get("pos") or [cx + back, cy, cz]
    dx, dz = cam[0] - cx, cam[2] - cz
    d = math.hypot(dx, dz) or 1.0
    s.ok("freecam", "pose", "%.0f" % (cx + dx / d * back), "%.0f" % (cy + up), "%.0f" % (cz + dz / d * back),
         "%.0f" % cx, "%.0f" % (cy + 120), "%.0f" % cz, "60")
    return len(ps)


def in_view(s):
    """partners by the game's own camera and the plates' own rule (ui_hud.cpp DrawNameplates: the point 1.9 m above the
    feet, Project, within 200 m of you): [(state, x, y)], x / y = -1 .. 1 across the picture. "in" and "out" are clear
    cases; "edge" (a plate stays up to 100 px past the side) may have a plate or not"""
    cam, party = s.call("read", "camera"), s.call("read", "party").get("party", [])
    p, t = cam["pos"], cam["target"]
    f = [t[i] - p[i] for i in range(3)]
    k = math.sqrt(sum(v * v for v in f)) or 1.0
    f = [v / k for v in f]
    k = math.hypot(f[0], f[2]) or 1.0
    r = [-f[2] / k, 0.0, f[0] / k]
    u = [r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]]
    th = math.tan(math.radians(cam["fov"]) / 2)
    you = next((m["pos"] for m in party if m.get("you")), p)
    out = []
    for m in party:
        if m.get("you"):
            continue
        d = [m["pos"][0] - p[0], m["pos"][1] + 190 - p[1], m["pos"][2] - p[2]]
        z = sum(a * b for a, b in zip(d, f))
        far = math.dist(m["pos"], you) / 100.0
        if z < 10:
            out.append(("out" if z < -50 else "edge", None, None))
            continue
        x = sum(a * b for a, b in zip(d, r)) / (z * th * cam["aspect"])
        y = sum(a * b for a, b in zip(d, u)) / (z * th)
        state = "in" if abs(x) < 0.97 and abs(y) < 0.97 and far < 180 else \
                "out" if abs(x) > 1.35 or abs(y) > 1.05 or far > 205 else "edge"
        out.append((state, round(x, 2), round(y, 2)))
    return out


def frames_on(s, n=3, secs=20.0):
    """wait until n more frames were drawn: on a full PC one frame took 8 s, and hud.plates is the last drawn frame's"""
    f0, t0 = s.read("time.frames", 0) or 0, time.time()
    while time.time() - t0 < secs:
        if (s.read("time.frames", 0) or 0) - f0 >= n:
            return True
        s.sleep(0.05)
    return False


def count_plates(s):
    """hud.plates against the partners in view. They run, so the plates are read between two looks, with frames drawn
    in between: only who is clearly in (or out of) the picture both times counts. -> dict(ok, plates, seen, out,
    partners, where)"""
    a, drawn = in_view(s), frames_on(s)
    plates, b = s.read("hud.plates", -1), in_view(s)
    n = min(len(a), len(b))
    seen = sum(a[i][0] == b[i][0] == "in" for i in range(n))
    gone = sum(a[i][0] == b[i][0] == "out" for i in range(n))
    return dict(ok=drawn and len(a) == len(b) and seen <= plates <= n - gone, plates=plates, seen=seen, out=gone, partners=n, where=b)


def run(s):
    s.ini("Rules.Lp1Partners", "On")
    newhud = str(s.read("ini:UI.NewHud", "0")).strip() in ("1", "1.0")
    s.number("new_hud", 1 if newhud else 0)
    s.warp("lp1 104", fresh=True)
    s.sleep(2.0)
    n = len(partners(s))
    s.check("s104: three AI partners (rule on)", n == 3, partners=n)
    # the sight ray the plates use: from 1 m above you through the floor = blocked
    s.ok("write", "hud.rayTest", 1)
    s.sleep(0.5)
    ray = s.read("hud.rayTest", -9)
    s.check("sight ray through the floor is blocked", ray == 1, ray=ray)
    if newhud:
        s.cleanups.append(lambda: s.call("freecam", "off"))
        s.ok("freecam", "on")
        look_at_party(s)
        s.sleep(1.0)
        sk0, sh0 = s.read("hud.lp2TagsSkipped", 0), s.read("hud.lp2TagsShown", 0)
        plates = s.read("hud.plates", -1)
        s.number("plates_s104", plates)
        s.check("s104: a nameplate over every partner", plates == n, plates=plates, partners=n)
        s.sleep(0.5)
        sk1, sh1 = s.read("hud.lp2TagsSkipped", 0), s.read("hud.lp2TagsShown", 0)
        s.check("LP2's own name tags skipped (none shown)", sk1 > sk0 and sh1 == sh0, skipped=sk1 - sk0, shown=sh1 - sh0)
        shotui(s, "s104_always")
        # a hurt partner gets a life bar (look only; the shot shows it)
        u = s.call("units", "--class", "uHm27", "--limit", "1").get("units", [])
        if u:
            s.write("unit:%s.mLife" % u[0]["ref"], 25, unsafe=True, undo=False)
            s.sleep(0.4)
            shotui(s, "s104_hurt")
        # behind the warehouse: the s104 start's partners stand at about (1900, 7450); from (5000, 5600) the building
        # is between (Nameplates 2026-11-28, LP2g): every plate dims
        ps = partners(s)
        cx = sum(p["pos"][0] for p in ps) / len(ps)
        cz = sum(p["pos"][2] for p in ps) / len(ps)
        if abs(cx - 1900) < 400 and abs(cz - 7450) < 400:
            s.ok("freecam", "pose", "5000", "-17250", "5600", "%.0f" % cx, "-17300", "%.0f" % cz, "60")
            s.sleep(1.0)
            behind = s.read("hud.platesBehind", -1)
            s.number("plates_behind", behind)
            s.check("behind the warehouse: the plates dim", behind >= 1, behind=behind)
            shotui(s, "s104_behind_wall")
        else:
            s.number("plates_behind_skipped", 1)
        s.call("freecam", "off")
    else:
        s.sleep(0.5)
        off = s.read("hud.teamRuleOff", -1)
        s.check("LP1 stage, new HUD off: LP2's 1-08 team rule off (every partner gets LP2's tag)", off == 1, teamRuleOff=off)
        sh0 = s.read("hud.lp2TagsShown", 0)
        s.sleep(0.5)
        s.check("LP2 draws its tags", s.read("hud.lp2TagsShown", 0) > sh0)
        shotui(s, "s104_lp2_tags")
    # LP2 chapter
    s.warp("lp2 1 1")
    s.sleep(3.0)
    if newhud:
        s.ok("freecam", "on")
        # HudArt 2026-12-25: a fight is on there and the partners run: one can leave the picture between the look and the
        # count (seen on main and on the train alike). So: who is in the picture must have a plate, who is out of it none
        looks = []
        for _ in range(6):
            look_at_party(s)
            s.sleep(0.6)   # (the names fade in)
            looks.append(count_plates(s))
            s.log("       plates %(plates)s, in view %(seen)s, out %(out)s of %(partners)s: %(where)s" % looks[-1])
            if len(looks) >= 3 and max(c["seen"] for c in looks) == looks[-1]["partners"]:
                break
        best = max(looks, key=lambda c: c["seen"])
        s.number("plates_lp2_1_1", best["plates"])
        s.number("partners_in_view_lp2_1_1", best["seen"])
        s.check("LP2 1-1: a nameplate over every partner in the picture", all(c["ok"] for c in looks),
                bad=[c for c in looks if not c["ok"]][:3])
        s.check("LP2 1-1: partners were in the picture", best["seen"] >= 2, seen=best["seen"], partners=best["partners"])
        shotui(s, "lp2_1_1_always")
        s.call("freecam", "off")
    else:
        off = s.read("hud.teamRuleOff", -1)
        s.check("LP2 chapter: LP2's own team rule back", off == 0, teamRuleOff=off)
