"""Step 4: tag game functions by subsystem.

Evidence, strongest first:
  1. class: the function's MT class (Ghidra namespace from step 3) matches a class-name rule
  2. string: a referenced string matches a string rule
  3. callers: every tagged caller of the function has the same tag (3 rounds)
Library functions are not tagged. Untagged is fine.

Writes function-map/function_map.csv (functions_classified.csv + subsystem, subsystem_evidence)
and function-map/subsystem_classes.csv (class -> subsystem, for every DTI class).
"""
import collections, csv, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
FM = os.path.join(os.path.dirname(HERE), "function-map")
csv.field_size_limit(10**8)

# (subsystem, class-name regex). First match wins, so specific rules come before broad ones.
CLASS_RULES = [
    ("Camera", r"Camera|^[cus]Cam[A-Z]|^uCtrlCam|^cViewport|::Viewport$"),
    ("Input", r"^s(Planet)?(Mouse|Keyboard|PlanetPad|Pad|Input|Joy)|KeyConfig|KeyboardConfig|^cPad|^sXInput|InputDevice|^uIdKey|KeyCommand"),
    ("Save", r"Save|^sProfile|Profile(Data)?$|^cRecord|Storage|^sGameData|SaveData|Achievement|Trophy"),
    ("Network", r"^[csr]Net|^sNetwork|^aBattle|^cThinkNetPuppet"),
    ("UI/Flash", r"Flash|GFx|^uId|Gui|GUI|Menu|Hud|HUD|^sFont|^rFont|Message|Cursor|^uIcon|Window|Subtitle|Caption|^rGUI|^uLayout"),
    ("Network", r"Net|Online|Session|Lobby|Xbox|Xlive|XLive|Ranking|Matching|Leaderboard|Puppet|^sRemote|Voice"),
    ("Sound", r"Sound|Snd|^rSe|^sSe|Bgm|^rBank|^rWave|WaveBank|Music|Audio|Reverb"),
    ("Mission logic (FSM)", r"FSM|Fsm|^cOrder|^rEventScript|^uEvent(Ctrl|Manager)|Mission|^sEvent|^rEvent|Trigger|^cCheckPoint|CheckPoint|^aArea.*Episode|Timer"),
    ("AI", r"^cAI|^rAI|^nAI|^cThink(?!Em)|^cThinkOm|AIFSM|Navi|PathFind|PathManager|^sAI|^s\w*AI(::|$)|^cPositionEvaluation|^cPe[A-Z]|^rThink|^cInfoAI"),
    ("Weapons", r"Weapon|^[cur]Wep|Wep[A-Z]|Gun|Shell|Bullet|Missile|Grenade|Ammo|^uWp|^rWp|^uBomb|Launcher|^uShot|Rifle"),
    ("Enemy", r"^uEm|^cThinkEm|Akrid|^uAk|^cAk|^rAk|Enemy|Boss|^uHm\d|^cThinkNetPuppet(AK|HM)"),
    ("Player", r"Player|^uPl[A-Z0-9]|^cPl[A-Z]|^sPlayer|^uHmPl|^cHmPl|^uHuman$|^uHumanPlayer"),
    ("Area loading", r"^a[A-Z]|^sArea|^cArea|^rArea|AreaSet|AreaHit|Stage|^rArchive|^sResource$|^cResourceLoad|Loader|Loading|^rObjSet|^uObjSet|Streaming"),
    ("Rendering", r"^nDraw|^sRender|Shader|Texture|Render|Filter$|Filter[A-Z]|^uLight|Light$|Shadow|^cPrim|Prim$|^uBaseEffect|Effect|Fog|Blur|Bloom|^rModel|Material|^uGrass|Grass|Particle|^sGpu|^rEffect|Lens|^uSky|^uWater|Decal|Draw"),
]
STRING_RULES = [
    ("Camera", r"\bcamera\b|Camera|\bfov\b|FOV"),
    ("Input", r"Keyboard|keyboard|Mouse|mouse|XInput|\bPad\b|GamePad|KeyConfig|DirectInput"),
    ("Save", r"\bsave\b|Save|SaveData|savedata|\.sav\b|profile"),
    ("UI/Flash", r"\.swf|\.gfx|flash\\|Flash|_root\.|gotoAndPlay|\bmenu\b|Menu"),
    ("Network", r"Session|session|Lobby|lobby|Network|network|XNet|Xbox|\bNAT\b|socket|Socket|Ranking"),
    ("Sound", r"sound\\|Sound|\.sbk|\.sdl|\.xwb|\.xsb|\bbgm\b|BGM|voice\\|\.wav\b"),
    ("Mission logic (FSM)", r"\bfsm\b|FSM|tool\\fsm|Mission|mission"),
    ("AI", r"tool\\AI|\.pai\b|NaviMesh|AreaAI|\bThink\b"),
    ("Weapons", r"Weapon|weapon|\bwep\b|Wep"),
    ("Area loading", r"aArea_|arcXmlTmp|AreaSet|AreaHit|ObjSet|\.arc\b|nativePC|loading|Loading"),
    ("Rendering", r"Shader|shader|\.fx\b|Texture|texture|RenderTarget|D3D11|DXGI|\bvs_\d|\bps_\d"),
]
CLASS_RX = [(t, re.compile(rx)) for t, rx in CLASS_RULES]
STR_RX = [(t, re.compile(rx)) for t, rx in STRING_RULES]


def tag_class(name):
    leaf = name.split("::")
    # try the full nested name first (e.g. sCamera::Viewport), then the outermost class
    for cand in (name, leaf[0]):
        for t, rx in CLASS_RX:
            if rx.search(cand):
                return t
    return None


def main():
    rows = list(csv.DictReader(open(os.path.join(FM, "functions_classified.csv"), encoding="utf-8")))
    calls = list(csv.DictReader(open(os.path.join(FM, "calls.csv"), encoding="utf-8")))
    classes = list(csv.DictReader(open(os.path.join(FM, "dti_classes.csv"), encoding="utf-8")))
    parent = {c["class"]: c["parent"] for c in classes}

    # class tag: own name, else nearest tagged ancestor (e.g. uIdMainMenu <- uPlanetFlash)
    ctag = {}
    for c in classes:
        n, t, via = c["class"], None, None
        x = n
        while x and not t:
            t = tag_class(x)
            via = x
            x = parent.get(x)
            if x in ("MtObject", "cSystem", "cUnit", "cResource", "uCoord", "uBaseModel", "uModel", ""):
                break  # do not inherit from generic roots
        ctag[n] = (t, via)
    with open(os.path.join(FM, "subsystem_classes.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["class", "parent", "subsystem", "matched_on"])
        for c in classes:
            t, via = ctag[c["class"]]
            w.writerow([c["class"], c["parent"], t or "", via if t else ""])

    tag, ev = {}, {}
    for r in rows:
        a = r["address"].lower()
        if r["bucket"] != "game":
            continue
        ns = r["namespace"]
        if ns:
            t, via = ctag.get(ns, (None, None))
            if not t:
                t, via = tag_class(ns), ns
            if t:
                tag[a], ev[a] = t, f"class {ns}" + (f" (via {via})" if via != ns else "")
                continue
        s = r["strings"]
        if s:
            for t, rx in STR_RX:
                m = rx.search(s)
                if m:
                    tag[a], ev[a] = t, f"string '{m.group(0)}'"
                    break

    game = {r["address"].lower() for r in rows if r["bucket"] == "game"}
    callers = collections.defaultdict(set)
    for c in calls:
        callers[c["callee"].lower()].add(c["caller"].lower())
    for rnd in range(3):
        new = {}
        for a in game:
            if a in tag:
                continue
            ts = {tag[c] for c in callers.get(a, ()) if c in tag}
            untagged_callers = [c for c in callers.get(a, ()) if c not in tag]
            if len(ts) == 1 and not untagged_callers:
                t = ts.pop()
                new[a] = (t, f"all {len(callers[a])} callers are {t}")
        for a, (t, e) in new.items():
            tag[a], ev[a] = t, e
        if not new:
            break

    cols = list(rows[0].keys()) + ["subsystem", "subsystem_evidence"]
    with open(os.path.join(FM, "function_map.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=cols)
        w.writeheader()
        for r in rows:
            a = r["address"].lower()
            r["subsystem"], r["subsystem_evidence"] = tag.get(a, ""), ev.get(a, "")
            w.writerow(r)

    cnt = collections.Counter(tag.values())
    how = collections.Counter((tag[a], ev[a].split(" ")[0]) for a in tag)
    print("game functions:", len(game), "tagged:", len(tag))
    for t, n in cnt.most_common():
        print(f"  {t}: {n}  (class {how[(t,'class')]}, string {how[(t,'string')]}, callers {how[(t,'all')]})")
    print("classes tagged:", sum(1 for v in ctag.values() if v[0]), "of", len(ctag))


if __name__ == "__main__":
    main()
