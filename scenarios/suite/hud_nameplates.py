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
        n = look_at_party(s)
        s.sleep(1.0)
        plates = s.read("hud.plates", -1)
        s.number("plates_lp2_1_1", plates)
        s.check("LP2 1-1: a nameplate over every partner", plates == n and n > 0, plates=plates, partners=n)
        shotui(s, "lp2_1_1_always")
        s.call("freecam", "off")
    else:
        off = s.read("hud.teamRuleOff", -1)
        s.check("LP2 chapter: LP2's own team rule back", off == 0, teamRuleOff=off)
