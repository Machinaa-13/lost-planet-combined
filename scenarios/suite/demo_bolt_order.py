r"""Cine10 2026-12-03 (parity m01-CS29): d22x06's lightning bolt draws over the sky clouds, as in LP1.
LP1 renderFlags 0x20 = a fixed sort key (element +0x76; LP1 0x004F1A40): d22x06_30_s's cloud sprites carry 0xFFF
(behind everything), so LP1 always draws the bolt (d22x06_50_s, a depth-sorted type-1 trail 126 km away) after them.
LP2 clamps a computed key to 32765 cm, so bolt and clouds had equal keys and were drawn in no fixed order: the bolt
showed in some runs only, or under a cloud (pale lavender). lp1_effects.py FIXED_SORT writes LP1's key as LP2's fixed
key (flags04 bit 1, u16 draw +0x10; 0xFFF -> 32766, 0 -> 0).
Checks: the converted files (30_s clouds fixed 32766, 50_s bolt depth-sorted, 51_s / 52_s flash quads fixed 0), and the
loaded lists in the game at f642 (the 30_s / 50_s units' draw blocks through uEffect +0xF0 -> list body +0x64).
Data: lp1_demo_fx.py d22x06, then lp1_demo.py build d22x06."""
import os as _os, struct as _struct, sys as _sys, time
_HERE = _os.path.dirname(_os.path.abspath(__file__))
_sys.path.insert(0, _os.path.join(_HERE, "..", "..", "lp1-port"))

NAME = "d22x06 f642: the lightning bolt sorts after the sky clouds (LP1 fixed sort keys)"
NEEDS = "lp1 223"
TAGS = ("cine10", "demo")
XFAIL = None
ROOT = _os.path.normpath(_os.path.join(_HERE, "..", "..", ".."))


def _keys(path):
    import lp2_efl as L
    if not _os.path.exists(path):
        return None
    out = []
    for e in L.parse(path)[1]:
        d = e.blocks[1]
        if d and len(d) >= 0x18 and e.kinds[1] != 10:
            f04 = _struct.unpack_from("<I", d, 4)[0]
            out.append((e.kinds[1], _struct.unpack_from("<H", d, 0x10)[0] if f04 & 2 else None))
    return out


def run(s):
    demo = _os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "fx", "demo", "d22x06")
    clouds, bolt, flash = (_keys(_os.path.join(demo, "d22x06_%s.efl" % n)) for n in ("30_s", "50_s", "51_s"))
    s.check("30_s clouds: fixed key 32766 (LP1 0xFFF)", bool(clouds) and all(k == 32766 for _, k in clouds), keys=clouds)
    s.check("50_s bolt (type 1): depth-sorted, no fixed key", bool(bolt) and any(t == 1 and k is None for t, k in bolt),
            keys=bolt)
    s.check("51_s flash quads / glows: fixed key 0 (LP1 0, drawn last)", bool(flash) and all(k == 0 for _, k in flash),
            keys=flash)
    s.warp("lp1 223")
    for i in range(80):
        st = s.call("mission", "demo", "status").get("state")
        if st == "idle":
            break
        if st == "playing":
            s.call("mission", "demo", "skip")
        s.sleep(0.5)
    s.write("shot.hideParty", 1)
    s.ok("mission", "demo", "play", "d22x06")
    s.cleanups.append(lambda: (s.call("time", "resume"), s.call("time", "scale", 1), s.call("mission", "demo", "skip")))
    s.call("time", "scale", 4)
    t0, fr = time.time(), 0
    while time.time() - t0 < 180:
        d = s.call("mission", "demo", "status")
        fr = d.get("frame", 0) or 0
        if d.get("state") == "playing" and fr >= 560:
            s.call("time", "scale", 1)
        if d.get("state") == "playing" and fr >= 641.8:
            break
        s.sleep(0.02)
    s.pause()
    s.sleep(0.3)
    s.number("frame", fr)

    def rd(a):
        return s.call("read", "@0x%X:u32" % a).get("value") or 0
    live = {}
    for u in s.call("units", "list", "--kind", "all", "--class", "uPlanetEffectVFR", "--limit", "0", "--raw").get("units", []):
        a = int(u["addr"], 16)
        lst = rd(a + 0xF0)
        if not lst:
            continue
        name = b"".join(rd(lst + q).to_bytes(4, "little") for q in range(4, 0x44, 4)).split(b"\0")[0].decode("latin1")
        n = name.split("\\")[-1].lower()
        if n in ("d22x06_30_s", "d22x06_50_s"):
            live.setdefault(n, lst)
    s.check("30_s and 50_s units live at f642", len(live) == 2, units=sorted(live))
    # loaded list body (+0x64) keeps the .efl body from file offset 32: element 0's draw block = record 0's 2nd word >> 8
    got = {}
    for n, lst in live.items():
        body = rd(lst + 0x64)
        rec = rd(body + 4) >> 8 if body else 0
        got[n] = (hex(rd(body + rec + 4)), rd(body + rec + 0x10) & 0xFFFF) if rec else None
    c = got.get("d22x06_30_s")
    s.check("loaded 30_s cloud element 0: flags04 bit 1, key 32766", bool(c) and int(c[0], 16) & 2 and c[1] == 32766, got=got)
