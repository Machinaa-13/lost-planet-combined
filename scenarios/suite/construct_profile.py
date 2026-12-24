"""Forge9m (2026-12-22): Construct's level profiles (dll\\src\\dev\\construct_profile.cpp; notes\\construct.md "Profiles
(Forge9m)"). Door only (`cprofile`, `mission`, `warp`, `units`), no keys:
  - EMPTY on s223 (with its opening cut-scenes allowed): no enemies, no radio / subtitles / cut-scene, no squad; standing.
  - EMPTY on s111: the flag door (the hive's iris) stands open, the boss never wakes.
  - MISSION on s104: enemies there; the first trigger (s0) wakes its group; a death respawns in the same area instance;
    the stage crossing (h0 -> s111) and the clear each call the end callback once and you stay on s104 (no Action
    Report); the next load is the mission from its start again (no `mission fresh`).
  - EMPTY and MISSION on LP2 1-3: EMPTY has no enemies (inert AreaSet / AreaHit, the chapter script skipped); MISSION has
    them, a death respawns in place with the Battle Gauge held, and LP2's own clear / game over / area request / results
    scene (fed through `cprofile simulate`, the gates' own entry) end the level once each and leave you on 1-3.
  - Progress: the save files, LPCStats.ini, LPCUnlocks.ini, LPC.ini [UI] Last* and [LP1Test] Redirect hash the same
    before and after, and sGameManager +0xF4 (mCampaignProgressNo) is unchanged.
  - Off is the campaign as always: after `cprofile set off` s104 loads with its enemies and nothing refused.
The end callback here is the door's logging one (`cprofile endtest on`); Forge1's Construct registers its own."""
import glob
import hashlib
import os

NAME = "construct profile: EMPTY / MISSION on s223, s111, s104 and LP2 1-3; ends call back and stay; no progress written"
NEEDS = None
TAGS = ("construct",)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def progress(s):
    game = os.path.join(ROOT, "game", s.copy)
    out = {}
    for p in sorted(glob.glob(os.path.join(os.path.expanduser("~"), "Documents", "CAPCOM", "LOST PLANET 2", "*", "*Save*"))):
        out["save " + os.path.basename(os.path.dirname(p))] = hashlib.sha1(open(p, "rb").read()).hexdigest()[:12]
    for f in ("LPCStats.ini", "LPCUnlocks.ini"):
        p = os.path.join(game, f)
        out[f] = hashlib.sha1(open(p, "rb").read()).hexdigest()[:12] if os.path.exists(p) else None
    lines = open(os.path.join(game, "LPC.ini"), encoding="utf-8", errors="replace").read().splitlines()
    out["[UI] Last*"] = [l for l in lines if l.startswith(("LastGame=", "LastStage=", "LastDifficulty="))]
    out["[LP1Test] Redirect"] = [l for l in lines if l.startswith("Redirect=")]
    out["gm+0xF4"] = s.read("@gm+0xF4:u32")
    return out


def enemies(s):
    """units of side 2 / 3 (sUnit +0xCD0: mission NPCs / enemies; you and the partners are 1, objects 5, empty VS 0)"""
    n, cls = 0, {}
    for u in s.units("--kind", "HVA", "--limit", "0", "--raw"):
        if u.get("you") or not u.get("addr") or (u.get("life") is not None and u["life"] <= 0):
            continue
        side = s.read("@0x%X:u8" % (int(u["addr"], 16) + 0xCD0))
        if side in (2, 3):
            n += 1
            cls[u["class"]] = cls.get(u["class"], 0) + 1
    return n, cls


def cps(s):
    return s.ok("cprofile", "status")


def mst(s):
    return s.call("mission", "status")


def run(s):
    s.cleanups.append(lambda: s.call("cprofile", "endtest", "off"))
    s.cleanups.append(lambda: s.call("cprofile", "set", "off"))
    s.cleanups.append(lambda: s.call("cprofile", "block", "off"))
    p0 = progress(s)
    s.ok("cprofile", "endtest", "on")

    # ---------------------------------------------------------------- LP1 EMPTY: s223
    st0 = cps(s)
    s.ok("cprofile", "set", "empty")
    s.check("set: next is empty, now unchanged until the load", cps(s)["next"] == "empty")
    s.warp("lp1 223", fresh=True, demos=True)
    s.sleep(6.0)
    st = cps(s)
    s.check("s223 EMPTY: profile now empty", st["now"] == "empty", now=st["now"])
    n, cls = enemies(s)
    s.number("s223_empty_enemies", n)
    s.check("s223 EMPTY: no enemies / squad", n == 0, enemies=cls)
    s.number("s223_empty_spawns_refused", st["spawns_refused_total"] - st0["spawns_refused_total"])
    s.check("s223 EMPTY: the level's spawns refused", st["spawns_refused_total"] > st0["spawns_refused_total"])
    m = mst(s)
    s.check("s223 EMPTY: no radio / subtitles", not m.get("subtitle") and not m.get("queued_subtitles")
            and m.get("radio_bits") in ("0x00000000", None), subtitle=m.get("subtitle"), radio=m.get("radio_bits"))
    s.check("s223 EMPTY: no group woken", m.get("groups_awake") == [0], groups=m.get("groups_awake"))
    d = s.call("mission", "demo")
    s.check("s223 EMPTY: no opening cut-scene", d.get("state") == "idle" and not d.get("played"), demo=d.get("state"),
            played=d.get("played"))
    doors = s.call("mission", "doors").get("doors", [])
    gate = [x for x in doors if x["kind"] == "vsgate"]
    s.check("s223 EMPTY: the VS gate stands open", gate and all(x["state"] == "open" for x in gate),
            gate=[(x["n"], x["state"]) for x in gate])
    a = s.pos()
    s.sleep(2.0)
    b = s.pos()
    s.check("s223 EMPTY: standing on the map (no fall)", abs(a[1] - b[1]) < 30 and b[1] > -5000, y0=a[1], y1=b[1])

    # ---------------------------------------------------------------- LP1 EMPTY: s111 (flag door, boss)
    s.warp("lp1 111", fresh=True)
    s.sleep(5.0)
    doors = s.call("mission", "doors").get("doors", [])
    flag = [x for x in doors if x["kind"] == "flag"]
    s.check("s111 EMPTY: the flag door is open", flag and all(x["state"] == "open" and not x["blocking"] for x in flag),
            doors=[(x["n"], x["state"], x.get("flag")) for x in flag])
    m = mst(s)
    s.check("s111 EMPTY: the boss stays asleep", all(not bo.get("awake") and not bo.get("alive") for bo in m.get("bosses", [])),
            bosses=m.get("bosses"))
    n, cls = enemies(s)
    s.check("s111 EMPTY: no enemies", n == 0, enemies=cls)

    # ---------------------------------------------------------------- LP1 MISSION: s104
    s.ok("cprofile", "set", "mission")
    s.warp("lp1 104", fresh=True)
    s.sleep(4.0)
    st = cps(s)
    inst = st["instance"]
    s.check("s104 MISSION: profile now mission", st["now"] == "mission", now=st["now"])
    n, cls = enemies(s)
    s.number("s104_mission_enemies", n)
    s.check("s104 MISSION: the level's enemies are there", n > 0, enemies=cls)
    s.ok("mission", "fire", "s0")
    s.sleep(2.0)
    m = mst(s)
    s.check("s104 MISSION: first trigger s0 wakes group 1", 1 in (m.get("groups_awake") or []), groups=m.get("groups_awake"))
    s.write("cheat.god", 0)
    r0 = m.get("respawns", 0)
    s.ok("mission", "die")
    t, back = 0.0, False
    while t < 90:
        s.sleep(2.0)
        t += 2.0
        m = mst(s)
        if m.get("respawns", 0) > r0 and not m.get("dead"):
            back = True
            break
    s.number("s104_respawn_s", t, " s")
    s.check("s104 MISSION: a death respawns on the map (no MISSION FAILED, no reload)",
            back and cps(s)["instance"] == inst and m.get("stage") == "s104", respawns=m.get("respawns"), t=t)
    e0 = cps(s)
    s.ok("mission", "fire", "h0")
    s.sleep(3.0)
    e1 = cps(s)
    s.check("s104 MISSION: the crossing (h0 -> s111) calls the end callback once",
            e1["ends_called"] == e0["ends_called"] + 1 and e1["last_end"] == "crossing", last=e1["last_end"],
            called=e1["ends_called"])
    m = mst(s)
    s.check("s104 MISSION: after the crossing you stay on s104", m.get("stage") == "s104" and not m.get("jump_pending")
            and e1["instance"] == inst, stage=m.get("stage"), jump=m.get("jump_pending"))
    s.ok("mission", "clear")
    s.sleep(6.0)
    e2 = cps(s)
    s.check("s104 MISSION: the clear calls the end callback once", e2["ends_called"] == e1["ends_called"] + 1
            and e2["last_end"] == "clear", last=e2["last_end"])
    m = mst(s)
    s.check("s104 MISSION: after the clear you stay (no Action Report, no next mission)",
            m.get("stage") == "s104" and not m.get("cleared") and m.get("profile_clear") and e2["instance"] == inst
            and not s.read("ui.report"), stage=m.get("stage"), cleared=m.get("cleared"))
    s.warp("lp1 104", fresh=False)
    s.sleep(3.0)
    m = mst(s)
    s.check("s104 MISSION: the next load is the mission from its start",
            not m.get("profile_clear") and m.get("groups_awake") == [0], groups=m.get("groups_awake"),
            cp=(m.get("checkpoint") or {}).get("from"))

    # ---------------------------------------------------------------- LP2 1-3 EMPTY
    s.ok("cprofile", "set", "empty")
    st0 = cps(s)
    s.warp("lp2 1 3")
    s.sleep(8.0)
    st = cps(s)
    n, cls = enemies(s)
    s.number("lp2_1_3_empty_enemies", n)
    s.check("LP2 1-3 EMPTY: no enemies", st["now"] == "empty" and n == 0, enemies=cls, swept=st["swept"] - st0["swept"])
    s.check("LP2 1-3 EMPTY: inert layouts + chapter script skipped",
            st["inert_layouts"] >= st0["inert_layouts"] + 2 and st["scripts_skipped"] > st0["scripts_skipped"],
            layouts=st["inert_layouts"] - st0["inert_layouts"])

    # ---------------------------------------------------------------- LP2 1-3 MISSION
    s.ok("cprofile", "set", "mission")
    s.warp("lp2 1 3", timeout=120)
    s.sleep(8.0)
    st = cps(s)
    inst = st["instance"]
    n, cls = enemies(s)
    s.number("lp2_1_3_mission_enemies", n)
    s.check("LP2 1-3 MISSION: the chapter's enemies are there", st["now"] == "mission" and n > 0, enemies=cls)
    s.write("cheat.god", 0)
    s.write("player.mLife", 0, unsafe=True, undo=False)
    t, back = 0.0, False
    while t < 90:
        s.sleep(2.0)
        t += 2.0
        try:   # Forge9 12-23: while LP2's respawn screen is up there is no player to read
            lf = s.read("player.mLife")
        except Exception:
            lf = None
        if lf and lf > 0:
            back = True
            break
    st = cps(s)
    s.number("lp2_respawn_s", t, " s")
    s.check("LP2 1-3 MISSION: a death respawns in place, the gauge held",
            back and st["instance"] == inst and st["gauge_holds_lp2"] >= 1, t=t, holds=st["gauge_holds_lp2"])
    e0 = cps(s)
    took = {w: s.ok("cprofile", "simulate", w).get("intercepted") for w in ("clear", "gameover", "area", "results")}
    s.sleep(3.0)
    e1 = cps(s)
    s.check("LP2 1-3 MISSION: clear / game over / area request / results all intercepted", all(took.values()), took=took)
    s.check("LP2 1-3 MISSION: one end callback per reason (clear, game over, area change)",
            e1["ends_called"] - e0["ends_called"] == 3, called=e1["ends_called"] - e0["ends_called"], ends=e1["ends"][-3:])
    sc = s.call("read", "scene").get("scene")
    s.check("LP2 1-3 MISSION: you stay on 1-3", sc == "aArea_1_03" and e1["instance"] == inst, scene=sc)

    # ---------------------------------------------------------------- progress block (no profile)
    s.ok("cprofile", "block", "on")
    s.check("block on: no progress", cps(s)["no_progress"])
    s.ok("cprofile", "block", "off")

    # ---------------------------------------------------------------- nothing written
    p1 = progress(s)
    for k in sorted(set(p0) | set(p1)):
        s.check("progress unchanged: %s" % k, p0.get(k) == p1.get(k), before=p0.get(k), after=p1.get(k))
    s.number("writers_refused", sum(cps(s)["writers_refused"].values()))

    # ---------------------------------------------------------------- Off = the campaign as always
    s.ok("cprofile", "set", "off")
    st0 = cps(s)
    s.warp("lp1 104", fresh=True)
    s.sleep(4.0)
    st = cps(s)
    n, cls = enemies(s)
    s.check("Off: s104 has its enemies, nothing refused", st["now"] == "off" and n > 0
            and st["spawns_refused_total"] == st0["spawns_refused_total"], enemies=n)
