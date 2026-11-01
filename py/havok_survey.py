"""Havok survey (job 06, Track E): every place LP2's game code calls into Havok, grouped by use, to size a Jolt
replacement. Reads the exe directly (no Ghidra) plus work/function-map. Write-up: notes/rewrite-track.md.

  python py/havok_survey.py     writes work/rebuild/havok_calls.csv, havok_glue.csv, havok_entry.csv; prints tables

Layers
  H     Havok library: library_bucket() == "havok" at 0x01000000+ (rebuild_scope.py), minus 1-8 byte stubs that
        identical-code folding shares with game vtables (ret / return 0 / return true): calls to those are not
        Havok use.
  G     Havok glue, the Capcom code that owns Havok objects. A game function is glue if it
          - calls H directly, or
          - writes a Havok vtable (a Havok object built in place or on the stack, e.g. a ray collector), or
          - takes sHavok's lock (writes sHavok+0x6911, the "inside Havok" flag every sHavok wrapper sets), or
          - is a method of sHavok / sPlanetHavok / HavokInfo / cHavokJobThreadMediator / uHavokModel / uHavokUnit /
            uHavokTool* / rHk* (not the rHavok*Layout XML resources: they hold only numbers).
  users Game functions outside G that call G. Grouped per call site: calls to the constraint-rig builders count as
        "ragdolls / constraint rigs"; every other site takes the group of the calling function's class (its
        namespace, or the nearest named function within 8 KB for an unnamed FUN_).
  Callers at 0x01040000+ are unidentified code inside the library blocks (Havok/Scaleform/CRT); they are listed as
  "library-internal" and left out of the use groups.

Call sites: E8 (call) / E9 (jmp) rel32 in each function's bytes [address, address + size) whose target is the start
of an H or G function. Virtual calls through Havok objects (body->m_motion vtable, shape vtables) are invisible to
this; they happen inside the glue (see notes).
"""
import bisect, collections, csv, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rebuild_scope as rs  # noqa: E402
from area_table import PE, EXE  # noqa: E402

WORK = os.path.dirname(HERE)
FM = os.path.join(WORK, "function-map")
RB = os.path.join(WORK, "rebuild")
csv.field_size_limit(10**8)

LIB_INTERNAL_FROM = 0x01040000
G_SPLANETHAVOK = 0x01852190  # g_sPlanetHavok (work/structure/singletons.csv)
# rHavokConstraintLayout / rHavokLinkCollisionLayout / rHavokVertexLayout / rHavokVehicleData are Capcom XML
# layouts that only hold numbers (shape, size, mass, damping...); they never touch Havok, so they are not glue.
GLUE_CLASSES = re.compile(r"^(sHavok|sPlanetHavok|HavokInfo|cHavokJobThreadMediator|uHavokModel|uHavokUnit|uHavokTool\w*|rHk\w*)($|::)")
LOCK = re.compile(rb"\xc6[\x80-\x83\x85-\x87]\x11\x69\x00\x00[\x00\x01]")  # mov byte [reg+0x6911], 0/1

# Havok entry points, named from decompiles of the glue (work/scratch/harmonizer, not committed).
# Names follow the Havok 6.x API; "?" = inferred from use, not from a symbol.
KNOWN = {
    0x01067E10: "hkpWorld::setGravity", 0x01068510: "hkpWorld::removeEntity", 0x010683C0: "hkpWorld::addEntity",
    0x0106E6D0: "hkpWorld::addPhysicsSystem", 0x0106E470: "hkpWorld::addConstraint",
    0x0106E570: "hkpWorld::createAndAddConstraintInstance", 0x0106AE90: "hkpWorld::hkpWorld(cinfo)",
    0x010690E0: "hkpWorld::castRay", 0x0106F4C0: "hkpRigidBody::hkpRigidBody(cinfo)",
    0x0106FF40: "hkpRigidBodyCinfo::hkpRigidBodyCinfo", 0x0106F710: "hkpRigidBody::getCinfo ?",
    0x0106F9F0: "hkpRigidBody::setPosition", 0x0106FA20: "hkpRigidBody::setRotation",
    0x0106F140: "hkpRigidBody vector op (cm->m) ?", 0x0106EF70: "hkpRigidBody::setMotionType",
    0x01066AD0: "hkpEntity::activate ?", 0x01066E10: "hkpEntity::addEntityListener ?",
    0x01067100: "hkpEntity::addCollisionListener ?", 0x010704C0: "hkpConstraintInstance::hkpConstraintInstance",
    0x01071ED0: "hkpLimitedHingeConstraintData ctor", 0x01072270: "hkpBallAndSocketConstraintData ctor",
    0x010714A0: "hkpRagdollConstraintData ctor", 0x01074090: "hkpGenericConstraintData ctor",
    0x010C5110: "hkpSphereShape ctor", 0x010C67C0: "hkpBoxShape ctor", 0x010C7380: "hkpCapsuleShape ctor",
    0x010C8B20: "hkpCylinderShape ctor", 0x010CAA00: "hkpConvexVerticesShape ctor", 0x010CCD60: "hkpListShape ctor ?",
    0x011230F0: "mass properties (inertia tensor computer) ?", 0x0104E410: "hkThreadMemory::allocate ?",
    0x0104E480: "hkThreadMemory::deallocate ?", 0x0104DA60: "hkReferencedObject::removeReference ?",
    0x0104D9C0: "hkReferencedObject::addReference ?", 0x01046700: "hkBinaryPackfileReader ctor ?",
}

# Glue functions, labelled from decompiles: address -> (what, feature)
GLUE_KNOWN = {
    0x00809E00: ("load rHkCollision packfile; create hkpWorld from its cinfo if none; add its physics system", "static mesh world (MOPP)"),
    0x0080E190: ("create the hkpWorld (gravity from sGameManager::mHavokGravity)", "world"),
    0x00807300: ("tear down the world and all bodies", "world"),
    0x008075D0: ("Havok init: memory, thread pool, job queue", "world"),
    0x008081A0: ("set world gravity", "world"),
    0x00808260: ("remove a body from the world and release it", "body lifecycle"),
    0x0080A5E0: ("create hkpRigidBody from cinfo and add it to the world", "body lifecycle"),
    0x0080A640: ("fill body cinfo: transform, motion type (dynamic / keyframed / fixed), quality, mass", "body lifecycle"),
    0x0080AA40: ("sphere body", "shapes: primitives"), 0x0080AB70: ("box body", "shapes: primitives"),
    0x0080ACA0: ("capsule body", "shapes: primitives"), 0x0080AE30: ("cylinder body", "shapes: primitives"),
    0x0080CF90: ("convex hull body from points", "shapes: convex hull"),
    0x0080D260: ("compound body from a shape list (sphere/capsule/cylinder/box/transform/convex -> list shape)", "shapes: compound"),
    0x0080CD00: ("locked: box body with HavokInfo defaults", "shapes: primitives"),
    0x0080CE00: ("locked: capsule body with HavokInfo defaults", "shapes: primitives"),
    0x0080E0A0: ("locked: convex hull body", "shapes: convex hull"),
    0x0080E310: ("locked: compound body (shape list) with HavokInfo defaults", "shapes: compound"),
    0x0080E400: ("locked: compound body (shape list)", "shapes: compound"),
    0x00806150: ("HavokInfo ctor (body creation parameters)", "body lifecycle"),
    0x00806090: ("HavokInfo default ctor", "body lifecycle"),
    0x008082E0: ("set body rotation (quaternion)", "body state write"),
    0x008083D0: ("set body position (cm -> m)", "body state write"),
    0x00808480: ("set body position + rotation", "body state write"),
    0x00808A90: ("set motion type: dynamic / keyframed / fixed", "body state write"),
    0x00808980: ("set body field +0x198", "body state write"),
    0x00808670: ("motion vslot 0x40 (set linear velocity ?)", "velocity / impulse"),
    0x008085C0: ("motion vslot 0x44 (set angular velocity ?)", "velocity / impulse"),
    0x00808720: ("motion vslot 0x4C (apply linear impulse ?)", "velocity / impulse"),
    0x008087D0: ("motion vslot 0x54 (apply angular impulse ?)", "velocity / impulse"),
    0x00808880: ("motion vslot 0x58 (apply impulse at point ?)", "velocity / impulse"),
    0x008089E0: ("rigid body vector op, cm -> m", "velocity / impulse"),
    0x0084BA90: ("set velocity (vslot 0x40) on a list of bodies", "velocity / impulse"),
    0x0084BBA0: ("apply impulse (vslot 0x54) to a list of bodies", "velocity / impulse"),
    0x00808B10: ("get body rotation", "body state read"), 0x00808BB0: ("get body position (m -> cm)", "body state read"),
    0x00808C50: ("get body position + rotation", "body state read"),
    0x00808D30: ("get angular velocity", "body state read"), 0x00808DC0: ("get linear velocity", "body state read"),
    0x00808E50: ("ray cast against the Havok world: hit yes/no", "ray casts"),
    0x00808F90: ("ray cast against the Havok world: hit point", "ray casts"),
    0x00807280: ("attach entity + collision listener to a body (contact callbacks)", "contact callbacks"),
    0x00805FA0: ("record a contact pair (callback buffer, max 127)", "contact callbacks"),
    0x00809C40: ("limited-hinge constraint between two bodies", "constraints"),
    0x00809D30: ("ball-and-socket constraint between two bodies", "constraints"),
    0x00809170: ("ragdoll constraint between two bodies", "constraints"),
    0x0080AFC0: ("generic constraint (constraint kit) + add to world", "constraints"),
    0x0080B1C0: ("build a rig from rHavokConstraintLayout: one body per joint (sphere/capsule/cylinder/box) at the joint matrix, joined by ragdoll / hinge / ball-socket constraints", "constraint rigs"),
    0x0084B950: ("load an object's rHkCollision (uOm / uWp / uVs) into sPlanetHavok's object slots", "static mesh world (MOPP)"),
    0x0084BD60: ("ScrList mType 15: load the area rHkCollision", "static mesh world (MOPP)"),
}
RIG = {0x0080B1C0, 0x0080AFC0, 0x00809170, 0x00809C40, 0x00809D30}

# Use groups, first match wins, on the calling function's class.
GROUPS = [
    ("vehicles (hkpVehicle*)", r"^uHavokToolVehicle|^rHavokVehicleData"),
    ("Havok dev tool units", r"^uHavokTool|^uHavokUnit"),
    ("projectiles", r"^uShell|Shell\d|^cShell|Grenade|Bullet|Missile|Rocket|^uBomb"),
    ("Vital Suits", r"^uVitalSuit|^uVs[0-9A-Fa-f]{2}|^cThink\w*Vs|^cNetActVs"),
    ("debris / props / map objects", r"^uOm|^cThinkOm|^uWp|^cNetPartsBreak|Break|^uEventWeapon|^uWeapon|Parts|^cCustomParts|^uEffect|Debris|^uPiece|^uIdCustomize"),
    ("characters", r"^uHavokModel|^uCharacter|^uFighter|^uHuman|^uHm|^uAk|^uAkrid|^uEm|^uPl|^cThink|^cFSM|^rHavokLinkCollisionLayout|^rHavokVertexLayout"),
    ("area world / setup", r"^sHavok|^sPlanetHavok|^HavokInfo|^cHavok|^rHk|^sArea|^cArea|^aArea|^a[A-Z]|^sPlanetArea|^sScr|^sGameManager|^sPlanetMain|^sArchive|^sPlanetStorage|^sCollision"),
]
SUB_GROUP = {"Weapons": "projectiles", "Map objects": "debris / props / map objects", "Vital Suits": "Vital Suits",
             "Enemy": "characters", "Player": "characters", "AI": "characters", "Characters (shared)": "characters",
             "Area loading": "area world / setup"}
CORE = "core glue (sHavok + body factory)"


def rtti_vtables():
    vt, members = {}, collections.defaultdict(set)
    for v in csv.DictReader(open(os.path.join(FM, "vtables_raw.csv"), encoding="utf-8")):
        col = v["col"]
        if col.startswith("hk"):
            cls = col.split("+")[0].split("@")[0]
            vt[int(v["vtable"], 16)] = cls
            for i, e in enumerate(v["entries"].split()):
                members[int(e, 16)].add(f"{cls}[{i}]")
    return vt, members


def body(pe, f):
    a = int(f["address"], 16)
    return a, (pe.raw(a, int(f["size"])) or b"")


def scan_calls(a, b, targets):
    out = []
    for op, kind in ((b"\xe8", "call"), (b"\xe9", "jmp")):
        i = b.find(op)
        while i != -1:
            if i + 5 <= len(b):
                t = (a + i + 5 + struct.unpack_from("<i", b, i + 1)[0]) & 0xFFFFFFFF
                if t in targets and t != a:
                    out.append((a + i, t, kind))
            i = b.find(op, i + 1)
    return out


def scan_imm(a, b, values):
    """4-byte matches of any value in `values` (vtable / global addresses) anywhere in the function."""
    out = []
    for v in values:
        p = struct.pack("<I", v)
        i = b.find(p)
        while i != -1:
            out.append((a + i, v))
            i = b.find(p, i + 1)
    return out


def class_of(funcs, starts, addr):
    f = funcs["0x%08x" % addr]
    if f["namespace"]:
        return f["namespace"], "class"
    k = bisect.bisect_left(starts, addr)
    best = None
    for j in list(range(k - 1, max(k - 40, -1), -1)) + list(range(k + 1, min(k + 40, len(starts)))):
        s = starts[j]
        ns = funcs["0x%08x" % s]["namespace"]
        if ns and abs(s - addr) < 0x2000 and (best is None or abs(s - addr) < abs(best[0] - addr)):
            best = (s, ns)
    return (best[1], "neighbour") if best else ("", "none")


def group_of(a, cls, sub, target=None):
    if a >= LIB_INTERNAL_FROM:
        return "library-internal"
    if rs.in_havok_glue(a) or re.match(r"^(sHavok|sPlanetHavok|HavokInfo|cHavok)", cls or ""):
        return CORE
    if target in RIG:
        return "ragdolls / constraint rigs"
    for g, rx in GROUPS:
        if cls and re.search(rx, cls):
            return g
    return SUB_GROUP.get(sub, "other")


def main():
    pe = PE(EXE)
    funcs = rs.load_funcs()
    starts = sorted(int(a, 16) for a in funcs)
    vt, members = rtti_vtables()
    game = {int(a, 16): f for a, f in funcs.items() if rs.game_function(f)}
    H = {int(a, 16): f for a, f in funcs.items()
         if rs.library_bucket(f) == "havok" and int(a, 16) >= rs.GAME_CODE_END and int(f["size"]) > 8}

    hname = {}
    for a, f in H.items():
        a_, b = body(pe, f)
        writes = sorted({vt[v] for _, v in scan_imm(a_, b, vt)})
        parts = [KNOWN[a]] if a in KNOWN else []
        if a in members:
            parts.append("slot " + ",".join(sorted(members[a])[:3]) + ("..." if len(members[a]) > 3 else ""))
        if writes:
            parts.append("writes vtable " + ",".join(writes[:4]) + ("..." if len(writes) > 4 else ""))
        hname[a] = "; ".join(parts)

    direct, vtref, gref, calls_any, why = (collections.defaultdict(list) for _ in range(5))
    targets = set(H) | set(game)
    for a, f in game.items():
        a_, b = body(pe, f)
        for site, t, k in scan_calls(a_, b, targets):
            calls_any[a].append((site, t, k))
            if t in H:
                direct[a].append((site, t, k))
        for site, v in scan_imm(a_, b, vt):
            vtref[a].append((site, vt[v]))
        if scan_imm(a_, b, [G_SPLANETHAVOK]):
            gref[a] = True
        if direct[a]:
            why[a].append("calls Havok")
        if vtref[a]:
            why[a].append("Havok vtable")
        if LOCK.search(b):
            why[a].append("sHavok lock")
        if GLUE_CLASSES.match(f["namespace"]):
            why[a].append("glue class")
    G = {a for a, w in why.items() if w and a < LIB_INTERNAL_FROM}

    users = collections.defaultdict(list)
    for a, sites in calls_any.items():
        if a in G:
            continue
        for site, t, k in sites:
            if t in G:
                users[a].append((site, t, k))

    rows = []

    def add(layer, a, site, t, k, what):
        f = game[a]
        cls, how = class_of(funcs, starts, a)
        sub = rs.subsystem(f)
        rows.append({"layer": layer, "group": group_of(a, cls, sub, t if layer == "user" else None),
                     "caller": "0x%08x" % a, "caller_name": (f["namespace"] + "::" if f["namespace"] else "") + f["name"],
                     "caller_class": cls, "class_from": how, "subsystem": sub, "site": "0x%08x" % site, "kind": k,
                     "target": "0x%08x" % t if t else "", "target_what": what,
                     "feature": GLUE_KNOWN.get(t, ("", ""))[1] if layer == "user" else ""})
    for a in direct:
        for site, t, k in direct[a]:
            add("direct", a, site, t, k, hname.get(t, ""))
    for a in vtref:
        for site, c in vtref[a]:
            add("vtable", a, site, 0, "imm", "Havok object " + c)
    for a in users:
        for site, t, k in users[a]:
            tf = game[t]
            add("user", a, site, t, k, GLUE_KNOWN.get(t, ((tf["namespace"] + "::" if tf["namespace"] else "") + tf["name"], ""))[0])
    rows.sort(key=lambda r: (r["layer"], r["group"], r["caller"], r["site"]))
    with open(os.path.join(RB, "havok_calls.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)

    # glue table
    usersites = collections.Counter(r["target"] for r in rows if r["layer"] == "user")
    with open(os.path.join(RB, "havok_glue.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["address", "size", "name", "why_glue", "havok_calls", "user_sites", "feature", "what"])
        for a in sorted(G):
            f = game[a]
            k, (what, feat) = "0x%08x" % a, GLUE_KNOWN.get(a, ("", ""))
            w.writerow([k, f["size"], (f["namespace"] + "::" if f["namespace"] else "") + f["name"], "+".join(why[a]),
                        len(direct[a]), usersites.get(k, 0), feat, what])

    ent = collections.defaultdict(lambda: [0, set()])
    for r in rows:
        if r["layer"] == "direct" and r["group"] != "library-internal":
            ent[r["target"]][0] += 1
            ent[r["target"]][1].add(r["caller"])
    with open(os.path.join(RB, "havok_entry.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["havok_function", "size", "sites", "callers", "what"])
        for t in sorted(ent, key=lambda x: -ent[x][0]):
            w.writerow([t, H[int(t, 16)]["size"], ent[t][0], len(ent[t][1]), hname.get(int(t, 16), "")])

    # ---- summary
    gbytes = sum(int(game[a]["size"]) for a in G)
    print(f"Havok library H: {len(H)} functions. Glue G: {len(G)} functions, {gbytes:,} bytes "
          f"({sum(1 for a in G if rs.in_havok_glue(a))} in the sHavok TU + body factory). "
          f"Users of glue: {len(users)} functions. Havok entry points reached: {len(ent)}. "
          f"Functions touching g_sPlanetHavok: {len(gref)}")
    by = collections.defaultdict(collections.Counter)
    fns = collections.defaultdict(lambda: collections.defaultdict(set))
    for r in rows:
        by[r["group"]][r["layer"]] += 1
        fns[r["group"]][r["layer"]].add(r["caller"])
    gl = collections.defaultdict(set)
    for a in gref:
        if a < LIB_INTERNAL_FROM:
            cls, _ = class_of(funcs, starts, a)
            gl[group_of(a, cls, rs.subsystem(game[a]))].add(a)
    print(f"{'group':36} {'glue-call sites / fns':>22} {'direct Havok sites / fns':>25} {'vtable refs':>11} {'g_sPlanetHavok fns':>19}")
    order = sorted(set(by) | set(gl), key=lambda g: (g == "library-internal", -by[g]["user"] - by[g]["direct"]))
    for g in order:
        c, s = by[g], fns[g]
        print(f"{g:36} {c['user']:>12} / {len(s['user']):<8} {c['direct']:>14} / {len(s['direct']):<8} {c['vtable']:>11} {len(gl[g]):>19}")
    feat = collections.defaultdict(collections.Counter)
    for r in rows:
        if r["layer"] == "user" and r["feature"]:
            feat[r["group"]][r["feature"]] += 1
    print("\nfeatures by group (glue-call sites):")
    for g in order:
        if feat[g]:
            print(f"  {g}: " + ", ".join(f"{k} {v}" for k, v in feat[g].most_common()))
    print("\nHavok vtables written by game code:", dict(collections.Counter(r["target_what"][13:] for r in rows if r["layer"] == "vtable")))


if __name__ == "__main__":
    main()
