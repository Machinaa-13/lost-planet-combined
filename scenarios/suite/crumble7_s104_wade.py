r"""Crumble7 2026-12-02 (m01-PF08): LP1's deep-snow wading. LP1 swaps every human's walk / run blend tables on deep snow
(walk 0x00BA0810, run 0x00BA0A10; uHuman::vfunc_437 0x0082FF20): the forward run is bank 0 motion 0x1D + 0xF8 + 0x2B4 +
0x2B6. Ours (lp1_wade.cpp + lp1_wademot.py's lpc\motion\lp1_hm00_wade.lmt as the player's bank 0xD): running forward
at the s104 start (LP1 deep snow) plays 0xD1D / 0xDF8 / 0xDB4 / 0xDB6; on the hard ground of the warehouse LP2's own
run comes back."""
import time
NAME = "s104: LP1's deep-snow wading run on deep snow, LP2's run elsewhere"
NEEDS = "lp1 104"
TAGS = ("lp1", "crumble7", "wade", "movement")
XFAIL = None
DEEP_RUN_FWD = [0xD1D, 0xDF8, 0xDB4, 0xDB6]


def layers(s, at):
    out = []
    for i in range(4):
        try:
            out.append(int(s.call("read", "@%s+0x%X:u32" % (at, 0x2A4 + i * 0x100))["value"]) & 0xFFFF)
        except (KeyError, TypeError, ValueError):
            out.append(None)
    return out


def run(s):
    s.ok("cheat", "god", "on"); s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.ok("cheat", "notarget", "on"); s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    s.party(False); s.cleanups.append(lambda: s.party(True))
    me = [u for u in s.call("units", "--kind", "H", "--limit", "0", "--raw").get("units", []) if u.get("you")]
    s.check("the player unit", bool(me), n=len(me))
    if not me:
        return
    at = me[0]["addr"]
    s.cleanups.append(lambda: s.call("write", "dev.keys", "0"))

    def run_at(x, y, z):
        s.teleport(x, y, z, settle=1.5)
        s.call("write", "dev.keys", "1")
        seen = []
        t0 = time.time()
        while time.time() - t0 < 2.0:
            s.sleep(0.25)
            seen.append(layers(s, at))
        s.call("write", "dev.keys", "0")
        s.sleep(0.8)
        return seen

    deep = run_at(1850, -17400, 7405)            # the s104 start: LP1 deep snow (snow.bin material 1)
    s.check("on deep snow the run is LP1's wading run (forward row: 0xD1D 0xDF8 0xDB4 0xDB6)",
            any(l == DEEP_RUN_FWD for l in deep), seen=[[hex(v) if v else v for v in l] for l in deep[-3:]])
    hard = run_at(-14437, -17140, -9693)         # inside the warehouse (concrete)
    s.check("off deep snow LP2's own run (no bank-0xD motion)", all(not any(v and (v >> 8) == 0xD for v in l) for l in hard[2:]),
            seen=[[hex(v) if v else v for v in l] for l in hard[-3:]])
