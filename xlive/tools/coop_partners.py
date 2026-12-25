"""PartnersOff 2026-12-24: LP1 AI PARTNERS ([Rules] Lp1Partners) online. Host + guest already in an LP1 stage together
(coop_pair.py up --lp1 104 --players 2, with the rule set on the host first): both parties and the host's member rows
(sNetRuleMediator +0x148 + n*0x7C: +0x64 human, +0x65 active, +0x66 used, +0x69 AI).
    --want 0: rule Off, no AI partner on either side;  --want 2: rule On, 4 places, 2 people: 2 on both
Measured 12-24: Off 2 / 2 party, 0 AI rows (before the fix: 3 AI rows); On 4 / 4 (the guest sees the host's partners)."""
import argparse, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "scenarios"))
sys.path.insert(0, os.path.join(HERE, "..", "..", "door"))
import lib, door
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--host", required=True)
ap.add_argument("--guest", required=True)
ap.add_argument("--want", type=int, required=True, help="AI partners expected (0 with the rule Off)")
a = ap.parse_args()
AG = os.environ.get("LPC_AGENT", "partnersoff")
def rd(c, addr):
    r = door.call("read", "@0x%X:u32" % addr, instance=c, agent=AG); v = r.get("value", 0)
    return int(v, 0) if isinstance(v, str) else int(v or 0)
def rows(c):
    m = rd(c, 0x01852850); out = []
    for n in range(4):
        b = rd(c, m + 0x148 + n * 0x7C + 0x64)
        out.append({"human": b & 0xFF, "active": (b >> 8) & 0xFF, "used": (b >> 16) & 0xFF, "ai": (rd(c, m + 0x148 + n * 0x7C + 0x68) >> 8) & 0xFF})
    return out, rd(c, m + 0x70) & 0xFFFF
H, G = lib.S(a.host, AG, log=print), lib.S(a.guest, AG, log=print)
time.sleep(6)
res = {}
for nm, s in (("host", H), ("guest", G)):
    p = s.call("read", "party").get("party", [])
    res[nm] = [(u.get("class"), bool(u.get("you"))) for u in p]
    print(nm, "party", len(p), res[nm])
r, slots = rows(a.host)
print("host rows", r, "openSlot/aiSlot word", hex(slots))
ai_rows = sum(1 for x in r if x["used"] and x["ai"] and not x["human"])
ok = ai_rows == a.want and len(res["host"]) == 2 + a.want and len(res["guest"]) == len(res["host"])
print(("PASS" if ok else "FAIL"), f"AI rows {ai_rows} (want {a.want}), host party {len(res['host'])}, guest party {len(res['guest'])}")
for line in open(os.path.join(HERE, "..", "..", "..", "game", a.host, "LPC.log"), "rb").read().decode("utf-8", "replace").splitlines():
    if "free places stay empty" in line or "area set-up" in line:
        print("host log:", line[:200])
sys.exit(0 if ok else 1)
