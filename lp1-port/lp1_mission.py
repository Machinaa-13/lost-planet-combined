"""LP1 mission logic -> per-stage mission.json for our DLL mission runtime (Forge, 2026-11-02).

python lp1_mission.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry]      (no stage = all 37)

Reads source-files\\LP1 (read only). Writes only NEW files (never Capcom's, never other teammates' generated files):
  lpc\\<stage>\\mission.json              zones, spawn zones, bosses, continue points, jumps, messages, radio list
  lpc\\<stage>\\mission\\AreaSet_none.asl  an LP2 rAreaSetLayout with one inert zone (SUCCESS 0, far below the map)
  lpc\\redirect_mission_<stage>.txt        one line: our stage AreaSet -> AreaSet_none. The DLL puts this table in
                                         FRONT of the stage's normal tables only when [LP1Test] Mission=1, so LP2's
                                         sAreaSet stops waking groups by itself and our runtime does it with LP1's
                                         rules (flag gates, despawn). Normal Warp tables (stages.txt) are unchanged.

What LP1 does (notes\\lp1-missions.md, notes\\engine\\lp1.md "Mission logic"):
  rAreaHitLayout  tool\\mission<m>0\\s<stage>  in s<stage>.arc       trigger zones
  rAreaSetLayout  tool\\mission<m>0\\s<area>   in m<m>0_s<area>.arc  spawn / despawn zones (assigned to stages of a
                                                                   shared pack by collision footprint, like lp1_osf.py)
  rObjSet         same pack                                       boss byte (+0x14), destroy flag (Om userData[9])
Coordinates: LP1 world units are used as they are (lp1_osf.py / build_stage.py place LP1 records and scenery at LP1's
own coordinates in aArea_1_08), so every position here is already in LP2 space.

Messages: LP1 MSG1 files (source-files\\LP1\\message\\mes_usa\\msg_eng_0N.msg). Layout (decoded here, see
notes\\engine\\lp1.md "Messages"): 0x40-byte header ("MSG1", header size, file size, ...), then 6-byte cells
(u16 char code, u16 glyph index, u16 width); a cell whose third word is 0x0400 is a control code (code, param):
1 = end of message, 3 = new line, 5 = new page, 9/0x109 = wait (param = frames at 30/s), 2 = close window,
0x2B/0x12B = radio window / speaker portrait (param). Messages are numbered in file order. Zone message kinds 2 and
33 (and the per-mission radio lists) index msg_eng_02 (in-game radio), checked against the zones' places (s104
"use that VS" at the start, s111 "very large heat signature" before the hive).
"""
import argparse, collections, csv, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, qa_inventory, lp1_osf
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8

SRC1 = lp1_osf.SRC1
GAME_LPC = lp1_osf.GAME_LPC
MSGDIR = os.path.join(SRC1, "message", "mes_usa")
B = chr(92)

# Per-mission timed radio lists, transcribed from LP1 cMissionBase::play 0x009CE6C0 (radioMessage 0x009CDBB0:
# (doneBit, requestBit, message, delayFrames); a message shows when mission[8] has the request bit and not the done
# bit, after the delay (LP1 frame units, 30/s); showing sets the done bit; the list stops at the first one shown).
# Delays are the float immediates in play() (0x438C0000 = 280, 0x42C80000 = 100, 0x43960000 = 300, 0x43160000 = 150,
# 0x43C30000 = 390, 0x43FF0000 = 510, 0x449D8000 = 1260). Missions 0, 5, 8, 11 have no list (play returns).
# Stage2 2026-11-07: every mission transcribed (was Mission 1 only). Extra keys: "sets" = after this one shows, set
# request bit n (mission 9: 0x177 -> setMissionFlag(0x20000000, 8) = request 2); "always" = LP1 evaluates this entry
# even when an earlier one showed this frame (mission 9's second call is outside the chain).
def _r(done, req, msg, delay=0.0, **kw):
    return dict(done=done, req=req, msg=msg, delay=float(delay), **kw)


RADIO = {
    1: [_r(1, 0, 0x2A), _r(3, 2, 0x32, 280), _r(5, 4, 0x3C, 100)],
    # Stage2 2026-11-07: Mission 2 (s102 .. s123). Requests: 2 + 4 from message 99 (s105 h10, deferred below), the
    # others only from deferred messages 0x69 / 0x6E and no Mission 2 zone shows those (s121 h2 has 0x6E in its data
    # with the message SUCCESS bit off), so in LP1's data only 99 -> 100 play (Mirror's LP1 run: [8] bits 2..5).
    2: [_r(1, 0, 0x62), _r(3, 2, 99), _r(5, 4, 100), _r(7, 6, 0x69, 300), _r(9, 8, 0x6A), _r(0xB, 10, 0x6E),
        _r(0xD, 0xC, 0x6F), _r(0xF, 0xE, 0x70), _r(0x11, 0x10, 0x71), _r(0x13, 0x12, 0x74)],
    3: [_r(1, 0, 0x8C), _r(3, 2, 0x8D, 150), _r(5, 4, 0x8E, 150), _r(7, 6, 0x90, 150), _r(9, 8, 0x91, 150)],
    4: [_r(1, 0, 0xAC, 390), _r(3, 2, 0xAF), _r(5, 4, 0xB2), _r(7, 6, 0xB4)],
    6: [_r(1, 0, 0xF9), _r(3, 2, 0xFA)],
    7: [_r(1, 0, 0x11C), _r(3, 2, 0x11D), _r(5, 4, 0x11E), _r(7, 6, 0x11F), _r(9, 8, 0x120), _r(0xB, 10, 0x122, 150)],
    9: [_r(1, 0, 0x177, 150, sets=2), _r(3, 2, 0x178, always=1)],
    10: [_r(1, 0, 0x195, 510), _r(3, 2, 0x196, 1260), _r(5, 4, 0x1A4), _r(7, 6, 0x1A5), _r(9, 8, 0x1A6),
         _r(0xB, 10, 0x1A7), _r(0xD, 0xC, 0x1A8), _r(0xF, 0xE, 0x1A9), _r(0x11, 0x10, 0x193), _r(0x13, 0x12, 0x194),
         _r(0x15, 0x14, 0x197)],
}
NO_RADIO_LIST = (0, 5, 8, 11)
# Zone messages that LP1 does not show at once but turns into radio requests (sAreaHit::deferMessage 0x00655D80,
# called by the AreaHit message action 0x00656630): mission -> {message: [(requestBit, doneBit), ...]}. Each request
# is only made while its done bit is clear (cMissionBase::requestRadio 0x009CE2E0). Stage2 2026-11-07: all missions
# (was Mission 1 only); one message can make several requests (Mission 2: 99 -> 2 and 4).
DEFERRED = {
    1: {0x32: [(2, 3)], 0x3C: [(4, 5)]},
    2: {99: [(2, 3), (4, 5)], 0x69: [(6, 7)], 0x6E: [(10, 11), (12, 13), (14, 15), (16, 17)]},
    4: {0xAC: [(0, 1)], 0xB4: [(6, 7)]},
    6: {0xF9: [(0, 1), (2, 3)]},
    7: {0x11C: [(0, 1), (2, 3)], 0x11E: [(4, 5), (6, 7), (8, 9)], 0x122: [(10, 11)]},
    9: {0x177: [(0, 1)]},
    10: {0x1A4: [(4, 5), (6, 7)]},
}
# deferMessage returns 0 (not shown, nothing requested) for these: the radio list shows them.
SUPPRESSED = {10: [0x193, 0x194, 0x197]}
MSG_FILE_FOR_KIND = {2: 2, 33: 2}


# ------------------------------------------------------------------ messages
_msgs = {}


def msg_file(n):
    if n not in _msgs:
        d = open(os.path.join(MSGDIR, "msg_eng_%02d.msg" % n), "rb").read()
        if d[:4] != b"MSG1":
            raise ValueError("not MSG1")
        hdr = struct.unpack_from("<I", d, 4)[0]
        out, cur = [], []
        for o in range(hdr, len(d) - 5, 6):
            c, g, w = struct.unpack_from("<3H", d, o)
            if w == 0x0400:
                if c == 1:
                    out.append(cur)
                    cur = []
                else:
                    cur.append((c, g))
            else:
                cur.append(chr(c))
        _msgs[n] = out
    return _msgs[n]


def message(kind, no):
    """{'pages': [{'text', 'seconds'}], 'speaker': n} or None."""
    f = MSG_FILE_FOR_KIND.get(kind)
    if f is None:
        return None
    lst = msg_file(f)
    if not 0 <= no < len(lst):
        return None
    pages, text, secs, speaker = [], "", 0.0, -1
    for c in lst[no]:
        if isinstance(c, str):
            text += c
            continue
        code, p = c
        if code == 3:
            text += "\n"
        elif code == 0x12B:
            speaker = p
        elif code == 0x109:
            secs = p / 30.0
        elif code == 5:
            pages.append(dict(text=text.strip(), seconds=round(secs or 6.0, 2)))
            text, secs = "", 0.0
    if text.strip():
        pages.append(dict(text=text.strip(), seconds=round(secs or 6.0, 2)))
    if not pages:
        return None
    return dict(file=f, index=no, speaker=speaker, pages=pages)


# ------------------------------------------------------------------ zones
def fget(z, name, default=0):
    """XFS field by name, ignoring LP1's trailing / double spaces."""
    for k, v in z.items():
        if " ".join(k.split()) == name:
            return v
    return default


def geometry(z):
    pts = [[round(float(v), 2) for v in fget(z, "p->mSetPos%d" % i, [0, 0, 0, 0])[:3]] for i in range(4)]
    return dict(shape=fget(z, "SHAPE"), posY=round(float(fget(z, "p->mPosY")), 2), height=round(float(fget(z, "p->mHeight")), 2),
                radius=round(float(fget(z, "p->mRadius")), 2), pts=pts,
                centre=[round(sum(p[0] for p in pts) / 4, 1), round(float(fget(z, "p->mPosY")) + 50, 1),
                        round(sum(p[2] for p in pts) / 4, 1)])


def stand_point(stage, zj):
    """A place to stand inside the zone (for door tests and markers): LP1 floor under the zone's centre (or under
    points between the centre and each corner) between mPosY - 2 m and the top. None if no floor is found."""
    c = zj["centre"]
    lo, hi = zj["posY"], zj["posY"] + zj["height"]
    tries = [(c[0], c[2])] + [((c[0] * (4 - k) + p[0] * k) / 4, (c[2] * (4 - k) + p[2] * k) / 4)
                              for k in (1, 2, 3) for p in zj["pts"]]
    for x, z in tries:
        ys = [y for y in lp1_osf.surfaces_at(stage, x, z) if lo <= y <= hi]
        if ys:
            return [round(x, 1), round(min(ys) + 30.0, 1), round(z, 1)]
    # thin slabs on slopes (s104 h5: 110 cm high): the floor is inside the slab only along a band; search a grid
    xs = [p[0] for p in zj["pts"]]; zs = [p[2] for p in zj["pts"]]
    best = None
    for i in range(1, 24):
        for k in range(1, 24):
            x = min(xs) + (max(xs) - min(xs)) * i / 24.0
            z = min(zs) + (max(zs) - min(zs)) * k / 24.0
            if not in_quad(zj["pts"], x, z):
                continue
            for y in lp1_osf.surfaces_at(stage, x, z):
                if zj["posY"] <= y <= zj["posY"] + zj["height"]:
                    d = (x - c[0]) ** 2 + (z - c[2]) ** 2
                    if best is None or d < best[0]:
                        best = (d, [round(x, 1), round(y + 30.0, 1), round(z, 1)])
    return best[1] if best else None


def in_quad(pts, x, z):
    inside = False
    for i in range(4):
        (xi, _, zi), (xj, _, zj) = pts[i], pts[i - 1]
        if (zi > z) != (zj > z) and x < (xj - xi) * (z - zi) / (zj - zi) + xi:
            inside = not inside
    return inside


def flag(z, pre):
    return dict(ctrl=fget(z, pre + " CTRL"), kind=fget(z, pre + " KIND"), no=fget(z, pre + " NO"))


def zone_json(i, z, src):
    S, C = fget(z, "SUCCESS"), fget(z, "CHECK")
    out = dict(index=i, src=src, check=C, success=S, **geometry(z))
    if C & 4:
        out["flag1"] = flag(z, "CHECK FLAG1")
    if C & 8:
        out["flag2"] = flag(z, "CHECK FLAG2")
    if C & 2:
        out["trigger"] = fget(z, "CHECK TRIGGER")
    if S & 0x40:
        out["flagop"] = flag(z, "SUCCESS FLAG1")
    if S & 0x100:
        out["filter"] = [fget(z, "FILETR SET1"), fget(z, "FILETR SET2")]
    if S & 0x200:
        out["cont"] = dict(pos=[float(v) for v in fget(z, "CONTINUE POS", [0, 0, 0])[:3]],
                           angle=float(fget(z, "CONTINUE ANGLE", [0, 0, 0])[1]))
    if S & 2:
        st = fget(z, "SUCCESS AREA JUMP NO")
        out["jump"] = dict(stage="s%03x" % st, code=st, set=fget(z, "SUCCESS AREA JUMP SET"),
                           pos=[float(v) for v in fget(z, "SUCCESS AREA JUMP POS", [0, 0, 0])[:3]],
                           angle=float(fget(z, "SUCCESS AREA JUMP ANGLE", [0, 0, 0])[1]))
    if S & 8:
        e = fget(z, "SUCCESS EVENT NO")
        out["event"] = dict(no=e, kind=e >> 8, index=e & 0xFF)
    if S & 0x10:
        out["puppet"] = fget(z, "SUCCESS PUPPET NO")
    if S & 1:
        out["msg"] = dict(kind=fget(z, "SUCCESS MESSAGE KIND"), no=fget(z, "SUCCESS MESSAGE NO"), flag=fget(z, "SUCCESS MESSAGE FLAG"))
    if S & 4:
        st = fget(z, "SUCCESS STAGE NO")
        out["preload"] = dict(stage="s%03x" % st, code=st)
    if S & 0x80:
        out["objset"] = dict(groups=[g for g in (fget(z, "OBJ SET NO", -1), fget(z, "OBJ SET NO2", -1),
                                                fget(z, "OBJ SET NO3", -1), fget(z, "OBJ SET NO4", -1)) if g >= 0],
                             ctrl=fget(z, "OBJ SET CTRL"))
    return out


# ------------------------------------------------------------------ AreaSet replacement
def empty_asl():
    """LP2 rAreaSetLayout with one inert zone (SUCCESS 0, CHECK 0, far below every LP1 map), built on 1-08's own
    AreaSet like lp1_osf.build_asl, so the file has exactly the layout LP2 expects."""
    z = {"SHAPE": 1, "p->mPosY": -900000.0, "p->mHeight": 1.0, "p->mRadius": 1.0,
         "p->mSetPos0": [0.0, -900000.0, 0.0, 0.0], "p->mSetPos1": [1.0, -900000.0, 0.0, 0.0],
         "p->mSetPos2": [1.0, -900000.0, 1.0, 0.0], "p->mSetPos3": [0.0, -900000.0, 1.0, 0.0],
         "OBJ SET NO": 0, "OBJ SET NO2": -1, "OBJ SET NO3": -1, "OBJ SET NO4": -1, "OBJ SET CTRL": 0}
    data = lp1_osf.build_asl([z])
    j = xfs8.to_json(xfs8.XFS(data))
    for n in j["root"]["mpLayoutInfoList"]:
        if n:
            n["SUCCESS"] = 0
    data = xfs8.from_json(j)
    back = xfs8.XFS(data).root["mpLayoutInfoList"]
    assert len([b for b in back if b]) == 1 and all(b["SUCCESS"] == 0 for b in back if b)
    return data


# ------------------------------------------------------------------ one stage
def stage_order():
    return qa_inventory.stage_list()   # [(stage, 'Mission01'), ...] in campaign order


def mission_no(name):
    return int(name.split("Mission")[1][:2])


def next_mission_stage(stage):
    rows = stage_order()
    mine = dict(rows)[stage]
    seen = False
    for s, m in rows:
        if m == mine:
            seen = True
        elif seen and mission_no(m) != mission_no(mine):
            return s, m
    return None, None


def start_pos(stage):
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") == 5:
                    return [float(r["mPara1"]), float(r["mPara2"]), float(r["mPara3"])]
    return None


def convert(stage):
    rows = dict(stage_order())
    mname = rows[stage]
    mno = mission_no(mname)
    packs = qa_inventory.pack_names(stage)
    pack = packs[0]
    first_of_mission = [st for st, m in stage_order() if m == mname][0] == stage
    rep = dict(stage=stage, code=int(stage[1:], 16), mission=mno, mission_name=mname, pack=pack,
               first_stage_of_mission=first_of_mission,
               generated_by="work\\lp1-port\\lp1_mission.py (Forge)",
               note="LP1 coordinates = LP2 coordinates (as lp1_osf.py / build_stage.py place them). "
                    "Flags: (KIND, NO), bit 0x80000000 >> NO; KIND 0..7 global words, 8..15 mission words [0..7].")
    # AreaHit zones of the stage
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    hit = lp1_osf.lp1_zones(arc, "rAreaHitLayout")
    rep["hit"] = [zone_json(i, z, "hit") for i, z in enumerate(hit)]
    # AreaSet zones of the pack, assigned to this stage by footprint (shared packs), plus AreaHit obj-set zones
    stages = lp1_osf.pack_stages(pack)
    fps = lp1_osf.footprints(stages)
    pz = lp1_zones_pack(pack)
    centre = lambda z: (sum(fget(z, "p->mSetPos%d" % i)[0] for i in range(4)) / 4, fget(z, "p->mPosY") + 50,
                        sum(fget(z, "p->mSetPos%d" % i)[2] for i in range(4)) / 4)
    idx = {id(z): i for i, z in enumerate(pz)}
    mine = lp1_osf.assign(stage, list(pz), centre, fps, overlap=lp1_osf.PACK_OVERLAP)   # Fence 2026-11-07: every stage that covers it
    rep["set"] = [zone_json(idx[id(z)], z, "set") for z in mine]
    rep["set_pack_zones"] = len(pz)
    for zj in rep["hit"] + rep["set"]:
        zj["stand"] = stand_point(stage, zj)
    # ObjSet: bosses, destroy-flag objects, groups
    lp1 = {}
    for e in mtlib.Arc(os.path.join(SRC1, pack + ".arc")).entries:
        if e.type == mtlib.lp1_type_id("rObjSet"):
            lp1 = lp1_osf.read_lp1_osf(e.data)
            break
    bosses, destroy, groups = [], [], collections.Counter()
    recs = [r for k in lp1 for r in lp1[k] if not lp1_osf.is_template(r)]
    mine_recs = lp1_osf.assign(stage, recs, lambda r: r["pos"], fps, overlap=lp1_osf.PACK_OVERLAP)   # Fence 2026-11-07
    for r in mine_recs:
        cid = lp1_osf.REMAP.get(lp1_osf.name_of(r["cls"]))
        cid = lp1_osf.qa_inventory_id(cid) if cid else r["cls"]
        groups[r["group"]] += 1
        if r["boss"]:
            bosses.append(dict(cls=lp1_osf.name_of(cid), id="0x%08X" % cid, group=r["group"], kind=r["kind"],
                               index=r["index"], pos=[round(v, 1) for v in r["pos"]]))
        if r["kind"] == "Om" and r["userData"][9]:
            destroy.append(dict(cls=lp1_osf.name_of(cid), group=r["group"], bit=r["userData"][9], index=r["index"],
                                pos=[round(v, 1) for v in r["pos"]]))
    for b in bosses:
        # where a stand-in is put down (the DLL's broken-boss fallback): the floor point of the zone that wakes the
        # boss's group. Not under the boss itself: LP1's s111 boss hangs 17 m up over a pit (floor there: y -1683).
        wake = [z for z in rep["set"] + rep["hit"] if "objset" in z and z["objset"]["ctrl"] == 0 and b["group"] in z["objset"]["groups"]]
        b["stand_in_at"] = wake[0]["stand"] if wake and wake[0].get("stand") else None
    rep["bosses"] = bosses
    rep["destroy"] = destroy
    rep["groups"] = {str(g): n for g, n in sorted(groups.items())}
    # start, continue points, messages, radio
    rep["start"] = start_pos(stage)
    rep["continues"] = [dict(zone=z["index"], **z["cont"]) for z in rep["hit"] if "cont" in z]
    msgs = {}
    for z in rep["hit"] + rep["set"]:
        if "msg" in z:
            m = message(z["msg"]["kind"], z["msg"]["no"])
            msgs["%d:%d" % (z["msg"]["kind"], z["msg"]["no"])] = m
    radio = RADIO.get(mno, [])
    for r in radio:
        msgs["33:%d" % r["msg"]] = message(33, r["msg"])
    rep["messages"] = msgs
    rep["radio"] = radio
    # Stage2 2026-11-07: first (request, done) pair as before (older DLLs read only that); the rest in "also"
    rep["deferred"] = {str(k): dict(req=v[0][0], done=v[0][1], also=[list(x) for x in v[1:]])
                       for k, v in DEFERRED.get(mno, {}).items()}
    rep["suppressed"] = SUPPRESSED.get(mno, [])
    ns, nm = next_mission_stage(stage)
    last_of_mission = [s for s, m in stage_order() if m == mname][-1] == stage
    rep["next"] = dict(stage=ns, mission=nm) if ns else None
    rep["last_stage_of_mission"] = last_of_mission
    # what the runtime does not do yet, so a reader of the JSON sees it
    todo = []
    for z in rep["hit"] + rep["set"]:
        if "event" in z:
            todo.append("zone %s%d: real-time event %d (kind %d) not run (flags it sets are not known)" % (z["src"], z["index"], z["event"]["no"], z["event"]["kind"]))
        if "puppet" in z:
            todo.append("zone %s%d: puppet demo %d not played" % (z["src"], z["index"], z["puppet"]))
        if z["success"] & 0x400:
            todo.append("zone %s%d: stage special (boss arena) not done" % (z["src"], z["index"]))
        if "msg" in z and msgs.get("%d:%d" % (z["msg"]["kind"], z["msg"]["no"])) is None:
            todo.append("zone %s%d: message kind %d not decoded" % (z["src"], z["index"], z["msg"]["kind"]))
    if destroy:
        todo.append("%d destroy-flag objects: the runtime doesn't watch them yet" % len(destroy))
    if mno not in RADIO and mno not in NO_RADIO_LIST:   # Stage2 2026-11-07
        todo.append("mission %d radio list not transcribed" % mno)
    rep["todo"] = todo
    return rep


def lp1_zones_pack(pack):
    p = os.path.join(SRC1, pack + ".arc")
    return lp1_osf.lp1_zones(mtlib.Arc(p), "rAreaSetLayout") if os.path.exists(p) else []


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    stages = a.stages or [s for s, _ in stage_order()]
    asl = empty_asl()
    for s in stages:
        if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
            print("STOP file found; stopping before", s)
            break
        rep = convert(s)
        print("%s: mission %d, %d trigger zones, %d spawn zones, bosses %s, continues %d, messages %d, todo %d" % (
            s, rep["mission"], len(rep["hit"]), len(rep["set"]), [b["cls"] + " g%d" % b["group"] for b in rep["bosses"]],
            len(rep["continues"]), len([m for m in rep["messages"].values() if m]), len(rep["todo"])))
        if a.dry:
            continue
        write(os.path.join(a.out, s, "mission.json"), json.dumps(rep, indent=1, ensure_ascii=False).encode("utf-8"))
        write(os.path.join(a.out, s, "mission", "AreaSet_none.asl"), asl)
        table = ("# LP1 mission mode (Forge, lp1_mission.py): loaded IN FRONT of the stage's tables only when\n"
                 "# [LP1Test] Mission=1. LP2's sAreaSet gets an inert layout; the DLL mission runtime wakes / deletes\n"
                 "# the ObjSet groups itself with LP1's rules (lpc\\%s\\mission.json).\n"
                 "rAreaSetLayout\tlpc\\%s\\AreaSet_lp1\tlpc\\%s\\mission\\AreaSet_none\n") % (s, s, s)
        walls = solid_walls(s, a.out)
        keys = collision_keys(s, a.out) if walls else {}   # Lot 2026-11-06: stages.txt only needed with walls
        for name, n in walls:
            key = keys.get(name.lower(), "lpc\\scr\\stage1\\%s\\%s" % (s, name))
            table += ("# LP1 walls its humans collide with, not blocking in LP2 (%d faces), made solid (see solid_walls)\n"
                      "rCollision\t%s\tlpc\\%s\\mission\\%s\n") % (n, key, s, name)
        if walls:
            print("   solid walls:", walls)
        write(os.path.join(a.out, "redirect_mission_%s.txt" % s), table.encode("utf-8"))


# LP1 walk collision (ataris*) carries "special" wall faces with attribute 0x80080000 (236 in s104, in 20 stages). The
# SBC converter (lp1_sbc.map_attr) keeps them as LP2 0x40080000, which LP2's player does NOT collide with, so they let
# you walk through places LP1 closes off: s104's snow drift at (-6700, -17900, 1800) sits on such a wall (10 faces from
# (-6335, 1023) to (-7008, 2794), 12 m tall) and Chris walked through it (2026-11-02). In mission mode we load a copy
# of the walk collision where these faces get LP2's plain walk attribute (solid for everyone). New files only:
# lpc\<stage>\mission\<ataris name>.sbc, redirected by redirect_mission_<stage>.txt in front of the stage's tables.
# Lot 2026-11-06: WRONG ASSUMPTION, reverted. 0x80080000 walls are VS-only in LP1, and a human walks through them
# (Chris could not get into s104's parking passage or through a warehouse doorway with them made solid).
# LP1's face test (0x0043AFB0): a face hits a query if attr & query & 0x3FFFFF00; a special face (bit 31) inverts
# the query, so it blocks every unit whose collision mask LACKS its bits. LP1's masks (cScrAdj init 0x009C0840,
# mCollisionAttr): humans uHm* 0x85000, VS uVs* 0x6000, Akrid uAk* 0x8F400. LP2 uses the same scheme one bit lower
# (sCollision::vfunc_15 0x004D2420, special bit 30) with masks humans 0x185000 (uHuman slot 73 0x00C1FFB0), VS
# 0x106000 (0x00B19560; 0x2400 while mControlStatus 3), Akrid 0x183400 (0x00A88700). So lp1_sbc.map_attr's
# 0x8000xxxx -> 0x4000xxxx already blocks the same humans / VS as LP1. Only a face LP1's human collides with but
# the mapped LP2 face lets LP2's human through is made solid here; for all 37 stages that set is empty (s104's
# drift is LP1 deep snow, attr 0x80000200 in tamas104: Wayne wades through it, a VS can't).
LP1_HUMAN_MASK, LP2_HUMAN_MASK = 0x85000, 0x185000


def lp1_blocks(attr, query):
    """LP1 0x0043AFB0 face filter (Lot 2026-11-06)."""
    q = query & 0x3FFFFF00
    if attr & 0x80000000:
        q ^= 0x3FFFFF00
    return (attr & 0x3FFFFF00 & q) != 0


def lp2_blocks(attr, query):
    """LP2 sCollision::vfunc_15 0x004D2420 face filter (Lot 2026-11-06)."""
    q = query & 0x3FFFFFFF
    if attr & 0x40000000:
        return (attr & 0x3FFFFFFF & (q ^ 0x3FFFFFFF)) != 0
    return (attr & q) != 0


def solid_for_humans(attr):
    """LP1 walk attribute that LP1's human collides with but its LP2 mapping lets LP2's human through."""
    import lp1_sbc
    return lp1_blocks(attr, LP1_HUMAN_MASK) and not lp2_blocks(lp1_sbc.map_attr(attr, "atari")[0], LP2_HUMAN_MASK)


def collision_keys(stage, out_root):
    """basename (lower) -> the LP2 path the stage's own tables redirect rCollision from (s151 uses s131's files)."""
    keys = {}
    for line in open(os.path.join(out_root, "stages.txt"), encoding="utf-8", errors="replace"):
        col = line.rstrip("\r\n").split("\t")
        if len(col) < 2 or "(" + stage + ")" not in col[0]:
            continue
        for t in col[1].split(";"):
            p = os.path.join(os.path.dirname(out_root), t.strip())
            if not os.path.exists(p):
                continue
            for l in open(p, encoding="utf-8", errors="replace"):
                c = l.rstrip("\r\n").split("\t")
                if len(c) >= 3 and c[0] == "rCollision":
                    keys.setdefault(c[1].split(B)[-1].lower(), c[1])
    return keys


def solid_walls(stage, out_root):
    import lp1_sbc
    a1 = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    done = []
    orig = lp1_sbc.map_attr
    solid = {}   # Lot 2026-11-06: per attribute, from LP1's / LP2's collision masks (was SOLID_ATTRS)
    def is_solid(attr):
        if attr not in solid:
            solid[attr] = solid_for_humans(attr)
        return solid[attr]
    def patched(attr, kind):
        return lp1_sbc.LP2_PLAIN[kind] if is_solid(attr) else orig(attr, kind)
    for e in a1.entries:
        name = e.name.split(B)[-1]
        if e.type != mtlib.lp1_type_id("rCollision") or not name.lower().startswith("atari"):
            continue
        import lp1_geo
        n = sum(1 for f in lp1_geo.Lp1Collision(e.data).faces if is_solid(f[3]))
        if not n:
            continue
        lp1_sbc.map_attr = patched
        try:
            sbc, info = lp1_sbc.from_lp1(e.data, "atari")
        finally:
            lp1_sbc.map_attr = orig
        data = sbc.write(keep_garbage=False)
        probs = lp1_sbc.verify(lp1_sbc.Sbc.read(data))
        if probs:
            raise ValueError("%s %s: SBC check: %s" % (stage, name, probs[:3]))
        write(os.path.join(out_root, stage, "mission", name + ".sbc"), data)
        done.append((name, n))
    return done


if __name__ == "__main__":
    main()
