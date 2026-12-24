r"""Hive8 2026-12-22 (s111-VI23): the hive's walkers (uAk0B) are not chrome. LP2's ak0b has a plain white specular mask,
LP1's is 76 of 255; lp1_akspec.py gave it LP1's sheen words over the white mask, so the sheen was ~3x LP1's.
Measured on live walkers, each in one paused frame: as it is, with its sheen off (fresnel bias 1 on its own materials) and
not drawn at all (env power 0), which shows which pixels are the walker. Number: the share of its brightness that is sheen.
The picture alone doesn't notice a missing mask (0.60 without it, Doors1 2026-12-22): _akmask looks at the files (Hive10).
Data: python lp1-port/lp1_akspec.py."""
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _akmask  # noqa: E402

NAME = "s111 live walkers: grey-brown shells, not chrome"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "akspec", "walkersheen")
XFAIL = None
MAX_SHARE = 0.82     # median; white mask 0.90 (0.87..0.95), LP1's mask 0.71 / 0.73 (0.31..0.77), 2026-12-22


def _grey(s):
    from PIL import Image
    a = s.call("shot")
    for _ in range(40):
        time.sleep(0.25)
        try:
            im = Image.open(a["file"])
            im.load()
            break
        except (OSError, KeyError, SyntaxError):     # SyntaxError: PIL on a half-written PNG
            continue
    else:
        return None
    px = np.asarray(im.convert("L"), float)
    im.close()
    try:
        os.remove(a["file"])
    except OSError:      # still being written out: leave it
        pass
    return px


def run(s):
    bad, mean = _akmask.bad_masks(_akmask.lpc_of(s), ("ak0b",))
    s.check("the walkers' model has LP1's specular mask, not LP2's white one", not bad, bad=bad, mean=mean)
    for k in ("god", "notarget"):
        s.call("cheat", k, "on")
        s.cleanups.append(lambda k=k: s.call("cheat", k, "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("time", "resume"))
    s.teleport(132, 1400, -27043, settle=3.0)
    alive = []
    for _ in range(15):     # the nests on the bridge make them within ~15 s
        us = s.call("units", "--kind", "all", "--class", "uAk0B", "--raw", "--limit", "0").get("units") or []
        alive = [u for u in us if (u.get("life") or 0) > 0 and u["pos"][1] > 1100]     # on the bridge, not below it
        if len(alive) >= 3:
            break
        s.sleep(2.0)
    s.number("live_walkers", len(alive))
    s.check("live walkers on the bridge", len(alive) > 0)
    paths = set()
    for u in alive:      # mpModel +0xE0, the resource's path at +4
        r = s.read("@0x%08X:u32" % (int(u["addr"], 16) + 0xE0)) or 0
        t = b"".join(int(s.read("@0x%08X:u32" % (r + 4 + 4 * k)) or 0).to_bytes(4, "little") for k in range(8)) if r else b""
        paths.add(t.split(b"\0")[0].decode("latin1").lower())
    s.check("they are drawn from that model", bool(paths) and all("ak0b" in p and "spec" in p for p in paths), paths=sorted(paths))
    s.call("write", "shot.hideHud", "1"); s.call("write", "shot.hideParty", "1")
    s.call("freecam", "on")
    shares = []
    for u in alive[:6]:
        s.call("time", "pause")
        s.sleep(0.3)
        us = s.call("units", "--kind", "all", "--class", "uAk0B", "--raw", "--limit", "0").get("units") or []
        now = [v for v in us if v["addr"] == u["addr"] and (v.get("life") or 0) > 0]
        if not now:
            s.call("time", "resume")
            continue
        x = now[0]["pos"]
        a = int(u["addr"], 16)
        s.call("freecam", "pose", *[str(v) for v in (x[0] - 330, x[1] + 420, x[2] + 260, x[0], x[1] + 140, x[2])], "40")
        s.sleep(0.6)
        mats, n = s.read("@0x%08X:u32" % (a + 0x124)), s.read("@0x%08X:u32" % (a + 0x128))
        ms = [s.read("@0x%08X:u32" % (mats + 4 * i)) for i in range(min(n or 0, 16))]
        old = [(m + k, s.read("@0x%08X:f32" % (m + k))) for m in ms for k in (0x38, 0x3C)]

        def look(bias, env):
            for m in ms:
                s.call("write", "@0x%08X:f32" % (m + 0x38), repr(bias), unsafe=True)
                s.call("write", "@0x%08X:f32" % (m + 0x3C), repr(env), unsafe=True)
            s.sleep(0.6)
            return _grey(s)
        on, off, gone = _grey(s), look(1.0, 1.0), look(1.0, 0.0)     # env power 0: the engine doesn't draw it at all
        for ad, v in old:
            s.call("write", "@0x%08X:f32" % ad, repr(v), unsafe=True)
        s.call("time", "resume")
        if on is not None and off is not None and gone is not None:
            mine = np.maximum(abs(on - gone), abs(off - gone)) > 12
            if mine.sum() > 0.01 * mine.size:       # in view, not behind something
                shares.append(round(float((on - off)[mine].mean() / max(on[mine].mean(), 1.0)), 3))
    shares.sort()
    med = shares[len(shares) // 2] if shares else None
    s.number("sheen_share", shares)
    s.check("the sheen's share of a live walker's brightness is under the white mask's (chrome)",
            med is not None and med < MAX_SHARE, median=med, want="< %g" % MAX_SHARE)
