"""System packs, step 1: give every LP2 game function a system, by evidence, with a confidence.

Evidence, strongest first (each function keeps the first that applies; `evidence` says which):
  1. class      the function's namespace (MT class) -> class system. Class system = our rules on the class name
                (CLASS_RULES, for the systems we work in), else the old subsystem_classes.csv mapping, else the parent
                class's system (not through generic bases like MtObject / cUnit).                         -> high
  2. vtable     the function sits in vtables (dti_vfuncs.csv) of classes that all have one system        -> high/medium
  3. name       our name says it (NAME_RULES on the merged name: ...Effect..., ...Sbc..., ...Camera...)    -> medium
  4. global     it references singletons (global_refs.tsv from ExportGlobalRefs.java) of one system      -> medium
  5. string     its strings (function_map.csv) match a system's file types / prefixes                     -> medium
  6. old        function_map.csv's earlier subsystem guess (callers/strings at job 02)                    -> low/medium
  7. callers    all its game callers are in one system (iterated to a fixpoint)                            -> medium (2+) / low (1)
  8. callees    all its game callees are in one system                                                      -> low
  9. shared     called from 3+ systems: utility code                                                        -> shared
Functions our DLL hooks or calls (address literals in work\\dll\\src) get a `dll` column; those in src\\lp1 and the LP1
redirect/glue files are also listed in the "LP1 port glue" pack (their own system stays).

Inputs: work\\function-map\\*.csv, work\\rebuild\\hooks.csv, work\\structure\\singletons.csv, names via
work\\ghidra-sync\\names_merge.py, work\\scratch\\ledger\\packs\\global_refs.tsv (optional).
Output: work\\packs\\systems.csv (one row per game function) and coverage numbers on stdout.
Names and addresses only.
"""
import csv, collections, os, re, sys

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FMAP = os.path.join(WORK, "function-map")
PACKS = os.path.join(WORK, "packs")
REFS = os.path.join(WORK, "scratch", "ledger", "packs", "global_refs.tsv")
sys.path.insert(0, os.path.join(WORK, "ghidra-sync"))
import names_merge  # noqa: E402

csv.field_size_limit(10**8)

# slug, title, engine-manual note(s)
SYSTEMS = [
    ("camera", "Camera", "camera.md"),
    ("input", "Input", "input.md"),
    ("hud", "HUD", "hud-flash.md"),
    ("ui", "UI/Flash (menus)", "hud-flash.md"),
    ("effects", "Effects", "effects.md"),
    ("collision", "Collision/Havok glue", "collision.md, physics-havok.md"),
    ("motion", "Motion/Animation", "units-and-characters.md, ../motion.md"),
    ("vs", "Vital Suits", "vital-suits.md"),
    ("player-move", "Player movement", "units-and-characters.md, ../sprint.md"),
    ("player", "Player", "units-and-characters.md"),
    ("weapons", "Weapons", "weapons.md"),
    ("enemy", "Enemy", "units-and-characters.md"),
    ("objects", "Stage objects (uOm)", "units-and-characters.md"),
    ("ai", "AI", "ai-and-think.md"),
    ("mission", "Mission FSM", "game-state.md"),
    ("area", "Area loading", "areas-and-loading.md"),
    ("rendering", "Rendering", "rendering.md"),
    ("sound", "Sound", "sound.md"),
    ("network", "Network", "network.md"),
    ("save", "Save", "save.md"),
    ("core", "MT core/Resources", "mt-core.md, resources.md"),
    ("lp1-glue", "LP1 port glue", "lp1.md"),
]
TITLE = {s: t for s, t, _ in SYSTEMS}
NOTE = {s: n for s, _, n in SYSTEMS}
OLD = {"Camera": "camera", "Input": "input", "UI/Flash": "ui", "Rendering": "rendering", "Area loading": "area",
       "Network": "network", "Sound": "sound", "Player": "player", "Mission logic (FSM)": "mission", "Save": "save",
       "Enemy": "enemy", "AI": "ai", "Weapons": "weapons"}

# own-name rules for classes (first match wins); checked on the full class name (with ::)
CLASS_RULES = [
    (r"^uIdSoundMenu$|^uIdKeyboardConfig$", "ui"),
    (r"^sPlanetAI", "ai"),
    (r"MotionBlur|^u\w*Filter$|^u\w*Filter::", "rendering"),
    (r"Vibration|VibMgr|^sPlanetPad|^sPad", "input"),
    (r"MotionCamera|Camera", "camera"),
    (r"rSoundMotionSe|Sound|Se(Generator|quence)|uSoundSe|Reverb|rPlanetEQ|uSoundSubMixer", "sound"),
    (r"^(uIdCockpit|uIdGetReady|uIdPda|uIdRanking|uIdTrainRader|sGuide|sPlanetGuide|aGuide|uCtrlFlash|uPlanetSplitFlash)|Cockpit|Lockon|Rader|Radar|Marker|Hud|HUD", "hud"),
    (r"GFx|Flash|^aMenu|^aMainMenu|^uIdMainMenu|^uIdSoundMenu|^uId|cMenuCommand|^rGUI|^sGUI|Font|Message", "ui"),
    (r"Effect|^cEfc|EffectProvider|uShellEffect|^rEfl|^sEffect|Strip|Tessellation|uSimpleEffect|LaserSight", "effects"),
    (r"^(sCollision|rCollision|rHkCollision|sHavok|sPlanetHavok|sPlanetCollision|cHit|rHit|cBVHCollision|MtCollision|MtGeom|cScrAdj|cObjAdj|rObjAdj|cSlopeAdj|rDynamicSbc|uDynamicSbc|uScrollCollision|uCollisionTest|rScrCollisionArea|HavokInfo|cHavok|rHavok|uHavok|uPlanetSimSoftBody|uSimSoftBody|uSoftBody|uPlanetSoftBody|cClothSim|rCollisionHeightField|rCollisionObj|rWaterBoundary|cTraceAndPick|cTraceManager)", "collision"),
    (r"Havok|Hk[A-Z]|Sbc|Collision", "collision"),
    (r"^(rMotion|uModel::Motion|uJointAnimator|sprMot|rFacial|uFacial|rCnsIK|uCnsIK|uPlanetCnsIK|rChain|uChain|cChain|rSwingModel|uSwingModel|uSwingSkinModel|rConstraint|uConstraint|uActorModel::Constraint|uModel::Constraint|uModel::Joint|rDeformWeightMap|uAdhesion|uPlanetAdhesion|uSynchroAdhesion|uSynchroModel)|cFSMCharacterBase::(Blend|Wep)?MotionParameter", "motion"),
    (r"^(uVs|uVitalSuit|cThinkPlVs|cThinkNetPuppetVS|uOmVsParts|cThinkVs|cVsSetData|rHavokVehicleData|uHavokToolVehicle)", "vs"),
    (r"^(cThinkPlayer|cThinkPlHm|uCtrlPlayer|cJump|cBtnAct|rBtnAct|cCommandCk|cFlightWork)", "player-move"),
    (r"^(uOm|cThinkOm|cOmSetData|rObjSet|cObjSet|cItemPost|cPickUpPointManager)", "objects"),
    (r"^(Mt|cSystem$|sMain$|sApp|cResource$|cResMan|cResItem|sArchiveManager|LpDefaultAllocator|U32Class|sTool|sDesktopTrace|sBenchmark|sPlanetBenchmark|sCapture|cTinyRandom|sUnit|cUnit$|sSyncPoint|uGlobalScheduler|uScheduler|uPlanetScheduler|rScheduler|uCustomFrameScheduler|sPlanetTool)", "core"),
]
GENERIC = {"MtObject", "cUnit", "cResource", "cSystem", "uBaseModel", "uModel", "uCoord", "cArea", "uCharacterBase",
           "uCharacter", "cAICopiableParameter", "uScheduler"}

NAME_RULES = [
    (r"Camera|Fov|FOV", "camera"),
    (r"Effect|Efl|EFL|Particle", "effects"),
    (r"Sbc|Havok|Collision|Collide|RayCast|Raycast|HitCheck|Adj[A-Z]|Ground", "collision"),
    (r"Motion|Joint|Bone|Lmt|LMT|Blend|Anim", "motion"),
    (r"Sound|Bgm|Voice|playSe|Se[A-Z]", "sound"),
    (r"Flash|GFx|Menu", "ui"),
    (r"Hud|Cockpit|Radar|Lockon|Reticle|Marker", "hud"),
    (r"grapple|Grapple|wire|Wire|roll[A-Z]|Roll[A-Z]|dash|Dash|dataPost|DataPost|quickTurn|QuickTurn|Climb|climb|jump|Jump|Hang", "player-move"),
    (r"Network|Session|Lobby|Xlive|xlive|Packet|Peer", "network"),
    (r"Save|save[A-Z]|Profile", "save"),
    (r"Pad[A-Z]|[a-z]Pad$|Mouse|Keyboard|DInput|XInput", "input"),
    (r"Area|Stage|Chapter|Warp", "area"),
    (r"Render|Draw|Shader|Texture|Prim[A-Z]|Light", "rendering"),
    (r"Weapon|Shell|Ammo|Reload|Shot", "weapons"),
]
STRING_RULES = [
    (r"\.efl|\.efa|effect|EFL", "effects"),
    (r"_root\.|\.gfx|\.swf|GFx", "ui"),
    (r"\.sngw|\.sbkr|\.srqr|\.spkg|\.xsew|sound|\.wav|\.ogg", "sound"),
    (r"\.lmt|motion", "motion"),
    (r"\.sbc|\.hkx|havok|Havok|collision", "collision"),
    (r"\.mod\b|\.tex\b|\.mrl|shader|\.fx\b|D3D|DXGI", "rendering"),
    (r"aArea_|\.lot|\.osf|area", "area"),
    (r"save|Save|profile|\.sav", "save"),
    (r"\.arc|nativePC|archive", "core"),
]
DLL_LP1 = re.compile(r"(^|[\\/])lp1[\\/]|lp1_|redirect", re.I)


def rule(rules, text):
    for pat, sysn in rules:
        if re.search(pat, text):
            return sysn
    return None


def load():
    fm = list(csv.DictReader(open(os.path.join(FMAP, "function_map.csv"), encoding="utf-8")))
    funcs, _l, _c, _s = names_merge.merge("LP2")
    parents = {r["class"]: r["parent"] for r in csv.DictReader(open(os.path.join(FMAP, "dti_classes.csv"), encoding="utf-8"))}
    oldcls = {r["class"]: OLD.get(r["subsystem"], "") for r in csv.DictReader(open(os.path.join(FMAP, "subsystem_classes.csv"), encoding="utf-8"))}
    vt = collections.defaultdict(set)
    for r in csv.DictReader(open(os.path.join(FMAP, "dti_vfuncs.csv"), encoding="utf-8")):
        vt[int(r["target"], 16)].add(r["class"])
    calls_in, calls_out = collections.defaultdict(set), collections.defaultdict(set)
    for r in csv.DictReader(open(os.path.join(FMAP, "calls.csv"), encoding="utf-8")):
        try:
            a, b = int(r["caller"], 16), int(r["callee"], 16)
        except ValueError:
            continue
        if a != b:
            calls_out[a].add(b)
            calls_in[b].add(a)
    return fm, funcs, parents, oldcls, vt, calls_in, calls_out


def class_system(cls, parents, oldcls, memo):
    if cls in memo:
        return memo[cls]
    memo[cls] = (None, "")
    s = rule(CLASS_RULES, cls)
    ev = "class rule"
    if not s and oldcls.get(cls):
        s, ev = oldcls[cls], "subsystem_classes.csv"
    if not s and "::" in cls:  # nested class: its outer class
        s, ev2 = class_system(cls.rsplit("::", 1)[0], parents, oldcls, memo)
        ev = "outer class"
    if not s:
        p = parents.get(cls)
        if p and p not in GENERIC:
            s, _ = class_system(p, parents, oldcls, memo)
            ev = "parent %s" % p
    memo[cls] = (s, ev)
    return memo[cls]


def dll_refs():
    """address -> set of our source files that name it (hooks + calls), and hooked set"""
    src = os.path.join(WORK, "dll", "src")
    refs, hooked = collections.defaultdict(set), set()
    hexre = re.compile(r"0x00([4-9A-Fa-f][0-9A-Fa-f]{5}|1[0-2][0-9A-Fa-f]{5})\b")
    for b, _, fs in os.walk(src):
        for f in fs:
            if not f.endswith((".cpp", ".h")):
                continue
            p = os.path.join(b, f)
            rel = os.path.relpath(p, os.path.join(WORK, "dll")).replace("\\", "/")
            for line in open(p, encoding="utf-8", errors="replace"):
                for m in hexre.finditer(line):
                    a = int(m.group(0), 16)
                    refs[a].add(rel)
                    if "HookCode" in line or "Hook(" in line or "REBUILD_" in line:
                        hooked.add(a)
    for r in csv.DictReader(open(os.path.join(WORK, "rebuild", "hooks.csv"), encoding="utf-8")):
        try:
            a = int(r["address"], 16)
        except ValueError:
            continue
        hooked.add(a)
        refs[a].add(r["file"].replace("dll/", ""))
    return refs, hooked


def main():
    fm, funcs, parents, oldcls, vt, calls_in, calls_out = load()
    game = {int(r["address"], 16): r for r in fm if r["bucket"] == "game"}
    memo = {}
    sysof, conf, evid = {}, {}, {}

    def put(a, s, c, e):
        sysof[a], conf[a], evid[a] = s, c, e

    # before: two ways of counting
    before_ns = sum(1 for r in game.values() if oldcls.get(r["namespace"]))
    before_col = sum(1 for r in game.values() if r["subsystem"])

    singleton_sys = {}
    for r in csv.DictReader(open(os.path.join(WORK, "structure", "singletons.csv"), encoding="utf-8")):
        s, _ = class_system(r["owner"] or r["name"][2:], parents, oldcls, memo)
        if s:
            singleton_sys[r["name"]] = s
    grefs = collections.defaultdict(set)
    if os.path.exists(REFS):
        for line in open(REFS, encoding="utf-8"):
            c = line.rstrip("\n").split("\t")
            if len(c) >= 3 and c[1] in singleton_sys:
                grefs[int(c[2], 16)].add(singleton_sys[c[1]])

    for a, r in game.items():
        n = funcs.get(a)
        ns = n.namespace if n else r["namespace"]
        name = n.name if n else r["name"]
        if ns:
            s, ev = class_system(ns, parents, oldcls, memo)
            if s:
                put(a, s, "high", "class %s (%s)" % (ns, ev))
                continue
        owners = vt.get(a)
        if owners:
            ss = {class_system(c, parents, oldcls, memo)[0] for c in owners} - {None}
            if len(ss) == 1:
                put(a, ss.pop(), "high" if len(owners) == 1 else "medium", "vtables of %d classes (%s)" % (len(owners), sorted(owners)[0]))
                continue
        s = rule(NAME_RULES, name) if names_merge.quality(name) == 2 else None
        if s:
            put(a, s, "medium", "name %s" % name)
            continue
        g = grefs.get(a)
        if g and len(g) == 1:
            put(a, next(iter(g)), "medium", "uses singleton of that system")
            continue
        s = rule(STRING_RULES, r["strings"]) if r["strings"] else None
        if s:
            put(a, s, "medium", "string %s" % r["strings"][:40])
            continue
        if r["subsystem"]:
            put(a, OLD[r["subsystem"]], "medium" if r["subsystem_evidence"].startswith(("class", "string")) else "low",
                "job 02: %s" % r["subsystem_evidence"][:60])
    # call graph to a fixpoint
    for rnd in range(12):
        changed = 0
        for a in game:
            if a in sysof:
                continue
            ins = [sysof.get(c) for c in calls_in.get(a, ()) if c in game]
            known = [s for s in ins if s and s != "shared"]
            if known and len(set(known)) == 1 and len(known) == len(ins):
                put(a, known[0], "medium" if len(known) > 1 else "low", "all %d callers are %s" % (len(known), TITLE[known[0]]))
                changed += 1
                continue
            if len(set(known)) >= 3:
                put(a, "shared", "shared", "called from %d systems" % len(set(known)))
                changed += 1
                continue
            if len(known) >= 4:
                s, k = collections.Counter(known).most_common(1)[0]
                if k / len(known) >= 0.75 and len(known) == len(ins):
                    put(a, s, "low", "%d of %d callers are %s" % (k, len(known), TITLE[s]))
                    changed += 1
                    continue
            outs = [sysof.get(c) for c in calls_out.get(a, ()) if c in game]
            ko = [s for s in outs if s and s != "shared"]
            if len(ko) >= 2 and len(set(ko)) == 1 and len(ko) == len(outs) and not ins:
                put(a, ko[0], "low", "all %d callees are %s" % (len(ko), TITLE[ko[0]]))
                changed += 1
        if not changed:
            break
    # second pass: callers with some unknowns (only if the known ones agree and are 2+)
    for a in game:
        if a in sysof:
            continue
        known = [sysof.get(c) for c in calls_in.get(a, ()) if c in game and sysof.get(c) not in (None, "shared")]
        if len(known) >= 2 and len(set(known)) == 1:
            put(a, known[0], "low", "%d known callers are %s" % (len(known), TITLE[known[0]]))
        elif len(set(known)) == 2:
            put(a, "shared", "shared", "called from 2 systems")

    refs, hooked = dll_refs()
    rows = []
    for a, r in sorted(game.items()):
        n = funcs.get(a)
        dl = sorted(refs.get(a, ()))
        rows.append(dict(address="0x%08x" % a, name=(n.full if n else r["name"]), size=r["size"],
                         callers=r["callers"], callees=r["callees"], system=sysof.get(a, ""),
                         confidence=conf.get(a, ""), evidence=evid.get(a, ""),
                         dll=("hooked " if a in hooked else ("calls " if dl else "")) + ";".join(dl),
                         lp1_glue=int(bool(dl) and any(DLL_LP1.search(f) for f in dl))))
    os.makedirs(PACKS, exist_ok=True)
    with open(os.path.join(PACKS, "systems.csv"), "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, list(rows[0].keys()), lineterminator="\r\n")
        w.writeheader()
        w.writerows(rows)
    total = len(game)
    have = sum(1 for r in rows if r["system"] and r["system"] != "shared")
    shared = sum(1 for r in rows if r["system"] == "shared")
    print("game functions %d" % total)
    print("before: by class namespace (subsystem_classes) %d (%.0f%%); function_map subsystem column %d (%.0f%%)"
          % (before_ns, 100 * before_ns / total, before_col, 100 * before_col / total))
    print("after:  with a system %d (%.0f%%), shared %d, none %d" % (have, 100 * have / total, shared, total - have - shared))
    c = collections.Counter(r["system"] for r in rows)
    cc = collections.Counter((r["system"], r["confidence"]) for r in rows)
    for s, t, _ in SYSTEMS + [("shared", "shared", ""), ("", "(none)", "")]:
        print("  %-24s %6d  high %5d  medium %5d  low %5d" % (t, c.get(s, 0), cc.get((s, "high"), 0), cc.get((s, "medium"), 0), cc.get((s, "low"), 0)))
    print("  LP1 port glue (DLL, secondary) %d" % sum(r["lp1_glue"] for r in rows))
    return rows


if __name__ == "__main__":
    main()
