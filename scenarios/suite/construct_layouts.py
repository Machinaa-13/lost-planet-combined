"""Forge9 (2026-12-22): Construct's named layouts (Chris: "several, each with its own name"; notes/construct.md
"Construct mode"). Door only (`construct mode`, `construct layout(s)`), through the mode's own session:
  - NEW LAYOUT "Scen Alpha" on the dev room, 2 items, save; SAVE AS NEW "Scen Beta", one item more, save: two layouts
    on the same map, two files (<map>@<n>.json), each with its own name and items.
  - RENAME Beta; Alpha is untouched. Leave to the title; start again on Alpha: its 2 items load (the restart).
  - A copy under Alpha's own name gets a number ("Scen Alpha 2"); a name Windows can't use in a file name is kept as the
    name only; deleting Beta moves its file to lpc\\construct\\backup and leaves Alpha as it was.
  - A file of the old kind (one per map, no name) lists as "Layout 1".
  - Campaign progress (save files, LPCStats / LPCUnlocks, [UI] Last*, [LP1Test] Redirect) hashes the same before and after.
Every file it makes is removed at the end (the dev room's own layouts are never touched)."""
import glob
import hashlib
import json
import os

NAME = "construct layouts: two named layouts on one map survive save, rename, a restart and deleting the other"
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
    return out


def sess(s):
    return s.ok("construct", "status").get("session", {})


def wait(s, pred, secs, what):
    t = 0.0
    while t < secs:
        try:
            if pred():
                return True
        except Exception:
            pass
        s.sleep(1.0)
        t += 1.0
    s.check("in time: " + what, False, waited=secs)
    return False


def layouts(s, key="dev"):
    return {l["stem"]: l for l in s.ok("construct", "layouts", key)["layouts"]}


def run(s):
    d = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct")
    made = []

    def cleanup():
        for st in made:
            for f in glob.glob(os.path.join(d, st + ".json")) + glob.glob(os.path.join(d, st + ".autosave.json")) + \
                    glob.glob(os.path.join(d, "backup", st + ".*.json")) + glob.glob(os.path.join(d, "backup", st + ".autosave.*.json")):
                try:
                    os.remove(f)
                except OSError:
                    pass
    s.cleanups.append(cleanup)
    s.cleanups.append(lambda: s.call("construct", "mode", "leave"))
    if sess(s).get("active"):   # an earlier session (a test left it, or it is still leaving): end it first
        s.call("construct", "mode", "leave")
        wait(s, lambda: not sess(s).get("active"), 60, "an earlier Construct session ends")
    p0 = progress(s)
    before = layouts(s)

    # an old-kind file: one per map, no name -> "Layout 1"
    legacy = os.path.join(d, "scenlegacy.json")
    os.makedirs(d, exist_ok=True)
    with open(legacy, "w", encoding="utf-8") as f:
        f.write('{\n  "format": "lpc-construct",\n  "version": 1,\n  "map": "scenlegacy",\n  "items": [\n    {"id": 1, "type": "weapon", "class": "uWp30", "pos": [0, 0, 0], "yaw": 0}\n  ]\n}\n')
    made.append("scenlegacy")
    L = s.ok("construct", "layouts", "scenlegacy")["layouts"]
    s.check("an old file (no name) lists as Layout 1", len(L) == 1 and L[0]["name"] == "Layout 1" and L[0]["items"] == 1, layouts=L)

    # NEW "Scen Alpha", 2 items, save
    r = s.ok("construct", "mode", "start", "dev", "new", "0", "Scen", "Alpha")
    alpha = r["stem"]
    made.append(alpha)
    s.check("a new layout gets a file stem of its own", alpha not in before, stem=alpha, layout_name=r.get("name"))
    wait(s, lambda: sess(s).get("arrived") and s.ok("construct", "status")["mode"] == "edit", 120, "the editor on the dev room")
    s.ok("construct", "place", "uWp30", 0, 0, 600, 0)
    s.ok("construct", "place", "uWp30", 200, 0, 600, 0)
    s.ok("construct", "save")
    # SAVE AS NEW "Scen Beta" (+1 item), save
    s.ok("construct", "mode", "saveas", "Scen", "Beta")
    wait(s, lambda: sess(s).get("stem") != alpha, 10, "save as new")
    beta = sess(s)["stem"]
    made.append(beta)
    s.ok("construct", "place", "uWp30", 400, 0, 600, 0)
    s.ok("construct", "save")
    ls = layouts(s)
    s.check("two layouts on the dev room, each with its own name and items",
            ls.get(alpha, {}).get("name") == "Scen Alpha" and ls.get(alpha, {}).get("items") == 2 and
            ls.get(beta, {}).get("name") == "Scen Beta" and ls.get(beta, {}).get("items") == 3,
            alpha=ls.get(alpha), beta=ls.get(beta))
    # RENAME Beta
    s.ok("construct", "mode", "rename", "Scen Beta Renamed")
    wait(s, lambda: layouts(s).get(beta, {}).get("name") == "Scen Beta Renamed", 10, "rename")
    ls = layouts(s)
    s.check("rename changes only that layout's name", ls[beta]["name"] == "Scen Beta Renamed" and ls[alpha]["name"] == "Scen Alpha" and ls[beta]["items"] == 3,
            alpha=ls.get(alpha), beta=ls.get(beta))
    # leave, start again on Alpha (the restart)
    s.ok("construct", "mode", "leave")
    wait(s, lambda: not sess(s).get("active"), 90, "back at the title, the session ended")
    s.sleep(3.0)
    s.ok("construct", "mode", "start", "dev", alpha, "-1")
    wait(s, lambda: sess(s).get("arrived") and s.ok("construct", "status")["mode"] == "edit", 120, "the editor again")
    s.sleep(1.0)
    st = s.ok("construct", "status")
    n = len(s.ok("construct", "list")["items"])
    s.check("after leaving and starting again, Alpha opens with its 2 items and its name", n == 2 and st["session"].get("name") == "Scen Alpha",
            items=n, layout_name=st["session"].get("name"))
    s.ok("construct", "mode", "leave")
    wait(s, lambda: not sess(s).get("active"), 90, "back at the title")
    # copy under a taken name, a name Windows can't use, delete Beta
    r = s.ok("construct", "layout", "copy", "dev", alpha, "Scen", "Alpha")
    made.append(r["stem"])
    ls = layouts(s)
    s.check("a copy under a taken name gets a number", ls.get(r["stem"], {}).get("name") == "Scen Alpha 2" and ls[r["stem"]]["items"] == 2, copy=ls.get(r["stem"]))
    odd = 'a/b:c*?"<>| \\ end'
    s.ok("construct", "layout", "rename", "dev", r["stem"], odd)
    ls = layouts(s)
    s.check("a name Windows can't use as a file name is only a name (the file stays)", ls.get(r["stem"], {}).get("name") == odd and
            os.path.exists(os.path.join(d, r["stem"] + ".json")), got=ls.get(r["stem"], {}).get("name"))
    s.ok("construct", "layout", "delete", "dev", beta)
    ls = layouts(s)
    s.check("deleting Beta leaves Alpha as it was; Beta's file is in the backups",
            beta not in ls and ls.get(alpha, {}).get("items") == 2 and ls[alpha]["name"] == "Scen Alpha" and
            os.path.exists(os.path.join(d, "backup", beta + ".1.json")), left=sorted(ls))
    after = layouts(s)
    s.check("the dev room's own layouts are untouched", all(k in after and after[k]["items"] == v["items"] for k, v in before.items()))
    p1 = progress(s)
    s.check("campaign progress is the same before and after", p0 == p1, before=json.dumps(p0), after=json.dumps(p1))
