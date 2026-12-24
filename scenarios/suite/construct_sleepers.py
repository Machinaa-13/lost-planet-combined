"""Forge10 (2026-12-23): LP2's sleeping enemies in a Construct play-test with the mission OFF (notes/construct.md
"LP2 EMPTY keeps the chapter's dormant enemies"). LP2 1-4 keeps 32 of them (act 0, side 3: burrowed Akrid, not drawn).
Round 9 showed that standing next to them for 20 s and walking through wakes none; a shot was not measured then.
Now with real shots (dev.fire, aimed with _aim like bandero_pistol):
  - up to 3 sleepers, each from about 5 m on its own floor: the machine gun fires (its magazine counts down), aimed at
    the sleeper's spot, 2 s each;
  - none of them loses life or wakes (act stays 0), and none of the other sleepers wakes either.
That is the decision: they stay asleep and harmless, so EMPTY needs no other delete path for them.
The test's layout file is removed at the end."""
import glob
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _aim  # noqa: E402

NAME = "construct sleepers: LP2 1-4's sleeping enemies stay asleep and unhurt under real fire in a MISSION OFF play-test"
NEEDS = None
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
MAP = "aArea_1_04"


def sess(s):
    return s.ok("construct", "status").get("session", {})


def wait(s, pred, secs, what):
    t = 0.0
    while t < secs:
        try:
            if pred():
                return True
        except Exception:  # noqa: BLE001
            pass
        s.sleep(1.0)
        t += 1.0
    s.check("in time: " + what, False, waited=secs)
    return False


def raw(s, addr, t):
    return s.call("read", "@0x%08X:%s" % (addr, t), unsafe=True).get("value")


def magazine(s):
    w = s.read("@player+0x1688:u32") or 0
    if not w:
        return None
    v = raw(s, (w + 0x20FC) & ~3, "u32")
    return None if v is None else v & 0xFFFF


def sleepers(s):
    out = []
    for u in s.call("units", "--kind", "HVA", "--limit", "0", "--raw").get("units", []):
        a = int(u["addr"], 16)
        if raw(s, a + 0xCD0, "u8") != 3:   # side 3 = enemy
            continue
        out.append(dict(ref=u["ref"], cls=u["class"], pos=u["pos"], addr=a, act=raw(s, a + 0x18, "u8")))
    return out


def run(s):
    d = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct")
    made = []

    def cleanup():
        for st in made:
            for f in glob.glob(os.path.join(d, st + ".json")) + glob.glob(os.path.join(d, st + ".autosave.json")) + \
                    glob.glob(os.path.join(d, "backup", st + ".*.json")):
                try:
                    os.remove(f)
                except OSError:
                    pass
    s.cleanups.append(cleanup)
    s.cleanups.append(lambda: s.call("construct", "mode", "leave"))
    s.cleanups.append(lambda: s.call("write", "dev.fire", "0"))
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("party", "on"))
    if sess(s).get("active"):
        s.call("construct", "mode", "leave")
        wait(s, lambda: not sess(s).get("active"), 60, "an earlier Construct session ends")
        s.sleep(3.0)
    r = s.ok("construct", "mode", "start", MAP, "new", "0", "Scen", "Sleepers")
    made.append(r["stem"])
    wait(s, lambda: sess(s).get("arrived") and s.ok("construct", "status")["mode"] == "edit", 150, "the editor on LP2 1-4")
    s.ok("construct", "play")
    wait(s, lambda: s.ok("construct", "status")["mode"] == "play", 60, "the play-test")
    s.sleep(4.0)
    s.ok("cheat", "god", "on")
    s.ok("party", "off")
    s.ok("give", "mg")
    s.sleep(1.5)
    all0 = sleepers(s)
    asleep0 = [e for e in all0 if e["act"] != 1]
    s.number("sleepers", len(asleep0))
    s.check("LP2 1-4 with the mission off keeps its sleeping enemies (none awake)", len(asleep0) > 0 and len(asleep0) == len(all0),
            asleep=len(asleep0), enemies=len(all0))
    me = s.pos()
    asleep0.sort(key=lambda e: math.dist(e["pos"], me))
    tested = 0
    for e in asleep0:
        x, y, z = e["pos"]
        s.teleport(x, y + 150, z, settle=2.5)
        p = s.pos()
        if abs(p[1] - y) > 120:   # no floor at this sleeper
            continue
        stand = None
        for dx, dz in ((500, 0), (-500, 0), (0, 500), (0, -500), (350, 350), (-350, -350)):
            s.teleport(p[0] + dx, p[1] + 100, p[2] + dz, settle=2.0)
            q = s.pos()
            if abs(q[1] - p[1]) < 100 and math.dist(q, (x, y, z)) > 300:
                stand = q
                break
        if not stand:
            continue
        err = _aim.aim(s, (x, y + 40, z), tol=0.6)
        m0 = magazine(s)
        life0 = s.call("read", "unit:%s.mLife" % e["ref"]).get("value")
        s.write("dev.fire", 1, undo=False)
        s.sleep(2.0)
        s.write("dev.fire", 0, undo=False)
        s.sleep(2.0)
        m1 = magazine(s)
        act = raw(s, e["addr"] + 0x18, "u8")
        life = s.call("read", "unit:%s.mLife" % e["ref"]).get("value")
        s.check("%s %s: the gun fired at it (magazine changed) and it stays asleep, unhurt" % (e["cls"], e["ref"]),
                m0 is not None and m1 is not None and m1 != m0 and act == 0 and life == life0,   # != : an empty magazine reloads
                dist_cm=round(math.dist(stand, (x, y, z))), aim_err_deg=[round(v, 1) for v in err], magazine=(m0, m1), act=act, life=(life0, life))
        tested += 1
        if tested >= 3:
            break
    s.check("at least one sleeper could be shot at from its own floor", tested > 0, tested=tested)
    all1 = sleepers(s)
    s.check("after the shots every sleeper is still asleep", len(all1) == len(all0) and all(e["act"] != 1 for e in all1),
            asleep=sum(1 for e in all1 if e["act"] != 1), enemies=len(all1))
