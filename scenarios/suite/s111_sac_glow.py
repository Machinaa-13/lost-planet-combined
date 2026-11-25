r"""Akfix 2026-11-24 (s111-VI02): the boss room's glowing sac is uAk40's own model (ak15 material 2, the `_TM` glow).
LP1 scales its glow by life every frame (uAk09 update 0x00754B00 -> FUN_007BBB20(2, r): (255, 255 f, 255 f) x
(2 - r) x 3 / 255, f = clamp((r - 0.2) x 1.25)): white x 3 at full life = a bright yellow sac (LP1m shot
work\scratch\akfix\sac\lp1_view_0.png). LP2's uAk09 code used its Dongo curve (227, 100, 0) x 3: orange.
lp1_akfix.cpp hooks uAkrid::vfunc_77 0x00B16230 for uAk40 on LP1 stages ([LP1Test] Ak40Glow=1).
Checks: the boss is there and the sac's brightest warm pixels at Eye's view are yellow (green >= 0.55 x red), not
LP2's orange (~0.45)."""
# Akfix 2026-11-24
NAME = "s111 boss sac glows yellow as LP1 (uAk40 material 2 glow by LP1's life formula)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "boss", "look", "akfix")
XFAIL = None


def run(s):
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    u = s.units("--class", "uAk40")
    s.check("the boss uAk40 is there", len(u) == 1, n=len(u))
    s.teleport(978, 3000, -31880, settle=2.0)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", 978, 3934, -31880, -222, 3234, -30680, 50)
    s.sleep(1.5)
    path = s.shot()
    s.sleep(1.0)
    best = None
    try:
        from PIL import Image
        im = Image.open(path).convert("RGB")
        # glow pixels: bright, strongly warm (red well above blue): the sac (the pink holes have blue close to red)
        px = [p for p in im.getdata() if p[0] > 180 and p[0] - p[2] > 110]
        px.sort(key=lambda p: p[0] + p[1], reverse=True)
        px = px[:max(1, len(px) // 4)]
        if px:
            best = [sum(p[i] for p in px) / len(px) for i in range(3)]
    except Exception as e:
        s.check("shot readable", False, error=str(e), file=path)
        return
    s.check("sac pixels found in the view", best is not None, file=path)
    if best:
        s.number("sac_green_over_red", best[1] / max(best[0], 1.0))
        s.check("sac yellow (green >= 0.55 x red; LP1 ~0.94, LP2's orange ~0.45)", best[1] >= 0.55 * best[0],
                rgb=[round(v) for v in best], file=path)
