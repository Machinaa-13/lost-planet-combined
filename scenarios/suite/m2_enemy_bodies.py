r"""Pirate1 2026-12-23 (Chris: "the pirates in mission 2 are invisible", only their guns showed). LP2 dresses an enemy
human in four custom parts whose files LP2 loads per area; 1-08, the area LP1 stages borrow, doesn't have them, so the
request failed silently and every uHm43 / uHm42 / uHm40 walked around without a body (notes\lp1-characters.md "Enemy
bodies"). Older tests only counted the units or read their positions. Per stage (the six of Mission 2, a NEVEC stage and
a uHm40 stage), where some of them are awake (a sleeping group's units are hidden on purpose):
  - every living enemy human has a body model, and a body is LP1's (door `mission bodies`);
  - the nearest one is really on the screen: game paused, the same camera twice, once with all body parts skipped
    (door `hideclass`): the pixels where it stands must change. A gun alone doesn't change them.
[LP1Test] EnemyBodies=0 brings the fault back (then this fails)."""
# Pirate1 2026-12-23


NAME = "enemy humans have a body that is drawn (Mission 2 pirates, NEVEC, snow pirates)"
NEEDS = None
TAGS = ("lp1", "mission", "s102", "s105", "s106", "s121", "s123", "s124", "bodies", "pirate1")
XFAIL = None

# stage, class, LP1 body, where to stand (a spawn zone, or a point where some are awake), zone to fire first
STAGES = (("s102", "uHm43", "hm40", "s2", None), ("s105", "uHm43", "hm40", (-6126, -16523, -5445), None),
          ("s106", "uHm43", "hm40", (6105, -14055, 8329), None), ("s121", "uHm43", "hm40", (-32967, -11215, 67764), None),
          ("s123", "uHm43", "hm40", "s6", None), ("s124", "uHm43", "hm40", (-16313, -12280, 78508), None),
          ("s132", "uHm42", "hm45", "s0", None), ("s202", "uHm40", "hm62", (-7323, 1042, -13764), "s3"))
PART = "cCustomParts::uCustomModel"


def pixels(path):
    """(w, h, rgb bytes) of a door shot (8-bit PNG, stdlib only)."""
    import struct
    import zlib
    d = open(path, "rb").read()
    i, idat = 8, b""
    while i < len(d):
        n, k = struct.unpack_from(">I4s", d, i)
        if k == b"IHDR":
            w, h, bits, ct = struct.unpack_from(">IIBB", d, i + 8)
        elif k == b"IDAT":
            idat += d[i + 8:i + 8 + n]
        i += 12 + n
    bpp = {2: 3, 6: 4}[ct]
    raw, st, prev, rows = zlib.decompress(idat), w * bpp, bytearray(w * bpp), []
    for y in range(h):
        f, line = raw[y * (st + 1)], bytearray(raw[y * (st + 1) + 1:(y + 1) * (st + 1)])
        if f == 1:
            for x in range(bpp, st):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif f == 3:
            for x in range(st):
                line[x] = (line[x] + ((line[x - bpp] if x >= bpp else 0) + prev[x]) // 2) & 255
        elif f == 4:
            for x in range(st):
                a, b, c = line[x - bpp] if x >= bpp else 0, prev[x], prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return w, h, bpp, rows


def changed(a, b):
    """Share (0..1) of the pixels in the middle of the picture (where the camera looks) that differ."""
    w, h, n, ra = pixels(a)
    _, _, m, rb = pixels(b)
    tot = hit = 0
    for y in range(int(h * .25), int(h * .75), 2):
        for x in range(int(w * .42), int(w * .58), 2):
            tot += 1
            hit += max(abs(ra[y][x * n + k] - rb[y][x * m + k]) for k in range(3)) > 12
    return hit / max(tot, 1)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("notarget", "on")
    s.cleanups.append(lambda: s.call("notarget", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    for st, cls, char, at, fire in STAGES:
        s.warp("lp1 " + st[1:])
        if isinstance(at, str):
            at = [z for z in s.ok("mission", "zones")["zones"] if z.get("zone") == at][0]["centre"]
        s.teleport(*at)
        if fire:
            s.ok("mission", "fire", fire)
        mine = []
        for _ in range(8):
            s.sleep(1.0)
            here = s.pos()
            every = [h for h in s.ok("mission", "bodies")["humans"] if h["class"] == cls]
            mine = sorted((h for h in every if not h["asleep"]), key=lambda h: sum((a - b) ** 2 for a, b in zip(h["pos"], here)))
            if mine:
                break
        s.number(st + "_awake", len(mine))
        if not s.check("%s: a %s is awake" % (st, cls), bool(mine), placed=len(every)):
            continue
        bare = [h for h in every if not h["body"]]
        s.check("%s: every living %s has a body" % (st, cls), not bare, without=len(bare), of=len(every))
        want = "lpc\\char\\%s\\" % char
        s.check("%s: the body is LP1's %s" % (st, char), all(len(h["parts"]) == 4 and all(p.lower().startswith(want) for p in h["parts"]) for h in every),
                first=every[0]["parts"])
        s.check("%s: the awake ones are drawn" % st, all(h["drawn"] for h in mine), awake=len(mine))
        best = 0.0
        s.pause()
        try:
            p = [h for h in s.ok("mission", "bodies")["humans"] if h["addr"] == mine[0]["addr"]]
            p = p[0]["pos"] if p else mine[0]["pos"]
            s.ok("freecam", "on")
            for dx, dz in ((330, 330), (-330, -330), (330, -330), (-330, 330)):   # a wall may stand in one view
                s.ok("freecam", "pose", round(p[0] + dx), round(p[1] + 150), round(p[2] + dz), round(p[0]), round(p[1] + 90), round(p[2]), 45)
                s.sleep(0.4)
                a = s.shot()
                s.sleep(1.0)   # the PNG is written about 0.5 s after the answer
                s.ok("hideclass", PART, "on")
                s.sleep(0.4)
                b = s.shot()
                s.sleep(1.0)
                s.ok("hideclass", PART, "off")
                best = max(best, changed(a, b))
                if best > 0.05:
                    break
        finally:
            s.call("hideclass", PART, "off")
            s.call("freecam", "off")
            s.resume()
        s.number(st + "_body_pixels", round(100 * best, 1), " %")
        s.check("%s: the nearest one is on the screen" % st, best > 0.05, changed="%.1f %%" % (100 * best))
