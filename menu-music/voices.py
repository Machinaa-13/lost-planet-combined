"""Which stream voices LP2 is playing, read through the dev door (Chorus). python voices.py [--instance LP2s]
sSound (g 0x0185289C): voice count +0x3CEEC, voice i at +0x27020 + i*0x800: +0x10 state, +0x14 status, +0x20 request,
+0x4E8 stream request (cResource: path char[64] at +4)."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "door"))
import door

inst = sys.argv[sys.argv.index("--instance") + 1] if "--instance" in sys.argv else "LP2s"


def rd(addr, t="u32"):
    r = door.call("read", "@0x%08X:%s" % (addr, t), instance=inst, agent="chorus")
    return r.get("value")


def rstr(addr, n=64):
    out = b""
    for i in range(0, n, 4):
        v = rd(addr + i)
        if v is None:
            break
        b = int(v).to_bytes(4, "little")
        out += b
        if b"\0" in b:
            break
    return out.split(b"\0")[0].decode("latin1")


snd = rd(0x0185289C)
n = min(int(rd(snd + 0x3CEEC) or 0), 16)
print("sSound %08X, %d voices" % (snd, n))
for i in range(n):
    v = snd + 0x27020 + i * 0x800
    st, ss, req, res = rd(v + 0x10), rd(v + 0x14), rd(v + 0x20), rd(v + 0x4E8)
    path = rstr(res + 4) if res else ""
    print("  %d state %s status %s req %s  %s" % (i, st, ss, req, path))
