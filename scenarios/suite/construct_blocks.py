"""Forge2 (2026-12-08): Construct building blocks (notes/construct.md "Building blocks"). In the dev room, door only:
a ramp up onto a 12 x 16 m deck of 1 m platforms with a wall across it; you stand on a platform, walk up the ramp and are
stopped by the wall (LP2's own object collision, sPlanetCollision); before the play-test bake the Havok ray goes through
the deck; entering play-test bakes by itself (Forge3: the DLL runs work/lp1-port/construct_bake.py --job: nav mesh rebuilt
with the floor under the pieces cut out, Havok body, area reloaded), then the ray hits it and an AI partner follows you up the ramp and round the wall onto the deck. The layout saves and
loads back the same.
Needs the kit in the copy (python work\\lp1-port\\construct_kit.py --out game\\<copy>\\nativePC\\lpc, then a copy restart).
Construct is off by default: the scenario turns it on for the session and saves to its own file (deleted at the end)."""
import os
import sys

NAME = "construct: building blocks - stand, ramp, wall blocks, bake (nav + Havok), partner follows (dev room)"
NEEDS = "dev"
TAGS = ("construct",)

WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(WORK, "lp1ref"))
FILE = "scenario_blocks"
PLATFORMS = [(x, z) for x in (-400, 0, 400) for z in (800, 1200, 1600, 2000)]   # deck x -600..600, z 600..2200, top 100
RAMP = (0, 0, 400)        # z 200..600, rises to 100 cm at the deck's front edge
WALL = (0, 100, 1100)     # on the deck: x -200..200, z 1087.5..1112.5, 3 m high


def humans(s):
    return s.ok("construct", "humans")["humans"]


def walk(s, side, target, seconds, start=None):
    """your character toward target (x, z) with dev.keys W + dev.turn (lp1ref walk.py's Ours); last position"""
    import walk as W
    if start:
        s.teleport(*start, settle=1.2)
    t_end = s.gnow() + seconds
    p = None
    while s.gnow() < t_end:
        st = side.state()
        if not st:
            s.sleep(0.2)
            continue
        p = st["pos"]
        err = W.wrap(W.yaw_to(p, (target[0], p[1], target[1])) - st["yaw"])
        side.steer(err)
        side.forward(abs(err) < 40)
        s.sleep(0.15)
    side.forward(False)
    side.steer(0)
    return s.pos()


def ray(s, *a):
    r = s.ok("construct", "ray", *a)
    t = r.get("new", "")
    return [float(v) for v in t.split()[1:4]] if t.startswith("hit") else None


def run(s):
    import walk as W
    s.ok("construct", "enable")
    st = s.ok("construct", "status")
    s.check("kit installed", not str(st.get("kit", "")).startswith("0 pieces"), kit=st.get("kit"),
            fix="python work\\lp1-port\\construct_kit.py --out game\\<copy>\\nativePC\\lpc, then restart the copy")
    if str(st.get("kit", "")).startswith("0 pieces"):
        return
    side = W.Ours(s.copy, s.agent)
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(side.release)
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    s.cleanups.append(lambda: s.call("construct", "hkx", "off"))
    s.cleanups.append(lambda: s.warp("dev"))   # the dev room's own tables again (the bake put its table in front)
    path = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", FILE + ".json")
    s.cleanups.append(lambda: os.path.exists(path) and os.remove(path))

    s.ok("construct", "new")
    for x, z in PLATFORMS:
        s.ok("construct", "place", "platform", x, 0, z, 0)
    s.ok("construct", "place", "ramp", *RAMP, 0)
    s.ok("construct", "place", "wall", *WALL, 0)
    s.sleep(1.0)
    items = s.ok("construct", "list")["items"]
    s.number("pieces", len(items))
    s.check("14 pieces placed and live", len(items) == 14 and all(i.get("live") for i in items),
            not_live=[(i["id"], i.get("class"), i.get("why")) for i in items if not i.get("live")])

    # stand on a platform: LP2's object collision holds you up
    s.teleport(400, 250, 1600, settle=2.0)
    p = s.pos()
    s.check("you stand on a platform (y = 100)", abs(p[1] - 100) < 15, pos=p)

    # walk up the ramp onto the deck; the wall stops you
    p = walk(s, side, (0, 1500), 7.0, start=(0, 30, -300))
    s.number("stopped_at_z", round(p[2]), "cm")
    s.check("walked up the ramp onto the deck", abs(p[1] - 100) < 15, pos=p)
    s.check("the wall stopped you in front of it", 900 < p[2] < 1088, pos=p, wall_face=1087.5)

    # Havok: the deck is not in LP2's physics world until the bake
    h0 = ray(s, 400, 300, 1600, 400, -100, 1600)
    s.check("before the bake the Havok ray goes through the deck to the floor", h0 is not None and abs(h0[1]) < 10, hit=h0)

    # the play-test bake (Forge3): entering play-test with changed blocks rebuilds the nav + Havok body by itself (the
    # DLL runs lp1-port\construct_bake.py --job; this tree's script: the train runs a staged copy of the tree under test)
    s.ok("construct", "bakescript", os.path.join(WORK, "lp1-port", "construct_bake.py"))
    s.cleanups.append(lambda: s.call("construct", "bakescript", "default"))
    bk = s.ok("construct", "status")["bake"]
    s.check("changed blocks need a bake", bk.get("needed") is True, bake=bk)
    t0 = s.gnow()
    s.ok("construct", "play")
    done, seen = None, set()
    while s.gnow() - t0 < 150:
        s.sleep(0.5)
        st = s.call("construct", "status")
        if not st.get("ok"):
            continue
        bk = st.get("bake", {})
        seen.add(bk.get("state"))
        if bk.get("state") == "idle" and st.get("mode") == "play":
            done = st
            break
    bk = (done or {}).get("bake", bk)
    s.number("bake_s", round(s.gnow() - t0, 1), "s")
    s.check("entering play-test built the nav by itself, then played", done is not None and not bk.get("error") and
            "building" in seen and bool(bk.get("baked")), bake=bk, states=sorted(x for x in seen if x))
    if done is None:
        return
    s.log("bake: %s" % bk.get("baked"))
    s.sleep(1.0)
    items = s.ok("construct", "list")["items"]
    s.check("pieces back after the reload", len(items) == 14 and all(i.get("live") for i in items))
    h1 = ray(s, 400, 300, 1600, 400, -100, 1600)
    s.check("after the bake the Havok ray hits the deck (grenades, debris)", h1 is not None and abs(h1[1] - 100) < 10, hit=h1)
    h2 = ray(s, 0, 250, 1300, 0, 250, 800)
    s.check("and the wall", h2 is not None and abs(h2[2] - 1112.5) < 10, hit=h2)

    # unchanged blocks: edit -> play again is immediate (no second bake); the Havok body comes back (it goes in edit)
    stem = bk.get("baked")
    s.ok("construct", "edit")
    s.sleep(0.5)
    s.ok("construct", "play")
    st = s.ok("construct", "status")
    s.check("unchanged blocks: play at once, no second bake", st["mode"] == "play" and st["bake"]["state"] == "idle" and
            st["bake"]["baked"] == stem, bake=st["bake"], mode=st["mode"])
    h3 = ray(s, 400, 300, 1600, 400, -100, 1600)
    s.check("the Havok body is back after edit -> play", h3 is not None and abs(h3[1] - 100) < 10, hit=h3)

    # a partner follows you up the ramp and round the wall
    s.party(True)
    s.sleep(3.0)
    walk(s, side, (0, 800), 5.0, start=(0, 30, -300))
    walk(s, side, (450, 1150), 3.0)
    me = walk(s, side, (0, 1600), 4.0)
    s.check("you went round the wall onto the back of the deck", abs(me[1] - 100) < 15 and me[2] > 1300, pos=me)
    best = None
    for _ in range(40):
        s.sleep(0.5)
        on = [h for h in humans(s) if h["line"] == 13 and not h["me"] and h["pos"][1] > 80]
        if on:
            best = max(on, key=lambda h: h["pos"][2])
            if best["pos"][2] > 1112.5:
                break
    s.check("a partner followed you onto the deck", best is not None, partners=[h["pos"] for h in humans(s) if not h["me"]])
    if best:   # how far it came: partners stop within their follow distance (~5 m), so past the wall is a number, not a check
        s.number("partner_on_deck", 1)
        s.number("partner_past_wall", int(best["pos"][2] > 1112.5))

    # save -> clear -> load = the same pieces, live
    before = sorted((i["class"], tuple(round(v) for v in i["pos"]), round(i["yaw"])) for i in s.ok("construct", "list")["items"])
    s.ok("construct", "save", FILE)
    s.ok("construct", "new")
    s.ok("construct", "load", FILE)
    s.sleep(1.0)
    after_items = s.ok("construct", "list")["items"]
    after = sorted((i["class"], tuple(round(v) for v in i["pos"]), round(i["yaw"])) for i in after_items)
    s.check("save / load gives the same pieces", before == after and all(i.get("live") for i in after_items))
